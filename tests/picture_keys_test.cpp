// Standalone: compile this file and src/ttpf.cpp with C++17.
// Pass the game's data/ttdb/ui/ttdb_ui.ttpf to also exercise the decoder.
#include "../src/extra_picture_keys.h"
#include "../src/ttpf.h"
#include <cassert>
#include <cstdio>

namespace catalog {
#include "../src/weapons_catalog.inc"
}

using namespace picture_keys;

template<size_t N>
void check(const Binding (&table)[N], bool icons, bool square = false) {
    uint64_t last = 0;
    for (auto b : table) {
        assert(b.row > last && b.texture);
        assert(lookup(table, b.row) == b.texture);
        last = b.row;
        if (!ttpf::isOpen()) continue;
        std::string why;
        ttpf::Picture pic;
        const bool ok = ttpf::decode(b.texture, &pic, 1, &why);
        if (!ok) std::fprintf(stderr, "%016llX: %s\n", (unsigned long long)b.texture, why.c_str());
        assert(ok && pic.width > 0 && pic.height > 0);
        assert(pic.bgra.size() == size_t(pic.width) * pic.height);
        assert(std::any_of(pic.bgra.begin(), pic.bgra.end(), [](uint32_t p) { return p >> 24; }));
        if (square) {
            assert(pic.width == pic.height);
        } else if (icons) {
            assert(std::any_of(pic.bgra.begin(), pic.bgra.end(), [](uint32_t p) { return !(p >> 24); }));
        } else {
            assert(pic.width == 2 * pic.height);
        }
    }
    assert(!lookup(table, 0) && !lookup(table, UINT64_MAX));
}

int main(int argc, char** argv) {
    if (argc > 1) {
        std::string path = argv[1], why;
        if (!ttpf::open(std::wstring(path.begin(), path.end()), &why)) {
            std::fprintf(stderr, "%s\n", why.c_str());
            return 1;
        }
    }
    check(animals, false);
    check(weapons, true);
    check(items, true);
    check(props, true);
    check(vehicleParts, false, true);
    check(styles, false, true);
    check(tattoos, false, true);
    check(categoryIcons, true);
    check(wildlife, false);
    for (const auto& b : styles) {
        assert(!lookup(categoryIcons, b.row));
        assert(!lookup(tattoos, b.row));
    }
    for (const auto& b : wildlife) assert(!lookup(items, b.row));
    assert(lookup(vehicleParts, 0x008DAB45u));
    assert(!lookup(vehicleParts, 0));
    assert(lookup(animals, ttpf::name64("crb_peafowl_indian_m_00")) == 0xA5EDEC9EDF9324A3ull);
    for (const auto& row : catalog::kVariants)
        assert(lookup(weapons, row.base));  // shared icon, never a guessed variant image
    if (ttpf::isOpen()) {
        ttpf::Picture pic;
        std::string why;
        assert(ttpf::decode(ttpf::name64("GRID_SML_L_VEH_FLAMINGO"), &pic, 1, &why));
        assert(pic.width == 512 && pic.height == 256);
    }
    const auto gator = ttpf::name64("GRID_SML_L_ANML_ALLIGATOR_AMERICAN");
    assert(lookup(animals, ttpf::name64("crr_alligator_american_m_00")) == gator);
    assert(lookup(animals, ttpf::name64("crr_alligator_american_m_01")) == gator);
    assert(!lookup(animals, ttpf::name64("prop_am_basketball_01a")));
    assert(lookup(props, ttpf::name64("prop_am_basketball_01a")));
    assert(!lookup(props, ttpf::name64("prop_am_tennis_ball_01a")));
}
