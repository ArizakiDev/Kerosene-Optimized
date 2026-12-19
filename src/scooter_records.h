// Read at focus only. Never keep a vehicle or story pointer between frames.
#pragma once
#include "scooter_focus.h"
#include <vector>
#include <string>
#include <cstdio>
namespace scooter {
struct Car {
    Identity id{};
    uint32_t type = 0;
    std::vector<uint32_t> parts;
};
inline bool same(const Identity& a, const Identity& b) {
    return a.model == b.model && a.serial == b.serial && a.variant == b.variant && a.saveKey == b.saveKey;
}
inline bool plausible(uintptr_t p, size_t align = 8) {
    return p >= 0x10000 && p < 0x00007ffffffe0000ULL && p % align == 0;
}
struct Record {
    uint32_t key, reserved, variant, model, capacity, count;
    uintptr_t parts;
};
static_assert(sizeof(Record) == 32 && offsetof(Record, parts) == 24);
// Retail 1794606036. The owner table stores pointers. SaveKey by itself is not a model.
template <class Read> bool snapshot(Read read, uintptr_t base, Identity id, Car& out) {
    out = {};
    if (!id.valid() || !plausible(base))
        return false;
    constexpr size_t offset = 0x0a4b9c2c;
    uint32_t n = 0, after = 0;
    uintptr_t table = 0, again = 0;
    if (!read(base + offset, &n, 4) || !n || n > 512 || !read(base + offset + 4, &table, 8) || !plausible(table))
        return false;
    std::vector<uintptr_t> refs(n);
    if (!read(table, refs.data(), n * 8))
        return false;
    Record match{};
    uintptr_t hit = 0;
    uint32_t slot = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const auto p = refs[i];
        if (!plausible(p))
            continue;
        Record r{};
        if (!read(p + 0x10, &r, sizeof(r)) || r.key != id.saveKey || r.variant != id.variant)
            continue;
        if (hit || !r.model || !r.count || r.count > 2048 || r.count > r.capacity || !plausible(r.parts, 4))
            return false;
        match = r;
        hit = p;
        slot = i;
    }
    if (!hit)
        return false;
    std::vector<uint32_t> a(match.count), b(match.count);
    if (!read(match.parts, a.data(), a.size() * 4))
        return false;
    Record verify{};
    if (!read(base + offset, &after, 4) || after != n || !read(base + offset + 4, &again, 8) || again != table ||
        !read(table + 8 * slot, &again, 8) || again != hit || !read(hit + 0x10, &verify, sizeof(verify)) ||
        verify.key != match.key || verify.variant != match.variant || verify.model != match.model ||
        verify.parts != match.parts || verify.count != match.count || verify.capacity != match.capacity ||
        !read(match.parts, b.data(), b.size() * 4) || a != b)
        return false;
    out.id = id;
    out.type = match.model;
    out.parts = std::move(a);
    return true;
}
inline std::string hex32(uint32_t x) {
    char buf[9];
    std::snprintf(buf, sizeof buf, "%08x", x);
    return buf;
}
inline std::string hex64(uint64_t x) {
    return hex32(uint32_t(x >> 32)) + hex32(uint32_t(x));
}
inline std::string fingerprint(const Car& a, uint64_t version) {
    uint64_t hash = 14695981039346656037ull;
    auto put = [&](uint64_t w) {
        for (int i = 0; i < 8; i++) {
            hash ^= w & 255u;
            hash *= 1099511628211ull;
            w >>= 8;
        }
    };
    put(version);
    put(a.id.serial);
    put(a.id.saveKey);
    put(a.id.variant);
    put(a.id.model);
    put(a.type);
    put(a.parts.size());
    for (auto p : a.parts)
        put(p);
    return hex64(hash);
}
inline std::string imageKey(const Car& car, uint64_t stamp, const std::vector<uint32_t>& imageParts) {
    if (imageParts.empty())
        return fingerprint(car, stamp);
    // Keep ownership, type and order intact. Ignore delivery/service state
    // only in the key. The helper still receives the complete original record.
    Car visible{car.id, car.type, {}};
    visible.parts.reserve(car.parts.size());
    for (auto part : car.parts)
        if (std::binary_search(imageParts.begin(), imageParts.end(), part))
            visible.parts.push_back(part);
    return fingerprint(visible, stamp);
}
} // namespace scooter
