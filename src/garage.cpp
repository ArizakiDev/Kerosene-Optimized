// Kerosene - Garage Edition: a custom car creator on a spot you choose.
//
// Set Garage Spot Here makes a place the garage (a quiet, well lit one; kept in Kerosene\garage.ini). Enter the Garage
// takes you (and the car you're in) there, holds the car on the spot, hides you and turns a camera around it (right
// stick / Q E turn and raise, LT RT / Z X zoom). The garage's pages are Kerosene's own: Choose a Car (the Spawner: a car
// spawned in the garage takes the spot), the Mod Shop (every slot and part; in the garage resting on a part fits it to
// see it, leaving the page puts back what was there, select keeps it), Wheels & Tires, Paint & Mods (custom paint,
// nitrous, presets), Saved Vehicles. Drive It Out lets the car go where it stands; Leave takes you back where you came
// from (in the car, or without it); closing the menu for 2 s ends the garage too.
// UI fiber: menu actions and garage::tick (vehicles::tick); the moves are entity coordinates, no waits.
#include "kerosene.h"

#include <algorithm>
#include <cmath>

namespace garage {
namespace {
// The spot (Set Garage Spot Here), kept in Kerosene\garage.ini. No spot set: Enter asks for one.
float kSpotX = 0.f, kSpotY = 0.f, kSpotZ = 0.f, kSpotHeading = 0.f;
bool g_haveSpot = false, g_spotLoaded = false;
std::wstring spotPath() { return util::dataDir() + L"garage.ini"; }
void loadSpot() {
    if (g_spotLoaded) return;
    g_spotLoaded = true;
    util::Ini ini;
    ini.load(spotPath());
    const std::vector<std::string> f = util::split(ini.get("spot"), '|');
    if (f.size() < 4) return;
    kSpotX = float(atof(f[0].c_str())), kSpotY = float(atof(f[1].c_str())), kSpotZ = float(atof(f[2].c_str())), kSpotHeading = float(atof(f[3].c_str()));
    g_haveSpot = true;
}
void setSpot() {
    const Entity mover = game::mover();
    if (!game::exists(mover)) return;
    const Vector3 p = game::coords(mover);
    kSpotX = p.x, kSpotY = p.y, kSpotZ = p.z, kSpotHeading = game::heading(mover);
    g_haveSpot = g_spotLoaded = true;
    util::Ini ini;
    ini.load(spotPath());
    ini.set("spot", util::fmt("%.2f|%.2f|%.2f|%.2f", kSpotX, kSpotY, kSpotZ, kSpotHeading));
    if (!ini.save(spotPath(), "# Garage Edition's spot: x|y|z|heading (Set Garage Spot Here)\n"))  // CodeRabbit, #377
        return util::notify("%s", i18n::tr("Garage spot set for now, but garage.ini couldn't be written: it won't be kept after a restart").c_str());
    util::notify("%s", i18n::tr("Garage spot set here: Enter the Garage brings you to it").c_str());
}

bool g_on = false;
Vector3 g_from{};          // where you came from
float g_fromHeading = 0.f;
Vehicle g_car;             // the car on the spot
Vehicle g_cameWith;        // the car you came in (not deleted when another takes the spot)
int g_cam = -1;
float g_turn = 200.f, g_zoom = 1.f, g_lift = 0.f;
float padLook(SHORT v) {  // a stick, with a dead zone, gentle near the middle
    const float f = std::clamp(float(v) / 32767.f, -1.f, 1.f), a = std::fabs(f);
    if (a < 0.15f) return 0.f;
    const float k = (a - 0.15f) / 0.85f;
    return std::copysign(k * (0.35f + 0.65f * k * k), f);
}
int g_page = -1;

float units(float deg) { return game::rotIsDegrees() ? deg : deg * 0.01745329252f; }
float halfTurn() { return game::rotIsDegrees() ? 180.f : 3.14159265f; }

// handoff: another camera (the Spawner's preview stage) has taken over: only ours goes, script cameras stay rendered
void camOff(bool handoff = false) {
    if (g_cam >= 0) {
        CAM::SET_CAM_ACTIVE(g_cam, FALSE);
        CAM::DESTROY_CAM(g_cam, FALSE);
        if (!handoff) CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    }
    g_cam = -1;
}
// the car onto the spot, held there
void park(const Vehicle& v) {
    if (!game::exists(v)) return;
    ENTITY::FREEZE_ENTITY_POSITION(v, FALSE);
    game::teleport(v, game::vec(kSpotX, kSpotY, kSpotZ + 0.3f));
    ENTITY::SET_ENTITY_HEADING(v, kSpotHeading);
    VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(v, FALSE, 0, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(v, TRUE);
    g_car = v;
}
void camTick(double now) {
    static double last = now;
    const float dt = float(std::min(0.1, now - last));
    last = now;
    // the Spawner's preview and Freecam have their own camera: ours steps aside without switching theirs off (CodeRabbit, #377)
    if (!game::exists(g_car) || freecam::active() || stage::showing()) { camOff(freecam::active() || stage::showing()); return; }
    if (ui::keyDown('Q')) g_turn -= dt * 90.f;
    if (ui::keyDown('E')) g_turn += dt * 90.f;
    if (ui::keyDown('Z')) g_zoom = std::min(1.8f, g_zoom + dt * 0.8f);
    if (ui::keyDown('X')) g_zoom = std::max(0.5f, g_zoom - dt * 0.8f);
    // the pad (2026-12-20: the camera didn't turn on a controller): right stick turns round the car and up / down,
    // LT / RT zoom out / in; the game doesn't get the stick or triggers meanwhile
    pads::keepCameraPad(true);
    util::Pad pad;
    if (util::padState(&pad)) {
        g_turn += padLook(pad.rx) * 55.f * dt;  // 2026-12-20: 110 a second was too quick
        g_lift = std::clamp(g_lift + padLook(pad.ry) * 1.5f * dt, -0.8f, 4.0f);
        g_zoom = std::clamp(g_zoom + (float(pad.leftTrigger) - float(pad.rightTrigger)) / 255.f * 0.9f * dt, 0.5f, 1.8f);
    }
    const bool start = g_cam < 0;
    if (start) {
        g_cam = CAM::CREATE_CAMERA(util::joaat("DEFAULT_SCRIPTED_CAMERA"), FALSE);
        if (g_cam < 0) return;
    }
    const float r = 0.01745329252f, a = g_turn * r, d = 6.0f * g_zoom;
    const Vector3 c = game::coords(g_car);
    const Vector3 at = game::vec(c.x + std::sin(a) * d, c.y + std::cos(a) * d, c.z + 1.4f + g_lift);
    CAM::SET_CAM_COORD(g_cam, at, FALSE);
    // look at the car: yaw toward it, down toward its middle
    const float yaw = std::atan2(-(c.x - at.x), c.y - at.y) / r, pitch = std::atan2(-(at.z - c.z - 0.4f), d) / r;
    CAM::SET_CAM_ROT(g_cam, game::vec(units(pitch), 0, units(yaw)), 2, FALSE);
    // and the game's own aim at the car's middle (2026-12-20: the view turned on itself instead of round the car)
    CAM::POINT_CAM_AT_COORD(g_cam, game::vec(c.x, c.y, c.z + 0.4f));
    CAM::SET_CAM_FOV(g_cam, 50.f);
    if (start) { CAM::SET_CAM_ACTIVE(g_cam, TRUE); CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0); }
}
void end(bool sayIt) {
    if (!g_on) return;
    vshop::previewEnd();  // a part rested on and not selected goes back before the car is let go (CodeRabbit, #377)
    g_on = false;
    camOff();
    if (game::exists(game::me())) ENTITY::SET_ENTITY_VISIBLE(game::me(), TRUE);  // you show again
    if (game::exists(g_car)) ENTITY::FREEZE_ENTITY_POSITION(g_car, FALSE);
    if (sayIt) util::notify("%s", i18n::tr("Left the garage: drive off").c_str());
    ui::refresh();
}
// Kerosene unloaded in the garage (Insert, Unload Kerosene): the car let go, you shown, the camera off, without waiting
// (the new copy knows nothing of the garage, and its ticks never clean up after this one: CodeRabbit, #377)
void unloadNow() {
    if (!g_on) return;
    g_on = false;
    camOff();
    if (game::exists(game::me())) ENTITY::SET_ENTITY_VISIBLE(game::me(), TRUE);
    if (game::exists(g_car)) ENTITY::FREEZE_ENTITY_POSITION(g_car, FALSE);
}
void enter() {
    static const bool s_unloadHandler = util::onPluginUnload(&unloadNow);
    (void)s_unloadHandler;
    if (g_on) return util::notify("%s", i18n::tr("You're in the garage").c_str());
    loadSpot();
    if (!g_haveSpot) return util::notify("%s", i18n::tr("No garage spot yet: go to a quiet, well lit place and select Set Garage Spot Here").c_str());
    const Ped me = game::me();
    if (!game::exists(me)) return;
    const Entity mover = game::mover();
    g_from = game::coords(mover);
    g_fromHeading = game::heading(mover);
    const Vehicle v = game::vehicle();
    g_on = true;
    g_turn = 200.f, g_zoom = 1.f, g_lift = 0.f;
    if (game::exists(v)) {
        g_cameWith = v;
        park(v);
        util::notify("%s", i18n::tr("In the garage: change anything, the camera turns with Q / E (Z / X zoom)").c_str());
    } else {
        g_cameWith = Vehicle{};
        g_car = Vehicle{};
        game::teleport(me, game::vec(kSpotX + 3.f, kSpotY, kSpotZ + 0.2f));
        util::notify("%s", i18n::tr("In the garage: Choose a Car to put one on the spot").c_str());
    }
    ui::refresh();
}
void leave(bool keepCar) {
    if (!g_on) return;
    const Vehicle v = g_car;
    end(false);
    const Ped me = game::me();
    if (keepCar && game::exists(v)) {
        if (game::vehicle() != v) PED::SET_PED_INTO_VEHICLE(me, v, -1);
        game::teleport(v, game::vec(g_from.x, g_from.y, g_from.z + 0.5f));
        ENTITY::SET_ENTITY_HEADING(v, g_fromHeading);
        VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(v, FALSE, 0, FALSE);
    } else {
        if (game::exists(game::vehicle())) TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
        game::teleport(me, game::vec(g_from.x, g_from.y, g_from.z + 0.5f));
        ENTITY::SET_ENTITY_HEADING(me, g_fromHeading);
    }
    util::notify("%s", i18n::tr(keepCar ? "Back where you were, in the car" : "Back where you were").c_str());
}
void driveOut() {
    if (!g_on) return;
    const Vehicle v = g_car;
    end(false);
    if (!game::exists(v)) return;
    if (game::vehicle() != v) PED::SET_PED_INTO_VEHICLE(game::me(), v, -1);
    ENTITY::FREEZE_ENTITY_POSITION(v, FALSE);  // the spot is open ground: drive off from where it stands
    util::notify("%s", i18n::tr("Out of the garage: drive safe").c_str());
}
}  // namespace

bool active() { return g_on; }
// The car you arrived in, while the garage is open: the Spawner's Despawn Previous leaves it (it waits beside the spot)
Vehicle arrivalCar() { return g_on ? g_cameWith : Vehicle{}; }

void tick(double now) {
    if (!g_on) return;
    const Ped me = game::me();
    if (!game::exists(me) || ENTITY::IS_ENTITY_DEAD(me)) return end(true);
    // a car you got into or spawned here (Choose a Car) takes the spot; one spawned here before it goes
    const Vehicle v = game::vehicle();
    if (game::exists(v) && v != g_car) {
        Vehicle old = g_car;
        park(v);
        if (game::exists(old) && old != g_cameWith) game::deleteEntity(old);
        else if (game::exists(old)) {  // the car you came in: parked beside the spot, not deleted
            ENTITY::FREEZE_ENTITY_POSITION(old, FALSE);
            const Vector3 side = game::offset(v, 6.f, -2.f, 0.f);
            game::teleport(old, game::vec(side.x, side.y, kSpotZ + 0.5f));
        }
    }
    // walked or drove off the spot (a mission, a teleport): the garage closes
    const Vector3 p = game::coords(game::mover());
    const float dx = p.x - kSpotX, dy = p.y - kSpotY;
    if (dx * dx + dy * dy > 60.f * 60.f) return end(true);
    // the menu closed for 2 s: the garage closes there (2026-12-20: the car was held on its spot while you tried to drive
    // out, and you couldn't leave): camera back, car free, you shown, drive out of the door
    static double s_closedSince = -1;
    if (ui::isOpen()) s_closedSince = -1;
    else if (s_closedSince < 0) s_closedSince = now;
    else if (now - s_closedSince > 2.0) { s_closedSince = -1; return end(true); }
    if (game::exists(g_car) && game::vehicle() == g_car) ENTITY::FREEZE_ENTITY_POSITION(g_car, TRUE);
    ENTITY::SET_ENTITY_VISIBLE(me, FALSE);  // only the car shows in the garage (you sit in it, out of sight)
    camTick(now);
}

int buildMenu() {
    if (g_page >= 0) return g_page;
    g_page = ui::create("Garage Edition", "vehicle_garage");
    const int spawner = vehicles::buildSpawner();
    const int shop = vshop::buildMenu();
    const int wheels = vshop::wheelsMenu();
    const int saved = vsaved::buildMenu();
    ui::get(g_page).rebuild = [spawner, shop, wheels, saved](ui::Menu& m) {
        if (!g_on) {
            loadSpot();
            m.info("Garage Edition", i18n::tr("A custom car creator on a spot you choose: pick a car, change any part, paint, wrap or "
                   "version with a live view of the car, save the build, drive it off."), [] { return i18n::tr("EXP"); });
            m.action("Enter the Garage", "Takes you to your garage spot, with the vehicle you're in (or none: Choose a Car there). You come "
                     "back where you were when you leave.", [] { enter(); });
            m.action("Set Garage Spot Here", "This place becomes the garage: the car stands here, facing the way you face now. Pick a "
                     "quiet, well lit place with room around the car.", [] { setSpot(); ui::refresh(); });
            m.info("Garage Spot", "Where Enter the Garage takes you.", [] {
                return g_haveSpot ? util::fmt("%.0f, %.0f", kSpotX, kSpotY) : i18n::tr("not set");
            });
            return;
        }
        m.link("Choose a Car", spawner, "Every vehicle: rest on one to see it, select to put it on the garage's spot (the one there goes; the "
               "car you came in waits by the door).");
        m.link("Mod Shop", shop, "Every slot and part: performance (engine, brakes, gearbox, suspension...), body kit, lights, interior, "
               "plates, liveries and wraps, special builds' parts. In the garage resting on a part shows it on the car; leaving the "
               "page puts back what was there; select keeps it.");
        m.link("Wheels & Tires", wheels, "Rims, tires, sizes, camber, ride height, grip.");
        if (vehicles::modsMenu() >= 0)
            m.link("Paint, Nitrous & Presets", vehicles::modsMenu(), "Custom paint (any colour), nitrous, the game's presets (special builds: "
                   "police, taxi, news, factory trims).");
        m.link("Saved Vehicles", saved, "Save this build in a slot, or bring a saved one back.");
        m.info("Camera", "Right stick turns around the car and raises or lowers the view, LT / RT zoom (keyboard: Q / E turn, Z / X zoom).");
        m.action("Drive It Out", "Ends the garage here: the car is yours to drive off.", [] { driveOut(); });
        m.action("Leave in This Car", "Back where you came from, in this car.", [] { leave(true); });
        m.action("Leave Without It", "Back where you came from, on foot (the car stays here).", [] { leave(false); });
    };
    return g_page;
}
}  // namespace garage
