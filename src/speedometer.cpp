// Kerosene - Speedometer: the speed of the vehicle you're in, drawn on screen. On the engine (core.h + engine.h
// only, no hook code; see ENGINE.md).
//
// The number is the game's own physics speed (engine::entity::speed: GET_ENTITY_SPEED, m/s), read at up to 30 Hz
// and only while the speedometer is on and you're in a vehicle. The independent position sample runs at 10 Hz.
//
// Accuracy: the vehicle's position over the last half second gives a second, independent speed. Menu > Vehicle
// Options > Speedometer > Speed Check shows both side by side, and ViceHook.log gets one averaged comparison per
// vehicle ("speedometer check"). If the game's speed ever reads 0 while the vehicle is plainly moving (a native
// that doesn't do what it did in 1.0.2.1), the speedometer switches to the measured speed and logs it once.
//
// Display: 30 Hz input, shared by the original digital panel and the smooth analog dial.
// Peak: the highest smoothed speed in the current vehicle (for testing top speed changes); Reset Peak clears it.
#include "core.h"
#include "engine.h"
#include "speedometer_surface.h"

namespace speedometer {
namespace {
namespace ent = engine::entity;

enum Units { MPH, KMH, MPS, UNIT_COUNT };
const char* const kUnitNames[] = {"mph", "km/h", "m/s"};
const char* const kUnitLabels[] = {"MPH", "KM/H", "M/S"};
const float kPerMps[] = {2.2369363f, 3.6f, 1.0f};  // display units per m/s (exact: 1 mph = 0.44704 m/s)

enum Place { BOTTOM_RIGHT, BOTTOM_CENTRE, TOP_RIGHT, PLACE_COUNT };
const char* const kPlaceNames[] = {"Bottom Right", "Bottom Centre", "Top Right"};

enum Style { CLASSIC_DIGITAL, ANALOG_DIAL };

// ---- settings (settings.ini: speedo_*) ----
bool g_on = false;
int g_style = CLASSIC_DIGITAL;
int g_units = MPH;
int g_place = BOTTOM_RIGHT;
int g_size = 100;
bool g_peakVisible = true;
bool g_loaded = false;

// ---- per frame ----
constexpr float kSmooth = 0.09f;      // display time constant, seconds
constexpr double kWindow = 0.5;       // position check window, seconds
constexpr float kMaxSane = 500.f;     // m/s; anything above (or NaN) is not a real speed
constexpr float kTeleport = 250.f;    // m/s between two frames: a teleport, not driving
engine::Handle g_veh;                 // the vehicle being measured
bool g_have = false;                  // in a vehicle this frame (draw() shows the panel)
double g_last = 0;
float g_shown = 0, g_peak = 0;        // m/s
float g_game = 0;                     // the game's speed this frame, m/s (-1: not a usable number)

struct Sample { double t; engine::Vec3 p; float s; };
Sample g_ring[128];
int g_head = 0, g_count = 0;
float g_measured = -1, g_gameAvg = -1;  // over the window; -1 until there's half a second of samples

bool g_fromPos = false, g_loggedFallback = false;
double g_badSince = 0;
double g_checkTime = 0, g_sumGame = 0, g_sumPos = 0;
bool g_loggedCheck = false;

std::wstring iniPath() { return util::dataDir() + L"settings.ini"; }
std::string vehicleName(const engine::Handle& v) {
    const uint64_t key = ent::model(v);
    const models::Model* m = models::find(models::VEHICLES, key);
    return m ? models::vehicleName(*m) : util::fmt("0x%016llX", (unsigned long long)key);
}

void resetVehicle(const engine::Handle& v) {
    g_veh = v;
    g_count = 0;
    g_shown = g_peak = 0;
    g_measured = g_gameAvg = -1;
    g_fromPos = g_loggedFallback = false;
    g_badSince = 0;
    g_checkTime = g_sumGame = g_sumPos = 0;
    g_loggedCheck = false;
}

// The half-second position window: measured speed (straight-line distance / time) and the game's average
// speed over the same samples, so acceleration doesn't make them disagree.
void sample(double now, const engine::Vec3& p, float s) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        g_count = 0;
        g_measured = g_gameAvg = -1.f;
        return;
    }
    if (g_count > 0) {
        const Sample& prev = g_ring[(g_head + 127) % 128];
        const double fdt = now - prev.t;
        if (fdt <= 0 || fdt > kWindow || engine::dist(p, prev.p) / fdt > kTeleport) g_count = 0;
    }
    g_ring[g_head] = Sample{now, p, s};
    g_head = (g_head + 1) % 128;
    if (g_count < 128) ++g_count;
    // Drop samples older than the window, keeping the newest one that's just outside it.
    while (g_count > 2 && now - g_ring[(g_head - g_count + 1 + 256) % 128].t >= kWindow) --g_count;
    const Sample& first = g_ring[(g_head - g_count + 256) % 128];
    const double span = now - first.t;
    if (g_count < 2 || span < kWindow * 0.6) {
        g_measured = g_gameAvg = -1;
        return;
    }
    g_measured = float(engine::dist(p, first.p) / span);
    double sum = 0;
    int n = 0;
    for (int i = 0; i < g_count; ++i) {
        const float v = g_ring[(g_head - g_count + i + 256) % 128].s;
        if (v >= 0) { sum += v; ++n; }
    }
    g_gameAvg = n ? float(sum / n) : -1;
}

std::string inUnits(float mps) { return util::fmt(g_units == MPS ? "%.1f" : "%.0f", mps * kPerMps[g_units]); }

std::string checkText() {
    if (!g_on) return "speedometer off";
    if (!g_have) return "get in a vehicle";
    if (g_measured < 3.f || g_gameAvg < 0) return "drive above 10 km/h";
    const float f = kPerMps[g_units];
    return util::fmt("game %.1f / moved %.1f %s (%.0f%%)", g_gameAvg * f, g_measured * f, i18n::tr(kUnitNames[g_units]).c_str(),
                     g_measured > 0 ? 100.f * g_gameAvg / g_measured : 0.f);
}
}  // namespace

bool enabled() { return g_on; }

void writeSettings(util::Ini& ini) {
    if (!g_loaded) return;
    ini.seti("speedo_on", g_on);
    ini.set("speedo_style", g_style == ANALOG_DIAL ? "analog" : "classic");
    ini.set("speedo_units", kUnitNames[g_units]);
    ini.seti("speedo_pos", g_place);
    ini.seti("speedo_scale", g_size);
    ini.seti("speedo_peak", g_peakVisible);
}

void reset() {
    if (!g_on) return;
    g_on = g_have = false;
    settingsm::save();
}

void load() {
    g_loaded = true;
    util::Ini ini;
    if (!ini.load(iniPath())) return;
    g_on = ini.geti("speedo_on", g_on) != 0;
    // Stock settings predate the dial. Earlier dial builds already saved speedo_scale.
    const char* previous = ini.get("speedo_scale").empty() ? "classic" : "analog";
    const auto style = util::lower(util::trim(ini.get("speedo_style", previous)));
    g_style = style == "analog" ? ANALOG_DIAL : CLASSIC_DIGITAL;
    g_size = std::clamp(ini.geti("speedo_scale", 100), 75, 130);
    g_peakVisible = ini.geti("speedo_peak", 1) != 0;
    const std::string u = util::lower(util::trim(ini.get("speedo_units", kUnitNames[g_units])));
    for (int i = 0; i < UNIT_COUNT; ++i)
        if (u == kUnitNames[i]) g_units = i;
    g_place = std::max(0, std::min(PLACE_COUNT - 1, ini.geti("speedo_pos", g_place)));
}

int buildMenu() {
    const int id = ui::create("Speedometer", "speedometer");
    ui::get(id).remember = false;  // these rows use speedo_* even with Remember Options off
    ui::get(id)
        .toggle("Show Speedometer", &g_on, "Your vehicle's speed on screen while you drive. Saved automatically.", [] {
            if (!g_on) g_have = false;
            settingsm::save();
        })
        .list("Speedometer Style", &g_style, {"Classic Digital", "Analog Dial"},
              "Choose the original digital panel or a round dial with a moving needle.", [] { settingsm::save(); })
        .list("Units", &g_units, std::vector<std::string>(kUnitNames, kUnitNames + UNIT_COUNT),
              "Miles per hour, kilometres per hour or metres per second.", [] { settingsm::save(); })
        .list("Position", &g_place, std::vector<std::string>(kPlaceNames, kPlaceNames + PLACE_COUNT),
              "Where the speedometer sits on screen.", [] { settingsm::save(); })
        .integer("Speedometer Size", &g_size, 75, 130, 5, "%d%%",
                 "Scale the speedometer without changing the rest of the HUD.", [] { settingsm::save(); })
        .toggle("Show Peak Speed", &g_peakVisible, "Show your top speed for this vehicle. Hiding it keeps the record.",
                [] { settingsm::save(); })
        .info("Peak Speed", "The highest speed in the vehicle you're in. Starts again when you change vehicles.",
              [] { return g_have ? inUnits(g_peak) + " " + i18n::tr(kUnitNames[g_units]) : std::string("-"); })
        .action("Reset Peak Speed", "Start the peak again, e.g. before testing a top speed change.", [] {
            g_peak = 0;
            util::notify("Peak speed reset");
        })
        .info("Speed Check",
              "The game's speed beside the speed measured from how far you actually moved. They match within a few "
              "percent on a straight road.",
              [] { return i18n::tr(checkText()); });
    return id;
}

void tick(double now) {
    // Keep input bounded independently of the monitor refresh rate.
    if (!g_on) { g_have = false; g_last = 0; return; }
    if (g_last > 0 && now >= g_last && now - g_last < 1.0/30.0 - 1e-6) return;
    const double dt = g_last > 0 ? std::min(0.25, std::max(0.0, now - g_last)) : 0.0;
    g_last = now;
    const bool hadVehicle = g_have;
    g_have = false;
    const engine::Handle v = engine::world::playerVehicle();
    if (!v.valid() || !ent::exists(v)) return;
    const bool changed = v != g_veh;
    if (changed) resetVehicle(v);
    if (!hadVehicle || changed) {
        // Do not compare a fresh sample against one from before leaving the seat.
        g_count = 0;
        g_badSince = 0;
        g_fromPos = false;
        g_measured = g_gameAvg = -1.f;
    }
    g_have = true;

    const float raw = ent::speed(v);
    const bool usable = std::isfinite(raw) && raw >= 0.f && raw < kMaxSane;
    g_game = usable ? raw : -1.f;
    // Keep the independent position check at 10 Hz even on high refresh displays.
    if (!g_count || now < g_ring[(g_head + 127) % 128].t || now - g_ring[(g_head + 127) % 128].t >= .10)
        sample(now, ent::position(v), g_game);

    // A game speed of 0 (or garbage) for a second while the vehicle is plainly moving: show the measured one.
    if (!usable || (raw < 0.5f && g_measured > 3.f)) {
        if (g_badSince == 0) g_badSince = now;
        if (now - g_badSince > 1.0) g_fromPos = true;
    } else {
        g_badSince = 0;
        g_fromPos = false;
    }
    if (g_fromPos && !g_loggedFallback) {
        g_loggedFallback = true;
        util::log("speedometer: the game's speed reads %.2f while %s moves at %.2f m/s; showing the measured speed",
                  raw, vehicleName(v).c_str(), g_measured);
    }
    const float speed = g_fromPos ? std::max(0.f, g_measured) : (usable ? raw : 0.f);

    if (dt <= 0 || !hadVehicle || changed) g_shown = speed;
    else g_shown += (speed - g_shown) * (1.f - std::exp(-float(dt) / kSmooth));
    if (g_shown < 0.05f) g_shown = 0;
    g_peak = std::max(g_peak, g_shown);

    // One averaged comparison per vehicle in ViceHook.log: 3 s of driving above ~30 km/h.
    if (!g_loggedCheck && !g_fromPos && g_measured > 8.f && g_gameAvg > 8.f) {
        g_sumGame += g_gameAvg * dt;
        g_sumPos += g_measured * dt;
        g_checkTime += dt;
        if (g_checkTime >= 3.0) {
            g_loggedCheck = true;
            util::log("speedometer check (%s): game speed %.2f m/s, measured from position %.2f m/s, ratio %.3f",
                      vehicleName(v).c_str(), g_sumGame / g_checkTime, g_sumPos / g_checkTime,
                      g_sumPos > 0 ? g_sumGame / g_sumPos : 0.0);
        }
    }
}

namespace {
// Reuse the original theme colours and layout. ViceHook needs the draw commands
// every frame, but changing the text at most ten times a second limits repaints.
struct ClassicPanel {
    double at = -1;
    int units = -1;
    engine::Handle vehicle;
    std::string number, peak, label, language;

    void draw() {
        if (at < 0 || g_last < at || g_last-at >= .1-1e-6 || units != g_units ||
            vehicle != g_veh || language != i18n::language()) {
            at = g_last;
            units = g_units;
            vehicle = g_veh;
            language = i18n::language();
            number = util::fmt("%d", int(g_shown*kPerMps[units]+.5f));
            peak = util::fmt(i18n::tr("PEAK %s").c_str(), inUnits(g_peak).c_str());
            label = i18n::tr(kUnitLabels[units]);
        }
        const float scale = g_size * .01f, aspect = std::max(.5f, ui::winAspect());
        const float h = (g_peakVisible ? .074f : .058f)*scale, w = .170f*scale/aspect;
        const float x = g_place == BOTTOM_CENTRE ? .5f-w*.5f : 1.f-w-.030f/aspect;
        const float y = g_place == TOP_RIGHT ? .050f : (g_place == BOTTOM_CENTRE ? .940f : .925f)-h;
        ui::rect(x,y,w,h,0x0A0713C8);
        ui::rect(x,y,w,ui::PY(2),ui::accent());
        const float xr = x+w*.60f, cy = y+(g_peakVisible ? .033f : .030f)*scale;
        const float big = (number.size() > 3 ? .035f : .044f)*scale;
        ui::text(number,xr+ui::PX(1),cy+ui::PY(1),big,0x000000B0,2);
        ui::text(number,xr,cy,big,0xFFFFFFFF,2);
        ui::text(label,xr+.008f*scale/aspect,cy+.0107f*scale,.0135f*scale,ui::accent2(),0);
        if (g_peakVisible)
            ui::text(peak,x+.012f*scale/aspect,y+.062f*scale,.0125f*scale,0xA59CBDFF,0);
    }
};
}  // namespace

void draw() {
    static ClassicPanel classic;
    static double at = -1;
    static engine::Handle vehicle;
    static dial::Frame frame;
    const bool visible = g_on && g_have && !ui::hidden();
    // The original panel also works without dial assets or window composition.
    if (!visible || g_style == CLASSIC_DIGITAL || dial::failed()) {
        if (at >= 0) dial::hide();
        at = -1;
        if (visible) classic.draw();
        else classic.at = -1;
        return;
    }
    classic.at = -1;
    const bool tr = i18n::language() == "tr-TR";
    const bool protect = ui::captureRequested();
    const bool resetMotion = at < 0 || g_last < at || vehicle != g_veh || frame.units != g_units;
    if (resetMotion || g_last != at || frame.turkish != tr || frame.size != g_size ||
        frame.place != g_place || frame.best.empty() == g_peakVisible || frame.protect != protect) {
        at = g_last;
        vehicle = g_veh;
        static const float ranges[] = {200.f, 320.f, 80.f};
        const float level = std::clamp(g_shown * kPerMps[g_units] * 80.f / ranges[g_units], 0.f, 80.f);
        frame = {inUnits(g_shown), g_peakVisible ? inUnits(g_peak) : std::string(),
                 g_units, level, g_size, g_place, tr, protect, frame.session + unsigned(resetMotion)};
        dial::submit(frame);
    }
}
}  // namespace speedometer
