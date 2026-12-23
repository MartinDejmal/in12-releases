#include "device_keys.h"
#include <cassert>
using namespace in12;
struct Mock {
    uint8_t bytes[4096];
    int writes=0, salt=1;
    bool ok=true, rng=true, failRead=false, badWrite=false;
    Mock() { memset(bytes,255,sizeof bytes); }
    bool compatible() {return ok;}
    bool read(unsigned offset,uint8_t* out,size_t n) {
        if(failRead) return false;
        memcpy(out,bytes+offset,n);
        return true;
    }
    bool randomBytes(uint8_t* data,size_t n) {
        for(unsigned i=0;i<n;i++) data[i]=i+salt;
        return rng;
    }
    bool write(const uint8_t* data,size_t n) {
        writes++; memcpy(bytes,data,badWrite?8:n); return true;
    }
};
int main(){
    static_assert(compactImageLimit==0x7b000,"key sector");
    DeviceKeys first,next;
    Mock flash;
    assert(first.begin(flash) && first.ready() && flash.writes==1);
    char key[33],pass[21],other[33],p[21];
    first.key(key);first.password(pass);
    flash.rng=false;
    assert(next.begin(flash) && flash.writes==1);
    next.key(other);next.password(p);
    assert(!strcmp(key,other)&&!strcmp(pass,p)&&strlen(key)==32&&strlen(pass)==20);
    Mock different; different.salt=5;
    assert(next.begin(different));
    next.key(other);next.password(p);
    assert(strcmp(key,other)&&strcmp(pass,p));
    flash.bytes[10]^=1;
    assert(!next.begin(flash)&&!next.ready()&&flash.writes==1);
    Mock bad;bad.bytes[4095]=2;
    assert(!next.begin(bad)&&!bad.writes);
    bad=Mock();bad.ok=false;assert(!next.begin(bad)&&!bad.writes);
    bad=Mock();bad.failRead=true;assert(!next.begin(bad)&&!bad.writes);
    bad=Mock();bad.rng=false;assert(!next.begin(bad)&&!bad.writes);
    bad=Mock();bad.badWrite=true;
    assert(!next.begin(bad)&&!next.begin(bad)&&bad.writes==1);
}
