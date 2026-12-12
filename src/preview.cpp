// Kerosene - Spawn Preview (0.14.0): while a vehicle, ped, object or weapon row is highlighted, a see-through copy
// stands in front of you and turns. It has no collision, is frozen and is deleted when the highlight moves, the menu
// closes or you spawn something. A weapon has no model that can be made on its own: a stand-in ped holds it.
// tick() runs on the UI fiber; making the model waits for the game, so that part is a job on the worker fiber.
#include "kerosene.h"

#include <cmath>

namespace preview {
namespace {
constexpr double kSettle = 0.35;  // the highlight rests this long first: scrolling a list loads nothing
constexpr float kSpin = 0.7f;     // radians a second
const char* const kStandIn = "a_m_m_aa_corporate_formal_mixed_high_00";  // peds.txt

struct Want {
    uint64_t key = 0;
    bool weapon = false;
    bool operator==(const Want& o) const { return key == o.key && weapon == o.weapon; }
};
bool g_enabled = true;
Want g_want;     // the highlighted row's
Want g_shown;    // what has been made (or tried)
Want g_skip;     // cleared by a spawn: not again until another row
Entity g_entity;
bool g_building = false;
double g_since = 0.0, g_last = 0.0;
float g_angle = 0.f;

Want highlighted() {
    Want w;
    const int menu = ui::currentMenu(), row = ui::currentRow();
    if (!g_enabled || !ui::isOpen() || menu < 0 || row < 0 || row >= int(ui::get(menu).items.size())) return w;
    const ui::Item& it = ui::get(menu).items[size_t(row)];
    w.key = it.previewKey;
    w.weapon = it.previewWeapon;
    return w;
}

void remove() {
    if (g_entity.valid()) game::deleteEntity(g_entity);
    g_entity = Entity{};
}

void build(const Want w) {
    g_building = false;
    if (!(w == g_want)) return;  // moved on while queued
    g_shown = w;
    const uint64_t model = w.weapon ? util::modelKey(kStandIn) : w.key;
    if (!game::modelValid(model) && !game::modelIsVehicle(model)) return;
    g_building = true;
    const bool loaded = game::loadModel(model, 4000);
    const Ped me = game::me();
    Entity made;
    if (loaded && w == g_want && game::exists(me)) {
        const bool vehicle = !w.weapon && game::modelIsVehicle(model);
        const bool ped = w.weapon || game::modelIsPed(model);
        Vector3 pos = game::offset(me, 0.f, vehicle ? 8.f : ped ? 3.f : 5.f, 0.f);
        float z = 0;
        if (game::groundZ(pos, &z) && std::fabs(z - pos.z) < 6.f) pos.z = vehicle ? z + 0.5f : z;
        if (vehicle) {
            Vehicle v;
            if (game::createVehicle(model, pos, 0.f, &v)) made = v;
        } else if (ped) {
            Ped p;
            if (game::createPed(model, pos, game::heading(me) + 3.14159265f, &p)) made = p;
        } else {
            Object o;
            if (game::createObject(model, pos, &o)) made = o;
        }
        if (made.valid() && game::exists(made)) {
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(made, TRUE, TRUE);
            ENTITY::SET_ENTITY_COLLISION(made, FALSE, FALSE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(made, TRUE);
            ENTITY::SET_ENTITY_ALPHA(made, 200, FALSE);
            if (ped) PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(made, TRUE);
            if (w.weapon) {
                std::string why;
                const Ped holder(made);
                if (vspawn::giveItem(holder, uint32_t(w.key), 1, &why))
                    WEAPON::SET_CURRENT_PED_WEAPON(holder, uint32_t(w.key), TRUE, 0, FALSE, FALSE, 0);
                else util::log("preview: weapon %08X: %s", uint32_t(w.key), why.c_str());
            }
        }
    }
    game::releaseModel(model);
    g_building = false;
    if (!(w == g_want)) {  // moved on while it was being made
        if (made.valid()) game::deleteEntity(made);
        return;
    }
    remove();
    g_entity = made;
    g_angle = 0.f;
}
}  // namespace

bool& enabled() { return g_enabled; }

void clear() {
    g_skip = highlighted();
    g_want = Want{};
    g_shown = Want{};
    remove();
}

void tick(double now) {
    const float dt = float(now - g_last);
    g_last = now;
    Want w = highlighted();
    if (w == g_skip) w = Want{};
    else g_skip = Want{};
    if (!(w == g_want)) {
        g_want = w;
        g_shown = Want{};
        g_since = now;
        remove();
    }
    if (g_want.key && !(g_shown == g_want) && !g_building && now - g_since >= kSettle && !jobs::busy()) {
        const Want next = g_want;
        g_building = true;
        if (!jobs::post("Preview", [next] { build(next); })) g_building = false;
    }
    if (g_entity.valid() && game::exists(g_entity)) {
        g_angle += kSpin * (dt > 0.f && dt < 0.2f ? dt : 0.f);
        ENTITY::SET_ENTITY_HEADING(g_entity, g_angle);
    }
}
}  // namespace preview
