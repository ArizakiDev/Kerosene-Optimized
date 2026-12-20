// Kerosene - Credits (0.14.4): everyone named in the README, the third-party notes and the repository's contributors.
#include "kerosene.h"

#include <string>

namespace credits {
namespace {
struct Credit {
    const char* name;
    const char* what;  // translated; with `prs`, a format with one %s
    const char* prs;
};

const Credit kTeam[] = {
    {"ACDevkit", "Creator of Kerosene.", nullptr},
    {"ArizakiDev", "This edition, Kerosene Optimized: the merged pull requests, the releases and Kerosene Launcher.", nullptr},
    {"Axyzt", "Contributor to Kerosene Optimized.", nullptr},
};

const Credit kCode[] = {
    {"xuanwoa", "Translation system and Chinese: %s.", "#15"},
    {"wangziyi12939", "Chinese, Japanese and Korean line wrapping: %s.", "#15"},
    {"NaVAWU", "The addon API: %s.", "#30"},
    {"woxa99", "Vodka, Play as Nearest NPC, Saved Character Looks, Add Cash: %s.", "#20"},
    {"Gamen0ut", "Fuel and keys, profiles, wanted level, heat, key bindings and more: %s.", "#54-#59, #62, #67, #70-#72, #109"},
    {"SixEyedVixen", "Health regeneration and armour: %s.", "#68"},
    {"akarakalp", "Auto Drive, hotkeys and Turkish: %s.", "#94, #92, #51"},
    {"urattems", "French: %s.", "#80"},
    {"Guilherme", "Brazilian Portuguese: %s.", "#73"},
    {"lixiangwuxian", "Criminal Profile: %s.", "#35"},
    {"Kyuhl", "Reveal Map (%s) and the Spooner.", "#48"},
    {"Marek-Codex", "larp keys and Vehicle Mods: %s.", "#49, #23"},
    {"lemonteaau", "No Ragdoll: %s.", "#16"},
    {"dschmidt10", "Character Looks: %s.", "#26"},
    {"nvianin", "Wardrobe for any ped: %s.", "#1"},
    {"arcalone", "Take Off Everything: %s.", "#13"},
    {"atatotata", "Code contributions.", nullptr},
    {"Syarx", "Code contributions.", nullptr},
    {"danialshirali16", "Code contributions.", nullptr},
    {"MaximiliumM", "Code contributions.", nullptr},
    {"baghdady92usa", "Code contributions.", nullptr},
    {"selebate", "Code contributions.", nullptr},
    {"GoodSmarts", "Code contributions.", nullptr},
    {"saucecode", "Code contributions.", nullptr},
    {"Maxello1", "Code contributions.", nullptr},
    {"Daniel210191", "Code contributions.", nullptr},
    {"AC-Storm-YT", "Code contributions.", nullptr},
    {"herabel", "Code contributions.", nullptr},
    {"nathanielpj90-ctrl", "Code contributions.", nullptr},
};

const Credit kReports[] = {
    {"BrianFinch-1", "Report or idea: %s.", "#75"},
    {"Shametal", "Report or idea: %s.", "#25"},
    {"IAmZT90", "Report or idea: %s.", "#76"},
    {"xiaomingwa", "Report or idea: %s.", "#89"},
    {"kleokaye-del", "Report or idea: %s.", "#40"},
    {"0x4D6174", "Report or idea: %s.", "#41"},
    {"joe85", "Report or idea: %s.", "#41"},
    {"gtxyy", "Report or idea: %s.", "#77, #78"},
    {"TreehunterAPP", "Report or idea, on Discord.", nullptr},
    {"A Fluxer community user", "The Reload Plugins key.", nullptr},
};

const Credit kLibraries[] = {
    {"ViceHook (0x000NULL)", "The script hook Kerosene runs on (MIT).", nullptr},
    {"ScriptHook VI NativeDB", "Native names and signatures (CC BY 4.0).", nullptr},
    {"SDL 3", "Controller support in the larp package (zlib).", nullptr},
    {"MinHook (Tsuda Kageyu)", "Linked into ViceHook (BSD).", nullptr},
    {"ViceViewerVI / OpenVI-CE", "Model names (MIT).", nullptr},
    {"gtadb.org", "Map landmark positions (CC BY 4.0).", nullptr},
    {"Open GTA 6 Map (fbritoferreira)", "Map ESP markers (CC BY 4.0).", nullptr},
    {"DurtyFree", "Game data dumps.", nullptr},
    {"Selawik (Microsoft)", "Character widths for the menu text (OFL).", nullptr},
    {"vicerpf", "Archive tool used by the data scripts.", nullptr},
};

const Credit kResearch[] = {
    {"Modmee", "Modmee Character Editor, the method behind Body Shape.", nullptr},
    {"KLVS and Z-ROX", "The research Body Shape is built on.", nullptr},
    {"SixNG (holdmysocks)", "Names of the body controls.", nullptr},
    {"TheoBIET", "OpenVI.", nullptr},
    {"Sweet-Victory", "Protagonist Swap Mod, behind Character Looks.", nullptr},
    {"letilav0", "VISE: vehicles, weapons, fuel and money research.", nullptr},
    {"KillianG", "Money and weapon research.", nullptr},
    {"worldsmithh", "WorldSmith: money, wanted level, fitness and armour research.", nullptr},
    {"ChuangHoward902", "First person view method.", nullptr},
    {"ragetools", "openrage: map blips.", nullptr},
    {"oakboat", "gta6master: keys, relationship and Clear Area.", nullptr},
    {"viper-community", "VIper: ped attributes.", nullptr},
    {"skuza", "Vodka.", nullptr},
    {"LarpCity, larp-amd, MiniXS, larp-dilih", "Emulator sources.", nullptr},
    {"foxhound, kilo-nvidia, darner, Ocean Drive", "Emulator sources.", nullptr},
};

template <size_t N>
int page(const char* title, const Credit (&list)[N]) {
    const int id = ui::create(title);
    for (const Credit& c : list) {
        const std::string what = c.prs ? util::fmt(c.what, c.prs) : std::string(c.what);
        ui::get(id).info(c.name, what);
    }
    return id;
}
}  // namespace

int buildMenu() {
    const int team = page("Team", kTeam);
    const int code = page("Code Contributors", kCode);
    const int reports = page("Reports and Ideas", kReports);
    const int libraries = page("Libraries and Data", kLibraries);
    const int research = page("Research", kResearch);
    const int id = ui::create("Credits");
    ui::get(id)
        .link("Team", team, "Who makes Kerosene and this edition.")
        .link("Code Contributors", code, "Everyone whose code is in Kerosene.")
        .link("Reports and Ideas", reports, "Bug reports and ideas that became features.")
        .link("Libraries and Data", libraries, "What Kerosene is built with.")
        .link("Research", research, "Projects whose findings Kerosene follows.");
    return id;
}
}  // namespace credits
