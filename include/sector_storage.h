#pragma once
#include "settings.h"

namespace in12 {
constexpr uint32_t sectorStorageBase = 0x100000;
constexpr uint32_t sectorStorageAltBase = 0x104000;
constexpr uint32_t sectorStorageEnd = 0x200000;
constexpr uint32_t sectorStorageSectorSize = 4096;
constexpr unsigned sectorStorageFallbackBank = (sectorStorageEnd-sectorStorageBase)/(4*sectorStorageSectorSize);
constexpr unsigned sectorStorageBankCount = sectorStorageFallbackBank+1;
constexpr uint32_t sectorStorageFallbackBase = 0x7c000;
constexpr uint32_t sectorStorageFallbackEnd = 0x80000;

struct FlashGeometry {
    uint32_t realBytes, configuredBytes, fsStart, sketchBytes;
    bool dio40;
};

// Physical flash calls must be synchronous and return false on failed I/O.
// This backend is independent of Arduino and owns no policy about records.
class SectorFlash {
public:
    virtual ~SectorFlash() {}
    virtual bool geometry(FlashGeometry& out) = 0;
    virtual bool read(uint32_t address, uint8_t* data, size_t size) = 0;
    virtual bool write(uint32_t address, const uint8_t* data, size_t size) = 0;
    virtual bool eraseSector(uint32_t number) = 0;
    virtual void cooperate() {}
};

enum class SectorStorageKind : uint8_t { clock, alerts };
enum class SectorSlotState : uint8_t {
    unchecked, blank, ownedBlank, ownInterrupted, committed, future, foreign, ambiguous, ioError
};
const char* sectorSlotStateName(SectorSlotState state);

class SectorStorage final : public SettingsStorage {
public:
    SectorStorage(SectorFlash& flash, SectorStorageKind kind) : flash_(flash), kind_(kind) {}
    // Returns true if at least one slot is safely readable on the required geometry.
    // A foreign, damaged or unreadable partner blocks every write for this instance.
    bool probe();
    bool blocked() const { return blocked_; }
    bool geometryOk() const { return geometryReady_; }
    unsigned selectedBank() const { return bank_; }
    SectorSlotState slotState(unsigned bank, unsigned slot) const {
        return bank < sectorStorageBankCount && slot < 2 ? states_[bank][slot] : SectorSlotState::unchecked;
    }
    uint32_t slotAddress(unsigned bank, unsigned slot) const;
    unsigned blankPairCount() const;
    bool read(unsigned slot, size_t offset, uint8_t* data, size_t size) override;
    bool erase(unsigned slot) override;
    bool write(unsigned slot, size_t offset, const uint8_t* data, size_t size) override;
    bool flush(unsigned slot) override;
private:
    using State = SectorSlotState;
    enum class WritePhase : uint8_t { none, body, marker };
    SectorFlash& flash_;
    SectorStorageKind kind_;
    bool geometryReady_ = false, blocked_ = false, probed_ = false, fallbackReady_ = false;
    unsigned bank_ = 255;
    State states_[sectorStorageBankCount][2] = {};
    WritePhase phase_[2] = {};
    // Shared by foreground calls on this instance; no 4 KiB stack buffer.
    alignas(uint32_t) uint8_t record_[settingsSlotSize] = {};

    bool verifyGeometry();
    uint32_t address(unsigned slot) const;
    State inspect(unsigned bank, unsigned slot);
    State inspect(unsigned slot) { return inspect(bank_, slot); }
    State inspectContent(unsigned bank, unsigned slot, bool metadataOnly = false);
    bool checkSelection();
    bool readable(State state);
    bool mutation(unsigned slot, State& target);
    bool fail();
};
}
