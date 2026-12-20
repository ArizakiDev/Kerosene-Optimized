#pragma once

#include <cstdint>
#include <string>

namespace safecodes::keypad {

constexpr uint32_t kObjectKeypadSetup = 0x6AE4CA;
constexpr uint32_t kNamedKeypadSetup = 0x6AE4B3;
constexpr uint32_t kReadKeypadCombination = 0x39509C;
constexpr uint32_t kKeypadInput = 0x0D66BC;
constexpr uint32_t kKeyCodeInteraction = 0xD31D563A;
constexpr uint32_t kMaxPinDigits = 8;

struct PendingKeypad {
    uintptr_t fiber = 0;
    uint32_t key = 0;

    void observe(uint32_t pc, uintptr_t currentFiber, uint32_t kind, uint32_t lock) {
        if (pc == kObjectKeypadSetup || pc == kNamedKeypadSetup) {
            fiber = currentFiber;
            key = kind == kKeyCodeInteraction ? lock : 0;
        }
    }

    bool consume(uint32_t pc, uintptr_t currentFiber, uint32_t lock) {
        if (pc != kReadKeypadCombination || !key || fiber != currentFiber) return false;
        const bool matches = key == lock;
        key = 0;
        return matches;
    }
};

inline uint32_t encodePin(const uint32_t* digits, uint32_t count) {
    if (!digits || count < 3 || count > kMaxPinDigits) return 0;
    // The leading 1 preserves the exact width, including leading zeroes.
    uint32_t encoded = 1;
    for (uint32_t i = 0; i < count; ++i) {
        if (digits[i] > 9) return 0;
        encoded = encoded * 10 + digits[i];
    }
    return encoded;
}

inline std::string decodePin(uint32_t encoded) {
    return std::to_string(encoded).substr(1);
}

inline bool setPin(uint32_t* digits, uint32_t count) {
    if (!digits || count != 4 || digits[0] > 9 || digits[1] > 9 || digits[2] > 9 || digits[3] > 9) return false;
    digits[0] = digits[1] = digits[2] = digits[3] = 1;
    return true;
}

}  // namespace safecodes::keypad
