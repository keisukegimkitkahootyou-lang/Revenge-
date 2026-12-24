#include <3ds.h>
#include <CTRPluginFramework.hpp>

namespace CTRPluginFramework
{
    struct Model { const char *name; u32 value; };

    static const Model MODELS[] =
    {
        { "ケータ",       0x170A4A26 },
        { "クマ",         0x765F5108 },
        { "カンチ",       0xCEE3366D },
        { "フミカ",       0x05BFE5C8 },
        { "Mr.ムービン",  0x8865DB96 },
        { "トラック",     0xAFA53B22 },
        { "謎のおじさん", 0x91BC5A7F },
    };

    // 選んだモデルを1回書き込む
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

    void MaleSelect(MenuEntry *entry)
    {
        SelectModel(entry, 0x003F6400, "男主人公モデル");
    }

    void FemaleSelect(MenuEntry *entry)
    {
        SelectModel(entry, 0x003F63FC, "女主人公モデル");
    }

    void PatchProcess(FwkSettings &settings) {}
    void OnProcessExit(void) {}

    int main(void)
    {
        PluginMenu *menu = new PluginMenu("Yokai Plugin", 1, 1, 0, "妖怪ウォッチ用プラグイン");

        // gameFunc を nullptr にすると、ON/OFFではなく設定だけの項目になる
        *menu += new MenuEntry("男主人公モデル", nullptr, MaleSelect, "歯車ボタンでキャラを選びます。");
        *menu += new MenuEntry("女主人公モデル", nullptr, FemaleSelect, "歯車ボタンでキャラを選びます。");

        menu->SynchronizeWithFrame(true);
        menu->Run();
        delete menu;
        return 0;
    }
}
