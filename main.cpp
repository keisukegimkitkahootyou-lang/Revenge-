#include <3ds.h>
#include <CTRPluginFramework.hpp>

namespace CTRPluginFramework
{
    static const u32 HERO_ADDR  = 0x003F6400;
    static const u32 HERO_KEITA = 0x170A4A26;
    static const u32 HERO_KUMA  = 0x765F5108;

    static u32 g_hero = HERO_KEITA;

    // チェックON中:選んだ主人公を書き込む
    void HeroApply(MenuEntry *entry)
    {
        u32 now = 0;
        if (Process::Read32(HERO_ADDR, now) && now != g_hero)
            Process::Patch(HERO_ADDR, g_hero);
    }

    // 設定ボタン:ケータ / クマを選ぶ
    void HeroSelect(MenuEntry *entry)
    {
        Keyboard kb("主人公を選んでください");
        std::vector<std::string> list = { "ケータ", "クマ" };
        kb.Populate(list);

        int choice = kb.Open();
        if (choice < 0)
            return;

        g_hero = (choice == 0) ? HERO_KEITA : HERO_KUMA;
        entry->Name() = "主人公変更:" + list[choice];
    }

    void PatchProcess(FwkSettings &settings) {}
    void OnProcessExit(void) {}

    int main(void)
    {
        PluginMenu *menu = new PluginMenu("Yokai Plugin", 1, 0, 0, "妖怪ウォッチ用プラグイン");

        *menu += new MenuEntry("主人公変更:ケータ", HeroApply, HeroSelect,
                               "設定ボタンで主人公を選んで、チェックをONにしてください。");

        menu->SynchronizeWithFrame(true);
        menu->Run();
        delete menu;
        return 0;
    }
}
