#include "kerosene_addon.h"
#include "nativecaller.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t kBuild = 0x6AF783D4;
constexpr uint32_t kImageSize = 0x0B06D000;
constexpr uint32_t kShared = 0x08D17348;
constexpr uint32_t kSharedCodeSize = 0x9D2547;
constexpr uintptr_t kThreadList = 0x09DF7858;
constexpr uintptr_t kThreadCount = 0x09DF7860;
constexpr uintptr_t kScriptMutex = 0x0AAD44E0;
constexpr uintptr_t kLock = 0x4B40;
constexpr uintptr_t kUnlock = 0x04D9DAB0;
constexpr uintptr_t kThreadIterator = 0x01CD35B0;

struct Limits {
    uint32_t capacity;
    uint32_t fullThreshold;
    uint32_t partnerThreshold;

    bool operator==(const Limits& other) const {
        return capacity == other.capacity && fullThreshold == other.fullThreshold
            && partnerThreshold == other.partnerThreshold;
    }
};

constexpr Limits kOriginal{100'000, 98'800, 87'500};
// Capacity and aggregate load are used in signed 32-bit script operations.
// Retain headroom for intermediate arithmetic even in the unlimited mode.
constexpr uint32_t kUnlimitedCapacity = 32'000'000;

constexpr Limits limitsForCapacity(uint32_t capacity) {
    const uint32_t extra = capacity - kOriginal.capacity;
    return {capacity, kOriginal.fullThreshold + extra, kOriginal.partnerThreshold + extra};
}

bool managedLimits(const Limits& limits) {
    return limits == kOriginal || limits == limitsForCapacity(kUnlimitedCapacity);
}

struct Import {
    uintptr_t program;
    uint32_t hash;
    uint32_t staticOffset;
    uint32_t firstType;
    uint32_t lastType;
};
static_assert(sizeof(Import) == 0x18);

const KeroseneApiV1* g_api = nullptr;
KeroItem g_unlimitedOption = 0;
KeroItem g_statusItem = 0;
bool g_unlimited = false;
bool g_restorePending = false;
ULONGLONG g_nextCheck = 0;
const char* g_status = "";
uint32_t g_reportedCapacity = 0;
int g_patchedScripts = 0;

bool readBytes(uintptr_t address, void* output, size_t size) {
    if (address < 0x10000 || address + size < address) return false;
    SIZE_T bytesRead = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), output, size, &bytesRead)
        && bytesRead == size;
}

template <typename T>
T read(uintptr_t address) {
    T value{};
    readBytes(address, &value, sizeof value);
    return value;
}

template <size_t N>
bool matches(uintptr_t address, const std::array<uint8_t, N>& expected) {
    return read<std::array<uint8_t, N>>(address) == expected;
}

uintptr_t verifiedImage() {
    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    const auto dos = read<IMAGE_DOS_HEADER>(base);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x1000) return 0;
    const auto pe = read<IMAGE_NT_HEADERS64>(base + static_cast<uintptr_t>(dos.e_lfanew));
    if (pe.Signature != IMAGE_NT_SIGNATURE || pe.FileHeader.TimeDateStamp != kBuild
        || pe.OptionalHeader.SizeOfImage != kImageSize) return 0;

    constexpr std::array<uint8_t, 27> iteratorBytes{
        0x8B, 0x0D, 0x6A, 0xFF, 0xEE, 0x05, 0x0F, 0xB7, 0x15, 0xA3, 0x42, 0x12, 0x08,
        0x31, 0xC0, 0x39, 0xD1, 0x7D, 0x5A, 0x48, 0x8B, 0x15, 0x8E, 0x42, 0x12, 0x08, 0x89};
    constexpr std::array<uint8_t, 12> lockBytes{
        0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28};
    constexpr std::array<uint8_t, 12> unlockBytes{
        0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00};
    if (!matches(base + kThreadIterator, iteratorBytes)
        || !matches(base + kLock, lockBytes) || !matches(base + kUnlock, unlockBytes)) return 0;
    return base;
}

bool sharedProgram(uintptr_t program) {
    constexpr std::array<uint8_t, 39> initBytes{
        0xF6, 0xC2, 0xA5, 0x4A, 0xC2, 0xB6, 0xC0, 0x6A, 0x85, 0xEC, 0x4C, 0xB6, 0xC1,
        0xF6, 0xC2, 0x35, 0x71, 0xC2, 0xB6, 0xC0, 0x6A, 0x85, 0x98, 0x4C, 0xB6, 0xC1,
        0xF6, 0xC2, 0xF9, 0x1D, 0xC2, 0xB6, 0xC0, 0x6A, 0x85, 0x34, 0x4C, 0xB6, 0xC1};
    return read<uint32_t>(program + 0x10) == kShared
        && read<uint32_t>(program + 0xF8) == kSharedCodeSize
        && matches(read<uintptr_t>(program + 0xE8) + 0x9CF372, initBytes);
}

uintptr_t threadLimits(uintptr_t thread) {
    if (!thread || !read<uint32_t>(thread + 0x348)) return 0;
    const auto program = read<uintptr_t>(thread + 0x278);
    if (!program || program != read<uintptr_t>(thread + 0x270)
        || read<uint32_t>(program + 0x18) != 0x6F
        || read<uint32_t>(program + 0x1C) != 0xEADBCE67) return 0;
    const auto staticBlock = read<uintptr_t>(thread + 0x2C0);
    const auto staticSize = read<uint32_t>(program + 0x118);
    const auto count = read<uint32_t>(program + 0x144);
    const auto imports = read<uintptr_t>(program + 0x148);
    constexpr uint32_t bagOffset = 0xF18;
    if (!staticBlock || !imports || count == 0 || count > 64 || staticSize < bagOffset + sizeof(Limits)) return 0;

    std::array<Import, 64> entries{};
    if (!readBytes(imports, entries.data(), count * sizeof(Import))) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& entry = entries[i];
        const bool self = i == 0 && read<uint32_t>(program + 0x10) == kShared;
        if (!self && entry.hash != kShared) continue;
        const auto owner = self ? program : entry.program;
        if (entry.staticOffset > staticSize - bagOffset - sizeof(Limits) || !sharedProgram(owner)) continue;
        return staticBlock + entry.staticOffset + bagOffset;
    }
    return 0;
}

bool setLimits(uintptr_t address, const Limits& before, const Limits& after) {
    MEMORY_BASIC_INFORMATION memory{};
    if (address % alignof(Limits) != 0) return false;
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof memory)
        || memory.State != MEM_COMMIT || memory.Protect != PAGE_READWRITE
        || address + sizeof(Limits) > reinterpret_cast<uintptr_t>(memory.BaseAddress) + memory.RegionSize) return false;
    __try {
        auto* const limits = reinterpret_cast<Limits*>(address);
        if (!(*limits == before)) return false;
        *limits = after;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int updateScripts(uintptr_t base, const Limits& desired) {
    const auto mutex = reinterpret_cast<void*>(base + kScriptMutex);
    const auto lock = reinterpret_cast<void(*)(void*)>(base + kLock);
    const auto unlock = reinterpret_cast<void(*)(void*)>(base + kUnlock);
    int active = 0;
    bool incomplete = false;
    lock(mutex);
    __try {
        const auto threads = read<uintptr_t>(base + kThreadList);
        const auto count = read<uint16_t>(base + kThreadCount);
        if (!threads || count > 1024) return -1;

        for (uint16_t i = 0; i < count; ++i) {
            const auto thread = read<uintptr_t>(threads + i * sizeof(uintptr_t));
            const auto address = threadLimits(thread);
            if (!address) continue;
            const auto before = read<Limits>(address);
            if (!managedLimits(before)) continue;
            if (before == desired || setLimits(address, before, desired)) {
                ++active;
            } else {
                incomplete = true;
            }
        }
    } __finally {
        unlock(mutex);
    }
    return incomplete ? -1 : active;
}

void writeStatus(const char* message, uint32_t capacity, int count) {
    if (std::strcmp(g_status, message) == 0 && g_patchedScripts == count && g_reportedCapacity == capacity) return;
    if (std::strcmp(g_status, message) != 0) {
        g_status = message;
        g_api->item_set_description(g_api->context, g_statusItem, message);
    }
    g_patchedScripts = count;
    g_reportedCapacity = capacity;
    char log[160];
    std::snprintf(log, sizeof log, "%s (capacity=%u, scripts=%d)", message, capacity, count);
    g_api->log(g_api->context, KEROSENE_LOG_INFO, log);
}

Limits selectedLimits() {
    return g_unlimited ? limitsForCapacity(kUnlimitedCapacity) : kOriginal;
}

void apply() {
    const auto desired = selectedLimits();
    const auto base = verifiedImage();
    if (!base) {
        writeStatus("Unsupported game build", desired.capacity, 0);
        return;
    }
    const int count = updateScripts(base, desired);
    if (count < 0) {
        writeStatus("Bag scripts are temporarily unavailable", desired.capacity, 0);
        return;
    }
    if (desired == kOriginal) {
        g_restorePending = false;
        writeStatus("Standard bag capacity is active", desired.capacity, 0);
        return;
    }
    if (count == 0) {
        writeStatus("Waiting for gameplay scripts", desired.capacity, 0);
        return;
    }
    writeStatus("Unlimited bag is active", desired.capacity, count);
}

void onTick(void*, double) {
    if (!g_unlimited && !g_restorePending) return;
    const auto now = GetTickCount64();
    if (now < g_nextCheck) return;
    g_nextCheck = now + 250;
    apply();
}

void onUnlimited(void*, int32_t value) {
    g_unlimited = value != 0;
    g_restorePending = !g_unlimited;
    apply();
}

void effectsOff(void*, const KeroEventV1*) {
    if (!g_unlimited) return;
    onUnlimited(nullptr, 0);
    g_api->item_set_toggle(g_api->context, g_unlimitedOption, 0);
}

void showStatus(void*, char* out, uint32_t size) {
    std::snprintf(out, size, "%d", g_patchedScripts);
}

} // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out || out->size < sizeof *out) return KEROSENE_BAD_ARG;
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1;
    out->flags = 0;
    std::snprintf(out->id, sizeof out->id, "one-loot-bag");
    std::snprintf(out->name, sizeof out->name, "One Loot Bag");
    std::snprintf(out->version, sizeof out->version, "0.3.1");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR || !KEROSENE_API_HAS(api, item_set_description)) {
        return KEROSENE_UNSUPPORTED_ABI;
    }
    g_api = api;
    g_unlimited = false;
    g_restorePending = true;
    g_nextCheck = 0;
    g_status = "";
    g_patchedScripts = 0;
    g_reportedCapacity = 0;
    const auto context = api->context;
    const auto page = api->menu_create(context, "One Loot Bag");
    if (!page) return KEROSENE_ERROR;
    g_unlimitedOption = api->add_toggle(context, page, "Unlimited Bag",
                                       "Use a much higher capacity for normal pickup. A technical limit protects the game counters.",
                                       0, onUnlimited, nullptr);
    g_statusItem = api->add_info(context, page, "Patched Bag Scripts", "Waiting for gameplay scripts", showStatus, nullptr);
    if (!g_unlimitedOption || !g_statusItem
        || !api->subscribe(context, KEROSENE_EVENT_EFFECTS_OFF, effectsOff, nullptr)) return KEROSENE_ERROR;
    return api->register_tick(context, onTick, nullptr);
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown() {
    if (g_unlimited || g_restorePending) {
        const auto base = verifiedImage();
        if (base) updateScripts(base, kOriginal);
    }
    g_api = nullptr;
}

} // extern "C"
