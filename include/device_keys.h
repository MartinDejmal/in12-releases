#pragma once
#include <stdint.h>
#include <string.h>
#include "update_plan.h"

namespace in12 {
// One write to an entirely erased sector. Never erase, repair or replace.
class DeviceKeys {
    struct Record {
        uint8_t tag[8], data[28];
        uint32_t crc;
    };
    static_assert(sizeof(Record)==40,"record ABI");
    Record record_{};
    bool ready_=false;
    static uint32_t checksum(const Record& r) {
        uint32_t crc=~0u;
        auto p=reinterpret_cast<const uint8_t*>(&r);
        for(unsigned i=0;i<36;i++) {
            crc^=p[i];
            for(int j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0xedb88320u:0);
        }
        return ~crc;
    }
    static bool valid(const Record& r) {
        if(memcmp(r.tag,"IN12KEY1",8) || r.crc!=checksum(r)) return false;
        for(unsigned i=1;i<sizeof r.data;i++) if(r.data[i]!=r.data[0]) return true;
        return false;
    }
    void hex(char* dest,unsigned start,unsigned n) const {
        static const char digits[]="0123456789abcdef";
        for(unsigned i=0;i<n;i++) {
            const auto v=record_.data[start+i];
            *dest++=digits[v>>4]; *dest++=digits[v&15];
        }
        *dest=0;
    }
public:
    bool ready() const { return ready_; }
    void key(char (&out)[33]) const { hex(out,0,16); }
    void password(char (&out)[21]) const { hex(out,16,10); }
    template<class Flash> bool begin(Flash& flash) {
        ready_=false;
        if(!flash.compatible()) return false;
        alignas(4) uint8_t buf[128];
        for(unsigned offset=0;offset<4096;offset+=sizeof buf) {
            if(!flash.read(offset,buf,sizeof buf)) return false;
            if(!offset) memcpy(&record_,buf,sizeof record_);
            for(unsigned i=offset?0:sizeof record_;i<sizeof buf;i++)
                if(buf[i]!=0xff) return false;
        }
        if(valid(record_)) return ready_=true;
        for(unsigned i=0;i<sizeof record_;i++)
            if(reinterpret_cast<const uint8_t*>(&record_)[i]!=0xff) return false;
        memcpy(record_.tag,"IN12KEY1",8);
        if(!flash.randomBytes(record_.data,sizeof record_.data)) return false;
        record_.crc=checksum(record_);
        if(!valid(record_) || !flash.write(reinterpret_cast<const uint8_t*>(&record_),sizeof record_)) return false;
        return ready_=flash.read(0,buf,sizeof record_) && !memcmp(buf,&record_,sizeof record_);
    }
};
}
