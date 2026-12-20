#include "safe_codes_keypad.h"
#include "safe_codes_keypad_rules.h"
#include "kerosene.h"

#include <array>
#include <atomic>
#include <cstring>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace safecodes::keypad {
#if defined(_MSC_VER) && defined(_M_X64)
namespace {
using Address = uintptr_t;

// Xbox 1.0.2.1. shared::6AE431 obtains the active interaction's key, then calls
// 39508A for the keypad payload. 7EB75C / 0D5F18 retain that payload, and 77E41D
// supplies it to the digit-by-digit validator 633026 on submit.
constexpr Address kObjectMetadata = 0x0446D080;
constexpr Address kNameMetadata = 0x0190FD20;
constexpr Address kCopyCombination = 0x04484920;
constexpr Address kReadKeypadEntity = 0x018E0000;
constexpr Address kNativeTrace = 0x03DE74E7;

struct CallPatch {
    Address site;
    Address original;
    Address bridgeTo;
    bool optional = false;
    bool available = true;
    uint64_t oldWord = 0;
    uint64_t newWord = 0;
    bool applied = false;
};

Address g_image = 0;
size_t g_tlsOffset = 0;
uint8_t* g_bridge = nullptr;
constexpr size_t kBridgePage = 4096;
constexpr unsigned kReveal = 1;
constexpr unsigned kOverride = 2;
std::atomic<unsigned> g_modes{0};
enum class Outcome : uint32_t { None, NoKey, Unavailable, DifferentLength, Applied };
std::atomic<uint64_t> g_outcome{0};
constexpr uint64_t kMissingLock = 1;
std::atomic<uint64_t> g_original{0};
std::atomic<uint64_t> g_input{0};
struct CapturedPin {
    uint64_t value = 0;
    uint64_t expires = 0;
    Entity entity{};
};
SRWLOCK g_captureLock = SRWLOCK_INIT;
CapturedPin g_capturedPin;
thread_local PendingKeypad g_pending;
thread_local Entity g_pendingEntity{};
uint64_t g_reported = 0;
uint64_t g_reportedInput = 0;
uint64_t g_inputReportUntil = 0;

template<class T> bool read(Address address, T& destination) {
    SIZE_T copied = 0;
    return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        &destination, sizeof destination, &copied) && copied == sizeof destination;
}

template<size_t N> bool matches(Address address, const std::array<uint8_t, N>& expected) {
    std::array<uint8_t, N> bytes{};
    return read(address, bytes) && bytes == expected;
}

bool readTraceLayout(Address image, size_t& offset) {
    constexpr std::array<uint8_t, 9> tls = {0x65,0x4C,0x8B,0x2C,0x25,0x58,0,0,0};
    constexpr std::array<uint8_t, 20> traceStore = {
        0x49,0x8B,0x45,0,0x48,0x63,0x88,0x30,0x0F,0,0,0x44,0x89,0xA4,0xC8,0x2C,0x0B,0,0,0x48,
    };
    const Address site = image + kNativeTrace;
    if (!matches(site + tls.size(), traceStore)) return false;
    if (matches(site, tls)) { offset = 0; return true; }

    std::array<uint8_t, 9> code{};
    if (!read(site, code) || code[0] != 0xE8 || code[5] != 0x0F || code[6] != 0x1F || code[7] != 0x40 || code[8])
        return false;
    int32_t relative = 0;
    std::memcpy(&relative, code.data() + 1, sizeof relative);
    const Address thunk = site + 5 + relative;
    // VODKA redirects the title's static TLS array entry through a short loader thunk.
    constexpr std::array<uint8_t, 3> lea = {0x4D,0x8D,0xAD};
    uint32_t delta = 0;
    uint8_t ret = 0;
    if (!matches(thunk, tls) || !matches(thunk + tls.size(), lea) ||
        !read(thunk + 12, delta) || !read(thunk + 16, ret) || ret != 0xC3 || delta > 4096 || delta % sizeof(Address))
        return false;
    offset = delta;
    return true;
}

uint32_t tracePc() {
    const Address slots = __readgsqword(0x58);
    Address trace = 0;
    int depth = 0;
    uint32_t pc = 0;
    if (read(slots + g_tlsOffset, trace) && read(trace + 0xF30, depth) && depth >= 0 && depth < 128)
        read(trace + 0xB2C + static_cast<unsigned>(depth) * 8, pc);
    return pc;
}

void rememberMetadata(uint32_t pc, uint8_t result, Address object, unsigned modes) {
    uint32_t kind = 0, lock = 0;
    if (result) {
        read(object + 0x14, kind);
        read(object + 0x18, lock);
    }
    g_pending.observe(pc, reinterpret_cast<uintptr_t>(GetCurrentFiber()), kind, lock);
    if (g_pending.key) return;
    if (modes & kOverride) g_outcome.store(static_cast<uint64_t>(Outcome::NoKey), std::memory_order_release);
    if (modes & kReveal) g_original.store(kMissingLock, std::memory_order_release);
}

uint8_t objectMetadata(const Entity* entity, const Address* object) {
    using Method = uint8_t (*)(const Entity*, const Address*);
    const unsigned modes = g_modes.load(std::memory_order_acquire);
    const uint32_t pc = modes ? tracePc() : 0;
    const auto result = reinterpret_cast<Method>(g_image + kObjectMetadata)(entity, object);
    if (pc == kObjectKeypadSetup) {
        g_pendingEntity = {};
        if (modes & kReveal) read(reinterpret_cast<Address>(entity), g_pendingEntity);
        Address managed = 0;
        read(reinterpret_cast<Address>(object), managed);
        rememberMetadata(kObjectKeypadSetup, result, managed, modes);
    }
    return result;
}

uint8_t namedMetadata(uint32_t name, uint32_t index, Address object) {
    using Method = uint8_t (*)(uint32_t, uint32_t, Address);
    const unsigned modes = g_modes.load(std::memory_order_acquire);
    const uint32_t pc = modes ? tracePc() : 0;
    const auto result = reinterpret_cast<Method>(g_image + kNameMetadata)(name, index, object);
    if (pc == kNamedKeypadSetup) {
        g_pendingEntity = {};
        rememberMetadata(kNamedKeypadSetup, result, object, modes);
    }
    return result;
}

uint8_t copyCombination(uint32_t lock, Address output) {
    using Method = uint8_t (*)(uint32_t, Address);
    const unsigned modes = g_modes.load(std::memory_order_acquire);
    const bool keypad = modes && g_pending.key &&
        g_pending.consume(tracePc(), reinterpret_cast<uintptr_t>(GetCurrentFiber()), lock);
    const auto result = reinterpret_cast<Method>(g_image + kCopyCombination)(lock, output);
    if (!keypad) return result;

    uint32_t count = 0;
    std::array<uint32_t, kMaxPinDigits> digits{};
    Outcome outcome = Outcome::Unavailable;
    uint32_t original = 0;
    if (result && read(output + 0x2C, count)) {
        if (count != 4) outcome = Outcome::DifferentLength;
        if (read(output + 0x0C, digits)) {
            if (modes & kReveal) original = encodePin(digits.data(), count);
            // Capture the original before changing the current keypad's copy.
            if ((modes & kOverride) && setPin(digits.data(), count)) {
                std::memcpy(reinterpret_cast<void*>(output + 0x0C), digits.data(), 4 * sizeof(uint32_t));
                outcome = Outcome::Applied;
            }
        }
    }
    const uint64_t lockBits = static_cast<uint64_t>(lock) << 32;
    if (modes & kReveal) {
        const uint64_t captured = lockBits | original;
        const uint64_t expires = GetTickCount64() + 60000;
        AcquireSRWLockExclusive(&g_captureLock);
        g_capturedPin = {captured, expires, g_pendingEntity};
        ReleaseSRWLockExclusive(&g_captureLock);
        g_original.store(captured, std::memory_order_release);
    }
    if (modes & kOverride) g_outcome.store(lockBits | static_cast<uint32_t>(outcome), std::memory_order_release);
    return result;
}

uint8_t keypadInput(const Entity* entity, uint32_t flags) {
    using Method = uint8_t (*)(const Entity*, uint32_t);
    // The keypad's input delegate reaches this native after processing a key, even if the native returns false.
    if ((g_modes.load(std::memory_order_acquire) & kReveal) && tracePc() == kKeypadInput) {
        Entity keypad{};
        read(reinterpret_cast<Address>(entity), keypad);
        AcquireSRWLockShared(&g_captureLock);
        const auto capture = g_capturedPin;
        ReleaseSRWLockShared(&g_captureLock);
        const bool matchesKeypad = keypad.valid() && (!capture.entity.valid() || keypad == capture.entity);
        const auto captured = matchesKeypad && GetTickCount64() <= capture.expires ? capture.value : 0;
        g_input.store(static_cast<uint32_t>(captured) ? captured : kMissingLock, std::memory_order_release);
    }
    return reinterpret_cast<Method>(g_image + kReadKeypadEntity)(entity, flags);
}

CallPatch g_sites[] = {
    {0x04468F5A, kObjectMetadata, reinterpret_cast<Address>(&objectMetadata)},
    {0x04468FBA, kNameMetadata, reinterpret_cast<Address>(&namedMetadata)},
    {0x0445E2B7, kCopyCombination, reinterpret_cast<Address>(&copyCombination)},
    {0x03C0D521, kReadKeypadEntity, reinterpret_cast<Address>(&keypadInput), true},
};
CallPatch& g_inputPatch = g_sites[std::size(g_sites) - 1];

uint8_t* allocateBridge(Address image) {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const Address granularity = info.dwAllocationGranularity;
    // Start just beyond the verified image. Every call site must be within rel32 range.
    const Address start = (image + 0x0B06D000 + granularity - 1) & ~(granularity - 1);
    const Address limit = image + 0x7FFF0000;
    for (Address at = start; at < limit;) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<void*>(at), &region, sizeof region)) break;
        if (region.State == MEM_FREE) {
            if (auto* page = VirtualAlloc(reinterpret_cast<void*>(at), 2 * kBridgePage,
                                         MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                return static_cast<uint8_t*>(page);
        }
        const Address end = reinterpret_cast<Address>(region.BaseAddress) + region.RegionSize;
        if (end <= at) break;
        at = (end + granularity - 1) & ~(granularity - 1);
    }
    return nullptr;
}

bool exchangeWord(CallPatch& patch, bool install) {
    const Address at = (g_image + patch.site + 1) & ~Address{7};
    auto* location = reinterpret_cast<volatile LONG64*>(at);
    const uint64_t from = install ? patch.oldWord : patch.newWord;
    const uint64_t to = install ? patch.newWord : patch.oldWord;
    DWORD protection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), sizeof(uint64_t), PAGE_EXECUTE_READWRITE, &protection)) return false;
    const auto previous = static_cast<uint64_t>(InterlockedCompareExchange64(location, to, from));
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(at), sizeof(uint64_t), protection, &ignored);
    if (previous != from) return false;
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), sizeof(uint64_t));
    patch.applied = install;
    return true;
}

void setBridgeTargets(bool enabled) {
    if (!g_bridge) return;
    auto* targets = reinterpret_cast<volatile LONG64*>(g_bridge + kBridgePage);
    for (size_t i = 0; i < std::size(g_sites); ++i) {
        InterlockedExchange64(targets + i, enabled ? g_sites[i].bridgeTo : g_image + g_sites[i].original);
    }
}

void uninstall() {
    setBridgeTargets(false);
    for (auto& patch : g_sites) {
        if (patch.applied) exchangeWord(patch, false);
    }
}

bool prepare(Address image) {
    if (g_bridge) return g_image == image;
    if (!readTraceLayout(image, g_tlsOffset) ||
        !matches(image + kCopyCombination, std::array<uint8_t, 9>{0x56,0x48,0x83,0xEC,0x20,0x48,0x89,0xD6,0xE8}))
        return false;

    for (auto& patch : g_sites) {
        const Address site = image + patch.site;
        const Address at = (site + 1) & ~Address{7};
        uint8_t opcode = 0;
        int32_t displacement = 0;
        patch.available = read(site, opcode) && opcode == 0xE8 && read(site + 1, displacement) &&
            site + 5 + displacement == image + patch.original && site + 5 <= at + sizeof(uint64_t) &&
            read(at, patch.oldWord);
        if (!patch.available && !patch.optional) return false;
    }
    g_inputPatch.available = g_inputPatch.available && matches(image + kReadKeypadEntity,
        std::array<uint8_t, 12>{0x56,0x48,0x83,0xEC,0x30,0x48,0x8B,0x01,0x48,0x8B,0x49,0x08});

    auto* page = allocateBridge(image);
    if (!page) return false;
    for (size_t i = 0; i < std::size(g_sites); ++i) {
        auto& patch = g_sites[i];
        if (!patch.available) continue;
        auto* bridge = page + 16 * i;
        constexpr uint8_t jump[] = {0xFF,0x25};
        auto* target = page + kBridgePage + sizeof(Address) * i;
        const auto indirect = static_cast<int32_t>(target - (bridge + 6));
        std::memcpy(bridge, jump, sizeof jump);
        std::memcpy(bridge + sizeof jump, &indirect, sizeof indirect);
        const Address original = image + patch.original;
        std::memcpy(target, &original, sizeof original);
        const Address site = image + patch.site;
        const auto delta = static_cast<int64_t>(reinterpret_cast<Address>(bridge)) - static_cast<int64_t>(site + 5);
        if (delta < INT32_MIN || delta > INT32_MAX) { VirtualFree(page, 0, MEM_RELEASE); return false; }
        const auto relative = static_cast<int32_t>(delta);
        patch.newWord = patch.oldWord;
        std::memcpy(reinterpret_cast<uint8_t*>(&patch.newWord) + ((site + 1) & 7), &relative, sizeof relative);
    }
    DWORD ignored = 0;
    if (!VirtualProtect(page, kBridgePage, PAGE_EXECUTE_READ, &ignored)) { VirtualFree(page, 0, MEM_RELEASE); return false; }
    FlushInstructionCache(GetCurrentProcess(), page, kBridgePage);
    g_bridge = page;
    g_image = image;
    return true;
}
}
#endif

bool configure(bool reveal, bool overridePin) {
#if defined(_MSC_VER) && defined(_M_X64)
    const unsigned modes = (reveal ? kReveal : 0) | (overridePin ? kOverride : 0);
    const unsigned previous = g_modes.load(std::memory_order_acquire);
    if (modes == previous) return true;
    if ((modes ^ previous) & kReveal) {
        g_original.store(0, std::memory_order_relaxed);
        g_input.store(0, std::memory_order_relaxed);
        g_reportedInput = g_inputReportUntil = 0;
        AcquireSRWLockExclusive(&g_captureLock);
        g_capturedPin = {};
        ReleaseSRWLockExclusive(&g_captureLock);
    }
    if ((modes ^ previous) & kOverride) {
        g_outcome.store(0, std::memory_order_relaxed);
        g_reported = 0;
    }
    if (!modes) {
        g_modes.store(0, std::memory_order_release);
        g_pending = {};
        uninstall();
        return true;
    }
    if (!previous) {
        const auto image = reinterpret_cast<Address>(getGameBase());
        if (!image || getGameVersion() != KEROSENE_GAME_BUILD || !prepare(image)) return false;
        for (auto& patch : g_sites) {
            if (patch.available && !patch.applied && !exchangeWord(patch, true) && !patch.optional) {
                uninstall();
                return false;
            }
        }
        setBridgeTargets(true);
    }
    if ((modes & kReveal) && !(previous & kReveal) && !g_inputPatch.applied)
        util::log("Safe Codes: keypad input signal unavailable, nearby display only");
    g_modes.store(modes, std::memory_order_release);
    return true;
#else
    return !reveal && !overridePin;
#endif
}

Readout poll(std::string& original, std::string& inputCode) {
#if defined(_MSC_VER) && defined(_M_X64)
    const uint64_t event = g_outcome.load(std::memory_order_acquire);
    const unsigned modes = g_modes.load(std::memory_order_acquire);
    if ((modes & kOverride) && g_reported != event) {
        g_reported = event;
        const uint32_t lock = static_cast<uint32_t>(event >> 32);
        switch (static_cast<Outcome>(static_cast<uint32_t>(event))) {
        case Outcome::Applied: util::log("SafeCodes1111: keypad expects 1111, lock %08X", lock); break;
        case Outcome::DifferentLength: util::log("SafeCodes1111: keypad length outside four digits, lock %08X", lock); break;
        case Outcome::Unavailable: util::log("SafeCodes1111: keypad payload unavailable, lock %08X", lock); break;
        case Outcome::NoKey: util::log("SafeCodes1111: keypad interaction has no readable lock identifier"); break;
        case Outcome::None: break;
        }
    }
    if (!(modes & kReveal)) return {};
    const uint64_t captured = g_original.exchange(0, std::memory_order_acquire);
    if (captured) {
        original = captured == kMissingLock ? std::string{} : decodePin(static_cast<uint32_t>(captured));
        const uint32_t lock = static_cast<uint32_t>(captured >> 32);
        if (captured == kMissingLock) util::log("Safe Codes: keypad has no readable lock identifier");
        else if (original.empty()) util::log("Safe Codes: original keypad code unavailable, lock %08X", lock);
        else util::log("Safe Codes: original keypad code %s, lock %08X", original.c_str(), lock);
    }
    const uint64_t pressed = g_input.exchange(0, std::memory_order_acquire);
    if (pressed) {
        inputCode = pressed == kMissingLock ? std::string{} : decodePin(static_cast<uint32_t>(pressed));
        const uint64_t now = GetTickCount64();
        if (pressed != g_reportedInput || now >= g_inputReportUntil) {
            if (inputCode.empty()) util::log("Safe Codes: keypad input detected without a matching original code");
            else util::log("Safe Codes: keypad input matched original code %s, lock %08X", inputCode.c_str(), uint32_t(pressed >> 32));
        }
        g_reportedInput = pressed;
        g_inputReportUntil = now + 10000;
    }
    return {captured != 0, pressed != 0};
#else
    (void)original;
    (void)inputCode;
    return {};
#endif
}

void shutdown() {
#if defined(_MSC_VER) && defined(_M_X64)
    g_modes.store(0, std::memory_order_release);
    uninstall();
#endif
}

}  // namespace safecodes::keypad
