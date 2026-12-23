#pragma once
#include <stddef.h>
#include <stdint.h>

namespace in12 {
// Only raw Arduino ESP8266 images for the known DIO, 4 MiB, 40 MHz profile.
// The local laboratory variant deliberately keeps the complete image <=1 MiB.
constexpr uint32_t localImageMaxSize = 0x100000;
constexpr uint32_t legacySv12Size = 495920;
constexpr uint8_t legacySv12Sha256[32] = {
    0x0f,0xd3,0xe2,0xeb,0x24,0xff,0x50,0xf9,0xab,0x94,0xd9,0xd6,0x18,0x02,0x82,0x3e,
    0xf9,0xaf,0xf0,0x69,0x20,0xaf,0x92,0x73,0x99,0x2b,0x4d,0xb9,0x82,0x35,0x84,0x15
};

// legacy12Candidate is only a structurally valid legacy image of the right
// size. The caller MUST independently check its SHA-256 against the constant.
enum class LocalImageKind { unknown, lab20, legacy12Candidate };
enum class LocalImageError {
    none, malformed, incompatibleTarget, tooLarge, badSegment, badChecksum,
    badCrc, missingMarker, badSize, truncated
};

// Forward-only validation over bytes read back from staged flash. No heap,
// seeking, network I/O or activation. Errors are sticky until begin().
class LocalImageValidator {
public:
    void begin();
    bool add(const uint8_t* data, size_t size);
    LocalImageKind finish();
    LocalImageError error() const { return error_; }
    uint32_t size() const { return offset_; }

private:
    enum class Phase { header, segmentHeader, segmentData, padding, checksum, bootGap, complete };
    Phase phase_ = Phase::header;
    LocalImageError error_ = LocalImageError::none;
    LocalImageKind kind_ = LocalImageKind::unknown;
    uint32_t offset_ = 0, remaining_ = 0, entry_ = 0, precedingEnd_ = 0;
    uint32_t crc_ = 0xffffffffu, declaredSize_ = 0, declaredCrc_ = 0;
    uint8_t header_[8] = {}, headerUsed_ = 0, segmentCount_ = 0, segmentIndex_ = 0;
    uint8_t checksum_ = 0xef, markerMatch_ = 0;
    bool app_ = false, legacy_ = false, entryCovered_ = false, markerFound_ = false;

    bool fail(LocalImageError error);
    bool consume(uint8_t byte);
    bool parseHeader();
    bool parseSegmentHeader();
    bool finishSegment();
    void scanMarker(uint8_t byte);
};
}
