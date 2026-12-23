#pragma once
#include "display.h"
#include <stddef.h>

namespace in12 {
DisplaySnapshot readDisplay();
uint64_t cathodeTicks(unsigned position, unsigned digit);
enum class TimeSource { unavailable, rtc, manual, ntp };
bool displayJson(const DisplaySnapshot& view, TimeSource source, char* out, size_t capacity);
}
