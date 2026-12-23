#include "audio.h"
#include <assert.h>
#include <array>
#include <deque>
#include <string.h>
#include <vector>

using namespace in12;
namespace {
struct Transport : AudioTransport {
    std::vector<std::array<uint8_t,audioFrameSize>> output;
    std::deque<uint8_t> input;
    bool writable = true;
    unsigned readCount = 0;
    bool send(const uint8_t* frame, size_t size) override {
        if (!writable) return false;
        assert(size == audioFrameSize);
        std::array<uint8_t,audioFrameSize> copy{};
        memcpy(copy.data(),frame,size);
        output.push_back(copy);
        return true;
    }
    bool readByte(uint8_t& byte) override {
        if (input.empty()) return false;
        byte = input.front(); input.pop_front(); ++readCount;
        return true;
    }
    void response(uint8_t command, uint16_t parameter, bool damaged = false) {
        uint8_t frame[audioFrameSize]; audioFrame(command,parameter,frame);
        if (damaged) frame[7] ^= 1;
        for (auto byte : frame) input.push_back(byte);
    }
    void check(unsigned index, uint8_t cmd, uint16_t argument) const {
        assert(index < output.size());
        uint8_t frame[audioFrameSize]; memcpy(frame,output[index].data(),audioFrameSize);
        uint8_t decodedCommand = 0; uint16_t decodedParameter = 0;
        assert(decodeAudioFrame(frame,decodedCommand,decodedParameter));
        assert(decodedCommand == cmd && decodedParameter == argument && frame[4] == 0);
    }
};

void testFrames() {
    uint8_t frame[audioFrameSize];
    const uint8_t expected[] = {0x7e,0xff,0x06,0x06,0x01,0x00,0x0d,0xfe,0xe7,0xef};
    audioFrame(6,13,frame,true);
    assert(!memcmp(expected,frame,sizeof frame));
    uint8_t cmd = 0; uint16_t param = 0;
    assert(decodeAudioFrame(frame,cmd,param) && cmd == 6 && param == 13);
    for (unsigned i = 0; i < audioFrameSize; ++i) {
        frame[i] ^= 1;
        cmd = 99; param = 999;
        assert(!decodeAudioFrame(frame,cmd,param) && cmd == 99 && param == 999);
        frame[i] ^= 1;
    }
    for (unsigned number = 0; number <= 255; ++number) {
        audioFrame(15,static_cast<uint16_t>(0x0300|number),frame);
        assert(decodeAudioFrame(frame,cmd,param) && cmd == 15 && param == (0x0300|number));
    }
}

AlertConfig sounds() {
    AlertConfig c;
    c.alarmSounds = c.signalSounds = 255;
    for (unsigned i = 0; i < 3; ++i) {
        c.alarms[i].mode = AlarmMode::always;
        c.alarms[i].sound = i+1;
        c.alarms[i].volume = i+10;
    }
    c.signal.sound = 4;
    c.signal.volume = 13;
    c.signal.interval = SignalInterval::halfHour;
    return c;
}

void startup(AudioController& player,Transport& transport,uint32_t now) {
    player.enable(now);
    player.poll(transport,now);
    transport.check(0,0x0c,0);
    player.poll(transport,now + AudioController::startupMs - 1);
    assert(transport.output.size() == 1 && player.busy());
    player.poll(transport,now + AudioController::startupMs);
}
uint32_t playNext(AudioController& p,Transport& t,unsigned index,uint32_t now,uint8_t volume,uint16_t file) {
    p.poll(t,now); // idle -> volume
    p.poll(t,now+1);
    t.check(index,0x06,volume);
    p.poll(t,now+AudioController::commandGapMs);
    assert(t.output.size() == index+1);
    p.poll(t,now+1+AudioController::commandGapMs);
    p.poll(t,now+2+AudioController::commandGapMs);
    t.check(index+1,0x0f,file);
    return now+2+AudioController::commandGapMs;
}
uint32_t complete(AudioController& p, Transport& t, uint32_t when) {
    t.response(0x3d,1);
    p.poll(t,when);
    p.poll(t,when+AudioController::commandGapMs);
    return when+AudioController::commandGapMs+1;
}

void testScheduledMidnight() {
    AlertConfig c = sounds();
    c.signal.speakHour = true;
    c.alarms[0].mode = AlarmMode::once;
    c.alarms[1].mode = c.alarms[2].mode = AlarmMode::off;
    AlertScheduler scheduler;
    assert(scheduler.configure(c));
    AudioController p;
    Transport t;
    startup(p,t,0);
    const auto events = scheduler.poll(21000,0,true);
    assert(p.enqueue(events,c,0,c.signal.speakHour)==2);
    assert(!p.enqueue(scheduler.poll(21000,0,true),c,0,c.signal.speakHour));
    const auto played = playNext(p,t,1,2300,10,0x0101);
    const auto next = complete(p,t,played+100);
    playNext(p,t,3,next,13,0x0318);
    assert(scheduler.state().onceConsumedMask==1);
}

void testQueueAndSpeak() {
    AudioController p; Transport t; const AlertConfig c = sounds();
    assert(!p.enabled() && !p.busy());
    assert(!p.enqueue({7,true},c,0,true));
    p.stop(); p.poll(t,100);
    assert(t.output.empty() && t.readCount == 0);
    startup(p,t,1000);
    assert(p.enqueue({0,true},c,0,true) == 1);
    assert(p.enqueue({7,false},c,0,true) == 3); // Later pending alarms precede the signal.
    uint32_t now = 3201;
    for (unsigned i = 0; i < 3; ++i) {
        const auto started = playNext(p,t,1+2*i,now,static_cast<uint8_t>(10+i),static_cast<uint16_t>(0x0101+i));
        t.response(0x41,0); // ACK is not a completion.
        t.response(0x3d,1,true); // Bad CRC is not a completion.
        p.poll(t,started+50);
        assert(t.output.size() == 3+2*i);
        now = complete(p,t,started+100);
    }
    now = complete(p,t,playNext(p,t,7,now,13,0x0318)+100); // Midnight->24
    assert(!p.busy() && p.finishedTracks() == 4 && p.queued() == 0);
    assert(p.enqueue({0,true},c,60,true) == 1);
    now = complete(p,t,playNext(p,t,9,now,13,0x0301)+100);
    assert(p.enqueue({0,true},c,810,true) == 1); // 13:30 uses ordinary signal folder
    now = complete(p,t,playNext(p,t,11,now,13,0x0204)+100);
    auto silent = c;
    silent.signal.sound = 0;
    assert(!p.enqueue({0,true},silent,60,false));
    assert(p.enqueue({0,true},silent,60,true) == 1);
    now = complete(p,t,playNext(p,t,13,now,13,0x0301)+100);
    assert(p.finishedTracks() == 7);
    silent.signal.volume = 0;
    assert(!p.enqueue({0,true},silent,60,true));
    assert(!p.enqueue({0,true},c,1440,true));
    assert(p.droppedTracks() == 1);
    silent.alarms[0].volume = 31;
    silent.alarms[1].sound = 256;
    silent.alarms[2].sound = 0;
    assert(!p.enqueue({7,false},silent,0));
    assert(p.droppedTracks() == 3);
}

void testTimeoutAndStop() {
    AudioController p; Transport t; const AlertConfig c = sounds();
    // Exercise unsigned millis wrap in startup and inter-command waits.
    const uint32_t start = UINT32_MAX-1000;
    startup(p,t,start);
    assert(p.enqueue({3,false},c,0) == 2);
    const uint32_t played = playNext(p,t,1,start+AudioController::startupMs+1,10,0x0101);
    p.poll(t,played+AudioController::playbackTimeoutMs-1);
    assert(t.output.size() == 3);
    p.poll(t,played+AudioController::playbackTimeoutMs);
    p.poll(t,played+AudioController::playbackTimeoutMs+1);
    t.check(3,0x16,0);
    assert(p.playbackTimeouts() == 1 && p.queued() == 1);
    const uint32_t cooled = played+AudioController::playbackTimeoutMs+1+AudioController::commandGapMs;
    p.poll(t,cooled);
    const uint32_t second = playNext(p,t,4,cooled+1,11,0x0102);
    p.stop();
    p.poll(t,second+AudioController::commandGapMs);
    t.check(6,0x16,0);
    p.poll(t,second+2*AudioController::commandGapMs);
    assert(!p.busy() && p.queued() == 0);
}

void testTransportAndError() {
    AudioController p; Transport t; const AlertConfig c = sounds();
    t.writable = false;
    p.enable(0);
    p.enqueue({1,false},c,0);
    p.poll(t,AudioController::sendTimeoutMs-1);
    assert(p.busy());
    p.poll(t,AudioController::sendTimeoutMs);
    assert(!p.enabled() && p.sendFailures() == 1 && p.droppedTracks() == 1);
    t.writable = true;
    startup(p,t,2000);
    // Overfilled pending queue preserves alarms over signals.
    for (unsigned i = 0; i < AudioController::queueCapacity; ++i) assert(p.enqueue({0,true},c,0) == 1);
    assert(p.enqueue({1,false},c,0) == 1);
    assert(p.enqueue({0,true},c,0) == 0);
    assert(p.queued() == AudioController::queueCapacity && p.droppedTracks() == 3);
    uint32_t when = playNext(p,t,1,4201,10,0x0101);
    for (unsigned i = 0; i < 64; ++i) t.input.push_back(0x00);
    const unsigned before = t.readCount;
    p.poll(t,when+1);
    assert(t.readCount-before == 32);
    p.poll(t,when+2);
    t.input.push_back(0x7e); t.input.push_back(0xff); t.input.push_back(0x00); // broken prefix
    t.response(0x40,5);
    p.poll(t,when+100);
    t.check(3,0x16,0);
    assert(p.moduleErrors() == 1 && !p.finishedTracks());
    p.stop();
    p.poll(t,when+200);
    t.check(4,0x16,0);
    p.poll(t,when+300);
    assert(!p.busy());
}
}

int main() {
    testFrames();
    testScheduledMidnight();
    testQueueAndSpeak();
    testTimeoutAndStop();
    testTransportAndError();
}
