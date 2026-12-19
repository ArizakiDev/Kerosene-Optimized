// Local, versioned Stream Deck interface. All menu access stays on Kerosene's UI fiber.
#include "core.h"
#include "streamdeck.h"

#include <charconv>

namespace streamdeck {
namespace {
#ifdef _WIN32
constexpr wchar_t pipeName[] = LR"(\\.\pipe\Kerosene.StreamDeck.v1)";
constexpr DWORD maxRequest = 4096;
#endif
constexpr size_t chunk = 16;
bool field(const std::string& value) {
    return !value.empty() && value.size() < 800 && value.find_first_of("\t\r\n") == value.npos;
}

int findPage(const std::string& key, const std::string& title) {
    int found = -1;
    for (int id = 0; id < ui::menuCount(); ++id) {
        if (ui::get(id).needsLinkContext || ui::pageName(id) != key || ui::get(id).title != title) continue;
        if (found >= 0) return -1;
        found = id;
    }
    return found;
}

bool editing() {
    return ui::textInputActive() || ui::capturingKey() || ui::pickingRow();
}

bool displayed(int page) {
    return ui::isOpen() && ui::currentMenu() == page;
}

void preparePage(int page) {
    auto& menu = ui::get(page);
    if (menu.prepareBinding) menu.prepareBinding();
    ui::rebuildMenu(page);
}

std::string session() {
#ifdef _WIN32
    static const std::string instance = std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
#else
    static const std::string instance = "sim";
#endif
    return instance + "-" + std::to_string(ui::menuCount());
}

// Use the visible rows as they are. Rebuild independent pages in place,
// without navigating or running any action. findPage excludes pages that
// depend on a particular parent selection.
bool readable(int page, const std::string& key, const std::string& title) {
    if (page < 0) return false;
    if (ui::get(page).rebuild && !displayed(page)) {
        if (editing()) return false;
        ui::rebuildMenu(page);
        return findPage(key, title) == page;
    }
    return true;
}

const char* toggleState(int page, const std::string& key) {
    const ui::Item* match = nullptr;
    for (const auto& item : ui::get(page).items) {
        if (item.key != key) continue;
        if (match) return nullptr;
        match = &item;
    }
    if (!match || match->type != ui::Type::Toggle || !match->b || match->badge == ui::Badge::NA || !field(key))
        return nullptr;
    return *match->b ? "on" : "off";
}

// A single, bounded read for switches on different pages. Reply by index
// because different pages can have identical row names. A missing row is
// unknown. Only copy values out, never retain a pointer across rebuilds.
std::string switches(const std::vector<std::string>& args) {
    if (args.size() < 4 || args.size() > 49 || (args.size() - 1) % 3 != 0)
        return "ERR\tInvalid request";
    for (size_t i = 1; i < args.size(); ++i)
        if (!field(args[i])) return "ERR\tInvalid field";
    std::string reply = "OK\t" + session();
    for (size_t i = 1; i < args.size(); i += 3) {
        bool seen = false;
        for (size_t j = 1; j < i; j += 3)
            if (args[j] == args[i] && args[j + 1] == args[i + 1]) { seen = true; break; }
        if (seen) continue;
        const int page = findPage(args[i], args[i + 1]);
        if (!readable(page, args[i], args[i + 1])) continue;
        for (size_t j = i; j < args.size(); j += 3) {
            if (args[j] != args[i] || args[j + 1] != args[i + 1]) continue;
            if (const char* state = toggleState(page, args[j + 2]))
                reply += "\n" + std::to_string((j - 1) / 3) + "\t" + state;
        }
    }
    return reply;
}

std::string handle(const std::string& request) {
    const auto args = util::split(request, '\t');
    if (args.empty()) return "ERR\tInvalid request";
    if (args.size() == 1 && args[0] == "hello") return "OK\t" + session() + "\tswitches";
    if (args[0] == "switches") return switches(args);
    const bool pages = args[0] == "pages" && args.size() == 2;
    const bool rows = (args[0] == "rows" || args[0] == "peek") && args.size() == 4;
    const bool run = args[0] == "run" && args.size() == 4;
    const bool spec = args[0] == "spec" && args.size() == 4;
    const bool preset = args[0] == "preset" && args.size() == 6;
    const bool states = args[0] == "states" && args.size() >= 4 && args.size() <= 19;
    if (!pages && !rows && !run && !spec && !preset && !states) return "ERR\tInvalid request";
    const int page = pages ? -1 : findPage(args[1], args[2]);
    if (!pages && page < 0) return args[0] == "peek" ? "OK\t-1" : "ERR\tPage unavailable";
    if (states) {
        if (!readable(page, args[1], args[2])) return "OK";
        std::string reply = "OK";
        for (size_t i = 3; i < args.size(); ++i)
            if (const char* state = toggleState(page, args[i])) reply += "\n" + args[i] + "\t" + state;
        return reply;
    }
    if (run || preset || spec) {
        // A device request invokes a menu callback, never a keyboard
        // shortcut. Focus and an open menu are independent of dispatch.
        // Leave active prompts and binding capture in control of input.
        if (!spec && editing()) return "ERR\tFinish the current input or binding first";
        if (!displayed(page)) {
            if (editing() && ui::get(page).rebuild) return "ERR\tPage busy";
            if (!editing()) preparePage(page);
        }
        if (findPage(args[1], args[2]) != page) return "ERR\tPage context changed";
        const auto& items = ui::get(page).items;
        int found = -1;
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].key != args[3] || !ui::runnable(items[i])) continue;
            if (found >= 0) return "ERR\tAmbiguous row";
            found = int(i);
        }
        if (found < 0 || items[found].badge == ui::Badge::NA) return "ERR\tRow unavailable";
        if (spec) {
            std::string reply = "OK";
            for (const auto& part : ui::presetSpec(ui::get(page), items[found])) reply += "\t" + part;
            return reply;
        }
        if (preset) return ui::runPreset(page, found, args[4], args[5]) ? "OK" : "ERR\tPreset unavailable";
        return ui::runRow(page, found) ? "OK" : "ERR\tRow unavailable";
    }
    const auto& raw = args.back();
    size_t start = 0;
    const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), start);
    if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size()) return "ERR\tInvalid offset";
    if (args[0] == "rows" && start == 0 && !displayed(page) && !editing()) preparePage(page);
    if (rows && findPage(args[1], args[2]) != page) return "ERR\tPage context changed";
    const size_t count = pages ? size_t(ui::menuCount()) : ui::get(page).items.size();
    const size_t end = std::min(start, count) + std::min(chunk, count - std::min(start, count));
    std::string out = "OK\t" + std::to_string(end < count ? int(end) : -1);
    for (size_t i = start; i < end; ++i) {
        if (pages && ui::get(int(i)).needsLinkContext) continue;
        if (rows && !ui::runnable(ui::get(page).items[i])) continue;
        const std::string key = pages ? ui::pageName(int(i)) : ui::get(page).items[i].key;
        const auto& label = pages ? ui::get(int(i)).title : ui::get(page).items[i].label;
        if (!field(key) || !field(label)) continue;
        out += "\n" + key + "\t" + label;
        if (rows) {
            const auto& item = ui::get(page).items[i];
            if (item.type == ui::Type::Link && item.target >= 0 && item.target < ui::menuCount() && !item.fn && !ui::get(item.target).needsLinkContext) {
                const auto target = ui::pageName(item.target);
                const auto& title = ui::get(item.target).title;
                if (field(target) && field(title)) out += "\t" + target + "\t" + title;
            }
        }
    }
    return out;
}

#ifdef _WIN32
struct Channel {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    bool connected = false, answered = false;
    ULONGLONG since = 0, next = 0, burstUntil = 0;
    std::string request;
    ~Channel() { if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe); }
    void disconnect() {
        DisconnectNamedPipe(pipe);
        request.clear();
        connected = answered = false;
    }
};
}

void tick() {
    static Channel channel;
    const auto now = GetTickCount64();
    if (now < channel.next) return;
    // A client closes its pipe after each reply. Check for disconnect
    // and the next request promptly during a burst, then return to the
    // idle cadence. Never spin or process two requests in one script tick.
    channel.next = now + (now < channel.burstUntil ? 12 : 40);
    if (channel.pipe == INVALID_HANDLE_VALUE) {
        channel.pipe = CreateNamedPipeW(pipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, maxRequest, 0, nullptr);
        if (channel.pipe == INVALID_HANDLE_VALUE) { channel.next = now + 2000; return; }
    }
    if (!channel.connected) {
        if (!ConnectNamedPipe(channel.pipe, nullptr)) {
            const DWORD err = GetLastError();
            if (err == ERROR_NO_DATA) channel.disconnect();
            if (err != ERROR_PIPE_CONNECTED) return;
        }
        channel.connected = true;
        channel.since = now;
    }
    DWORD available = 0;
    if (!PeekNamedPipe(channel.pipe, nullptr, 0, nullptr, &available, nullptr) || now - channel.since > 3000) {
        channel.disconnect(); return;
    }
    if (!available || channel.answered) return;
    if (available > maxRequest - channel.request.size()) { channel.disconnect(); return; }
    char buffer[maxRequest];
    DWORD read = 0;
    if (!ReadFile(channel.pipe, buffer, available, &read, nullptr)) { channel.disconnect(); return; }
    channel.request.append(buffer, read);
    const auto newline = channel.request.find('\n');
    if (newline == channel.request.npos) return;
    std::string reply = handle(channel.request.substr(0, newline)) + "\n.\n";
    DWORD written = 0;
    if (!WriteFile(channel.pipe, reply.data(), DWORD(reply.size()), &written, nullptr) || written != reply.size()) {
        channel.disconnect(); return;
    }
    channel.answered = true;
    channel.burstUntil = now + 140;
    channel.next = now + 12;
}
}
#else
}  // namespace
void tick() {}
std::string simulate(const std::string& request) { return handle(request); }
}
#endif
