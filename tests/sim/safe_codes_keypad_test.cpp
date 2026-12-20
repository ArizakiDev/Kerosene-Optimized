#include "safe_codes_keypad_rules.h"

#include <array>
#include <cassert>
#include <cstdio>

using namespace safecodes::keypad;

int main() {
    constexpr uintptr_t fiber = 0x10000;
    constexpr uint32_t lock = 0x1234;
    PendingKeypad pending;
    pending.observe(0x7A953B, fiber, kKeyCodeInteraction, lock);
    assert(!pending.consume(kReadKeypadCombination, fiber, lock));

    pending.observe(kObjectKeypadSetup, fiber, kKeyCodeInteraction, lock);
    assert(!pending.consume(0x019F77, fiber, lock));  // A bank note reading the same lock.
    assert(!pending.consume(kReadKeypadCombination, fiber + 1, lock));
    assert(pending.consume(kReadKeypadCombination, fiber, lock));
    assert(!pending.consume(kReadKeypadCombination, fiber, lock));

    pending.observe(kNamedKeypadSetup, fiber, kKeyCodeInteraction, lock);
    assert(!pending.consume(kReadKeypadCombination, fiber, lock + 1));
    assert(!pending.consume(kReadKeypadCombination, fiber, lock));
    pending.observe(kNamedKeypadSetup, fiber, kKeyCodeInteraction, lock);
    assert(pending.consume(kReadKeypadCombination, fiber, lock));
    pending.observe(kNamedKeypadSetup, fiber, 0, lock);
    assert(!pending.consume(kReadKeypadCombination, fiber, lock));

    constexpr std::array<uint32_t, 8> longPin{0, 0, 1, 2, 3, 4, 5, 6};
    assert(decodePin(encodePin(longPin.data(), 8)) == "00123456");
    assert(decodePin(encodePin(longPin.data(), 3)) == "001");
    assert(encodePin(longPin.data(), 2) == 0 && encodePin(longPin.data(), 9) == 0);
    assert(encodePin(nullptr, 4) == 0 && decodePin(0).empty());

    constexpr std::array<uint32_t, 5> original{0, 1, 8, 1, 5};
    auto digits = original;
    assert(!setPin(digits.data(), 3) && digits == original);
    assert(!setPin(digits.data(), 5) && digits == original);
    assert(!setPin(nullptr, 4));
    digits[3] = 10;
    assert(!setPin(digits.data(), 4) && digits[3] == 10);
    assert(encodePin(digits.data(), 4) == 0);
    digits = original;
    const uint32_t originalCode = encodePin(digits.data(), 4);
    assert(decodePin(originalCode) == "0181" && digits == original);
    assert(setPin(digits.data(), 4));
    const std::array<uint32_t, 5> changed{1, 1, 1, 1, 5};
    assert(digits == changed);
    assert(decodePin(originalCode) == "0181");
    std::puts("OK - original digits and leading zeroes, independent PIN 1111, both keypad contexts");
}
