// Kerosene - Quick Menu: up to ten rows of your choice, one key or pad combo away.
//
// Q (pad: X / square) on any row of the menu puts it on the Quick Menu, or takes it off: an action (Teleport to
// Waypoint), an on/off row (God Mode), a slider or list, or a page (Wardrobe). Its own key and pad combo, picked in
// Menu Settings > Quick Menu, open the menu straight on that page; again closes it. A row there is the row itself:
// it works as on its own page, and a page opens from it (Back comes back to the Quick Menu).
//
// A row is kept by its page's title and its English label (settings.ini, quick_menu_1 .. quick_menu_10 =
// "<page>|<row>"), so it survives new rows and pages in later versions. A row that isn't there right now (a page
// that lists what's near you) stays on the list, marked, until it is back or you take it off.
//
// The idea is from worldsmith by worldsmithh and the worldsmith contributors (GPL-3.0-or-later): its quick menu
// (pull request #63) is by Syarx, who wrote this one for Kerosene.
#include "kerosene.h"

namespace quick {
namespace {
constexpr size_t kMax = 10;
constexpr WORD kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kR3 = 0x0080, kLB = 0x0100, kRB = 0x0200;  // XINPUT_GAMEPAD_* bits

struct Entry {
    std::string menu, row;  // page title and row label, both in English
};
std::vector<Entry> g_entries;
std::vector<int> g_rowEntry;  // the Quick Menu page's rows -> g_entries
int g_page = -1;
int g_key = 0;     // virtual key that opens it; 0: none
WORD g_pad = 0;    // buttons held together that open it; 0: none

const struct { WORD mask; const char* name; } kCombos[] = {
    {0, "Off"},
    {kLB | kDown, "LB + d-pad down"},
    {kRB | kDown, "RB + d-pad down"},
    {kLB | kUp, "LB + d-pad up"},
    {kRB | kUp, "RB + d-pad up"},
    {kR3 | kUp, "R3 + d-pad up"},
    {kR3 | kDown, "R3 + d-pad down"},
    {kR3 | kLeft, "R3 + d-pad left"},
    {kR3 | kRight, "R3 + d-pad right"},
};
const int kKeyChoices[] = {VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_F11, VK_F12,
                           VK_HOME, VK_END, VK_PRIOR, VK_NEXT, VK_DELETE, VK_MULTIPLY, VK_DIVIDE, VK_SUBTRACT,
                           VK_ADD, VK_SCROLL, VK_PAUSE};

// A key Kerosene's hotkeys or the emulator already use can't open the Quick Menu too.
bool keyFree(int vk) {
    if (ui::keyName(vk).empty() || ui::reservedKey(vk, nullptr) || keybinds::keyUsed(vk, -1, nullptr)) return false;
    for (int h = 0; h < int(ui::Hotkey::Count); ++h)
        if (ui::hotkey(ui::Hotkey(h)) == vk) return false;
    return true;
}

// The row a saved entry names; a page that builds its rows on entry is built once per Quick Menu build first, so
// its values are current. Null when the row isn't there now.
// Only on entering the Quick Menu: a refresh while it's open (every action that finishes refreshes the page) reuses
// the pages' rows, whose values are read live anyway. Rebuilding them then (the Wardrobe reads the whole wardrobe)
// held the game's frame right as the action's notification came up.
std::vector<char> g_built;
bool g_refresh = false;  // this build is a refresh of the open Quick Menu
const ui::Item* resolve(const Entry& e) {
    g_built.resize(size_t(ui::menuCount()));
    for (int id = 0; id < ui::menuCount(); ++id) {
        if (id == g_page) continue;
        ui::Menu& m = ui::get(id);
        if (m.title != e.menu) continue;
        if (m.rebuild && !g_built[size_t(id)] && (!g_refresh || m.items.empty())) {
            g_built[size_t(id)] = 1;
            ui::rebuildMenu(id);
        }
        for (const ui::Item& it : ui::get(id).items)
            if (it.key == e.row && it.type != ui::Type::Info) return &it;
    }
    return nullptr;
}

int find(const std::string& menu, const std::string& row) {
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].menu == menu && g_entries[i].row == row) return int(i);
    return -1;
}

std::string shown(const Entry& e) { return i18n::tr(e.row) + " (" + i18n::tr(e.menu) + ")"; }

void build(ui::Menu& m) {
    const double t0 = util::now();
    g_refresh = ui::currentMenu() == g_page;
    g_rowEntry.clear();
    g_built.assign(size_t(ui::menuCount()), 0);
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        if (const ui::Item* it = resolve(e)) {
            m.items.push_back(*it);  // the row itself: same action, value and page
        } else {
            m.info(e.row, "Not on its page right now (it lists what's around you, or it went in an update). Q (pad: X) "
                          "takes it off the Quick Menu.",
                   [] { return i18n::tr("(not here now)"); });
            m.items.back().key.clear();
        }
        g_rowEntry.push_back(int(i));
    }
    if (g_entries.empty())
        m.info("Nothing here yet", "Press Q (pad: X / square) on any row of the menu to add it here, up to ten: actions, "
                                   "on/off rows, sliders or whole pages. Q again takes it off. Set the key or pad combo "
                                   "that opens this page in Menu Settings > Quick Menu.");
    const double ms = (util::now() - t0) * 1000.0;
    if (ms > 30.0) util::log("quick: the Quick Menu took %.0f ms to build (%s)", ms, g_refresh ? "refresh" : "entered");
}
}  // namespace

int page() { return g_page; }
int key() { return g_key; }
WORD padCombo() { return g_pad; }

int buildMenu() {
    g_page = ui::create("Quick Menu");
    ui::get(g_page).rebuild = build;
    ui::get(g_page).remember = false;  // its rows are copies: Remember Options keeps each under its own page
    return g_page;
}

void toggle(int menu, int row) {
    if (menu < 0) return;
    if (menu == g_page) {
        if (row < 0 || row >= int(g_rowEntry.size())) return;
        const Entry e = g_entries[size_t(g_rowEntry[size_t(row)])];
        g_entries.erase(g_entries.begin() + g_rowEntry[size_t(row)]);
        settingsm::save();
        util::notify("Taken off the Quick Menu: %s", shown(e).c_str());
        ui::refresh();
        return;
    }
    ui::Menu& m = ui::get(menu);
    if (row < 0 || row >= int(m.items.size())) return;
    const ui::Item& it = m.items[size_t(row)];
    if (it.type == ui::Type::Info || it.key.empty() || it.target == g_page || m.title.empty()) {
        util::notify("This row can't go on the Quick Menu");
        return;
    }
    const Entry e{m.title, it.key};
    if (int i = find(e.menu, e.row); i >= 0) {
        g_entries.erase(g_entries.begin() + i);
        settingsm::save();
        util::notify("Taken off the Quick Menu: %s", shown(e).c_str());
        return;
    }
    if (g_entries.size() >= kMax) {
        util::notify("The Quick Menu is full (ten rows): take one off first");
        return;
    }
    g_entries.push_back(e);
    settingsm::save();
    if (!g_key && !g_pad)
        util::notify("Added to the Quick Menu: %s. Set its key in Menu Settings > Quick Menu", shown(e).c_str());
    else
        util::notify("Added to the Quick Menu: %s", shown(e).c_str());
}

bool openPressed() {
    if (ui::textInputActive() || ui::capturingKey() || ui::pickingRow()) return false;
    const bool pad = g_pad && ui::padComboPressed(g_pad);
    return pad || (g_key && keyFree(g_key) && ui::keyPressed(g_key));
}

int buildSettings() {
    const int id = ui::create("Quick Menu Settings");
    ui::get(id).rebuild = [](ui::Menu& m) {
        static std::vector<int> keys;
        static int keyIdx = 0, padIdx = 0;
        keys.assign(1, 0);
        for (int vk : kKeyChoices)
            if (vk == g_key || keyFree(vk)) keys.push_back(vk);
        std::vector<std::string> names{"Off"};
        for (size_t i = 1; i < keys.size(); ++i) names.push_back(ui::keyName(keys[i]));
        keyIdx = 0;
        for (size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == g_key) keyIdx = int(i);
        std::vector<std::string> combos;
        padIdx = 0;
        for (size_t i = 0; i < std::size(kCombos); ++i) {
            combos.push_back(kCombos[i].name);
            if (kCombos[i].mask == g_pad) padIdx = int(i);
        }
        m.link("Open Quick Menu", g_page, "Your Quick Menu: up to ten rows you picked with Q (pad: X / square).");
        m.list("Quick Menu Key", &keyIdx, names,
               "The key that opens the menu straight on the Quick Menu (again closes it). Keys Kerosene's hotkeys or "
               "the emulator use aren't offered.",
               [] { g_key = keys[size_t(keyIdx)]; settingsm::save(); });
        m.list("Quick Menu Pad Combo", &padIdx, combos,
               "Buttons held together that open the menu straight on the Quick Menu (again closes it). The game "
               "still sees them when the menu is closed.",
               [] { g_pad = kCombos[size_t(padIdx)].mask; settingsm::save(); });
        m.action("Clear Quick Menu", "Takes every row off the Quick Menu.", [] {
            g_entries.clear();
            settingsm::save();
            util::notify("Quick Menu cleared");
        });
    };
    return id;
}

void readSettings(const util::Ini& ini) {
    g_entries.clear();
    for (size_t i = 1; i <= kMax; ++i) {
        const std::string v = ini.get(util::fmt("quick_menu_%d", int(i)));
        const size_t bar = v.find('|');
        if (bar == std::string::npos || bar == 0 || bar + 1 >= v.size()) continue;
        Entry e{v.substr(0, bar), v.substr(bar + 1)};
        if (find(e.menu, e.row) < 0) g_entries.push_back(std::move(e));
    }
    const std::string k = util::trim(ini.get("quick_menu_key", "off"));
    g_key = util::lower(k) == "off" ? 0 : ui::keyFromName(k);
    g_pad = 0;
    const std::string p = util::lower(util::trim(ini.get("quick_menu_pad", "off")));
    for (const auto& c : kCombos)
        if (util::lower(c.name) == p) g_pad = c.mask;
}

void writeSettings(util::Ini& ini) {
    for (size_t i = 0; i < kMax; ++i)
        ini.set(util::fmt("quick_menu_%d", int(i + 1)), i < g_entries.size() ? g_entries[i].menu + "|" + g_entries[i].row : "");
    ini.set("quick_menu_key", g_key ? ui::keyName(g_key) : "off");
    std::string pad = "off";
    for (const auto& c : kCombos)
        if (c.mask == g_pad) pad = c.name;
    ini.set("quick_menu_pad", pad);
}
}  // namespace quick
