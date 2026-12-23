#pragma once
#include "device_keys.h"
namespace in12 {
struct KeySector {
    bool compatible() const {
        const auto size=ESP.getSketchSize();
        return size>=0x1020 && size<=compactImageLimit && ESP.getFlashChipRealSize()==0x400000 &&
            ESP.getFlashChipSize()==0x400000 && FS_PHYS_ADDR==0x300000 &&
            ESP.getFlashChipMode()==FM_DIO && ESP.getFlashChipSpeed()==40000000;
    }
    bool read(unsigned offset,uint8_t* buf,size_t n) {
        return offset<=4096 && n<=4096-offset && ESP.flashRead(compactImageLimit+offset,buf,n);
    }
    bool randomBytes(uint8_t* buf,size_t n) { return os_get_random(buf,n)==0; }
    bool write(const uint8_t* buf,size_t n) {
        return n==40 && ESP.flashWrite(compactImageLimit,buf,n);
    }
};
}
