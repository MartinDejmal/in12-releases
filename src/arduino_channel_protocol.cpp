#include "arduino_channel_protocol.h"
#include <stdio.h>
#include <string.h>

namespace in12 {
namespace {
constexpr char hex[] = "0123456789abcdef";
bool hexDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
bool validPassword(const char* text) {
    if (!text) return false;
    for (unsigned i = 0; i < 24; ++i) if (!hexDigit(text[i])) return false;
    return text[24] == 0;
}
void wipe(char* data, size_t size) {
    volatile char* p = data;
    while (size--) *p++ = 0;
}
bool sameDigest(const char* a, const char* b) {
    unsigned diff = 0;
    for (unsigned i = 0; i < 32; ++i) diff |= static_cast<unsigned>(a[i] ^ b[i]);
    return diff == 0;
}
bool elapsed(uint32_t now, uint32_t start, uint32_t interval) {
    return uint32_t(now - start) >= interval;
}
bool decimal(const char*& p, const char* end, uint32_t limit, uint32_t& value) {
    if (p == end || *p < '0' || *p > '9') return false;
    const char* start = p;
    value = 0;
    while (p != end && *p >= '0' && *p <= '9') {
        const uint32_t digit = unsigned(*p++ - '0');
        if (digit > limit || value > (limit - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    return (p - start == 1 || *start != '0') && p != end && *p++ == ' ';
}
bool digest(const char*& p, const char* end, char (&out)[33], char separator) {
    if (end - p < 33) return false;
    for (unsigned i = 0; i < 32; ++i) {
        if (!hexDigit(*p)) return false;
        out[i] = *p++;
    }
    out[32] = 0;
    return *p++ == separator;
}
bool invitation(const char* data, size_t size, uint16_t& port, uint32_t& length, char (&md5)[33]) {
    const char* p = data;
    const char* end = data + size;
    uint32_t command, portNumber;
    // Reject U_FS (100) and every other command before the sink even sees it.
    if (!decimal(p,end,0,command) || !decimal(p,end,65535,portNumber) || !portNumber ||
        !decimal(p,end,UINT32_MAX,length) || !length || !digest(p,end,md5,'\n') || p != end) return false;
    port = static_cast<uint16_t>(portNumber);
    return true;
}
bool authentication(const char* data, size_t size, char (&cnonce)[33], char (&response)[33]) {
    const char* p = data;
    const char* end = data + size;
    uint32_t cmd;
    return decimal(p,end,200,cmd) && cmd == 200 && digest(p,end,cnonce,' ') &&
           digest(p,end,response,'\n') && p == end;
}
}

bool ArduinoChannelCore::open(uint32_t now, const char* password, uint32_t expectedSize, uint32_t permittedIp) {
    if (active() || !expectedSize || !permittedIp || permittedIp == UINT32_MAX ||
        (permittedIp >> 28) == 0xe || !validPassword(password) || !platform_.networkReady()) return false;
    clearCredentials();
    if (!platform_.hashText(password,24,passwordHash_)) { clearCredentials(); return false; }
    if (!platform_.listen(port)) { clearCredentials(); return false; }
    listening_ = true;
    opened_ = activity_ = now;
    peer_ = permittedIp;
    expectedSize_ = expectedSize;
    received_ = used_ = 0;
    sourcePort_ = callbackPort_ = 0;
    state_ = State::invite;
    result_ = ArduinoChannelResult::listening;
    return true;
}

uint32_t ArduinoChannelCore::remainingMs(uint32_t now) const {
    if (!active()) return 0;
    const uint32_t passed = now - opened_;
    return passed < windowMs ? windowMs - passed : 0;
}
bool ArduinoChannelCore::validWindow(uint32_t now) const { return remainingMs(now) != 0; }
void ArduinoChannelCore::clearCredentials() {
    wipe(passwordHash_,sizeof passwordHash_);
    wipe(nonce_,sizeof nonce_);
    wipe(expectedMd5_,sizeof expectedMd5_);
}
void ArduinoChannelCore::finish(ArduinoChannelResult result, bool graceful) {
    if (listening_) { platform_.unlisten(); listening_ = false; }
    if (tcp_) { platform_.closeTcp(graceful); tcp_ = false; }
    if (sinkActive_) { sinkActive_ = false; sink_.abort(); }
    clearCredentials();
    used_ = 0;
    state_ = State::idle;
    result_ = result;
}
void ArduinoChannelCore::close() {
    if (active()) finish(result_ == ArduinoChannelResult::success ? result_ : ArduinoChannelResult::closed);
}
void ArduinoChannelCore::fail(ArduinoChannelResult result) {
    // Keep diagnostics protocol-compatible but do not disclose state or credentials.
    if (tcp_ && platform_.canWriteTcp(5)) platform_.writeTcp("ERROR",5);
    finish(result,true);
}

void ArduinoChannelCore::processUdp(uint32_t now) {
    char packet[96]; size_t size = 0; uint32_t ip = 0; uint16_t source = 0;
    if (!platform_.receiveUdp(packet,sizeof packet,size,ip,source)) return;
    // A foreign datagram must neither receive a challenge nor change state.
    if (ip != peer_ || !source || (state_ == State::authenticate && source != sourcePort_)) return;
    if (state_ == State::invite) {
        uint32_t offeredSize = 0;
        if (size > sizeof packet || !invitation(packet,size,callbackPort_,offeredSize,expectedMd5_) || offeredSize != expectedSize_) {
            platform_.sendUdp(ip,source,"ERR: invitation",15);
            return;
        }
        uint8_t random[16];
        if (!platform_.randomBytes(random,sizeof random)) { finish(ArduinoChannelResult::protocolError); return; }
        for (unsigned i = 0; i < sizeof random; ++i) {
            nonce_[2*i] = hex[random[i] >> 4]; nonce_[2*i+1] = hex[random[i] & 15];
        }
        nonce_[32] = 0;
        char response[38];
        memcpy(response,"AUTH ",5); memcpy(response+5,nonce_,33);
        sourcePort_ = source;
        if (!platform_.sendUdp(ip,source,response,37)) { finish(ArduinoChannelResult::protocolError); return; }
        activity_ = now; state_ = State::authenticate;
        return;
    }
    char cnonce[33] = {}, response[33] = {}, expected[33] = {}, material[99] = {};
    bool authenticated = false;
    if (size <= sizeof packet && authentication(packet,size,cnonce,response)) {
        memcpy(material,passwordHash_,32); material[32] = ':';
        memcpy(material+33,nonce_,32); material[65] = ':';
        memcpy(material+66,cnonce,32);
        authenticated = platform_.hashText(material,98,expected) && sameDigest(expected,response);
    }
    wipe(material,sizeof material); wipe(expected,sizeof expected); wipe(cnonce,sizeof cnonce); wipe(response,sizeof response);
    wipe(passwordHash_,sizeof passwordHash_); wipe(nonce_,sizeof nonce_);
    if (!authenticated) {
        platform_.sendUdp(peer_,sourcePort_,"Authentication Failed",21);
        finish(ArduinoChannelResult::authFailed);
        return;
    }
    if (!validWindow(platform_.nowMs()) || !platform_.networkReady()) { finish(ArduinoChannelResult::expired); return; }
    sinkActive_ = true;
    if (!sink_.begin(expectedSize_,expectedMd5_) || !platform_.hashBegin()) {
        platform_.sendUdp(peer_,sourcePort_,"ERR: begin",10);
        finish(ArduinoChannelResult::beginFailed);
        return;
    }
    if (!validWindow(platform_.nowMs()) || !platform_.networkReady()) {
        platform_.sendUdp(peer_,sourcePort_,"ERR: expired",12);
        finish(ArduinoChannelResult::expired);
        return;
    }
    if (!platform_.sendUdp(peer_,sourcePort_,"OK",2)) { finish(ArduinoChannelResult::protocolError); return; }
    platform_.unlisten(); listening_ = false;
    activity_ = platform_.nowMs(); state_ = State::connect;
}

void ArduinoChannelCore::processReceive(uint32_t now) {
    const uint32_t remaining = expectedSize_ - received_;
    const size_t wanted = remaining < chunkSize ? remaining : chunkSize;
    const int got = platform_.readTcp(data_ + used_,wanted-used_);
    if (got < 0 || static_cast<size_t>(got) > wanted-used_) { fail(ArduinoChannelResult::receiveFailed); return; }
    if (!got) return;
    used_ += static_cast<uint16_t>(got);
    activity_ = now;
    if (used_ != wanted) return;
    if (!validWindow(platform_.nowMs())) { fail(ArduinoChannelResult::expired); return; }
    // Hash wire bytes before the sink can touch them (the ESP updater may temporarily modify the header).
    if (!platform_.hashAdd(data_,used_) || !sink_.write(data_,used_)) { fail(ArduinoChannelResult::receiveFailed); return; }
    received_ += used_;
    snprintf(ack_,sizeof ack_,"%u",unsigned(used_));
    used_ = 0;
    state_ = State::acknowledge;
    activity_ = platform_.nowMs();
}
void ArduinoChannelCore::processAck(uint32_t now) {
    const size_t size = strlen(ack_);
    if (!platform_.canWriteTcp(size)) return;
    if (!platform_.writeTcp(ack_,size)) { fail(ArduinoChannelResult::receiveFailed); return; }
    activity_ = now;
    state_ = received_ == expectedSize_ ? State::finalWait : State::receive;
}
void ArduinoChannelCore::processFinal(uint32_t now) {
    uint8_t extra;
    // Reject excess data already sent, and a disconnected peer before commit.
    const int got = platform_.readTcp(&extra,1);
    if (got != 0) { fail(ArduinoChannelResult::receiveFailed); return; }
    // The client must consume the last decimal ACK separately from the final OK.
    if (!elapsed(now,activity_,finalGapMs)) return;
    char actual[33] = {};
    const bool match = platform_.hashEnd(actual) && sameDigest(actual,expectedMd5_);
    wipe(actual,sizeof actual);
    if (!match) { fail(ArduinoChannelResult::wrongDigest); return; }
    if (!validWindow(platform_.nowMs()) || !platform_.networkReady()) { fail(ArduinoChannelResult::expired); return; }
    // The sink's signature verifier independently checks authorized SHA-256, profile and deadline.
    if (!sink_.commit()) { fail(ArduinoChannelResult::commitFailed); return; }
    sinkActive_ = false;
    clearCredentials();
    result_ = ArduinoChannelResult::success;
    state_ = State::report;
    activity_ = platform_.nowMs();
}

void ArduinoChannelCore::poll(uint32_t now) {
    if (!active()) return;
    if (state_ == State::report) {
        // A committed image cannot be uncommitted by failing to report the result.
        if (platform_.canWriteTcp(2) && platform_.writeTcp("OK",2)) finish(result_,true);
        else if (elapsed(now,activity_,connectTimeoutMs)) finish(result_);
        return;
    }
    if (!validWindow(now)) { fail(ArduinoChannelResult::expired); return; }
    if (!platform_.networkReady()) { fail(ArduinoChannelResult::networkLost); return; }
    if (state_ == State::authenticate && elapsed(now,activity_,authTimeoutMs)) { finish(ArduinoChannelResult::authFailed); return; }
    if ((state_ == State::receive || state_ == State::acknowledge) && elapsed(now,activity_,inactivityMs)) {
        fail(ArduinoChannelResult::receiveFailed); return;
    }
    switch (state_) {
        case State::invite: case State::authenticate: processUdp(now); break;
        case State::connect: {
            const uint32_t left = remainingMs(now);
            // A failed connect may leave the platform with a half-open client to clean up.
            tcp_ = true;
            if (!platform_.connectTcp(peer_,callbackPort_,left < connectTimeoutMs ? left : connectTimeoutMs)) {
                fail(ArduinoChannelResult::connectFailed); return;
            }
            activity_ = platform_.nowMs(); state_ = State::receive;
            break;
        }
        case State::receive: processReceive(now); break;
        case State::acknowledge: processAck(now); break;
        case State::finalWait: processFinal(now); break;
        case State::idle: case State::report: break;
    }
}
}
