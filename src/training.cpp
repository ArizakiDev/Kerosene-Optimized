// Player > Training Levels, game 1.0.2.1. The Fitness view reads the character's
// training state, not the CurrentLevel statistic published after a workout.
// Owner identification: Syarx, Kerosene #100, and worldsmith by worldsmithh.
// See research/training/NOTES.md for the workout, item effect and body tables.
#include "kerosene.h"
#include "training_data.h"
#include <algorithm>
#include <cstring>

namespace workouts {
namespace {
struct Character {
    uint32_t hash, tag;
    const char* name;
    uintptr_t owner = 0;
};
Character leads[] = {
    {0x072B3FF4u, 0x25350E5Cu, "Jason"},
    {0xD058819Fu, 0xB3634B85u, "Lucia"},
};

Character* current() {
    if (getGameVersion() != KEROSENE_GAME_BUILD || !game::exists(game::me()) || game::transformed() ||
        STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() || CAM::IS_SCREEN_FADED_OUT()) return nullptr;
    const int player = game::player();
    if (player < 0) return nullptr;
    const uint32_t hash = uint32_t(PLAYER::VI_GET_PLAYER_CHARACTER_HASH(player));
    for (auto& lead : leads)
        if (lead.hash == hash) return &lead;
    return nullptr;
}

// The phone displays tiers 0..3 as levels 1..4.
enum Track { Strength, Cardio, Count };
constexpr size_t kOffset[Count] = {0x1C, 0x28};
struct Record {
    uintptr_t state = 0;
    int level[Count] = {};
    uint32_t held = 0;
    int kind = 0, weight = 0;
};

#if !(defined(_WIN32) && defined(_MSC_VER))
uintptr_t testStart = 0, testEnd = 0;
#endif

bool inRange(uintptr_t p, size_t bytes) {
    if (p < 0x10000 || (p & 7) || p > UINTPTR_MAX - bytes) return false;
#if defined(_WIN32) && defined(_MSC_VER)
    MEMORY_BASIC_INFORMATION region{};
    return VirtualQuery(reinterpret_cast<const void*>(p), &region, sizeof region) &&
           region.State == MEM_COMMIT && region.Type == MEM_PRIVATE && region.Protect == PAGE_READWRITE &&
           p + bytes <= uintptr_t(region.BaseAddress) + region.RegionSize;
#else
    return p >= testStart && p + bytes <= testEnd;
#endif
}

template<class T> T field(uintptr_t p, size_t offset) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(p + offset), sizeof value);
    return value;
}

// Validate the owner, nested character ID, level ranges and event-list shape
// again at the point of use. Never keep a managed state pointer across loads.
bool inspect(uintptr_t owner, const Character& lead, Record& out) {
#if defined(_WIN32) && defined(_MSC_VER)
    __try {
#endif
        if (!inRange(owner, 0x90) || field<uint32_t>(owner, 0xC) != lead.hash ||
            field<uint32_t>(owner, 0x14) != lead.tag) return false;
        const uintptr_t s = field<uintptr_t>(owner, 0x50);
        if (!inRange(s, 0x78) || field<uint32_t>(s, 8) != lead.hash ||
            field<uint32_t>(s, 0xC) >= 17 || field<uint32_t>(s, 0x10) >= 16) return false;
        const uintptr_t events = field<uintptr_t>(s, 0x70);
        if (!inRange(events, 0x14)) return false;
        const uintptr_t array = field<uintptr_t>(events, 8);
        if (!inRange(array, 12)) return false;
        const uint32_t capacity = field<uint32_t>(array, 8);
        if (!capacity || capacity > 64 || field<uint32_t>(events, 0x10) > capacity) return false;
        const int strength = field<int>(s, kOffset[Strength]);
        const int cardio = field<int>(s, kOffset[Cardio]);
        if (strength < 0 || strength > 4 || cardio < 0 || cardio > 3) return false;
        out = {s, {strength, cardio}, field<uint32_t>(owner, 0x58),
               field<int>(s, 0xC), field<int>(s, 0x10)};
        return true;
#if defined(_WIN32) && defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}

training::WorkoutOwner mappedOwner(const Character& lead, double now) {
    return training::workoutOwner(int(&lead - leads), now);
}

bool inspectCurrent(const Character& lead, double now, Record& out) {
    const auto mapped = mappedOwner(lead, now);
    return (!mapped.arenaAvailable || mapped.address == lead.owner) && inspect(lead.owner, lead, out);
}

// On Vodka 1.0.2.1 the character heap is a small private allocation in
// the game's 4-8 GiB window. Do not walk the host's renderer and file caches.
constexpr uintptr_t kGameBegin = 0x100000000ull, kGameEnd = 0x200000000ull;
constexpr double kTimeout = 4.0;
struct Search {
    Character* lead = nullptr;
    double started = 0;
    uintptr_t next = kGameBegin, end = 0, candidate = 0;
    size_t bytes = 0;
    bool ambiguous = false, interrupted = false;
} search;

void inspectChunk(uintptr_t start, uintptr_t end) {
#if defined(_WIN32) && defined(_MSC_VER)
    __try {
#endif
        const Character& lead = *search.lead;
        for (uintptr_t p = start; p < end; p += 8) {
            if (field<uint32_t>(p, 0xC) != lead.hash || field<uint32_t>(p, 0x14) != lead.tag) continue;
            Record hit, previous;
            if (!inspect(p, lead, hit)) continue;
            if (search.candidate && inspect(search.candidate, lead, previous) && hit.state != previous.state) {
                search.ambiguous = true;
                return;
            }
            search.candidate = p;
        }
#if defined(_WIN32) && defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) { search.interrupted = true; }  // a page was released
#endif
}

bool searchStep() {
    const double until = util::now() + 0.002;
    unsigned chunks = 0;
    do {
        if (search.next >= search.end) {
#if defined(_WIN32) && defined(_MSC_VER)
            if (search.next >= kGameEnd) return true;
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<const void*>(search.next), &region, sizeof region)) {
                search.interrupted = true;
                return true;
            }
            search.end = std::min(kGameEnd, uintptr_t(region.BaseAddress) + region.RegionSize);
            if (search.end <= search.next) {
                search.interrupted = true;
                return true;
            }
            if (region.State != MEM_COMMIT || region.Type != MEM_PRIVATE ||
                region.Protect != PAGE_READWRITE || region.RegionSize > (64u << 20) ||
                region.BaseAddress != region.AllocationBase) {
                search.next = search.end;
                continue;
            }
#else
            if (search.end || !testStart) return true;
            search.next = testStart;
            search.end = testEnd;
#endif
        }
        const uintptr_t next = std::min(search.end, search.next + (256u << 10));
        inspectChunk(search.next, std::min(next, search.end - 0x17));
        search.bytes += next - search.next;
        search.next = next;
        if (search.ambiguous || search.interrupted) return true;
        ++chunks;
    } while (chunks < 8 && util::now() < until);
    return false;
}

// Game Modes uses the combination of muscle and weight tiers for the outfit,
// then grants one item effect per level through Shared's character attributes.
constexpr uint64_t kStatKey = 0x0CDE8ACB5D22736Dull, kStatRead = 0x5BEA2E0B99571F5Aull;
constexpr uint64_t kProfile = 0x2F989D7004B07C3Full;
constexpr uint64_t kCutscene = 0x5729033625EDA6F2ull, kSwitching = 0xDDDB538E4C474272ull;
constexpr int kMuscle = 29, kWeight = 14;
constexpr int kLimit[Count] = {30, 31};
struct Body { int kind; uint32_t outfit; int muscle, weight, strengthTier, weightTier; };
static_assert(sizeof(Body) == 24);

template<class T, class... Args> bool lookup(T& out, uint64_t native, Args... args) {
    uint64_t ok = 0;
    const uintptr_t p = vh::invoke<uintptr_t>(native, args..., &ok);
    if (!(ok & 0xFF) || p < 0x10000) return false;
#if defined(_WIN32) && defined(_MSC_VER)
    __try {
#endif
        std::memcpy(&out, reinterpret_cast<const void*>(p), sizeof out);
        return true;
#if defined(_WIN32) && defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}

uint32_t keyOf(const Character& lead) {
    if (!game::nativeOk(kStatKey) || !game::nativeOk(kStatRead)) return 0;
    const auto key = vh::invoke<uint32_t>(kStatKey, lead.hash);
    return key == (&lead == &leads[0] ? 0x257E5BACu : 0x2FE5AF54u) ? key : 0;
}

int stat(uint32_t key, int index) {
    return vh::invoke<int>(kStatRead, key, index);
}

bool canTrain() {
    if (!game::nativeOk(kCutscene) || !game::nativeOk(kSwitching)) return false;
    const Ped ped = game::me();
    return !vh::invoke<bool>(kCutscene) && !vh::invoke<bool>(kSwitching) &&
           !PED::IS_PED_DEAD_OR_DYING(ped, true) && !PED::IS_PED_IN_ANY_VEHICLE(ped, false, false, false) &&
           !PED::IS_PED_RUNNING_MOBILE_PHONE_TASK(ped, false);
}

int page = -1;
Character* displayed = nullptr;
Record shown;
struct Row {
    const char* label;
    const char* readback;
    int choice = 0;
};
Row rows[Count] = {{"Strength Training", "Strength (game)"}, {"Cardio Training", "Cardio (game)"}};
// Both controls submit the same one-level story request. Only the target
// differs. Never queue a second step until the game has settled the first.
using Step = int (*)(uintptr_t, uint32_t, uint32_t, uint32_t);
bool chooseTarget = false;
#if !(defined(_WIN32) && defined(_MSC_VER))
Step testGain = nullptr, testLoss = nullptr;
#endif

Step storyStep(bool lowering) {
#if defined(_WIN32) && defined(_MSC_VER)
    const auto host = GetModuleHandleW(L"ViceHook.dll");
    if (!host) return nullptr;
    return reinterpret_cast<Step>(GetProcAddress(host, lowering ? "requestStoryWorkoutLoss" : "requestStoryWorkout"));
#else
    return lowering ? testLoss : testGain;
#endif
}

struct Pending {
    Character* lead = nullptr;
    Track track = Strength;
    uintptr_t state = 0;
    int target = 0, next = 0, limit = 0;
    Body body{};
    bool lowering = false, cancelRemaining = false;
    double due = 0;
} pending;

void requestLevel(Character& lead, Track track, int target) {
    if (pending.lead) return;
    Record live;
    if (displayed != &lead || current() != &lead || !inspectCurrent(lead, util::now(), live) || live.held ||
        live.state != shown.state || live.level[track] != shown.level[track]) {
        util::notify("Training data unavailable or changed. No level was confirmed.");
        ui::refresh();
        return;
    }
    const int from = live.level[track];
    if (from > 3 || target < 0 || target > 3) {
        util::notify("Already at the normal maximum. No workout requested.");
        return;
    }
    if (target == from) {
        util::notify("Already at level %d. No change requested.", from + 1);
        return;
    }
    if (!canTrain()) {
        util::notify("Close the phone and stand on foot in free roam to change training levels.");
        return;
    }
    const bool lowering = target < from;
    const auto step = storyStep(lowering);
    if (!step) {
        util::notify("Training needs the matching ViceHook. Restart the game.");
        return;
    }
    const auto key = keyOf(lead);
    Pending job{&lead, track, live.state, target, from + (lowering ? -1 : 1)};
    job.lowering = lowering;
    job.limit = key ? stat(key, kLimit[track]) : -1;
    if (job.limit < 1 || (track == Strength &&
        (!game::nativeOk(kProfile) || !lookup(job.body, kProfile, lead.hash, job.next, live.weight) ||
         job.body.strengthTier != job.next || job.body.weightTier != live.weight))) {
        util::notify("Training data unavailable or changed. No level was confirmed.");
        return;
    }
    if (!step(lead.owner, lead.hash, track, from)) {
        util::log("training: original %s %s rejected before dispatch", lead.name, rows[track].label);
        util::notify("Story script unavailable. No manual change was made.");
        return;
    }
    job.due = util::now() + 0.5;
    pending = job;
    util::log("training: original %s %s %d -> %d, target %d", lead.name, rows[track].label,
              from + 1, job.next + 1, target + 1);
    util::notify("Waiting for the game to confirm level %d...", job.next + 1);
}

void verify(double now) {
    if (!pending.lead || now < pending.due) return;
    const auto job = pending;
    Character& lead = *job.lead;
    const Track track = job.track;
    Record actual;
    const bool same = current() == &lead && inspectCurrent(lead, now, actual) && actual.state == job.state;
    const uint32_t key = same ? keyOf(lead) : 0;
    const int limit = key ? stat(key, kLimit[track]) : -1;
    const int muscle = key ? stat(key, kMuscle) : -1;
    const int weight = key ? stat(key, kWeight) : -1;
    const bool confirmed = key && !actual.held && actual.level[track] == job.next;
    const bool effect = job.lowering ? (limit > 0 && limit < job.limit)
                                     : (limit > job.limit || (limit == job.limit && limit >= 100));
    const bool ok = confirmed && effect && (track == Cardio || (actual.weight == job.body.weightTier &&
                     muscle == job.body.muscle && weight == job.body.weight));
    if (!ok && same && !actual.held && now < job.due + 1.5) return;
    // A new appearance can arrive later. No player switch or camera movement.
    if (confirmed && track == Strength) {
        if (bool* follow = bodyshape::trainingMuscle(lead.hash)) *follow = true;
    }
    util::log("training: %s %s verified=%d tier=%d limit=%d body=%d muscle=%d weight=%d",
              lead.name, rows[track].label, int(ok), same ? actual.level[track] + 1 : -1,
              limit, actual.kind, muscle, weight);
    pending = {};
    const bool onPage = ui::isOpen() && ui::currentMenu() == page;
    if (same && displayed == &lead) shown = actual;
    if (!same || actual.held) {
        util::notify("Character changed or training locked. Further steps cancelled.");
    } else if (!ok && confirmed) {
        util::notify("Level changed, but the game has not confirmed all rewards. Check the readings.");
    } else if (!ok) {
        util::notify("The game did not confirm the level change. Check the Fitness app.");
    } else if (job.next != job.target) {
        if (!job.cancelRemaining && onPage && chooseTarget && displayed == &lead) {
            requestLevel(lead, track, job.target);
            if (pending.lead) return;
        } else {
            util::notify("Stopped at level %d. Further steps cancelled.", job.next + 1);
        }
    } else if (track == Strength) {
        util::notify("Strength %d, max health %d, muscle %d", job.next + 1, limit, muscle);
    } else {
        util::notify("Cardio %d, max stamina %d", job.next + 1, limit);
    }
    if (onPage) ui::refresh();
}

void show(ui::Menu& m, Character& lead) {
    m.info("Character", "Only the character shown here will be edited.", [&lead] { return i18n::tr(lead.name); });
    if (shown.held) {
        m.info("Not Available", "The current mission is holding training changes. Try again in free roam.");
        return;
    }
    if (!chooseTarget) {
        for (Track track : {Strength, Cardio}) {
            const bool capped = shown.level[track] >= 3;
            m.action(track == Strength ? "Strength +1 (game)" : "Cardio +1 (game)",
                     capped ? "Already at the normal maximum. No workout requested."
                            : track == Strength ? "Stand on foot and close the phone. The game updates muscle appearance naturally."
                                                : "Ask the game to grant one level and its rewards. Stand on foot with the phone closed.",
                     [&lead, track] { requestLevel(lead, track, shown.level[track] + 1); })
                .val([track] { return std::to_string(shown.level[track] + 1); }).exp().noSave();
        }
    } else for (Track track : {Strength, Cardio}) {
        Row& row = rows[track];
        if (shown.level[track] > 3) {
            m.info(row.label, "This character has a special level. It has been left alone.").na();
            continue;
        }
        row.choice = pending.lead == &lead && pending.track == track ? pending.target : shown.level[track];
        m.list(row.label, &row.choice, {"1", "2", "3", "4"},
               "Choose a target and press Enter or A. The game settles one level at a time. Back cancels remaining steps.")
            .noWrap().onEnter([&lead, track] { requestLevel(lead, track, rows[track].choice); }).exp().noSave();
    }
    m.toggle("Manual Level Editor", &chooseTarget,
             "Choose a target or use +1. Both use the original training scripts.",
             [] { ui::refresh(); }).noSave();
    for (Track track : {Strength, Cardio}) {
        m.info(rows[track].readback, "Character data read by the Fitness app. Reopen this page to refresh.", [track] {
            if (pending.lead && pending.track == track)
                return util::fmt("%d -> %d", shown.level[track] + 1, pending.target + 1);
            return std::to_string(shown.level[track] + 1);
        });
    }
    m.info("Max Health / Max Stamina", "Live character attributes. Changes depend on the previous level.", [&lead] {
        const auto key = keyOf(lead);
        return key ? util::fmt("%d / %d", stat(key, kLimit[Strength]), stat(key, kLimit[Cardio])) : "-";
    });
    m.info("Muscle / Weight", "Game values for this body type. Cardio does not set weight.", [&lead] {
        const auto key = keyOf(lead);
        return key ? util::fmt("%d / %d", stat(key, kMuscle), stat(key, kWeight)) : "-";
    });
    if (bool* follow = bodyshape::trainingMuscle(lead.hash)) {
        m.toggle("Use Trained Muscle", follow,
                 "Strength enables this for this session. Turn it off to restore your muscle sliders. Fat is unaffected.").noSave();
    }
}

void rebuild(ui::Menu& m) {
    Character* lead = current();
    if (displayed != lead) {
        displayed = lead;
        search = {};
    }
    if (!lead) {
        m.info("Not Available", "Play as Jason or Lucia on game build 1.0.2.1 to edit training levels.");
        return;
    }
    const auto mapped = mappedOwner(*lead, util::now());
    if (mapped.arenaAvailable) lead->owner = mapped.address;
    if (inspect(lead->owner, *lead, shown)) {
        search = {};
        show(m, *lead);
        return;
    }
    if (!search.lead) {
        search = Search{lead, util::now()};
        util::log("training: %s lookup started", lead->name);
    }
    m.info("Reading training levels...", "You can go back to cancel. The search stops after 4 seconds.",
           [] { return util::fmt("%.1f / 4 s", std::max(0.0, util::now() - search.started)); });
}
}  // namespace

void tick(double now) {
    if (pending.lead && (!ui::isOpen() || ui::currentMenu() != page || !chooseTarget))
        pending.cancelRemaining = true;
    verify(now);
    if (search.lead) {
        if (!ui::isOpen() || ui::currentMenu() != page) {
            util::log("training: lookup cancelled after %zu KiB", search.bytes >> 10);
            search = {};
            return;
        }
        const bool expired = now - search.started >= kTimeout;
        Character* lead = search.lead;
        const auto mapped = mappedOwner(*lead, now);
        if (!expired) {
            if (mapped.arenaAvailable) {
                if (!mapped.address) return;
            } else if (!searchStep()) {
                return;
            }
        }
        const auto candidate = mapped.arenaAvailable ? mapped.address : search.candidate;
        // Never accept a partial search, even when it already saw one valid record.
        const bool found = !expired && (mapped.arenaAvailable || (!search.ambiguous && !search.interrupted)) &&
                           current() == lead && inspect(candidate, *lead, shown);
        lead->owner = found ? candidate : 0;
        util::log("training: %s lookup %.3fs %zu KiB found=%d ambiguous=%d timeout=%d interrupted=%d", lead->name,
                  util::now() - search.started, search.bytes >> 10, int(found), int(search.ambiguous),
                  int(expired), int(search.interrupted));
        search = {};
        if (found) {
            ui::refresh();
        } else {
            auto& m = ui::get(page);
            m.items.clear();
            m.action("Retry training lookup",
                     expired ? "Training lookup timed out. Press Enter or A to try again."
                             : "No unique training record found. Return to free roam and try again.",
                     [] { ui::refresh(); }).noSave();
        }
        return;
    }
}

int buildMenu() {
    page = ui::create("Game Workouts", "game_workouts");
    ui::get(page).remember = false;
    ui::get(page).rebuild = rebuild;
    return page;
}

#if !(defined(_WIN32) && defined(_MSC_VER))
void setTestPromotion(Step fn) { testGain = fn; }
void setTestLoss(Step fn) { testLoss = fn; }
void setTestMemory(void* begin, size_t length) {
    testStart = reinterpret_cast<uintptr_t>(begin);
    testEnd = testStart + length;
    search = {};
    for (auto& lead : leads) lead.owner = 0;
}
#endif
}  // namespace workouts
