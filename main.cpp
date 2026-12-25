#include <3ds.h>
#include <CTRPluginFramework.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace CTRPluginFramework
{
    // ---------- メモリ書き込み ----------
    static u32 Get(u32 addr, int size)
    {
        u32 v32 = 0; u16 v16 = 0; u8 v8 = 0;
        if (size == 4) { Process::Read32(addr, v32); return v32; }
        if (size == 2) { Process::Read16(addr, v16); return v16; }
        Process::Read8(addr, v8); return v8;
    }

    static void Put(u32 addr, u32 value, int size)
    {
        if (size < 4) value &= (1u << (size * 8)) - 1;
        if (Get(addr, size) == value) return;

        if (addr < 0x00A00000) // ゲームのコード領域
        {
            if (size == 4) { Process::Patch(addr, value); return; }
            u32 base = addr & ~3u, shift = (addr & 3) * 8;
            u32 mask = ((1u << (size * 8)) - 1) << shift;
            Process::Patch(base, (Get(base, 4) & ~mask) | (value << shift));
        }
        else if (size == 4) Process::Write32(addr, value);
        else if (size == 2) Process::Write16(addr, static_cast<u16>(value));
        else Process::Write8(addr, static_cast<u8>(value));
    }

    // ---------- txtのコードを実行する ----------
    struct Cheat { const u32 *code; u32 count; };

    static float ToF(u32 v) { float f; memcpy(&f, &v, 4); return f; }
    static u32 ToU(float f) { u32 v; memcpy(&v, &f, 4); return v; }

    static u32 HeldKeys(void)
    {
        u32 held = 0;
        for (u32 i = 0; i < 32; i++)
            if (Controller::IsKeyDown(static_cast<Key>(1u << i)))
                held |= 1u << i;
        return held;
    }

    static void Run(const Cheat &c)
    {
        u32 offset = 0, offset2 = 0, data = 0;
        u32 skip = 0, loopStart = 0, loopLeft = 0;
        bool dataFloat = false, addFloat = false;
        u32 held = HeldKeys();

        for (u32 i = 0; i < c.count; i++)
        {
            u32 a = c.code[i * 2], b = c.code[i * 2 + 1];
            u32 type = a >> 28;
            u32 addr = (a & 0x0FFFFFFF) + offset;

            if (skip)
            {
                if ((type >= 3 && type <= 0xA) || a == 0xDD000000) { skip++; continue; }
                if (a == 0xD0000000) { skip--; continue; }
                if (a != 0xD2000000) continue;
                skip = 0;
            }

            if (type == 0) Put(addr, b, 4);
            else if (type == 1) Put(addr, b, 2);
            else if (type == 2) Put(addr, b, 1);
            else if (type == 6) { if (b == Get(addr, 4)) skip = 1; }
            else if (type == 0xB) offset = Get(addr, 4);
            else if (type == 0xC) { loopStart = i; loopLeft = b ? b - 1 : 0; }
            else if (a == 0xD1000000 || a == 0xD2000000)
            {
                if (loopLeft) { loopLeft--; i = loopStart; }
                else if (a == 0xD2000000) { offset = offset2 = data = 0; }
            }
            else if (a == 0xD3000000) offset = b;
            else if (a == 0xD3000001) offset2 = b;
            else if (a == 0xD4000000) data = dataFloat ? ToU(ToF(data) + ToF(b)) : data + b;
            else if (a == 0xD6000000) { Put(b + offset, data, 4); offset += 4; }
            else if (a == 0xD8000000) { Put(b + offset, data, 1); offset += 1; }
            else if (a == 0xD9000000) data = Get(b + offset, 4);
            else if (a == 0xDC000000) offset += b;
            else if (a == 0xDD000000) { if ((held & b) != b) skip = 1; }
            else if (a == 0xDFFFFFFE) dataFloat = b & 1;
            else if (a == 0xF0000001) addFloat = b & 1;
            else if (type == 0xF && ((a >> 24) == 0xF1))
            {
                u32 t = (a & 0x00FFFFFF) + offset;
                u32 v = Get(t, 4);
                Put(t, addFloat ? ToU(ToF(v) + ToF(b)) : v + b, 4);
            }
            else if (a == 0xFC000000)
            {
                for (u32 n = 0; n < b; n += 4) Put(offset + n, Get(offset2 + n, 4), 4);
            }
            else if ((a >> 24) == 0xFF)
            {
                u32 lo = a & 0x00FFFFFF;
                if (b >= lo) data = lo + static_cast<u32>(rand()) % (b - lo + 1);
            }
        }
    }

    void RunCheat(MenuEntry *entry) { Run(*static_cast<const Cheat *>(entry->GetArg())); }

    static MenuEntry *Code(const char *name, const Cheat &cheat, const char *note)
    {
        MenuEntry *e = new MenuEntry(name, RunCheat, note);
        e->SetArg(const_cast<Cheat *>(&cheat));
        return e;
    }

    // ---------- モデル変更 ----------
    struct Model { const char *name; u32 value; };

    static const Model MODELS[] =
    {
        { "ケータ", 0x170A4A26 }, { "イナホ", 0xBD0382AD }, { "クマ", 0x765F5108 },
        { "カンチ", 0xCEE3366D }, { "フミカ", 0x05BFE5C8 }, { "Mr.ムービン", 0x8865DB96 },
        { "トラック", 0xAFA53B22 }, { "謎のおじさん", 0x91BC5A7F },
    };

    static void SelectModel(MenuEntry *entry, u32 address, const std::string &title)
    {
        Keyboard kb(title + "を選んでください");
        std::vector<std::string> list;
        for (const Model &m : MODELS)
            list.push_back(m.name);
        kb.Populate(list);
        int choice = kb.Open();
        if (choice < 0)
            return;
        Put(address, MODELS[choice].value, 4);
        entry->Name() = title + ":" + list[choice];
    }

    void MaleSelect(MenuEntry *entry)   { SelectModel(entry, 0x003F6400, "男主人公モデル"); }
    void FemaleSelect(MenuEntry *entry) { SelectModel(entry, 0x003F63FC, "女主人公モデル"); }

    // ---------- 数値入力 ----------
    static bool InputNumber(const std::string &title, u32 max, u32 &out)
    {
        Keyboard kb(title);
        kb.IsHexadecimal(false);
        if (kb.Open(out) != 0)
            return false;
        if (out > max)
            out = max;
        return true;
    }

    // ---------- 移動系 ----------
    static u32 g_jumpSpeed = 22, g_moveSpeed = 8;

    static void AddFloat(u32 address, float diff) { Put(address, ToU(ToF(Get(address, 4)) + diff), 4); }
    static void MoveX(float d) { AddFloat(0x089004BC, d); AddFloat(0x0889CD68, d); AddFloat(0x089004FC, d); }
    static void MoveY(float d) { AddFloat(0x089004C0, d); AddFloat(0x0889CD6C, d); AddFloat(0x08900500, d); }
    static void MoveZ(float d) { AddFloat(0x089004C4, d); AddFloat(0x0889CD70, d); AddFloat(0x08900504, d); }

    void Teleport(MenuEntry *entry)
    {
        if (!entry->Hotkeys[0].IsDown())
            return;
        float s = static_cast<float>(g_moveSpeed);
        if (Controller::IsKeyDown(Key::CPadRight)) MoveX(s);
        if (Controller::IsKeyDown(Key::CPadLeft))  MoveX(-s);
        if (Controller::IsKeyDown(Key::CPadUp))    MoveZ(-s);
        if (Controller::IsKeyDown(Key::CPadDown))  MoveZ(s);
    }

    void TeleportSettings(MenuEntry *entry)
    {
        Keyboard kb("座標移動の設定");
        std::vector<std::string> list = { "ボタンを変える", "速度を変える" };
        kb.Populate(list);
        int choice = kb.Open();
        if (choice == 0)
            entry->Hotkeys.AskForKeys();
        else if (choice == 1)
        {
            u32 v = g_moveSpeed;
            if (InputNumber("移動速度(最初は8)", 200, v))
                g_moveSpeed = v;
        }
    }

    void MoonJump(MenuEntry *entry)
    {
        float s = static_cast<float>(g_jumpSpeed);
        if (Controller::IsKeyDown(Key::DPadUp))   MoveY(s);
        if (Controller::IsKeyDown(Key::DPadDown)) MoveY(-s);
    }

    void JumpSettings(MenuEntry *entry)
    {
        u32 v = g_jumpSpeed;
        if (InputNumber("ジャンプ速度(最初は22)", 200, v))
            g_jumpSpeed = v;
    }

    void SlowFall(MenuEntry *entry) { Put(0x088E52D0, 1, 4); }
    void AirWalk(MenuEntry *entry)  { Put(0x088E08C4, 1, 4); }

    // ---------- ステータス入力 ----------
    static const u32 YOKAI_BASE = 0x086F9FBC, YOKAI_SIZE = 0xBC, YOKAI_COUNT = 600;

    // ---------- 名前変更 ----------
#include "sjis.h" // ビルド時に build.yml が作る
    static const char *HIRA = "あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをんがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽぁぃぅぇぉっゃゅょー";
    static const char *KATA = "アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲンガギグゲゴザジズゼゾダヂヅデドバビブベボパピプペポァィゥェォッャュョヴー";
    static const char *ALNUM = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 !?-.ーｗ☆★♪〜・";
    static const char *KANJI = "一二三四五六七八九十百千万上下左右中大小天地空海山川森林花草木火水風雷雪雨月日星光影闇夜朝昼春夏秋冬龍虎鳥馬犬猫狼熊魚王神仏鬼妖怪魔聖剣刀盾心愛夢希望勇気力強最高真新古赤青黒白金銀紅蒼紫緑黄太郎次子美男女人君様殿姫翔翼蓮陽葵結凛悠颯樹斗真優奈菜乃香音羽桜梅松竹藤田村佐鈴木橋本伊渡辺加吉井石原友達家族先生無敵伝説超極悪善正義自由寿司天";

    static std::vector<std::string> SplitUtf8(const std::string &s)
    {
        std::vector<std::string> out;
        for (u32 i = 0; i < s.size();)
        {
            u8 c = s[i];
            u32 n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            out.push_back(s.substr(i, n));
            i += n;
        }
        return out;
    }

    // 使えない文字があれば false
    static bool ToSjis(const std::string &s, std::string &out)
    {
        out.clear();
        for (const std::string &ch : SplitUtf8(s))
        {
            if (ch.size() == 1) { out += ch; continue; }
            if (ch.size() != 3) return false;
            u32 u = ((ch[0] & 0x0F) << 12) | ((ch[1] & 0x3F) << 6) | (ch[2] & 0x3F);
            u32 lo = 0, hi = sizeof(SJIS) / sizeof(SJIS[0]);
            while (lo < hi)
            {
                u32 mid = (lo + hi) / 2;
                if (SJIS[mid][0] < u) lo = mid + 1; else hi = mid;
            }
            if (lo >= sizeof(SJIS) / sizeof(SJIS[0]) || SJIS[lo][0] != u) return false;
            out += static_cast<char>(SJIS[lo][1] >> 8);
            out += static_cast<char>(SJIS[lo][1] & 0xFF);
        }
        return true;
    }

    static int Pick(const std::string &title, std::vector<std::string> list)
    {
        Keyboard kb(title);
        kb.Populate(list);
        return kb.Open();
    }

    static bool ReadNameFile(std::string &out)
    {
        File file;
        if (File::Open(file, "/name.txt", File::READ) != 0)
            return false;
        u32 size = static_cast<u32>(file.GetSize());
        char buf[64] = {0};
        if (size > 63) size = 63;
        if (file.Read(buf, size) != 0)
            return false;
        out = buf;
        if (out.compare(0, 3, "\xEF\xBB\xBF") == 0) out.erase(0, 3);
        out = out.substr(0, out.find_first_of("\r\n"));
        return !out.empty();
    }

    static void WriteName(u32 address, const std::string &name)
    {
        std::string sjis;
        if (!ToSjis(name, sjis) || sjis.empty() || sjis.size() > 16)
        {
            MessageBox("使えない文字があるか、長すぎます(全角8文字まで)")();
            return;
        }
        for (u32 i = 0; i <= sjis.size(); i++)
            Put(address + i, i < sjis.size() ? static_cast<u8>(sjis[i]) : 0, 1);
        OSD::Notify("名前を変更しました");
    }

    static void EditName(u32 address)
    {
        static const char *sets[] = { HIRA, KATA, ALNUM, KANJI };
        std::string name;
        for (;;)
        {
            int m = Pick("名前: " + name, { "ひらがな", "カタカナ", "英数・記号", "漢字",
                                             "1文字消す", "決定", "SDのname.txtから読む" });
            if (m < 0) return;
            if (m == 4)
            {
                std::vector<std::string> c = SplitUtf8(name);
                if (!c.empty()) name.erase(name.size() - c.back().size());
            }
            else if (m == 5) { WriteName(address, name); return; }
            else if (m == 6)
            {
                std::string f;
                if (ReadNameFile(f)) WriteName(address, f);
                else MessageBox("SD直下の name.txt を読めません")();
                return;
            }
            else
            {
                std::vector<std::string> list = SplitUtf8(sets[m]);
                int c = Pick("名前: " + name, list);
                if (c >= 0 && SplitUtf8(name).size() < 8) name += list[c];
            }
        }
    }

    void KeitaName(MenuEntry *entry) { EditName(0x08732658); }
    void InahoName(MenuEntry *entry) { EditName(0x08732670); }

    // ---------- 入力 / ランダム ----------
    void LevelEdit(MenuEntry *entry)
    {
        int m = Pick("レベル変更", { "値を入力", "ランダム化" });
        u32 v = 99;
        if (m < 0 || (m == 0 && !InputNumber("全妖怪のレベル(0~255)", 255, v)))
            return;
        for (u32 i = 0; i < YOKAI_COUNT; i++)
            Put(YOKAI_BASE + i * YOKAI_SIZE + 0x45, m == 1 ? rand() % 256 : v, 1);
        OSD::Notify("レベルを変更しました");
    }

    void StatusEdit(MenuEntry *entry)
    {
        int m = Pick("ステータス変更", { "値を入力", "ランダム化" });
        u32 v = 999;
        if (m < 0 || (m == 0 && !InputNumber("全妖怪のステータス(0~65535)", 65535, v)))
            return;
        for (u32 i = 0; i < YOKAI_COUNT; i++)
            for (u32 off = 0x54; off <= 0x5C; off += 2)
                Put(YOKAI_BASE + i * YOKAI_SIZE + off, m == 1 ? 1 + rand() % 999 : v, 2);
        OSD::Notify("ステータスを変更しました");
    }

    void IvEdit(MenuEntry *entry)
    {
        static const char *names[] = { "体力", "力", "妖力", "守り", "素早さ" };
        int m = Pick("個体値", { "値を入力", "ランダム化", "体力最大", "力最大", "妖力最大",
                                  "守り最大", "素早さ最大", "バランス最大" });
        if (m < 0) return;
        u32 iv[5] = { 0, 0, 0, 0, 0 };
        if (m == 0)
        {
            for (int k = 0; k < 5; k++)
            {
                iv[k] = 10;
                if (!InputNumber(std::string("個体値: ") + names[k] + "(0~255)", 255, iv[k]))
                    return;
            }
        }
        else if (m >= 2 && m <= 6) iv[m - 2] = m == 2 ? 0x30 : 0x28;
        else if (m == 7) { iv[0] = 16; iv[1] = iv[2] = iv[3] = iv[4] = 10; }

        for (u32 i = 0; i < YOKAI_COUNT; i++)
            for (u32 k = 0; k < 5; k++)
                Put(0x086F9FEC + i * YOKAI_SIZE + k, m == 1 ? rand() % (k == 0 ? 49 : 41) : iv[k], 1);
        OSD::Notify("個体値を変更しました");
    }

    void RankEdit(MenuEntry *entry)
    {
        int m = Pick("バスターズランク", { "値を入力", "ランダム化" });
        u32 v = 255;
        if (m < 0 || (m == 0 && !InputNumber("ランク(0~999。255超は重くなります)", 999, v)))
            return;
        Put(0x08731400, m == 1 ? rand() % 256 : v, 4);
        OSD::Notify("ランクを変更しました");
    }

    // ---------- 時計と電池 ----------
    static void DrawClock(Time delta)
    {
        char text[48];
        time_t now = time(nullptr);
        struct tm *t = localtime(&now);
        static u8 level = 0, charging = 0;
        static time_t last = 0;

        // 1秒ごとに読み、すぐ閉じる(終了時の後片付けを残さない)
        if (now != last && R_SUCCEEDED(ptmuInit()))
        {
            last = now;
            PTMU_GetBatteryLevel(&level);
            PTMU_GetBatteryChargeState(&charging);
            ptmuExit();
        }
        snprintf(text, sizeof(text), "%02d:%02d  BATTERY %u/5%s",
                 t->tm_hour, t->tm_min, (unsigned)level, charging ? " +" : "");
        OSD::GetTopScreen().Draw(text, 8, 4, Color::White, Color::Black);

        char id[24];
        snprintf(id, sizeof(id), "ID:%016llX", (unsigned long long)Process::GetTitleID());
        const Screen &bottom = OSD::GetBottomScreen();
        bottom.DrawRect(0, 222, 320, 18, Color::Black);
        bottom.DrawSysfont("妖怪ウォッチ3 スシ", 4, 223, Color::White);
        bottom.Draw(id, 180, 227, Color::White, Color::Black);
    }

    static const u32 D0[] = {0x08725774,0x0000FD20};
    static const Cheat C0 = { D0, 1 };
    static const u32 D1[] = {0x08725774,0x0001FA40};
    static const Cheat C1 = { D1, 1 };
    static const u32 D2[] = {0x08725774,0x0002A300};
    static const Cheat C2 = { D2, 1 };
    static const u32 D3[] = {0x08725774,0x0002F760};
    static const Cheat C3 = { D3, 1 };
    static const u32 D4[] = {0x08725774,0x00000000};
    static const Cheat C4 = { D4, 1 };
    static const u32 D5[] = {0x08725774,0x0000A8C0};
    static const Cheat C5 = { D5, 1 };
    static const u32 D6[] = {0xD3000000,0x08000000,0xDD000000,0x00000001,0xF0000001,0x00000001,0xD9000000,0x00725774,0xD4000000,0x00000F00,0xD6000000,0x00725774,0xD0000000,0x00000000};
    static const Cheat C6 = { D6, 7 };
    static const u32 D7[] = {0xD3000000,0x08000000,0xF0000001,0x00000001,0xD9000000,0x00725774,0xD4000000,0x00010000,0xD6000000,0x00725774,0xD0000000,0x00000000};
    static const Cheat C7 = { D7, 6 };
    static const u32 D8[] = {0x00928A58,0x3F800000};
    static const Cheat C8 = { D8, 1 };
    static const u32 D9[] = {0x00928A58,0x3F000000};
    static const Cheat C9 = { D9, 1 };
    static const u32 D10[] = {0x00928A58,0x3FC00000};
    static const Cheat C10 = { D10, 1 };
    static const u32 D11[] = {0x00928A58,0x40000000};
    static const Cheat C11 = { D11, 1 };
    static const u32 D12[] = {0x00928A58,0x40200000};
    static const Cheat C12 = { D12, 1 };
    static const u32 D13[] = {0x00928A58,0x40400000};
    static const Cheat C13 = { D13, 1 };
    static const u32 D14[] = {0x00923A30,0x40000000,0x00923A34,0x40000000};
    static const Cheat C14 = { D14, 2 };
    static const u32 D15[] = {0x00923A30,0x3F800000,0x00923A34,0x3F800000};
    static const Cheat C15 = { D15, 2 };
    static const u32 D16[] = {0x008A6968,0x40000000};
    static const Cheat C16 = { D16, 1 };
    static const u32 D17[] = {0x008A6968,0x3F800000};
    static const Cheat C17 = { D17, 1 };
    static const u32 D18[] = {0xD3000000,0x08000000,0xDD000000,0x00000001,0xDFFFFFFE,0x00000001,0xD9000000,0x0089CD78,0xD4000000,0xBF800000,0xD6000000,0x0089CD78,0xD0000000,0x00000000,0xD3000000,0x08000000,0xDD000000,0x00000002,0xDFFFFFFE,0x00000001,0xD9000000,0x0089CD78,0xD4000000,0x3F800000,0xD6000000,0x0089CD78,0xD0000000,0x00000000,0xD3000000,0x08000000,0xDD000000,0x00000080,0xD0000000,0x00000000};
    static const Cheat C18 = { D18, 17 };
    static const u32 D19[] = {0xF0000001,0x00000001,0xD3000000,0x0889CD6C,0xDD000000,0x00000003,0xF1000000,0xDD000000,0xD2000000,0x00000000,0xF0000001,0x00000001,0xD3000000,0x08000000,0xDD000000,0x00000003,0x007266E4,0x91487158,0xD2000000,0x00000000};
    static const Cheat C19 = { D19, 10 };
    static const u32 D20[] = {0x006DFB00,0xEEB00A60};
    static const Cheat C20 = { D20, 1 };
    static const u32 D21[] = {0x006E0E6C,0xE1A00000};
    static const Cheat C21 = { D21, 1 };
    static const u32 D22[] = {0x0070B860,0xE1A00000};
    static const Cheat C22 = { D22, 1 };
    static const u32 D23[] = {0x00211910,0xE3A02001,0x00211914,0xE5C5207F,0x00211918,0xEA000001};
    static const Cheat C23 = { D23, 3 };
    static const u32 D24[] = {0x20928615,0x00000001};
    static const Cheat C24 = { D24, 1 };
    static const u32 D25[] = {0xF0000001,0x00000001,0xD3000000,0x0016D21C,0xDD000000,0x00000001,0xF1000000,0x3D000000,0xD0000000,0x00000000,0xDD000000,0x00000002,0xF1000000,0xBD000000,0xD0000000,0x00000000,0xDD000000,0x00000300,0xD3000000,0x0016D21C,0x00000000,0x40000000,0xD0000000,0x00000000};
    static const Cheat C25 = { D25, 12 };
    static const u32 D26[] = {0xD3000000,0x0889DB88,0xDD000000,0x00000200,0xD3000001,0x089004BC,0xFC000000,0x00000004,0xD3000000,0x0889DB90,0xD3000001,0x089004C4,0xFC000000,0x00000004,0xD2000000,0x00000000};
    static const Cheat C26 = { D26, 8 };
    static const u32 D27[] = {0x0088FCEC,0xE5D4947E,0x0088FCF0,0xE3590000,0x0088FCF4,0x13A00000,0x0088FCF8,0xE3A09001,0x0088FCFC,0xE12FFF1E,0x006AAC9C,0xEB079412};
    static const Cheat C27 = { D27, 6 };
    static const u32 D28[] = {0x0088FFE8,0xE5D4547E,0x0088FFEC,0xE3550000,0x0088FFF0,0x01D400B2,0x0088FFF4,0x03A01000,0x0088FFF8,0xE1D450B6,0x0088FFFC,0xE12FFF1E,0x006AAC98,0xEB0794D2};
    static const Cheat C28 = { D28, 7 };
    static const u32 D29[] = {0x0088FFD0,0xE5554082,0x0088FFD4,0xE3540000,0x0088FFD8,0x03A00C07,0x0088FFDC,0xE1C50AB2,0x0088FFE0,0xE12FFF1E,0x006ABA44,0xEB079161};
    static const Cheat C29 = { D29, 6 };
    static const u32 D30[] = {0x0088FBC8,0xE5D1247E,0x0088FBCC,0xE3520000,0x0088FBD0,0x028EE034,0x0088FBD4,0x012FFF1E,0x0088FBD8,0xE5912498,0x0088FBDC,0xE12FFF1E,0x007D81B8,0xEB02DE82};
    static const Cheat C30 = { D30, 7 };
    static const u32 D31[] = {0x60903258,0x00000000,0xB0903258,0x00000000,0xB0000010,0x00000000,0x20000288,0x0000001E,0x20000290,0x0000001E,0xD2000000,0x00000000};
    static const Cheat C31 = { D31, 6 };
    static const u32 D32[] = {0x60903260,0x00000000,0xB0903260,0x00000000,0xB0000010,0x00000000,0x1000011E,0x000003E8,0xD2000000,0x00000000};
    static const Cheat C32 = { D32, 5 };
    static const u32 D33[] = {0xD3000000,0x00000000,0x0068F8D8,0x00000002,0xD2000000,0x00000000};
    static const Cheat C33 = { D33, 3 };
    static const u32 D34[] = {0x007D05B0,0xE1A00000,0x007D05C0,0xE3A00000,0x007D05C4,0xE1A00000};
    static const Cheat C34 = { D34, 3 };
    static const u32 D35[] = {0xDD000000,0x00000208,0x00666DFC,0xE1A00000,0xD0000000,0x00000000,0xDD000000,0x00000108,0x00666DFC,0xEA000003,0x00666E48,0xE1A00000,0xD0000000,0x00000000};
    static const Cheat C35 = { D35, 7 };
    static const u32 D36[] = {0x60903228,0x00000000,0xB0903228,0x00000000,0xB0000010,0x00000000,0x00000004,0x7FFFFFFF,0xD2000000,0x00000000,0x60903230,0x00000000,0xB0903230,0x00000000,0xB0000010,0x00000000,0x00000004,0x7FFFFFFF,0xD2000000,0x00000000};
    static const Cheat C36 = { D36, 10 };
    static const u32 D37[] = {0x60903228,0x00000000,0xB0903228,0x00000000,0xB0000010,0x00000000,0x00000008,0x7FFFFFFF,0xD2000000,0x00000000,0x60903230,0x00000000,0xB0903230,0x00000000,0xB0000010,0x00000000,0x00000008,0x7FFFFFFF,0xD2000000,0x00000000};
    static const Cheat C37 = { D37, 10 };
    static const u32 D38[] = {0x60903260,0x00000000,0xB0903260,0x00000000,0xB0000010,0x00000000,0x0000005C,0x7FFFFFFF,0xD2000000,0x00000000};
    static const Cheat C38 = { D38, 5 };
    static const u32 D39[] = {0x00501500,0xE2411000};
    static const Cheat C39 = { D39, 1 };
    static const u32 D40[] = {0x0088FE80,0xE1A05003,0x0088FE84,0xE92D4FFF,0x0088FE88,0xE59F00E8,0x0088FE8C,0xE5901008,0x0088FE90,0xE5911010,0x0088FE94,0xE5900000,0x0088FE98,0xE5900010,0x0088FE9C,0xE59F20D8,0x0088FEA0,0xE59F30D8,0x0088FEA4,0xE5933000,0x0088FEA8,0xE5933010,0x0088FEAC,0xE5933108,0x0088FEB0,0xE2834DEA,0x0088FEB4,0xE2805F43,0x0088FEB8,0xE2816F43,0x0088FEBC,0xE3A07000,0x0088FEC0,0xE3A08001,0x0088FEC4,0xE3A09063,0x0088FEC8,0xE1D3A0B6,0x0088FECC,0xE35A000A,0x0088FED0,0x135A0014,0x0088FED4,0x135A001E,0x0088FED8,0x05852000,0x0088FEDC,0x05862000,0x0088FEE0,0x01C570B4,0x0088FEE4,0x01C670B4,0x0088FEE8,0x01C580B6,0x0088FEEC,0x01C680B6,0x0088FEF0,0x0593A000,0x0088FEF4,0x0585A008,0x0088FEF8,0x0586A008,0x0088FEFC,0x0585900C,0x0088FF00,0x0586900C,0x0088FF04,0x02855010,0x0088FF08,0x02866010,0x0088FF0C,0x02877001,0x0088FF10,0x02888001,0x0088FF14,0xE2833008,0x0088FF18,0xE1530004,0x0088FF1C,0x1AFFFFE9,0x0088FF20,0xE5807010,0x0088FF24,0xE5808014,0x0088FF28,0xE5817010,0x0088FF2C,0xE5818014,0x0088FF30,0xE3A04001,0x0088FF34,0xE2805C27,0x0088FF38,0xE28550F4,0x0088FF3C,0xE2816C27,0x0088FF40,0xE28660F4,0x0088FF44,0xE3A08000,0x0088FF48,0xE1570008,0x0088FF4C,0x08BD8FFF,0x0088FF50,0xE1A092A8,0x0088FF54,0xE208A01F,0x0088FF58,0xE795B109,0x0088FF5C,0xE18BBA14,0x0088FF60,0xE785B109,0x0088FF64,0xE796B109,0x0088FF68,0xE18BBA14,0x0088FF6C,0xE786B109,0x0088FF70,0xE2888001,0x0088FF74,0xEAFFFFF3,0x0088FF78,0x00903238,0x0088FF7C,0x008D8874,0x0088FF80,0x00903350,0x00424580,0xEB11AE3E,0x0088FD80,0xE1A04000,0x0088FD84,0xE92D4FFF,0x0088FD88,0xE59F00E4,0x0088FD8C,0xE5901008,0x0088FD90,0xE5911010,0x0088FD94,0xE5900000,0x0088FD98,0xE5900010,0x0088FD9C,0xE59F20D4,0x0088FDA0,0xE59F30D4,0x0088FDA4,0xE5933000,0x0088FDA8,0xE5933010,0x0088FDAC,0xE5933108,0x0088FDB0,0xE2834DEA,0x0088FDB4,0xE2805B0A,0x0088FDB8,0xE2816B0A,0x0088FDBC,0xE3A07A01,0x0088FDC0,0xE3A08001,0x0088FDC4,0xE3A09063,0x0088FDC8,0xE1D3A0B6,0x0088FDCC,0xE35A0032,0x0088FDD0,0x0585206C,0x0088FDD4,0x0586206C,0x0088FDD8,0x01C577B0,0x0088FDDC,0x01C677B0,0x0088FDE0,0x01C587B2,0x0088FDE4,0x01C687B2,0x0088FDE8,0x0593A000,0x0088FDEC,0x0585A074,0x0088FDF0,0x0586A074,0x0088FDF4,0x05859078,0x0088FDF8,0x05869078,0x0088FDFC,0x02855010,0x0088FE00,0x02866010,0x0088FE04,0x02877001,0x0088FE08,0x02888001,0x0088FE0C,0xE2833008,0x0088FE10,0xE1530004,0x0088FE14,0x1AFFFFEB,0x0088FE18,0xE2477A01,0x0088FE1C,0xE580703C,0x0088FE20,0xE5808040,0x0088FE24,0xE581703C,0x0088FE28,0xE5818040,0x0088FE2C,0xE3A04001,0x0088FE30,0xE2805C2F,0x0088FE34,0xE2855074,0x0088FE38,0xE2816C2F,0x0088FE3C,0xE2866074,0x0088FE40,0xE3A08000,0x0088FE44,0xE1570008,0x0088FE48,0x08BD8FFF,0x0088FE4C,0xE1A092A8,0x0088FE50,0xE208A01F,0x0088FE54,0xE795B109,0x0088FE58,0xE18BBA14,0x0088FE5C,0xE785B109,0x0088FE60,0xE796B109,0x0088FE64,0xE18BBA14,0x0088FE68,0xE786B109,0x0088FE6C,0xE2888001,0x0088FE70,0xEAFFFFF3,0x0088FE74,0x00903238,0x0088FE78,0x008D9374,0x0088FE7C,0x00903350,0x0042457C,0xEB11ADFF,0xD0000000,0x00000000,0x0088FC34,0xE1A08002,0x0088FC38,0xE92D40FF,0x0088FC3C,0xE59F0054,0x0088FC40,0xE5901008,0x0088FC44,0xE5911010,0x0088FC48,0xE5900000,0x0088FC4C,0xE5900010,0x0088FC50,0xE59F2044,0x0088FC54,0xE3A0400A,0x0088FC58,0xE2805C3B,0x0088FC5C,0xE2816C3B,0x0088FC60,0xE3A07000,0x0088FC64,0xE595305C,0x0088FC68,0xE1520003,0x0088FC6C,0x05C5406A,0x0088FC70,0x01C576B8,0x0088FC74,0x02855010,0x0088FC78,0x0AFFFFF9,0x0088FC7C,0xE596305C,0x0088FC80,0xE1520003,0x0088FC84,0x05C6406A,0x0088FC88,0x01C676B8,0x0088FC8C,0x02866010,0x0088FC90,0x0AFFFFF9,0x0088FC94,0xE8BD80FF,0x0088FC98,0x00903238,0x0088FC9C,0x008D7424,0x00424584,0xEB11ADAA};
    static const Cheat C40 = { D40, 160 };
    static const u32 D41[] = {0xD3000000,0x086F9FBC,0xC0000000,0x00000258,0x20000045,0x000000FF,0x10000054,0x0000FFFF,0x10000056,0x0000FFFF,0x10000058,0x0000FFFF,0x1000005A,0x0000FFFF,0x1000005C,0x0000FFFF,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C41 = { D41, 10 };
    static const u32 D42[] = {0xD3000000,0x086F9FBC,0xC0000000,0x00000258,0x20000045,0x00000064,0x10000054,0x000003E8,0x10000056,0x000003E8,0x10000058,0x000003E8,0x1000005A,0x000003E8,0x1000005C,0x000003E8,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C42 = { D42, 10 };
    static const u32 D43[] = {0xD3000000,0x086F9FBC,0xC0000000,0x00000258,0x20000045,0x00000063,0x10000054,0x000003E7,0x10000056,0x000003E7,0x10000058,0x000003E7,0x1000005A,0x000003E7,0x1000005C,0x000003E7,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C43 = { D43, 10 };
    static const u32 D44[] = {0xD3000000,0x086F9FBC,0xC0000000,0x00000258,0x20000045,0x00000000,0x10000054,0x00000000,0x10000056,0x00000000,0x10000058,0x00000000,0x1000005A,0x00000000,0x1000005C,0x00000000,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C44 = { D44, 10 };
    static const u32 D45[] = {0xC0000000,0x00000258,0x186FA004,0x0000900D,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C45 = { D45, 4 };
    static const u32 D46[] = {0xC0000000,0x00000258,0x186FA004,0x00009001,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C46 = { D46, 4 };
    static const u32 D47[] = {0xC0000000,0x00000258,0x186FA004,0x00009002,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C47 = { D47, 4 };
    static const u32 D48[] = {0xC0000000,0x00000258,0x186FA004,0x00009003,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C48 = { D48, 4 };
    static const u32 D49[] = {0xC0000000,0x00000258,0x186FA004,0x00009004,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C49 = { D49, 4 };
    static const u32 D50[] = {0xC0000000,0x00000258,0x186FA004,0x00009005,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C50 = { D50, 4 };
    static const u32 D51[] = {0xC0000000,0x00000258,0x186FA004,0x00009006,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C51 = { D51, 4 };
    static const u32 D52[] = {0xC0000000,0x00000258,0x186FA004,0x00009007,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C52 = { D52, 4 };
    static const u32 D53[] = {0xC0000000,0x00000258,0x186FA004,0x00009008,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C53 = { D53, 4 };
    static const u32 D54[] = {0xC0000000,0x00000258,0x186FA004,0x00009009,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C54 = { D54, 4 };
    static const u32 D55[] = {0xC0000000,0x00000258,0x186FA004,0x0000900A,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C55 = { D55, 4 };
    static const u32 D56[] = {0xC0000000,0x00000258,0x186FA004,0x0000900B,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C56 = { D56, 4 };
    static const u32 D57[] = {0xC0000000,0x00000258,0x186FA004,0x0000900C,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C57 = { D57, 4 };
    static const u32 D58[] = {0x00000000,0x00000000};
    static const Cheat C58 = { D58, 1 };
    static const u32 D59[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000030,0x286F9FED,0x00000000,0x286F9FEE,0x00000000,0x286F9FEF,0x00000000,0x286F9FF0,0x00000000,0xDC000000,0x000000BC};
    static const Cheat C59 = { D59, 7 };
    static const u32 D60[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000000,0x286F9FED,0x00000028,0x286F9FEE,0x00000000,0x286F9FEF,0x00000000,0x286F9FF0,0x00000000,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C60 = { D60, 8 };
    static const u32 D61[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000000,0x286F9FED,0x00000000,0x286F9FEE,0x00000028,0x286F9FEF,0x00000000,0x286F9FF0,0x00000000,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C61 = { D61, 8 };
    static const u32 D62[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000000,0x286F9FED,0x00000000,0x286F9FEE,0x00000000,0x286F9FEF,0x00000028,0x286F9FF0,0x00000000,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C62 = { D62, 8 };
    static const u32 D63[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000000,0x286F9FED,0x00000000,0x286F9FEE,0x00000000,0x286F9FEF,0x00000000,0x286F9FF0,0x00000028,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C63 = { D63, 8 };
    static const u32 D64[] = {0xC0000000,0x00000258,0x286F9FEC,0x00000010,0x286F9FED,0x0000000A,0x286F9FEE,0x0000000A,0x286F9FEF,0x0000000A,0x286F9FF0,0x0000000A,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C64 = { D64, 8 };
    static const u32 D65[] = {0xC0000000,0x00000258,0x286F9FFE,0x0000000A,0x286F9FFF,0x0000000A,0x286FA000,0x0000000A,0xDC000000,0x000000BC,0xD2000000,0x00000000};
    static const Cheat C65 = { D65, 6 };
    static const u32 D66[] = {0x00427BFC,0xE5D0B040,0x00427C04,0xE3CBB004,0x00427C08,0xE38BB008,0x00427C0C,0xEEB09A6B,0x00427C10,0xE5C0B040,0x00427C14,0xE3A0B002,0x00427C1C,0xEA000000,0x0037D788,0xE3C00004,0x0037D78C,0xE3800008,0x0037D790,0xE5CA0040};
    static const Cheat C66 = { D66, 10 };
    static const u32 D67[] = {0x0088FF88,0xE5992078,0x0088FF8C,0xE3520000,0x0088FF90,0x15992074,0x0088FF94,0x15802578,0x0088FF98,0xE5901578,0x0088FF9C,0xE12FFF1E,0x00452764,0xEB10F607};
    static const Cheat C67 = { D67, 7 };
    static const u32 D68[] = {0x0088FCB0,0xE92D000C,0x0088FCB4,0xE5972078,0x0088FCB8,0xE2873A01,0x0088FCBC,0xE5D335A0,0x0088FCC0,0xE3520000,0x0088FCC4,0x1A000001,0x0088FCC8,0xE3530000,0x0088FCCC,0x13A00201,0x0088FCD0,0xE8BD000C,0x0088FCD4,0xE31100F0,0x0088FCD8,0xE58D0074,0x0088FCDC,0xE12FFF1E,0x004525A8,0xEB10F5C0};
    static const Cheat C68 = { D68, 13 };
    static const u32 D69[] = {0x00477D88,0xE1A00000};
    static const Cheat C69 = { D69, 1 };
    static const u32 D70[] = {0x0045BBAC,0xE1A00000};
    static const Cheat C70 = { D70, 1 };
    static const u32 D71[] = {0x0045C1D0,0xEE400A08,0xDD000000,0x00000000,0x0045C1D0,0xEE700AE0,0xD0000000,0x00000000};
    static const Cheat C71 = { D71, 4 };
    static const u32 D72[] = {0x00481748,0xE3A00001};
    static const Cheat C72 = { D72, 1 };
    static const u32 D73[] = {0x00481840,0xE3A03001};
    static const Cheat C73 = { D73, 1 };
    static const u32 D74[] = {0x004AAC08,0xEB0D255C,0x004AAC38,0xEB0D2550,0x004AAC5C,0xEB0D2547,0x004AAC8C,0xEB0D253B};
    static const Cheat C74 = { D74, 4 };
    static const u32 D75[] = {0x0088FFA8,0xE92D4002,0x0088FFAC,0xEBFC8AB8,0x0088FFB0,0xE3500000,0x0088FFB4,0x18BD8002,0x0088FFB8,0xE5890C7C,0x0088FFBC,0xE59D1004,0x0088FFC0,0xE2411014,0x0088FFC4,0xE58D1004,0x0088FFC8,0xE8BD8002,0x0049628C,0xEB0FE745};
    static const Cheat C75 = { D75, 10 };
    static const u32 D76[] = {0x0038C7A8,0xE1A00001};
    static const Cheat C76 = { D76, 1 };
    static const u32 D77[] = {0x0045B474,0xE3A00C27,0x0045B478,0xE280000F};
    static const Cheat C77 = { D77, 2 };
    static const u32 D78[] = {0xDD000000,0x00000040,0x00458B6C,0xE3A00001,0xD0000000,0x00000000,0xDD000000,0x00000080,0x00458B6C,0xEB0D4F06,0xD0000000,0x00000000};
    static const Cheat C78 = { D78, 6 };
    static const u32 D79[] = {0xD3000000,0x08000000,0x00731400,0x000000FF,0xD2000000,0x00000000};
    static const Cheat C79 = { D79, 3 };
    static const u32 D80[] = {0x0088FD18,0xE92D000C,0x0088FD1C,0xE5972078,0x0088FD20,0xE2873A01,0x0088FD24,0xE5D335A0,0x0088FD28,0xE3520000,0x0088FD2C,0x03530000,0x0088FD30,0x03A00000,0x0088FD34,0xE8BD000C,0x0088FD38,0xE31100F0,0x0088FD3C,0xE12FFF1E,0x004525A4,0xEB10F5DB};
    static const Cheat C80 = { D80, 11 };
    static const u32 D81[] = {0x0088FCB0,0xE92D000C,0x0088FCB4,0xE5972078,0x0088FCB8,0xE2873A01,0x0088FCBC,0xE5D335A0,0x0088FCC0,0xE3520000,0x0088FCC4,0x1A000001,0x0088FCC8,0xE3530000,0x0088FCCC,0x13A00201,0x0088FCD0,0xE8BD000C,0x0088FCD4,0xE31100F0,0x0088FCD8,0xE58D0074,0x0088FCDC,0xE12FFF1E,0x004525A8,0xEB10F5C0};
    static const Cheat C81 = { D81, 13 };
    static const u32 D82[] = {0x60903258,0x00000000,0xB0903258,0x00000000,0xB0000010,0x00000000,0x20000288,0x000000FF,0x20000290,0x0000001E,0xD2000000,0x00000000};
    static const Cheat C82 = { D82, 6 };
    static const u32 D83[] = {0x0088FB98,0xE92D4002,0x0088FB9C,0xE59F001C,0x0088FBA0,0xE5141118,0x0088FBA4,0xE1500001,0x0088FBA8,0x059F000C,0x0088FBAC,0x05840004,0x0088FBB0,0xE3A00001,0x0088FBB4,0x05040034,0x0088FBB8,0xE8BD8002,0x0088FBBC,0x43C80000,0x0088FBC0,0x5F746365,0x00773CBC,0xEB046FB5};
    static const Cheat C83 = { D83, 12 };
    static const u32 D84[] = {0x005492D0,0xE3A01000,0x005492D4,0xE5841008,0x00549338,0xE3A01000,0x0054933C,0xE5841008,0x00549340,0xEAFFFFE4};
    static const Cheat C84 = { D84, 5 };
    static const u32 D85[] = {0xD3000000,0x08000000,0x0071B684,0x7FFFFFFF,0xD2000000,0x00000000};
    static const Cheat C85 = { D85, 3 };
    static const u32 D86[] = {0xD3000000,0x086F9FBC,0xC0000000,0x00000258,0xDC000000,0x00000045,0x00000000,0x00000000,0xFF000000,0x000000FF,0xD8000000,0x00000000,0xDC000000,0x00000076,0xD1000000,0x00000000,0xD0000000,0x00000000,0xD2000000,0x00000000};
    static const Cheat C86 = { D86, 10 };
    static const u32 D87[] = {0x08732658,0x51595058,0x0873265C,0x6E5C4459,0x08732660,0x454E454E,0x18732664,0x00000059};
    static const Cheat C87 = { D87, 4 };
    static const u32 D88[] = {0x08732670,0x6E5C958D,0x18732674,0x0000A493,0x28732676,0x00000000};
    static const Cheat C88 = { D88, 3 };

    void PatchProcess(FwkSettings &settings) {}
    void OnProcessExit(void) {}

    int main(void)
    {
        srand(static_cast<unsigned>(time(nullptr)));

        PluginMenu *menu = new PluginMenu("Yokai Plugin", 1, 4, 0, "妖怪ウォッチ用プラグイン");

        MenuFolder *f0 = new MenuFolder(Color(1, 255, 240) << "映像系コード");
        (*menu) += f0;
        MenuFolder *f1 = new MenuFolder(Color(1, 255, 240) << "時間操作");
        (*f0) += f1;
        (*f1) += Code("朝固定", C0, "");
        (*f1) += Code("昼固定", C1, "");
        (*f1) += Code("夕方固定", C2, "");
        (*f1) += Code("夜固定", C3, "");
        (*f1) += Code("深夜固定", C4, "");
        (*f1) += Code("明け方固定", C5, "");
        (*f1) += Code("で操作", C6, "ボタンを押すと時間が早くなります。");
        (*f1) += Code("カオス", C7, "");
        MenuFolder *f2 = new MenuFolder(Color(1, 255, 240) << "ゲームスピード変更コード");
        (*f0) += f2;
        (*f2) += Code("ゲームスピード通常", C8, "");
        (*f2) += Code("ゲームスピード0.5倍", C9, "");
        (*f2) += Code("ゲームスピード1.5倍", C10, "");
        (*f2) += Code("ゲームスピード2倍", C11, "");
        (*f2) += Code("ゲームスピード2.5倍", C12, "");
        (*f2) += Code("ゲームスピード3倍", C13, "");
        MenuFolder *f3 = new MenuFolder(Color(1, 255, 240) << "UI系コード");
        (*f0) += f3;
        (*f3) += Code("UI大きくなる", C14, "");
        (*f3) += Code("UIサイズリセット", C15, "");
        (*f3) += Code("文字化け", C16, "");
        (*f3) += Code("文字化けリセット", C17, "");
        MenuFolder *f4 = new MenuFolder(Color(1, 255, 240) << "主人公モデル変更");
        (*f0) += f4;
        (*f4) += new MenuEntry("男主人公モデル", nullptr, MaleSelect, "歯車でキャラを選びます。");
        (*f4) += new MenuEntry("女主人公モデル", nullptr, FemaleSelect, "歯車でキャラを選びます。");
        (*f0) += new MenuEntry("ムーンジャンプ", MoonJump, JumpSettings, "十字キー上で上昇、下で下降。歯車で速度変更。");
        MenuEntry *tp = new MenuEntry("座標移動", Teleport, TeleportSettings, "設定したボタン+スライドパッドで移動。歯車でボタンと速度を変更。");
        tp->Hotkeys += Hotkey(Key::B, "移動ボタン");
        (*f0) += tp;
        (*f0) += new MenuEntry("低速落下", SlowFall);
        (*f0) += new MenuEntry("空中歩行", AirWalk, "バスターズ、鬼時間、ゾンビナイトでは使えません。");
        (*f0) += Code("くるくる回転", C18, "で時計回り\nで反時計回り");
        (*f0) += Code("マップ移動", C19, "A+Bで発動\n007266E4の値がマップIDです");
        (*f0) += Code("歩行スピード上昇", C20, "");
        (*f0) += Code("スタミナ無限", C21, "");
        (*f0) += Code("カメラ角度制限解除", C22, "");
        (*f0) += Code("インスタントメッセージ", C23, "");
        (*f0) += Code("60FPS", C24, "");
        (*f0) += Code("カメラ操作", C25, "で拡大で縮小+でリセット");
        (*f0) += Code("ランダムエンティティ引き寄せ", C26, "で発動\n近くにいるランダムなエンティティを引き寄せます");
        MenuFolder *f5 = new MenuFolder(Color(74, 125, 255) << "バトル系コード");
        (*menu) += f5;
        (*f5) += Code("ワンパン", C27, "");
        (*f5) += Code("HP減らない", C28, "");
        (*f5) += Code("必殺無限", C29, "");
        (*f5) += Code("移動後に待機なし", C30, "");
        (*f5) += Code("バトル中妖怪移動無限", C31, "");
        (*f5) += Code("妖怪ブラスター無限に使える", C32, "");
        (*f5) += Code("最大ダメージ65535", C33, "ONにしてからロードを挟んでください。");
        (*f5) += Code("アイテムあげると必ず友達になる", C34, "");
        (*f5) += Code("バトル勝利後アイテム貰える", C35, "START+Lでレアアイテム\nSTART+Rでノーマルアイテムです。\nバトル中以外に押すとクラッシュの可能性あり");
        MenuFolder *f6 = new MenuFolder(Color(228, 133, 76) << "アイテム系コード");
        (*menu) += f6;
        (*f6) += Code("金無限", C36, "");
        (*f6) += Code("JP無限", C37, "");
        (*f6) += Code("WP無限", C38, "");
        (*f6) += Code("アイテム使っても減らない", C39, "");
        (*f6) += Code("食べ物&生き物&装備99個&魂10レベ", C40, "持ち物開くと適応されます");
        MenuFolder *f7 = new MenuFolder(Color(255, 56, 208) << "妖怪情報系コード");
        (*menu) += f7;
        MenuFolder *f8 = new MenuFolder(Color(255, 56, 208) << "ステータス変更コード");
        (*f7) += f8;
        (*f8) += Code("全ステータス65535&レベル255", C41, "");
        (*f8) += Code("全ステータス1000&レベル100", C42, "");
        (*f8) += Code("全ステータス999&レベル99", C43, "");
        (*f8) += Code("全ステータス1&レベル0", C44, "");
        (*f8) += new MenuEntry("レベル変更", nullptr, LevelEdit, "歯車で入力かランダムを選びます。");
        (*f8) += new MenuEntry("ステータス変更", nullptr, StatusEdit, "歯車で入力かランダムを選びます。");
        MenuFolder *f9 = new MenuFolder(Color(255, 56, 208) << "性格変更コード");
        (*f7) += f9;
        (*f9) += Code("超まじめで??", C45, "行動矯正がないので\n一番強いです");
        (*f9) += Code("超まじめで短気", C46, "");
        (*f9) += Code("超まじめでれいせい", C47, "");
        (*f9) += Code("超まじめでしんちょう", C48, "");
        (*f9) += Code("超まじめでやさしい", C49, "");
        (*f9) += Code("超まじめでいらやしい", C50, "");
        (*f9) += Code("超まじめで協力的", C51, "");
        (*f9) += Code("超まじめで荒くれ", C52, "");
        (*f9) += Code("超まじめでずのう的", C53, "");
        (*f9) += Code("超まじめで動じない", C54, "");
        (*f9) += Code("超まじめで情け深い", C55, "");
        (*f9) += Code("超まじめで非道", C56, "");
        (*f9) += Code("超まじめでけんしん的", C57, "");
        MenuFolder *f10 = new MenuFolder(Color(255, 56, 208) << "個体値変更コード");
        (*f7) += f10;
        (*f10) += Code("ご使用前に", C58, "ステータスコードで65535にしたら\nONにしても変わりません。");
        (*f10) += new MenuEntry("個体値変更", nullptr, IvEdit, "歯車で設定します。");
        (*f7) += Code("技レベルMAX", C65, "");
        (*f7) += Code("装備2つ装着可能", C66, "注意\nセーブしたら2つ目に着けた装備が消えます。");
        MenuFolder *f11 = new MenuFolder(Color(223, 228, 1) << "バスターズトレジャー系コード");
        (*menu) += f11;
        (*f11) += Code("体力無限", C67, "");
        (*f11) += Code("ワンパン", C68, "これをONにするとゾンビナイトもワンパンになります。\n(使う前にゾンビナイトのワンパンの説明も\n見てください。)");
        (*f11) += Code("必殺無限", C69, "");
        (*f11) += Code("アイテム無限に使える", C70, "一部使えないものがあります。");
        (*f11) += Code("時間無限", C71, "");
        (*f11) += Code("技クールダウンなし", C72, "");
        (*f11) += Code("技キャンセル可能", C73, "");
        (*f11) += Code("連打状態", C74, "");
        (*f11) += Code("3ステップ攻撃無限", C75, "");
        (*f11) += Code("金貨2枚取ったら祝福の間出てくる", C76, "");
        (*f11) += Code("祝福の間ミニゲーム9999点", C77, "");
        (*f11) += Code("必ず友達チャンス", C78, "上で有効下で無効\n一度に3回まで同時に\n友達チャンスにできる。");
        (*f11) += new MenuEntry("バスターズランク変更", nullptr, RankEdit, "歯車で設定します。");
        MenuFolder *f12 = new MenuFolder(Color(49, 228, 1) << "ゾンビナイト系コード");
        (*menu) += f12;
        (*f12) += Code("体力無限", C80, "");
        (*f12) += Code("ワンパン", C81, "バスターズもワンパンになります。\n注意\nこのコードでボスを倒すと\nドアの鍵を開けられなくなるので、\n座標移動などで突破してください。");
        MenuFolder *f13 = new MenuFolder(Color(176, 176, 176) << "その他、ネタコード");
        (*menu) += f13;
        (*f13) += Code("ガチャ無限", C82, "コードの1Eの部分を変えると\n最大255まで設定できます。");
        (*f13) += Code("魚釣り即釣れる", C83, "");
        (*f13) += Code("妖怪クリーナー即終了、充電満タン", C84, "");
        (*f13) += Code("バトル後経験値変更", C85, "見た目だけです。");
        MenuFolder *f14 = new MenuFolder(Color(255, 255, 255) << "名前");
        (*menu) += f14;
        (*f14) += new MenuEntry("ケータの名前変更", nullptr, KeitaName, "歯車で設定します。");
        (*f14) += new MenuEntry("イナホの名前変更", nullptr, InahoName, "歯車で設定します。");

        menu->OnNewFrame = DrawClock;
        menu->SynchronizeWithFrame(true);
        menu->Run();
        return 0;
    }
}
