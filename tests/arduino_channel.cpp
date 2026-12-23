#include "arduino_channel_protocol.h"
#include <assert.h>
#include <deque>
#include <string>
#include <vector>
#include <string.h>

using namespace in12;
namespace {
constexpr uint32_t peer = 0x7f000001;
constexpr uint16_t sourcePort = 12345;
const char* password = "00112233445566778899aabb";
const char* passwordHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const char* clientNonce = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
const char* authHash = "cccccccccccccccccccccccccccccccc";
const char* imageHash = "dddddddddddddddddddddddddddddddd";
struct Datagram { std::string text; uint32_t ip; uint16_t port; };
struct Platform : ArduinoChannelPlatform {
    uint32_t time = 0;
    bool network = true, listening = false, connected = false, connectOk = true, writeOk = true;
    bool digestOk = true;
    std::deque<Datagram> datagrams;
    std::deque<uint8_t> body;
    std::vector<std::string> udpReplies, tcpReplies;
    std::vector<uint8_t> hashed;
    uint32_t nowMs() override { return time; }
    bool networkReady() override { return network; }
    bool listen(uint16_t port) override { assert(port == 8266); listening = true; return true; }
    void unlisten() override { listening = false; }
    bool receiveUdp(char* data,size_t capacity,size_t& actual,uint32_t& ip,uint16_t& port) override {
        if (datagrams.empty()) return false;
        auto next = datagrams.front(); datagrams.pop_front(); actual = next.text.size(); ip = next.ip; port = next.port;
        if (actual <= capacity) memcpy(data,next.text.data(),actual);
        return true;
    }
    bool sendUdp(uint32_t ip,uint16_t port,const char* data,size_t size) override {
        assert(ip == peer && port == sourcePort); udpReplies.emplace_back(data,size); return true;
    }
    bool connectTcp(uint32_t ip,uint16_t port,uint32_t timeout) override {
        assert(ip == peer && port == 60000 && timeout <= ArduinoChannelCore::connectTimeoutMs);
        connected = connectOk; return connected;
    }
    int readTcp(uint8_t* data,size_t capacity) override {
        if (!connected) return -1;
        size_t used = 0;
        while (used < capacity && !body.empty()) { data[used++] = body.front(); body.pop_front(); }
        return static_cast<int>(used);
    }
    bool canWriteTcp(size_t) override { return connected && writeOk; }
    bool writeTcp(const char* data,size_t size) override {
        if (!connected || !writeOk) return false;
        tcpReplies.emplace_back(data,size); return true;
    }
    void closeTcp(bool) override { connected = false; }
    bool randomBytes(uint8_t* data,size_t size) override { assert(size == 16); memset(data,0x12,size); return true; }
    bool hashText(const char* text,size_t size,char (&digest)[33]) override {
        const std::string value(text,size);
        if (size == 24) { assert(value == password); strcpy(digest,passwordHash); }
        else {
            assert(value == std::string(passwordHash) + ":12121212121212121212121212121212:" + clientNonce);
            strcpy(digest,authHash);
        }
        return true;
    }
    bool hashBegin() override { hashed.clear(); return true; }
    bool hashAdd(const uint8_t* data,size_t size) override { hashed.insert(hashed.end(),data,data+size); return true; }
    bool hashEnd(char (&digest)[33]) override { strcpy(digest,digestOk ? imageHash : authHash); return true; }
    void invite(const std::string& text,uint32_t ip=peer,uint16_t port=sourcePort) { datagrams.push_back({text,ip,port}); }
    void bytes(size_t count,uint8_t value=0xe9) { for (size_t i=0;i<count;++i) body.push_back(value); }
};
struct Sink : ArduinoOtaSink {
    unsigned begins=0, commits=0, aborts=0;
    uint32_t length=0;
    bool beginOk=true, commitOk=true, writeOk=true;
    std::vector<uint8_t> written;
    bool begin(uint32_t size,const char* digest) override { ++begins; length=size; assert(!strcmp(digest,imageHash)); return beginOk; }
    bool write(uint8_t* data,size_t size) override { written.insert(written.end(),data,data+size); return writeOk; }
    bool commit() override { ++commits; assert(written.size()==length); return commitOk; }
    void abort() override { ++aborts; }
};
struct Fixture {
    Platform platform;
    Sink sink;
    ArduinoChannelCore channel{platform,sink};
    void tick(uint32_t now) { platform.time=now; channel.poll(now); }
    void open(uint32_t size=1600,uint32_t now=0) { platform.time=now; assert(channel.open(now,password,size,peer)); }
    void invite(uint32_t size,uint32_t now=10) {
        platform.invite(std::string("0 60000 ")+std::to_string(size)+" "+imageHash+"\n"); tick(now);
        assert(platform.udpReplies.back()=="AUTH 12121212121212121212121212121212");
    }
    void auth(uint32_t now=20) { platform.invite(std::string("200 ")+clientNonce+" "+authHash+"\n"); tick(now); }
    void start(uint32_t size=1600) { open(size); invite(size); auth(); assert(sink.begins==1); tick(21); }
};

void testSuccess() {
    Fixture f; f.start();
    assert(f.channel.transferring() && f.channel.active() && !f.platform.listening);
    f.platform.bytes(600); f.tick(22); assert(f.sink.written.empty());
    f.platform.bytes(860); f.tick(24); assert(f.sink.written.size()==1460 && f.channel.received()==1460);
    f.tick(25); assert(f.platform.tcpReplies.back()=="1460");
    f.platform.bytes(140,0x01); f.tick(26); f.tick(27);
    assert(f.platform.tcpReplies.back()=="140" && f.sink.commits==0);
    f.tick(1026); assert(f.sink.commits==0);
    f.tick(1027); assert(f.sink.commits==1 && f.channel.result()==ArduinoChannelResult::success && f.channel.active());
    f.tick(1028); assert(f.platform.tcpReplies.back()=="OK" && !f.channel.active() && !f.sink.aborts);
    assert(f.platform.hashed==f.sink.written);
}
void testGate() {
    Fixture f;
    assert(!f.channel.open(0,"short",1600,peer));
    assert(!f.channel.open(0,password,0,peer));
    f.open();
    assert(!f.channel.open(0,password,1600,peer));
    f.platform.invite(std::string("100 60000 1600 ")+imageHash+"\n"); f.tick(1);
    f.platform.invite(std::string("0 60000 1601 ")+imageHash+"\n"); f.tick(2);
    f.platform.invite(std::string("0 65536 1600 ")+imageHash+"\n"); f.tick(3);
    f.platform.invite(std::string("0 60000 1600 ")+imageHash+"\nignored"); f.tick(4);
    f.platform.invite(std::string("0 60000 42949672960 ")+imageHash+"\n"); f.tick(5);
    f.platform.invite(std::string(200,'x')); f.tick(6);
    assert(f.sink.begins==0 && f.platform.udpReplies.size()==6);
    f.platform.invite(std::string("0 60000 1600 ")+imageHash+"\n",peer+1); f.tick(7);
    assert(f.platform.udpReplies.size()==6);
    f.invite(1600);
    const std::string correct=std::string("200 ")+clientNonce+" "+authHash+"\n";
    f.platform.invite(correct,peer+1); f.tick(11);
    f.platform.invite(correct,peer,sourcePort+1); f.tick(12);
    assert(f.sink.begins==0);
    f.platform.invite(std::string("200 ")+clientNonce+" "+imageHash+"\n"); f.tick(13);
    assert(!f.channel.active() && f.channel.result()==ArduinoChannelResult::authFailed && !f.sink.aborts);
    f.open(1600,UINT32_MAX-1000);
    f.tick(UINT32_MAX-1000+ArduinoChannelCore::windowMs-1);
    assert(f.channel.active());
    f.tick(UINT32_MAX-1000+ArduinoChannelCore::windowMs);
    assert(!f.channel.active() && f.channel.result()==ArduinoChannelResult::expired);
}
void testFailure() {
    Fixture f; f.start(100); f.platform.bytes(100); f.tick(22); f.tick(23);
    f.platform.digestOk = false; f.tick(1023);
    assert(f.channel.result()==ArduinoChannelResult::wrongDigest && !f.sink.commits && f.sink.aborts==1);
    Fixture g; g.start(100); g.platform.bytes(101); g.tick(22); g.tick(23); g.tick(24);
    assert(g.channel.result()==ArduinoChannelResult::receiveFailed && !g.sink.commits && g.sink.aborts==1);
    Fixture h; h.start(100); h.platform.bytes(100); h.tick(22); h.tick(23); h.channel.close();
    assert(!h.channel.active() && !h.sink.commits && h.sink.aborts==1);
    Fixture i; i.start(100); i.tick(21+ArduinoChannelCore::inactivityMs);
    assert(i.channel.result()==ArduinoChannelResult::receiveFailed && i.sink.aborts==1);
    Fixture j; j.open(100); j.invite(100); j.sink.beginOk=false; j.auth();
    assert(j.channel.result()==ArduinoChannelResult::beginFailed && j.sink.begins==1 && j.sink.aborts==1);
    Fixture k; k.start(100); k.platform.bytes(100); k.tick(22); k.tick(23); k.sink.commitOk=false; k.tick(1023);
    assert(k.channel.result()==ArduinoChannelResult::commitFailed && k.sink.commits==1 && k.sink.aborts==1);
    Fixture l; l.start(100); l.platform.network=false; l.tick(25);
    assert(l.channel.result()==ArduinoChannelResult::networkLost && l.sink.aborts==1);
    Fixture m; m.open(100); m.invite(100); m.tick(10+ArduinoChannelCore::authTimeoutMs);
    assert(m.channel.result()==ArduinoChannelResult::authFailed && !m.sink.begins);
}
}
int main() {testSuccess(); testGate(); testFailure();}
