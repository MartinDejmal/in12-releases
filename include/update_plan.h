#pragma once
#include "local_image.h"
#include <stddef.h>
#include <stdint.h>

namespace in12 {
// This limit is the PlatformIO nodemcuv2 application limit, independently
// of the (larger) temporary space below FS_start.
constexpr uint32_t labImageLimit = 1044464;
constexpr uint32_t compactImageLimit = 0x7b000;
static_assert(legacySv12Size<=compactImageLimit, "SV1.2 must fit below the fallback bank");
constexpr uint32_t protectStorage(uint32_t capacity,bool compact) {
    return compact && capacity>compactImageLimit ? compactImageLimit : capacity;
}
struct UpdatePlan {
    uint32_t size = 0;
    uint8_t digest[32] = {};
    LocalImageKind target = LocalImageKind::unknown;
    bool matches(LocalImageKind kind, uint32_t count, const void* hash) const;
};
uint32_t imageCapacity(uint32_t realFlash, uint32_t configuredFlash, uint32_t fsOffset,
                       uint32_t runningSize, uint32_t available, bool dio40);
bool planUpdate(const char* target, const char* size, const char* sha256,
                const char* confirm, uint32_t capacity, UpdatePlan& out, bool rescueOnly=false);
}
