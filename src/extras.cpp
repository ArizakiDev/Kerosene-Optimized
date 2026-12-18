// Kerosene - Extras (0.14.2): ways into buildings, chaos, fun, scenes, races, profiles and your own radio.
//
// tick() runs on the UI fiber every frame; whatever has to wait for the game (making a vehicle or a ped) is a job on the
// worker fiber. Every switch here is off at each game start and Unload Kerosene turns them all off (off()).
//
// Doors: the SDK has no native that unlocks one. "Ghost Doors" and "Step Through" go through them instead: the object
// in front of you loses its collision until you're past it, or you're moved to the other side.
#include "kerosene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32) && defined(_MSC_VER)
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace extras {
namespace {
// ---- switches -------------------------------------------------------------------------------------------------------
bool g_ghostDoors = false;
bool g_meteors = false, g_blackHole = false, g_launcher = false, g_carRain = false, g_animalRain = false;
bool g_hornBoost = false, g_drift = false, g_forceField = false, g_bulletTime = false, g_fireworks = false;
bool g_photo = false;
bool g_superPunch = false, g_tornado = false;
double g_nextPunch = 0;
Vector3 g_twister{}, g_twisterStep{};

double g_now = 0;
double g_nextDoor = 0, g_nextMeteor = 0, g_nextRain = 0, g_nextShot = 0, g_nextList = 0, g_nextFirework = 0;
bool g_slowed = false;
Vector3 g_holeAt{};
std::vector<Ped> g_peds;
std::vector<Vehicle> g_cars;
std::vector<Entity> g_made;  // vehicles and animals the chaos made, oldest first
constexpr size_t kMaxMade = 14;

float rnd(float a, float b) { return a + (b - a) * float(std::rand()) / float(RAND_MAX); }

Vector3 add(Vector3 a, Vector3 b) { return game::vec(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 mul(Vector3 a, float f) { return game::vec(a.x * f, a.y * f, a.z * f); }

Vector3 camDir() {
    const Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    const float k = game::rotIsDegrees() ? 0.01745329f : 1.f;
    const float x = r.x * k, z = r.z * k;
    return game::vec(-std::sin(z) * std::cos(x), std::cos(z) * std::cos(x), std::sin(x));
}

Vector3 around(float from, float to) {
    const Vector3 me = game::coords(game::me());
    const float a = rnd(0.f, 6.2831853f), d = rnd(from, to);
    return game::vec(me.x + std::cos(a) * d, me.y + std::sin(a) * d, me.z);
}

// ---- files --------------------------------------------------------------------------------------------------------
std::filesystem::path file(const wchar_t* name) { return std::filesystem::path(util::dataDir() + name); }

std::vector<std::string> readLines(const wchar_t* name) {
    std::vector<std::string> out;
    std::ifstream f(file(name));
    std::string line;
    while (f && std::getline(f, line))
        if (!line.empty()) out.push_back(line);
    return out;
}

bool writeLines(const wchar_t* name, const std::vector<std::string>& lines) {
    std::ofstream f(file(name));
    if (!f) return false;
    for (const std::string& l : lines) f << l << '\n';
    return bool(f);
}

// ---- ways into buildings ------------------------------------------------------------------------------------------
struct Door {
    Entity e;
    Vector3 at;
};
std::vector<Door> g_doors;  // objects whose collision is off now

void closeDoors(bool all) {
    const Vector3 me = game::coords(game::me());
    for (size_t i = g_doors.size(); i-- > 0;) {
        if (!all && game::dist(me, g_doors[i].at) < 4.f) continue;
        if (game::exists(g_doors[i].e)) ENTITY::SET_ENTITY_COLLISION(g_doors[i].e, TRUE, TRUE, TRUE);
        g_doors.erase(g_doors.begin() + long(i));
    }
}

// The object just ahead, at chest height: its collision goes until you're 4 m away again.
void tickGhostDoors() {
    if (g_now < g_nextDoor) return;
    g_nextDoor = g_now + 0.1;
    closeDoors(false);
    const Ped me = game::me();
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) return;
    const Vector3 from = add(game::coords(me), game::vec(0.f, 0.f, 0.2f));
    const Vector3 to = add(game::offset(me, 0.f, 1.2f, 0.f), game::vec(0.f, 0.f, 0.2f));
    Vector3 at{};
    Entity hit;
    if (weapons::probeLine(from, to, me, at, hit) != weapons::ProbeResult::Hit) return;
    if (!game::exists(hit) || ENTITY::IS_ENTITY_A_PED(hit) || ENTITY::IS_ENTITY_A_VEHICLE(hit)) return;
    ENTITY::SET_ENTITY_COLLISION(hit, FALSE, FALSE, FALSE);
    g_doors.push_back({hit, at});
}

void stepThrough(float metres) {
    const Ped me = game::me();
    if (!game::exists(me)) return;
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) return util::notify("Get out of the vehicle first");
    Vector3 to = game::offset(me, 0.f, metres, 0.f);
    to.z = game::coords(me).z;
    game::teleport(me, to);
}

void loadInterior() {
    const int id = INTERIOR::GET_INTERIOR_AT_COORDS(game::coords(game::me()));
    if (!id) return util::notify("No interior here");
    INTERIOR::PIN_INTERIOR_IN_MEMORY(id);
    util::notify("Interior kept loaded");
}

// Jason's and Lucia's houses: the location list has neither, so you stand there once and save it.
void saveHome(const wchar_t* name) {
    const Vector3 p = game::coords(game::me());
    if (!writeLines(name, {util::fmt("%f %f %f", p.x, p.y, p.z)})) return util::notify("Couldn't save it");
    util::notify("House saved");
}

void goHome(const wchar_t* name) {
    const std::vector<std::string> l = readLines(name);
    Vector3 p{};
    if (l.empty() || !(std::istringstream(l[0]) >> p.x >> p.y >> p.z))
        return util::notify("No house saved yet: stand in it and use Save My Spot");
    game::teleport(game::mover(), p);
}

// ---- chaos ----------------------------------------------------------------------------------------------------------
void forgetOldest() {
    while (g_made.size() > kMaxMade) {
        if (game::exists(g_made.front())) game::deleteEntity(g_made.front());
        g_made.erase(g_made.begin());
    }
}

void dropOne(bool animal, Vector3 at, Vector3 push) {
    static const char* const kCars[] = {"tempesta", "sultan", "blista2", "bison", "dubsta", "futo", "emerus", "mesa", "rebel"};
    static const char* const kAnimals[] = {"a_c_alligator_01", "a_c_goosecanada_01", "a_c_turkeywild_01", "a_c_parrot_01"};
    const uint64_t key = util::modelKey(animal ? kAnimals[std::rand() % 4] : kCars[std::rand() % 9]);
    jobs::post("Chaos", [animal, key, at, push] {
        if (!game::loadModel(key, 3000)) return;
        Entity made;
        if (animal) {
            Ped p;
            if (game::createPed(key, at, 0.f, &p)) made = p;
        } else {
            Vehicle v;
            if (game::createVehicle(key, at, rnd(0.f, 6.28f), &v)) made = v;
        }
        game::releaseModel(key);
        if (!made.valid() || !game::exists(made)) return;
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(made, TRUE, TRUE);
        ENTITY::SET_ENTITY_VELOCITY(made, push);
        g_made.push_back(made);
        forgetOldest();
    });
}

void tickChaos() {
    if (g_meteors && g_now >= g_nextMeteor) {  // never closer than 12 m
        g_nextMeteor = g_now + rnd(0.3f, 0.9f);
        Vector3 at = around(12.f, 45.f);
        float z = 0;
        if (game::groundZ(add(at, game::vec(0, 0, 30.f)), &z)) at.z = z;
        FIRE::ADD_EXPLOSION(at, 2, 1.0f, TRUE, FALSE, 0.6f);
    }
    if (g_fireworks && g_now >= g_nextFirework) {
        g_nextFirework = g_now + rnd(0.25f, 0.8f);
        const int kind = std::rand() % 3;
        FIRE::ADD_EXPLOSION(add(around(20.f, 60.f), game::vec(0, 0, rnd(25.f, 45.f))), kind == 0 ? 0 : kind == 1 ? 2 : 9,
                            0.5f, TRUE, FALSE, 0.0f);
    }
    if ((g_carRain || g_animalRain) && g_now >= g_nextRain && !jobs::busy()) {
        g_nextRain = g_now + 1.2;
        const bool animal = g_animalRain && (!g_carRain || std::rand() % 2);
        dropOne(animal, add(around(8.f, 30.f), game::vec(0, 0, 25.f)), game::vec(0, 0, -5.f));
    }
    if (g_launcher && g_now >= g_nextShot && !jobs::busy() && PED::IS_PED_SHOOTING(game::me())) {
        g_nextShot = g_now + 0.7;
        const Vector3 dir = camDir();
        dropOne(false, add(game::coords(game::me()), add(mul(dir, 7.f), game::vec(0, 0, 1.f))), mul(dir, 60.f));
    }
}

// Black Hole and Force Field move what's near: the list is read four times a second, the pushes are every frame.
void tickPulls() {
    if (!g_blackHole && !g_forceField && !g_tornado) return;
    if (g_now >= g_nextList) {
        g_nextList = g_now + 0.25;
        g_peds = game::nearbyPeds(70.f, 32);
        g_cars = game::nearbyVehicles(70.f, 32);
        if (g_tornado) g_twister = add(g_twister, g_twisterStep);
    }
    const Vector3 me = game::coords(game::me());
    const Vehicle mine = game::vehicle();
    auto move = [&](const Entity& e) {
        if (!game::exists(e) || e == game::me() || e == mine) return;
        const Vector3 p = game::coords(e);
        if (g_tornado) {
            const float dx = p.x - g_twister.x, dy = p.y - g_twister.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < 22.f) {  // round the funnel, drawn towards it and lifted
                const float n = std::max(d, 1.f), lift = p.z - g_twister.z < 30.f ? 7.f : -2.f;
                ENTITY::SET_ENTITY_VELOCITY(e, game::vec((-dy * 18.f - dx * 6.f) / n, (dx * 18.f - dy * 6.f) / n, lift));
                return;
            }
        }
        if (g_blackHole) {
            const float d = game::dist(p, g_holeAt);
            if (d > 1.f) ENTITY::SET_ENTITY_VELOCITY(e, mul(game::vec(g_holeAt.x - p.x, g_holeAt.y - p.y, g_holeAt.z - p.z),
                                                          std::min(30.f, 8.f + d * 0.5f) / d));
        } else if (g_forceField) {
            const float d = game::dist(p, me);
            if (d > 0.5f && d < 10.f)
                ENTITY::SET_ENTITY_VELOCITY(e, add(mul(game::vec(p.x - me.x, p.y - me.y, 0.f), 18.f / d), game::vec(0, 0, 4.f)));
        }
    };
    for (const Ped& p : g_peds) move(p);
    for (const Vehicle& v : g_cars) move(v);
}

// Super Punch: what you hit by hand flies off. Ten times a second, whatever near you took damage from you.
void tickPunch() {
    if (!g_superPunch || g_now < g_nextPunch) return;
    g_nextPunch = g_now + 0.1;
    const Ped me = game::me();
    if (game::vehicle().valid() || PED::IS_PED_SHOOTING(me)) return;
    const Vector3 from = game::coords(me);
    auto punch = [&](const Entity& e) {
        if (!game::exists(e) || e == me || !ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(e, me, TRUE, FALSE)) return;
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(e);
        const Vector3 p = game::coords(e);
        const float d = std::max(0.5f, game::dist(p, from));
        ENTITY::SET_ENTITY_VELOCITY(e, game::vec((p.x - from.x) * 35.f / d, (p.y - from.y) * 35.f / d, 9.f));
    };
    for (const Ped& p : game::nearbyPeds(5.f, 8)) punch(p);
    for (const Vehicle& v : game::nearbyVehicles(7.f, 4)) punch(v);
}

// ---- police and missions --------------------------------------------------------------------------------------------
// From SixEyedVixen's pull request #68 to ACDevkit/Kerosene. The native ids, their arguments and the order of the calls
// are worldsmith's findings (release/THIRD-PARTY.txt).
constexpr uint64_t kLaw = 0x11CA4541;  // the law faction
constexpr uint32_t kTiers[7] = {0, 0xDCE6E966u, 0xB846A9F9u, 0x79899614u, 0x622EEB4Eu, 0x5D81EFFBu, 0x9326A70Cu};
int g_tier = 0;
bool g_tierLock = false, g_anywhere = false, g_autoSkip = false, g_faded = false;
double g_nextPolice = 0, g_failAt = 0;

template <typename... A> uint64_t ask(uint64_t id, A... a) { return vh::invoke<uint64_t>(id, a...); }
template <typename... A> void tell(uint64_t id, A... a) { vh::invoke<void>(id, a...); }

int tierOf(const Ped& p) {
    const uint32_t h = uint32_t(ask(0x1DF6322485C715F2ull, p, kLaw, p, uint64_t(1)));
    for (int i = 0; i < 7; ++i)
        if (kTiers[i] == h) return i;
    return 0;
}

void setTier(const Ped& p, int n) {
    tell(0xD2E370F78B14A944ull, p, kLaw, uint64_t(0), uint64_t(0));  // clear the standing
    if (n > 0)
        tell(0xBB220F6518A9D70Eull, p, kLaw, p, uint64_t(kTiers[n % 7]), uint64_t(1), uint64_t(1), -1.0f, uint64_t(0));
}

// Down or arrested arms it for 30 s; once the screen has faded out, the fail screen's skip button is pressed in pulses.
void tickFail(const Ped& p) {
    const bool down = (ask(0x7736AFC7CCE82124ull, p, uint64_t(1)) & 0xFF) || (ask(0x9C3A7C8B37E7C516ull, p, uint64_t(1)) & 0xFF);
    if (g_failAt != 0 && g_now - g_failAt > 30.0) { g_failAt = 0; g_faded = false; }
    if (g_failAt == 0) {
        if (down) g_failAt = g_now;
        return;
    }
    const bool dark = (ask(0x20D007B80AB8D37Full) & 0xFF) != 0;
    if (dark) g_faded = true;
    if (!g_faded) return;
    if (!dark) { g_failAt = 0; g_faded = false; return; }
    const int t = int((g_now - g_failAt) * 1000.0) % 1000;
    if (t % 500 < 200) tell(0x045C4FA1175DA798ull, uint64_t(t < 500 ? 0 : 2), uint64_t(0xFBD7B3E6u), 1.0f);
}

void tickPolice() {
    const Ped p = game::me();
    if (g_anywhere) {
        if (ask(0x1DCC2C16FEAFF6BFull, p, uint64_t(0)) & 0xFF) tell(0xF3EC1BE581569450ull, p, uint64_t(0));
        tell(0x2A060376D68F6D60ull, uint64_t(uint32_t(game::player())), uint64_t(0));  // the player may fire
    }
    if (g_autoSkip) tickFail(p);
    if (!g_tierLock || g_now < g_nextPolice) return;
    g_nextPolice = g_now + 0.5;
    if (tierOf(p) != g_tier) setTier(p, g_tier);
}

void filthyCar() {
    const Vehicle v = game::vehicle();
    if (!game::exists(v)) return util::notify("Get in a vehicle first");
    for (uint64_t id : {0x116EA2F58A73CB9Full, 0x9B34CD75B2EA1B68ull, 0x5575CDEB38C8B5A0ull, 0x9042E078A5544F60ull})
        tell(id, v, 1.0f);  // dirt, mud, interior, wet
    util::notify("As filthy as it gets");
}

// ---- driving fun ------------------------------------------------------------------------------------------------------
Vector3 g_lastPos{};
bool g_havePos = false;
Vector3 g_slide{};  // drift: the momentum kept while you turn

void tickDriving(float dt) {
    const Vehicle v = game::vehicle();
    if ((!g_hornBoost && !g_drift) || !game::driverSeat() || !game::exists(v)) {
        g_havePos = false;
        return;
    }
    const float speed = ENTITY::GET_ENTITY_SPEED(v);
    if (g_hornBoost && ui::keyDown('E') && speed < 90.f) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, speed + 25.f * dt, FALSE);
    if (!g_drift || dt <= 0.f) return;
    const Vector3 p = game::coords(v);
    const bool drifting = ui::keyDown(0x10 /* Shift */) && speed > 8.f;
    if (!drifting || !g_havePos) {
        g_slide = g_havePos ? game::vec((p.x - g_lastPos.x) / dt, (p.y - g_lastPos.y) / dt, 0.f) : game::vec(0, 0, 0);
    } else {
        const float turn = (ui::keyDown('A') ? 1.f : 0.f) - (ui::keyDown('D') ? 1.f : 0.f);
        if (turn != 0.f) ENTITY::SET_ENTITY_HEADING(v, game::heading(v) + turn * 1.3f * dt);  // radians
        const Vector3 ahead = game::offset(v, 0.f, 1.f, 0.f);
        const float k = std::min(1.f, 0.9f * dt);  // how fast the momentum follows the nose
        g_slide.x += ((ahead.x - p.x) * speed - g_slide.x) * k;
        g_slide.y += ((ahead.y - p.y) * speed - g_slide.y) * k;
        ENTITY::SET_ENTITY_VELOCITY(v, game::vec(g_slide.x, g_slide.y, -1.f));
    }
    g_lastPos = p;
    g_havePos = true;
}

// ---- gravity gun ----------------------------------------------------------------------------------------------------
Entity g_held;
float g_reach = 8.f;
bool g_gravityGun = false;

void tickGravityGun() {
    const bool key = g_gravityGun && !ui::isOpen() && ui::keyDown('G');
    if (key && !g_held.valid()) {
        const Vector3 from = CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 at{};
        Entity hit;
        if (weapons::probeLine(from, add(from, mul(camDir(), 60.f)), game::me(), at, hit) == weapons::ProbeResult::Hit &&
            game::exists(hit) && hit != game::me()) {
            g_held = hit;
            g_reach = std::max(5.f, std::min(20.f, game::dist(from, game::coords(hit))));
        }
    }
    if (!g_held.valid()) return;
    if (!game::exists(g_held)) {
        g_held = Entity{};
        return;
    }
    if (key) {
        game::teleport(g_held, add(CAM::GET_FINAL_RENDERED_CAM_COORD(), mul(camDir(), g_reach)));
        ENTITY::SET_ENTITY_VELOCITY(g_held, game::vec(0, 0, 0));
    } else {
        ENTITY::SET_ENTITY_VELOCITY(g_held, mul(camDir(), 45.f));
        g_held = Entity{};
    }
}

// ---- time: bullet time and photo mode -----------------------------------------------------------------------------
void tickTime() {
    const Ped me = game::me();
    const bool bullet = g_bulletTime && PLAYER::IS_PLAYER_FREE_AIMING(game::player()) &&
                        (PED::IS_PED_JUMPING(me) || ENTITY::IS_ENTITY_IN_AIR(me));
    if (g_photo) {
        MISC::SET_TIME_SCALE(0.02f);
        g_slowed = true;
    } else if (bullet) {
        MISC::SET_TIME_SCALE(0.3f);
        g_slowed = true;
    } else if (g_slowed) {
        MISC::SET_TIME_SCALE(1.0f);
        g_slowed = false;
    }
}

bool g_cleanBefore = false;
void photoChanged() {
    if (g_photo) {
        g_cleanBefore = ui::settings.cleanMode;
        ui::settings.cleanMode = true;
        freecam::ghost(true);
    } else {
        ui::settings.cleanMode = g_cleanBefore;
        freecam::ghost(false);
    }
}

// ---- private chauffeur --------------------------------------------------------------------------------------------
Ped g_driver;

void dismissDriver() {
    if (g_driver.valid() && game::exists(g_driver)) game::deleteEntity(g_driver);
    g_driver = Ped{};
}

void chauffeur() {
    const Vehicle v = game::vehicle();
    if (!game::exists(v)) return util::notify("Get in a vehicle first");
    if (!HUD::IS_WAYPOINT_ACTIVE()) return util::notify("No waypoint set");
    const Vector3 to = MAP::_GET_WAYPOINT_COORDS();
    jobs::post("Calling a chauffeur", [v, to] {
        dismissDriver();
        const uint64_t key = util::modelKey("a_m_m_aa_corporate_formal_mixed_high_00");
        if (!game::loadModel(key, 5000)) return util::notify("Couldn't get a chauffeur");
        if (game::driverSeat()) PED::SET_PED_INTO_VEHICLE(game::me(), v, 0);
        WAIT(0);
        Ped p;
        const bool ok = game::createPed(key, add(game::coords(v), game::vec(0, 0, 2.f)), 0.f, &p);
        game::releaseModel(key);
        if (!ok || !game::exists(v)) return util::notify("Couldn't get a chauffeur");
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
        PED::SET_PED_INTO_VEHICLE(p, v, -1);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
        TASK::TASK_VEHICLE_DRIVE_TO_COORD(p, v, to, 22.f, 0, Hash(game::modelOf(v)), 786603, 6.f, -1.f);
        g_driver = p;
        util::notify("Your chauffeur is driving to the waypoint");
    });
}

// ---- stunt ramp -----------------------------------------------------------------------------------------------------
std::vector<Entity> g_ramps;

void clearRamps() {
    for (Entity& e : g_ramps)
        if (game::exists(e)) game::deleteEntity(e);
    g_ramps.clear();
}

void placeRamp() {
    jobs::post("Placing a ramp", [] {
        const uint64_t key = util::modelKey("sb_23_sj152_scaffolding_ramp");
        const Entity me = game::mover();
        Vector3 at = game::offset(me, 0.f, 16.f, 0.f);
        float z = 0;
        if (game::groundZ(at, &z)) at.z = z;
        Object o;
        const bool ok = game::loadModel(key, 5000) && game::createObject(key, at, &o);
        game::releaseModel(key);
        if (!ok) return util::notify("Couldn't place a ramp");
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(o, TRUE, TRUE);
        ENTITY::SET_ENTITY_HEADING(o, game::heading(me));
        ENTITY::FREEZE_ENTITY_POSITION(o, TRUE);
        g_ramps.push_back(o);
    });
}

// ---- races ----------------------------------------------------------------------------------------------------------
std::vector<Vector3> g_course;
int g_slot = 1, g_next = -1;  // the point to reach now (-1: not racing)
double g_started = 0, g_best = 0;

std::wstring courseFile() { return L"race" + std::to_wstring(g_slot) + L".txt"; }

void loadCourse() {
    g_course.clear();
    g_next = -1;
    util::Ini ini;
    ini.load(util::dataDir() + L"records.txt");
    g_best = ini.geti("race" + std::to_string(g_slot), 0) / 1000.0;
    for (const std::string& line : readLines(courseFile().c_str())) {
        Vector3 p{};
        if (std::istringstream(line) >> p.x >> p.y >> p.z) g_course.push_back(p);
    }
}

void saveCourse() {
    std::vector<std::string> lines;
    for (const Vector3& p : g_course) lines.push_back(util::fmt("%f %f %f", p.x, p.y, p.z));
    writeLines(courseFile().c_str(), lines);
}

void startRace() {
    loadCourse();
    if (g_course.size() < 2) return util::notify("Add at least two checkpoints first");
    g_next = 0;
    g_started = util::now();
    util::notify("Go! %d checkpoints", int(g_course.size()));
}

void tickRace() {
    if (g_next < 0 || g_next >= int(g_course.size())) return;
    const Vector3 target = g_course[size_t(g_next)];
    const float d = game::dist(game::coords(game::me()), target);
    float sx = 0, sy = 0;
    if (game::worldToScreen(add(target, game::vec(0, 0, 1.5f)), &sx, &sy))
        ui::text(util::fmt("[ %d/%d  %.0f m ]", g_next + 1, int(g_course.size()), d), sx, sy, 0.022f, 0xFFD23CFF, 1);
    ui::text(util::fmt("%.1f s", util::now() - g_started), 0.5f, 0.08f, 0.032f, 0xFFFFFFFF, 1);
    if (d > 9.f || ++g_next < int(g_course.size())) return;
    const double t = util::now() - g_started;
    g_next = -1;
    if (g_best == 0 || t < g_best) {
        g_best = t;
        util::Ini ini;
        ini.load(util::dataDir() + L"records.txt");
        ini.seti("race" + std::to_string(g_slot), int(t * 1000.0));
        ini.save(util::dataDir() + L"records.txt", "# Kerosene records\n");
    }
    util::notify("Finished in %.2f s (best %.2f s)", t, g_best);
}

// ---- profiles: every on/off row that's on, saved by page and label ------------------------------------------------
int g_profile = 1;

std::wstring profileFile() { return L"profile" + std::to_wstring(g_profile) + L".txt"; }

void saveProfile() {
    std::vector<std::string> lines;
    for (int m = 0; m < ui::menuCount(); ++m)
        for (const ui::Item& it : ui::get(m).items)
            if (it.type == ui::Type::Toggle && it.b && *it.b && it.b != &g_photo && !it.key.empty())
                lines.push_back(ui::pageName(m) + "|" + it.key);
    if (!writeLines(profileFile().c_str(), lines)) return util::notify("Couldn't save it");
    util::notify("Profile saved: %d switch(es) on", int(lines.size()));
}

void loadProfile() {
    const std::vector<std::string> lines = readLines(profileFile().c_str());
    if (lines.empty()) return util::notify("This profile is empty");
    int n = 0;
    for (const std::string& line : lines)
        for (int m = 0; m < ui::menuCount(); ++m) {
            if (line.compare(0, line.find('|'), ui::pageName(m)) != 0) continue;
            for (ui::Item& it : ui::get(m).items)
                if (it.type == ui::Type::Toggle && it.b && !*it.b && line.substr(line.find('|') + 1) == it.key) {
                    ui::setToggle(it, true);
                    ++n;
                }
        }
    util::notify("Profile loaded: %d switch(es) turned on", n);
}

// ---- your own radio: the .mp3 / .wav files of Kerosene\radio, through Windows ------------------------------------
int g_track = -1, g_volume = 60;
bool g_playing = false;
double g_nextRadio = 0;

std::vector<std::wstring> tracks() {
    std::vector<std::wstring> out;
    std::error_code ec;
    const std::filesystem::path dir = file(L"radio");
    std::filesystem::create_directories(dir, ec);
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::wstring ext = it->path().extension().wstring();
        for (wchar_t& c : ext) c = wchar_t(towlower(c));
        if (ext == L".mp3" || ext == L".wav") out.push_back(it->path().wstring());
    }
    std::sort(out.begin(), out.end());
    return out;
}

#if defined(_WIN32) && defined(_MSC_VER)
bool mci(const std::wstring& cmd, wchar_t* out = nullptr, unsigned n = 0) {
    return mciSendStringW(cmd.c_str(), out, n, nullptr) == 0;
}
void stopRadio() {
    mci(L"close kerosene_radio");
    g_playing = false;
}
void setVolume() { mci(L"setaudio kerosene_radio volume to " + std::to_wstring(g_volume * 10)); }
bool playFile(const std::wstring& path) {
    mci(L"close kerosene_radio");
    if (!mci(L"open \"" + path + L"\" type mpegvideo alias kerosene_radio")) return false;
    setVolume();
    return mci(L"play kerosene_radio");
}
bool finished() {
    wchar_t mode[32] = {};
    return !mci(L"status kerosene_radio mode", mode, 32) || std::wstring(mode) == L"stopped";
}
#else
void stopRadio() { g_playing = false; }
void setVolume() {}
bool playFile(const std::wstring&) { return true; }
bool finished() { return false; }
#endif

void nextTrack() {
    const std::vector<std::wstring> list = tracks();
    if (list.empty()) return util::notify("Put .mp3 or .wav files in Kerosene\\radio first");
    g_track = (g_track + 1) % int(list.size());
    g_playing = playFile(list[size_t(g_track)]);
    g_nextRadio = util::now() + 1.0;
    if (g_playing) util::notify("Now playing: %s", util::toUtf8(std::filesystem::path(list[size_t(g_track)]).stem().wstring()).c_str());
    else util::notify("Windows couldn't play that file");
}

void tickRadio() {
    if (!g_playing || g_now < g_nextRadio) return;
    g_nextRadio = g_now + 1.0;
    if (finished()) nextTrack();
}
}  // namespace

// ============================================================================================
//  public
// ============================================================================================
int buildMenu() {
    const int main = ui::create("Extras");
    const int doors = ui::create("Buildings");
    const int chaos = ui::create("Chaos");
    const int fun = ui::create("Fun");
    const int races = ui::create("Races");
    const int radio = ui::create("My Radio");
    const int police = ui::create("Police and Missions");

    ui::get(police)
        .list("Criminal Status", &g_tier, {"None", "1 star", "2 stars", "3 stars", "4 stars", "5 stars", "6 stars"},
              "The tier the law knows you by. Changing it sets it at once.", [] { setTier(game::me(), g_tier); })
        .exp()
        .noSave()
        .toggle("Lock Criminal Status", &g_tierLock, "Keeps the criminal status above, whatever you do.")
        .exp()
        .noSave()
        .toggle("Weapons Anywhere", &g_anywhere, "Lets you pick and fire weapons where the game normally blocks them.")
        .exp()
        .noSave()
        .toggle("Auto-Skip When You Fail", &g_autoSkip, "When you're wasted or busted on a mission, presses the fail screen's "
                "skip option for you.")
        .exp()
        .noSave()
        .action("Make It Filthy", "Covers the vehicle you're in with dirt and mud.", filthyCar)
        .exp();

    ui::get(doors)
        .toggle("Ghost Doors", &g_ghostDoors, "On foot, the object right in front of you lets you through (a locked door, a gate), "
                "and is solid again once you're past. Walls that are part of the building stay solid: use Step Through.",
                [] { if (!g_ghostDoors) closeDoors(true); })
        .noSave()
        .action("Step Through", "Moves you 2 m forward, through a locked door or a thin wall.", [] { stepThrough(2.f); })
        .action("Step Further", "Moves you 5 m forward.", [] { stepThrough(5.f); })
        .action("Load This Interior", "Asks the game to keep the interior you're standing in loaded.", loadInterior)
        .action("Save My Spot as Jason's House", "Stand where you want to come back to, then select.", [] { saveHome(L"home_jason.txt"); })
        .action("Go to Jason's House", "To the spot you saved.", [] { goHome(L"home_jason.txt"); })
        .action("Save My Spot as Lucia's House", "Stand where you want to come back to, then select.", [] { saveHome(L"home_lucia.txt"); })
        .action("Go to Lucia's House", "To the spot you saved.", [] { goHome(L"home_lucia.txt"); });

    ui::get(chaos)
        .toggle("Meteor Rain", &g_meteors, "Explosions fall around you, never closer than 12 m. God Mode is a good idea.")
        .noSave()
        .toggle("Black Hole", &g_blackHole, "Opens 25 m in front of you and pulls people and vehicles into it.", [] {
            if (g_blackHole) g_holeAt = add(game::coords(game::me()), add(mul(camDir(), 25.f), game::vec(0, 0, 8.f)));
        })
        .noSave()
        .toggle("Tornado", &g_tornado, "A funnel 30 m ahead that drifts off, spinning and lifting people and vehicles.", [] {
            if (!g_tornado) return;
            const Vector3 dir = camDir();
            g_twister = add(game::coords(game::me()), game::vec(dir.x * 30.f, dir.y * 30.f, 0.f));
            g_twisterStep = game::vec(dir.x * 0.6f, dir.y * 0.6f, 0.f);
        })
        .noSave()
        .toggle("Vehicle Launcher", &g_launcher, "Each shot also throws a car where you aim. Old ones are deleted.")
        .noSave()
        .toggle("Vehicle Rain", &g_carRain, "Cars fall around you. 14 at most, the oldest go.")
        .noSave()
        .toggle("Animal Rain", &g_animalRain, "Animals fall around you.")
        .noSave()
        .toggle("Fireworks", &g_fireworks, "Bursts in the sky around you.")
        .noSave()
        .action("Clean Up", "Deletes the cars and animals the chaos made.", [] {
            for (Entity& e : g_made)
                if (game::exists(e)) game::deleteEntity(e);
            g_made.clear();
        });

    ui::get(fun)
        .toggle("Gravity Gun", &g_gravityGun, "Menu closed: hold G on a vehicle, person or object to carry it, let go to throw it.")
        .noSave()
        .toggle("Super Punch", &g_superPunch, "People and vehicles you hit by hand are sent flying.")
        .noSave()
        .toggle("Force Field", &g_forceField, "Throws back whatever comes within 10 m.")
        .noSave()
        .toggle("Bullet Time", &g_bulletTime, "Time slows while you aim in mid-air.")
        .noSave()
        .toggle("Horn Boost", &g_hornBoost, "Driving, hold E to speed up.")
        .noSave()
        .toggle("Drift Assist", &g_drift, "Driving above 30 km/h, hold Shift and steer with A / D: the car keeps sliding.")
        .noSave()
        .toggle("Rainbow Paint", vcustom::rainbow(), "The paint of the car you're in goes round the colours.")
        .noSave()
        .action("Place Stunt Ramp", "A ramp 16 m in front of you.", placeRamp)
        .action("Remove Ramps", "Deletes the ramps placed here.", clearRamps)
        .action("Private Chauffeur", "In a vehicle with a waypoint set: someone takes the wheel and drives you there.", chauffeur)
        .action("Dismiss Chauffeur", "The driver goes.", dismissDriver)
        .action("Random Look", "While wearing a character's look: jumps to another of its looks.", [] {
            if (!wearlook::active()) return util::notify("Wear a look first (Peds > Model Changer)");
            for (int i = 1 + std::rand() % 6; i > 0; --i) wearlook::nextLook(1);
        })
        .toggle("Photo Mode", &g_photo, "Time almost stops, the menu and notices hide and you fly the camera. Switch it off "
                "from the menu.", photoChanged)
        .noSave();

    ui::get(races)
        .integer("Course", &g_slot, 1, 5, 1, "%d", "Five courses, kept between game sessions.", loadCourse)
        .action("Add Checkpoint Here", "The next point of the course, where you are.", [] {
            g_course.push_back(game::coords(game::me()));
            saveCourse();
            util::notify("Checkpoint %d added", int(g_course.size()));
        })
        .action("Start Race", "Reach every checkpoint in order. The next one shows on screen with its distance.", startRace)
        .action("Stop Race", "Ends the run.", [] { g_next = -1; })
        .action("Clear Course", "Removes every checkpoint of this course.", [] {
            util::Ini ini;
            ini.load(util::dataDir() + L"records.txt");
            ini.seti("race" + std::to_string(g_slot), 0);  // another course: its own best
            ini.save(util::dataDir() + L"records.txt", "# Kerosene records\n");
            g_best = 0;
            g_course.clear();
            g_next = -1;
            saveCourse();
        });

    ui::get(radio)
        .action("Play / Stop", "Plays the .mp3 and .wav files you put in Kerosene\\radio.", [] {
            if (g_playing) return stopRadio();
            nextTrack();
        })
        .action("Next Track", "The next file.", nextTrack)
        .integer("Volume", &g_volume, 0, 100, 10, "%d", "Your radio only.", setVolume);

    ui::get(main)
        .link("Buildings", doors, "Go through locked doors, and save your way back to Jason's or Lucia's house.")
        .link("Chaos", chaos, "Meteors, black hole, falling cars, fireworks.")
        .link("Fun", fun, "Gravity gun, drift, ramps, chauffeur, photo mode.")
        .link("Races", races, "Place checkpoints, then time yourself.")
        .link("My Radio", radio, "Your own music files.")
        .link("Police and Missions", police, "Criminal status, weapons anywhere, skip after failing.")
        .integer("Profile", &g_profile, 1, 3, 1, "%d", "Three sets of on/off switches.")
        .action("Save Profile", "Remembers every switch that is on now.", saveProfile)
        .action("Load Profile", "Turns that profile's switches on. Others stay as they are.", loadProfile)
        .real("Preview Distance", preview::distance(), 0.6f, 2.5f, 0.1f, "%.1fx", "How far the spawn preview stands.")
        .real("Preview Spin", preview::spin(), 0.0f, 3.0f, 0.1f, "%.1f", "How fast it turns (0: still).");
    loadCourse();
    return main;
}

void tick(double now, float dt) {
    g_now = now;
    if (!game::exists(game::me())) return;
    if (g_ghostDoors) tickGhostDoors();
    tickChaos();
    tickPulls();
    tickPunch();
    tickPolice();
    tickDriving(dt);
    tickGravityGun();
    tickTime();
    tickRace();
    tickRadio();
}

void off() {
    g_ghostDoors = g_meteors = g_blackHole = g_launcher = g_carRain = g_animalRain = false;
    g_hornBoost = g_drift = g_forceField = g_bulletTime = g_fireworks = g_gravityGun = false;
    g_superPunch = g_tornado = false;
    g_tierLock = g_anywhere = g_autoSkip = false;
    g_failAt = 0;
    *vcustom::rainbow() = false;
    if (g_photo) {
        g_photo = false;
        photoChanged();
    }
    closeDoors(true);
    g_held = Entity{};
    if (g_slowed) MISC::SET_TIME_SCALE(1.0f);
    g_slowed = false;
    g_next = -1;
    stopRadio();
}
}  // namespace extras
