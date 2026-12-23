// Exercise the actual board writer with an in-memory Update stand-in. The
// digest provider is injected; real SHA-256 is checked independently by tools.
#include "arduino_channel_protocol.h"
#include "update_plan.h"
#include <cassert>
#include <cstring>
#include <vector>
#include <fstream>
#include <iterator>
#include <string>
void yield() {}
constexpr int U_FLASH=0;
struct UpdaterHashClass {
    virtual void begin()=0;
    virtual void add(const void*,uint32_t)=0;
    virtual void end()=0;
    virtual const void* hash()=0;
};
struct UpdaterVerifyClass {
    virtual uint32_t length()=0;
    virtual bool verify(UpdaterHashClass*,const void*,uint32_t)=0;
};
const uint8_t* injected;
namespace BearSSL {
struct HashSHA256 : UpdaterHashClass {
    void begin() override {}
    void add(const void*,uint32_t) override {}
    void end() override {}
    const void* hash() override { return injected; }
};
}
struct MemoryUpdater {
    UpdaterHashClass* h=nullptr;
    UpdaterVerifyClass* v=nullptr;
    uint32_t expected=0;
    std::vector<uint8_t> bytes;
    bool scheduled=false;
    void installSignature(UpdaterHashClass* a,UpdaterVerifyClass* b){h=a;v=b;}
    bool begin(uint32_t size,int command) {
        assert(command==U_FLASH && !expected && h && v);
        bytes.clear(); expected=size; scheduled=false; return true;
    }
    bool isRunning(){return expected!=0;}
    bool isFinished(){return expected==bytes.size();}
    size_t write(uint8_t* p,size_t n){bytes.insert(bytes.end(),p,p+n);return n;}
    bool end(bool partial) {
        assert(!partial && !v->length());
        if (isFinished()) {
            h->begin();
            for(size_t i=0;i<bytes.size();i+=128)
                h->add(&bytes[i],bytes.size()-i>128?128:bytes.size()-i);
            h->end();
            scheduled=v->verify(h,nullptr,0);
        }
        expected=0;
        return scheduled;
    }
} Update;
#include "../src/local_writer.h"

bool permission=true;
bool approved(){return permission;}
int main(int argc,char** argv){
    using namespace in12;
    LocalWriter w;
    UpdatePlan p;
    p.size=8192;
    p.target=LocalImageKind::lab20;
    injected=p.digest;
    std::vector<uint8_t> bytes(p.size,0);
    if (argc>1) {
        assert(argc==4);
        std::ifstream f(argv[1],std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());
        assert(planUpdate(argv[2],std::to_string(bytes.size()).c_str(),argv[3],"1",labImageLimit,p));
    } else {
        bytes[0]=0xe9;bytes[2]=2;bytes[3]=0x40;
    }
    assert(w.arm(p,approved));
    assert(!w.begin(p.size+1,nullptr));
    assert(w.begin(p.size,nullptr));
    assert(!w.arm(p,approved));
    assert(w.write(bytes.data(),17));
    assert(!w.commit());w.abort();
    assert(!Update.scheduled && !Update.isRunning());
    for (int scenario=0; scenario<5; ++scenario) {
        permission=true;
        assert(w.arm(p,approved));
        assert(w.begin(p.size,nullptr));
        assert(w.write(bytes.data(),1));
        assert(w.write(bytes.data()+1,bytes.size()-1));
        assert(!w.write(bytes.data(),1));
        if (scenario==0) w.abort(); // complete body but multipart disconnected
        if (scenario==1) { permission=false;assert(!w.commit()); }
        if (scenario==2) { Update.bytes[3]^=1;assert(!w.commit()); }
        if (scenario==3) {
            uint8_t wrong[32]={1};
            injected=wrong;assert(!w.commit());injected=p.digest;
        }
        if (scenario==4) assert(w.commit()==(argc>1));
        w.abort();
        assert(Update.scheduled==(scenario==4 && argc>1));
        assert(!Update.isRunning() && !Update.h && !Update.v);
    }
}
