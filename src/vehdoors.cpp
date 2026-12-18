// Kerosene - Vehicle > Doors. Targets belong to one player and vehicle, never to a saved setting.
// Script slots on 1.0.2.1 (dot-mike, ragetools/vi-natives d3bcddf): the left doors come first.
// VISE's vehicle-physics-controls notes identify the presence, damage and angle queries.
#include "kerosene.h"

namespace vdoors {
namespace {
enum class Position { Missing, Closed, Ajar, Open };
enum Mode { Auto, ForceOpen, ForceClosed };
const char* const modes[] = {"Auto", "Force Open", "Force Closed"};

struct Door {
    int slot;
    const char* label;
    Position position = Position::Missing;
    int mode = Auto;  // ui::Menu::list changes this before calling selectMode
    double retryAt = 0, stableSince = 0;
    int corrections = 0;
};

Door doors[] = {{0, "Front Left"}, {2, "Front Right"}, {1, "Rear Left"},
                {3, "Rear Right"}, {4, "Hood"}, {5, "Trunk / Cargo"}};
int page = -1;
Ped player, changedPed;
Vehicle vehicle;
bool ignore = false;
double nextPoll = 0;

bool supported() {
    return game::nativeOk(0x668E1BDBC2DA5019ull) && game::nativeOk(0x1CCF9BB8A9653CFAull) &&
           game::nativeOk(0x098A5D55219FEBD4ull) && game::nativeOk(0x5B98DBEDAAF31C6Dull) &&
           game::nativeOk(0xE02F15F695C3DB46ull);
}

Vehicle current(const Ped& p) {
    if (!game::exists(p)) return {};
    const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
    if (!game::exists(v)) return {};
    if (game::nativeOk(0x9FEA8FB799F9C643ull) && AITRANSPORT::IS_PED_EXITING_TRANSPORT(p, v)) return {};
    return v;
}

bool sameVehicle() {
    return vehicle.valid() && game::me() == player && current(player) == vehicle;
}

// Some models have gaps, including a two-door car with slots 0 and 2. Don't query a missing door's angle.
float angleOf(const Door& d) {
    if (!vehicle.valid() || !_UNNAMED::_0x668E1BDBC2DA5019(vehicle, d.slot) ||
        VEHICLE::_0x1CCF9BB8A9653CFA(vehicle, d.slot)) return -1.f;
    const float angle = VEHICLE::_0x098A5D55219FEBD4(vehicle, d.slot);
    return angle >= 0.f && angle <= 1.f ? angle : -1.f;
}

Position positionOf(float angle) {
    if (angle < 0.f) return Position::Missing;
    if (angle <= 0.01f) return Position::Closed;
    return angle >= 0.99f ? Position::Open : Position::Ajar;
}

const char* stateName(Position p) {
    switch (p) {
    case Position::Closed: return "Closed";
    case Position::Ajar: return "Ajar";
    case Position::Open: return "Open";
    default: return "Unavailable";
    }
}

void report(const Door& d, const char* event, float angle) {
    util::log("vehicle-doors: %s model=0x%016llX slot=%d (%s) mode=%s state=%s angle=%.3f", event,
              (unsigned long long)game::modelOf(vehicle), d.slot, d.label, modes[d.mode], stateName(positionOf(angle)), angle);
}

void snapshot() {
    if (!sameVehicle()) return;
    for (const Door& d : doors) report(d, "snapshot", angleOf(d));
    util::notify("Door states sent to ViceHook.log");
}

// VISE's 1.0.2.1 ped flag notes document PCF_DontCloseVehicleDoor for exit. Its effect while seated
// is experimental. Only undo a false -> true change we made, on the original character.
constexpr int dontClose = 546;
bool canIgnore() {
    return getGameVersion() == KEROSENE_GAME_BUILD && game::nativeOk(0x376D4AEC811ACEE7ull) &&
           game::nativeOk(0x40BE3B9CE6EC01B3ull);
}

// ViceHook can reload the DLL without running Unload Kerosene. Remember only ownership of the
// temporary player flag. Never use a handle from disk to make a game call.
std::string owner(const Ped& p) {
    if (!p.valid() || util::gameSessionId().empty()) return {};
    return util::gameSessionId() + util::fmt(":%016llX:%016llX", (unsigned long long)p.a, (unsigned long long)p.b);
}

void recordOwner() {
    util::Ini ini;
    const auto path = util::dataDir() + L"state.ini";
    ini.load(path);
    ini.set("door_flag_owner", owner(changedPed));
    ini.save(path, "# Kerosene runtime state (used to recover after a hot reload)\n");
}

void restorePlayer() {
    if (!changedPed.valid()) return;
    const Ped p = changedPed;
    changedPed = {};
    recordOwner();
    if (!game::exists(p)) return;
    if (PED::GET_PED_CONFIG_FLAG(p, dontClose)) PED::SET_PED_CONFIG_FLAG(p, dontClose, FALSE);
    if (PED::GET_PED_CONFIG_FLAG(p, dontClose)) {
        util::log("vehicle-doors: ignore: player flag %d still set after restore", dontClose);
        util::notify("Ignore Open Doors could not restore the player setting.");
    } else util::log("vehicle-doors: ignore: released player flag %d", dontClose);
}

void updatePlayer() {
    if (!ignore || (doors[0].mode != ForceOpen && doors[1].mode != ForceOpen)) return restorePlayer();
    if (PED::GET_PED_CONFIG_FLAG(player, dontClose)) return;
    if (changedPed.valid()) {
        // The game revoked our setting. Don't keep writing it back.
        changedPed = {};
        recordOwner();
        ignore = false;
        util::log("vehicle-doors: ignore: game cleared player flag %d", dontClose);
        return;
    }
    PED::SET_PED_CONFIG_FLAG(player, dontClose, TRUE);
    if (PED::GET_PED_CONFIG_FLAG(player, dontClose)) {
        changedPed = player;
        recordOwner();
        util::log("vehicle-doors: ignore: enabled player flag %d", dontClose);
    } else {
        ignore = false;
        util::notify("The game declined Ignore Open Doors.");
    }
}

bool atTarget(const Door& d, Position p) {
    return p == (d.mode == ForceOpen ? Position::Open : Position::Closed);
}

void command(Door& d, double now) {
    if (d.mode == ForceOpen) VEHICLE::SET_VEHICLE_DOOR_OPEN(vehicle, d.slot, FALSE, FALSE);
    else VEHICLE::SET_VEHICLE_DOOR_SHUT(vehicle, d.slot, FALSE);
    d.retryAt = now + 1.25;  // allow the animation to finish
}

void selectMode(Door& d) {
    if (!sameVehicle()) return reset();
    const float angle = angleOf(d);
    if (angle < 0.f) d.mode = Auto;
    d.corrections = 0;
    const double now = util::now();
    d.retryAt = d.stableSince = now;
    report(d, "request", angle);
    updatePlayer();
    if (d.mode != Auto && !atTarget(d, positionOf(angle))) command(d, now);
    nextPoll = 0;
}

void maintain(Door& d, Position p, float angle, double now) {
    if (d.mode == Auto) return;
    if (p != d.position) report(d, "observed", angle);
    if (p == Position::Missing) {
        d.mode = Auto;
    } else if (atTarget(d, p)) {
        if (p != d.position) d.stableSince = now;
        if (now - d.stableSince >= 3.0) d.corrections = 0;
    } else if (now >= d.retryAt) {
        // Bound repeated attempts if obstructed or if a character keeps shutting the door.
        if (d.corrections >= 3) {
            report(d, "released after repeated resistance", angle);
            d.mode = Auto;
            util::notify("Door resisted control. Returned to Auto.");
        } else {
            ++d.corrections;
            report(d, "correction", angle);
            command(d, now);
        }
    }
}

bool holding() {
    for (const Door& d : doors) if (d.mode != Auto) return true;
    return false;
}

// Only the visible page needs every position. In the background check the held doors alone.
bool poll(double now, bool visible) {
    const Ped p = game::me();
    const Vehicle v = current(p);
    bool changed = v != vehicle || p != player;
    if (changed) {
        reset();
        player = p;
        vehicle = v;
    }
    nextPoll = now + 0.1;
    for (Door& d : doors) {
        if (!visible && d.mode == Auto) continue;
        const float angle = angleOf(d);
        const Position pos = positionOf(angle);
        maintain(d, pos, angle, now);
        changed |= d.position != pos;
        d.position = pos;
    }
    if (changedPed.valid()) updatePlayer();
    return changed;
}

void buildRows(ui::Menu& m) {
    if (!supported()) {
        m.info("Door controls unavailable", "Check your game build and ViceHook version.");
        return;
    }
    poll(util::now(), true);
    for (Door& d : doors) {
        if (d.position == Position::Missing) continue;
        m.list(util::fmt("%s  [%s]", d.label, stateName(d.position)), &d.mode, {modes[0], modes[1], modes[2]},
               util::fmt("Slot %d. Left/right sets the target. Brackets show the actual position. Auto releases control.", d.slot),
               [&d] { selectMode(d); }).saveAs(d.label);  // the binding survives a position change
    }
    if (m.items.empty()) {
        m.info(vehicle.valid() ? "No operable doors" : "Get in a vehicle", "Only intact door slots reported by the vehicle are shown.");
        return;
    }
    if (canIgnore()) {
        m.toggle("Ignore Open Doors", &ignore,
                 "Experimental. Try to stop the player closing a forced-open front door while seated. Released on exit.",
                 [] { if (sameVehicle()) updatePlayer(); else reset(); }).exp();
    }
    m.action("Release All", "Return every door to Auto and turn off Ignore Open Doors.", reset)
        .action("Log Door States", "Write this vehicle's six slot readings to ViceHook.log.", snapshot);
}
}  // namespace

void recoverAfterReload() {
    util::Ini ini;
    if (!ini.load(util::dataDir() + L"state.ini")) return;
    const auto saved = ini.get("door_flag_owner");
    if (saved.empty()) return;
    const Ped p = game::me();
    if (canIgnore() && saved == owner(p)) {
        changedPed = p;
        restorePlayer();
    } else recordOwner();  // different player or game session
}

int buildMenu() {
    page = ui::create("Doors");
    ui::get(page).remember = false;
    ui::get(page).rebuild = buildRows;
    return page;
}

void reset() {
    if (holding()) util::log("vehicle-doors: release: all doors returned to Auto");
    for (Door& d : doors) d.mode = Auto;
    ignore = false;
    restorePlayer();
    nextPoll = 0;
}

void tick(double now) {
    if (ignore && !ui::settings.experimental) {
        ignore = false;
        restorePlayer();
    }
    const bool visible = ui::isOpen() && ui::currentMenu() == page;
    if (!visible && !holding()) {
        if (ignore) reset();
        return;
    }
    if (now < nextPoll || !supported()) return;
    if (poll(now, visible) && visible) ui::refresh();
}
}  // namespace vdoors
