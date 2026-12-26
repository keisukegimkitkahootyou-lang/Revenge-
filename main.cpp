// メニューを開いている間だけ、時計・充電・ゲーム名・タイトルIDを表示する
// ゲームのメモリは書き換えません(読み取りと画面描画のみ)
#include <3ds.h>
#include <CTRPluginFramework.hpp>
#include <cstdio>
#include <ctime>
#include <string>

namespace CTRPluginFramework
{
    static std::string g_name;
    static bool g_hasMcu = false;
    static bool g_hasPtmu = false;

    // SMDH(アイコン情報)から正式なゲーム名を読む
    static bool ReadSmdhTitle(u64 tid, std::string &out)
    {
        static const FS_MediaType medias[] = {MEDIATYPE_SD, MEDIATYPE_GAME_CARD, MEDIATYPE_NAND};

        for (FS_MediaType media : medias)
        {
            u32 arc[4] = {(u32)tid, (u32)(tid >> 32), (u32)media, 0};
            u32 file[5] = {0, 0, 2, 0x6E6F6369, 0}; // "icon"
            FS_Path arcPath = {PATH_BINARY, sizeof(arc), arc};
            FS_Path filePath = {PATH_BINARY, sizeof(file), file};
            Handle h;

            if (R_FAILED(FSUSER_OpenFileDirectly(&h, (FS_ArchiveID)0x2345678A,
                    arcPath, filePath, FS_OPEN_READ, 0)))
                continue;

            // 短いタイトル: 日本語(0)、空なら英語(1)
            for (u32 lang = 0; lang < 2; lang++)
            {
                u16 title[0x41] = {0};
                u32 read = 0;
                if (R_FAILED(FSFILE_Read(h, &read, 8 + lang * 0x200, title, 0x80)) || !title[0])
                    continue;

                u8 utf8[0x100] = {0};
                ssize_t len = utf16_to_utf8(utf8, title, sizeof(utf8) - 1);
                if (len <= 0)
                    continue;

                out.assign((const char *)utf8, len);
                for (char &c : out)
                    if (c == '\n')
                        c = ' ';
                FSFILE_Close(h);
                return true;
            }
            FSFILE_Close(h);
        }
        return false;
    }

    static std::string BatteryText(void)
    {
        char buf[32];
        u8 level = 0, charging = 0;

        if (g_hasPtmu)
            PTMU_GetBatteryChargeState(&charging);
        const char *mark = charging ? " +" : "";

        if (g_hasMcu && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&level)))
            snprintf(buf, sizeof(buf), "%u%%%s", level, mark);
        else if (g_hasPtmu && R_SUCCEEDED(PTMU_GetBatteryLevel(&level)))
            snprintf(buf, sizeof(buf), "%u/5%s", level, mark);
        else
            snprintf(buf, sizeof(buf), "--");
        return buf;
    }

    // メニュー表示中、毎フレーム呼ばれる
    static void DrawInfo(Time)
    {
        const Screen &top = OSD::GetTopScreen();
        char line[96];

        time_t now = time(nullptr);
        struct tm *t = localtime(&now);

        snprintf(line, sizeof(line), "%02d:%02d:%02d  BAT %s  ID %016llX",
                 t->tm_hour, t->tm_min, t->tm_sec, BatteryText().c_str(),
                 (unsigned long long)Process::GetTitleID());

        top.DrawRect(0, 0, 400, 18, Color::Black);
        top.DrawSysfont(g_name, 6, 1, Color::White);
        top.DrawRect(0, 222, 400, 18, Color::Black);
        top.DrawSysfont(line, 6, 223, Color::White);
    }

    void InstallInfoOverlay(PluginMenu &menu)
    {
        g_hasMcu = R_SUCCEEDED(mcuHwcInit());
        g_hasPtmu = R_SUCCEEDED(ptmuInit());

        if (!ReadSmdhTitle((u64)Process::GetTitleID(), g_name))
            Process::GetName(g_name); // 読めない場合はプロセス名

        menu.OnNewFrame = DrawInfo;
    }
}

namespace CTRPluginFramework
{
    int main(void)
    {
        PluginMenu *menu = new PluginMenu("Info Plugin");

        menu->SynchronizeWithFrame(true);
        InstallInfoOverlay(*menu);
        menu->Run();

        delete menu;
        return 0;
    }
}
