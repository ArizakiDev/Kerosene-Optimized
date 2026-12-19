#pragma once
#include <string>

namespace speedometer::dial {
// An empty best hides the peak. Place and units use the menu's persistent indices.
struct Frame {
    std::string speed, best;
    int units;
    float level;
    int size, place;
    bool turkish, protect;
    unsigned session = 0;  // reset motion on entry, vehicle or unit change
    bool operator==(const Frame& b) const {
        return speed == b.speed && best == b.best && units == b.units && level == b.level &&
               size == b.size && place == b.place && turkish == b.turkish && protect == b.protect;
    }
};
void submit(const Frame& frame);
void hide();
bool failed();
}  // namespace speedometer::dial
