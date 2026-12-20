#include "safe_codes_runtime.h"
#include "kerosene.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace safecodes::runtime {
namespace {
constexpr uint64_t kInteractionTarget = 0x3CD0DB1EC11E0857ull;
constexpr uint64_t kTraceResult = 0xAEF704E212175383ull;
constexpr float kReach = 2.5f;

bool keypad(const Entity& object) {
    if (!game::exists(object) || !ENTITY::IS_ENTITY_AN_OBJECT(object)) return false;
    static const std::array<uint64_t, 8> models = {
        util::modelKey("prop_am_rob_safe_large_keypad_01a"), util::modelKey("prop_am_rob_safe_medium_keypad_01a"),
        util::modelKey("prop_am_rob_safe_small_keypad_01a"), util::modelKey("prop_am_rob_safe_reinforced_large_01a"),
        util::modelKey("prop_am_rob_safe_reinforced_medium_01a"), util::modelKey("prop_am_rob_safe_reinforced_small_01a"),
        util::modelKey("prop_am_keypad_01a"), util::modelKey("prop_am_keypad_02a"),
    };
    const uint64_t model = game::modelOf(object);
    return std::find(models.begin(), models.end(), model) != models.end();
}

bool nearVisibleKeypad(const Ped& player, Vector3 position, Vector3 origin, Vector3 rotation) {
    const Vector3 direction = game::rotToDir(rotation);
    constexpr float rayLength = 12.f;
    const Vector3 end = game::vec(origin.x + rayLength * direction.x, origin.y + rayLength * direction.y,
                                  origin.z + rayLength * direction.z);
    const int trace = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(origin, end, -1, player, 7);
    alignas(16) uint64_t hit[2]{}, impact[2]{}, normal[2]{}, target[2]{};
    if (vh::invoke<uint32_t>(kTraceResult, trace, hit, impact, normal, target, FALSE) != 2 || !(hit[0] & 0xFFu)) return false;
    Vector3 point{};
    std::memcpy(&point, impact, sizeof point);
    return game::dist(position, point) <= kReach && keypad(Entity{target[0], target[1]});
}
}

bool keypadInReach(bool searchNearby) {
    if (getGameVersion() != KEROSENE_GAME_BUILD || DLC::GET_IS_LOADING_SCREEN_ACTIVE()) return false;
    const Ped player = game::me();
    if (!game::isPed(player)) return false;
    const Vector3 position = game::coords(player);

    alignas(16) Entity selected{};
    if (game::nativeOk(kInteractionTarget) && vh::invoke<bool>(kInteractionTarget, game::player(), &selected, FALSE, FALSE) &&
        keypad(selected) && game::dist(position, game::coords(selected)) <= kReach) return true;

    if (!searchNearby || !game::nativeOk(kTraceResult) || !game::nativeOk(0x5CE1AA79C886F927ull)) return false;
    if (game::nativeOk(0x13D4BE90ACAD1FDAull) && game::nativeOk(0x7A22D9359FD97A42ull) &&
        nearVisibleKeypad(player, position, CAM::GET_FINAL_RENDERED_CAM_COORD(), CAM::GET_FINAL_RENDERED_CAM_ROT(2))) return true;
    return game::nativeOk(0xF467A691A6ACDFDFull) && game::nativeOk(0xA7D6A859FDAD2D4Aull) &&
           nearVisibleKeypad(player, position, CAM::GET_GAMEPLAY_CAM_COORD(), CAM::GET_GAMEPLAY_CAM_ROT(2));
}
}
