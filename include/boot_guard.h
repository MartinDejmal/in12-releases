#pragma once
#include <stdint.h>

namespace in12 {
// Six 32-bit words. The board adapter uses RTC user words 64..69,
// outside eboot's first 32 user words.
constexpr unsigned bootGuardWords = 6;
constexpr uint32_t bootRtcOffsetWords = 64;

class BootStorage {
public:
    virtual ~BootStorage() {}
    virtual bool read(uint32_t (&words)[bootGuardWords]) = 0;
    virtual bool write(const uint32_t (&words)[bootGuardWords]) = 0;
};

enum class BootReset { cold, warm };
enum class BootRecordStatus { fresh, valid, corrupt, unavailable, firmwareChanged };
enum class BootRescueReason { none, failedStarts, manual, storageUnavailable, display };

// Boot failure counter in volatile RTC user memory. A valid latch survives
// resets, but power loss can destroy RTC state. All operations are foreground.
class BootGuard {
public:
    static constexpr uint8_t failureLimit = 3;
    static constexpr uint32_t healthyMs = 60000;

    // Supply a stable per-image ID if available. A known, changed ID denotes
    // a first boot of a different image, independently of prior rescue state.
    void begin(BootStorage& storage, BootReset reset, uint32_t now, uint32_t imageId = 0);
    // Mark healthy after observing 60 s of continuous functioning.
    void poll(uint32_t now, bool functioning);

    // Latch the current boot into rescue even if persisting it fails.
    bool requestRescue(BootRescueReason reason = BootRescueReason::manual);
    // Prepare a clean next boot. Stay in rescue until an explicit restart.
    bool requestRetry();
    // Ordinary planned restart preserves a rescue latch. An already committed
    // firmware update gets a fresh boot and clears the old latch.
    bool plannedRestart(bool firmwareUpdate = false);

    bool rescue() const { return rescue_; }
    bool healthy() const { return healthy_; }
    uint8_t failures() const { return failures_; }
    bool persistenceAvailable() const { return persistent_; }
    BootRecordStatus recordStatus() const { return recordStatus_; }
    BootRescueReason reason() const { return reason_; }

private:
    BootStorage* storage_ = nullptr;
    uint32_t imageId_ = 0, generation_ = 0, functioningSince_ = 0;
    uint8_t failures_ = 0;
    bool pending_ = false, latched_ = false, persistent_ = false;
    bool healthy_ = false, rescue_ = false, observing_ = false;
    BootRecordStatus recordStatus_ = BootRecordStatus::fresh;
    BootRescueReason storedReason_ = BootRescueReason::none;
    BootRescueReason reason_ = BootRescueReason::none;

    bool load(const uint32_t (&words)[bootGuardWords]);
    bool save();
    void clearRecord();
};
}
