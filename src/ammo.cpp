// Kerosene - Remove All Ammo and Refill All Ammo through the game's own ammo records (Weapons > Ammo).
//
// On 1.0.2.1 the ammo natives can't be trusted: _REMOVE_ALL_PED_AMMO and SET_PED_AMMO_BY_TYPE 0 did nothing, and
// SET_AMMO_IN_CLIP faulted and crashed the game (upstream issue #115); once a weapon's record was emptied,
// SET_PED_AMMO_BY_TYPE didn't fill it again either (by-type stayed 0 after setting 100). The research
// (research/ammo/NOTES.md, 2026-12-12, Vodka, a Girardi ES9 and a Duke 556) found where the game keeps each weapon's ammo:
//
//   ammo record   rec-0xC magazine size, rec-4 rounds in the magazine, rec+0 the TOTAL (magazine + spare: the HUD shows
//                 magazine / total - magazine). Total = magazine gave "25 / 0", both 0 gave "0 / 0".
//   weapon pool   objects of one class (vtable image+0x65FB960), 0x11D0 apart in one block of mapped memory. In each one O:
//                 O+0xE90 the weapon's hash, O+0x119A a 16-bit copy of the total, O+0x11A8 a pointer to the ammo
//                 record - 0x10, O+0x11C8 the owner (a component of the character's weapon object); owner-0x70 is that
//                 character's entity: for your own weapons the value of image+0xAB56E38 (the local player's entity, as
//                 wallet.cpp uses it).
//
// The pool has no fixed address, so the first use searches writable memory, private and mapped (a search of private
// memory alone missed it), for the vtable (in place, 16-byte steps, about 4 ms of each frame on the worker fiber) and
// keeps the pool's objects; later uses check them and only search again when they're gone (a new session, a load). Only
// objects whose owner belongs to the player are touched; every value is checked before it's written, and each write is a
// compare-and-swap of the value read (under SEH). Game build 1.0.2.1 only.
//
// Throwables (grenades, molotovs, sticky bombs) have no ammo record here and are left alone: at 0 the game takes the item
// away, so emptying them would remove them rather than leave an empty weapon.
#include "kerosene.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

namespace ammo {
namespace {
constexpr uint64_t kPoolVtRva = 0x065FB960;  // the weapon pool's class
constexpr uint64_t kPlayerRva = 0x0AB56E38;  // the local player's entity (wallet.cpp kInfoRva)
constexpr uint64_t kImageSize = 0x0B06D000;
constexpr uint64_t kStride = 0x11D0;          // pool object to pool object
constexpr uint64_t kHashOff = 0xE90, kCountOff = 0x1198, kRecPtrOff = 0x11A8, kOwnerOff = 0x11C8;  // in a pool object
constexpr uint64_t kOwnerEntityOff = 0x70, kRecFromPtr = 0x10;
constexpr int kMaxMisses = 64;                // slots without the vtable in a row before the walk stops
#if defined(_WIN32) && defined(_MSC_VER)
constexpr uintptr_t kScanFrom = 0x10000, kScanTo = 0x10000000000ull;  // the pool was at ~10 GB; heaps beyond 1 TB are skipped
#else
constexpr uintptr_t kScanFrom = 0x10000, kScanTo = ~uintptr_t(0);
#endif
constexpr size_t kChunk = 0x10000;
constexpr double kBudget = 0.004;

// ---- memory access: guarded in the game (no C++ objects in these functions: SEH rules), plain in the simulator ------
#if defined(_WIN32) && defined(_MSC_VER)
bool peek(uintptr_t src, void* dst, size_t n) {
    __try {
        memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool swap32(uintptr_t at, uint32_t want, uint32_t put) {
    __try {
        return uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), LONG(put), LONG(want))) == want;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The first 16-byte-aligned qword equal to v in [p, p + len): its offset, -1 none, -2 the memory faulted.
int64_t scanChunk(uintptr_t p, size_t len, uint64_t v) {
    __try {
        const uint64_t* d = reinterpret_cast<const uint64_t*>(p);
        for (size_t i = 0; i < len / 8; i += 2)
            if (d[i] == v) return int64_t(i * 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
    return -1;
}
bool region(uintptr_t at, uintptr_t* end, bool* search) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi)) return false;
    *end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
    *search = mi.State == MEM_COMMIT && mi.Type != MEM_IMAGE && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
              !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
    return *end > at;
}
#else
bool peek(uintptr_t, void*, size_t) { return false; }  // simulator: no game memory
bool swap32(uintptr_t, uint32_t, uint32_t) { return false; }
int64_t scanChunk(uintptr_t, size_t, uint64_t) { return -1; }
bool region(uintptr_t, uintptr_t*, bool*) { return false; }
#endif

template <class T> bool read(uintptr_t at, T* out) { return at >= kScanFrom && peek(at, out, sizeof(T)); }

uintptr_t g_base = 0;
std::vector<uintptr_t> g_slots;  // the pool's slots (their vtable addresses), kept between uses
bool g_busy = false;

bool supported(bool loud) {
    if (getGameVersion() != KEROSENE_GAME_BUILD) {
        if (loud) util::notify("Remove All Ammo: needs game build 1.0.2.1");
        return false;
    }
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(getGameBase());
    uint64_t first = 0;  // the class's first function must be in the game image
    if (!g_base || !read(g_base + kPoolVtRva, &first) || first < g_base || first >= g_base + kImageSize) {
        if (loud) util::notify("Remove All Ammo: the game's weapon data can't be read");
        g_base = 0;
        return false;
    }
    return true;
}

// A pool object of any class: its first qword points into the game image. The pool mixes classes (0x65FB960 for the
// Girardi ES9, 0x6650250 for the Duke 556 and the two objects before it, 2026-12-12); the owner and record checks decide.
bool isSlot(uintptr_t v) {
    uint64_t q = 0;
    return read(v, &q) && q >= g_base && q < g_base + kImageSize;
}
bool isAnchor(uintptr_t v) {  // the class the search looks for
    uint64_t q = 0;
    return read(v, &q) && q == g_base + kPoolVtRva;
}
uintptr_t g_anchor = 0;  // the object the search found: the pool is still there while it still has that class

// From one slot, every slot of the pool: forward and back by the stride, until kMaxMisses in a row aren't slots
// (unreadable ones included).
void walk(uintptr_t v) {
    g_slots.clear();
    for (int dir : {-1, 1}) {
        int misses = 0;
        for (uintptr_t s = dir < 0 ? v - kStride : v; misses < kMaxMisses && s > kScanFrom; s += dir * int64_t(kStride)) {
            // An unreadable slot is a miss, not the end: the pool's block can have pages not in use between slots in use
            // (the first walk stopped after 22 slots; slots further on had been seen in use, 2026-12-12).
            if (isSlot(s)) { g_slots.push_back(s); misses = 0; }
            else ++misses;
        }
    }
    std::sort(g_slots.begin(), g_slots.end());
}

// The pool: the known slots if they're still slots, otherwise a search (worker fiber, about kBudget of each frame).
bool findPool() {
    if (!g_slots.empty() && isAnchor(g_anchor)) return true;
    g_slots.clear();
    const uint64_t vt = g_base + kPoolVtRva;
    const double t0 = util::now();
    double slice = t0;
    size_t searched = 0;
    uintptr_t at = kScanFrom, end = 0;
    bool search = false;
    while (at < kScanTo && region(at, &end, &search)) {
        for (uintptr_t p = search ? at : end; p < end && p < kScanTo; p += kChunk) {
            const size_t len = size_t(std::min<uintptr_t>(kChunk, end - p));
            const int64_t off = scanChunk(p, len, vt);
            searched += len;
            if (off >= 0) {
                g_anchor = p + uintptr_t(off);
                walk(g_anchor);
                util::log("ammo: weapon pool at %p: %zu slot(s), searched %zu MB in %.1f s", reinterpret_cast<void*>(p + uintptr_t(off)),
                          g_slots.size(), searched >> 20, util::now() - t0);
                return !g_slots.empty();
            }
            if (util::now() - slice >= kBudget) {
                WAIT(0);
                slice = util::now();
            }
        }
        at = end;
    }
    util::log("ammo: no weapon pool (searched %zu MB in %.1f s)", searched >> 20, util::now() - t0);
    return false;
}

// The player's weapon in pool object o: its record (the total's address), weapon hash, and magazine size / magazine /
// total; false if o isn't the player's or the record doesn't look like ammo.
struct Mine {
    uintptr_t rec = 0;
    uint32_t hash = 0, size = 0, mag = 0, total = 0;
};
bool mine(uintptr_t o, uint64_t player, Mine* m) {
    uint64_t owner = 0, recPtr = 0, entity = 0;
    if (!isSlot(o) || !read(o + kOwnerOff, &owner) || !owner || !read(owner - kOwnerEntityOff, &entity) || entity != player)
        return false;
    if (!read(o + kRecPtrOff, &recPtr) || !recPtr || !read(o + kHashOff, &m->hash)) return false;
    m->rec = uintptr_t(recPtr) + kRecFromPtr;
    uint32_t r[4] = {};  // magazine size, 0, magazine, total
    if (!peek(m->rec - 0xC, r, sizeof r)) return false;
    m->size = r[0], m->mag = r[2], m->total = r[3];
    if (m->size > 10000 || m->mag > m->size || m->total > 1000000 || m->total < m->mag) {
        util::log("ammo: object %p (weapon %08X): record %p doesn't look like ammo (size %u, magazine %u, total %u): left alone",
                  reinterpret_cast<void*>(o), m->hash, reinterpret_cast<void*>(m->rec), m->size, m->mag, m->total);
        return false;
    }
    return true;
}

// The 16-bit copy of the total in the object's high half of kCountOff (it followed the total: 97, 295, 100, 300).
void setCount(uintptr_t o, uint32_t total) {
    uint32_t d = 0;
    if (read(o + kCountOff, &d) && (d >> 16) != (total & 0xFFFF)) swap32(o + kCountOff, d, (d & 0xFFFF) | (total << 16));
}

// Writes magazine / total into the player's weapons; to(m, &mag, &total) picks the new values (false: leave it).
template <class F> int writeAll(int* found, F to) {
    *found = 0;
    uint64_t player = 0;
    if (!read(g_base + kPlayerRva, &player) || !player) return 0;
    int changed = 0;
    for (uintptr_t o : g_slots) {
        Mine m;
        if (!mine(o, player, &m)) continue;
        ++*found;
        uint32_t mag = 0, total = 0;
        if (!to(m, &mag, &total) || (mag == m.mag && total == m.total)) continue;
        // The total first when it goes down (never below the magazine meanwhile), the magazine first when it goes up.
        bool a, b;
        if (total < m.total) { a = swap32(m.rec, m.total, total); b = swap32(m.rec - 4, m.mag, mag); }
        else { b = swap32(m.rec - 4, m.mag, mag); a = swap32(m.rec, m.total, total); }
        if (a) setCount(o, total);
        util::log("ammo: weapon %08X: %u / %u -> %u / %u %s", m.hash, m.mag, m.total, mag, total, a && b ? "ok" : "(changed meanwhile)");
        if (a || b) ++changed;
    }
    return changed;
}

bool start(const char* label, std::function<void()> fn) {
    if (g_busy) { util::notify("Remove All Ammo: still looking for your weapons, a moment"); return false; }
    g_busy = true;
    if (!jobs::post(label, [fn] {
            fn();
            g_busy = false;
        })) {
        g_busy = false;
        return false;
    }
    return true;
}
}  // namespace

void removeAll() {
    if (!supported(true)) return;
    start("Removing all ammo", [] {
        int found = 0, n = 0;
        if (findPool()) n = writeAll(&found, [](const Mine&, uint32_t* mag, uint32_t* total) { *mag = *total = 0; return true; });
        util::log("ammo: %d of your %d weapon(s) emptied (%zu pool object(s))", n, found, g_slots.size());
        if (g_slots.empty()) util::notify("Remove All Ammo: your weapons weren't found");
        else if (n == 1) util::notify("Ammo removed from 1 weapon");
        else if (n) util::notify("Ammo removed from %d weapons", n);
        else util::notify("No ammo to remove");
    });
}

void refillAll() {
    if (!supported(false)) { util::notify("Ammo refilled"); return; }  // the natives alone (weapons.cpp) on other builds
    start("Refilling ammo", [] {
        int found = 0, n = 0;
        const Ped p = game::me();
        if (findPool())
            n = writeAll(&found, [&p](const Mine& m, uint32_t* mag, uint32_t* total) {
                int mx = 0;
                vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ull, p, &mx, m.hash);  // GET_MAX_AMMO(ped, int*, weapon)
                if (mx <= 0 || mx > 100000) return false;
                *total = std::max<uint32_t>(uint32_t(mx), m.total);  // never less than now (a mod or pickup may have raised it)
                *mag = std::min(m.size, *total);
                return true;
            });
        util::log("ammo: %d of your %d weapon(s) refilled (%zu pool object(s))", n, found, g_slots.size());
        util::notify("Ammo refilled");
    });
}
}  // namespace ammo
