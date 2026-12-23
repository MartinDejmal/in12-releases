#include "sector_storage.h"
#include "alert_settings.h"
#include "update_plan.h"
#include <string.h>

namespace in12 {
namespace {
constexpr size_t ownerSize = 16;
constexpr size_t ownerOffset = sectorStorageSectorSize - ownerSize;
constexpr size_t crcOffset = 312, markerOffset = 316;
constexpr uint32_t clockMagic = 0x32314e49, clockCommit = 0x4b4f3231;
constexpr uint32_t alertMagic = 0x32314c41, alertCommit = 0x4b4f4c41;
constexpr uint16_t clockPayload = 300, alertPayloadV1 = 74, alertPayload = 75;
static_assert(settingsSlotSize == 320 && settingsSlotCount == 2, "slot ABI");
static_assert(sectorStorageSectorSize == 4096 && sectorStorageEnd-sectorStorageBase == 256*sectorStorageSectorSize, "reserved sectors");
constexpr uint32_t maxRounded = (labImageLimit+4095u)&~4095u;
static_assert(maxRounded <= sectorStorageBase, "largest application must stop below storage");
static_assert(0x300000-maxRounded >= sectorStorageEnd, "smallest OTA staging address must exceed storage");

uint16_t get16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
uint32_t get32(const uint8_t* p) { return uint32_t(get16(p)) | uint32_t(get16(p+2)) << 16; }
void set32(uint8_t* p, uint32_t value) {
    for (unsigned i=0;i<4;++i) p[i] = static_cast<uint8_t>(value >> (8*i));
}
uint32_t crc32(const uint8_t* data,size_t size) {
    uint32_t crc = 0xffffffffu;
    for (size_t i=0;i<size;++i) {
        crc ^= data[i];
        for (unsigned j=0;j<8;++j) crc = (crc>>1) ^ ((crc&1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
bool allErased(const uint8_t* bytes,size_t size) {
    for (size_t i=0;i<size;++i) if (bytes[i] != 0xff) return false;
    return true;
}
void ownerMarker(uint32_t address,uint8_t (&marker)[ownerSize]) {
    memcpy(marker,"IN12SEC1",8);
    set32(marker+8,address);
    set32(marker+12,crc32(marker,12));
}
uint32_t recordMagic(SectorStorageKind kind) { return kind==SectorStorageKind::clock ? clockMagic : alertMagic; }
uint32_t commitMagic(SectorStorageKind kind) { return kind==SectorStorageKind::clock ? clockCommit : alertCommit; }
uint16_t newestVersion(SectorStorageKind kind) { return kind==SectorStorageKind::clock ? settingsVersion : alertSettingsVersion; }
uint16_t payloadSize(SectorStorageKind kind,unsigned version) {
    return kind==SectorStorageKind::clock ? clockPayload : version==1 ? alertPayloadV1 : alertPayload;
}
// A torn NOR write or erase of an expected constant may leave additional 1 bits.
bool partial(uint32_t actual,uint32_t expected) { return (actual&expected)==expected; }
bool resemblesOwner(const uint8_t* marker,const uint8_t* expected) {
    if (allErased(marker,ownerSize)) return false;
    bool torn=true, tornPrefix=true;
    unsigned matchingPrefix=0;
    for (unsigned i=0;i<ownerSize;++i) {
        if (!partial(marker[i],expected[i])) torn=false;
        if (i<8) {
            if (!partial(marker[i],expected[i])) tornPrefix=false;
            if (marker[i]==expected[i]) ++matchingPrefix;
        }
    }
    return torn || (tornPrefix && !allErased(marker,8)) || matchingPrefix>=6 ||
           !memcmp(marker+8,expected+8,8);
}
bool resemblesRecord(const uint8_t* record) {
    if (allErased(record,settingsSlotSize)) return false;
    return get32(record)==clockMagic || get32(record)==alertMagic ||
           get32(record+markerOffset)==clockCommit || get32(record+markerOffset)==alertCommit;
}
bool bodyValid(const uint8_t* record,SectorStorageKind kind) {
    return get32(record)==recordMagic(kind) && get16(record+4)==newestVersion(kind) &&
           get16(record+6)==payloadSize(kind,newestVersion(kind)) && get32(record+crcOffset)==crc32(record,crcOffset);
}
bool range(unsigned slot,size_t offset,size_t size) {
    return slot<settingsSlotCount && offset<=settingsSlotSize && size<=settingsSlotSize-offset;
}
}

bool SectorStorage::fail() {
    blocked_=true;
    phase_[0]=phase_[1]=WritePhase::none;
    return false;
}
bool SectorStorage::verifyGeometry() {
    FlashGeometry g{};
    geometryReady_ = (kind_==SectorStorageKind::clock || kind_==SectorStorageKind::alerts) &&
        flash_.geometry(g) && g.realBytes==0x400000 && g.configuredBytes==0x400000 &&
        g.fsStart==0x300000 && g.dio40 && g.sketchBytes>=0x1020 && g.sketchBytes<=labImageLimit;
    const bool fallback = geometryReady_ && g.sketchBytes<=sectorStorageFallbackBase;
    if (probed_ && fallbackReady_!=fallback) fail();
    fallbackReady_=fallback;
    if (!geometryReady_) fail();
    return geometryReady_;
}
const char* sectorSlotStateName(SectorSlotState state) {
    switch (state) {
        case SectorSlotState::unchecked: return "unchecked";
        case SectorSlotState::blank: return "blank";
        case SectorSlotState::ownedBlank: return "ownedBlank";
        case SectorSlotState::ownInterrupted: return "ownInterrupted";
        case SectorSlotState::committed: return "committed";
        case SectorSlotState::future: return "future";
        case SectorSlotState::foreign: return "foreign";
        case SectorSlotState::ambiguous: return "ambiguous";
        case SectorSlotState::ioError: return "ioError";
    }
    return "unchecked";
}
uint32_t SectorStorage::slotAddress(unsigned bank, unsigned slot) const {
    if (bank>=sectorStorageBankCount || slot>=2) return 0;
    const unsigned pair = kind_==SectorStorageKind::clock ? 0 : 2;
    return bank==sectorStorageFallbackBank ? sectorStorageFallbackBase+(pair+slot)*sectorStorageSectorSize :
        sectorStorageBase+(4*bank+pair+slot)*sectorStorageSectorSize;
}
uint32_t SectorStorage::address(unsigned slot) const { return slotAddress(bank_,slot); }

SectorStorage::State SectorStorage::inspect(unsigned bank, unsigned slot) {
    const State result=inspectContent(bank,slot);
    if (result==State::ioError) fail();
    // Preserve an observed I/O failure in diagnostics for the remainder of this boot.
    if (states_[bank][slot]!=State::ioError) states_[bank][slot]=result;
    return result;
}
SectorStorage::State SectorStorage::inspectContent(unsigned bank, unsigned slot, bool metadataOnly) {
    const uint32_t base=slotAddress(bank,slot);
    if (!flash_.read(base,record_,sizeof record_)) return State::ioError;
    alignas(uint32_t) uint8_t marker[ownerSize], expected[ownerSize];
    if (!flash_.read(base+ownerOffset,marker,sizeof marker)) return State::ioError;
    ownerMarker(base,expected);
    const bool exactOwner=!memcmp(marker,expected,sizeof marker);
    const bool suspect=exactOwner || resemblesOwner(marker,expected) || resemblesRecord(record_);
    // Rechecking other banks needs only provenance metadata. A new arbitrary
    // foreign sector elsewhere is irrelevant to the already selected pair.
    if (metadataOnly && !suspect) return State::foreign;
    if (metadataOnly && !exactOwner && suspect) return State::ambiguous;
    bool paddingBlank=true;
    alignas(uint32_t) uint8_t buffer[256];
    for (size_t offset=settingsSlotSize;offset<ownerOffset;offset+=sizeof buffer) {
        const size_t remaining=ownerOffset-offset;
        const size_t n=remaining<sizeof buffer?remaining:sizeof buffer;
        if (!flash_.read(base+offset,buffer,n)) return State::ioError;
        if (!allErased(buffer,n)) paddingBlank=false;
    }
    const bool recordBlank=allErased(record_,sizeof record_);
    if (recordBlank && paddingBlank && allErased(marker,sizeof marker)) return State::blank;
    if (!exactOwner) return suspect ? State::ambiguous : State::foreign;
    if (!paddingBlank) return State::ambiguous;
    if (recordBlank) return State::ownedBlank;
    const uint32_t actualCommit=get32(record_+markerOffset);
    if (actualCommit==commitMagic(kind_)) {
        if (get32(record_)!=recordMagic(kind_) || get32(record_+crcOffset)!=crc32(record_,crcOffset))
            return State::ambiguous;
        const unsigned version=get16(record_+4);
        if (!version || version>newestVersion(kind_)) return State::future;
        return get16(record_+6)==payloadSize(kind_,version)?State::committed:State::ambiguous;
    }
    if (!partial(get32(record_),recordMagic(kind_)) || !partial(actualCommit,commitMagic(kind_))) return State::ambiguous;
    for (unsigned version=1;version<=newestVersion(kind_);++version)
        if (partial(get16(record_+4),version) && partial(get16(record_+6),payloadSize(kind_,version)))
            return State::ownInterrupted;
    return State::ambiguous;
}
namespace {
bool usable(SectorSlotState state) {
    return state==SectorSlotState::blank || state==SectorSlotState::ownedBlank ||
        state==SectorSlotState::ownInterrupted || state==SectorSlotState::committed;
}
bool owned(SectorSlotState state) {
    return state==SectorSlotState::ownedBlank || state==SectorSlotState::ownInterrupted ||
        state==SectorSlotState::committed || state==SectorSlotState::future;
}
bool unclaimed(SectorSlotState state) {
    return state==SectorSlotState::blank || state==SectorSlotState::foreign;
}
}
bool SectorStorage::readable(State state) {
    if (!usable(state)) fail();
    return usable(state) || state==State::future;
}
unsigned SectorStorage::blankPairCount() const {
    unsigned count=0;
    for (unsigned bank=0;bank<sectorStorageBankCount;++bank)
        if (states_[bank][0]==State::blank && states_[bank][1]==State::blank) ++count;
    return count;
}
bool SectorStorage::checkSelection() {
    if (bank_>=sectorStorageBankCount || blocked_) return false;
    // Detect any new ownership conflict in candidate banks without rereading
    // hundreds of KiB of unrelated padding on every settings mutation.
    for (unsigned bank=0;bank<sectorStorageFallbackBank+unsigned(fallbackReady_);++bank) {
        if (bank==bank_) continue;
        for (unsigned slot=0;slot<2;++slot) {
            const State state=inspectContent(bank,slot,true);
            if (!unclaimed(state)) {
                states_[bank][slot]=state;
                return fail();
            }
        }
        flash_.cooperate();
    }
    return !blocked_;
}
bool SectorStorage::probe() {
    if (!verifyGeometry()) return false;
    if (!probed_) {
        probed_=true;
        unsigned firstOwned=255, firstUncertain=255, firstBlank=255;
        for (unsigned bank=0;bank<sectorStorageFallbackBank+unsigned(fallbackReady_);++bank) {
            const State a=inspect(bank,0), b=inspect(bank,1);
            if (owned(a) || owned(b)) {
                if (firstOwned==255) firstOwned=bank;
                else fail();
            }
            if (a==State::ambiguous || a==State::ioError || b==State::ambiguous || b==State::ioError) {
                if (firstUncertain==255) firstUncertain=bank;
                fail();
            }
            if (firstBlank==255 && a==State::blank && b==State::blank) firstBlank=bank;
            flash_.cooperate();
        }
        // Durable ownership wins even when earlier candidates are now blank.
        if (firstOwned!=255) bank_=firstOwned;
        else if (firstUncertain!=255) bank_=firstUncertain;
        else bank_=firstBlank;
        if (bank_>=sectorStorageBankCount) return fail();
        const bool first=readable(states_[bank_][0]);
        const bool second=readable(states_[bank_][1]);
        return first||second;
    }
    if (bank_>=sectorStorageFallbackBank+unsigned(fallbackReady_)) return false;
    checkSelection();
    const bool first=readable(inspect(0));
    const bool second=readable(inspect(1));
    return first||second;
}
bool SectorStorage::read(unsigned slot,size_t offset,uint8_t* data,size_t size) {
    if (!range(slot,offset,size) || (size&&!data)) return fail();
    if (!probed_ && !probe()) return false;
    if (!verifyGeometry() || bank_>=sectorStorageFallbackBank+unsigned(fallbackReady_)) return false;
    if (!readable(inspect(slot))) return false;
    if (size) memcpy(data,record_+offset,size);
    return true;
}

bool SectorStorage::mutation(unsigned slot,State& target) {
    if (!probed_ && !probe()) return fail();
    if (blocked_ || slot>=settingsSlotCount || !verifyGeometry() || !checkSelection()) return fail();
    // Verify both slots again, including padding, before every change. An unsafe
    // partner or a future schema prevents writes even if the target is valid.
    const State partner=inspect(1-slot);
    if (!usable(partner)) return fail();
    target=inspect(slot);
    if (!usable(target)) return fail();
    return true;
}

bool SectorStorage::erase(unsigned slot) {
    State target;
    if (!mutation(slot,target)) return false;
    const uint32_t base=address(slot);
    phase_[slot]=WritePhase::none;
    // Claim a fully erased sector with a separate durable marker before touching the record.
    if (target!=State::blank && target!=State::ownedBlank) {
        if (!flash_.eraseSector(base/sectorStorageSectorSize) || inspect(slot)!=State::blank) return fail();
        target=State::blank;
    }
    if (target==State::blank) {
        alignas(uint32_t) uint8_t marker[ownerSize]; ownerMarker(base,marker);
        if (!flash_.write(base+ownerOffset,marker,sizeof marker) || inspect(slot)!=State::ownedBlank) return fail();
    }
    phase_[slot]=WritePhase::body;
    return true;
}

bool SectorStorage::write(unsigned slot,size_t offset,const uint8_t* data,size_t size) {
    if (!data || !range(slot,offset,size)) return fail();
    State target;
    if (!mutation(slot,target)) return false;
    const uint32_t base=address(slot);
    if (phase_[slot]==WritePhase::body && offset==0 && size==markerOffset) {
        if (target!=State::ownedBlank || !bodyValid(data,kind_)) return fail();
        if (!flash_.write(base,data,size) || inspect(slot)!=State::ownInterrupted ||
            memcmp(record_,data,size) || !allErased(record_+markerOffset,4)) return fail();
        phase_[slot]=WritePhase::marker;
        return true;
    }
    if (phase_[slot]==WritePhase::marker && offset==markerOffset && size==4) {
        if (target!=State::ownInterrupted || !bodyValid(record_,kind_) || !allErased(record_+markerOffset,4) ||
            get32(data)!=commitMagic(kind_)) return fail();
        if (!flash_.write(base+markerOffset,data,size) || inspect(slot)!=State::committed) return fail();
        phase_[slot]=WritePhase::none;
        return true;
    }
    return fail();
}

bool SectorStorage::flush(unsigned slot) {
    // The physical backend's successful flash operation is synchronous. Recheck
    // both regions instead of treating flush as a blind no-op.
    State target;
    return mutation(slot,target);
}
}
