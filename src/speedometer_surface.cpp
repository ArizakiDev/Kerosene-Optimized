// The old overlay repaints a whole desktop-sized bitmap when a digit changes.
// Keep the dial in its own click-through surface. Only the worker touches GDI+,
// PNGs and the window. The script hands over the latest values, never a queue.
#include "kerosene.h"
#include "speedometer_surface.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <objidl.h>
using std::min;
using std::max;
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

namespace speedometer::dial {
namespace {
using namespace Gdiplus;

std::mutex gate;
Frame latest{};
ULONGLONG heartbeat = 0;
bool running = false;
std::atomic<bool> unavailable{false};
std::wstring folder;

struct Canvas {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;
    void* pixels = nullptr;
    SIZE size{};
    ~Canvas() {
        if (original) SelectObject(dc, original);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
    bool resize(SIZE next) {
        if (!dc || next.cx <= 0 || next.cy <= 0) return false;
        if (size.cx == next.cx && size.cy == next.cy) return true;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = next.cx;
        info.bmiHeader.biHeight = -next.cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        HBITMAP fresh = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!fresh) return false;
        HGDIOBJ prev = SelectObject(dc, fresh);
        if (!prev) { DeleteObject(fresh); return false; }
        if (!original) original = prev;
        if (bitmap) DeleteObject(bitmap);
        bitmap = fresh;
        scaled.clear();
        size = next;
        return true;
    }
    // Same 256 x 250 design coordinates as tools/make_speedometer.cs.
    static float width(const std::string& text) {
        float w = 0;
        for (char c : text) w += c == '.' ? 13.f : c == '1' ? 26.f : 35.f;
        return w;
    }
    struct Sprite {
        int w, h;
        std::vector<uint32_t> pixels;
    };
    // Dimensions distinguish the large speed digits from the smaller peak digits.
    // Discard the scaled set on resize so the cache stays bounded.
    std::map<std::pair<std::string,std::pair<int,int>>, Sprite> scaled;
    const Sprite* scale(const std::string& name, int w, int h) {
        auto key = std::make_pair(name, std::make_pair(w,h));
        auto it = scaled.find(key);
        if (it != scaled.end()) return &it->second;
        const auto path = folder + std::wstring(name.begin(), name.end()) + L".png";
        Bitmap source(path.c_str());
        if (source.GetLastStatus() != Ok) return nullptr;
        Sprite layer{w,h,std::vector<uint32_t>(size_t(w)*h)};
        {
            Bitmap target(w,h,4*w,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(layer.pixels.data()));
            Graphics g(&target);
            g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            g.SetCompositingMode(CompositingModeSourceCopy);
            if (g.DrawImage(&source, Rect(0,0,w,h)) != Ok) return nullptr;
            g.Flush(FlushIntentionSync);
        }
        return &scaled.emplace(std::move(key),std::move(layer)).first->second;
    }
    // Both buffers are premultiplied BGRA. Skip transparent sprite margins.
    void composite(const Sprite& s, int x, int y) {
        const int left = std::max(0,-x), right = std::min(s.w,int(size.cx)-x);
        if (left >= right) return;
        const int bottom = std::min(s.h,int(size.cy)-y);
        for (int row = std::max(0,-y); row < bottom; ++row) {
            auto* out = static_cast<uint32_t*>(pixels) + (y+row)*size.cx + (x+left);
            const auto* in = s.pixels.data() + row*s.w + left;
            for (int col = left; col < right; ++col, ++in, ++out) {
                const uint32_t src = *in, a = src >> 24;
                if (!a) continue;
                if (a == 255) { *out = src; continue; }
                // Multiply pairs of channels by (1 - alpha) in fixed point.
                const uint32_t inv = 256-a, mask = 0x00ff00ff;
                const uint32_t rb = (((*out & mask)*inv) >> 8) & mask;
                const uint32_t ga = (((*out >> 8) & mask)*inv) & (mask << 8);
                *out = src + (rb | ga);
            }
        }
    }
    // Match the dial artwork, but draw a continuous sweep instead of selecting
    // one of the 81 fixed needle positions. One scale mark is 3.25 degrees.
    bool sweep(float level) {
        Bitmap target(size.cx,size.cy,4*size.cx,PixelFormat32bppPARGB,static_cast<BYTE*>(pixels));
        Graphics g(&target);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.ScaleTransform(size.cx/256.f,size.cy/250.f);
        auto arc = [&](ARGB c, float width, float r, float start, float angle) {
            Pen pen(Color(c),width);
            g.DrawArc(&pen,128-r,124-r,2*r,2*r,start,angle);
        };
        auto band = [&](float from, float to, ARGB color) {
            if (level <= from) return;
            const float start = 140.f+from*3.25f;
            const float span = (std::min(to,level)-from)*3.25f;
            arc(0x24000000 | color,12,111,start,span);
            arc(0x50000000 | color,7,111,start,span);
            arc(0xff000000 | color,4.5f,111,start,span+.12f);
            arc(0x8cffffff,1,112.8f,start,span);
        };
        band(0,60,0x40f4de);
        band(60,64,0xffbe67);
        band(64,80,0xff553b);
        const float angle = 140.f+level*3.25f;
        g.TranslateTransform(128,124);
        g.RotateTransform(angle);
        auto line = [&](ARGB c, float width, float start) {
            Pen pen(Color(c),width);
            g.DrawLine(&pen,start,0.f,118.f,0.f);
        };
        line(0x35ff3a18,10,88);
        line(0x64ff452a,6,86);
        const PointF tip[] = {{118.92f,-4.46f},{118.92f,4.46f},{83.f,0.f}};
        SolidBrush red(Color(0xffff4c35));
        g.FillPolygon(&red,tip,3);
        line(0xfffffaf1,1.75f,88);
        Pen cap(Color(0xfffff8e8),2.f);
        g.DrawArc(&cap,-119.f,-119.f,238.f,238.f,-2.15f,4.3f);
        g.Flush(FlushIntentionSync);
        return g.GetLastStatus() == Ok;
    }
    bool paint(const Frame& f) {
        const float sx = size.cx / 256.f, sy = size.cy / 250.f;
        bool ok = true;
        auto sprite = [&](const std::string& name, float x, float y, float w, float h) {
            const Sprite* s = scale(name,std::max(1,int(std::round(w*sx))),std::max(1,int(std::round(h*sy))));
            if (!s) { ok = false; return; }
            if (s->w == size.cx && s->h == size.cy)
                std::memcpy(pixels,s->pixels.data(),s->pixels.size()*sizeof(uint32_t));
            else
                composite(*s,int(std::round(x*sx)),int(std::round(y*sy)));
        };
        auto number = [&](const std::string& text, float cx, float cy, float scale) {
            float left = cx - width(text)*scale*.5f;
            for (char c : text) {
                const float step = (c == '.' ? 13.f : c == '1' ? 26.f : 35.f)*scale;
                const float w = (c == '.' ? 12.f : 42.f)*scale;
                sprite(c == '.' ? "dot" : std::string("d")+c, left + (step-w)*.5f, cy-28*scale, w, 56*scale);
                left += step;
            }
        };
        static const char* const faces[] = {"dial25", "dial40", "dial10"};
        static const char* const labels[][3] = {{"MPH","KMH","MPS"},{"MILSA","KMSA","MSN"}};
        sprite(faces[f.units],0,0,256,250);
        if (!sweep(f.level)) return false;
        number(f.speed,128,115,std::min(1.f,117.f/width(f.speed)));
        sprite(labels[f.turkish][f.units],95,146,66,18);
        if (!f.best.empty()) {
            constexpr float scale = .295f;
            sprite("max",128-(41+scale*width(f.best))*.5f,182,38,14);
            number(f.best,148.5f,189,scale);
        }
        return ok;
    }
};

HWND foregroundGame(RECT& client, POINT& origin) {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid != GetCurrentProcessId() || IsIconic(fg) || !IsWindowVisible(fg) ||
        !GetClientRect(fg, &client) || client.right < 320 || client.bottom < 200 ||
        !ClientToScreen(fg, &origin)) return nullptr;
    return fg;
}

struct Surface {
    HWND window = CreateWindowExW(WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  L"STATIC", L"", WS_POPUP, 0,0,0,0, nullptr,nullptr,nullptr,nullptr);
    Canvas canvas;
    Frame shown{};
    POINT pos{};
    bool visible = false;
    ~Surface() { if (window) DestroyWindow(window); }
    void conceal() {
        if (visible) ShowWindow(window, SW_HIDE);
        visible = false;
    }
    bool update(const Frame& f) {
        RECT r{};
        POINT dst{};
        HWND game = foregroundGame(r, dst);
        if (!game) { conceal(); return true; }
        const float scale = r.bottom * f.size * .0000086f;
        SIZE sz{std::lround(256*scale), std::lround(250*scale)};
        dst.x += f.place == 1 ? (r.right-sz.cx)/2 : r.right-sz.cx-std::lround(.029f*r.bottom);
        dst.y += f.place == 2 ? std::lround(.042f*r.bottom) :
                 std::lround((f.place == 1 ? .956f : .940f)*r.bottom)-sz.cy;
        const bool changed = !(shown == f) || canvas.size.cx != sz.cx || canvas.size.cy != sz.cy;
        if (!changed && visible && pos.x == dst.x && pos.y == dst.y) return true;
        if (shown.protect != f.protect && !SetWindowDisplayAffinity(window, f.protect ? 0x11 : 0)) return false;
        if (changed) {
            if (!canvas.resize(sz) || !canvas.paint(f)) return false;
            shown = f;
        }
        if (GetForegroundWindow() != game) { conceal(); return true; }
        POINT zero{};
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        if (!UpdateLayeredWindow(window,nullptr,&dst,&sz,canvas.dc,&zero,0,&blend,ULW_ALPHA)) return false;
        pos = dst;
        if (!visible && !SetWindowPos(window,HWND_TOPMOST,0,0,0,0,
                                      SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE)) return false;
        visible = true;
        return true;
    }
};

// Smooth only the needle between incoming measurements. A timed first order
// response stays monotonic even if frames arrive late or the target reverses.
struct Needle {
    float current = 0;
    unsigned session = 0;
    bool active = false;
    void advance(Frame& f, float dt) {
        const float target = f.level;
        if (!active || f.session != session || dt > .25f) current = target;
        else current += (target-current)*(1.f-std::exp(-dt/.050f));
        if (std::abs(target-current) < .01f) current = target;
        active = true;
        session = f.session;
        // A hundredth of a mark is less than a tenth of a pixel at 1080p.
        f.level = std::round(current*100.f)*.01f;
    }
};

bool run() {
    Surface surface;
    if (!surface.window) return false;
    auto lastActive = GetTickCount64();
    using Clock = std::chrono::steady_clock;
    auto previous = Clock::now();
    Needle needle;
    while (!instance::otherCopyOwns()) {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message == WM_QUIT) return true;
            DispatchMessageW(&msg);
        }
        Frame frame{};
        const auto now = GetTickCount64();
        {
            std::lock_guard<std::mutex> lock(gate);
            if (heartbeat && now <= heartbeat + 500) frame = latest;
        }
        if (!frame.speed.empty()) {
            lastActive = now;
            const auto tick = Clock::now();
            needle.advance(frame, std::chrono::duration<float>(tick-previous).count());
            previous = tick;
            if (!surface.update(frame)) return false;
        } else {
            needle.active = false;
            surface.conceal();
            if (now - lastActive > 15000) break;
        }
        MsgWaitForMultipleObjectsEx(0,nullptr,frame.speed.empty() ? 80 : 15,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    return true;
}

DWORD WINAPI worker(void* self) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    bool ok = false;
    if (GdiplusStartup(&token,&input,nullptr) == Ok) {
        try { ok = run(); } catch (...) { ok = false; }
        GdiplusShutdown(token);
    }
    {
        std::lock_guard<std::mutex> lock(gate);
        unavailable = !ok;
        running = false;
    }
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);
    return 0;
}
}  // namespace

bool failed() { return unavailable.load(); }

void hide() {
    std::lock_guard<std::mutex> lock(gate);
    heartbeat = 0;
}

void submit(const Frame& frame) {
    if (failed()) return;
    std::lock_guard<std::mutex> lock(gate);
    heartbeat = GetTickCount64();
    latest = frame;
    if (running || instance::otherCopyOwns()) return;
    folder = util::dataDir() + L"speedometer\\";
    // As with the radio, pin this copy until its worker and window have exited on reload.
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &self)) {
        HANDLE thread = CreateThread(nullptr,0,worker,self,0,nullptr);
        if (thread) {
            running = true;
            CloseHandle(thread);
            return;
        }
        FreeLibrary(self);
    }
    unavailable = true;
}
}  // namespace speedometer::dial
