#pragma once
#include <stddef.h>
#include <stdint.h>

namespace in12 {

class ArduinoOtaSink {
public:
    virtual ~ArduinoOtaSink() {}
    // Only U_FLASH. If begin fails abort() will still be called for cleanup.
    virtual bool begin(uint32_t size, const char* invitationMd5) = 0;
    virtual bool write(uint8_t* data, size_t size) = 0;
    // Must enforce the authorized SHA-256/profile and current deadline before committing.
    virtual bool commit() = 0;
    virtual void abort() = 0;
};

enum class ArduinoChannelResult : uint8_t {
    none, listening, success, closed, expired, networkLost, authFailed,
    beginFailed, connectFailed, receiveFailed, wrongDigest, commitFailed, protocolError
};

// A platform adapter; IPv4 values use network byte order expressed as a number
// (e.g. 127.0.0.1 is 0x7f000001). receiveUdp drains the whole datagram even
// when its reported length exceeds capacity. TCP read returns -1 on disconnect,
// zero if no bytes are available. Writes may return false only on no/failed write.
class ArduinoChannelPlatform {
public:
    virtual ~ArduinoChannelPlatform() {}
    virtual uint32_t nowMs() = 0;
    virtual bool networkReady() = 0;
    virtual bool listen(uint16_t port) = 0;
    virtual void unlisten() = 0;
    virtual bool receiveUdp(char* data, size_t capacity, size_t& actualSize,
                            uint32_t& ip, uint16_t& port) = 0;
    virtual bool sendUdp(uint32_t ip, uint16_t port, const char* data, size_t size) = 0;
    virtual bool connectTcp(uint32_t ip, uint16_t port, uint32_t timeoutMs) = 0;
    virtual int readTcp(uint8_t* data, size_t capacity) = 0;
    virtual bool canWriteTcp(size_t size) = 0;
    virtual bool writeTcp(const char* data, size_t size) = 0;
    virtual void closeTcp(bool graceful) = 0;
    virtual bool randomBytes(uint8_t* data, size_t size) = 0;
    virtual bool hashText(const char* text, size_t size, char (&digest)[33]) = 0;
    virtual bool hashBegin() = 0;
    virtual bool hashAdd(const uint8_t* data, size_t size) = 0;
    virtual bool hashEnd(char (&digest)[33]) = 0;
};

// Portable, single-use espota.py-compatible protocol. The ESP wrapper supplies
// the network and MD5 implementation. No filesystem/update library dependency.
class ArduinoChannelCore {
public:
    static constexpr uint16_t port = 8266;
    static constexpr uint32_t windowMs = 120000;
    static constexpr uint32_t authTimeoutMs = 10000;
    static constexpr uint32_t inactivityMs = 10000;
    static constexpr uint32_t finalGapMs = 1000;
    static constexpr uint32_t connectTimeoutMs = 2000;
    static constexpr size_t chunkSize = 1460;
    explicit ArduinoChannelCore(ArduinoChannelPlatform& platform, ArduinoOtaSink& sink)
        : platform_(platform), sink_(sink) {}
    bool open(uint32_t now, const char* password, uint32_t expectedSize, uint32_t permittedIp);
    void close();
    void poll(uint32_t now);
    bool active() const { return state_ != State::idle; }
    bool transferring() const { return sinkActive_; }
    uint32_t remainingMs(uint32_t now) const;
    uint32_t received() const { return received_; }
    ArduinoChannelResult result() const { return result_; }
private:
    enum class State : uint8_t { idle, invite, authenticate, connect, receive, acknowledge, finalWait, report };
    ArduinoChannelPlatform& platform_;
    ArduinoOtaSink& sink_;
    State state_ = State::idle;
    ArduinoChannelResult result_ = ArduinoChannelResult::none;
    uint32_t opened_ = 0, activity_ = 0, peer_ = 0, expectedSize_ = 0, received_ = 0;
    uint16_t sourcePort_ = 0, callbackPort_ = 0, used_ = 0;
    bool listening_ = false, tcp_ = false, sinkActive_ = false;
    char passwordHash_[33] = {}, nonce_[33] = {}, expectedMd5_[33] = {}, ack_[12] = {};
    uint8_t data_[chunkSize];

    void clearCredentials();
    void finish(ArduinoChannelResult result, bool graceful = false);
    void fail(ArduinoChannelResult result);
    void processUdp(uint32_t now);
    void processReceive(uint32_t now);
    void processAck(uint32_t now);
    void processFinal(uint32_t now);
    bool validWindow(uint32_t now) const;
};
}
