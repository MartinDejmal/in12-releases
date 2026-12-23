#include "local_image.h"

namespace in12 {
namespace {
constexpr uint32_t appStart = 0x1000;
constexpr uint32_t crcSizeOffset = 0x1010;
constexpr uint32_t crcValueOffset = 0x1014;
constexpr uint32_t crcEndOffset = 0x1018;

// Store the expected ID encoded. A plain string here would cause the
// validator itself to insert a false-positive marker in unrelated builds.
constexpr uint8_t encodedMarker[] = {
    0xec,0xeb,0x94,0x97,0x88,0xed,0xf3,0x94,0x8b,0x95,0x88,0xe9,0xea,0xe6,0xe4,
    0xe9,0x88,0xec,0x94,0x88,0xe9,0xe4,0xe7,0x88,0x91,0xe8,0x94,0xe8,0xa5
};

constexpr uint32_t crcTable[] = {
    0x00000000,0x04c11db7,0x09823b6e,0x0d4326d9,
    0x130476dc,0x17c56b6b,0x1a864db2,0x1e475005,
    0x2608edb8,0x22c9f00f,0x2f8ad6d6,0x2b4bcb61,
    0x350c9b64,0x31cd86d3,0x3c8ea00a,0x384fbdbd
};

uint32_t crcByte(uint32_t crc, uint8_t byte) {
    crc ^= uint32_t(byte) << 24;
    crc = (crc << 4) ^ crcTable[crc >> 28];
    return (crc << 4) ^ crcTable[crc >> 28];
}

uint32_t little32(const uint8_t* bytes) {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
        (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

bool inRegion(uint32_t addr, uint32_t length, uint32_t low, uint32_t high) {
    // All endpoints are exclusive. Check by subtraction to avoid overflow.
    return length && addr >= low && addr < high && length <= high - addr;
}
}

void LocalImageValidator::begin() {
    *this = LocalImageValidator{};
}

bool LocalImageValidator::fail(LocalImageError error) {
    error_ = error;
    kind_ = LocalImageKind::unknown;
    return false;
}

bool LocalImageValidator::parseHeader() {
    if (header_[0] != 0xe9) return fail(LocalImageError::malformed);
    if (header_[2] != 2 || header_[3] != 0x40)
        return fail(LocalImageError::incompatibleTarget);
    segmentCount_ = header_[1];
    if (!app_) {
        if (segmentCount_ == 1) legacy_ = true;
        else if (segmentCount_ != 2) return fail(LocalImageError::malformed);
    } else if (segmentCount_ != (legacy_ ? 4 : 5)) {
        return fail(LocalImageError::malformed);
    }
    entry_ = little32(header_ + 4);
    if ((entry_ & 3) || (!app_ && (entry_ < 0x4010f000 || entry_ >= 0x40110000)) ||
        (app_ && (entry_ < 0x40100000 || entry_ >= 0x40108000)))
        return fail(LocalImageError::badSegment);
    entryCovered_ = false;
    headerUsed_ = segmentIndex_ = 0;
    precedingEnd_ = 0;
    checksum_ = 0xef;
    phase_ = Phase::segmentHeader;
    return true;
}

bool LocalImageValidator::parseSegmentHeader() {
    const uint32_t addr = little32(header_);
    const uint32_t length = little32(header_ + 4);
    if ((addr & 3) || !length || length > localImageMaxSize - offset_ ||
        (!app_ && (offset_ >= appStart - 16 || length > appStart - 16 - offset_)))
        return fail(LocalImageError::badSegment);

    bool executable = false;
    if (!app_) {
        if (segmentIndex_ == 0) {
            if (addr != 0x4010f000 || !inRegion(addr,length,0x4010f000,0x40110000))
                return fail(LocalImageError::badSegment);
            executable = true;
        } else if (!inRegion(addr,length,0x3ffe8000,0x40000000)) {
            return fail(LocalImageError::badSegment);
        }
    } else if (segmentIndex_ == 0) {
        if (addr != 0x40201010 || length < 8 ||
            !inRegion(addr,length,0x40201010,0x40300000))
            return fail(LocalImageError::badSegment);
    } else if (segmentIndex_ == 1 || (!legacy_ && segmentIndex_ == 2)) {
        if (!inRegion(addr,length,0x40100000,0x40108000) ||
            (segmentIndex_ == 1 ? addr != 0x40100000 : addr < precedingEnd_))
            return fail(LocalImageError::badSegment);
        executable = true;
    } else {
        const unsigned firstData = legacy_ ? 2 : 3;
        if (!inRegion(addr,length,0x3ffe8000,0x40000000) ||
            (segmentIndex_ == firstData ? addr != 0x3ffe8000 : addr < precedingEnd_))
            return fail(LocalImageError::badSegment);
    }
    if (executable && entry_ >= addr && entry_ - addr < length) entryCovered_ = true;
    precedingEnd_ = addr + length;
    remaining_ = length;
    headerUsed_ = markerMatch_ = 0;
    phase_ = Phase::segmentData;
    return true;
}

bool LocalImageValidator::finishSegment() {
    if (++segmentIndex_ < segmentCount_) {
        phase_ = Phase::segmentHeader;
        return true;
    }
    if (!entryCovered_) return fail(LocalImageError::badSegment);
    // The XOR checksum occupies the last byte of a 16-byte aligned block.
    remaining_ = (offset_ | 15u) - offset_;
    phase_ = remaining_ ? Phase::padding : Phase::checksum;
    return true;
}

void LocalImageValidator::scanMarker(uint8_t byte) {
    if (markerFound_) return;
    const uint8_t encoded = byte ^ 0xa5u;
    if (encoded == encodedMarker[markerMatch_]) {
        if (++markerMatch_ == sizeof encodedMarker) markerFound_ = true;
    } else {
        // The only repeated initial character in this marker is followed
        // by a different character, so a one-byte fallback is sufficient.
        markerMatch_ = encoded == encodedMarker[0] ? 1 : 0;
    }
}

bool LocalImageValidator::consume(uint8_t byte) {
    const uint32_t position = offset_++;
    uint8_t crcInput = byte;
    const bool crcField = position >= crcSizeOffset && position < crcEndOffset;
    if (crcField) {
        crcInput = 0;
        if (position < crcValueOffset)
            declaredSize_ |= uint32_t(byte) << (8 * (position - crcSizeOffset));
        else
            declaredCrc_ |= uint32_t(byte) << (8 * (position - crcValueOffset));
    }
    crc_ = crcByte(crc_, crcInput);

    switch (phase_) {
        case Phase::header:
            if (headerUsed_ == 0 && byte != 0xe9)
                return fail(LocalImageError::malformed);
            header_[headerUsed_++] = byte;
            return headerUsed_ == sizeof header_ ? parseHeader() : true;
        case Phase::segmentHeader:
            header_[headerUsed_++] = byte;
            return headerUsed_ == sizeof header_ ? parseSegmentHeader() : true;
        case Phase::segmentData:
            checksum_ ^= !legacy_ && crcField ? 0 : byte;
            if (app_ && !legacy_) scanMarker(byte);
            if (--remaining_ == 0) return finishSegment();
            return true;
        case Phase::padding:
            if (byte != 0) return fail(LocalImageError::badChecksum);
            if (--remaining_ == 0) phase_ = Phase::checksum;
            return true;
        case Phase::checksum:
            if (byte != checksum_) return fail(LocalImageError::badChecksum);
            if (app_) {
                phase_ = Phase::complete;
            } else {
                if (offset_ > appStart - 8) return fail(LocalImageError::badSegment);
                phase_ = Phase::bootGap;
            }
            return true;
        case Phase::bootGap:
            if (byte != 0xaa) return fail(LocalImageError::malformed);
            if (offset_ == appStart) {
                app_ = true;
                phase_ = Phase::header;
            }
            return true;
        case Phase::complete:
            return fail(LocalImageError::badSize);
    }
    return fail(LocalImageError::malformed);
}

bool LocalImageValidator::add(const uint8_t* data, size_t size) {
    if (error_ != LocalImageError::none) return false;
    if (size > localImageMaxSize - offset_) return fail(LocalImageError::tooLarge);
    if (!data && size) return fail(LocalImageError::malformed);
    for (size_t i = 0; i < size; ++i)
        if (!consume(data[i])) return false;
    return true;
}

LocalImageKind LocalImageValidator::finish() {
    if (error_ != LocalImageError::none) return LocalImageKind::unknown;
    if (phase_ != Phase::complete) {
        fail(LocalImageError::truncated);
        return kind_;
    }
    if (legacy_) {
        if (offset_ != legacySv12Size) fail(LocalImageError::badSize);
        else kind_ = LocalImageKind::legacy12Candidate;
    } else {
        if (offset_ != declaredSize_) fail(LocalImageError::badSize);
        else if (crc_ != declaredCrc_) fail(LocalImageError::badCrc);
        else if (!markerFound_) fail(LocalImageError::missingMarker);
        else kind_ = LocalImageKind::lab20;
    }
    return kind_;
}
}
