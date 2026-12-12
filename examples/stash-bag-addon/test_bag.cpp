#define VICEHOOK_BUILDING
#include "stash_bag.cpp"

#include <cassert>

namespace {

constexpr int kInventory = -1073741821;

Guid id(uint32_t value) { return {{0, 0x80000000, value, 0x100}}; }

struct Fixture {
    uint32_t version{kGameBuild};
    uint32_t character{kJason};
    uint32_t carried{1};
    uint32_t lootType{kLootItems[0]};
    bool wrongLootParent{};
    uint32_t requestedCharacterSlot{};
    uint64_t native{};
    uint64_t args[5]{};
    size_t cells{};
    uint64_t ret[2]{};
} g_fixture;

std::array<int32_t, 5> g_registeredAmounts{};
size_t g_registeredCount = 0;

template <typename T>
T& ref(size_t cell) {
    return *reinterpret_cast<T*>(g_fixture.args[cell]);
}

void setItem(Item& item, Guid guid, uint32_t type, Guid parent, uint32_t slot, int64_t quantity, uint32_t children) {
    item.guid = guid;
    item.type = type;
    item.parent = parent;
    item.slot = slot;
    item.quantity = quantity;
    item.children = children;
}

KeroItem registerAction(void*, KeroMenu, const char* label, const char*, KeroActionFn action, void* user) {
    if (action == onInspect) return 1;

    assert(action == onAdd && user && g_registeredCount < g_registeredAmounts.size());
    const auto& option = *static_cast<const AddOption*>(user);
    char expected[32];
    std::snprintf(expected, sizeof expected, "Add %d Loot", option.quantity);
    assert(std::strcmp(label, expected) == 0);
    g_registeredAmounts[g_registeredCount++] = option.quantity;
    return static_cast<KeroItem>(g_registeredCount) + 1;
}

}  // namespace

VH_API uint32_t getGameVersion() { return g_fixture.version; }
VH_API void* getGameBase() { return nullptr; }
VH_API void scriptWait(DWORD) { assert(false); }
VH_API BOOL nativeExists(uint64_t) { return TRUE; }
VH_API void nativeInit(uint64_t native) {
    g_fixture.native = native;
    g_fixture.cells = 0;
    g_fixture.ret[0] = g_fixture.ret[1] = 0;
}

VH_API void nativePush64(uint64_t cell) {
    assert(g_fixture.cells < 5);
    g_fixture.args[g_fixture.cells++] = cell;
}

VH_API uint64_t* nativeCall() {
    auto& fixture = g_fixture;
    const uint32_t lead = fixture.character == kJason ? 10 : 20;
    switch (fixture.native) {
        case kPlayerPed: fixture.ret[1] = 1; break;
        case kPersistentCharacterFromPed:
            assert(fixture.cells == 2 && fixture.args[1] == 1);
            fixture.ret[1] = 2;
            break;
        case kCharacterHash:
            assert(fixture.cells == 2 && fixture.args[1] == 2);
            fixture.ret[0] = fixture.character;
            break;
        case kInventoryFromPed: fixture.ret[0] = static_cast<uint32_t>(kInventory); break;
        case kGuidFromItem:
            assert(static_cast<int32_t>(fixture.args[0]) == kInventory);
            if (fixture.args[2] == kCharacterItem) {
                assert(!ref<Guid>(1).valid());
                fixture.requestedCharacterSlot = static_cast<uint32_t>(fixture.args[3]);
                ref<Guid>(4) = id(lead);
            } else {
                assert(fixture.args[2] == kCarriedBags && fixture.args[3] == kCarriedBagsSlot);
                assert(ref<Guid>(1) == id(lead));
                ref<Guid>(4) = id(lead + 1);
            }
            fixture.ret[0] = 1;
            break;
        case kGetItem:
            assert(ref<Guid>(1) == id(lead + 1));
            setItem(ref<Item>(2), id(lead + 1), kCarriedBags, id(lead), kCarriedBagsSlot, 1, fixture.carried);
            fixture.ret[0] = 1;
            break;
        case kGetChild:
            assert(fixture.args[2] == 0);
            if (ref<Guid>(1) == id(lead + 1)) {
                setItem(ref<Item>(3), id(lead + 2), 0x970D49AE, id(lead + 1), kBagSlot, 1, 1);
            } else {
                assert(ref<Guid>(1) == id(lead + 2));
                const Guid parent = fixture.wrongLootParent ? id(900) : id(lead + 2);
                setItem(ref<Item>(3), id(lead + 3), fixture.lootType, parent, kLootSlot, 22, 0);
            }
            fixture.ret[0] = 1;
            break;
        default: assert(false);
    }
    return fixture.ret;
}

int main() {
    Bag jason{};
    assert(readBag(jason) == nullptr && jason.guid == id(12));
    assert(g_fixture.requestedCharacterSlot == kJasonSlot && jason.quantities[0] == 22);
    assert(submitLoot(jason, kLootItems[0], kMaxAddition) == SubmitResult::Unavailable);
    assert(submitLoot(jason, kLootItems[0], 0) == SubmitResult::Refused);
    assert(submitLoot(jason, kLootItems[0], kMaxAddition + 1) == SubmitResult::Refused);

    Bag after = jason;
    assert(countAdded(jason, after, 0, 1000) == 0);
    after.quantities[0] += 10;
    assert(countAdded(jason, after, 0, 10) == 10);
    assert(countAdded(jason, after, 0, 1000) == 10);
    assert(countAdded(jason, after, 0, 1) == -1);
    ++after.quantities[1];
    assert(countAdded(jason, after, 0, 10) == -1);
    --after.quantities[1];
    after.guid = id(123);
    assert(countAdded(jason, after, 0, 10) == -1);

    g_fixture.character = kLucia;
    Bag lucia{};
    assert(readBag(lucia) == nullptr && lucia.guid == id(22));
    assert(g_fixture.requestedCharacterSlot == kLuciaSlot && lucia.quantities[0] == 22);

    Bag rejected{};
    g_fixture.carried = 0;
    assert(std::strcmp(readBag(rejected), "No equipped stash bag found") == 0);
    g_fixture.carried = 2;
    assert(std::strcmp(readBag(rejected), "Carry exactly one bag to use this addon") == 0);
    g_fixture.carried = 1;
    g_fixture.wrongLootParent = true;
    assert(std::strcmp(readBag(rejected), "Unexpected stash bag contents") == 0);
    g_fixture.wrongLootParent = false;
    g_fixture.lootType = 1;
    assert(std::strcmp(readBag(rejected), "The bag contains an unsupported loot type") == 0);
    g_fixture.version = 0;
    assert(std::strcmp(readBag(rejected), "Needs Xbox game build 1.0.2.1") == 0);

    KeroseneApiV1 api{};
    api.size = sizeof api;
    api.abi_major = KEROSENE_ADDON_ABI_MAJOR;
    api.menu_create = [](void*, const char*) -> KeroMenu { return 1; };
    api.add_action = registerAction;
    api.add_info = [](void*, KeroMenu, const char*, const char*, KeroTextFn, void*) -> KeroItem { return 1; };
    api.item_set_badge = [](void*, KeroItem, int32_t badge) -> int32_t {
        assert(badge == KEROSENE_BADGE_EXP);
        return KEROSENE_OK;
    };
    assert(kerosene_addon_init(&api) == KEROSENE_OK);
    constexpr std::array<int32_t, 5> amounts{1, 10, 50, 100, 1000};
    assert(g_registeredAmounts == amounts);
    std::puts("Stash bag inventory checks passed.");
}
