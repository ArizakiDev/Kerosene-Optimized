// Kerosene - the two plain-type calls Visuals' overlay radar makes into Map ESP (no kerosene.h, no hook types).
#pragma once
#include <cstdint>
#include <functional>

namespace mapesp {
bool radarOn();  // Map ESP and "Show on Radar" are on and markers are selected
// Calls fn(worldX, worldY, 0xRRGGBB) for each marker the overlay shows, nearest first.
void forRadar(const std::function<void(float x, float y, uint32_t rgb)>& fn);
}  // namespace mapesp
