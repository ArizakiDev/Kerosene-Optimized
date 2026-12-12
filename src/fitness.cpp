// Kerosene - Fitness: Jason's and Lucia's muscle and weight, the game's own fitness stats, read and set from the
// menu, with a Lock. The method is from worldsmith by worldsmithh and the worldsmith contributors (GPL-3.0-or-later, see
// its NOTICE.md; used as research, no code taken): which stats hold muscle and weight, and the game's body type table.
//
// The game keeps 37 int stats per story character (an array at +0xA8 of the same per-character object the Criminal Profile
// lives in, keyed by joaat("jason") / joaat("lucia")). Two are the fitness levels the game moves as
// you play:
//   stat 29  muscle, 0..100          stat 14  weight, 0..100
//   0x5BEA2E0B99571F5A (character, stat) -> int        reads one (worldsmith)
//   0xC9441974E6FA0BD7 (character, stat, value)        writes one and tells the ped its stats changed (found for Kerosene
//                                                       in 1.0.2.1: its handler writes the same array the reader reads)
// Body types: 0x27BFC989DE9F7B5B (joaat("player_jason" / "player_lucia"), type, BOOL* found) -> the type's entry in the
// game's table, whose muscle and weight are at +8 and +0xC (worldsmith); picking a type here sets those two stats.
// The rows set the stats the game's own scripts read, like Criminal Profile and Relationship: the value is the game's own
// and the game goes on moving it as you play unless Lock is on. The body itself doesn't follow the stats on its own (in
// game, 2026-12-11: Jason at muscle 80, weight 40 slept and kept his body), so Apply Now does what worldsmith does: the
// body type nearest to the stats is written into the character's body state and the game's wake-up switch dresses them
// in it (below). Checked in game, 2026-12-11: Jason to type 12 (muscle 100, weight 40), the switch done in 3.7 s and the
// new body on; the first search went through 8 GB in 9.8 s, later ones reuse what it found.
// UI fiber (fitness::tick from the main loop, menu callbacks).
#include "kerosene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fitness {
namespace {
constexpr uint64_t kGetStat = 0x5BEA2E0B99571F5Aull;
constexpr uint64_t kSetStat = 0xC9441974E6FA0BD7ull;
constexpr uint64_t kBodyType = 0x27BFC989DE9F7B5Bull;

constexpr uint32_t kKey[2] = {0x257E5BACu, 0x2FE5AF54u};   // joaat("jason"), joaat("lucia")
constexpr uint32_t kChar[2] = {0x072B3FF4u, 0xD058819Fu};  // joaat("player_jason"), joaat("player_lucia")
const char* const kWho[2] = {"Jason", "Lucia"};
constexpr int kMuscleStat = 29, kWeightStat = 14;
constexpr int kMaxTypes = 32;
constexpr double kLockEvery = 1.0;

// One of the game's body types: the muscle and weight it stands for, and the levels the body state keeps for it.
struct Type { int muscle = 0, weight = 0; uint32_t kind = 0, muscleLevel = 0, weightLevel = 0; };
struct Character {
    int muscle = 0, weight = 0;   // the rows
    int type = 0;                 // the Body Type list's position
    bool lock = false;
    int lockMuscle = 0, lockWeight = 0;
    std::vector<Type> types;      // read from the game once
    bool typesRead = false;
};
Character g[2];
double g_nextLock = 0;

int clampStat(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
int stat(int who, int index) { return vh::invoke<int>(kGetStat, kKey[who], index); }
void setStat(int who, int index, int v) { vh::invoke<void>(kSetStat, kKey[who], index, clampStat(v)); }
int muscle(int who) { return stat(who, kMuscleStat); }
int weight(int who) { return stat(who, kWeightStat); }
std::string whoName(int who) { return i18n::tr(kWho[who]); }

#if defined(_WIN32) && defined(_MSC_VER)
bool peek(uintptr_t a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
#else  // the simulator: no guarded reads, so no body types
bool peek(uintptr_t, void*, size_t) { return false; }
#endif

// The game's body types for this character, with the muscle and weight each one stands for.
const std::vector<Type>& types(int who) {
    Character& c = g[who];
    if (c.typesRead || !game::nativeOk(kBodyType)) return c.types;
    c.typesRead = true;
    for (int t = 0; t < kMaxTypes; ++t) {
        uint64_t found = 0;
        const uint64_t e = vh::invoke<uint64_t>(kBodyType, kChar[who], t, &found);
        // The entry: +0 the type, +8 muscle, +0xC weight, +0x10 muscle level, +0x14 weight level.
        int32_t v[6] = {-1, -1, -1, -1, -1, -1};
        if (!(found & 0xFF) || e < 0x10000 || !peek(uintptr_t(e), v, sizeof v)) break;
        if (v[0] != t || v[2] < 0 || v[2] > 100 || v[3] < 0 || v[3] > 100 || v[4] < 0 || v[4] >= 16 || v[5] < 0 || v[5] >= 16) break;
        c.types.push_back({v[2], v[3], uint32_t(v[0]), uint32_t(v[4]), uint32_t(v[5])});
    }
    util::log("fitness: %s has %d body types", kWho[who], int(c.types.size()));
    return c.types;
}

// The body type the stats stand for exactly, -1 when none does.
int typeOf(int who, int m, int w) {
    const auto& ts = types(who);
    for (size_t i = 0; i < ts.size(); ++i)
        if (ts[i].muscle == m && ts[i].weight == w) return int(i);
    return -1;
}

void relock(int who);

// The body type nearest to these stats, -1 when the game's table didn't answer.
int nearestType(int who, int m, int w) {
    const auto& ts = types(who);
    int best = -1, bestD = 1 << 30;
    for (size_t i = 0; i < ts.size(); ++i) {
        const int d = std::abs(ts[i].muscle - m) + std::abs(ts[i].weight - w);
        if (d < bestD) { bestD = d; best = int(i); }
    }
    return best;
}

// ---- Apply Now: the body type written into the character's body state, then the game's wake-up switch ----
// (worldsmith's method). Each story character has a body state object: +0xC the character (joaat("player_jason")),
// +0x14 its tag, +0x50 the state, +0x58 non-zero while a mission holds it. The state: +8 the character again, +0xC the
// body type, +0x10 the weight level, +0x1C the muscle level, +0x70 a list of pending events (+8 an array whose +8 is its
// capacity and whose items, 8 bytes each, start at +0x28; +0x10 the count). Event 6 has the character dressed again,
// which is what makes the new body show; the switch is the transition the game plays when you wake up. The objects are
// found by searching the game's private read-write memory for the character and tag (a few frames, a time budget each).
constexpr uint64_t kCurrentPlayer = 0x726FFB7950D1EB82ull;
constexpr uint64_t kStartSwitch = 0x0D8AD85198086247ull;
constexpr uint64_t kSwitchState = 0xCED1E23992A1AA21ull;
constexpr uint64_t kSwitchOn = 0xAD6886E212DF34E0ull;
constexpr uint64_t kStopSwitch = 0xF96536DD12A0B022ull;
constexpr uint64_t kCharacterSwitching = 0xDDDB538E4C474272ull;
constexpr uint64_t kCutscene = 0x5729033625EDA6F2ull;
constexpr uint64_t kOutside = 0xAE81DA4D0D6EC694ull;   // IS_COLLISION_MARKED_OUTSIDE
constexpr uint32_t kTag[2] = {0x25350E5Cu, 0xB3634B85u};
constexpr uint32_t kRedress = 6;
constexpr uint32_t kNoHeading = 0x40E90FDBu;           // a heading past 2 pi: keep the one the character has
constexpr uint32_t kTypes = 17;
constexpr double kScanBudget = 0.004, kSwitchTimeout = 30.0;

enum class Step { Idle, Scan, Switch, Check };
struct Apply {
    Step step = Step::Idle;
    int who = 0;
    Type type;
    uintptr_t next = 0x10000, pos = 0, end = 0;   // the search: the next region, and where it is in this one
    std::vector<uintptr_t> found;
    double started = 0, due = 0;
    size_t scanned = 0;
    bool fromKnown = false;   // the objects came from an earlier search (search again if they no longer take)
} g_apply;
std::vector<uintptr_t> g_known[2];  // body state objects found before (checked again before each use)

bool ptrOk(uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFF0000ull && (p & 7) == 0; }

// The state, its event list and the list's array, when obj is this character's body state object.
bool stateOf(uintptr_t obj, uint32_t ch, uint32_t tag, uintptr_t* s, uintptr_t* list, uintptr_t* arr) {
    uint32_t a[2] = {};
    if (!peek(obj + 0xC, &a[0], 4) || !peek(obj + 0x14, &a[1], 4) || a[0] != ch || a[1] != tag) return false;
    if (!peek(obj + 0x50, s, 8) || !ptrOk(*s) || !peek(*s + 0x70, list, 8) || !ptrOk(*list) || !peek(*list + 8, arr, 8) ||
        !ptrOk(*arr))
        return false;
    uint32_t cap = 0, n = 0, c = 0, kind = 0, wl = 0, ml = 0;
    if (!peek(*arr + 8, &cap, 4) || !peek(*list + 0x10, &n, 4) || !peek(*s + 8, &c, 4) || !peek(*s + 0xC, &kind, 4) ||
        !peek(*s + 0x10, &wl, 4) || !peek(*s + 0x1C, &ml, 4))
        return false;
    return c == ch && cap >= 1 && cap <= 64 && n <= cap && kind < kTypes && wl < 16 && ml < 16;
}

#if defined(_WIN32) && defined(_MSC_VER)
// Looks through [from, to) for this character's body state objects; false when the memory went away under it.
bool scanSpan(uintptr_t from, uintptr_t to, uint32_t ch, uint32_t tag, std::vector<uintptr_t>* out) {
    __try {
        for (uintptr_t a = from; a + 0x18 <= to; a += 8) {
            const uint32_t* u = reinterpret_cast<const uint32_t*>(a);
            if (u[3] == ch && u[5] == tag) out->push_back(a);  // +0xC, +0x14; checked in full below
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Writes the type into one object and queues the redress event; 0 not written, 1 written, 2 written but held.
int writeOne(uintptr_t obj, const Type& t, uint32_t ch, uint32_t tag) {
    uintptr_t s = 0, list = 0, arr = 0;
    if (!stateOf(obj, ch, tag, &s, &list, &arr)) return 0;
    __try {
        const bool held = *reinterpret_cast<uint32_t*>(obj + 0x58) != 0;
        const uint32_t cap = *reinterpret_cast<uint32_t*>(arr + 8);
        uint32_t* count = reinterpret_cast<uint32_t*>(list + 0x10);
        auto item = [arr](uint32_t i) { return reinterpret_cast<uint32_t*>(arr + 0x28 + 8 * uintptr_t(i)); };
        int have = -1;
        for (uint32_t i = 0; i < *count; ++i)
            if (item(i)[1] == kRedress) { have = int(i); break; }
        if (have < 0 && *count >= cap) return 0;
        *reinterpret_cast<uint32_t*>(s + 0xC) = t.kind;
        *reinterpret_cast<uint32_t*>(s + 0x10) = t.weightLevel;
        *reinterpret_cast<uint32_t*>(s + 0x1C) = t.muscleLevel;
        if (have >= 0) {
            item(uint32_t(have))[0] = 0;
        } else {
            *reinterpret_cast<uint64_t*>(item(*count)) = uint64_t(kRedress) << 32;
            *count += 1;
        }
        return held ? 2 : 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
constexpr bool kCanApply = true;
#else  // the simulator: no memory search
bool scanSpan(uintptr_t, uintptr_t, uint32_t, uint32_t, std::vector<uintptr_t>*) { return false; }
int writeOne(uintptr_t, const Type&, uint32_t, uint32_t) { return 0; }
constexpr bool kCanApply = false;
#endif

// The story character you play now (0 Jason, 1 Lucia), -1 for anyone else.
int playing() {
    if (!game::nativeOk(kCurrentPlayer)) return -1;
    const uint32_t id = vh::invoke<uint32_t>(kCurrentPlayer);
    return id == kKey[0] ? 0 : id == kKey[1] ? 1 : -1;
}

// Why the switch can't run now, or nullptr.
const char* busy() {
    const Ped me = game::me();
    if (vh::invoke<bool>(kSwitchOn) || (game::nativeOk(kCharacterSwitching) && vh::invoke<bool>(kCharacterSwitching)))
        return "A switch is already going on";
    if ((game::nativeOk(kCutscene) && vh::invoke<bool>(kCutscene)) || CAM::IS_SCREEN_FADED_OUT()) return "Not during a cutscene";
    if (PED::IS_PED_IN_ANY_VEHICLE(me, false, false, false)) return "Get out of the vehicle first";
    if (PED::IS_PED_DEAD_OR_DYING(me, true)) return "Not while you're down";
    return nullptr;
}

bool startSwitch() {
    const Ped me = game::me();
    struct Args {
        Vector3 from, to;
        uint64_t model, zero;
        uint32_t heading, indoor;
        uint64_t zero2;
    } a{};
    a.from = a.to = ENTITY::GET_ENTITY_COORDS(me, false);
    a.model = ENTITY::GET_ENTITY_MODEL(me);
    a.heading = kNoHeading;
    a.indoor = vh::invoke<bool>(kOutside, a.from) ? 0 : 1;
    vh::invoke<void>(kStartSwitch, &a);
    return vh::invoke<bool>(kSwitchOn);
}

bool applySupported() {
    static const bool ok = kCanApply && getGameVersion() == KEROSENE_GAME_BUILD && game::nativeOk(kBodyType) &&
                           game::nativeOk(kCurrentPlayer) && game::nativeOk(kStartSwitch) && game::nativeOk(kSwitchState) &&
                           game::nativeOk(kSwitchOn) && game::nativeOk(kStopSwitch) && game::nativeOk(kOutside);
    return ok;
}

void writeAndSwitch(double now);

void applyNow(int who) {
    if (g_apply.step != Step::Idle) return util::notify("Apply Now is already working");
    if (!supported() || !applySupported()) return util::notify("Apply Now can't run on this game build");
    if (playing() != who) return util::notify("Play as %s to apply their body", whoName(who).c_str());
    if (const char* why = busy()) return util::notify("%s", i18n::tr(why).c_str());
    const int t = nearestType(who, muscle(who), weight(who));
    if (t < 0) return util::notify("The game's body types didn't answer");
    g_apply = Apply{};
    g_apply.who = who;
    g_apply.type = types(who)[t];
    g_apply.started = util::now();
    // The stats go to the type's own values, the ones the game gives that body.
    setStat(who, kMuscleStat, g_apply.type.muscle);
    setStat(who, kWeightStat, g_apply.type.weight);
    relock(who);
    g[who].muscle = g_apply.type.muscle;
    g[who].weight = g_apply.type.weight;
    g[who].type = t;
    util::log("fitness: apply now: %s type %u (muscle %d, weight %d, levels %u/%u)", kWho[who], g_apply.type.kind,
              g_apply.type.muscle, g_apply.type.weight, g_apply.type.muscleLevel, g_apply.type.weightLevel);
    // Objects found before, if they still are what they were, save the search.
    for (uintptr_t o : g_known[who]) {
        uintptr_t s, l, a;
        if (stateOf(o, kChar[who], kTag[who], &s, &l, &a)) g_apply.found.push_back(o);
    }
    g_apply.fromKnown = !g_apply.found.empty();
    if (g_apply.fromKnown) return writeAndSwitch(util::now());
    util::notify("Applying %s's body...", whoName(who).c_str());
    g_apply.step = Step::Scan;
}

// One frame of the search; true when it has looked everywhere.
bool scanSome(double now) {
#if defined(_WIN32) && defined(_MSC_VER)
    const uint32_t ch = kChar[g_apply.who], tag = kTag[g_apply.who];
    while (util::now() - now < kScanBudget) {
        if (g_apply.pos >= g_apply.end) {
            MEMORY_BASIC_INFORMATION m{};
            if (g_apply.next >= 0x7FFF00000000ull || !VirtualQuery(reinterpret_cast<void*>(g_apply.next), &m, sizeof m)) return true;
            const uintptr_t base = reinterpret_cast<uintptr_t>(m.BaseAddress), size = m.RegionSize;
            g_apply.next = base + (size > 0x1000 ? size : 0x1000);
            if (m.State == MEM_COMMIT && m.Type == MEM_PRIVATE && m.Protect == PAGE_READWRITE && size <= (64u << 20)) {
                g_apply.pos = base;
                g_apply.end = base + size;
            }
            continue;
        }
        const uintptr_t to = std::min<uintptr_t>(g_apply.end, g_apply.pos + (1u << 20) + 0x18);
        std::vector<uintptr_t> hits;
        if (scanSpan(g_apply.pos, to, ch, tag, &hits)) {
            for (uintptr_t h : hits) {
                uintptr_t s, l, a;
                if (stateOf(h, ch, tag, &s, &l, &a) &&
                    std::find(g_apply.found.begin(), g_apply.found.end(), h) == g_apply.found.end())
                    g_apply.found.push_back(h);
            }
        }
        g_apply.scanned += size_t(to - g_apply.pos);
        g_apply.pos = to >= g_apply.end ? g_apply.end : to - 0x18;
    }
    return false;
#else
    (void)now;
    return true;
#endif
}

void writeAndSwitch(double now) {
    const int who = g_apply.who;
    g_known[who] = g_apply.found;
    if (const char* why = busy()) {  // the world may have moved on while the search ran
        g_apply.step = Step::Idle;
        return util::notify("%s", i18n::tr(why).c_str());
    }
    int written = 0;
    bool held = false;
    for (uintptr_t o : g_apply.found) {
        const int r = writeOne(o, g_apply.type, kChar[who], kTag[who]);
        if (r) ++written;
        if (r == 2) held = true;
    }
    util::log("fitness: apply now: %s: %d body state(s) found, %d written%s", kWho[who], int(g_apply.found.size()), written,
              held ? ", held by a mission" : "");
    if (!written) {
        g_known[who].clear();
        if (g_apply.fromKnown) {  // they moved since: look again
            g_apply.found.clear();
            g_apply.fromKnown = false;
            g_apply.step = Step::Scan;
            return;
        }
        g_apply.step = Step::Idle;
        return util::notify(g_apply.found.empty() ? "%s's body state wasn't found" : "%s's body state was busy, try again",
                            whoName(who).c_str());
    }
    if (held) {
        g_apply.step = Step::Idle;
        return util::notify("Body set: the game holds it now, it changes after the mission");
    }
    if (!startSwitch()) {
        g_apply.step = Step::Idle;
        return util::notify("Body set, but the switch didn't start: try again");
    }
    g_apply.step = Step::Switch;
    g_apply.started = now;
}

void applyTick(double now) {
    switch (g_apply.step) {
    case Step::Idle: return;
    case Step::Scan:
        if (scanSome(now)) {
            util::log("fitness: apply now: searched %zu MB in %.1f s", g_apply.scanned >> 20, now - g_apply.started);
            writeAndSwitch(now);
        }
        return;
    case Step::Switch: {
        const bool on = vh::invoke<bool>(kSwitchOn);
        const int stage = vh::invoke<int>(kSwitchState);
        if (on && stage != 7 && now - g_apply.started < kSwitchTimeout) return;
        if (on) vh::invoke<void>(kStopSwitch);
        util::log("fitness: apply now: switch ended at stage %d after %.1f s", stage, now - g_apply.started);
        g_apply.step = Step::Check;
        g_apply.due = now + 0.5;
        return;
    }
    case Step::Check: {
        if (now < g_apply.due) return;
        g_apply.step = Step::Idle;
        const int who = g_apply.who, m = muscle(who), w = weight(who);
        util::log("fitness: apply now: %s reads muscle %d, weight %d", kWho[who], m, w);
        util::notify("%s's body applied: muscle %d, weight %d", whoName(who).c_str(), m, w);
        return;
    }
    }
}

void relock(int who) {
    if (!g[who].lock) return;
    g[who].lockMuscle = muscle(who);
    g[who].lockWeight = weight(who);
}

void applyStat(int who, int index, int v) {
    if (!supported()) return util::notify("Fitness needs natives this game build doesn't have");
    setStat(who, index, v);
    relock(who);
    const int now = stat(who, index);
    util::log("fitness: %s stat %d -> %d: reads %d", kWho[who], index, clampStat(v), now);
    if (now != clampStat(v)) util::notify("%s's fitness didn't change (the game reports %d)", whoName(who).c_str(), now);
}

void applyType(int who, int index) {
    if (!supported()) return util::notify("Fitness needs natives this game build doesn't have");
    const auto& ts = types(who);
    if (index < 0 || index >= int(ts.size())) return util::notify("The game's body types didn't answer");
    setStat(who, kMuscleStat, ts[index].muscle);
    setStat(who, kWeightStat, ts[index].weight);
    relock(who);
    g[who].muscle = muscle(who);
    g[who].weight = weight(who);
    util::log("fitness: %s body type %d (muscle %d, weight %d): reads %d, %d", kWho[who], index, ts[index].muscle,
              ts[index].weight, g[who].muscle, g[who].weight);
    if (g[who].muscle == ts[index].muscle && g[who].weight == ts[index].weight)
        util::notify("%s: muscle %d, weight %d", whoName(who).c_str(), g[who].muscle, g[who].weight);
    else util::notify("%s's fitness didn't change (the game reports %d)", whoName(who).c_str(), g[who].muscle);
}

std::string nowText(int who) {
    static double next[2] = {0, 0};
    static std::string text[2];
    const double t = util::now();
    if (t < next[who]) return text[who];
    next[who] = t + 0.5;
    if (!supported()) return text[who] = "";
    const int m = muscle(who), w = weight(who);
    const int ty = typeOf(who, m, w);
    if (ty < 0) return text[who] = util::fmt(i18n::tr("muscle %d, weight %d").c_str(), m, w);
    return text[who] = util::fmt(i18n::tr("muscle %d, weight %d (type %d)").c_str(), m, w, ty);
}
}  // namespace

bool supported() {
    static const bool ok = game::nativeOk(kGetStat) && game::nativeOk(kSetStat);
    return ok;
}

std::string current(int who) { return who == 0 || who == 1 ? nowText(who) : std::string(); }

void tick(double now) {
    applyTick(now);
    if (now < g_nextLock || (!g[0].lock && !g[1].lock)) return;
    g_nextLock = now + kLockEvery;
    if (!supported()) return;
    // Lock: the game moves both as you play; a locked character is put back within a second.
    for (int who = 0; who < 2; ++who) {
        if (!g[who].lock) continue;
        const int m = muscle(who), w = weight(who);
        if (m != g[who].lockMuscle) {
            util::log("fitness: %s's muscle went %d while locked: back to %d", kWho[who], m, g[who].lockMuscle);
            setStat(who, kMuscleStat, g[who].lockMuscle);
        }
        if (w != g[who].lockWeight) {
            util::log("fitness: %s's weight went %d while locked: back to %d", kWho[who], w, g[who].lockWeight);
            setStat(who, kWeightStat, g[who].lockWeight);
        }
    }
}

int buildMenu() {
    const int id = ui::create("Fitness", "fitness");
    ui::get(id).rebuild = [](ui::Menu& m) {
        const bool ok = supported();
        for (int who = 0; who < 2; ++who) {
            std::vector<std::string> typeNames;
            if (ok) {  // the rows start on what the game has now
                g[who].muscle = clampStat(muscle(who));
                g[who].weight = clampStat(weight(who));
                const auto& ts = types(who);
                for (size_t i = 0; i < ts.size(); ++i)
                    typeNames.push_back(util::fmt(i18n::tr("Type %d: muscle %d, weight %d").c_str(), int(i), ts[i].muscle, ts[i].weight));
                const int ty = typeOf(who, g[who].muscle, g[who].weight);
                if (ty >= 0) g[who].type = ty;
                if (g[who].type >= int(ts.size())) g[who].type = 0;
            }
            const std::string wn = whoName(who);
            const char* w = wn.c_str();
            m.info(util::fmt(i18n::tr("%s Now").c_str(), w), i18n::tr("This character's fitness as the game has it right now: muscle "
                   "and weight from 0 to 100, and the game's body type when they match one exactly."), [who] { return nowText(who); });
            if (!ok) m.na();
            m.integer(util::fmt(i18n::tr("%s's Muscle").c_str(), w), &g[who].muscle, 0, 100, 5, "%d",
                      i18n::tr("The game's own muscle level, from 0 to 100, set as you change it. The game moves it as you play; "
                               "Apply Body Now (below) shows it."),
                      [who] { applyStat(who, kMuscleStat, g[who].muscle); });
            if (!ok) m.na();
            m.integer(util::fmt(i18n::tr("%s's Weight").c_str(), w), &g[who].weight, 0, 100, 5, "%d",
                      i18n::tr("The game's own weight level, from 0 to 100, set as you change it. The game moves it as you play; "
                               "Apply Body Now (below) shows it."),
                      [who] { applyStat(who, kWeightStat, g[who].weight); });
            if (!ok) m.na();
            if (!typeNames.empty()) {
                m.list(util::fmt(i18n::tr("%s's Body Type").c_str(), w), &g[who].type, typeNames,
                       i18n::tr("The game's own body types, each a muscle and weight pair from the game's table. Pick one and "
                                "press Enter (A): both levels are set to it; Apply Body Now (below) shows it."))
                    .noWrap()
                    .onEnter([who] { applyType(who, g[who].type); });
                m.exp();
            }
            m.action(util::fmt(i18n::tr("Apply Body Now (%s)").c_str(), w),
                     i18n::tr("Shows the new body now: the game's body type nearest to the muscle and "
                              "weight above is written into the character, and the game plays its wake-up switch to dress them "
                              "in it (both levels go to that type's own values). For the character you play, on foot, outside "
                              "cutscenes; during a mission it shows once the mission ends."),
                     [who] { applyNow(who); });
            if (ok && applySupported()) m.exp(); else m.na();
            m.toggle(util::fmt(i18n::tr("Lock %s's Fitness").c_str(), w), &g[who].lock,
                     util::fmt(i18n::tr("Keeps %s's muscle and weight where they are now (or where you set them here) whatever you "
                               "do in game: the game's changes are undone within a second. Off: the game moves them again as you play.").c_str(), w),
                     [who] {
                         if (!g[who].lock) return;
                         if (!supported()) { g[who].lock = false; return; }
                         g[who].lockMuscle = muscle(who);
                         g[who].lockWeight = weight(who);
                         util::notify("%s's fitness locked: muscle %d, weight %d", whoName(who).c_str(), g[who].lockMuscle,
                                      g[who].lockWeight);
                     });
            if (!ok) m.na();
        }
    };
    return id;
}

}  // namespace fitness
