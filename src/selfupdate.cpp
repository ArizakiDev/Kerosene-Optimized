// Kerosene - Install Update (Settings > Advanced): the newer release, installed while the game runs.
//
// Only when you press the row, and only when the update check (updates.cpp) found a newer release. A background thread:
//   1. asks GitHub for that release's files (api.github.com/repos/ACDevkit/Kerosene/releases/tags/<tag>);
//   2. downloads the zip for this layer (larp's for larp and Vodka, VIctory / darner's otherwise) and the release's
//      SHA-256 list, and checks the zip against it: a zip that doesn't match installs nothing;
//   3. unpacks it with Windows' own tar.exe (Windows 10 1803 and newer, as update.bat's curl.exe) into
//      %LOCALAPPDATA%\Kerosene\update\live;
//   4. compares the release's ViceHook (mods\ViceHook.dll, and larp's bin\xinput1_4.dll) with the one running: those are
//      locked while the game runs, so a release that changes them is left to its own update.bat, started minimized to
//      run once the game closes (the paths go to its script in the environment, so a folder name in any language works);
//   5. otherwise copies the zip's mods\Kerosene\ files and then Kerosene.asi over this copy (ViceHook runs a plugin from
//      a copy of it, so Kerosene.asi can be replaced), each file the release changes saved first in
//      mods\Kerosene-backup\before-<new version>\. Your settings, outfits and bookmarks aren't in the zip: they stay.
// Then, on the UI fiber, a notification says what was installed and ViceHook reloads the plugins three seconds later
// (requestPluginReload, ViceHook 0.3.3), so the new Kerosene starts in place. An older ViceHook can't: then it asks
// you to press its reload key. The thread never touches the game or the menu (its answer is an atomic and a few strings
// the UI reads after it), holds a reference to Kerosene's module until it ends, and writes only under the two folders
// above and the mods folder.
#include "kerosene.h"

#include <atomic>
#include <cstring>
#include <vector>

#if defined(_WIN32) && defined(_MSC_VER)
#include <bcrypt.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#endif

namespace updates {
namespace {
enum class Step { Idle, Busy, Installed, AfterExit, Failed };
std::atomic<int> g_step{int(Step::Idle)};
std::string g_tag;        // the release being installed (the UI writes it before the thread starts)
std::string g_flavor;     // "larp" or "victory-darner"
std::string g_note;       // the thread's answer: why it failed, or what it installed (read after g_step changes)
std::string g_log;        // for ViceHook.log, written by the UI fiber
int g_files = 0;          // files the release changed
bool g_reported = false;
bool g_queued = false;    // update.bat waits for the game to close
double g_reloadAt = -1.0;

#if defined(_WIN32) && defined(_MSC_VER)
std::wstring localDir() {
    wchar_t local[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (!n || n >= MAX_PATH) return {};
    const std::wstring dir = std::wstring(local) + L"\\Kerosene";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
std::wstring withoutSlash(std::wstring p) {
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return p;
}
bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Everything under `dir` goes (files, then the folders), and `dir` itself.
void removeTree(const std::wstring& dir) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = f.cFileName;
            if (name == L"." || name == L"..") continue;
            const std::wstring p = dir + L"\\" + name;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) removeTree(p);
            else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p.c_str());
            }
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}
// Every file under `dir`, as paths relative to it.
void listFiles(const std::wstring& dir, const std::wstring& rel, std::vector<std::wstring>* out) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\" + rel + L"*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = f.cFileName;
        if (name == L"." || name == L"..") continue;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) listFiles(dir, rel + name + L"\\", out);
        else out->push_back(rel + name);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
void makeDirsFor(const std::wstring& file) {
    for (size_t i = 3; i < file.size(); ++i)
        if (file[i] == L'\\') CreateDirectoryW(file.substr(0, i).c_str(), nullptr);
}

bool readFile(const std::wstring& p, std::string* out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (256ll << 20);
    if (ok) {
        out->resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = out->empty() || (ReadFile(h, &(*out)[0], DWORD(out->size()), &got, nullptr) && got == out->size());
    }
    CloseHandle(h);
    return ok;
}
bool writeBytes(const std::wstring& p, const std::string& data) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool ok = data.empty() || (WriteFile(h, data.data(), DWORD(data.size()), &put, nullptr) && put == data.size());
    CloseHandle(h);
    return ok;
}

// SHA-256 of `data`, in lower-case hex ("" if Windows' hashing isn't there).
std::string sha256(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    unsigned char digest[32] = {};
    const bool ok = BCryptHash(alg, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), ULONG(data.size()), digest,
                               sizeof digest) == 0;
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    std::string hex;
    for (unsigned char b : digest) hex += util::fmt("%02x", b);
    return hex;
}
bool sameFile(const std::wstring& a, const std::wstring& b) {
    std::string x, y;
    return readFile(a, &x) && readFile(b, &y) && x == y;
}

// One HTTPS GET of a full address, redirects followed (GitHub's downloads go on to its file servers). At most `limit`
// bytes are kept; false: no answer, not 200, or more than that.
bool fetch(const std::string& url, size_t limit, std::string* body) {
    const std::wstring w = util::toWide(url);
    URL_COMPONENTS u = {};
    u.dwStructSize = sizeof u;
    wchar_t host[256] = {}, path[2048] = {};
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return false;
    static const std::wstring agent = util::toWide("Kerosene/" KEROSENE_VERSION_STRING " (Install Update; https://kerosene.gg)");
    HINTERNET s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 8000, 8000, 15000, 30000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json, */*\r\n", DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        if (code == 200) {
            std::vector<char> buf(64 * 1024);
            ok = true;
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(r, buf.data(), DWORD(buf.size()), &got)) { ok = false; break; }
                if (got == 0) break;
                body->append(buf.data(), got);
                if (body->size() > limit) { ok = false; break; }
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

// The release's download addresses whose file name ends in `suffix` (from its JSON: "browser_download_url":"...").
std::string assetUrl(const std::string& json, const std::string& suffix) {
    const std::string key = "\"browser_download_url\"";
    for (size_t at = json.find(key); at != std::string::npos; at = json.find(key, at + key.size())) {
        const size_t q1 = json.find('"', json.find(':', at + key.size()) + 1);
        const size_t q2 = q1 == std::string::npos ? q1 : json.find('"', q1 + 1);
        if (q2 == std::string::npos) break;
        const std::string url = json.substr(q1 + 1, q2 - q1 - 1);
        if (url.size() > suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) return url;
    }
    return {};
}

// Windows' own tar.exe unpacks the zip into `into`. False: no tar.exe, or it failed.
bool unzip(const std::wstring& zip, const std::wstring& into) {
    wchar_t sys[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const std::wstring tar = std::wstring(sys) + L"\\tar.exe";
    if (!exists(tar)) return false;
    std::wstring line = L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + into + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(tar.c_str(), &line[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, into.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    const bool done = WaitForSingleObject(pi.hProcess, 120000) == WAIT_OBJECT_0;
    DWORD code = 1;
    if (done) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    return done && code == 0;
}

// The ViceHook files the game is running with, beside the ones in the release: any that differ means a restart.
std::string vicehookChanged(const std::wstring& unpacked, const std::wstring& mods) {
    std::string changed;
    wchar_t vh[MAX_PATH] = {};
    HMODULE m = GetModuleHandleW(L"ViceHook.dll");
    const std::wstring running = m && GetModuleFileNameW(m, vh, MAX_PATH) ? std::wstring(vh) : mods + L"\\ViceHook.dll";
    const std::wstring shipped = unpacked + L"\\mods\\ViceHook.dll";
    if (exists(shipped) && !sameFile(shipped, running)) changed = "ViceHook.dll";
    const std::wstring loader = unpacked + L"\\bin\\xinput1_4.dll";
    const size_t cut = mods.find_last_of(L'\\');
    const std::wstring mine = cut == std::wstring::npos ? std::wstring() : mods.substr(0, cut) + L"\\bin\\xinput1_4.dll";
    if (exists(loader) && !mine.empty() && exists(mine) && !sameFile(loader, mine)) changed += changed.empty() ? "xinput1_4.dll" : ", xinput1_4.dll";
    return changed;
}

// The release's own update.bat for this copy, in its own minimized window, once this game process has ended.
bool runAfterExit(const std::wstring& bat, const std::wstring& mods, std::string* why) {
    const std::wstring dir = localDir();
    if (dir.empty()) { *why = "LOCALAPPDATA isn't set"; return false; }
    const std::wstring script = dir + L"\\update-after-game.cmd";
    // ASCII only: the paths come in the environment (KEROSENE_AFTER_*), not in the file, which cmd reads in the OEM code page.
    const std::string text =
        "@echo off\r\n"
        "rem Kerosene's Install Update (Settings > Advanced): waits for the game to close, then runs update.bat for this copy.\r\n"
        "rem Kerosene writes it again each time it's used. Close this window to cancel.\r\n"
        "title Kerosene update\r\n"
        "echo.\r\n"
        "echo  Kerosene %KEROSENE_AFTER_TAG% changes ViceHook too, which can't be replaced while the game runs.\r\n"
        "echo  It will be installed as soon as you close the game. Close this window to cancel.\r\n"
        ":wait\r\n"
        "tasklist /nh /fi \"PID eq %KEROSENE_AFTER_PID%\" 2>nul | find \" %KEROSENE_AFTER_PID% \" >nul || goto run\r\n"
        "timeout /t 2 /nobreak >nul\r\n"
        "goto wait\r\n"
        ":run\r\n"
        "echo  The game has closed: starting update.bat...\r\n"
        "call \"%KEROSENE_AFTER_BAT%\" \"%KEROSENE_AFTER_MODS%\"\r\n";
    if (!writeBytes(script, text)) { *why = "couldn't write its script in AppData\\Local\\Kerosene"; return false; }
    std::wstring env;  // ours, plus the four values (Unicode, so any folder name survives)
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* e = block; *e; e += wcslen(e) + 1)
            if (_wcsnicmp(e, L"KEROSENE_AFTER_", 15) != 0) env.append(e).push_back(L'\0');
        FreeEnvironmentStringsW(block);
    }
    const auto add = [&env](const wchar_t* k, const std::wstring& v) { env.append(k).append(L"=").append(v).push_back(L'\0'); };
    add(L"KEROSENE_AFTER_PID", std::to_wstring(GetCurrentProcessId()));
    add(L"KEROSENE_AFTER_BAT", bat);
    add(L"KEROSENE_AFTER_MODS", mods);
    add(L"KEROSENE_AFTER_TAG", util::toWide(g_tag));
    env.push_back(L'\0');
    wchar_t sys[MAX_PATH] = {};
    const UINT sn = GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmd = sn && sn < MAX_PATH ? std::wstring(sys) + L"\\cmd.exe" : std::wstring(L"cmd.exe");
    std::wstring line = L"\"" + cmd + L"\" /d /c \"\"" + script + L"\"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;  // minimized, never taking the focus from the game
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(cmd.c_str(), &line[0], nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT, &env[0],
                        dir.c_str(), &si, &pi)) {
        *why = "the update window didn't start";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

HMODULE g_self = nullptr;

Step work() {
    const std::wstring mods = withoutSlash(util::moduleDir());
    const std::wstring base = localDir();
    if (base.empty() || mods.empty()) { g_note = "LOCALAPPDATA isn't set"; return Step::Failed; }
    const std::wstring live = base + L"\\update";
    CreateDirectoryW(live.c_str(), nullptr);
    const std::wstring dir = live + L"\\live";
    removeTree(dir);
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring unpacked = dir + L"\\files";
    CreateDirectoryW(unpacked.c_str(), nullptr);
    struct Clean { std::wstring d; ~Clean() { removeTree(d); } } clean{dir};

    std::string json;
    if (!fetch("https://api.github.com/repos/ACDevkit/Kerosene/releases/tags/" + g_tag, 1 << 20, &json)) {
        g_note = "GitHub didn't answer";
        return Step::Failed;
    }
    std::string ver = g_tag;
    if (!ver.empty() && (ver[0] == 'v' || ver[0] == 'V')) ver.erase(0, 1);
    const std::string zipName = "Kerosene-" + ver + "-" + g_flavor + ".zip";
    const std::string zipUrl = assetUrl(json, "/" + zipName), sumsUrl = assetUrl(json, "/Kerosene-" + ver + "-SHA256SUMS.txt");
    if (zipUrl.empty() || sumsUrl.empty()) { g_note = "the release has no " + zipName + " or no SHA-256 list"; return Step::Failed; }
    std::string zip, sums;
    if (!fetch(sumsUrl, 64 * 1024, &sums)) { g_note = "the SHA-256 list didn't download"; return Step::Failed; }
    if (!fetch(zipUrl, 128u << 20, &zip)) { g_note = "the zip didn't download"; return Step::Failed; }
    std::string want;
    for (const std::string& raw : util::split(sums, '\n')) {
        const std::string line = util::trim(raw);
        if (line.size() > 64 + zipName.size() && line.compare(line.size() - zipName.size(), zipName.size(), zipName) == 0) want = line.substr(0, 64);
    }
    const std::string got = sha256(zip);
    if (want.empty() || got.empty() || _stricmp(want.c_str(), got.c_str()) != 0) {
        g_note = "the download doesn't match the release's SHA-256 list: nothing was installed";
        g_log = util::fmt("%s: SHA-256 %s, the list says %s", zipName.c_str(), got.c_str(), want.empty() ? "nothing" : want.c_str());
        return Step::Failed;
    }
    const std::wstring zipPath = dir + L"\\" + util::toWide(zipName);
    if (!writeBytes(zipPath, zip)) { g_note = "couldn't save the zip in AppData\\Local\\Kerosene"; return Step::Failed; }
    zip.clear();
    zip.shrink_to_fit();
    if (!unzip(zipPath, unpacked)) { g_note = "the zip couldn't be unpacked (Windows' tar.exe)"; return Step::Failed; }
    if (!exists(unpacked + L"\\mods\\Kerosene.asi")) { g_note = "the zip has no mods\\Kerosene.asi"; return Step::Failed; }

    const std::string vh = vicehookChanged(unpacked, mods);
    if (!vh.empty()) {
        g_log = "the release changes " + vh + ": update.bat installs it once the game closes";
        const std::wstring bat = util::dataDir() + L"update.bat";
        if (!exists(bat)) { g_note = "this release changes ViceHook, and there's no update.bat in the Kerosene folder to install it"; return Step::Failed; }
        std::string why;
        if (!runAfterExit(bat, mods, &why)) { g_note = why; return Step::Failed; }
        return Step::AfterExit;
    }

    // The Kerosene folder's files first, Kerosene.asi last: a copy that stops halfway still loads the old Kerosene.asi.
    std::vector<std::wstring> files;
    listFiles(unpacked + L"\\mods\\Kerosene", L"", &files);
    std::vector<std::pair<std::wstring, std::wstring>> jobs;  // from, to
    for (const std::wstring& f : files) jobs.push_back({unpacked + L"\\mods\\Kerosene\\" + f, mods + L"\\Kerosene\\" + f});
    jobs.push_back({unpacked + L"\\mods\\Kerosene.asi", mods + L"\\Kerosene.asi"});
    const std::wstring backup = mods + L"\\Kerosene-backup\\before-" + util::toWide(g_tag);
    int changed = 0, failed = 0;
    std::string firstFail;
    for (const auto& j : jobs) {
        if (exists(j.second) && sameFile(j.first, j.second)) continue;
        if (exists(j.second)) {
            const std::wstring keep = backup + j.second.substr(mods.size());
            makeDirsFor(keep);
            CopyFileW(j.second.c_str(), keep.c_str(), FALSE);
        }
        makeDirsFor(j.second);
        const std::wstring tmp = j.second + L".new";
        const bool ok = CopyFileW(j.first.c_str(), tmp.c_str(), FALSE) && MoveFileExW(tmp.c_str(), j.second.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (ok) ++changed;
        else {
            DeleteFileW(tmp.c_str());
            ++failed;
            if (firstFail.empty()) firstFail = util::toUtf8(j.second.substr(mods.size() + 1));
        }
    }
    g_files = changed;
    g_log = util::fmt("%d file(s) replaced from %s, %d couldn't be (first: %s); the old ones are in Kerosene-backup", changed, zipName.c_str(), failed,
                      firstFail.empty() ? "none" : firstFail.c_str());
    if (!exists(mods + L"\\Kerosene.asi") || (failed && firstFail == "Kerosene.asi")) {
        g_note = "Kerosene.asi couldn't be replaced";
        return Step::Failed;
    }
    if (failed) g_note = util::fmt("%d file(s) couldn't be replaced (%s)", failed, firstFail.c_str());
    return Step::Installed;
}

DWORD WINAPI worker(void*) {
    const Step s = work();
    g_step.store(int(s), std::memory_order_release);
    FreeLibraryAndExitThread(g_self, 0);  // the reference install() took
}

bool start() {
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &g_self)) return false;
    HANDLE t = CreateThread(nullptr, 256 * 1024, worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!t) {
        FreeLibrary(g_self);
        return false;
    }
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(t);
    return true;
}
#else
bool start() {
    g_note = "Windows only";
    g_step.store(int(Step::Failed));
    return true;
}
#endif
}  // namespace

bool install(std::string* why) {
    std::string w;
    if (!why) why = &w;
    const int step = g_step.load();
    if (step == int(Step::Busy)) { *why = "it's already downloading"; return false; }
    if (step == int(Step::Installed)) { *why = "it's installed: reloading"; return false; }
    if (g_queued) { *why = "it's already waiting for the game to close"; return false; }
    if (state() != State::Outdated) {
        *why = state() == State::UpToDate ? "this is the latest release" : "no newer release is known yet (Latest Release checks)";
        return false;
    }
    g_tag = latestText();
    const ui::Layer l = ui::layer();
    g_flavor = l == ui::Layer::Larp || l == ui::Layer::Vodka ? "larp" : "victory-darner";
    g_note.clear();
    g_log.clear();
    g_files = 0;
    g_reported = false;
    g_step.store(int(Step::Busy));
    if (!start()) {
        g_step.store(int(Step::Idle));
        *why = "the download couldn't start";
        return false;
    }
    util::log("updates: Install Update: downloading %s (%s zip)", g_tag.c_str(), g_flavor.c_str());
    return true;
}

std::string installStatus() {
    switch (Step(g_step.load())) {
        case Step::Busy: return i18n::tr("downloading...");
        case Step::Installed: return i18n::tr("installed");
        case Step::AfterExit: return i18n::tr("after the game closes");
        case Step::Failed: return i18n::tr("failed");
        default: return {};
    }
}

void installTick(double now) {
    const Step s = Step(g_step.load(std::memory_order_acquire));
    if (!g_reported && (s == Step::Installed || s == Step::AfterExit || s == Step::Failed)) {
        g_reported = true;
        if (!g_log.empty()) util::log("updates: Install Update: %s", g_log.c_str());
        if (s == Step::Failed) {
            util::log("updates: Install Update failed: %s", g_note.c_str());
            util::notify(i18n::tr("Kerosene %s wasn't installed: %s").c_str(), g_tag.c_str(), i18n::tr(g_note).c_str());
            g_step.store(int(Step::Idle));  // pressing the row tries again
        } else if (s == Step::AfterExit) {
            g_queued = true;
            util::notify(i18n::tr("Kerosene %s changes ViceHook too: it will be installed when you close the game (see the Kerosene update window)").c_str(),
                         g_tag.c_str());
        } else if (ui::vhReloadable()) {
            g_reloadAt = now + 3.0;
            util::notify(i18n::tr("Kerosene %s installed (%d files; the old ones are in Kerosene-backup): reloading in 3 seconds").c_str(),
                         g_tag.c_str(), g_files);
            if (!g_note.empty()) util::notify(i18n::tr("Some files weren't replaced: %s").c_str(), i18n::tr(g_note).c_str());
        } else {
            util::notify(i18n::tr("Kerosene %s installed (%d files; the old ones are in Kerosene-backup): press ViceHook's reload key (Insert) to load it").c_str(),
                         g_tag.c_str(), g_files);
        }
    }
    if (g_reloadAt > 0 && now >= g_reloadAt) {
        g_reloadAt = -1.0;
        util::log("updates: Install Update: reloading the plugins for %s", g_tag.c_str());
        ui::vhReload();
    }
}
}  // namespace updates
