#pragma once
#include <Arduino.h>
#include <flash_hal.h>
#include "sector_storage.h"

namespace in12 {
class EspSectorFlash final : public SectorFlash {
public:
    bool geometry(FlashGeometry& out) override {
        out = {ESP.getFlashChipRealSize(),ESP.getFlashChipSize(),FS_PHYS_ADDR,ESP.getSketchSize(),
               ESP.getFlashChipMode()==FM_DIO && ESP.getFlashChipSpeed()==40000000u};
        return true;
    }
    bool read(uint32_t address,uint8_t* data,size_t size) override {
        return allowed(address,size) && data && ESP.flashRead(address,data,size);
    }
    bool write(uint32_t address,const uint8_t* data,size_t size) override {
        return allowed(address,size) && data && ESP.flashWrite(address,data,size);
    }
    bool eraseSector(uint32_t number) override {
        return number<0x400000/sectorStorageSectorSize &&
               allowed(number*sectorStorageSectorSize,sectorStorageSectorSize) && ESP.flashEraseSector(number);
    }
    void cooperate() override { yield(); }
private:
    static bool allowed(uint32_t address,size_t size) {
        // Requests are aligned by the portable adapter; independently constrain the physical range of the candidate banks.
        const bool regular = address>=sectorStorageBase && address<sectorStorageEnd && size<=sectorStorageEnd-address;
        const bool fallback = address>=sectorStorageFallbackBase && address<sectorStorageFallbackEnd &&
            size<=sectorStorageFallbackEnd-address && ESP.getSketchSize()<=sectorStorageFallbackBase;
        return (regular || fallback) && size && !(address&3u) && !(size&3u);
    }
};
}
