#define VICEHOOK_BUILDING
#include "unlimited_bag.cpp"
#include <cassert>
#include <vector>

extern "C" void* getGameBase() { return nullptr; }

template <class T>
void put(uint8_t* bytes, size_t offset, const T& value) {
    std::memcpy(bytes + offset, &value, sizeof value);
}

int main() {
    const std::array<uint8_t, 39> initBytes{
        0xF6,0xC2,0xA5,0x4A,0xC2,0xB6,0xC0,0x6A,0x85,0xEC,0x4C,0xB6,0xC1,
        0xF6,0xC2,0x35,0x71,0xC2,0xB6,0xC0,0x6A,0x85,0x98,0x4C,0xB6,0xC1,
        0xF6,0xC2,0xF9,0x1D,0xC2,0xB6,0xC0,0x6A,0x85,0x34,0x4C,0xB6,0xC1};
    std::array<uint8_t, 0x180> shared{}, owner{};
    std::array<uint8_t, 0x400> thread{};
    std::vector<uint8_t> code(kSharedCodeSize);
    std::vector<uint8_t> statics(0xB000);
    constexpr uint32_t offset = 0x5120;
    put(code.data(), 0x9CF372, initBytes);
    put(shared.data(), 0x10, kShared);
    put(shared.data(), 0xE8, code.data());
    put(shared.data(), 0xF8, kSharedCodeSize);
    const std::array<Import, 2> imports{{{}, {reinterpret_cast<uintptr_t>(shared.data()), kShared, offset, 0, 0}}};
    put(owner.data(), 0x18, uint32_t{0x6F});
    put(owner.data(), 0x1C, uint32_t{0xEADBCE67});
    put(owner.data(), 0x118, static_cast<uint32_t>(statics.size()));
    put(owner.data(), 0x144, static_cast<uint32_t>(imports.size()));
    put(owner.data(), 0x148, imports.data());
    put(thread.data(), 0x270, owner.data());
    put(thread.data(), 0x278, owner.data());
    put(thread.data(), 0x2C0, statics.data());
    put(thread.data(), 0x348, uint32_t{1});
    put(statics.data(), offset + 0xF18, kOriginal);
    const auto t = reinterpret_cast<uintptr_t>(thread.data());
    const auto slot = threadLimits(t);
    assert(slot == reinterpret_cast<uintptr_t>(statics.data() + offset + 0xF18));
    const auto unlimited = limitsForCapacity(kUnlimitedCapacity);
    assert(unlimited.capacity == 32'000'000 && unlimited.fullThreshold == 31'998'800
           && unlimited.partnerThreshold == 31'987'500);
    assert(managedLimits(kOriginal) && managedLimits(unlimited));
    const auto foreign = limitsForCapacity(200'000);
    assert(!managedLimits(foreign));
    assert(!setLimits(slot, foreign, kOriginal));
    assert(read<Limits>(slot) == kOriginal);
    assert(setLimits(slot, kOriginal, unlimited));
    assert(read<Limits>(slot) == unlimited);
    assert(setLimits(slot, unlimited, kOriginal));
    assert(read<Limits>(slot) == kOriginal);
    KeroseneApiV1 api{};
    api.size = sizeof api;
    api.abi_major = KEROSENE_ADDON_ABI_MAJOR;
    api.menu_create = [](void*, const char* name) -> KeroMenu {
        assert(std::strcmp(name, "One Loot Bag") == 0);
        return 1;
    };
    api.add_toggle = [](void*, KeroMenu, const char* label, const char*, int32_t initial, KeroToggleFn callback, void*) -> KeroItem {
        assert(std::strcmp(label, "Unlimited Bag") == 0);
        assert(initial == 0 && callback == onUnlimited);
        return 2;
    };
    api.add_info = [](void*, KeroMenu, const char*, const char*, KeroTextFn, void*) -> KeroItem { return 3; };
    api.add_action = [](void*, KeroMenu, const char*, const char*, KeroActionFn, void*) -> KeroItem { return 4; };
    api.subscribe = [](void*, uint32_t, KeroEventFn, void*) -> int32_t { return 1; };
    api.register_tick = [](void*, KeroTickFn, void*) -> int32_t { return KEROSENE_OK; };
    assert(!api.add_list);
    assert(kerosene_addon_init(&api) == KEROSENE_OK);
    assert(selectedLimits() == kOriginal);
    g_unlimited = true;
    assert(selectedLimits() == unlimited);
    g_unlimited = false;
    assert(selectedLimits() == kOriginal);
    kerosene_addon_shutdown();
    put(owner.data(), 0x118, uint32_t{4096});
    assert(!threadLimits(t));
    put(owner.data(), 0x118, static_cast<uint32_t>(statics.size()));
    code[0x9CF372] ^= 1;
    assert(!threadLimits(t));
    assert(!threadLimits(0));
    std::puts("PASS: only Unlimited Bag is registered, on/off limits, rollback and build guards.");
}
