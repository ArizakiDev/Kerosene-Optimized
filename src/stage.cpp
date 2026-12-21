// Kerosene - preview stage for the spawners.
//
// Resting on a vehicle or a ped in the Vehicle Spawner or Ped Spawner shows it before you spawn it: the model is put
// a few metres ahead of you, frozen and harmless, and a camera frames it. Q / E turn it round, Z / X zoom. Scrolling
// on swaps it (only the newest row asked for is made; rows scrolled past are skipped), select spawns the real one as
// before, and leaving the list takes the preview and the camera away.
#include "kerosene.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace stage {
namespace {
std::vector<int> g_pages;   // the list pages that keep the stage up
int g_kind = 0;             // what's wanted: 1 vehicle, 2 ped
uint64_t g_want = 0, g_shown = 0;
int g_wantLook = -1, g_shownLook = -1, g_lookCount = -1;  // Looks page: the look asked for / on the preview, its model's looks
bool g_queued = false, g_on = false;
::Entity g_ent{};
Ped g_ped{};                // the same, as a ped (a ped preview)
int g_cam = -1;
float g_turn = 0.f, g_zoom = 1.f, g_size = 1.f;
Vector3 g_spot{};

void dropEntity() {
    if (game::exists(g_ent)) game::deleteEntity(g_ent);
    g_ent = ::Entity{};
    g_shown = 0;
    g_shownLook = -1;
    g_ped = Ped{};
}
void camOff() {
    if (g_cam >= 0) {
        CAM::SET_CAM_ACTIVE(g_cam, FALSE);
        CAM::DESTROY_CAM(g_cam, FALSE);
        // not when Freecam or Spooner has just taken the screen with its own camera (Ghost Observer's hotkey during a
        // preview): turning script cameras off here left theirs unrendered (CodeRabbit, #378)
        if (!freecam::active() && !spooner::active()) CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    }
    g_cam = -1;
}
std::map<uint64_t, int> g_lookCounts;  // each ped model's looks, once read (the Looks page outlives its preview)
int g_lookFailed = -1;                 // the look whose last attempt failed (a later hover tries it again)
// Worker fiber: make the newest model asked for, in the look asked for (Looks page). Rows passed while one loads are skipped.
void run() {
    for (int guard = 0; guard < 8; ++guard) {
        g_queued = false;
        const uint64_t key = g_want;
        const int kind = g_kind;
        if (!g_on) return;
        if (key != g_shown) {
            // a model that doesn't load (or isn't made, below) isn't recorded as shown: the last preview goes, so nothing
            // of it (its look count) is taken for this one, and resting on the row again tries again (CodeRabbit, #377 / #378)
            if (!game::loadModel(key, 5000)) { util::log("stage: model 0x%016llX didn't load", (unsigned long long)key); dropEntity(); return; }
            if (!g_on || g_want != key) { game::releaseModel(key); continue; }  // moved on meanwhile
            dropEntity();
            g_lookCount = -1;
            const Ped me = game::me();
            const float h = game::heading(me);
            const float r = game::rotIsDegrees() ? 0.01745329252f : 1.f;
            const float a = h * r;
            const float ahead = kind == 1 ? 8.f : 3.2f;
            Vector3 p = game::coords(me);
            p.x -= std::sin(a) * ahead;
            p.y += std::cos(a) * ahead;
            Vector3 g = p;
            g.z += 3.f;
            float gz;
            if (game::groundZ(g, &gz) && std::fabs(gz - p.z) < 4.f) p.z = gz + (kind == 1 ? 0.6f : 0.05f);
            const float face = h + (game::rotIsDegrees() ? 150.f : 2.618f);  // three-quarter view toward you
            ::Entity e{};
            Ped pd{};
            if (kind == 1) {
                Vehicle v;
                if (game::createVehicle(key, p, face, &v)) e = v;
            } else if (game::createHelperPed(key, p, face, &pd)) e = pd;
            game::releaseModel(key);
            if (!game::exists(e)) { util::log("stage: model 0x%016llX wasn't made", (unsigned long long)key); return; }
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
            ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
            ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE);
            ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
            if (kind == 2) PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
            g_ent = e;
            g_ped = pd;
            g_shown = key;
            g_spot = game::coords(e);
            g_size = kind == 1 ? 1.f : 0.42f;
            if (!g_on) { dropEntity(); return; }
            if (kind == 2) { g_lookCount = g_lookCounts[key] = looks::count(g_ped); ui::refresh(); }  // the Looks page lists them
        }
        if (kind == 2 && g_wantLook >= 0 && g_wantLook != g_shownLook && game::exists(g_ent)) {
            const int look = g_wantLook;
            std::string why;
            const looks::Result res = looks::wear(g_ped, look, &why);
            g_shownLook = look;  // one attempt per run (the loop below ends on it)
            g_lookFailed = res == looks::Result::Done ? -1 : look;  // ... and a later hover on that row tries it again
            if (res != looks::Result::Done) util::log("stage: look %d of 0x%016llX: %s %s", look, (unsigned long long)key, looks::text(res), why.c_str());
        }
        if (g_want == key && (kind != 2 || g_wantLook < 0 || g_wantLook == g_shownLook)) return;
    }
}
bool onPage() {
    if (!ui::isOpen()) return false;
    const int cur = ui::currentMenu();
    return std::find(g_pages.begin(), g_pages.end(), cur) != g_pages.end();
}
}  // namespace

void watch(int menu) {
    if (std::find(g_pages.begin(), g_pages.end(), menu) == g_pages.end()) g_pages.push_back(menu);
}
namespace {
// Kerosene unloaded (Insert, Unload Kerosene) while a preview is up: its camera off and its model gone, as end() does
// without waiting (the new copy starts knowing nothing of them). CodeRabbit, #377 / #378.
void unloadNow() {
    g_on = false;
    camOff();
    dropEntity();
}
// One preview job at a time; a request while one is queued is picked up by it. A full queue (post refused) leaves
// nothing queued, so the next request posts again (CodeRabbit, #377 / #378).
void queue() {
    static const bool s_unloadHandler = util::onPluginUnload(&unloadNow);
    (void)s_unloadHandler;
    if (g_queued) return;
    g_queued = jobs::post("Preview", [] { run(); });
}
}  // namespace
// The row just picked (end(key)): not shown again until another row is rested on. The list refreshes after a spawn
// with the selection still on that row, and its preview came back in front of the vehicle just spawned (2026-12-20,
// the simulator's Despawn Previous check: one vehicle too many, 8 m ahead).
uint64_t g_picked = 0;
int g_pickedLook = -1;
void show(int kind, uint64_t key) {
    if (!key || (key == g_picked && g_pickedLook < 0)) return;
    g_picked = 0;
    if (!g_on) { g_on = true; g_turn = 0.f; g_zoom = 1.f; }
    g_kind = kind;
    g_want = key;
    g_wantLook = -1;  // the look it's made in
    queue();
}
// The Looks page: look `look` of this ped model on the preview (made first if it isn't up).
void showLook(uint64_t key, int look) {
    if (!key || (key == g_picked && look == g_pickedLook)) return;
    g_picked = 0;
    if (!g_on) { g_on = true; g_turn = 0.f; g_zoom = 1.f; }
    g_kind = 2;
    g_want = key;
    g_wantLook = look;
    if (look == g_lookFailed && look == g_shownLook) g_shownLook = -1, g_lookFailed = -1;  // failed last time: again
    queue();
}
int lookCount(uint64_t key) {  // read once per model: the Looks page rebuilt after a pick still lists them, no preview needed
    if (g_shown == key && game::exists(g_ent)) return g_lookCount;
    const auto it = g_lookCounts.find(key);
    return it != g_lookCounts.end() ? it->second : -1;
}
void allow(uint64_t key) { if (g_picked == key) g_picked = 0, g_pickedLook = -1; }  // Right on the picked row: Looks may preview it
bool showing() { return g_cam >= 0; }  // its camera is up (another camera steps aside meanwhile)
void end(uint64_t picked, int look) {
    g_picked = picked;
    g_pickedLook = look;
    if (!g_on && !game::exists(g_ent) && g_cam < 0) return;
    g_on = false;
    g_want = 0;
    camOff();
    dropEntity();  // at once: a spawn right after (select) must not find the preview still there (Despawn Previous counts it)
}
void tick(double now) {
    static double last = now;
    const float dt = float(std::min(0.1, now - last));
    last = now;
    if (!g_on) return;
    if (!onPage() || freecam::active() || spooner::active()) { end(); return; }
    if (!game::exists(g_ent)) return;
    // turn the model (not the camera: the light stays the same), zoom the camera
    if (ui::keyDown('Q') || ui::keyDown('E')) {
        const float step = dt * (game::rotIsDegrees() ? 90.f : 1.5708f) * (ui::keyDown('Q') ? -1.f : 1.f);
        ENTITY::SET_ENTITY_HEADING(g_ent, ENTITY::GET_ENTITY_HEADING(g_ent) + step);
    }
    if (ui::keyDown('Z')) g_zoom = std::min(1.8f, g_zoom + dt * 0.8f);
    if (ui::keyDown('X')) g_zoom = std::max(0.5f, g_zoom - dt * 0.8f);
    const bool start = g_cam < 0;
    if (start) {
        g_cam = CAM::CREATE_CAMERA(util::joaat("DEFAULT_SCRIPTED_CAMERA"), FALSE);
        if (g_cam < 0) return;
    }
    // from where you stand, a little above, looking at the model
    const Ped me = game::me();
    const float r = 0.01745329252f;
    const float a = game::heading(me) * (game::rotIsDegrees() ? r : 1.f);
    const float d = (g_kind == 1 ? 7.5f : 2.6f) * g_zoom;
    Vector3 at = g_spot;
    at.x += std::sin(a) * d;  // back toward you
    at.y -= std::cos(a) * d;
    at.z += g_kind == 1 ? 1.6f : 0.55f;
    const float drop = std::atan2(g_kind == 1 ? 1.2f : 0.25f, d);  // look down a little
    const float conv = game::rotIsDegrees() ? 57.2957795f : 1.f;
    CAM::SET_CAM_COORD(g_cam, at, FALSE);
    CAM::SET_CAM_ROT(g_cam, game::vec(-drop * conv, 0, a * conv), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, 45.f);
    if (start) { CAM::SET_CAM_ACTIVE(g_cam, TRUE); CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0); }
}
}  // namespace stage
