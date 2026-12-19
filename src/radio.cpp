<<<<<<< HEAD
// Kerosene - Radio (main menu): your own music while you play. The songs in Kerosene\music (mp3, m4a, aac, wav, flac,
// wma, mp4, in folders too) play through Windows' Media Foundation, in vehicles or everywhere, with the car's own radio kept
// quiet meanwhile. Play / pause, songs, volume and shuffle from the menu; Key Bindings can put any of them on a key.
// Source Spotify / Apple Music / Web: instead of the folder, what plays in Spotify, Apple Music or a browser, through Windows' media session
// (MediaApp below).
//
// How it works:
//   - a player thread of its own owns the Media Foundation media engine (audio only) and does every call on it; the UI
//     fiber only says what it wants (playing or not, the volume, a skip) and reads what plays, both under a mutex;
//   - the UI fiber decides whether to play: Radio on, a song in the folder, the game running and in front (its clock
//     moves, as vehicles.cpp reads it), and in a vehicle unless Play is Everywhere. Out of the car or in the pause menu
//     the song pauses and goes on from there;
//   - the car's radio: _SET_ENTITY_RADIO_VOLUME (0x3ABE57D595F9AD3F) on the vehicle you're in, 0 while your music plays
//     in it and back to 1 after (that vehicle, also once you've left it);
//   - the thread holds its own reference to Kerosene.asi (as pads.cpp's HID reader does) and stops once the UI fiber
//     hasn't asked for it for a while or another copy runs the game (a hot reload), so it never outlives the module.
// Settings are rows of the page: Remember Options keeps them between sessions.
#include "kerosene.h"

#include <atomic>
#include <mutex>

#if defined(_WIN32) && defined(_MSC_VER)
#include <mfapi.h>
#include <audiosessiontypes.h>
#include <mfmediaengine.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "shell32.lib")
#define KEROSENE_RADIO_MF 1
#else
#define KEROSENE_RADIO_MF 0
#endif

namespace radio {
namespace {

// ---- what the page holds ------------------------------------------------------------------------------------------
bool g_on = false;           // Radio
int g_volume = 60;           // 0..100
bool g_shuffle = true;
int g_where = 0;             // 0 in vehicles, 1 everywhere
bool g_quietCar = true;      // Silence the Car Radio
bool g_songNotes = true;     // Song Notifications
bool g_outside = true;       // Hear It Outside the Car
float g_range = 35.0f;       // metres until it is gone
bool g_userPaused = false;   // Play / Pause
int g_source = 0;            // 0 the music folder, 1 Spotify / the browser (the app Windows' media keys reach)
int g_page = -1;

// ---- between the UI fiber and the player thread -------------------------------------------------------------------
struct Shared {
    std::mutex mu;
    // wanted (UI fiber)
    bool play = false;
    float volume = 0.6f;
    float gain = 1.0f;       // outside the car: by distance (0..1)
    float balance = 0.0f;    // outside the car: left -1 .. right 1, from where the car is on screen
    int source = 0;          // g_source
    std::string app;         // Spotify / the browser: the app playing (Windows' name for it)
    bool shuffle = true;
    int skip = 0;            // +1 next, -1 previous (added up until the thread takes them)
    bool rescan = false;
    // what plays (player thread)
    std::wstring folder;     // Kerosene\music
    int songs = 0;
    std::string title, artist;
    double pos = 0, len = 0;
    unsigned seq = 0;        // changes with every new song
    bool playing = false;
    std::string error;       // the last song that wouldn't play
    std::vector<std::string> logs;  // the player thread's log lines, written by the UI fiber (util::log is the fiber's)
};
Shared g_sh;
std::atomic<bool> g_running{false}, g_failedStart{false};
std::atomic<unsigned long long> g_wanted{0};  // GetTickCount64 of the UI fiber's last tick that wanted the thread

void logLater(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (g_sh.logs.size() < 50) g_sh.logs.push_back(line);
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

#if KEROSENE_RADIO_MF
// ---- the player thread ----------------------------------------------------------------------------------------------
std::atomic<int> g_event{0};  // the media engine's last event the thread cares about (1 ended, 2 error, 3 can play)

class Notify : public IMFMediaEngineNotify {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *out = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++m_refs; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG r = --m_refs;
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_ENDED) g_event = 1;
        else if (event == MF_MEDIA_ENGINE_EVENT_ERROR) g_event = 2;
        else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY) g_event = 3;
        return S_OK;
    }

private:
    std::atomic<ULONG> m_refs{1};
};

bool isSong(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot + 1);
    for (auto& c : ext) c = wchar_t(towlower(c));
    return ext == L"mp3" || ext == L"m4a" || ext == L"aac" || ext == L"wav" || ext == L"flac" || ext == L"wma" ||
           ext == L"mp4";  // a video file: only its sound plays (the engine is audio only)
}

void scan(const std::wstring& dir, std::vector<std::wstring>& out, int depth) {
    if (depth > 4 || out.size() >= 5000) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) scan(dir + n + L"\\", out, depth + 1);
        else if (isSong(n)) out.push_back(dir + n);
    } while (FindNextFileW(h, &fd) && out.size() < 5000);
    FindClose(h);
}

// Title and artist from the file's tags (Windows' own property handlers), else the file name.
void tags(const std::wstring& path, std::string* title, std::string* artist) {
    title->clear();
    artist->clear();
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&ps))) && ps) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Title, &v)) && v.vt == VT_LPWSTR && v.pwszVal) *title = narrow(v.pwszVal);
        PropVariantClear(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Music_Artist, &v))) {
            PWSTR s = nullptr;
            if (SUCCEEDED(PropVariantToStringAlloc(v, &s)) && s) {
                *artist = narrow(s);
                CoTaskMemFree(s);
            }
        }
        PropVariantClear(&v);
        ps->Release();
    }
    if (title->empty()) {
        std::wstring n = path.substr(path.find_last_of(L'\\') + 1);
        const size_t dot = n.find_last_of(L'.');
        if (dot != std::wstring::npos) n.resize(dot);
        *title = narrow(n);
    }
}

struct Player {
    IMFMediaEngine* engine = nullptr;
    IMFMediaEngineEx* engineEx = nullptr;  // left / right balance (Windows 8 and later)
    std::vector<std::wstring> files;
    std::vector<int> order;   // play order: indexes into files
    int at = -1;              // place in order
    bool shuffle = true;
    bool loaded = false;      // a song is set on the engine
    int failsInRow = 0;
    unsigned seq = 0;
    std::wstring folder;

    void makeOrder() {
        order.resize(files.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        if (shuffle)
            for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(rand()) % i]);
    }

    // A new list from the folder: the song playing keeps going (its place moves with it).
    void rescan() {
        std::vector<std::wstring> now;
        scan(folder, now, 0);
        std::sort(now.begin(), now.end());
        if (now == files) return;
        const std::wstring cur = (at >= 0 && at < int(order.size())) ? files[size_t(order[size_t(at)])] : std::wstring();
        files = std::move(now);
        makeOrder();
        at = -1;
        for (size_t i = 0; i < order.size(); ++i)
            if (files[size_t(order[i])] == cur) at = int(i);
        if (at < 0) loaded = false;
        logLater(util::fmt("radio: %d song(s) in the music folder", int(files.size())));
    }

    bool load(int place) {
        if (order.empty()) return false;
        at = (place % int(order.size()) + int(order.size())) % int(order.size());
        const std::wstring& path = files[size_t(order[size_t(at)])];
        BSTR url = SysAllocString(path.c_str());
        const HRESULT hr = engine->SetSource(url);
        SysFreeString(url);
        loaded = SUCCEEDED(hr);
        std::string t, a;
        tags(path, &t, &a);
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.title = t;
            g_sh.artist = a;
            g_sh.pos = 0;
            g_sh.len = 0;
            g_sh.seq = ++seq;
        }
        return loaded;
    }
};

// ---- Spotify / the browser: the app Windows' media keys reach (its media session) ----------------------------------
// Windows.Media.Control: the session Windows shows in its media flyout (Spotify, YouTube in a browser, ...). It plays
// when you get in (and pauses when you get out, the pause menu, Alt+Tab), skips on Next / Previous, and tells the song.
// Only on a change of what we want, so a pause pressed in the app itself holds until the next change. Its volume is
// the app's own in Windows' mixer (Volume and the distance outside the car), put back when it stops.
namespace wmc = winrt::Windows::Media::Control;

struct MediaApp {
    wmc::GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    bool failed = false;
    int lastWant = -1;          // -1 not yet
    unsigned long long nextInfo = 0, nextVol = 0;
    std::string seen;           // title|artist last told
    unsigned seq = 1000000;
    float lastVol = -1.0f;
    std::vector<std::pair<DWORD, float>> before;  // processes whose volume we changed: their volume before

    wmc::GlobalSystemMediaTransportControlsSession session() {
        if (failed) return nullptr;
        try {
            if (!mgr) mgr = wmc::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            return mgr.GetCurrentSession();
        } catch (...) {
            failed = true;
            logLater("radio: Windows' media sessions can't be read");
            return nullptr;
        }
    }

    // Every audio session of the processes whose name the app's id holds ("Spotify.exe", "Chrome", "MSEdge").
    template <class Fn> static void eachSession(const std::wstring& appId, Fn fn) {
        std::wstring id = appId;
        for (auto& c : id) c = wchar_t(towlower(c));
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioSessionManager2* sm = nullptr;
        IAudioSessionEnumerator* list = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) &&
            SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) &&
            SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&sm))) &&
            SUCCEEDED(sm->GetSessionEnumerator(&list))) {
            int n = 0;
            list->GetCount(&n);
            for (int i = 0; i < n; ++i) {
                IAudioSessionControl* c = nullptr;
                IAudioSessionControl2* c2 = nullptr;
                ISimpleAudioVolume* v = nullptr;
                DWORD pid = 0;
                if (SUCCEEDED(list->GetSession(i, &c)) && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) &&
                    SUCCEEDED(c2->GetProcessId(&pid)) && pid && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&v)))) {
                    wchar_t path[MAX_PATH];
                    DWORD len = MAX_PATH;
                    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                    if (h && QueryFullProcessImageNameW(h, 0, path, &len)) {
                        std::wstring exe = path;
                        exe = exe.substr(exe.find_last_of(L'\\') + 1);
                        for (auto& ch : exe) ch = wchar_t(towlower(ch));
                        if (exe.size() > 4) exe.resize(exe.size() - 4);  // .exe
                        if (!exe.empty() && id.find(exe) != std::wstring::npos) fn(pid, v);
                    }
                    if (h) CloseHandle(h);
                }
                if (v) v->Release();
                if (c2) c2->Release();
                if (c) c->Release();
            }
        }
        if (list) list->Release();
        if (sm) sm->Release();
        if (dev) dev->Release();
        if (en) en->Release();
    }

    void setVolume(const std::wstring& appId, float vol) {
        eachSession(appId, [&](DWORD pid, ISimpleAudioVolume* v) {
            bool known = false;
            for (const auto& b : before) known = known || b.first == pid;
            if (!known) {
                float was = 1.0f;
                v->GetMasterVolume(&was);
                before.push_back({pid, was});
            }
            v->SetMasterVolume(std::clamp(vol, 0.0f, 1.0f), nullptr);
        });
    }

    // The app's volume back as it was (leaving this source, the thread ending).
    void restoreVolume() {
        if (before.empty()) return;
        auto s = session();
        std::wstring id;
        try { if (s) id = s.SourceAppUserModelId().c_str(); } catch (...) {}
        if (!id.empty())
            eachSession(id, [&](DWORD pid, ISimpleAudioVolume* v) {
                for (const auto& b : before) if (b.first == pid) v->SetMasterVolume(b.second, nullptr);
            });
        before.clear();
        lastVol = -1.0f;
    }

    void step(bool want, int skip, float vol) {
        auto s = session();
        if (!s) {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.app.clear();
            g_sh.playing = false;
            return;
        }
        const unsigned long long t = GetTickCount64();
        try {
            const bool playing = s.GetPlaybackInfo().PlaybackStatus() ==
                                 wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
            if (int(want) != lastWant) {
                lastWant = int(want);
                if (want && !playing) s.TryPlayAsync();
                if (!want && playing) s.TryPauseAsync();
            }
            if (skip > 0) s.TrySkipNextAsync();
            if (skip < 0) s.TrySkipPreviousAsync();
            const std::wstring id = s.SourceAppUserModelId().c_str();
            if (want && t >= nextVol && std::fabs(vol - lastVol) > 0.01f) {
                setVolume(id, vol);
                lastVol = vol;
                nextVol = t + 250;
            }
            std::string title, artist;
            if (t >= nextInfo) {
                nextInfo = t + 1000;
                const auto props = s.TryGetMediaPropertiesAsync().get();
                title = winrt::to_string(props.Title());
                artist = winrt::to_string(props.Artist());
            }
            std::string app = narrow(id);
            const size_t dot = app.rfind(".exe");
            if (dot != std::string::npos && dot + 4 == app.size()) app.resize(dot);
            if (app.find("AppleMusic") != std::string::npos) app = "Apple Music";  // the Store app's id is a long one
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.app = app;
            g_sh.playing = want && playing;
            g_sh.songs = 1;
            g_sh.pos = 0;
            g_sh.len = 0;
            if (!title.empty() && title + "|" + artist != seen) {
                seen = title + "|" + artist;
                g_sh.title = title;
                g_sh.artist = artist;
                g_sh.seq = ++seq;
            }
        } catch (...) {
            // the app closed meanwhile: the next look finds what's there
        }
    }
};

void run(Player& p) {
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        logLater("radio: Media Foundation didn't start");
        return;
    }
    IMFMediaEngineClassFactory* factory = nullptr;
    IMFAttributes* attrs = nullptr;
    Notify* notify = new Notify();
    if (SUCCEEDED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(MFCreateAttributes(&attrs, 2))) {
        attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify);
        attrs->SetUINT32(MF_MEDIA_ENGINE_AUDIO_CATEGORY, AudioCategory_GameMedia);
        factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attrs, &p.engine);
    }
    if (attrs) attrs->Release();
    if (factory) factory->Release();
    if (!p.engine) {
        logLater("radio: Windows' media engine couldn't be made");
        notify->Release();
        MFShutdown();
        return;
    }
    p.engine->QueryInterface(IID_PPV_ARGS(&p.engineEx));
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        p.folder = g_sh.folder;
        p.shuffle = g_sh.shuffle;
    }
    CreateDirectoryW(p.folder.c_str(), nullptr);
    p.rescan();
    unsigned long long nextScan = GetTickCount64() + 10000;
    bool engineMuted = false;
    MediaApp app;
    int lastSource = 0;

    for (;;) {
        Sleep(50);
        const unsigned long long t = GetTickCount64();
        // The UI fiber stopped asking (a loading screen, the game gone): silent; for long, or another copy now: end.
        const unsigned long long quiet = t - g_wanted.load();
        if (instance::otherCopyOwns() || quiet > 60000) break;
        bool play, rescan;
        float volume, balance;
        int skip;
        bool shuffle;
        int source;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            source = g_sh.source;
            play = g_sh.play && quiet < 700;
            volume = g_sh.volume * g_sh.gain;
            balance = g_sh.balance;
            skip = g_sh.skip;
            g_sh.skip = 0;
            rescan = g_sh.rescan;
            g_sh.rescan = false;
            shuffle = g_sh.shuffle;
        }
        // Spotify / the browser: the folder's player stays quiet meanwhile.
        if (source != lastSource) {
            if (lastSource == 1) {
                app.step(false, 0, volume);
                app.restoreVolume();
                app.lastWant = -1;
            }
            if (source == 1 && !p.engine->IsPaused()) p.engine->Pause();
            lastSource = source;
            p.loaded = p.loaded && source == 0;
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.title.clear();
            g_sh.artist.clear();
            g_sh.app.clear();
        }
        if (source == 1) {
            app.step(play, skip, volume);
            continue;
        }
        if (shuffle != p.shuffle) {
            p.shuffle = shuffle;
            const std::wstring cur = (p.at >= 0 && p.at < int(p.order.size())) ? p.files[size_t(p.order[size_t(p.at)])] : std::wstring();
            p.makeOrder();
            for (size_t i = 0; i < p.order.size(); ++i)
                if (p.files[size_t(p.order[i])] == cur) p.at = int(i);
        }
        if (rescan || t >= nextScan) {
            p.rescan();
            nextScan = t + 10000;
        }
        p.engine->SetVolume(volume);
        if (p.engineEx) p.engineEx->SetBalance(balance);

        // Song ended, failed, or a skip asked for.
        const int ev = g_event.exchange(0);
        if (ev == 3) p.failsInRow = 0;
        if (ev == 2) {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.error = g_sh.title;
        }
        if (ev == 2 && ++p.failsInRow >= std::max(3, int(p.files.size()))) {
            p.loaded = false;  // nothing plays: wait for the next rescan or skip
            p.failsInRow = 0;
            p.at = -1;
        } else if (ev == 1 || ev == 2) {
            p.load(p.at + 1);
        }
        if (skip > 0) p.load(p.at + 1);
        if (skip < 0) {
            if (p.loaded && p.engine->GetCurrentTime() > 3.0) p.engine->SetCurrentTime(0.0);
            else p.load(p.at - 1);
        }
        if (play && !p.loaded && !p.files.empty()) p.load(p.at < 0 ? 0 : p.at);

        const bool paused = p.engine->IsPaused() != FALSE;
        if (play && p.loaded && paused) p.engine->Play();
        if ((!play || !p.loaded) && !paused) p.engine->Pause();
        (void)engineMuted;

        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.songs = int(p.files.size());
            g_sh.playing = play && p.loaded;
            if (p.loaded) {
                const double pos = p.engine->GetCurrentTime(), len = p.engine->GetDuration();
                g_sh.pos = pos == pos ? pos : 0;
                g_sh.len = (len == len && len < 1e9) ? len : 0;
            }
            if (p.files.empty()) {
                g_sh.title.clear();
                g_sh.artist.clear();
            }
        }
    }
    if (lastSource == 1) {
        app.step(false, 0, 0.0f);
        app.restoreVolume();
    }
    p.engine->Pause();
    p.engine->Shutdown();
    if (p.engineEx) p.engineEx->Release();
    p.engine->Release();
    p.engine = nullptr;
    notify->Release();
    MFShutdown();
}

DWORD guardedRun(Player& p) {
    __try {
        run(p);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
}

DWORD WINAPI threadMain(void* self) {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    DWORD code = 0;
    {
        Player p;
        code = guardedRun(p);
    }
    if (code) logLater(util::fmt("radio: the player stopped (exception 0x%08lX)", static_cast<unsigned long>(code)));
    if (com) CoUninitialize();
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        g_sh.playing = false;
    }
    g_running.store(false);
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);  // Kerosene.asi unloads now if it was unloaded meanwhile
    return 0;
}

void ensureThread() {
    g_wanted.store(GetTickCount64());
    if (g_running.load() || g_failedStart.load() || instance::otherCopyOwns()) return;
    HMODULE self = nullptr;  // the thread's own reference to Kerosene.asi
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&threadMain), &self)) {
        g_failedStart = true;
        return;
    }
    g_running.store(true);
    HANDLE t = CreateThread(nullptr, 0, threadMain, self, 0, nullptr);
    if (!t) {
        g_running.store(false);
        g_failedStart = true;
        FreeLibrary(self);
        logLater("radio: the player thread couldn't start");
        return;
    }
    CloseHandle(t);
}

void openFolder() {
    std::wstring dir;
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        dir = g_sh.folder;
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    util::notify(r > 32 ? "Radio: the music folder is open on the desktop (Alt+Tab)" : "Radio: Windows couldn't open the music folder");
}
#else  // tests/sim: no sound
void ensureThread() {}
void openFolder() {}
#endif

// ---- the game side (UI fiber) ---------------------------------------------------------------------------------------
constexpr uint64_t kSetEntityRadioVolume = 0x3ABE57D595F9AD3Full;  // _SET_ENTITY_RADIO_VOLUME(entity, volume, bool)
Vehicle g_lastCar{};        // the car your music last played in (heard from outside)
Vehicle g_quietVeh{};       // the vehicle whose radio we turned down
double g_quietAgain = 0.0;  // the game can set it back: again now and then
int g_lastTimer = 0;
int g_stillFrames = 0;      // frames the game's clock hasn't moved: the pause menu
unsigned g_seenSeq = 0;
double g_errorShown = 0.0;

void setCarRadio(const Vehicle& v, float volume) {
    if (game::exists(v)) vh::invoke<void>(kSetEntityRadioVolume, v, volume, FALSE);
}

bool gameFront() {
#if !KEROSENE_RADIO_MF
    return true;
#endif
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

std::string songText() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (g_sh.title.empty()) return "-";
    return g_sh.artist.empty() ? g_sh.title : g_sh.title + " - " + g_sh.artist;
}

std::string mmss(double s) {
    const int t = int(s + 0.5);
    return util::fmt("%d:%02d", t / 60, t % 60);
}

std::string stateText() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (!g_on) return i18n::tr("Off");
    if (g_source == 1 && g_sh.app.empty()) return i18n::tr("Open Spotify, Apple Music or YouTube first");
    if (g_source == 0 && !g_sh.songs) return i18n::tr("No songs");
    if (g_userPaused) return i18n::tr("Paused");
    if (!g_sh.playing) return i18n::tr(g_where == 0 ? "Waiting for a vehicle" : "Waiting");
    if (g_source == 1) return i18n::tr("Playing") + " (" + g_sh.app + ")";
    return g_sh.len > 0 ? i18n::tr("Playing") + " " + mmss(g_sh.pos) + " / " + mmss(g_sh.len) : i18n::tr("Playing");
}

void skip(int dir) {
    if (!g_on) return (void)util::notify("Radio: turn the Radio on first");
    std::lock_guard<std::mutex> lk(g_sh.mu);
    g_sh.skip += dir;
}

void copySettingsLocked() {
    g_sh.volume = std::clamp(g_volume, 0, 100) / 100.0f;
    g_sh.shuffle = g_shuffle;
    g_sh.source = g_source;
}

void pushSettings() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    copySettingsLocked();
}

void build(ui::Menu& m) {
    m.toggle("Radio", &g_on, "Your own music while you play: the songs in Kerosene\\music (mp3, m4a, aac, wav, flac, wma, mp4; "
             "folders too). Any row here can go on a key: Settings > Key Bindings.", [] {
         if (g_on) g_userPaused = false;
     });
    m.list("Source", &g_source, {i18n::tr("Music Folder"), i18n::tr("Spotify / Apple Music / Web")},
           "Music Folder: the songs in Kerosene\\music. Spotify / Apple Music / Web: what plays in Spotify, the Apple Music app or a browser (YouTube, YouTube Music...), started and paused with the car, skipped from here, its volume in Windows' mixer; open it and start a playlist first.", [] { pushSettings(); });
    m.info("Status", "Plays in vehicles (or everywhere, see Play); out of the car and in the pause menu it waits and goes "
           "on from there.", [] { return stateText(); });
    m.info("Now Playing", "From the song's tags, else its file name.", [] { return songText(); });
    m.action("Play / Pause", "Pauses your music, or plays it again.", [] {
         if (!g_on) { g_on = true; g_userPaused = false; return; }
         g_userPaused = !g_userPaused;
     }).val([] { return g_on ? i18n::tr(g_userPaused ? "Paused" : "Playing") : std::string(); });
    m.action("Next Song", "Skips to the next song.", [] { skip(1); });
    m.action("Previous Song", "Back to the previous song (or the start of this one, after 3 seconds).", [] { skip(-1); });
    m.integer("Volume", &g_volume, 0, 100, 5, "%d", "Your music's volume (Windows' own volume for the game counts too).",
              [] { pushSettings(); });
    m.toggle("Shuffle", &g_shuffle, "The songs in a random order; off, by name (folder by folder).", [] { pushSettings(); });
    m.list("Play", &g_where, {i18n::tr("In Vehicles"), i18n::tr("Everywhere")},
           "In Vehicles: your music is the car radio. Everywhere: on foot too.");
    m.toggle("Silence the Car Radio", &g_quietCar, "While your music plays in a vehicle, its own radio is turned down "
             "(back up once your music stops or you get out).");
    m.toggle("Hear It Outside the Car", &g_outside, "Get out and your music goes on from the car, like a car radio: "
             "quieter as you walk away (gone at the range), from its side. With Play: In Vehicles.");
    m.real("Outside Range", &g_range, 10.0f, 100.0f, 5.0f, "%.0f m", "How far from the car you still hear it.");
    m.toggle("Song Notifications", &g_songNotes, "A notification with each new song.");
    m.info("Songs", "Songs found in the music folder (looked at again every 10 seconds).", [] {
         std::lock_guard<std::mutex> lk(g_sh.mu);
         return std::to_string(g_sh.songs);
     });
    m.action("Open Music Folder", "Opens Kerosene\\music on the desktop: put your songs there, they show up in a few "
             "seconds.", [] { openFolder(); });
}

}  // namespace

int buildMenu() {
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        g_sh.folder = util::dataDir() + L"music\\";
    }
    g_page = ui::create("Radio", nullptr);
    ui::get(g_page).rebuild = build;
    return g_page;
}

void tick(double now) {
    if (g_page < 0) return;
    // No per-frame game queries or shared locks while disabled. Stop once on the falling edge.
    static bool wasOn = false;
    if (!g_on) {
        if (!wasOn) return;
        wasOn = false;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.play = false;
            g_sh.skip = 0;
        }
        if (g_quietVeh.valid()) setCarRadio(g_quietVeh, 1.0f);
        g_quietVeh = g_lastCar = Vehicle{};
        g_stillFrames = 0;
        return;
    }
    wasOn = true;
    // The pause menu: the game's clock stands.
    const int timer = MISC::GET_GAME_TIMER();
    g_stillFrames = timer == g_lastTimer ? g_stillFrames + 1 : 0;
    g_lastTimer = timer;
    const bool paused = g_stillFrames >= 3;
    const Vehicle v = game::vehicle();
    const bool inVeh = v.valid() && game::exists(v);
    // Out of the car: your music goes on from it, quieter with the distance and from its side of the screen, as the
    // game's own car radios sound (In Vehicles only; Everywhere plays on foot as in the car).
    if (inVeh) g_lastCar = v;
    float gain = 1.0f, balance = 0.0f;
    bool fromCar = false;
    if (!inVeh && g_where == 0 && g_outside && g_lastCar.valid() && game::exists(g_lastCar)) {
        const Vector3 car = game::coords(g_lastCar), me = game::coords(game::me());
        const float d = game::dist(car, me);
        if (d < g_range) {
            fromCar = true;
            const float k = 1.0f - d / g_range;
            gain = 0.75f * k * k;  // a step outside is quieter than inside, then it fades away
            const Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD(), f = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
            const float dx = car.x - cam.x, dy = car.y - cam.y, len = std::sqrt(dx * dx + dy * dy);
            const float rl = std::sqrt(f.x * f.x + f.y * f.y);
            if (len > 0.5f && rl > 0.01f) balance = std::clamp((dx * f.y - dy * f.x) / (len * rl), -1.0f, 1.0f) * 0.8f;
        }
    } else if (!inVeh && g_lastCar.valid() && !game::exists(g_lastCar)) {
        g_lastCar = Vehicle{};
    }
    const bool want = !g_userPaused && !paused && (g_where == 1 || inVeh || fromCar) && gameFront();
    std::vector<std::string> lines;
    bool playing;
    unsigned seq;
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        lines.swap(g_sh.logs);
        copySettingsLocked();
        g_sh.gain = gain;
        g_sh.balance = balance;
        g_sh.play = want;
        playing = g_sh.playing;
        seq = g_sh.seq;
    }
    ensureThread();
    for (const auto& l : lines) util::log("%s", l.c_str());
    // The car's own radio.
    const Vehicle car = inVeh ? v : g_lastCar;
    const bool quiet = g_quietCar && want && playing && (inVeh || fromCar);
    if (quiet && (car != g_quietVeh || now >= g_quietAgain)) {
        if (g_quietVeh.valid() && car != g_quietVeh) setCarRadio(g_quietVeh, 1.0f);
        setCarRadio(car, 0.0f);
        g_quietVeh = car;
        g_quietAgain = now + 1.0;
    } else if (!quiet && g_quietVeh.valid()) {
        setCarRadio(g_quietVeh, 1.0f);
        g_quietVeh = Vehicle{};
    }
    // A new song.
    if (seq != g_seenSeq) {
        g_seenSeq = seq;
        if (g_songNotes && playing) util::toast("%s: %s", i18n::tr("Now Playing").c_str(), songText().c_str());
    }
    if (g_page >= 0 && ui::isOpen() && ui::currentMenu() == g_page && now > g_errorShown) {
        std::string err;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            err.swap(g_sh.error);
        }
        if (!err.empty()) {
            util::notify(i18n::tr("Radio: Windows can't play %s, skipped").c_str(), err.c_str());
            g_errorShown = now + 3.0;
        }
    }
}

}  // namespace radio
||||||| fa6cc9a
=======
// Kerosene - Radio (main menu): your own music while you play. The songs in Kerosene\music (mp3, m4a, aac, wav, flac,
// wma, mp4, in folders too) play through Windows' Media Foundation, in vehicles or everywhere, with the car's own radio kept
// quiet meanwhile. Play / pause, songs, volume and shuffle from the menu; Key Bindings can put any of them on a key.
// Source Spotify / Browser: instead of the folder, what plays in Spotify or a browser, through Windows' media session
// (MediaApp below).
//
// How it works:
//   - a player thread of its own owns the Media Foundation media engine (audio only) and does every call on it; the UI
//     fiber only says what it wants (playing or not, the volume, a skip) and reads what plays, both under a mutex;
//   - the UI fiber decides whether to play: Radio on, a song in the folder, the game running and in front (its clock
//     moves, as vehicles.cpp reads it), and in a vehicle unless Play is Everywhere. Out of the car or in the pause menu
//     the song pauses and goes on from there;
//   - the car's radio: _SET_ENTITY_RADIO_VOLUME (0x3ABE57D595F9AD3F) on the vehicle you're in, 0 while your music plays
//     in it and back to 1 after (that vehicle, also once you've left it);
//   - the thread holds its own reference to Kerosene.asi (as pads.cpp's HID reader does) and stops once the UI fiber
//     hasn't asked for it for a while or another copy runs the game (a hot reload), so it never outlives the module.
// Settings are rows of the page: Remember Options keeps them between sessions.
#include "kerosene.h"

#include <atomic>
#include <mutex>

#if defined(_WIN32) && defined(_MSC_VER)
#include <mfapi.h>
#include <audiosessiontypes.h>
#include <mfmediaengine.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "shell32.lib")
#define KEROSENE_RADIO_MF 1
#else
#define KEROSENE_RADIO_MF 0
#endif

namespace radio {
namespace {

// ---- what the page holds ------------------------------------------------------------------------------------------
bool g_on = false;           // Radio
int g_volume = 60;           // 0..100
bool g_shuffle = true;
int g_where = 0;             // 0 in vehicles, 1 everywhere
bool g_quietCar = true;      // Silence the Car Radio
bool g_songNotes = true;     // Song Notifications
bool g_outside = true;       // Hear It Outside the Car
float g_range = 35.0f;       // metres until it is gone
bool g_userPaused = false;   // Play / Pause
int g_source = 0;            // 0 the music folder, 1 Spotify / the browser (the app Windows' media keys reach)
int g_page = -1;

// ---- between the UI fiber and the player thread -------------------------------------------------------------------
struct Shared {
    std::mutex mu;
    // wanted (UI fiber)
    bool play = false;
    float volume = 0.6f;
    float gain = 1.0f;       // outside the car: by distance (0..1)
    float balance = 0.0f;    // outside the car: left -1 .. right 1, from where the car is on screen
    int source = 0;          // g_source
    std::string app;         // Spotify / the browser: the app playing (Windows' name for it)
    bool shuffle = true;
    int skip = 0;            // +1 next, -1 previous (added up until the thread takes them)
    bool rescan = false;
    // what plays (player thread)
    std::wstring folder;     // Kerosene\music
    int songs = 0;
    std::string title, artist;
    double pos = 0, len = 0;
    unsigned seq = 0;        // changes with every new song
    bool playing = false;
    std::string error;       // the last song that wouldn't play
    std::vector<std::string> logs;  // the player thread's log lines, written by the UI fiber (util::log is the fiber's)
};
Shared g_sh;
std::atomic<bool> g_running{false}, g_failedStart{false};
std::atomic<unsigned long long> g_wanted{0};  // GetTickCount64 of the UI fiber's last tick that wanted the thread

void logLater(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (g_sh.logs.size() < 50) g_sh.logs.push_back(line);
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

#if KEROSENE_RADIO_MF
// ---- the player thread ----------------------------------------------------------------------------------------------
std::atomic<int> g_event{0};  // the media engine's last event the thread cares about (1 ended, 2 error, 3 can play)

class Notify : public IMFMediaEngineNotify {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *out = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++m_refs; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG r = --m_refs;
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_ENDED) g_event = 1;
        else if (event == MF_MEDIA_ENGINE_EVENT_ERROR) g_event = 2;
        else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY) g_event = 3;
        return S_OK;
    }

private:
    std::atomic<ULONG> m_refs{1};
};

bool isSong(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = name.substr(dot + 1);
    for (auto& c : ext) c = wchar_t(towlower(c));
    return ext == L"mp3" || ext == L"m4a" || ext == L"aac" || ext == L"wav" || ext == L"flac" || ext == L"wma" ||
           ext == L"mp4";  // a video file: only its sound plays (the engine is audio only)
}

void scan(const std::wstring& dir, std::vector<std::wstring>& out, int depth) {
    if (depth > 4 || out.size() >= 5000) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) scan(dir + n + L"\\", out, depth + 1);
        else if (isSong(n)) out.push_back(dir + n);
    } while (FindNextFileW(h, &fd) && out.size() < 5000);
    FindClose(h);
}

// Title and artist from the file's tags (Windows' own property handlers), else the file name.
void tags(const std::wstring& path, std::string* title, std::string* artist) {
    title->clear();
    artist->clear();
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&ps))) && ps) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Title, &v)) && v.vt == VT_LPWSTR && v.pwszVal) *title = narrow(v.pwszVal);
        PropVariantClear(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Music_Artist, &v))) {
            PWSTR s = nullptr;
            if (SUCCEEDED(PropVariantToStringAlloc(v, &s)) && s) {
                *artist = narrow(s);
                CoTaskMemFree(s);
            }
        }
        PropVariantClear(&v);
        ps->Release();
    }
    if (title->empty()) {
        std::wstring n = path.substr(path.find_last_of(L'\\') + 1);
        const size_t dot = n.find_last_of(L'.');
        if (dot != std::wstring::npos) n.resize(dot);
        *title = narrow(n);
    }
}

struct Player {
    IMFMediaEngine* engine = nullptr;
    IMFMediaEngineEx* engineEx = nullptr;  // left / right balance (Windows 8 and later)
    std::vector<std::wstring> files;
    std::vector<int> order;   // play order: indexes into files
    int at = -1;              // place in order
    bool shuffle = true;
    bool loaded = false;      // a song is set on the engine
    int failsInRow = 0;
    unsigned seq = 0;
    std::wstring folder;

    void makeOrder() {
        order.resize(files.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        if (shuffle)
            for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(rand()) % i]);
    }

    // A new list from the folder: the song playing keeps going (its place moves with it).
    void rescan() {
        std::vector<std::wstring> now;
        scan(folder, now, 0);
        std::sort(now.begin(), now.end());
        if (now == files) return;
        const std::wstring cur = (at >= 0 && at < int(order.size())) ? files[size_t(order[size_t(at)])] : std::wstring();
        files = std::move(now);
        makeOrder();
        at = -1;
        for (size_t i = 0; i < order.size(); ++i)
            if (files[size_t(order[i])] == cur) at = int(i);
        if (at < 0) loaded = false;
        logLater(util::fmt("radio: %d song(s) in the music folder", int(files.size())));
    }

    bool load(int place) {
        if (order.empty()) return false;
        at = (place % int(order.size()) + int(order.size())) % int(order.size());
        const std::wstring& path = files[size_t(order[size_t(at)])];
        BSTR url = SysAllocString(path.c_str());
        const HRESULT hr = engine->SetSource(url);
        SysFreeString(url);
        loaded = SUCCEEDED(hr);
        std::string t, a;
        tags(path, &t, &a);
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.title = t;
            g_sh.artist = a;
            g_sh.pos = 0;
            g_sh.len = 0;
            g_sh.seq = ++seq;
        }
        return loaded;
    }
};

// ---- Spotify / the browser: the app Windows' media keys reach (its media session) ----------------------------------
// Windows.Media.Control: the session Windows shows in its media flyout (Spotify, YouTube in a browser, ...). It plays
// when you get in (and pauses when you get out, the pause menu, Alt+Tab), skips on Next / Previous, and tells the song.
// Only on a change of what we want, so a pause pressed in the app itself holds until the next change. Its volume is
// the app's own in Windows' mixer (Volume and the distance outside the car), put back when it stops.
namespace wmc = winrt::Windows::Media::Control;

struct MediaApp {
    wmc::GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    bool failed = false;
    int lastWant = -1;          // -1 not yet
    unsigned long long nextInfo = 0, nextVol = 0;
    std::string seen;           // title|artist last told
    unsigned seq = 1000000;
    float lastVol = -1.0f;
    std::vector<std::pair<DWORD, float>> before;  // processes whose volume we changed: their volume before

    wmc::GlobalSystemMediaTransportControlsSession session() {
        if (failed) return nullptr;
        try {
            if (!mgr) mgr = wmc::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            return mgr.GetCurrentSession();
        } catch (...) {
            failed = true;
            logLater("radio: Windows' media sessions can't be read");
            return nullptr;
        }
    }

    // Every audio session of the processes whose name the app's id holds ("Spotify.exe", "Chrome", "MSEdge").
    template <class Fn> static void eachSession(const std::wstring& appId, Fn fn) {
        std::wstring id = appId;
        for (auto& c : id) c = wchar_t(towlower(c));
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioSessionManager2* sm = nullptr;
        IAudioSessionEnumerator* list = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) &&
            SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) &&
            SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&sm))) &&
            SUCCEEDED(sm->GetSessionEnumerator(&list))) {
            int n = 0;
            list->GetCount(&n);
            for (int i = 0; i < n; ++i) {
                IAudioSessionControl* c = nullptr;
                IAudioSessionControl2* c2 = nullptr;
                ISimpleAudioVolume* v = nullptr;
                DWORD pid = 0;
                if (SUCCEEDED(list->GetSession(i, &c)) && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) &&
                    SUCCEEDED(c2->GetProcessId(&pid)) && pid && SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&v)))) {
                    wchar_t path[MAX_PATH];
                    DWORD len = MAX_PATH;
                    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                    if (h && QueryFullProcessImageNameW(h, 0, path, &len)) {
                        std::wstring exe = path;
                        exe = exe.substr(exe.find_last_of(L'\\') + 1);
                        for (auto& ch : exe) ch = wchar_t(towlower(ch));
                        if (exe.size() > 4) exe.resize(exe.size() - 4);  // .exe
                        if (!exe.empty() && id.find(exe) != std::wstring::npos) fn(pid, v);
                    }
                    if (h) CloseHandle(h);
                }
                if (v) v->Release();
                if (c2) c2->Release();
                if (c) c->Release();
            }
        }
        if (list) list->Release();
        if (sm) sm->Release();
        if (dev) dev->Release();
        if (en) en->Release();
    }

    void setVolume(const std::wstring& appId, float vol) {
        eachSession(appId, [&](DWORD pid, ISimpleAudioVolume* v) {
            bool known = false;
            for (const auto& b : before) known = known || b.first == pid;
            if (!known) {
                float was = 1.0f;
                v->GetMasterVolume(&was);
                before.push_back({pid, was});
            }
            v->SetMasterVolume(std::clamp(vol, 0.0f, 1.0f), nullptr);
        });
    }

    // The app's volume back as it was (leaving this source, the thread ending).
    void restoreVolume() {
        if (before.empty()) return;
        auto s = session();
        std::wstring id;
        try { if (s) id = s.SourceAppUserModelId().c_str(); } catch (...) {}
        if (!id.empty())
            eachSession(id, [&](DWORD pid, ISimpleAudioVolume* v) {
                for (const auto& b : before) if (b.first == pid) v->SetMasterVolume(b.second, nullptr);
            });
        before.clear();
        lastVol = -1.0f;
    }

    void step(bool want, int skip, float vol) {
        auto s = session();
        if (!s) {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.app.clear();
            g_sh.playing = false;
            return;
        }
        const unsigned long long t = GetTickCount64();
        try {
            const bool playing = s.GetPlaybackInfo().PlaybackStatus() ==
                                 wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
            if (int(want) != lastWant) {
                lastWant = int(want);
                if (want && !playing) s.TryPlayAsync();
                if (!want && playing) s.TryPauseAsync();
            }
            if (skip > 0) s.TrySkipNextAsync();
            if (skip < 0) s.TrySkipPreviousAsync();
            const std::wstring id = s.SourceAppUserModelId().c_str();
            if (want && t >= nextVol && std::fabs(vol - lastVol) > 0.01f) {
                setVolume(id, vol);
                lastVol = vol;
                nextVol = t + 250;
            }
            std::string title, artist;
            if (t >= nextInfo) {
                nextInfo = t + 1000;
                const auto props = s.TryGetMediaPropertiesAsync().get();
                title = winrt::to_string(props.Title());
                artist = winrt::to_string(props.Artist());
            }
            std::string app = narrow(id);
            const size_t dot = app.rfind(".exe");
            if (dot != std::string::npos && dot + 4 == app.size()) app.resize(dot);
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.app = app;
            g_sh.playing = want && playing;
            g_sh.songs = 1;
            g_sh.pos = 0;
            g_sh.len = 0;
            if (!title.empty() && title + "|" + artist != seen) {
                seen = title + "|" + artist;
                g_sh.title = title;
                g_sh.artist = artist;
                g_sh.seq = ++seq;
            }
        } catch (...) {
            // the app closed meanwhile: the next look finds what's there
        }
    }
};

void run(Player& p) {
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        logLater("radio: Media Foundation didn't start");
        return;
    }
    IMFMediaEngineClassFactory* factory = nullptr;
    IMFAttributes* attrs = nullptr;
    Notify* notify = new Notify();
    if (SUCCEEDED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(MFCreateAttributes(&attrs, 2))) {
        attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify);
        attrs->SetUINT32(MF_MEDIA_ENGINE_AUDIO_CATEGORY, AudioCategory_GameMedia);
        factory->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attrs, &p.engine);
    }
    if (attrs) attrs->Release();
    if (factory) factory->Release();
    if (!p.engine) {
        logLater("radio: Windows' media engine couldn't be made");
        notify->Release();
        MFShutdown();
        return;
    }
    p.engine->QueryInterface(IID_PPV_ARGS(&p.engineEx));
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        p.folder = g_sh.folder;
        p.shuffle = g_sh.shuffle;
    }
    CreateDirectoryW(p.folder.c_str(), nullptr);
    p.rescan();
    unsigned long long nextScan = GetTickCount64() + 10000;
    bool engineMuted = false;
    MediaApp app;
    int lastSource = 0;

    for (;;) {
        Sleep(50);
        const unsigned long long t = GetTickCount64();
        // The UI fiber stopped asking (a loading screen, the game gone): silent; for long, or another copy now: end.
        const unsigned long long quiet = t - g_wanted.load();
        if (instance::otherCopyOwns() || quiet > 60000) break;
        bool play, rescan;
        float volume, balance;
        int skip;
        bool shuffle;
        int source;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            source = g_sh.source;
            play = g_sh.play && quiet < 700;
            volume = g_sh.volume * g_sh.gain;
            balance = g_sh.balance;
            skip = g_sh.skip;
            g_sh.skip = 0;
            rescan = g_sh.rescan;
            g_sh.rescan = false;
            shuffle = g_sh.shuffle;
        }
        // Spotify / the browser: the folder's player stays quiet meanwhile.
        if (source != lastSource) {
            if (lastSource == 1) {
                app.step(false, 0, volume);
                app.restoreVolume();
                app.lastWant = -1;
            }
            if (source == 1 && !p.engine->IsPaused()) p.engine->Pause();
            lastSource = source;
            p.loaded = p.loaded && source == 0;
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.title.clear();
            g_sh.artist.clear();
            g_sh.app.clear();
        }
        if (source == 1) {
            app.step(play, skip, volume);
            continue;
        }
        if (shuffle != p.shuffle) {
            p.shuffle = shuffle;
            const std::wstring cur = (p.at >= 0 && p.at < int(p.order.size())) ? p.files[size_t(p.order[size_t(p.at)])] : std::wstring();
            p.makeOrder();
            for (size_t i = 0; i < p.order.size(); ++i)
                if (p.files[size_t(p.order[i])] == cur) p.at = int(i);
        }
        if (rescan || t >= nextScan) {
            p.rescan();
            nextScan = t + 10000;
        }
        p.engine->SetVolume(volume);
        if (p.engineEx) p.engineEx->SetBalance(balance);

        // Song ended, failed, or a skip asked for.
        const int ev = g_event.exchange(0);
        if (ev == 3) p.failsInRow = 0;
        if (ev == 2) {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.error = g_sh.title;
        }
        if (ev == 2 && ++p.failsInRow >= std::max(3, int(p.files.size()))) {
            p.loaded = false;  // nothing plays: wait for the next rescan or skip
            p.failsInRow = 0;
            p.at = -1;
        } else if (ev == 1 || ev == 2) {
            p.load(p.at + 1);
        }
        if (skip > 0) p.load(p.at + 1);
        if (skip < 0) {
            if (p.loaded && p.engine->GetCurrentTime() > 3.0) p.engine->SetCurrentTime(0.0);
            else p.load(p.at - 1);
        }
        if (play && !p.loaded && !p.files.empty()) p.load(p.at < 0 ? 0 : p.at);

        const bool paused = p.engine->IsPaused() != FALSE;
        if (play && p.loaded && paused) p.engine->Play();
        if ((!play || !p.loaded) && !paused) p.engine->Pause();
        (void)engineMuted;

        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.songs = int(p.files.size());
            g_sh.playing = play && p.loaded;
            if (p.loaded) {
                const double pos = p.engine->GetCurrentTime(), len = p.engine->GetDuration();
                g_sh.pos = pos == pos ? pos : 0;
                g_sh.len = (len == len && len < 1e9) ? len : 0;
            }
            if (p.files.empty()) {
                g_sh.title.clear();
                g_sh.artist.clear();
            }
        }
    }
    if (lastSource == 1) {
        app.step(false, 0, 0.0f);
        app.restoreVolume();
    }
    p.engine->Pause();
    p.engine->Shutdown();
    if (p.engineEx) p.engineEx->Release();
    p.engine->Release();
    p.engine = nullptr;
    notify->Release();
    MFShutdown();
}

DWORD guardedRun(Player& p) {
    __try {
        run(p);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
}

DWORD WINAPI threadMain(void* self) {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    DWORD code = 0;
    {
        Player p;
        code = guardedRun(p);
    }
    if (code) logLater(util::fmt("radio: the player stopped (exception 0x%08lX)", static_cast<unsigned long>(code)));
    if (com) CoUninitialize();
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        g_sh.playing = false;
    }
    g_running.store(false);
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);  // Kerosene.asi unloads now if it was unloaded meanwhile
    return 0;
}

void ensureThread() {
    g_wanted.store(GetTickCount64());
    if (g_running.load() || g_failedStart.load() || instance::otherCopyOwns()) return;
    HMODULE self = nullptr;  // the thread's own reference to Kerosene.asi
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&threadMain), &self)) {
        g_failedStart = true;
        return;
    }
    g_running.store(true);
    HANDLE t = CreateThread(nullptr, 0, threadMain, self, 0, nullptr);
    if (!t) {
        g_running.store(false);
        g_failedStart = true;
        FreeLibrary(self);
        logLater("radio: the player thread couldn't start");
        return;
    }
    CloseHandle(t);
}

void openFolder() {
    std::wstring dir;
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        dir = g_sh.folder;
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    util::notify(r > 32 ? "Radio: the music folder is open on the desktop (Alt+Tab)" : "Radio: Windows couldn't open the music folder");
}
#else  // tests/sim: no sound
void ensureThread() {}
void openFolder() {}
#endif

// ---- the game side (UI fiber) ---------------------------------------------------------------------------------------
constexpr uint64_t kSetEntityRadioVolume = 0x3ABE57D595F9AD3Full;  // _SET_ENTITY_RADIO_VOLUME(entity, volume, bool)
Vehicle g_lastCar{};        // the car your music last played in (heard from outside)
Vehicle g_quietVeh{};       // the vehicle whose radio we turned down
double g_quietAgain = 0.0;  // the game can set it back: again now and then
int g_lastTimer = 0;
int g_stillFrames = 0;      // frames the game's clock hasn't moved: the pause menu
unsigned g_seenSeq = 0;
double g_errorShown = 0.0;

void setCarRadio(const Vehicle& v, float volume) {
    if (game::exists(v)) vh::invoke<void>(kSetEntityRadioVolume, v, volume, FALSE);
}

bool gameFront() {
#if !KEROSENE_RADIO_MF
    return true;
#endif
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

std::string songText() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (g_sh.title.empty()) return "-";
    return g_sh.artist.empty() ? g_sh.title : g_sh.title + " - " + g_sh.artist;
}

std::string mmss(double s) {
    const int t = int(s + 0.5);
    return util::fmt("%d:%02d", t / 60, t % 60);
}

std::string stateText() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    if (!g_on) return i18n::tr("Off");
    if (g_source == 1 && g_sh.app.empty()) return i18n::tr("Open Spotify or YouTube first");
    if (g_source == 0 && !g_sh.songs) return i18n::tr("No songs");
    if (g_userPaused) return i18n::tr("Paused");
    if (!g_sh.playing) return i18n::tr(g_where == 0 ? "Waiting for a vehicle" : "Waiting");
    if (g_source == 1) return i18n::tr("Playing") + " (" + g_sh.app + ")";
    return g_sh.len > 0 ? i18n::tr("Playing") + " " + mmss(g_sh.pos) + " / " + mmss(g_sh.len) : i18n::tr("Playing");
}

void skip(int dir) {
    if (!g_on) return (void)util::notify("Radio: turn the Radio on first");
    std::lock_guard<std::mutex> lk(g_sh.mu);
    g_sh.skip += dir;
}

void copySettingsLocked() {
    g_sh.volume = std::clamp(g_volume, 0, 100) / 100.0f;
    g_sh.shuffle = g_shuffle;
    g_sh.source = g_source;
}

void pushSettings() {
    std::lock_guard<std::mutex> lk(g_sh.mu);
    copySettingsLocked();
}

void build(ui::Menu& m) {
    m.toggle("Radio", &g_on, "Your own music while you play: the songs in Kerosene\\music (mp3, m4a, aac, wav, flac, wma, mp4; "
             "folders too). Any row here can go on a key: Settings > Key Bindings.", [] {
         if (g_on) g_userPaused = false;
     });
    m.list("Source", &g_source, {i18n::tr("Music Folder"), i18n::tr("Spotify / Browser")},
           "Music Folder: the songs in Kerosene\\music. Spotify / Browser: what plays in Spotify or a browser (YouTube, "
           "YouTube Music...), started and paused with the car, skipped from here, its volume in Windows' mixer; open it "
           "and start a playlist first.", [] { pushSettings(); });
    m.info("Status", "Plays in vehicles (or everywhere, see Play); out of the car and in the pause menu it waits and goes "
           "on from there.", [] { return stateText(); });
    m.info("Now Playing", "From the song's tags, else its file name.", [] { return songText(); });
    m.action("Play / Pause", "Pauses your music, or plays it again.", [] {
         if (!g_on) { g_on = true; g_userPaused = false; return; }
         g_userPaused = !g_userPaused;
     }).val([] { return g_on ? i18n::tr(g_userPaused ? "Paused" : "Playing") : std::string(); });
    m.action("Next Song", "Skips to the next song.", [] { skip(1); });
    m.action("Previous Song", "Back to the previous song (or the start of this one, after 3 seconds).", [] { skip(-1); });
    m.integer("Volume", &g_volume, 0, 100, 5, "%d", "Your music's volume (Windows' own volume for the game counts too).",
              [] { pushSettings(); });
    m.toggle("Shuffle", &g_shuffle, "The songs in a random order; off, by name (folder by folder).", [] { pushSettings(); });
    m.list("Play", &g_where, {i18n::tr("In Vehicles"), i18n::tr("Everywhere")},
           "In Vehicles: your music is the car radio. Everywhere: on foot too.");
    m.toggle("Silence the Car Radio", &g_quietCar, "While your music plays in a vehicle, its own radio is turned down "
             "(back up once your music stops or you get out).");
    m.toggle("Hear It Outside the Car", &g_outside, "Get out and your music goes on from the car, like a car radio: "
             "quieter as you walk away (gone at the range), from its side. With Play: In Vehicles.");
    m.real("Outside Range", &g_range, 10.0f, 100.0f, 5.0f, "%.0f m", "How far from the car you still hear it.");
    m.toggle("Song Notifications", &g_songNotes, "A notification with each new song.");
    m.info("Songs", "Songs found in the music folder (looked at again every 10 seconds).", [] {
         std::lock_guard<std::mutex> lk(g_sh.mu);
         return std::to_string(g_sh.songs);
     });
    m.action("Open Music Folder", "Opens Kerosene\\music on the desktop: put your songs there, they show up in a few "
             "seconds.", [] { openFolder(); });
}

}  // namespace

int buildMenu() {
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        g_sh.folder = util::dataDir() + L"music\\";
    }
    g_page = ui::create("Radio", nullptr);
    ui::get(g_page).rebuild = build;
    return g_page;
}

void tick(double now) {
    if (g_page < 0) return;
    // No per-frame game queries or shared locks while disabled. Stop once on the falling edge.
    static bool wasOn = false;
    if (!g_on) {
        if (!wasOn) return;
        wasOn = false;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            g_sh.play = false;
            g_sh.skip = 0;
        }
        if (g_quietVeh.valid()) setCarRadio(g_quietVeh, 1.0f);
        g_quietVeh = g_lastCar = Vehicle{};
        g_stillFrames = 0;
        return;
    }
    wasOn = true;
    // The pause menu: the game's clock stands.
    const int timer = MISC::GET_GAME_TIMER();
    g_stillFrames = timer == g_lastTimer ? g_stillFrames + 1 : 0;
    g_lastTimer = timer;
    const bool paused = g_stillFrames >= 3;
    const Vehicle v = game::vehicle();
    const bool inVeh = v.valid() && game::exists(v);
    // Out of the car: your music goes on from it, quieter with the distance and from its side of the screen, as the
    // game's own car radios sound (In Vehicles only; Everywhere plays on foot as in the car).
    if (inVeh) g_lastCar = v;
    float gain = 1.0f, balance = 0.0f;
    bool fromCar = false;
    if (!inVeh && g_where == 0 && g_outside && g_lastCar.valid() && game::exists(g_lastCar)) {
        const Vector3 car = game::coords(g_lastCar), me = game::coords(game::me());
        const float d = game::dist(car, me);
        if (d < g_range) {
            fromCar = true;
            const float k = 1.0f - d / g_range;
            gain = 0.75f * k * k;  // a step outside is quieter than inside, then it fades away
            const Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD(), f = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
            const float dx = car.x - cam.x, dy = car.y - cam.y, len = std::sqrt(dx * dx + dy * dy);
            const float rl = std::sqrt(f.x * f.x + f.y * f.y);
            if (len > 0.5f && rl > 0.01f) balance = std::clamp((dx * f.y - dy * f.x) / (len * rl), -1.0f, 1.0f) * 0.8f;
        }
    } else if (!inVeh && g_lastCar.valid() && !game::exists(g_lastCar)) {
        g_lastCar = Vehicle{};
    }
    const bool want = !g_userPaused && !paused && (g_where == 1 || inVeh || fromCar) && gameFront();
    std::vector<std::string> lines;
    bool playing;
    unsigned seq;
    {
        std::lock_guard<std::mutex> lk(g_sh.mu);
        lines.swap(g_sh.logs);
        copySettingsLocked();
        g_sh.gain = gain;
        g_sh.balance = balance;
        g_sh.play = want;
        playing = g_sh.playing;
        seq = g_sh.seq;
    }
    ensureThread();
    for (const auto& l : lines) util::log("%s", l.c_str());
    // The car's own radio.
    const Vehicle car = inVeh ? v : g_lastCar;
    const bool quiet = g_quietCar && want && playing && (inVeh || fromCar);
    if (quiet && (car != g_quietVeh || now >= g_quietAgain)) {
        if (g_quietVeh.valid() && car != g_quietVeh) setCarRadio(g_quietVeh, 1.0f);
        setCarRadio(car, 0.0f);
        g_quietVeh = car;
        g_quietAgain = now + 1.0;
    } else if (!quiet && g_quietVeh.valid()) {
        setCarRadio(g_quietVeh, 1.0f);
        g_quietVeh = Vehicle{};
    }
    // A new song.
    if (seq != g_seenSeq) {
        g_seenSeq = seq;
        if (g_songNotes && playing) util::toast("%s: %s", i18n::tr("Now Playing").c_str(), songText().c_str());
    }
    if (g_page >= 0 && ui::isOpen() && ui::currentMenu() == g_page && now > g_errorShown) {
        std::string err;
        {
            std::lock_guard<std::mutex> lk(g_sh.mu);
            err.swap(g_sh.error);
        }
        if (!err.empty()) {
            util::notify(i18n::tr("Radio: Windows can't play %s, skipped").c_str(), err.c_str());
            g_errorShown = now + 3.0;
        }
    }
}

}  // namespace radio
>>>>>>> up166
