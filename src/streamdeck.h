#pragma once
#ifndef _WIN32
#include <string>
#endif

namespace streamdeck {
void tick();
#ifndef _WIN32
std::string simulate(const std::string& request);
#endif
}
