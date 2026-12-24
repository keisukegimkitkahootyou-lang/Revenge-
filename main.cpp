#include <3ds.h>
#include <CTRPluginFramework.hpp>
#include <cstdio>
#include <ctime>

namespace CTRPluginFramework
{
    // ---------- モデル変更 ----------
    struct Model { const char *name; u32 value; };

    static const Model MODELS[] =
    {
        { "ケータ",       0x170A4A26 },
        { "イナホ",       0xBD0382AD },
        { "クマ",         0x765F5108 },
        { "カンチ",       0xCEE3366D },
        { "フミカ",       0x05BFE5C8 },
        { "Mr.ムービン",  0x8865DB96 },
        { "トラック",     0xAFA53B22 },
        { "謎のおじさん", 0x91BC5A7F },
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

        if (Process::Patch(address, MODELS[choice].value))
            entry->Name() = title + ":" + list[choice];
        else
            MessageBox("書き込みに失敗しました")();
    }

    void MaleSelect(MenuEntry *entry)   { SelectModel(entry, 0x003F6400, "男主人公モデル"); }
    void FemaleSelect(MenuEntry *entry) { SelectModel(entry, 0x003F63FC, "女主人公モデル"); }

    // ---------- 移動系 ----------
    static void AddFloat(u32 address, float diff)
    {
        float value = 0.0f;
        if (Process::ReadFloat(address, value))
            Process::WriteFloat(address, value + diff);
    }

    // X/Y/Z は3か所に同じ座標がある
    static void MoveX(float d) { AddFloat(0x089004BC, d); AddFloat(0x0889CD68, d); AddFloat(0x089004FC, d); }
    static void MoveZ(float d) { AddFloat(0x089004C4, d); AddFloat(0x0889CD70, d); AddFloat(0x08900504, d); }

    static Key g_moveKey = Key::B;

    void Teleport(MenuEntry *entry)
    {
        if (!Controller::IsKeyDown(g_moveKey))
            return;

        if (Controller::IsKeyDown(Key::CPadRight)) MoveX(8.0f);
        if (Controller::IsKeyDown(Key::CPadLeft))  MoveX(-8.0f);
        if (Controller::IsKeyDown(Key::CPadUp))    MoveZ(-8.0f);
        if (Controller::IsKeyDown(Key::CPadDown))  MoveZ(8.0f);
    }

    void TeleportKey(MenuEntry *entry)
    {
        static const Key keys[] = { Key::B, Key::A, Key::X, Key::Y, Key::L, Key::R };
        std::vector<std::string> names = { "B", "A", "X", "Y", "L", "R" };

        Keyboard kb("スティックと一緒に押すボタン");
        kb.Populate(names);

        int choice = kb.Open();
        if (choice < 0)
            return;

        g_moveKey = keys[choice];
        entry->Name() = "座標移動:" + names[choice] + "+スティック";
    }

    void MoonJump(MenuEntry *entry)
    {
        if (Controller::IsKeyDown(Key::DPadUp))
        {
            AddFloat(0x089004C0, 21.875f);
            AddFloat(0x0889CD6C, 21.875f);
            AddFloat(0x08900500, 21.875f);
        }
        if (Controller::IsKeyDown(Key::DPadDown))
        {
            AddFloat(0x089004C0, -20.0f);
            AddFloat(0x0889CD6C, -21.875f);
            AddFloat(0x08900500, -20.0f);
        }
    }

    void SlowFall(MenuEntry *entry) { Process::Write32(0x088E52D0, 1); }
    void AirWalk(MenuEntry *entry)  { Process::Write32(0x088E08C4, 1); }

    // ---------- ステータス ----------
    static const u32 YOKAI_BASE  = 0x086F9FBC;
    static const u32 YOKAI_SIZE  = 0xBC;
    static const u32 YOKAI_COUNT = 601;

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

    void LevelEdit(MenuEntry *entry)
    {
        u32 v = 99;
        if (!InputNumber("全妖怪のレベル(0~255)", 255, v))
            return;

        for (u32 i = 0; i < YOKAI_COUNT; i++)
            Process::Write8(YOKAI_BASE + i * YOKAI_SIZE + 0x45, static_cast<u8>(v));
        OSD::Notify("レベルを変更しました");
    }

    void StatusEdit(MenuEntry *entry)
    {
        u32 v = 999;
        if (!InputNumber("全妖怪のステータス(0~65535)", 65535, v))
            return;

        for (u32 i = 0; i < YOKAI_COUNT; i++)
        {
            u32 base = YOKAI_BASE + i * YOKAI_SIZE;
            for (u32 off = 0x54; off <= 0x5C; off += 2)
                Process::Write16(base + off, static_cast<u16>(v));
        }
        OSD::Notify("ステータスを変更しました");
    }

    // ---------- 時計と電池 ----------
    static bool g_ptmu = false;

    static void DrawClock(Time delta)
    {
        char text[48];
        time_t now = time(nullptr);
        struct tm *t = localtime(&now);
        u8 level = 0, charging = 0;

        if (g_ptmu)
        {
            PTMU_GetBatteryLevel(&level);
            PTMU_GetBatteryChargeState(&charging);
        }

        snprintf(text, sizeof(text), "%02d:%02d  BATTERY %u/5%s",
                 t->tm_hour, t->tm_min, (unsigned)level, charging ? " +" : "");
        OSD::GetTopScreen().Draw(text, 8, 4, Color::White, Color::Black);
    }

    void PatchProcess(FwkSettings &settings) {}
    void OnProcessExit(void)
    {
        if (g_ptmu)
            ptmuExit();
    }

    int main(void)
    {
        g_ptmu = R_SUCCEEDED(ptmuInit());

        PluginMenu *menu = new PluginMenu("Yokai Plugin", 1, 2, 0, "妖怪ウォッチ用プラグイン");

        *menu += new MenuEntry("男主人公モデル", nullptr, MaleSelect, "歯車ボタンでキャラを選びます。");
        *menu += new MenuEntry("女主人公モデル", nullptr, FemaleSelect, "歯車ボタンでキャラを選びます。");
        *menu += new MenuEntry("座標移動:B+スティック", Teleport, TeleportKey, "ONで使えます。歯車でボタンを変更。");
        *menu += new MenuEntry("ムーンジャンプ", MoonJump, "十字キー上で上昇、下で下降。");
        *menu += new MenuEntry("低速落下", SlowFall);
        *menu += new MenuEntry("空中歩行", AirWalk, "バスターズ、鬼時間、ゾンビナイトでは使えません。");
        *menu += new MenuEntry("レベル変更", nullptr, LevelEdit, "歯車で数値を入力します。");
        *menu += new MenuEntry("ステータス変更", nullptr, StatusEdit, "歯車で数値を入力します。");

        menu->OnNewFrame = DrawClock;
        menu->SynchronizeWithFrame(true);
        menu->Run();
        delete menu;
        return 0;
    }
}
