// Kerosene - Training Levels (Player > Jason & Lucia > Training Levels; Daniel210191, pull request #134, asked for by
// EgoHeroic in issue #168): Jason's and
// Lucia's strength, cardio and focus, each with its level, points and (strength, cardio) completed workouts, and a lock
// per character and skill. Menu fields are views of the game's record; a lock stores an exact level / points /
// workouts snapshot in training.ini and puts it back when the game moves it.
// Health & Fitness (0.12.0): max health and max stamina (codeApe-7's PR #160), muscle and weight (Syarx's PR #100),
// the live health of the lead you're playing, and Max Out Training. Weight Tier: the record's weight grade, read from
// the game like the levels, with the body type and weight attribute that go with it, and its own lock
// (`<lead>.weight.tier` in training.ini) that puts the tier back when the game moves it.
// the live health of the lead you're playing, and Max Out Training.
// Max Out Training (0.13.1, its own page): the skills you check (strength, cardio, focus), for Jason, Lucia or both, set
// to the level you pick, up or down, Reset to Base Level (level 1) and Undo Last Change, which puts back what the last
// Apply or Reset replaced.
// The record is searched for only while one of these pages is open or a lock is on (the search reads the story VM's
// arena, up to 64 MiB, in 1 MiB steps). UI fiber (trainingMenu::tick from the main loop, menu callbacks).
#include "kerosene.h"
#include "training_data.h"
#include <algorithm>
#include <charconv>

namespace trainingMenu {
namespace {
struct Setting {
    bool locked = false;
    training::Value target{};
    int level = 1, sessions = 0;
};
Setting settings[2][3];
constexpr training::Skill skills[] = {training::Strength, training::Cardio, training::Focus};
constexpr const char *levelLabels[] = {"Strength Level", "Cardio Level", "Focus Level"};
constexpr const char *pointLabels[] = {"Strength Points", "Cardio Points", "Focus Points"};
constexpr const char *lockLabels[] = {"Lock Current Strength", "Lock Current Cardio", "Lock Current Focus"};
constexpr const char *names[] = {"Jason", "Lucia"};
int root = -1, pages[] = {-1, -1}, maxPage = -1;
unsigned located = 0;
int weightTiers[2] = {1, 1};  // the Weight Tier rows (1..4), taken from the game whenever a page is built or shown
struct WeightLock {
    bool locked = false;
    int target = 0;  // the tier kept, 0..3
} weightLocks[2];
bool loaded = false;
double nextCheck = 0;
double bindingUntil[2]{};  // Only an explicit device interaction requests discovery for a closed page.
constexpr double kReadoutEvery = 0.5;  // the Health & Fitness rows read the game at most this often
struct Readout {
    double at = -1;
    training::Fitness fitness;
    int health = -1, maxHealth = -1;  // the live ped's, for the lead you're playing
} readouts[2];

std::wstring path() { return util::dataDir() + L"training.ini"; }
std::string prefix(int who, training::Skill skill) {
    return std::string(who ? "lucia." : "jason.") + (skill == training::Strength ? "strength."
                                                     : skill == training::Cardio ? "cardio."
                                                                                 : "focus.");
}
void save() {
    util::Ini ini;
    for (int who = 0; who < 2; ++who)
        for (auto skill : skills) {
            const auto &s = settings[who][skill];
            if (!s.locked)
                continue;
            const auto k = prefix(who, skill);
            ini.seti(k + "level", s.target.level);
            ini.seti(k + "points", s.target.points);
            ini.seti(k + "sessions", s.target.sessions);
        }
    for (int who = 0; who < 2; ++who)
        if (weightLocks[who].locked)
            ini.seti(std::string(who ? "lucia" : "jason") + ".weight.tier", weightLocks[who].target);
    if (!ini.save(path(), "# Kerosene training locks\n"))
        util::notify("Training locks could not be saved.");
}
bool wholeNumber(const std::string &text, int &value) {
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && value >= 0;
}
void load() {
    if (loaded)
        return;
    loaded = true;
    util::Ini ini;
    if (!ini.load(path()))
        return;
    for (int who = 0; who < 2; ++who)
        for (auto skill : skills) {
            const auto k = prefix(who, skill);
            training::Value value;
            if (wholeNumber(ini.get(k + "level"), value.level) && wholeNumber(ini.get(k + "points"), value.points) &&
                wholeNumber(ini.get(k + "sessions"), value.sessions) && training::allowed(who, skill, value)) {
                settings[who][skill].locked = true;
                settings[who][skill].target = value;
            }
        }
    for (int who = 0; who < 2; ++who) {
        int tier = -1;
        if (wholeNumber(ini.get(std::string(who ? "lucia" : "jason") + ".weight.tier"), tier) && tier <= training::kTopWeight)
            weightLocks[who] = {true, tier};
    }
}
bool onPage() {
    if (!ui::isOpen())
        return false;
    const int id = ui::currentMenu();
    return id == root || id == pages[0] || id == pages[1] || id == maxPage;
}
bool anyLocked() {
    for (const auto &character : settings)
        for (const auto &setting : character)
            if (setting.locked)
                return true;
    for (const auto &lock : weightLocks)
        if (lock.locked)
            return true;
    return false;
}
void unavailable() {
    util::notify("Training data is not ready.");
    ui::refresh();
}
void change(int who, training::Skill skill, bool levelChanged) {
    auto &s = settings[who][skill];
    training::Value v;
    if (!training::read(who, skill, v))
        return unavailable();
    if (levelChanged && v.level != s.level - 1)
        v = {s.level - 1, 0, 0};
    else if (!levelChanged)
        v.sessions = s.sessions;
    if (!training::write(who, skill, v))
        return unavailable();
    if (s.locked) {
        s.target = v;
        save();
    }
    readouts[who].at = -1;
    ui::refresh();
}
void changeWeight(int who) {
    int tier = -1;
    if (!training::readWeight(who, tier))
        return unavailable();
    if (tier != weightTiers[who] - 1 && !training::writeWeight(who, weightTiers[who] - 1))
        return unavailable();
    if (weightLocks[who].locked) {
        weightLocks[who].target = weightTiers[who] - 1;  // a lock holds the tier set here
        save();
    }
    readouts[who].at = -1;
    ui::refresh();
}
void toggleWeight(int who) {
    auto &lock = weightLocks[who];
    if (lock.locked && !training::readWeight(who, lock.target)) {
        lock.locked = false;
        return unavailable();
    }
    save();
    ui::refresh();
}
void toggle(int who, training::Skill skill) {
    auto &s = settings[who][skill];
    if (s.locked && !training::read(who, skill, s.target)) {
        s.locked = false;
        return unavailable();
    }
    save();
    ui::refresh();
}
void editPoints(int who, training::Skill skill) {
    training::Value initial;
    if (!training::read(who, skill, initial))
        return unavailable();
    ui::textInput(i18n::tr(pointLabels[skill]), std::to_string(initial.points), [who, skill, initial](const std::string &raw) {
        const std::string text = util::trim(raw);
        int points = 0;
        if (!wholeNumber(text, points))
            return util::notify("Enter a non-negative whole number.");
        training::Value v;
        if (!training::read(who, skill, v) || v.level != initial.level)
            return unavailable();
        v.points = points;
        if (!training::write(who, skill, v))
            return unavailable();
        auto &s = settings[who][skill];
        if (s.locked) {
            s.target = v;
            save();
        }
        ui::refresh();
    });
}
// Who the player is now, in this file's numbering (0 Jason, 1 Lucia), -1 neither (a model, an NPC).
int playingAs() {
    const int lead = game::lead();  // 1 Jason, 0 Lucia, -1 neither: another model or an NPC is never a lead's ped
    return lead == 1 ? 0 : lead == 0 ? 1 : -1;
}
const Readout &readout(int who) {
    Readout &r = readouts[who];
    const double now = util::now();
    if (r.at >= 0 && now - r.at < kReadoutEvery)
        return r;
    r = Readout{};
    r.at = now;
    training::fitness(who, r.fitness);
    if (playingAs() == who) {
        const Ped p = game::me();
        if (p.valid() && game::exists(p)) {
            r.health = ENTITY::GET_ENTITY_HEALTH(p);
            r.maxHealth = ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE);
        }
    }
    return r;
}
std::string number(int v) { return v >= 0 ? std::to_string(v) : std::string("-"); }
std::string levels(int who) {
    training::Value str, card, focus;
    if (!(located & (1u << who)) || !training::read(who, training::Strength, str) ||
        !training::read(who, training::Cardio, card) || !training::read(who, training::Focus, focus))
        return std::string();
    return util::fmt("%d / %d / %d", str.level + 1, card.level + 1, focus.level + 1);
}
void healthRows(ui::Menu &m, int who) {
    m.info("Max Health", "Your character's max health. Each strength level adds 10, like the game's workouts.",
           [who] { return number(readout(who).fitness.maxHealth); })
        .info("Max Stamina", "The character's maximum stamina. Each cardio level adds 10, as the game's own workouts do.",
              [who] { return number(readout(who).fitness.maxStamina); })
        .info("Muscle / Weight", "The body the game shows for this character's strength and weight (0 to 100).", [who] {
            const auto &f = readout(who).fitness;
            return number(f.muscle) + " / " + number(f.weight);
        });
    if (playingAs() == who)
        m.info("Health", "Your health right now, and the most it can be.", [who] {
            const auto &r = readout(who);
            return r.health >= 0 && r.maxHealth > 0 ? util::fmt("%d / %d", r.health, r.maxHealth) : std::string("-");
        });
}
// Max Out Training's page: who, which skills, which level. Remember Options keeps the choices between sessions.
enum { kJason, kLucia, kBoth };
int maxWho = kBoth;
bool maxSkill[3] = {true, true, true};      // strength, cardio, focus
int maxLevel = training::kTopRegular;        // a list index: 0 is level 1 (base), 3 level 4, 4 Lucia's special 5
// What the last Apply or Reset replaced, for Undo Last Change: the whole value of each skill it moved.
struct Replaced {
    bool held = false;
    training::Value before{}, after{};
} undo[2][3];
bool anyUndo() {
    for (const auto &character : undo)
        for (const auto &u : character)
            if (u.held)
                return true;
    return false;
}
// Writes v and keeps a lock on that skill holding it. False when the game's record can't be written.
bool put(int who, training::Skill skill, training::Value v) {
    if (!training::write(who, skill, v))
        return false;
    auto &s = settings[who][skill];
    if (s.locked)
        s.target = v;
    return true;
}
// Every checked skill of the chosen lead(s) at `level` (a list index, so from 0), each clamped to the most that skill
// has (Lucia's strength 5, everything else 4). Exact: a skill above the level comes down. A skill already at it keeps
// its progress; one that moves starts its level with no points or workouts, as a level changed on the skill's own row.
void setLevels(int level) {
    if (!maxSkill[training::Strength] && !maxSkill[training::Cardio] && !maxSkill[training::Focus])
        return util::notify("Check at least one skill.");
    bool lockMoved = false;
    for (int who = 0; who < 2; ++who) {
        if (maxWho != kBoth && maxWho != who)
            continue;
        const char *name = names[who];
        if (!(located & (1u << who))) {
            util::notify("%s: training data is not ready.", i18n::tr(name).c_str());
            continue;
        }
        training::Value before[3];
        bool readAll = true;
        for (auto skill : skills)
            readAll = readAll && training::read(who, skill, before[skill]);
        if (!readAll) {
            util::notify("%s: training data is not ready.", i18n::tr(name).c_str());
            continue;
        }
        int changed = 0, shown = 0;
        bool failed = false;
        Replaced replaced[3];
        for (auto skill : skills) {
            if (!maxSkill[skill])
                continue;
            const int target = std::min(level, training::highest(who, skill));
            shown = std::max(shown, target + 1);
            if (before[skill].level == target)
                continue;
            const training::Value v{target, 0, 0};
            if (!put(who, skill, v)) {
                failed = true;
                break;
            }
            replaced[skill] = {true, before[skill], v};
            lockMoved = lockMoved || settings[who][skill].locked;
            ++changed;
        }
        if (changed)  // a new change replaces what Undo held for this lead; the other lead's stays
            for (auto skill : skills)
                undo[who][skill] = replaced[skill];
        readouts[who].at = -1;
        if (failed)
            util::notify("%s: training data is not ready.", i18n::tr(name).c_str());
        else if (changed)
            util::notify("%s: training set to level %d", i18n::tr(name).c_str(), shown);
        else
            util::notify("%s: training is already at level %d", i18n::tr(name).c_str(), shown);
    }
    if (lockMoved)
        save();
    ui::refresh();
}
// Puts back what the last Apply or Reset replaced, for the skills the game hasn't moved since (a skill it moved on its
// own, a workout finished in play, keeps the game's value).
void undoLast() {
    if (!anyUndo())
        return util::notify("Nothing to undo.");
    bool lockMoved = false;
    for (int who = 0; who < 2; ++who) {
        int restored = 0, kept = 0;
        bool held = false, failed = false;
        for (auto skill : skills) {
            auto &u = undo[who][skill];
            if (!u.held)
                continue;
            held = true;
            training::Value now;
            if (!(located & (1u << who)) || !training::read(who, skill, now)) {
                failed = true;
                continue;  // kept for a later try, once the record is found again
            }
            if (!(now == u.after)) {
                ++kept;
                u.held = false;
                continue;
            }
            if (!put(who, skill, u.before)) {
                failed = true;
                continue;
            }
            lockMoved = lockMoved || settings[who][skill].locked;
            u.held = false;
            ++restored;
        }
        if (!held)
            continue;
        readouts[who].at = -1;
        const std::string name = i18n::tr(names[who]);
        if (failed)
            util::notify("%s: training data is not ready.", name.c_str());
        else if (restored)
            util::notify(kept ? "%s: training levels put back (the game moved some since)" : "%s: training levels put back",
                         name.c_str());
        else
            util::notify("%s: the game changed these levels since; nothing put back", name.c_str());
    }
    if (lockMoved)
        save();
    ui::refresh();
}
void buildMaxPage() {
    maxPage = ui::create("Max Out Training", "training_max");
    auto &m = ui::get(maxPage);
    m.newIn = "0.13.1";
    m.list("Character", &maxWho, {"Jason", "Lucia", "Both"}, "Whose training Apply, Reset and Undo change.")
        .markNew("0.13.1")
        .toggle("Strength", &maxSkill[training::Strength],
                "Change strength. Each level adds 10 max health and a stronger body (save and reload once to see it).")
        .toggle("Cardio", &maxSkill[training::Cardio], "Change cardio, the character's endurance. Each level adds 10 max stamina.")
        .toggle("Focus", &maxSkill[training::Focus], "Change focus.")
        .list("Target Level", &maxLevel, {"1 (Base)", "2", "3", "4 (Max)", "5 (Lucia's special strength)"},
              "The level Apply sets every checked skill to, up or down. 5 is Lucia's special strength body; every other "
              "skill stops at 4.")
        .noWrap()
        .action("Apply", "Set every checked skill to the target level. A skill that moves starts its level at zero "
                "progress; max health and stamina follow strength and cardio as in the game.",
                [] { setLevels(maxLevel); })
        .action("Reset to Base Level", "Every checked skill back to level 1, progress at zero. Max health and stamina "
                "fall with strength and cardio.",
                [] { setLevels(0); })
        .action("Undo Last Change", "Put back the levels, points and workouts the last Apply or Reset replaced.", [] { undoLast(); })
        .val([] { return anyUndo() ? std::string() : i18n::tr("Nothing to undo"); })
        .info("Jason", "Strength / cardio / focus levels now.", [] { return levels(0); })
        .info("Lucia", "Strength / cardio / focus levels now.", [] { return levels(1); });
    for (auto &it : m.items)
        if (it.type == ui::Type::Action || it.type == ui::Type::Info)
            it.remember = false;
}
void addSkill(ui::Menu &m, int who, training::Skill skill, training::Value current) {
    auto &s = settings[who][skill];
    s.level = current.level + 1;
    s.sessions = current.sessions;
    m.integer(levelLabels[skill], &s.level, 1, training::highest(who, skill) + 1, 1, "%d",
              "Set the training level. Changing level starts its workout progress at zero.", [=] { change(who, skill, true); });
    if (skill != training::Focus)
        m.integer(skill == training::Strength ? "Strength Workouts" : "Cardio Workouts", &s.sessions, 0, 3, 1, "%d",
                  "Completed workouts within this level. Adjust these without changing level.", [=] { change(who, skill, false); });
    m.action(pointLabels[skill], "Points earned in this level. Enter a whole number. The game decides when you level up.",
             [=] { editPoints(who, skill); }).withInputPreset(ui::Item::InputPreset::WholeNumber)
        .val([=] {
            training::Value v;
            return training::read(who, skill, v) ? std::to_string(v.points) : std::string();
        })
        .toggle(lockLabels[skill], &s.locked,
                "Keep the current level and progress between sessions. Changing a value here updates what's kept.",
                [=] { toggle(who, skill); });
}
} // namespace

int buildMenu() {
    load();
    root = ui::create("Training Levels", "training_levels");
    buildMaxPage();
    for (int who = 0; who < 2; ++who) {
        pages[who] = ui::create(names[who], who ? "training_lucia" : "training_jason");
        auto &page = ui::get(pages[who]);
        page.remember = false;
        page.prepareBinding = [who] {
            const double now = util::now();
            bindingUntil[who] = now + 5.0;
            tick(now);
        };
        page.rebuild = [who](ui::Menu &m) {
            training::Value str, card, focus;
            if ((located & (1u << who)) && training::read(who, training::Strength, str) &&
                training::read(who, training::Cardio, card) && training::read(who, training::Focus, focus)) {
                addSkill(m, who, training::Strength, str);
                addSkill(m, who, training::Cardio, card);
                addSkill(m, who, training::Focus, focus);
                int tier = -1;
                if (training::readWeight(who, tier)) {
                    weightTiers[who] = tier + 1;
                    m.integer("Weight Tier", &weightTiers[who], 1, training::kTopWeight + 1, 1, "%d",
                              "This character's weight, 1 (lightest) to 4 (heaviest), as the game has it. The body type "
                              "and weight value follow.", [who] { changeWeight(who); })
                        .toggle("Lock Current Weight", &weightLocks[who].locked,
                                "Keep this weight tier between sessions. Changing the tier here updates what's kept.",
                                [who] { toggleWeight(who); });
                }
                m.link("Max Out Training", maxPage, "Pick the skills and the level, up or down, for this character or "
                       "both; Reset to Base Level and Undo Last Change.", [who] { maxWho = who; });
            } else {
                m.info("Training data is not ready.", getGameVersion() != KEROSENE_GAME_BUILD
                                                          ? "Training levels require GTA VI game build 1.0.2.1."
                                                          : "Training controls appear when the game loads this character's data.");
                // A stored lock must always be possible to turn off, including on an unsupported build.
                for (auto skill : skills) {
                    auto &s = settings[who][skill];
                    if (s.locked)
                        m.toggle(lockLabels[skill], &s.locked, "Turn off this saved lock.", [=] { toggle(who, skill); });
                }
                if (weightLocks[who].locked)
                    m.toggle("Lock Current Weight", &weightLocks[who].locked, "Turn off this saved lock.",
                             [who] { toggleWeight(who); });
            }
            healthRows(m, who);
            m.info("Updating body appearance",
                   "After changing strength or weight, save once and reload that same save to refresh the visible body.");
        };
    }
    ui::get(root).remember = false;
    ui::get(root)
        .link("Jason", pages[0], "Set this character's strength, cardio and focus, or hold the values they have now.")
        .val([] { return levels(0); })
        .link("Lucia", pages[1], "Set this character's strength, cardio and focus, or hold the values they have now.")
        .val([] { return levels(1); })
        .link("Max Out Training", maxPage, "Pick the skills and the level, up or down, for this character or "
              "both; Reset to Base Level and Undo Last Change.")
        .markNew("0.13.1");
    return root;
}
void tick(double now) {
    if (!loaded || now < nextCheck)
        return;
    // A character switch with a page open: the live Health row follows whoever you are now.
    static int s_playing = -2;
    const int playingNow = onPage() ? playingAs() : -2;
    if (playingNow != s_playing) {
        if (playingNow != -2 && s_playing != -2)
            ui::refresh();
        s_playing = playingNow;
    }
    unsigned wanted = 0;
    for (int who = 0; who < 2; ++who) {
        if (now < bindingUntil[who] || (onPage() && (ui::currentMenu() == root || ui::currentMenu() == maxPage || ui::currentMenu() == pages[who])))
            wanted |= 1u << who;
        for (auto skill : skills)
            if (settings[who][skill].locked)
                wanted |= 1u << who;
        if (weightLocks[who].locked)
            wanted |= 1u << who;
    }
    // Never Hungry shares the incremental search. With it off the usual idle path does no extra lookups.
    const bool nutrition = player::state().neverHungry;
    int target = -1;
    if (nutrition && getGameVersion() == KEROSENE_GAME_BUILD && game::me().valid() &&
        !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() && !CAM::IS_SCREEN_FADED_OUT())
        target = playingAs();
    if (target >= 0) wanted |= 1u << target;
    if (!wanted) {
        training::maintainNutrition(now, -1, 0);
        // Nothing to show or hold: no search (it reads up to 64 MiB of the game). What was found is checked again,
        // cheaply, the next time a page opens or a lock goes on.
        nextCheck = now + 0.1;
        return;
    }
    const unsigned wasReady = located;
    located = training::ready(now, wanted);
    nextCheck = now + ((wanted & ~located) ? 0.03 : (target >= 0 ? 0.25 : 0.75));
    training::maintainNutrition(now, target, located);
    if (wasReady != located)
        util::log("training: available characters: Jason=%d Lucia=%d", int(located & 1u), int((located >> 1) & 1u));
    if (wasReady != located && onPage())
        ui::refresh();
    if (!located)
        return;
    for (int who = 0; who < 2; ++who) {
        const auto &lock = weightLocks[who];
        const bool showing = onPage() && ui::currentMenu() == pages[who];
        int tier = -1;
        if ((!lock.locked && !showing) || !training::readWeight(who, tier))
            continue;
        if (lock.locked && tier != lock.target && training::writeWeight(who, lock.target))
            tier = lock.target;  // the game moved a locked tier: put back
        if (showing)
            weightTiers[who] = tier + 1;  // the game's own weight, as the levels below follow theirs
    }
    for (int who = 0; who < 2; ++who)
        for (auto skill : skills) {
            auto &s = settings[who][skill];
            const bool showing = onPage() && ui::currentMenu() == pages[who];
            if (!s.locked && !showing)
                continue;
            training::Value v;
            if (!training::read(who, skill, v))
                continue;
            if (s.locked && !(v == s.target) && training::write(who, skill, s.target))
                v = s.target;
            if (showing) {
                s.level = v.level + 1;
                s.sessions = v.sessions;
            }
        }
}
void reset() {
    const bool hadLocks = anyLocked();
    for (auto &character : settings)
        for (auto &setting : character)
            setting.locked = false;
    for (auto &lock : weightLocks)
        lock.locked = false;
    if (hadLocks)
        save();
    for (auto &character : undo)
        for (auto &u : character)
            u = {};
    located = 0;
    nextCheck = 0;
    bindingUntil[0] = bindingUntil[1] = 0;
    training::forgetLocation();
}
} // namespace trainingMenu
