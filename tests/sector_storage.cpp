#include "sector_storage.h"
#include "rtc_policy.h"
#include "alert_settings.h"
#include "update_plan.h"
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <vector>

using namespace in12;
namespace {
constexpr size_t total=sectorStorageEnd-sectorStorageBase;
constexpr size_t owner=sectorStorageSectorSize-16;
struct MemoryFlash : SectorFlash {
    std::vector<uint8_t> storage=std::vector<uint8_t>(total+4*sectorStorageSectorSize,0xff);
    uint8_t* bytes() {return storage.data();}
    const uint8_t* bytes() const {return storage.data();}
    FlashGeometry profile{0x400000,0x400000,0x300000,labImageLimit,true};
    size_t budget=SIZE_MAX;
    unsigned erases=0,writes=0,reads=0,unreadable=UINT_MAX;
    bool geometryOk=true;
    bool corruptWrite=false;
    unsigned oneReadFailure=UINT_MAX;
    size_t index(uint32_t address,size_t n) const {
        if (address>=sectorStorageFallbackBase && address<sectorStorageFallbackEnd) {
            assert(profile.sketchBytes<=sectorStorageFallbackBase && n<=sectorStorageFallbackEnd-address);
            return total+address-sectorStorageFallbackBase;
        }
        assert(address>=sectorStorageBase && address-sectorStorageBase+n<=total);
        return address-sectorStorageBase;
    }
    bool geometry(FlashGeometry& out) override {out=profile;return geometryOk;}
    bool read(uint32_t address,uint8_t* data,size_t n) override {
        assert(!(address&3) && !(n&3));
        ++reads;
        const unsigned sector=index(address,n)/sectorStorageSectorSize;
        if (sector==oneReadFailure) { oneReadFailure=UINT_MAX; return false; }
        if (sector==unreadable) return false;
        memcpy(data,bytes()+index(address,n),n);return true;
    }
    bool write(uint32_t address,const uint8_t* data,size_t n) override {
        assert(!(address&3) && !(n&3));
        ++writes;
        auto dest=bytes()+index(address,n);
        for(size_t i=0;i<n;++i) {
            if(!budget)return false;
            --budget;
            if((dest[i]&data[i])!=data[i])return false;
            dest[i]=data[i];
        }
        if(corruptWrite && n)dest[0]&=0xfe;
        return true;
    }
    bool eraseSector(uint32_t number) override {

        ++erases;
        auto dest=bytes()+index(number*sectorStorageSectorSize,sectorStorageSectorSize);
        for(size_t i=0;i<sectorStorageSectorSize;++i){if(!budget)return false;--budget;dest[i]=0xff;}
        return true;
    }
    bool paddingErased(unsigned slot) const {
        const auto start=bytes()+slot*sectorStorageSectorSize;
        for(size_t i=settingsSlotSize;i<owner;++i)if(start[i]!=0xff)return false;
        return true;
    }
};
void set32(uint8_t* p,uint32_t value){for(unsigned i=0;i<4;++i)p[i]=static_cast<uint8_t>(value>>(8*i));}
void fixCrc(uint8_t* record){
    uint32_t crc=0xffffffffu;
    for(unsigned i=0;i<312;++i){crc^=record[i];for(unsigned j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);}
    set32(record+312,~crc);
}
Settings candidate(unsigned brightness){Settings s;s.brightness.manual=static_cast<uint8_t>(brightness);return s;}
void expectLoaded(SectorStorage& disk,unsigned brightness){
    Settings loaded;assert(loadSettings(disk,loaded)==SettingsLoadResult::loaded);assert(loaded.brightness.manual==brightness);
}
void testGeometry(){
    for(unsigned i=0;i<7;++i){
        MemoryFlash flash;
        switch(i){
            case 0:flash.profile.realBytes=0x200000;break;
            case 1:flash.profile.configuredBytes=0x200000;break;
            case 2:flash.profile.fsStart=0x200000;break;
            case 3:flash.profile.sketchBytes=labImageLimit+1;break;
            case 4:flash.profile.sketchBytes=0;break;
            case 5:flash.profile.dio40=false;break;
            case 6:flash.geometryOk=false;break;
        }
        SectorStorage disk(flash,SectorStorageKind::clock);
        assert(!disk.probe()&&disk.blocked());
        assert(!disk.erase(0)&&!flash.erases&&!flash.writes&&!flash.reads);
    }
}
void testSettingsAndAlerts(){
    MemoryFlash flash;
    SectorStorage disk(flash,SectorStorageKind::clock),alerts(flash,SectorStorageKind::alerts);
    assert(disk.probe()&&alerts.probe()&&!disk.blocked()&&!alerts.blocked());
    Settings s;
    assert(loadSettings(disk,s)==SettingsLoadResult::empty);
    assert(saveSettings(disk,candidate(1)));
    assert(flash.erases==0);
    expectLoaded(disk,1);
    assert(saveSettings(disk,candidate(2)));
    expectLoaded(disk,2);
    const unsigned before=flash.erases;
    assert(saveSettings(disk,candidate(3)));
    assert(flash.erases==before+1);
    expectLoaded(disk,3);
    uint8_t savedClock[2*sectorStorageSectorSize];
    memcpy(savedClock,flash.bytes(),sizeof savedClock);
    AlertSettings a; a.alerts.alarms[0].minuteOfDay=50; assert(a.leds.set(0,12,34,56));
    assert(saveAlertSettings(alerts,a));
    AlertSettings loaded;assert(loadAlertSettings(alerts,loaded)==SettingsLoadResult::loaded);
    assert(loaded.alerts.alarms[0].minuteOfDay==50&&loaded.leds.color(0).blue==56);
    assert(!memcmp(savedClock,flash.bytes(),sizeof savedClock));
    for(unsigned i=0;i<4;++i)assert(flash.paddingErased(i));
    assert(memcmp(flash.bytes()+owner,flash.bytes()+sectorStorageSectorSize+owner,16));
    // Alert schema v1 used 74 bytes; v2 adds speakHour in the old zero padding.
    if (alertSettingsVersion==2) {
        auto legacy=flash.bytes()+2*sectorStorageSectorSize;
        legacy[4]=1;legacy[5]=0;legacy[6]=74;legacy[7]=0;legacy[86]=0;fixCrc(legacy);
        SectorStorage migrated(flash,SectorStorageKind::alerts);
        assert(migrated.probe()&&!migrated.blocked());
        assert(loadAlertSettings(migrated,loaded)==SettingsLoadResult::loaded);
        assert(loaded.alerts.alarms[0].minuteOfDay==50);
        loaded.alerts.alarms[0].minuteOfDay=60;
        assert(saveAlertSettings(migrated,loaded));
        assert(loadAlertSettings(migrated,loaded)==SettingsLoadResult::loaded);
        assert(loaded.alerts.alarms[0].minuteOfDay==60);
    }
}
void testUnsafeAndReadOnly(){
    MemoryFlash flash;SectorStorage disk(flash,SectorStorageKind::clock);
    assert(disk.probe()&&saveSettings(disk,candidate(2))&&saveSettings(disk,candidate(3)));
    MemoryFlash padding=flash;
    SectorStorage guarded(padding,SectorStorageKind::clock);
    assert(guarded.probe());
    padding.bytes()[sectorStorageSectorSize+1000]=0; // Appears after probe, in partner's non-record area.
    unsigned erased=padding.erases,written=padding.writes;
    assert(!saveSettings(guarded,candidate(4))&&guarded.blocked());
    assert(padding.erases==erased&&padding.writes==written&&padding.bytes()[sectorStorageSectorSize+1000]==0);
    expectLoaded(guarded,2); // The safe copy can still be read.
    assert(!guarded.erase(0));
    MemoryFlash corrupted=flash;
    corrupted.bytes()[sectorStorageSectorSize+20]^=1;
    SectorStorage crc(corrupted,SectorStorageKind::clock);
    assert(crc.probe()&&crc.blocked());expectLoaded(crc,2);
    assert(!saveSettings(crc,candidate(5)));
    MemoryFlash unreadable=flash;unreadable.unreadable=0;
    SectorStorage io(unreadable,SectorStorageKind::clock);
    assert(io.probe()&&io.blocked());expectLoaded(io,3);assert(!io.erase(1));
    MemoryFlash unknown=flash;
    auto newer=unknown.bytes()+sectorStorageSectorSize; newer[4]=3;newer[5]=0;fixCrc(newer);
    SectorStorage future(unknown,SectorStorageKind::clock);
    assert(future.probe()&&future.blocked());Settings result;
    assert(loadSettings(future,result)==SettingsLoadResult::unsupported);
    MemoryFlash foreign;
    foreign.bytes()[0]=0x23; // No ownership marker.
    SectorStorage unsafe(foreign,SectorStorageKind::clock);
    assert(unsafe.probe()&&!unsafe.blocked()&&unsafe.selectedBank()==1);
    assert(unsafe.slotState(0,0)==SectorSlotState::foreign);
    assert(!foreign.erases&&!foreign.writes&&foreign.bytes()[0]==0x23);
    // Even an otherwise valid logical record is not silently claimed from unknown flash.
    memcpy(foreign.bytes(),flash.bytes(),settingsSlotSize);
    SectorStorage noOwner(foreign,SectorStorageKind::clock);
    assert(noOwner.probe()&&noOwner.blocked()&&!noOwner.erase(0));
    // Copy an owner marker to a different address: address binding prevents adopting it.
    memcpy(foreign.bytes()+owner,flash.bytes()+sectorStorageSectorSize+owner,16);
    SectorStorage wrongOwner(foreign,SectorStorageKind::clock);
    assert(wrongOwner.probe()&&wrongOwner.blocked());
}
// Third HV1.0 trial reported foreign in all eight slots. Simulate the
// classification, not the unknown bytes of the actual device.
void testBothBanksForeign(){
    MemoryFlash flash;
    memset(flash.bytes(),0,total);
    SectorStorage clock(flash,SectorStorageKind::clock), alerts(flash,SectorStorageKind::alerts);
    SectorStorage* devices[]={&clock,&alerts};
    for(auto* disk : devices){
        assert(!disk->probe()&&disk->geometryOk()&&disk->blocked());
        for(unsigned bank=0;bank<sectorStorageFallbackBank;++bank)
            for(unsigned slot=0;slot<2;++slot)
                assert(disk->slotState(bank,slot)==SectorSlotState::foreign);
        assert(disk->selectedBank()==255 && disk->blankPairCount()==0);
        assert(!disk->erase(0)&&!disk->erase(1));
    }
    AlertSettings a;
    assert(!saveSettings(clock,candidate(2))&&!saveAlertSettings(alerts,a));
    assert(!flash.erases&&!flash.writes);
}
void testExtendedBanks(){
    MemoryFlash flash;
    memset(flash.bytes(),0,8*sectorStorageSectorSize);
    // Disjoint candidate ranges, selecting an empty pair even at the last bank.
    for (unsigned bank=2;bank<63;++bank) flash.bytes()[4*bank*sectorStorageSectorSize]=0;
    SectorStorage clock(flash,SectorStorageKind::clock), alerts(flash,SectorStorageKind::alerts);
    assert(clock.probe()&&alerts.probe());
    assert(clock.selectedBank()==63&&clock.blankPairCount()==1);
    assert(alerts.selectedBank()==2&&alerts.blankPairCount()==62);
    assert(clock.slotAddress(63,1)==0x1fd000&&alerts.slotAddress(63,1)==0x1ff000);
    assert(!flash.writes&&!flash.erases);
    assert(saveSettings(clock,candidate(7)));
    AlertSettings a; assert(saveAlertSettings(alerts,a));
    memset(flash.bytes(),0xff,8*sectorStorageSectorSize);
    SectorStorage reboot(flash,SectorStorageKind::clock);
    assert(reboot.probe()&&reboot.selectedBank()==63&&!reboot.blocked());
    expectLoaded(reboot,7);
    // A read error in an otherwise irrelevant last bank blocks this kind only.
    flash.unreadable=253;
    SectorStorage guarded(flash,SectorStorageKind::clock), independent(flash,SectorStorageKind::alerts);
    assert(guarded.probe()&&guarded.blocked());expectLoaded(guarded,7);
    assert(independent.probe()&&!independent.blocked());
}
void testFallbackBank(){
    MemoryFlash flash;
    memset(flash.bytes(),0,total);
    flash.profile.sketchBytes=sectorStorageFallbackBase;
    SectorStorage clock(flash,SectorStorageKind::clock), alerts(flash,SectorStorageKind::alerts);
    assert(clock.probe()&&alerts.probe()&&clock.selectedBank()==sectorStorageFallbackBank&&alerts.selectedBank()==sectorStorageFallbackBank);
    assert(clock.slotAddress(sectorStorageFallbackBank,0)==sectorStorageFallbackBase);
    assert(alerts.slotAddress(sectorStorageFallbackBank,1)==0x7f000);
    assert(saveSettings(clock,candidate(7))); AlertSettings a;assert(saveAlertSettings(alerts,a));
    memset(flash.bytes(),0xff,4*sectorStorageSectorSize);
    SectorStorage reboot(flash,SectorStorageKind::clock);
    assert(reboot.probe()&&reboot.selectedBank()==sectorStorageFallbackBank);expectLoaded(reboot,7);
    flash.profile.sketchBytes=sectorStorageFallbackBase+1;
    SectorStorage unavailable(flash,SectorStorageKind::clock);
    assert(unavailable.probe()&&unavailable.selectedBank()==0);
    assert(unavailable.slotState(sectorStorageFallbackBank,0)==SectorSlotState::unchecked);
}
void testAlternateBank(){
    MemoryFlash flash;
    memset(flash.bytes(),0,4*sectorStorageSectorSize); // Foreign data in all primary sectors, including their ends.
    SectorStorage clock(flash,SectorStorageKind::clock), alerts(flash,SectorStorageKind::alerts);
    assert(clock.probe()&&alerts.probe()&&!clock.blocked()&&!alerts.blocked());
    assert(clock.selectedBank()==1&&alerts.selectedBank()==1);
    assert(clock.slotState(0,0)==SectorSlotState::foreign&&alerts.slotState(0,1)==SectorSlotState::foreign);
    assert(clock.slotAddress(1,0)==sectorStorageAltBase&&alerts.slotAddress(1,0)==sectorStorageAltBase+2*sectorStorageSectorSize);
    assert(saveSettings(clock,candidate(2))&&saveSettings(clock,candidate(3)));
    AlertSettings a; a.alerts.alarms[0].minuteOfDay=50;
    assert(saveAlertSettings(alerts,a));
    for(size_t i=0;i<4*sectorStorageSectorSize;++i)assert(flash.bytes()[i]==0);
    SectorStorage reboot(flash,SectorStorageKind::clock);
    assert(reboot.probe()&&!reboot.blocked()&&reboot.selectedBank()==1);expectLoaded(reboot,3);
    memset(flash.bytes(),0xff,4*sectorStorageSectorSize); // Alternate ownership survives later primary erasure.
    SectorStorage erasedPrimary(flash,SectorStorageKind::clock);
    assert(erasedPrimary.probe()&&!erasedPrimary.blocked()&&erasedPrimary.selectedBank()==1);
    expectLoaded(erasedPrimary,3); assert(saveSettings(erasedPrimary,candidate(4)));
    for(size_t i=0;i<4*sectorStorageSectorSize;++i)assert(flash.bytes()[i]==0xff);
    // The alternate bank is already owned on both slots. A transient I/O failure
    // during the mutation's selection guard must stop even if its other slot is valid.
    flash.oneReadFailure=4;
    const unsigned previousWrites=flash.writes, previousErases=flash.erases;
    assert(!erasedPrimary.erase(0)&&erasedPrimary.blocked());
    assert(erasedPrimary.slotState(1,0)==SectorSlotState::ioError);
    assert(flash.writes==previousWrites&&flash.erases==previousErases);

    MemoryFlash primary;
    SectorStorage old(primary,SectorStorageKind::clock);
    assert(old.probe()&&saveSettings(old,candidate(1)));
    memcpy(flash.bytes(),primary.bytes(),2*sectorStorageSectorSize);
    SectorStorage conflict(flash,SectorStorageKind::clock);
    assert(conflict.probe()&&conflict.blocked()&&conflict.selectedBank()==0);
    expectLoaded(conflict,1);
    const unsigned before=flash.writes;
    assert(!saveSettings(conflict,candidate(5))&&flash.writes==before);

    MemoryFlash stranded;
    memset(stranded.bytes(),0,2*sectorStorageSectorSize);
    SectorStorage fallback(stranded,SectorStorageKind::clock);
    assert(fallback.probe()&&saveSettings(fallback,candidate(6))&&saveSettings(fallback,candidate(7)));
    stranded.bytes()[5*sectorStorageSectorSize+20]^=1;
    SectorStorage readOnly(stranded,SectorStorageKind::clock);
    assert(readOnly.probe()&&readOnly.blocked()&&readOnly.selectedBank()==1);
    expectLoaded(readOnly,6);
    assert(readOnly.slotState(1,1)==SectorSlotState::ambiguous);
}
void testAlternativeGuards(){
    MemoryFlash f;
    f.bytes()[0]=0;
    f.oneReadFailure=1;
    SectorStorage io(f,SectorStorageKind::clock);
    assert(!io.probe()&&io.blocked()&&io.selectedBank()==0);
    assert(io.slotState(0,1)==SectorSlotState::ioError);
    assert(!io.erase(0)&&!f.writes&&!f.erases);
    assert(io.probe()&&io.blocked()&&io.slotState(0,1)==SectorSlotState::ioError);
    f.oneReadFailure=4;
    SectorStorage altIO(f,SectorStorageKind::clock);
    assert(altIO.probe()&&altIO.blocked()&&altIO.selectedBank()==1);
    assert(altIO.slotState(1,0)==SectorSlotState::ioError);
    assert(!altIO.erase(1)&&!f.writes&&!f.erases);
    MemoryFlash torn;
    torn.bytes()[0]=0;
    torn.bytes()[sectorStorageSectorSize+owner]='I'; // Possible interrupted own marker.
    SectorStorage ambiguous(torn,SectorStorageKind::clock);
    assert(!ambiguous.probe()&&ambiguous.blocked()&&ambiguous.selectedBank()==0);
    assert(ambiguous.slotState(0,1)==SectorSlotState::ambiguous);
    assert(!ambiguous.erase(0)&&!torn.erases&&!torn.writes);
    MemoryFlash peer;
    SectorStorage ownerBank(peer,SectorStorageKind::clock);
    assert(ownerBank.probe()&&saveSettings(ownerBank,candidate(2)));
    peer.bytes()[sectorStorageSectorSize]=0;
    auto newer=peer.bytes();newer[4]=3;newer[5]=0;fixCrc(newer);
    SectorStorage future(peer,SectorStorageKind::clock);
    assert(future.probe()&&future.blocked()&&future.selectedBank()==0);
    assert(future.slotState(0,0)==SectorSlotState::future);
    assert(!future.erase(1));
    peer.bytes()[20]^=1;
    SectorStorage damaged(peer,SectorStorageKind::clock);
    assert(!damaged.probe()&&damaged.blocked()&&damaged.selectedBank()==0);
    assert(damaged.slotState(0,0)==SectorSlotState::ambiguous);
}
void testFirstWriteCuts(){
    // First claim 16 B marker + 316 byte data + 4 byte logical commit.
    for(size_t cut=0;cut<16+settingsSlotSize;++cut){
        MemoryFlash flash;flash.budget=cut;
        SectorStorage disk(flash,SectorStorageKind::clock);
        assert(disk.probe()&&!saveSettings(disk,candidate(6))&&disk.blocked());
        flash.budget=SIZE_MAX;
        const unsigned before=flash.writes;
        assert(!saveSettings(disk,candidate(6))&&flash.writes==before); // sticky in this boot
        SectorStorage rebooted(flash,SectorStorageKind::clock);
        assert(rebooted.probe());
        if(cut>0&&cut<16){
            // Incomplete provenance could be foreign data. No erasure or repair.
            if(rebooted.blocked())assert(!saveSettings(rebooted,candidate(6))&&flash.writes==before);
            else { // An erased byte at the end of the exact ownership marker can already match.
                assert(saveSettings(rebooted,candidate(6)));expectLoaded(rebooted,6);
            }
        }else{
            assert(!rebooted.blocked());Settings empty;
            assert(loadSettings(rebooted,empty)==SettingsLoadResult::empty);
            assert(saveSettings(rebooted,candidate(6)));expectLoaded(rebooted,6);
        }
    }
}
void testOverwriteCuts(){
    MemoryFlash base;SectorStorage original(base,SectorStorageKind::clock);
    assert(original.probe()&&saveSettings(original,candidate(3))&&saveSettings(original,candidate(4)));
    const size_t cuts[]={0,1,16,128,312,316,320,4079,4080,4081,4095,4096,4097,4112,4113,4300,4418,4431};
    for(size_t cut:cuts){
        MemoryFlash powerLoss=base;
        SectorStorage disk(powerLoss,SectorStorageKind::clock);
        assert(disk.probe());powerLoss.budget=cut;
        assert(!saveSettings(disk,candidate(5))&&disk.blocked());
        powerLoss.budget=SIZE_MAX;
        SectorStorage rebooted(powerLoss,SectorStorageKind::clock);
        assert(rebooted.probe());expectLoaded(rebooted,4);
        if(!rebooted.blocked()){assert(saveSettings(rebooted,candidate(5)));expectLoaded(rebooted,5);}
        else assert(!saveSettings(rebooted,candidate(5)));
    }
}
void testVerificationFailure(){
    MemoryFlash flash;
    SectorStorage disk(flash,SectorStorageKind::clock);
    assert(disk.probe());
    flash.corruptWrite=true;
    assert(!saveSettings(disk,candidate(7))&&disk.blocked());
    const unsigned before=flash.writes;
    flash.corruptWrite=false;
    assert(!saveSettings(disk,candidate(7))&&flash.writes==before);
    SectorStorage reopened(flash,SectorStorageKind::clock);
    assert(reopened.probe()&&reopened.blocked());
    assert(!reopened.erase(0)); // corrupted ownership marker must never be repaired by erasing it
}
void testGuardedWrites(){
    MemoryFlash flash;SectorStorage disk(flash,SectorStorageKind::clock);
    assert(disk.probe());alignas(uint32_t) uint8_t data[320]={};
    assert(!disk.write(0,0,data,316)&&disk.blocked()&&!flash.writes);
    SectorStorage claimed(flash,SectorStorageKind::clock);assert(claimed.probe()&&claimed.erase(0));
    const unsigned before=flash.writes;
    assert(!claimed.write(0,320,data,4)&&claimed.blocked()&&flash.writes==before);
    // Inspection after preparation detects foreign data before making the logical body write.
    SectorStorage modified(flash,SectorStorageKind::clock);assert(modified.probe()&&modified.erase(0));
    flash.bytes()[1000]=0xfe;
    assert(!modified.write(0,0,data,316)&&modified.blocked()&&flash.writes==before);
}
void testRtcRestart(){
    MemoryFlash flash;
    SectorStorage disk(flash,SectorStorageKind::clock);
    Settings s;
    assert(disk.probe());
    distrustCalendar(s,RtcEvidence::pending);
    assert(saveSettings(disk,s));
    CalendarSample sample;
    sample.legacy=true;
    sample.civil={2026,1,1,13,0,0};
    assert(selectCalendar(s,sample,RtcBasis::local,RtcEvidence::manual)==RtcReadResult::ok);
    flash.budget=200;
    assert(!saveSettings(disk,s));
    flash.budget=SIZE_MAX;
    SectorStorage interrupted(flash,SectorStorageKind::clock);
    Settings loaded;
    assert(interrupted.probe()&&loadSettings(interrupted,loaded)==SettingsLoadResult::loaded);
    EpochSeconds utc;
    assert(loaded.rtcEvidence==RtcEvidence::pending);
    assert(calendarUtc(loaded,sample,utc)==RtcReadResult::unknownBasis);
    assert(toEpoch(sample.civil,utc)&&!compareCalendar(loaded,sample,utc-3600));
    assert(saveSettings(interrupted,s));
    SectorStorage reboot(flash,SectorStorageKind::clock);
    assert(reboot.probe()&&loadSettings(reboot,loaded)==SettingsLoadResult::loaded);
    sample.civil={2026,7,1,13,0,0};
    CivilTime local;
    assert(calendarUtc(loaded,sample,utc)==RtcReadResult::ok);
    assert(utcToLocal(utc,loaded.zone,local)&&local.hour==14);
}
}
int main(){testRtcRestart();testGeometry();testSettingsAndAlerts();testUnsafeAndReadOnly();testBothBanksForeign();testExtendedBanks();testFallbackBank();testAlternateBank();testAlternativeGuards();testFirstWriteCuts();testOverwriteCuts();testVerificationFailure();testGuardedWrites();}
