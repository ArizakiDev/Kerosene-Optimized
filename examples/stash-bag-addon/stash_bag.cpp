#include "kerosene_addon.h"
#include "nativecaller.h"

#include <array>
#include <cstddef>
#include <cstdio>

namespace {

constexpr uint32_t kGameBuild = 0x6AF783D4;
constexpr uint32_t kImageSize = 0x0B06D000;
constexpr uint64_t kPlayerPed = 0x6471F11FF69D8A77;
constexpr uint64_t kPersistentCharacterFromPed = 0xC2AFEF69CD5E1C47;
constexpr uint64_t kCharacterHash = 0xE14D40F7F7B2B95D;
constexpr uint64_t kInventoryFromPed = 0x5C09919CEC2DCB5D;
constexpr uint64_t kGuidFromItem = 0xE7A37576779202C1;
constexpr uint64_t kGetItem = 0x3B546F7668FF1710;
constexpr uint64_t kGetChild = 0xD4C7C4BB3265B7A0;
constexpr uint32_t kJason = 0x072B3FF4;
constexpr uint32_t kLucia = 0xD058819F;
constexpr uint32_t kCharacterItem = 0x4F31C2D3;
constexpr uint32_t kJasonSlot = 0xD07C7F8D;
constexpr uint32_t kLuciaSlot = 0xDEA71BFA;
constexpr uint32_t kCarriedBags = 0xADD53A2D;
constexpr uint32_t kCarriedBagsSlot = 0x5E21B84F;
constexpr uint32_t kBagSlot = 0x2A0DE6F6;
constexpr uint32_t kLootSlot = 0xE2F17C38;
constexpr std::array<uint32_t, 3> kLootItems = {0x961EDE90, 0xC7E59BAC, 0xF0C21B48};
constexpr int32_t kMaxAddition = 1000;

struct AddOption {
    int32_t quantity;
    const char* label;
};

AddOption g_addOptions[] = {
    {1, "Add 1 Loot"},
    {10, "Add 10 Loot"},
    {50, "Add 50 Loot"},
    {100, "Add 100 Loot"},
    {kMaxAddition, "Add 1000 Loot"},
};

struct Guid {
    std::array<uint32_t, 4> words{};
    bool operator==(const Guid& other) const { return words == other.words; }
    bool valid() const { return !(words == std::array<uint32_t, 4>{}); }
};

// Script inventory record. Keep the extra buffer space used by Kerosene's own reads.
struct alignas(16) Item {
    Guid guid;
    uint32_t type{};
    Guid parent;
    uint32_t slot{};
    uint8_t worn{};
    uint8_t reserved[7]{};
    int64_t quantity{};
    uint32_t children{};
    uint8_t expired{};
    uint8_t tail[67]{};
};
static_assert(sizeof(Item) == 128);
static_assert(offsetof(Item, quantity) == 0x30 && offsetof(Item, children) == 0x38);

struct Bag {
    int inventory{-1};
    Guid guid;
    std::array<int64_t, kLootItems.size()> quantities{};
};

const KeroseneApiV1* g_api = nullptr;
char g_status[96] = "Inspect the bag you are carrying";
bool g_pending = false;
bool g_writesStopped = false;

const char* readContents(Bag& bag, const Item& container) {
    bag.guid = container.guid;
    bag.quantities = {};
    if (container.children > 64) return "Unexpected stash bag layout";

    for (unsigned index = 0; index < container.children; ++index) {
        Item loot{};
        if (!vh::invoke<bool>(kGetChild, bag.inventory, &bag.guid, index, &loot)
            || !loot.guid.valid() || !(loot.parent == bag.guid) || loot.slot != kLootSlot
            || loot.expired || loot.children || loot.quantity <= 0 || loot.quantity > 1'000'000) {
            return "Unexpected stash bag contents";
        }
        size_t kind = 0;
        while (kind < kLootItems.size() && kLootItems[kind] != loot.type) ++kind;
        if (kind == kLootItems.size()) return "The bag contains an unsupported loot type";
        bag.quantities[kind] += loot.quantity;
    }
    return nullptr;
}

const char* readBag(Bag& bag) {
    if (getGameVersion() != kGameBuild) return "Needs Xbox game build 1.0.2.1";
    for (const uint64_t id : {kPlayerPed, kPersistentCharacterFromPed, kCharacterHash, kInventoryFromPed,
                              kGuidFromItem, kGetItem, kGetChild}) {
        if (!nativeExists(id)) return "Inventory API unavailable";
    }

    const Ped ped = vh::invoke<Ped>(kPlayerPed);
    if (!(ped.a | ped.b)) return "Player unavailable";
    const Entity record = vh::invoke<Entity>(kPersistentCharacterFromPed, ped);
    if (!(record.a | record.b)) return "Story character unavailable";
    const auto character = vh::invoke<uint32_t>(kCharacterHash, record);
    if (character != kJason && character != kLucia) return "Switch to Jason or Lucia first";
    const uint32_t characterSlot = character == kJason ? kJasonSlot : kLuciaSlot;
    bag.inventory = vh::invoke<int>(kInventoryFromPed, ped);
    if (bag.inventory == -1) return "Player inventory unavailable";

    alignas(16) const Guid root{};
    alignas(16) Guid characterGuid{}, carrierGuid{};
    if (!vh::invoke<bool>(kGuidFromItem, bag.inventory, &root, kCharacterItem, characterSlot, &characterGuid)
        || !characterGuid.valid()) return "Story character inventory unavailable";
    if (!vh::invoke<bool>(kGuidFromItem, bag.inventory, &characterGuid, kCarriedBags, kCarriedBagsSlot, &carrierGuid)
        || !carrierGuid.valid()) return "No equipped stash bag found";

    Item carrier{};
    if (!vh::invoke<bool>(kGetItem, bag.inventory, &carrierGuid, &carrier, false)
        || !(carrier.guid == carrierGuid) || !(carrier.parent == characterGuid)
        || carrier.type != kCarriedBags || carrier.slot != kCarriedBagsSlot || carrier.expired) {
        return "Carried bag slot could not be verified";
    }
    if (carrier.children == 0) return "No equipped stash bag found";
    if (carrier.children != 1) return "Carry exactly one bag to use this addon";

    Item equipped{};
    if (!vh::invoke<bool>(kGetChild, bag.inventory, &carrierGuid, 0, &equipped)
        || !equipped.guid.valid() || !(equipped.parent == carrierGuid)
        || equipped.slot != kBagSlot || equipped.quantity != 1 || equipped.expired) {
        return "Equipped stash bag could not be verified";
    }
    return readContents(bag, equipped);
}

// The build's add-item request takes a parent GUID and slot. The engine builds and submits
// its own inventory transaction, including its usual item and destination checks.
struct AddRequestFields {
    uint32_t reason{0xE4DF46D5};  // default
    uint32_t reserved[6]{};
    uint32_t item;
    int32_t quantity{};
    Guid parent;
    uint32_t slot{kLootSlot};
    uint32_t flags{};
    uint32_t options{};
    uintptr_t additionalData{};
};
static_assert(offsetof(AddRequestFields, quantity) == 0x20);
static_assert(offsetof(AddRequestFields, parent) == 0x24);
static_assert(offsetof(AddRequestFields, additionalData) == 0x40);

enum class SubmitResult { Queued, Refused, Unavailable, Fault };

SubmitResult submitLoot(const Bag& bag, uint32_t item, int32_t quantity) {
    if (quantity < 1 || quantity > kMaxAddition) return SubmitResult::Refused;

    constexpr uintptr_t kManager = 0x0A922BD8;
    constexpr uintptr_t kNone = 0x0AB3CD80;
    constexpr uintptr_t kMutex = 0x0AAD44E0;
    constexpr uintptr_t kLock = 0x00004B40;
    constexpr uintptr_t kUnlock = 0x04D9DAB0;
    constexpr uintptr_t kFindInventory = 0x00B44D50;
    constexpr uintptr_t kConstruct = 0x05A76220;
    constexpr uintptr_t kFill = 0x03EA46A0;
    constexpr uintptr_t kValidateReason = 0x03EA4B70;
    constexpr uintptr_t kInitializeThread = 0x055DB994;
    constexpr uintptr_t kSubmit = 0x0583D700;
    constexpr uintptr_t kSubmitImpl = 0x01B111B0;
    constexpr uintptr_t kDestroy = 0x00BFE920;
    struct Signature { uintptr_t rva; uint8_t bytes[12]; };
    constexpr Signature signatures[] = {
        {kFindInventory, {0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x48,0x8D,0xB1,0x00,0x78}},
        {kConstruct, {0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC}},
        {kFill, {0x56,0x57,0x53,0x48,0x83,0xEC,0x50,0x8B,0x01,0x48,0x8D,0x5C}},
        {kValidateReason, {0x48,0x83,0xEC,0x28,0x89,0xCA,0xB1,0x01,0xE8,0xA3,0x13,0x01}},
        {kInitializeThread, {0x45,0x33,0xC0,0x33,0xC9,0x41,0x8D,0x50,0x02,0xE9,0x52,0x1B}},
        {kSubmit, {0xE9,0xAB,0x3A,0x2D,0xFC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}},
        {kSubmitImpl, {0x41,0x56,0x56,0x57,0x53,0x48,0x81,0xEC,0x18,0x02,0x00,0x00}},
        {kDestroy, {0x41,0x57,0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x48}},
        {kLock, {0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x28}},
        {kUnlock, {0x48,0x8B,0x01,0xFF,0x49,0x10,0x75,0x2A,0x49,0xB8,0x00,0x00}},
    };

    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    if (!base) return SubmitResult::Unavailable;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) {
            return SubmitResult::Unavailable;
        }
        const auto* image = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (image->Signature != IMAGE_NT_SIGNATURE || image->FileHeader.TimeDateStamp != kGameBuild
            || image->OptionalHeader.SizeOfImage != kImageSize) return SubmitResult::Unavailable;
        for (const auto& signature : signatures) {
            if (std::memcmp(reinterpret_cast<const void*>(base + signature.rva), signature.bytes,
                            sizeof(signature.bytes)) != 0) return SubmitResult::Unavailable;
        }

        auto* const mutex = reinterpret_cast<void*>(base + kMutex);
        reinterpret_cast<void(*)(void*)>(base + kLock)(mutex);
        __try {
            auto* const manager = *reinterpret_cast<void* const*>(base + kManager);
            if (!manager) return SubmitResult::Unavailable;
            auto* const inventory = reinterpret_cast<void*(*)(void*, int)>(base + kFindInventory)(manager, bag.inventory);
            if (!inventory) return SubmitResult::Unavailable;

            AddRequestFields fields{};
            fields.parent = bag.guid;
            fields.item = item;
            fields.quantity = quantity;
            if (!reinterpret_cast<bool(*)(uint32_t)>(base + kValidateReason)(fields.reason)) return SubmitResult::Refused;

            alignas(16) uint8_t request[0x200]{};
            reinterpret_cast<void(*)(void*)>(base + kConstruct)(request);
            __try {
                reinterpret_cast<void(*)(const AddRequestFields*, void*)>(base + kFill)(&fields, request);
                // The idempotent initializer uses the compatibility layer's title thread-local context.
                reinterpret_cast<void(*)()>(base + kInitializeThread)();
                const auto none = *reinterpret_cast<const uint32_t*>(base + kNone);
                uint32_t id = none;
                reinterpret_cast<void(*)(void*, uint32_t*, const void*, bool)>(base + kSubmit)(inventory, &id, request, false);
                return id == none ? SubmitResult::Refused : SubmitResult::Queued;
            } __finally {
                reinterpret_cast<void(*)(void*)>(base + kDestroy)(request);
            }
        } __finally {
            reinterpret_cast<void(*)(void*)>(base + kUnlock)(mutex);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return SubmitResult::Fault;
    }
}

void status(const char* message) {
    std::snprintf(g_status, sizeof g_status, "%s", message);
    g_api->log(g_api->context, KEROSENE_LOG_INFO, message);
    g_api->notify(g_api->context, message);
}

void inspect(void*) {
    Bag bag{};
    if (const char* error = readBag(bag)) {
        status(error);
    } else {
        char message[sizeof g_status];
        const auto total = bag.quantities[0] + bag.quantities[1] + bag.quantities[2];
        std::snprintf(message, sizeof message, "Equipped bag: %lld units of loot", static_cast<long long>(total));
        status(message);
    }
    g_pending = false;
}

// Return the verified increase, or -1 if the bag or an unrelated stack changed.
int64_t countAdded(const Bag& before, const Bag& after, size_t kind, int32_t requested) {
    if (after.inventory != before.inventory || !(after.guid == before.guid)) return -1;

    auto otherStacks = after.quantities;
    const auto added = otherStacks[kind] - before.quantities[kind];
    otherStacks[kind] = before.quantities[kind];
    if (added < 0 || added > requested || otherStacks != before.quantities) return -1;
    return added;
}

void verifyAddition(const Bag& before, size_t kind, int32_t requested) {
    int64_t confirmed = 0;
    for (int frame = 0; frame < 90; ++frame) {
        WAIT(0);
        Bag after{};
        const auto added = readBag(after) ? -1 : countAdded(before, after, kind, requested);
        if (added < confirmed) {
            confirmed = 0;
            break;
        }
        confirmed = added;
        if (confirmed == requested) break;
    }

    if (confirmed == 0) {
        g_writesStopped = true;
        status("Could not confirm the change. Adding loot is disabled until reload.");
        return;
    }

    char message[sizeof g_status];
    if (confirmed == requested) {
        std::snprintf(message, sizeof message, "Added %d %s of loot to your equipped bag", requested,
                      requested == 1 ? "unit" : "units");
    } else {
        std::snprintf(message, sizeof message, "Added %lld of the requested %d loot units to your equipped bag",
                      static_cast<long long>(confirmed), requested);
    }
    status(message);
}

void addLoot(void* user) {
    const int32_t quantity = static_cast<const AddOption*>(user)->quantity;
    Bag before{};
    if (const char* error = readBag(before)) {
        status(error);
        g_pending = false;
        return;
    }
    size_t kind = 0;
    while (kind < kLootItems.size() && before.quantities[kind] == 0) ++kind;
    if (kind == kLootItems.size()) {
        status("Collect loot in this bag first");
        g_pending = false;
        return;
    }

    const auto result = submitLoot(before, kLootItems[kind], quantity);
    if (result == SubmitResult::Queued) {
        verifyAddition(before, kind, quantity);
    } else if (result == SubmitResult::Fault) {
        g_writesStopped = true;
        status("The game reported an error. Adding loot is disabled until reload.");
    } else if (result == SubmitResult::Refused) {
        status("The game refused the loot addition");
    } else {
        status("Inventory transaction unavailable in this session");
    }
    g_pending = false;
}

void queue(const char* label, KeroJobFn job, void* user = nullptr) {
    if (g_pending) return;
    g_pending = true;
    if (g_api->post_job(g_api->context, label, job, user) != KEROSENE_OK) {
        status("Could not queue the inventory action");
        g_pending = false;
    }
}

void onInspect(void*) { queue("Inspect equipped stash bag", inspect); }

void onAdd(void* user) {
    if (g_writesStopped) {
        status("Adding loot is disabled until reload");
        return;
    }
    queue(static_cast<const AddOption*>(user)->label, addLoot, user);
}

void showStatus(void*, char* out, uint32_t capacity) { std::snprintf(out, capacity, "%s", g_status); }

}  // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out || out->size < sizeof *out) return KEROSENE_BAD_ARG;
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1;
    std::snprintf(out->id, sizeof out->id, "stash-bag");
    std::snprintf(out->name, sizeof out->name, "Stash Bag");
    std::snprintf(out->version, sizeof out->version, "0.2.0");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR || !KEROSENE_API_HAS(api, log)) {
        return KEROSENE_UNSUPPORTED_ABI;
    }
    g_api = api;
    g_pending = false;
    g_writesStopped = false;
    auto* const context = api->context;
    const KeroMenu page = api->menu_create(context, "Stash Bag");
    if (!page
        || !api->add_action(context, page, "Inspect Equipped Bag", "Read the contents of the bag your character carries.", onInspect, nullptr)
        || !api->add_info(context, page, "Status", "Result of the last action.", showStatus, nullptr)) return KEROSENE_ERROR;
    for (auto& option : g_addOptions) {
        const auto add = api->add_action(context, page, option.label,
                                         "Requests this many units for an existing loot stack in your equipped bag.",
                                         onAdd, &option);
        if (!add) return KEROSENE_ERROR;
        api->item_set_badge(context, add, KEROSENE_BADGE_EXP);
    }
    return KEROSENE_OK;
}

}  // extern "C"
