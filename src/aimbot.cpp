// Kerosene - Aim Assist for story mode. The UI fiber scans nearby peds four times a second.
#include "kerosene.h"

namespace aimbot {
namespace {
enum Mode { OFF, BULLET, DIRECT_HIT };
enum Filter { HOSTILE, HOSTILE_LAW_GANG, ALL };
constexpr int kScanLimit = 64;

int g_mode = OFF, g_bone = 0, g_filter = HOSTILE_LAW_GANG;
int g_fov = 12, g_maxDist = 100, g_directDamage = 100;
bool g_losCheck = true, g_drawFov = true, g_drawTarget = true;

struct Candidate { Ped ped; uint64_t model; bool lawOrGang; };
struct Target {
    Ped ped;
    uint64_t model = 0;
    Vector3 pos;
    float sx = 0, sy = 0, distance = 0, radius = 0;
};
struct Shot {
    Ped shooter, target;
    uint32_t weapon = 0;
    int hpBefore = 0, damage = 0;
    Vector3 dir{};
    float distance = 0;
};
std::vector<Candidate> g_candidates;
Target g_target;
Shot g_pending;
double g_nextScan = 0, g_nextShot = 0, g_nextMissLog = 0;

void clearTracking() {
    g_target = {};
    g_pending = {};
    g_candidates.clear();
    g_nextScan = g_nextShot = g_nextMissLog = 0;
}

void scanPeds() {
    g_candidates.clear();
    const Ped original = game::basePed();  // the hidden story character while controlling a different model
    const Ped me = game::me();
    const Vector3 origin = game::coords(me);
    auto addCandidate = [&](const Ped& p) {
        if (int(g_candidates.size()) >= kScanLimit) return;
        if (p == me || p == original || !game::exists(p) || ENTITY::IS_ENTITY_DEAD(p) || !PED::IS_PED_HUMAN(p)) return;
        if (game::dist(game::coords(p), origin) > float(g_maxDist) + 15.f) return;
        for (const Candidate& c : g_candidates)
            if (c.ped == p) return;
        const uint64_t key = game::modelOf(p);
        const models::Model* model = models::find(models::PEDS, key);
        bool lawOrGang = false;
        if (model) {
            const std::string& cat = model->category;
            if (cat == "Animals" || cat.rfind("Animals/", 0) == 0) return;
            lawOrGang = cat == "Police & Law" || cat == "Gangs" || cat == "Police" ||
                        cat == "Law" || cat == "Security" || cat == "Gang";
        }
        g_candidates.push_back({p, key, lawOrGang});
    };
    const std::vector<Ped> firstHop = game::nearbyPeds(float(g_maxDist), kScanLimit);
    for (const Ped& p : firstHop) addCandidate(p);
    for (size_t i = 0; i < firstHop.size() && int(g_candidates.size()) < kScanLimit; ++i) {
        for (const Ped& p : game::pedsNear(firstHop[i], 16)) addCandidate(p);
    }
}

bool visible(const Target& t, Vector3 cam, const Ped& me) {
    Vector3 end;
    Entity hit;
    const auto result = weapons::probeLine(cam, t.pos, me, end, hit);
    return result == weapons::ProbeResult::Clear ||
           (result == weapons::ProbeResult::Hit && (hit == t.ped || game::dist(end, t.pos) <= 0.65f));
}

Target selectTarget(const Ped& me, const Vehicle& myVeh, Vector3 cam) {
    const Vector3 origin = game::coords(me);
    const float aspect = ui::winAspect(), maxRadius = float(g_fov) * 0.01f;
    Target ranked[kScanLimit];
    int count = 0;
    for (const Candidate& c : g_candidates) {
        const Ped& p = c.ped;
        if (p == me || !game::exists(p) || ENTITY::IS_ENTITY_DEAD(p) || bodyguards::isBodyguard(p)) continue;
        Vector3 pos = game::coords(p);
        const float distance = game::dist(pos, origin);
        if (!(distance <= float(g_maxDist))) continue;
        pos.z += g_bone == 0 ? 0.62f : 0.22f;  // PR #29's head and chest offsets from the ped origin
        float sx, sy;
        if (!game::worldToScreen(pos, &sx, &sy)) continue;
        const float dx = (sx - 0.5f) * aspect, dy = sy - 0.5f;
        const float radius = std::sqrt(dx * dx + dy * dy);
        if (!(radius <= maxRadius)) continue;
        // The vehicle getter can keep returning the last vehicle after a ped gets out.
        if (myVeh.valid() && PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) &&
            PED::GET_VEHICLE_PED_IS_USING(p, FALSE) == myVeh) continue;
        const bool includedByType = g_filter == ALL || (g_filter == HOSTILE_LAW_GANG && c.lawOrGang);
        if (!includedByType && !PED::IS_PED_IN_COMBAT(p, me)) continue;
        ranked[count++] = {p, c.model, pos, sx, sy, distance, radius};
    }
    // Only the nearest three can need a probe. Keep the current lock on an exact tie.
    const int limit = std::min(count, g_losCheck ? 3 : 1);
    std::partial_sort(ranked, ranked + limit, ranked + count, [](const Target& a, const Target& b) {
        if (a.radius != b.radius) return a.radius < b.radius;
        return a.ped == g_target.ped && b.ped != g_target.ped;
    });
    for (int i = 0; i < limit; ++i)
        if (!g_losCheck || visible(ranked[i], cam, me)) return ranked[i];
    return {};
}

void applyDirectDamage(const Shot& shot, int hp, const char* event) {
    const int nextHp = hp > shot.damage ? hp - shot.damage : 0;
    ENTITY::SET_ENTITY_HEALTH(shot.target, nextHp, shot.shooter, FALSE, FALSE);
    if (!game::exists(shot.target)) {
        if (g_target.ped == shot.target) g_target = {};
        util::log("aimbot: %s weapon=%08X dmg=%d hpBefore=%d target gone dist=%.1f",
                  event, shot.weapon, shot.damage, hp, shot.distance);
        return;
    }
    const int hpAfter = ENTITY::GET_ENTITY_HEALTH(shot.target);
    if (nextHp == 0) {
        const Vector3 dir = shot.dir;
        ENTITY::APPLY_FORCE_TO_ENTITY(shot.target, 1, game::vec(dir.x * 6.f, dir.y * 6.f, dir.z * 2.f + 1.5f),
                                      game::vec(0, 0, 0), 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        if (g_target.ped == shot.target) g_target = {};
    }
    util::log("aimbot: %s weapon=%08X dmg=%d hp %d -> %d dist=%.1f",
              event, shot.weapon, shot.damage, hp, hpAfter, shot.distance);
}

void resolvePending(const Ped& me) {
    if (!g_pending.target.valid()) return;
    const Shot shot = g_pending;
    g_pending = {};
    if (shot.shooter != me || !game::exists(shot.target)) return;
    const int hpNow = ENTITY::GET_ENTITY_HEALTH(shot.target);
    if (hpNow < shot.hpBefore || ENTITY::IS_ENTITY_DEAD(shot.target)) {
        util::log("aimbot: bullet check weapon=%08X hp %d -> %d dist=%.1f",
                  shot.weapon, shot.hpBefore, hpNow, shot.distance);
        return;
    }
    applyDirectDamage(shot, hpNow, "bullet fallback");
}

void silentShot(double now, const Ped& me, Vector3 cam) {
    // The game's firing event follows the player's mouse/keyboard binding or controller trigger.
    if (now < g_nextShot || !PED::IS_PED_SHOOTING(me)) return;
    g_nextShot = now + 0.05;
    const uint32_t weapon = weapons::currentWeapon(me);
    if (!weapon || weapon == weapons::kUnarmed) return;
    const int damage = g_bone == 0 ? g_directDamage * 2 : g_directDamage;
    const Vector3 to = g_target.pos;
    const float length = game::dist(cam, to);
    Vector3 dir = game::vec(0, 1, 0);
    if (length > 0.001f && std::isfinite(length)) {
        dir = game::vec((to.x - cam.x) / length, (to.y - cam.y) / length, (to.z - cam.z) / length);
    }
    const Shot shot{me, g_target.ped, weapon, ENTITY::GET_ENTITY_HEALTH(g_target.ped), damage, dir, g_target.distance};
    if (g_mode == DIRECT_HIT) {
        applyDirectDamage(shot, shot.hpBefore, "direct hit");
        return;
    }
    // Shoot through the target point (0.6m before to 1.2m past) so the ray crosses the ped capsule.
    const Vector3 from = game::vec(to.x - dir.x * 0.60f, to.y - dir.y * 0.60f, to.z - dir.z * 0.60f);
    const Vector3 through = game::vec(to.x + dir.x * 1.20f, to.y + dir.y * 1.20f, to.z + dir.z * 1.20f);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, through, damage, TRUE, weapon, me, TRUE, 300.f, FALSE);
    g_pending = shot;
    util::log("aimbot: bullet shot weapon=%08X dmg=%d hpBefore=%d dist=%.1f", weapon, damage, shot.hpBefore, shot.distance);
}

void dot(float x, float y, float w, float h, uint32_t colour) {
    ui::rect(x - w * 0.5f, y - h * 0.5f, w, h, colour);
}

void drawRing(float aspect) {
    constexpr float tau = 6.2831853f;
    const float radius = float(g_fov) * 0.01f;
    const float size = std::max(ui::PY(1.5f), 0.0018f);
    const int segments = std::clamp(int(tau * radius / (3.f * size)), 48, 192);
    const uint32_t colour = g_target.ped.valid() ? 0x91DDC695 : 0xE1E8EF68;
    const float step = tau / float(segments);
    const float cosStep = std::cos(step), sinStep = std::sin(step);
    float x = radius, y = 0;
    for (int i = 0; i < segments; ++i) {
        dot(0.5f + x / aspect, 0.5f + y, size / aspect, size, colour);
        const float nextX = x * cosStep - y * sinStep;
        y = x * sinStep + y * cosStep;
        x = nextX;
    }
}

void drawLock(float aspect) {
    const float x = g_target.sx, y = g_target.sy;
    const float half = std::max(ui::PY(4.f), 0.0045f), side = half * 2.f;
    const float stroke = std::max(ui::PY(1.f), 0.0012f);
    if (g_target.radius > half * 1.5f) {
        const float end = 1.f - half * 1.5f / g_target.radius;
        for (int i = 1; i <= 12; ++i) {
            const float t = end * float(i) / 13.f;
            dot(0.5f + (x - 0.5f) * t, 0.5f + (y - 0.5f) * t, stroke / aspect, stroke, 0x91DDC678);
        }
    }
    const uint32_t colour = 0x91DDC6E8;
    const float left = x - half / aspect, top = y - half;
    ui::rect(left, top, side / aspect, stroke, colour);
    ui::rect(left, top + side - stroke, side / aspect, stroke, colour);
    ui::rect(left, top + stroke, stroke / aspect, side - 2.f * stroke, colour);
    ui::rect(left + (side - stroke) / aspect, top + stroke, stroke / aspect, side - 2.f * stroke, colour);
}
}  // namespace

void readSettings(const util::Ini& ini) {
    const int mode = ini.geti("aim_mode", OFF);
    g_mode = mode == BULLET || mode == DIRECT_HIT ? mode : OFF;
    g_bone = std::clamp(ini.geti("aim_bone", g_bone), 0, 1);
    g_filter = std::clamp(ini.geti("aim_filter", g_filter), int(HOSTILE), int(ALL));
    g_fov = std::clamp(ini.geti("aim_fov", g_fov), 3, 35);
    g_maxDist = std::clamp(ini.geti("aim_dist", g_maxDist), 20, 300);
    g_directDamage = std::clamp(ini.geti("aim_dmg", g_directDamage), 20, 500);
    g_losCheck = ini.geti("aim_los", g_losCheck) != 0;
    g_drawFov = ini.geti("aim_draw_fov", g_drawFov) != 0;
    g_drawTarget = ini.geti("aim_draw_target", g_drawTarget) != 0;
    clearTracking();
}

void writeSettings(util::Ini& ini) {
    ini.seti("aim_mode", g_mode);
    ini.seti("aim_bone", g_bone);
    ini.seti("aim_filter", g_filter);
    ini.seti("aim_fov", g_fov);
    ini.seti("aim_dist", g_maxDist);
    ini.seti("aim_dmg", g_directDamage);
    ini.seti("aim_los", g_losCheck);
    ini.seti("aim_draw_fov", g_drawFov);
    ini.seti("aim_draw_target", g_drawTarget);
}

int buildMenu() {
    const int id = ui::create("Aim Assist");
    const auto save = settingsm::save;
    ui::get(id)
        .list("Mode", &g_mode, {"Off", "Silent Aim (Bullet)", "Silent Aim (Direct Hit)"},
              "Redirects your shots to the locked target inside the FOV circle. Works with both controllers and mouse.",
              [] { clearTracking(); settingsm::save(); })
        .list("Aim Part", &g_bone, {"Head", "Chest"}, "Use the head or chest as the aim point.", save)
        .list("Target Filter", &g_filter, {"Hostile Only", "Hostile, Police & Gangs", "All Living Peds"},
              "Choose which people can be locked. Your bodyguards and anyone in your vehicle are always skipped.", save)
        .integer("FOV Radius", &g_fov, 3, 35, 1, "%d%%", "Radius around the crosshair as a percentage of screen height.", save)
        .integer("Max Distance", &g_maxDist, 20, 300, 10, "%d m", "Farthest target distance from the player.", save)
        .integer("Direct Damage", &g_directDamage, 20, 500, 20, "%d", "Damage per silent shot to the chest. Head shots deal double.", save)
        .toggle("Line-of-Sight Check", &g_losCheck, "Check the three people closest to the crosshair for a clear line of sight.", save)
        .toggle("Show FOV Circle", &g_drawFov, "Mark the lock radius around the crosshair.", save)
        .toggle("Show Lock Indicator", &g_drawTarget, "Mark the aim point and draw a dotted line to it.", save)
        .action("Force Native Lock-On (Pad)", "Request the game's built-in lock-on targeting mode for controllers.", [] {
            PLAYER::SET_PLAYER_TARGETING_MODE(0, TRUE);
            util::notify("Controller lock-on requested.");
        })
        .info("Locked Target", "Current target model and distance from you.", [] {
            if (!g_target.ped.valid()) return i18n::tr("None");
            const std::string name = peds::nameOf(g_target.model);
            return util::fmt("%.0f m  %s", g_target.distance, name.c_str());
        });
    return id;
}

void tick(double now) {
    if (g_mode == OFF) return;
    const Ped me = game::me();
    if (freecam::active() || noclip::active() || !game::exists(me) || ENTITY::IS_ENTITY_DEAD(me)) {
        clearTracking();
        return;
    }
    resolvePending(me);
    if (now >= g_nextScan) {
        scanPeds();
        g_nextScan = now + 0.25;
    }
    const Vehicle myVeh = PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) ? game::vehicle() : Vehicle{};
    const Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    g_target = selectTarget(me, myVeh, cam);
    if (ui::isOpen()) return;
    if (!g_target.ped.valid()) {
        if (now >= g_nextMissLog && PED::IS_PED_SHOOTING(me)) {
            g_nextMissLog = now + 1.0;
            util::log("aimbot: shot with no lock (candidates=%zu, filter=%d, fov=%d%%, los=%d)",
                      g_candidates.size(), g_filter, g_fov, g_losCheck ? 1 : 0);
        }
        return;
    }
    silentShot(now, me, cam);
}

void draw() {
    if (g_mode == OFF || ui::hidden() || freecam::active() || noclip::active()) return;
    const float aspect = ui::winAspect();
    if (g_drawFov) drawRing(aspect);
    if (g_drawTarget && g_target.ped.valid()) drawLock(aspect);
}

void shutdown() {
    g_mode = OFF;
    clearTracking();
}

void reset() {
    const bool wasOn = g_mode != OFF;
    shutdown();
    if (wasOn) settingsm::save();
}
}  // namespace aimbot
