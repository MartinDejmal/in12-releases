#pragma once
#include "settings.h"

#ifdef IN12_LAB_LITTLEFS
#include <LittleFS.h>
#include <cstring>

namespace in12 {
// Only explicitly provisioned files on a dedicated test FS are ever writable.
// Never create, resize, repair or format a volume based on a mount failure.
class LabStorage final : public SettingsStorage {
    const bool alerts;
    const char* path(unsigned slot) const {
        if (alerts) return slot == 0 ? "/in12-alert-a.dat" : "/in12-alert-b.dat";
        return slot == 0 ? "/in12-test-a.dat" : "/in12-test-b.dat";
    }
    static bool bounds(unsigned slot, size_t offset, size_t size) {
        return slot < settingsSlotCount && offset <= settingsSlotSize && size <= settingsSlotSize-offset;
    }
public:
    explicit LabStorage(bool forAlerts=false) : alerts(forAlerts) {}
    bool mount() {
        if (!LittleFS.setConfig(LittleFSConfig(false)) || !LittleFS.begin()) return false;
        auto flag = LittleFS.open("/in12-test-volume","r");
        constexpr char magic[] = "IN12-LAB-V1";
        char buffer[sizeof(magic)] = {};
        if (!flag || flag.size() != sizeof(magic)-1 ||
            flag.read(reinterpret_cast<uint8_t*>(buffer),sizeof(magic)-1) != sizeof(magic)-1 ||
            memcmp(buffer,magic,sizeof(magic))) return false;
        return ready();
    }
    bool ready() const {
        for (unsigned i=0;i<settingsSlotCount;++i) {
            auto f = LittleFS.open(path(i),"r");
            if (!f || f.size()!=settingsSlotSize) return false;
        }
        return true;
    }
    bool read(unsigned i, size_t off, uint8_t* data, size_t size) override {
        if (!bounds(i,off,size)) return false;
        auto f = LittleFS.open(path(i),"r");
        return f && f.size()==settingsSlotSize && f.seek(off,SeekSet) && f.read(data,size)==int(size);
    }
    bool erase(unsigned i) override {
        uint8_t blank[settingsSlotSize];
        memset(blank,0xff,sizeof(blank));
        return write(i,0,blank,sizeof(blank));
    }
    bool write(unsigned i, size_t off, const uint8_t* data, size_t size) override {
        if (!bounds(i,off,size)) return false;
        auto f = LittleFS.open(path(i),"r+");
        if (!f || f.size()!=settingsSlotSize || !f.seek(off,SeekSet) || f.write(data,size)!=size)
            return false;
        f.flush();
        const bool ok = !f.getWriteError();
        f.close();
        return ok;
    }
    bool flush(unsigned) override { return true; } // Every write closes the handle. Caller reads back.
};
}
#endif
