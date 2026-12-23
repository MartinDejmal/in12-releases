#include "boot_guard.h"

namespace in12 {
namespace {
constexpr uint32_t magic = 0x31474249; // "IBG1": format version one.
constexpr uint32_t pendingFlag = 1u;
constexpr uint32_t latchedFlag = 2u;
constexpr uint32_t counterMask = 3u << 8;
constexpr uint32_t allowedFlags = pendingFlag | latchedFlag | counterMask;

// The RTC API stores words. Encode the checksum in explicit little-endian
// order so native tests use the same representation as ESP8266.
uint32_t crc32(const uint32_t (&words)[bootGuardWords]) {
    uint32_t crc = 0xffffffffu;
    for (unsigned i = 0; i < bootGuardWords - 1; ++i) {
        for (unsigned b = 0; b < 4; ++b) {
            crc ^= (words[i] >> (8*b)) & 0xffu;
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

bool validReason(BootRescueReason reason) {
    return reason == BootRescueReason::failedStarts || reason == BootRescueReason::manual ||
        reason == BootRescueReason::storageUnavailable || reason == BootRescueReason::display;
}
}

void BootGuard::clearRecord() {
    pending_ = latched_ = false;
    failures_ = 0;
    storedReason_ = BootRescueReason::none;
}

bool BootGuard::load(const uint32_t (&words)[bootGuardWords]) {
    if (words[0] != magic || words[5] != crc32(words) || (words[2] & ~allowedFlags))
        return false;
    const bool pending = (words[2] & pendingFlag) != 0;
    const bool latched = (words[2] & latchedFlag) != 0;
    const uint8_t failures = static_cast<uint8_t>((words[2] & counterMask) >> 8);
    if (words[3] > static_cast<uint32_t>(BootRescueReason::display)) return false;
    const auto reason = static_cast<BootRescueReason>(words[3]);
    if ((pending && latched) || (!latched && failures >= failureLimit) ||
        (!pending && !latched && failures != 0) ||
        (latched ? !validReason(reason) : reason != BootRescueReason::none) ||
        (reason == BootRescueReason::failedStarts && failures != failureLimit))
        return false;
    imageId_ = words[1];
    pending_ = pending;
    latched_ = latched;
    failures_ = failures;
    storedReason_ = reason;
    generation_ = words[4];
    return true;
}

bool BootGuard::save() {
    if (!persistent_ || !storage_) return false;
    uint32_t words[bootGuardWords] = {
        magic, imageId_, (pending_ ? pendingFlag : 0u) | (latched_ ? latchedFlag : 0u) |
            (uint32_t(failures_) << 8), static_cast<uint32_t>(storedReason_),
        generation_ + 1, 0
    };
    words[5] = crc32(words);
    uint32_t verified[bootGuardWords] = {};
    bool ok = storage_->write(words) && storage_->read(verified);
    for (unsigned i = 0; ok && i < bootGuardWords; ++i)
        ok = words[i] == verified[i];
    if (!ok) {
        // Do not repeatedly hit failing RTC memory in the foreground loop.
        persistent_ = false;
        recordStatus_ = BootRecordStatus::unavailable;
        return false;
    }
    generation_ = words[4];
    return true;
}

void BootGuard::begin(BootStorage& storage, BootReset reset, uint32_t now, uint32_t imageId) {
    *this = BootGuard{};
    storage_ = &storage;
    functioningSince_ = now;
    uint32_t words[bootGuardWords] = {};
    if (!storage_->read(words)) {
        recordStatus_ = BootRecordStatus::unavailable;
        rescue_ = true;
        reason_ = BootRescueReason::storageUnavailable;
        return;
    }
    persistent_ = true;
    const bool loaded = load(words);
    bool changed = false;
    if (loaded) {
        recordStatus_ = BootRecordStatus::valid;
        if (imageId && imageId_ && imageId != imageId_) {
            clearRecord();
            recordStatus_ = BootRecordStatus::firmwareChanged;
            changed = true;
        }
    } else if (words[0] == magic) {
        recordStatus_ = BootRecordStatus::corrupt;
        // A torn or corrupt warm record cannot safely establish an ordinary
        // boot. A cold start can lose RTC contents and starts a fresh count.
        if (reset == BootReset::warm) {
            latched_ = true;
            storedReason_ = BootRescueReason::storageUnavailable;
        }
        changed = true;
    }
    if (imageId && imageId != imageId_) {
        imageId_ = imageId;
        changed = true;
    }

    if (!latched_) {
        if (reset == BootReset::cold) {
            failures_ = 0;
        } else if (pending_ && failures_ < failureLimit) {
            ++failures_;
        }
        if (failures_ >= failureLimit) {
            pending_ = false;
            latched_ = true;
            storedReason_ = BootRescueReason::failedStarts;
        } else {
            pending_ = true;
        }
        changed = true;
    }
    rescue_ = latched_;
    reason_ = storedReason_;
    if (changed && !save() && !rescue_) {
        rescue_ = true;
        reason_ = BootRescueReason::storageUnavailable;
    }
}

void BootGuard::poll(uint32_t now, bool functioning) {
    if (!storage_ || rescue_ || healthy_) return;
    if (!functioning) {
        observing_ = false;
        return;
    }
    if (!observing_) {
        observing_ = true;
        functioningSince_ = now;
        return;
    }
    if (uint32_t(now - functioningSince_) < healthyMs) return;

    healthy_ = true;
    observing_ = false;
    clearRecord();
    // A write failure here changes diagnostics, not the running display.
    save();
}

bool BootGuard::requestRescue(BootRescueReason reason) {
    if (!validReason(reason) || (reason == BootRescueReason::failedStarts && failures_ != failureLimit))
        return false;
    const bool changed = !latched_ || pending_ || storedReason_ != reason;
    rescue_ = latched_ = true;
    healthy_ = pending_ = observing_ = false;
    reason_ = storedReason_ = reason;
    return changed ? save() : persistent_;
}

bool BootGuard::requestRetry() {
    if (!rescue_ || !persistent_) return false;
    // Do not enable normal services in this execution. Only the next boot is
    // authorized to start normally.
    const bool changed = pending_ || latched_ || failures_;
    clearRecord();
    return changed ? save() : persistent_;
}

bool BootGuard::plannedRestart(bool firmwareUpdate) {
    if (!persistent_) return false;
    if (firmwareUpdate || !latched_) {
        const bool changed = pending_ || latched_ || failures_;
        clearRecord();
        return changed ? save() : persistent_;
    }
    // A latched rescue is allowed to restart but remains latched.
    return persistent_;
}
}
