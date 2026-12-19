#pragma once
#include "surface_grip_profile.h"

namespace surfaceGrip {
#if defined(_WIN32) && defined(_MSC_VER) && !defined(KEROSENE_NO_SURFACE_GRIP)
inline constexpr bool available = true;
void init(HMODULE module);
void tick(const Vehicle& car);
void cancel();
extern int mode;
#else
// The headless simulator and optional legacy toolchain build have no tyre listener.
inline constexpr bool available = false;
inline void init(HMODULE) {}
inline void tick(const Vehicle&) {}
inline void cancel() {}
inline int mode = 0;
#endif
inline void off() {
    mode = 0;
    cancel();
}
} // namespace surfaceGrip
