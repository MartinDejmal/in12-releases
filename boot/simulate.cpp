// Run the actual boot code with the final private artifact, replacing only ROM I/O and jump.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdint>
#define IN12_ROM_MOCK
#define main loader_entry
#include "loader.c"
#undef main

static unsigned char flash[0x400000], initial[sizeof flash], legacy[LEGACY_SIZE];
static unsigned char lab[OTA_MAX_SIZE];
static unsigned labSize;
static const unsigned char *expected = legacy;
static unsigned expectedSize = LEGACY_SIZE;
static bool ota = false;
static bool restored = false;
static bool resetReturns = false;
static unsigned resetCalls, watchdogCalls;
static char uart;
static int interrupted = -1;
static unsigned erases, loaded;
static bool failRamRead = false;
static unsigned char iram[0xc000], dram[0x14000];
enum BootOutcome { Application, Reset };
void mock_application_jump(uint32_t entry) {
    ImageHeader image;
    memcpy(&image, flash + ACTIVE_START, sizeof image);
    assert(entry == image.entry);
    unsigned offset = ACTIVE_START + sizeof image, ramSegments = 0;
    for (unsigned i = 0; i < image.segments; ++i) {
        SegmentHeader segment;
        memcpy(&segment, flash + offset, sizeof segment);
        offset += sizeof segment;
        if (segment.address >= 0x40100000 && segment.address < 0x4010c000) {
            assert(!memcmp(iram + segment.address - 0x40100000, flash + offset, segment.size));
            ++ramSegments;
        } else if (segment.address >= 0x3ffe8000 && segment.address < 0x3fffc000) {
            assert(!memcmp(dram + segment.address - 0x3ffe8000, flash + offset, segment.size));
            ++ramSegments;
        }
        offset += segment.size;
    }
    assert(loaded == ramSegments);
    throw Application;
}
void ets_wdt_enable() { ++watchdogCalls; }
void ets_putc(char c) { uart = c; }
void software_reset() {
    assert(!watchdogCalls && uart == '!');
    ++resetCalls;
    if (!resetReturns) throw Reset;
}
void mock_reset_wait() {
    assert(resetReturns && resetCalls == 1 && watchdogCalls == 1 && reset_register == 0x80000005u);
    throw Reset;
}
int SPIRead(uint32_t address, void* dest, size_t length) {
    assert(address + length <= sizeof flash);
    uintptr_t target = reinterpret_cast<uintptr_t>(dest);
    if ((target >= 0x40100000 && target < 0x4010c000) ||
        (target >= 0x3ffe8000 && target < 0x3fffc000)) {
        if (failRamRead) return 1;
        unsigned char *ram = target >= 0x40100000 ? iram : dram;
        uint32_t base = target >= 0x40100000 ? 0x40100000 : 0x3ffe8000;
        assert(target - base + length <= (target >= 0x40100000 ? sizeof iram : sizeof dram));
        memcpy(ram + target - base, flash + address, length);
        ++loaded;
        return 0;
    }
    memcpy(dest,flash+address,length);
    return 0;
}
int SPIEraseSector(uint32_t index) {
    assert(index <= (expectedSize-1)/4096);
    if (ota) {
        uint32_t confirmation;
        memcpy(&confirmation, flash+JOURNAL+12, sizeof confirmation);
        assert(confirmation == TRIAL_CONFIRM_VALUE && flash[JOURNAL+16]==255);
    } else assert(flash[JOURNAL+16]==0);
    // The newly written stock bootloader is the final sector of any copy.
    if (!index) assert(!memcmp(flash+4096,expected+4096,expectedSize-4096));
    memset(flash+index*4096,0xff,4096);
    ++erases;
    return 0;
}
int SPIWrite(uint32_t address, void* data, size_t length) {
    assert((address>=JOURNAL && address+length<=JOURNAL+20 && length==4) ||
           (address<expectedSize && length==4096 && (ota || flash[JOURNAL+16]==0)));
    const bool fail=interrupted==int(address);
    for(size_t i=0;i<(fail ? length/2 : length);i++)
        flash[address+i]&=static_cast<uint8_t*>(data)[i];
    memset(data,0,length);
    return fail;
}
static constexpr int FM_DIO=2;
static struct {
    unsigned getFlashChipRealSize() { return 0x400000; }
    unsigned getFlashChipSize() { return 0x400000; }
    int getFlashChipMode() { return FM_DIO; }
    unsigned getFlashChipSpeed() { return 40000000; }
    bool flashRead(uint32_t a,uint32_t* b,size_t n) { return !SPIRead(a,b,n); }
    bool flashWrite(uint32_t a,uint32_t* b,size_t n) { return !SPIWrite(a,b,n); }
} ESP;
#include "../src/trial_app.h"

static void readImage(const char *file,unsigned char *buffer,size_t length) {
    FILE *f=fopen(file,"rb");
    assert(f && fread(buffer,1,length,f)==length && fgetc(f)==EOF);
    fclose(f);
}
static bool boot() {
    trialConfirmed=trialArmed=false;
    loaded=0;
    memset(iram, 0x55, sizeof iram);
    memset(dram, 0x55, sizeof dram);
    resetCalls=watchdogCalls=0;
    uart=0;
    reset_register=5;
    restored=false;
    try {
        loader_entry();
    } catch (BootOutcome outcome) {
        if (outcome == Application) {
            assert(!resetCalls && !watchdogCalls && (!uart || uart=='R') && reset_register==5);
            restored=uart=='R';
            return true;
        }
        assert(resetCalls==1 && watchdogCalls==unsigned(resetReturns));
        assert(reset_register==(resetReturns ? 0x80000005u : 5u));
        assert(uart=='!');
        return false;
    }
    assert(false && "Loader returned without reset or application jump");
    return false;
}
static void checkLegacy() {
    assert(restored && loaded==3 && !resetCalls);
    assert(!memcmp(flash,legacy,LEGACY_SIZE));
    assert(!memcmp(flash+0x80000,initial+0x80000,JOURNAL-0x80000));
    assert(!rtc_command[0] && !rtc_command[31]);
}
int main() {
    readImage("IN12-I2e.trial",initial,JOURNAL+4096);
    readImage("../I2c/IN12-SV1.2.bin",legacy,sizeof legacy);
    assert(!memcmp(initial+0x80000,legacy,sizeof legacy));
    memcpy(flash,initial,sizeof flash);
    assert(trialDirectEntry() && !beginTrial());
    flash[JOURNAL]=0x7f; // torn first attempt, second must still be confirmable
    assert(boot() && !trialDirectEntry() && beginTrial() && confirmTrial());
    flash[0x1010]^=1;
    assert(boot());
    checkLegacy();
    memcpy(flash,initial,sizeof flash);
    flash[0x1014]^=1;
    resetReturns=true;
    assert(boot());
    checkLegacy();
    resetReturns=false;
    // A failed segment read must never transfer control, even after verified restoration.
    memcpy(flash,initial,sizeof flash);
    flash[0x1014]^=1;
    failRamRead=true;
    assert(!boot() && !loaded && resetCalls==1 && !restored);
    failRamRead=false;
    assert(!memcmp(flash,legacy,LEGACY_SIZE));
    assert(!rtc_command[0] && !rtc_command[31]);
    erases=0;
    memcpy(flash,initial,sizeof flash);
    for (int i=0;i<3;i++) assert(boot() && loaded==4 && !erases);
    assert(boot());
    checkLegacy();
    memcpy(flash,initial,sizeof flash);
    assert(boot() && beginTrial() && !trialConfirmed && confirmTrial());
    for (int i=0;i<5;i++) assert(boot() && loaded==4 && beginTrial() && trialConfirmed);
    flash[0x3000]^=1;
    assert(boot());
    checkLegacy();
    memcpy(flash,initial,sizeof flash);
    flash[0x81000]^=1;
    unsigned before=erases;
    resetReturns=true;
    assert(!boot() && erases==before && flash[JOURNAL]==255);
    resetReturns=false;
    memcpy(flash,initial,sizeof flash);
    assert(boot() && beginTrial());
    interrupted=JOURNAL+12;
    assert(!confirmTrial());
    interrupted=-1;
    assert(boot() && boot() && boot());
    checkLegacy();
    // Force a torn write at every restored sector, including the final partial extent.
    for(unsigned pos=4096;pos<LEGACY_SIZE;pos+=4096) {
        memcpy(flash,initial,sizeof flash);
        memset(flash+4096,0,LEGACY_SIZE-4096);
        flash[pos]=legacy[pos]^1;
        interrupted=pos;
        assert(!boot() && !loaded);
        interrupted=-1;
        assert(boot());
        checkLegacy();
    }
    memcpy(flash,initial,sizeof flash);
    flash[TRIAL_BACKUP_START]^=1;
    before=erases;
    assert(!boot() && erases==before && flash[JOURNAL]==255);

    FILE *f=fopen("../../.pio/build/in12-lab/firmware.bin","rb");
    assert(f);
    labSize=fread(lab,1,sizeof lab,f);
    assert(labSize>4096 && fgetc(f)==EOF);
    fclose(f);
    // Successful OTA to either stock image. Stage and journal are independent.
    for (unsigned target=0; target<2; ++target) {
        expected = target ? lab : legacy;
        expectedSize = target ? labSize : LEGACY_SIZE;
        const unsigned source=STAGING_END-((expectedSize+4095u)&~4095u);
        memcpy(flash,initial,sizeof flash);
        memcpy(flash+source,expected,expectedSize);
        memset(rtc_command,0,sizeof rtc_command);
        rtc_command[0]=0xeb001000u;
        rtc_command[1]=1;
        rtc_command[2]=source;
        rtc_command[4]=expectedSize;
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        before=erases;
        // A pending update cannot bypass trial confirmation.
        assert(boot() && loaded==4 && !restored && erases==before);
        assert(!rtc_command[0] && !rtc_command[31]);
        assert(beginTrial() && confirmTrial());
        assert(boot() && loaded==4 && !restored && erases==before);
        ota=true;
        rtc_command[0]=0xeb001000u;
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        flash[source+4096]^=1;
        assert(boot() && loaded==4 && !restored && erases==before);
        flash[source+4096]^=1;
        rtc_command[0]=0xeb001000u;
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        rtc_command[31]^=1;
        assert(boot() && loaded==4 && !restored && erases==before);
        rtc_command[0]=0xeb001000u;
        rtc_command[3]=4096; // Attempts to write at a different destination.
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        assert(boot() && loaded==4 && !restored && erases==before);
        rtc_command[3]=0;
        rtc_command[0]=0xeb001000u;
        rtc_command[2]=source-4096;
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        assert(boot() && loaded==4 && !restored && erases==before);
        rtc_command[2]=source;
        // A syntactically valid command outside the reserved application extent is rejected.
        rtc_command[0]=0xeb001000u;
        rtc_command[4]=OTA_MAX_SIZE+16;
        rtc_command[2]=STAGING_END-((rtc_command[4]+4095u)&~4095u);
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        uint32_t rejectedSource, rejectedSize;
        assert(!read_ota_command(&rejectedSource,&rejectedSize));
        assert(boot() && loaded==4 && !restored && erases==before);
        rtc_command[2]=source;
        rtc_command[4]=expectedSize;
        if (target) {
            // Correct Arduino CRC is insufficient without the in12-lab marker.
            const char marker[]="IN12-HV1.0-LOCAL-I1-LAB-4M1M";
            for (unsigned i=4096; i+sizeof marker<expectedSize; ++i)
                if (!memcmp(flash+source+i,marker,sizeof marker)) flash[source+i]^=1;
            memset(flash+source+0x1010,0,8);
            const uint32_t crc=core_crc(0xffffffffu,flash+source,expectedSize);
            memcpy(flash+source+0x1010,&expectedSize,4);
            memcpy(flash+source+0x1014,&crc,4);
            rtc_command[0]=0xeb001000u;
            rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
            assert(boot() && loaded==4 && !restored && erases==before);
            memcpy(flash+source,expected,expectedSize);
        }
        rtc_command[0]=0xeb001000u;
        rtc_command[31]=core_crc(0xffffffffu,(const uint8_t *)rtc_command,124);
        assert(boot() && restored && loaded==(target ? 4u : 3u) && !resetCalls);
        assert(!memcmp(flash,expected,expectedSize));
        assert(!memcmp(flash+TRIAL_BACKUP_START,initial+TRIAL_BACKUP_START,JOURNAL-TRIAL_BACKUP_START));
        assert(!rtc_command[0] && !rtc_command[31]);
        ota=false;
    }
    puts("OK trial, confirmation, damaged app/backup, partial confirmation, 121 interrupted sectors, exact SV1.2 with original eboot, OTA lab and SV1.2, direct application handoff after verified stock restore/OTA, ROM reset on failure");
}
