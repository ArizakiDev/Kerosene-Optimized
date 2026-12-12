// Kerosene - Favorites: F on an on/off row of the open menu makes it a favorite (F again: not). Main Menu > Favorites
// turns them all on, and again all off (Key Bindings can put that row on a key). Each one is set as if its own row were
// pressed (ui::setToggle), so Favorites has no feature code of its own. A favorite is kept by its page's title and its
// English label (settings.ini: favorites = "<page>|<row>;..."), so it survives a change of language. F is kept from the
// game while the menu is open (pads.cpp addMenuKeys).
#include "kerosene.h"

namespace favorites {
namespace {
struct Entry {
    std::string menu, row;  // page title and row label, in English
};
std::vector<Entry> g_entries;
std::vector<int> g_pageRow;  // the Favorites page's rows -> g_entries (-1: its own rows)
int g_page = -1;

std::wstring iniPath() { return util::dataDir() + L"settings.ini"; }

void save() {
    util::Ini ini;
    ini.load(iniPath());  // keep everything else in settings.ini
    std::string v;
    for (const Entry& e : g_entries) v += (v.empty() ? "" : ";") + e.menu + "|" + e.row;
    ini.set("favorites", v);
    ini.save(iniPath(), nullptr);
}

int find(const std::string& menu, const std::string& row) {
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].menu == menu && g_entries[i].row == row) return int(i);
    return -1;
}

std::string shown(const Entry& e) { return i18n::tr(e.row) + " (" + i18n::tr(e.menu) + ")"; }

// The favorite's row on its own page. A page that fills in its rows when it opens is built first if it never was.
ui::Item* resolve(const Entry& e) {
    for (int id = 0; id < ui::menuCount(); ++id) {
        if (id == g_page || ui::get(id).title != e.menu) continue;
        if (ui::get(id).rebuild && ui::get(id).items.empty()) ui::rebuildMenu(id);
        for (ui::Item& it : ui::get(id).items)
            if (it.type == ui::Type::Toggle && it.b && it.key == e.row) return &it;
    }
    return nullptr;
}

bool allOn() {
    bool any = false;
    for (const Entry& e : g_entries)
        if (const ui::Item* it = resolve(e)) {
            if (!*it->b) return false;
            any = true;
        }
    return any;
}

void setAll(bool on) {
    if (g_entries.empty()) {
        util::notify("No favorites yet: press F on an on/off row of the menu to add it");
        return;
    }
    for (const Entry& e : g_entries)  // found again each time: a row's change code may rebuild a page
        if (ui::Item* it = resolve(e)) ui::setToggle(*it, on);
    util::notify(on ? "Favorites on" : "Favorites off");
}

void star(int menu, int row) {
    Entry e;
    if (menu == g_page && row >= 0 && row < int(g_pageRow.size()) && g_pageRow[size_t(row)] >= 0) {
        e = g_entries[size_t(g_pageRow[size_t(row)])];
    } else if (menu >= 0 && menu != g_page && row >= 0 && row < int(ui::get(menu).items.size())) {
        const ui::Item& it = ui::get(menu).items[size_t(row)];
        if (it.type == ui::Type::Toggle && it.b && !it.key.empty()) e = Entry{ui::get(menu).title, it.key};
    }
    if (e.menu.empty()) {
        util::notify("Only on/off rows can be favorites");
        return;
    }
    const int at = find(e.menu, e.row);
    if (at >= 0) g_entries.erase(g_entries.begin() + at);
    else g_entries.push_back(e);
    util::notify(at >= 0 ? "Taken out of Favorites: %s" : "Added to Favorites: %s", shown(e).c_str());
    save();
    if (menu == g_page) ui::refresh();
}

// A favorite's mark before its label on its own page.
bool marked(int menu, int row) {
    if (g_entries.empty() || menu == g_page) return false;
    const ui::Item& it = ui::get(menu).items[size_t(row)];
    return it.type == ui::Type::Toggle && find(ui::get(menu).title, it.key) >= 0;
}

void build(ui::Menu& m) {
    m.action("All Favorites", "Every favorite below on at once, and again all off. To put it on a key, bind this row in "
                              "Settings > Key Bindings.",
             [] { setAll(!allOn()); })
        .val([] { return i18n::tr(allOn() ? "On" : "Off"); });
    g_pageRow.assign(m.items.size(), -1);
    for (size_t i = 0; i < g_entries.size(); ++i) {
        if (const ui::Item* it = resolve(g_entries[i]))
            m.items.push_back(*it);  // the row itself: it works from here too
        else
            m.info(g_entries[i].row, "Not on its page right now. F takes it out of Favorites.",
                   [] { return i18n::tr("(not here now)"); });
        m.items.back().label = shown(g_entries[i]);
        g_pageRow.push_back(int(i));
    }
    if (g_entries.empty())
        m.info("Nothing here yet", "On any page, press F on an on/off row (God Mode, No Ragdoll, Infinite Ammo, No "
                                   "Reload...) to add it here. F again takes it off.");
}
}  // namespace

void load() {
    util::Ini ini;
    if (!ini.load(iniPath())) return;
    g_entries.clear();
    for (const std::string& part : util::split(ini.get("favorites"), ';')) {
        const size_t bar = part.find('|');
        if (bar != std::string::npos && bar > 0 && bar + 1 < part.size() && find(part.substr(0, bar), part.substr(bar + 1)) < 0)
            g_entries.push_back(Entry{part.substr(0, bar), part.substr(bar + 1)});
    }
}

int buildMenu() {
    g_page = ui::create("Favorites");
    ui::get(g_page).rebuild = build;
    ui::get(g_page).remember = false;  // its rows are copies: Remember Options keeps each under its own page
    ui::rowMarked = marked;
    return g_page;
}

void tick() {
    if (ui::textInputActive() || ui::capturingKey() || ui::pickingRow()) return;
    if (ui::isOpen() && ui::keyPressed(ui::kFavoriteKey)) star(ui::currentMenu(), ui::currentRow());
}
}  // namespace favorites
