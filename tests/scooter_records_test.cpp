// g++ -std=c++17 tests/scooter_records_test.cpp -o records && ./records
#include "../src/scooter_records.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace scooter;
    // Simulated addresses only. The reader must reject ambiguous, stale and torn selections.
    constexpr uintptr_t base = 0x10000000;
    uint32_t count = 1;
    uintptr_t table = base + 0x2000, refs[] = {base + 0x4000, base + 0x4000};
    Record record{123, 0, 7, 42, 4, 3, base + 0x5000};
    uint32_t items[] = {12, 24, 45};
    int reads = 0;
    bool unstable = false;
    auto read = [&](uintptr_t address, void* dst, size_t size) {
        const void* src = nullptr;
        if (address == base + 0xa4b9c2c && size == sizeof(count)) src = &count;
        if (address == base + 0xa4b9c30 && size == sizeof(table)) src = &table;
        if (address == base + 0x2000 && size <= sizeof(refs)) src = refs;
        if (address == base + 0x4010 && size == sizeof(record)) src = &record;
        if (address == base + 0x5000 && size == sizeof(items)) {
            if (unstable && ++reads == 2) ++items[0];
            src = items;
        }
        if (!src) return false;
        std::memcpy(dst, src, size);
        return true;
    };
    Identity id{2345, 65, 7, 123};
    Car car;
    auto snapshotOK = [&] { return snapshot(read, base, id, car); };
    assert(snapshotOK() && car.type == 42 && car.parts.size() == 3);
    count = 2;
    assert(!snapshotOK() && !car.id.valid() && car.parts.empty());
    count = 1;
    ++id.variant;
    assert(!snapshotOK());
    --id.variant;
    ++id.saveKey;
    assert(!snapshotOK());
    --id.saveKey;
    record.capacity = 2;
    assert(!snapshotOK());
    record.capacity = 4;
    unstable = true;
    assert(!snapshotOK());
    unstable = false;
    --items[0];
    assert(snapshotOK());

    const std::vector<uint32_t> visible{12, 24, 36};
    const auto key = imageKey(car, 9, visible);
    // Delivery replaces service flags without changing the order of visual parts.
    Car delivered{id, 42, {12, 71, 24, 82}};
    assert(imageKey(delivered, 9, visible) == key);
    assert(imageKey(delivered, 10, visible) != key);
    assert(imageKey(delivered, 9, {}) != imageKey(car, 9, {})); // no index: conservative invalidation
    delivered.parts = {24, 12};
    assert(imageKey(delivered, 9, visible) != key);
    delivered.parts = {12, 36};
    assert(imageKey(delivered, 9, visible) != key);
    delivered = car;
    ++delivered.id.saveKey;
    assert(imageKey(delivered, 9, visible) != key);
    delivered = car;
    ++delivered.id.serial;
    assert(imageKey(delivered, 9, visible) != key);
    delivered = car;
    ++delivered.id.model;
    assert(imageKey(delivered, 9, visible) != key);
    std::puts("PASS: owner validation, delivery, part changes, cache version, distinct cars");
}
