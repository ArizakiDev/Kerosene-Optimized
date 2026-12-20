#pragma once

#include <string>

namespace safecodes::keypad {
struct Readout {
    bool captured = false;
    bool pressed = false;
};

bool configure(bool reveal, bool overridePin);
Readout poll(std::string& original, std::string& inputCode);
void shutdown();
}
