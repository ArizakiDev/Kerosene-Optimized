// Included from vpreview.cpp in its worker namespace. Only immutable copies
// of the selected vehicle cross into the background thread.
namespace owned {
constexpr int W = 1024, H = 512;
constexpr uint64_t schema = 0x2026121700040001ULL;
struct Task {
    std::string key, model;
    scooter::Car car;
    std::wstring folder, game;
};
struct Tile {
    std::string key;
    int id = -1;
    uint64_t used = 0;
};
Tile tiles[12];
std::mutex guard;
std::condition_variable changed;
std::atomic<bool> running{false};
Task pending;
std::string desired, active, failed;
std::wstring folder, gameFolder;
uint64_t stamp = 0, clockId = 0;
double retryAt = 0;
struct FocusState {
    scooter::Identity id{};
    std::string key;
    double since = 0, next = 0;
} focus;
// The generated catalog starts with a sorted index of the part IDs that
// render.mjs consumes. This also covers indirect assemblies and decal kits.
// An old or malformed index falls back to hashing the full record.
std::vector<uint32_t> imageParts;
std::vector<uint32_t> loadImageParts() {
    constexpr char prefix[] = "{\"imageKeys\":\"";
    constexpr size_t limit = 65536 * 8;
    const auto path = folder + L"catalog.json";
    FILE* file = _wfopen(path.c_str(), L"rb");
    if (!file)
        return {};
    std::vector<char> data(sizeof(prefix) + limit);
    const auto bytes = fread(data.data(), 1, data.size(), file);
    fclose(file);
    if (bytes < sizeof(prefix) || std::memcmp(data.data(), prefix, sizeof(prefix) - 1))
        return {};
    size_t i = sizeof(prefix) - 1;
    std::vector<uint32_t> keys;
    while (i < bytes && data[i] != '"') {
        if (bytes - i < 8)
            return {};
        uint32_t key = 0;
        for (int j = 0; j < 8; ++j) {
            const char c = data[i++];
            if (c >= '0' && c <= '9')
                key = key * 16 + c - '0';
            else if (c >= 'a' && c <= 'f')
                key = key * 16 + c - 'a' + 10;
            else
                return {};
        }
        if (!keys.empty() && keys.back() >= key)
            return {};
        keys.push_back(key);
    }
    if (i + 1 >= bytes || data[i] != '"' || data[i + 1] != ',')
        return {};
    return keys;
}
// Do not flash the stock image while an existing disk tile uploads. For an
// uncached vehicle still allow the stock image during the longer first render.
bool awaitingTile(double now) {
    return !focus.key.empty() && now >= focus.since && now - focus.since < .10;
}
bool setup() {
    if (!folder.empty())
        return stamp != 0;
    folder = util::dataDir() + L"ScooterRender\\";
    auto store = findStore(nullptr);
    auto tail = store.find_last_of(L"\\/");
    for (int i = 0; i < 3 && tail != std::wstring::npos; ++i)
        tail = store.find_last_of(L"\\/", tail - 1);
    if (tail == std::wstring::npos)
        return false;
    gameFolder = store.substr(0, tail);
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW((gameFolder + L"\\levels.rpf").c_str(), GetFileExInfoStandard, &a))
        return false;
    if (!util::fileExists(folder + L"render.mjs") || !util::fileExists(folder + L"catalog.json") ||
        !util::fileExists(folder + L"node.exe") || !util::fileExists(folder + L"openrage-cli.exe"))
        return false;
    stamp = schema ^ (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) ^ a.ftLastWriteTime.dwLowDateTime;
    // A renderer or catalog update invalidates disk tiles without touching the old cache.
    for (const wchar_t* name : {L"render.mjs", L"catalog.json"}) {
        if (!GetFileAttributesExW((folder + name).c_str(), GetFileExInfoStandard, &a))
            return false;
        const uint64_t ts = (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
        stamp = (stamp ^ ts ^ a.nFileSizeLow) * 1099511628211ULL;
    }
    imageParts = loadImageParts();
    return stamp != 0;
}
bool readTile(const Task& t, std::vector<uint32_t>& rgba) {
    const auto path = t.folder + L"Cache\\" + util::toWide(t.key) + L".s3d";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f)
        return false;
    rgba.resize(W * H);
    char id[16];
    const bool ok = fread(id, 1, sizeof id, f) == sizeof id && t.key.compare(0, 16, id, 16) == 0 &&
                    fread(rgba.data(), 4, rgba.size(), f) == rgba.size() && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return ok;
}
bool render(const Task& t) {
    // Only hexadecimal IDs, a validated model name and a local game directory
    // are passed. No shell, window, input, network, save folder or game handle.
    auto name = t.folder + L"node.exe";
    std::string parts;
    for (auto id : t.car.parts)
        parts += scooter::hex32(id);
    std::wstring cmd = L"\"" + name + L"\" \"" + t.folder + L"render.mjs\" \"" + t.game + L"\" " +
                       util::toWide(t.key + " " + t.model + " " + scooter::hex64(t.car.id.model) + " " +
                                    scooter::hex32(t.car.type) + " " + parts);
    if (cmd.size() > 24576 || t.game.find(L'"') != std::wstring::npos)
        return false;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(name.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, t.folder.c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    DWORD code = 1;
    // The local helper can finish the atomic write independently on a reload.
    // It never has access to a trainer texture or a runtime pointer.
    for (int i = 0; i < 600 && !g_stop; i++) {
        DWORD wait = WaitForSingleObject(pi.hProcess, 75);
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi.hProcess, &code);
            break;
        }
        if (wait != WAIT_TIMEOUT)
            break;
    }
    CloseHandle(pi.hProcess);
    return code == 0;
}
void run() {
    for (;;) {
        Task t;
        {
            std::unique_lock<std::mutex> lk(guard);
            if (!changed.wait_for(lk, std::chrono::seconds(15), [] { return g_stop || !pending.key.empty(); }) ||
                g_stop) {
                running = false;
                return;
            }
            t = std::move(pending);
            pending = {};
            active = t.key;
        }
        std::vector<uint32_t> pixels;
        bool ok = readTile(t, pixels), cached = ok;
        if (!ok) {
            std::unique_lock<std::mutex> lk(guard);
            // Skip a new render when the user has already scrolled past.
            changed.wait_for(lk, std::chrono::milliseconds(205), [&] { return desired != t.key || g_stop; });
            if (g_stop || desired != t.key) {
                active.clear();
                continue;
            }
            lk.unlock();
            ok = render(t) && readTile(t, pixels);
        }
        if (g_stop) {
            running = false;
            return;
        }
        std::unique_lock<std::mutex> lk(guard);
        active.clear();
        if (g_stop || desired != t.key)
            continue;
        if (ok) {
            Tile* slot = &tiles[0];
            for (auto& q : tiles)
                if (q.used < slot->used)
                    slot = &q;
            // Do not block the frame behind ViceHook uploads, even under GPU pressure.
            int id = slot->id;
            slot->key.clear();
            active = t.key;
            lk.unlock();
            if (!g_stop) {
                if (id < 0) {
                    id = pixtex::create(pixels.data(), W, H);
                    ok = id >= 0;
                } else {
                    const int now = pixtex::update(id, pixels.data(), W, H);  // may be another id (pixtex.cpp)
                    ok = now >= 0;
                    if (ok) id = now;
                }
            } else
                ok = false;
            lk.lock();
            active.clear();
            if (ok) {
                slot->id = id;
                slot->key = t.key;
                slot->used = ++clockId;
            }
        }
        if (!ok) {
            failed = t.key;
            retryAt = util::now() + 20.;
        }
        lk.unlock();
        if (!g_stop)
            util::log("ScooterBros 3D: %s %s [%s]", t.model.c_str(),
                      ok ? (cached ? "cached" : "rendered") : "unavailable", t.key.c_str());
    }
}
DWORD WINAPI thread(LPVOID self) {
    try {
        run();
    } catch (...) {
        std::lock_guard<std::mutex> lk(guard);
        running = false;
        active.clear();
        pending = {};
    }
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);
    return 0;
}
void startThread() {
    if (running || g_stop)
        return;
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&thread), &self))
        return;
    running = true;
    HANDLE h = CreateThread(nullptr, 512 * 1024, thread, self, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) {
        running = false;
        FreeLibrary(self);
    } else
        CloseHandle(h);
}
void cancel() {
    if (!focus.id.model && focus.key.empty())
        return;
    focus = {};
    std::lock_guard<std::mutex> lk(guard);
    desired.clear();
    pending = {};
    changed.notify_all();
}
int lookup(const scooter::Identity& id, const std::string& model, double now) {
    if (!id.valid() || model.empty() || model.size() > 48 ||
        model.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) {
        cancel();
        return -1;
    }
    if (!scooter::same(id, focus.id) || now < focus.since) {
        cancel();
        focus.id = id;
        focus.since = now;
    }
    if (!setup())
        return -1;
    if (now >= focus.next) {
        focus.next = now + .34;
        scooter::Car car;
        if (!scooter::snapshot(readStory, reinterpret_cast<uintptr_t>(getGameBase()), id, car)) {
            focus.next = now + .06;
            if (!focus.key.empty()) {
                focus.key.clear();
                std::lock_guard<std::mutex> lk(guard);
                desired.clear();
                pending = {};
                changed.notify_all();
            }
            return -1;
        }
        focus.key = scooter::imageKey(car, stamp, imageParts);
        std::lock_guard<std::mutex> lk(guard);
        if (desired != focus.key) {
            desired = focus.key;
            pending = {};
            changed.notify_all();
        }
        for (auto& x : tiles)
            if (x.key == desired) {
                x.used = ++clockId;
                return x.id;
            }
        if (failed == desired && now < retryAt)
            return -1;
        if (active != desired && pending.key != desired) {
            pending = {desired, model, std::move(car), folder, gameFolder};
        }
        if (!pending.key.empty()) {
            startThread();
            changed.notify_all();
        }
    } else if (!focus.key.empty()) {
        std::lock_guard<std::mutex> lk(guard);
        for (auto& x : tiles)
            if (x.key == focus.key) {
                x.used = ++clockId;
                return x.id;
            }
    }
    return -1;
}
} // namespace owned
