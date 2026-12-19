// Prints the whole menu tree, from the main menu through every link (KEROSENE_SIM_DUMP=1): pages, rows, their kind,
// EXP / N/A / NEW, and where links lead. For reviewing the menu's layout.
#include <cstdlib>
#include "kerosene.h"
#include "streamdeck.h"

#include <cstdio>
#include <functional>
#include <set>

void menuDump() {
    if (const char* mode = getenv("KEROSENE_SIM_DUMP"); mode && std::string(mode) == "streamdeck") {
        // No actions are run. Some contextual rows only exist in the live game.
        for (int id = 0; id < ui::menuCount(); ++id) ui::rebuildMenu(id);
        for (int id = 0; id < ui::menuCount(); ++id) {
            if (ui::get(id).needsLinkContext) continue;
            const auto& page = ui::get(id);
            for (const auto& item : page.items) {
                if (!ui::runnable(item) || item.key.empty()) continue;
                const std::string cells[] = {ui::pageName(id), page.title, item.key, item.label};
                if (std::any_of(std::begin(cells), std::end(cells), [](const auto& cell) {
                    return cell.find_first_of("\t\r\n") != std::string::npos;
                })) continue;
                printf("DECK\t%s\t%s\t%s\t%s", cells[0].c_str(), cells[1].c_str(), cells[2].c_str(), cells[3].c_str());
                if (item.type == ui::Type::Link && item.target >= 0 && item.target < ui::menuCount() && !item.fn && !ui::get(item.target).needsLinkContext)
                    printf("\t%s\t%s", ui::pageName(item.target).c_str(), ui::get(item.target).title.c_str());
                putchar('\n');
                const auto spec = ui::presetSpec(page, item);
                if (!spec.empty()) {
                    printf("DECKPRESET\t%s\t%s\t%s", cells[0].c_str(), cells[1].c_str(), cells[2].c_str());
                    for (const auto& part : spec) printf("\t%s", part.c_str());
                    putchar('\n');
                }
            }
        }
        return;
    }
    std::set<int> seen;
    const char* types[] = {"action", "toggle", "int", "real", "list", "link", "info"};
    std::function<void(int, int)> walk = [&](int id, int depth) {
        if (seen.count(id) || depth > 8) return;
        seen.insert(id);
        ui::rebuildMenu(id);
        const size_t n = ui::get(id).items.size();
        for (size_t i = 0; i < n && i < 60; ++i) {
            const ui::Item it = ui::get(id).items[i];
            const int t = int(it.type);
            std::string to;
            if (it.type == ui::Type::Link && it.target >= 0) to = " -> " + ui::get(it.target).title;
            printf("%*s- %s [%s%s%s]%s\n", depth * 2, "", it.label.c_str(), t >= 0 && t < 7 ? types[t] : "?",
                   it.badge == ui::Badge::Exp ? ",EXP" : it.badge == ui::Badge::NA ? ",N/A" : "", it.newIn ? ",NEW" : "", to.c_str());
            if (const char* d = getenv("KEROSENE_SIM_DUMP"); d && std::string(d) == "desc" && !it.desc.empty())
                printf("DESC\t%s\t%s\t%s\n", ui::get(id).title.c_str(), it.label.c_str(), it.desc.c_str());
            if (it.type == ui::Type::Link && it.target >= 0) {
                if (seen.count(it.target)) printf("%*s  (already listed)\n", depth * 2 + 2, "");
                else walk(it.target, depth + 1);
            }
        }
        if (n > 60) printf("%*s  ... %zu rows in all\n", depth * 2, "", n);
    };
    printf("MAIN MENU\n");
    walk(0, 0);
    printf("pages reached: %zu of %d\n", seen.size(), ui::menuCount());
    for (int i = 0; i < ui::menuCount(); ++i)
        if (!seen.count(i)) printf("  unreached: %s (%zu rows)\n", ui::get(i).title.c_str(), ui::get(i).items.size());
    // Remember Options keys of every row reached (KEROSENE_SIM_DUMP=keys): a reorganization must keep them.
    if (const char* d = getenv("KEROSENE_SIM_DUMP"); d && std::string(d) == "keys")
        remember::eachKey([](const std::string& k) { printf("KEY %s\n", k.c_str()); });
}

// KEROSENE_SIM_DUMP=streamdeck-presets exercises the same UI dispatch used by the Windows bridge.
int deckPresetTest() {
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char* message) {
        printf("%s %s\n", ok ? "PASS" : "FAIL", message);
        ok ? ++passed : ++failed;
    };
    int id = ui::create("Deck preset fixture");
    auto& menu = ui::get(id);
    int cash = 1, applied = -1, level = 1, calls = 0, profile = 0;
    float height = 3.f, jumped = 0.f;
    bool enabled = false;
    menu.list("Amount", &cash, {"1000", "5000"}, "")
        .action("Pay", "", [&] { applied = cash; }).usingPreset("Amount")
        .integer("Level", &level, 1, 5, 1, "%d", "", [&] { ++calls; })
        .toggle("Enabled", &enabled, "", [&] { ++calls; })
        .real("Height", &height, 1.f, 10.f, .5f, "%.1f", "")
        .action("Jump", "", [&] { jumped = height; }).usingPreset("Height")
        .list("Profile", &profile, {"Normal", "Professional"}, "").onEnter([&] { applied = profile; })
        .action("Unavailable", "", [&] { applied = -2; }).usingPreset("Amount").na();
    auto run = [&](int row, const char* kind, const char* v) { return ui::runPreset(id, row, kind, v); };
    ui::testWarnings(true);
    check(run(1,"list","1000") && applied == 0 && cash == 1, "per-key action uses chosen amount and restores trainer selection");
    check(ui::runRow(id,1) && applied == 1, "ordinary key uses trainer amount");
    check(ui::testToasts().empty(), "temporary amount does not announce a change to the trainer selection");
    check(!run(1,"list","removed") && !run(1,"int","1") && applied == 1 && cash == 1, "stale or wrong-kind preset rejected");
    check(run(2,"int","5") && level == 5 && calls == 1, "numeric setting and callback");
    check(!run(2,"int","6") && !run(2,"int","5.0") && level == 5, "invalid integer rejected");
    check(run(3,"toggle","on") && run(3,"toggle","on") && enabled && calls == 2, "force on is idempotent");
    check(run(3,"toggle","off") && !enabled && calls == 3 && !run(3,"toggle","yes"), "force off and invalid toggle");
    check(ui::testToasts() == std::vector<std::string>{"Level: 5", "Enabled: on", "Enabled: off"},
          "numeric and toggle values use normal notifications in command order");
    ui::testWarnings(true);
    check(run(3,"toggle","off") && calls == 3 && ui::testToasts() == std::vector<std::string>{"Enabled: off"},
          "reapplying a switch confirms its value without repeating the callback");
    ui::testWarnings(true);
    check(run(0,"list","1000") && run(0,"list","5000") && !run(0,"list","removed") &&
          ui::testToasts() == std::vector<std::string>{"Amount: 1000", "Amount: 5000"},
          "cycling reports each accepted choice without announcing rejected values");
    ui::testWarnings(true);
    check(run(5,"real","7.5") && jumped == 7.5f && height == 3.f, "temporary float preset is restored");
    check(!run(5,"real","7.3") && !run(5,"real","nan") && !run(5,"real","inf"), "off-step and non-finite floats rejected");
    check(run(4,"real","10") && height == 10.f, "direct float setting persists");
    check(ui::testToasts() == std::vector<std::string>{"Height: 10.0"}, "use the menu's number format");
    ui::testWarnings(true);
    check(run(6,"list","Professional") && profile == 1 && applied == 1, "list with confirmation selects and applies");
    check(!run(7,"list","1000") && applied == 1, "unavailable action keeps both values");
    std::string typed;
    auto prompt = [&] { ui::textInput("test", "", [&](const std::string& v) { typed = v; }); };
    menu.action("Model", "", prompt).withInputPreset()
        .action("Points", "", prompt).withInputPreset(ui::Item::InputPreset::WholeNumber);
    check(run(8,"text"," elegy ") && typed == "elegy" && !ui::textInputActive(), "text preset confirms the ordinary prompt");
    check(run(9,"int","12345") && typed == "12345" && !run(9,"int","-1") && !run(9,"int","2147483648"), "whole-number prompt and bounds");
    check(!run(8,"text",std::string(41,'x').c_str()) && typed == "12345", "oversize input rejected");
    menu.list("Amount", &cash, {"a","b"}, "");
    check(!run(1,"list","1000"), "duplicate selector rejected");
    check(!run(-1,"int","1") && !ui::runPreset(-1,0,"int","1"), "invalid row or page rejected");

    // Exercise the same parser and menu callbacks as a real Stream Deck.
    // The test service has no window or keyboard focus.
    const int home = ui::create("Deck Home", "deck_home");
    const int toggles = ui::create("Deck Controls", "deck_controls");
    int builds = 0, actions = 0;
    bool power = false;
    ui::get(home).action("Keep selection", "", [] {}).link("Controls", toggles, "");
    ui::get(toggles).rebuild = [&](ui::Menu& m) {
        ++builds;
        m.toggle("Power", &power, "").action("Apply", "", [&] { ++actions; })
            .action("Unavailable", "", [&] { ++actions; }).na();
    };
    auto request = [](const std::string& msg) { return streamdeck::simulate(msg); };
    const std::string row = "deck_controls\tDeck Controls\tPower";
    auto press = [&] { return request("run\t" + row) == "OK"; };
    auto off = [&] { return request("preset\t" + row + "\ttoggle\toff") == "OK"; };
    ui::close();
    check(press() && power && !ui::isOpen(), "direct dispatch with no active window");
    ui::open();
    ui::push(home);
    const int selection = ui::selected();
    check(off() && !power && ui::currentMenu() == home && ui::selected() == selection, "preset keeps open page and selection");
    check(press() && power && ui::currentMenu() == home, "toggle from a different page");
    check(request("switches\t" + row + "\tdeck_home\tDeck Home\tMissing").find("\n0\ton") != std::string::npos,
          "live state across pages with the menu open");
    check(request("run\tdeck_controls\tDeck Controls\tApply") == "OK" && actions == 1, "ordinary action with menu open");
    check(request("run\tdeck_controls\tDeck Controls\tUnavailable") != "OK" && actions == 1, "disabled action rejected");
    check(request("run\tdeck_home\tDeck Home\tControls") == "OK" && ui::currentMenu() == toggles, "explicit link can navigate");
    const int visibleBuilds = builds;
    check(off() && !power && builds == visibleBuilds && ui::currentMenu() == toggles, "visible page is not rebuilt by a key");
    ui::textInput("Busy", "", [](const std::string&) {});
    check(!press() && !off() && !power && ui::textInputActive(), "leave text prompt untouched");
    ui::textInputStop();
    check(press() && power, "first press after prompt succeeds");
    ui::pickRow([](int, int) {});
    check(!off() && power && ui::pickingRow(), "leave row picker untouched");
    ui::close();
    ui::captureKey([](int) {});
    check(!press() && power && ui::capturingKey(), "leave key capture untouched");

    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

// ---- the menu tree as JSON (KEROSENE_SIM_DUMP=json, 0.12.0): the website's menu replica is built from this file, so it
// shows the menu exactly as the code builds it (tools/export_menu.sh writes docs/menu.json). Every page reachable from
// the main menu, with each row's English label and description, kind, value (on / off, the list's options and the one
// chosen, a number row's steps), right-hand text, EXP / N/A, NEW (this release series only) and where a link leads. A
// link that sets something up before its page opens (a category, a saved item) gets that page as it is then, its own
// copy (up to 40 per page; past that the first copy is reused).
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace {
std::string jstr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += char(c);
        }
    }
    return o + "\"";
}
std::string fmtNum(const char* fmt, double v, bool isInt) {
    char b[96];
    if (isInt) snprintf(b, sizeof b, fmt && *fmt ? fmt : "%d", int(v));
    else snprintf(b, sizeof b, fmt && *fmt ? fmt : "%.2f", v);
    return b;
}
// The release series the menu's NEW tags belong to ("0.12." for 0.12.x).
std::string series() {
    std::string v = KEROSENE_VERSION_STRING;
    const size_t d = v.find('.', v.find('.') + 1);
    return v.substr(0, d == std::string::npos ? v.find('-') : d + 1);
}
}  // namespace

void menuExportJson(const char* path) {
    const std::string ser = series();
    auto isNew = [&](const char* v) { return v && std::string(v).rfind(ser, 0) == 0; };
    std::map<std::string, std::string> pages;  // id -> JSON
    std::vector<std::string> order;
    std::map<int, std::string> firstId;        // menu id -> the id of its first copy
    std::map<int, int> copies;
    int hotkeysPage = -1;
    for (int i = 0; i < ui::menuCount(); ++i)
        if (ui::get(i).title == "Hotkeys") hotkeysPage = i;
    auto baseId = [&](int id) -> std::string {
        if (id == 0) return "main";
        std::string t = ui::get(id).title;
        if (t == "Settings") return "settings";
        if (t == "Hotkeys") return "hotkeys";
        return "m" + std::to_string(id);
    };
    std::function<std::string(int, bool)> walk = [&](int id, bool ownCopy) -> std::string {
        std::string pid = baseId(id);
        if (firstId.count(id)) {
            if (!ownCopy || copies[id] >= 40) return firstId[id];
            pid += "_" + std::to_string(++copies[id]);
        } else {
            firstId[id] = pid;
            copies[id] = 0;
        }
        if (pages.count(pid)) return pid;
        pages[pid] = "";  // reserved: a link back to it while it's being written
        order.push_back(pid);
        ui::rebuildMenu(id);
        // Copy the rows first: walking a link can rebuild this page (a shared page set up for another item).
        const std::vector<ui::Item> rows = ui::get(id).items;
        const std::string title = ui::get(id).title;
        std::string items;
        for (const ui::Item& it : rows) {
            std::string j = "{\"label\":" + jstr(it.label) + ",\"desc\":" + jstr(it.desc);
            switch (it.type) {
            case ui::Type::Action: j += ",\"type\":\"action\""; break;
            case ui::Type::Toggle: j += ",\"type\":\"toggle\",\"on\":" + std::string(it.b && *it.b ? "true" : "false"); break;
            case ui::Type::Info: j += ",\"type\":\"info\""; break;
            case ui::Type::Link: j += ",\"type\":\"link\""; break;
            default: {  // Int, Float, List: the options as the menu shows them
                std::vector<std::string> vals;
                int cur = 0;
                if (it.type == ui::Type::List) {
                    vals = it.opts;
                    cur = it.i ? std::clamp(*it.i, 0, std::max(0, int(vals.size()) - 1)) : 0;
                } else if (it.type == ui::Type::Int) {
                    const int step = std::max(1, it.istep), n = (it.imax - it.imin) / step + 1;
                    const int at = it.i ? (*it.i - it.imin) / step : 0;
                    const int from = n <= 401 ? 0 : std::clamp(at - 200, 0, n - 401), to = n <= 401 ? n : from + 401;
                    for (int k = from; k < to; ++k) vals.push_back(fmtNum(it.fmt, it.imin + k * step, true));
                    cur = std::clamp(at - from, 0, int(vals.size()) - 1);
                } else {
                    const float step = it.fstep > 0 ? it.fstep : 0.1f;
                    const int n = int((it.fmax - it.fmin) / step + 0.5f) + 1;
                    const int at = it.f ? int((*it.f - it.fmin) / step + 0.5f) : 0;
                    const int from = n <= 401 ? 0 : std::clamp(at - 200, 0, n - 401), to = n <= 401 ? n : from + 401;
                    for (int k = from; k < to; ++k) vals.push_back(fmtNum(it.fmt, it.fmin + k * step, false));
                    cur = std::clamp(at - from, 0, int(vals.size()) - 1);
                }
                if (vals.empty()) vals.push_back("-");
                j += ",\"type\":\"list\",\"values\":[";
                for (size_t k = 0; k < vals.size(); ++k) j += (k ? "," : "") + jstr(vals[k]);
                j += "],\"value\":" + std::to_string(cur);
            }
            }
            if (it.value) {
                const std::string v = it.value();
                if (!v.empty()) j += ",\"info\":" + jstr(v);
            }
            if (it.badge == ui::Badge::Exp) j += ",\"badge\":\"exp\"";
            if (it.badge == ui::Badge::NA) j += ",\"badge\":\"na\"";
            if (isNew(it.newIn)) j += ",\"isNew\":true";
            if (id == hotkeysPage)
                for (int h = 0; h < int(ui::Hotkey::ReloadPlugins); ++h)  // Reload Plugins is ViceHook's key, not one of these
                    if (it.label == ui::hotkeyLabel(ui::Hotkey(h))) j += ",\"hotkey\":" + std::to_string(h);
            if (it.type == ui::Type::Link && it.target >= 0) {
                const bool own = bool(it.fn) && bool(ui::get(it.target).rebuild);
                if (it.fn) it.fn();  // what entering it sets up (a category, a saved item)
                std::string to = walk(it.target, own);
                j += ",\"to\":" + jstr(to);
                if (isNew(ui::get(it.target).newIn)) j += ",\"isNew\":true";
            }
            items += (items.empty() ? "" : ",\n") + j + "}";
        }
        pages[pid] = jstr(pid) + ":{\"title\":" + jstr(title) + ",\"items\":[\n" + items + "]}";
        return pid;
    };
    walk(0, false);
    FILE* f = fopen(path, "w");
    if (!f) { printf("menu json: can't write %s\n", path); return; }
    fprintf(f, "{\"version\":%s,\"pages\":{\n", jstr(KEROSENE_VERSION_STRING).c_str());
    for (size_t i = 0; i < order.size(); ++i) fprintf(f, "%s%s\n", pages[order[i]].c_str(), i + 1 < order.size() ? "," : "");
    fprintf(f, "}}\n");
    fclose(f);
    size_t rows = 0;
    for (auto& [k, v] : pages) rows += std::count(v.begin(), v.end(), '\n');
    printf("menu json: %zu pages, about %zu rows -> %s\n", order.size(), rows, path);
}
