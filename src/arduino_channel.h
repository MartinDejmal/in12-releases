#pragma once
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <MD5Builder.h>
extern "C" {
#include <osapi.h>
}
#include "arduino_channel_protocol.h"

namespace in12 {
namespace detail {
class EspArduinoChannelPlatform : public ArduinoChannelPlatform {
public:
    static uint32_t ipv4(const IPAddress& address) {
        return uint32_t(address[0]) << 24 | uint32_t(address[1]) << 16 | uint32_t(address[2]) << 8 | address[3];
    }
    static IPAddress ipAddress(uint32_t value) {
        return IPAddress(value >> 24, (value >> 16) & 255, (value >> 8) & 255, value & 255);
    }
    void prepareSession() { local_ = ipv4(WiFi.localIP()); }
    uint32_t nowMs() override { return millis(); }
    bool networkReady() override { return local_ && WiFi.status() == WL_CONNECTED && ipv4(WiFi.localIP()) == local_; }
    bool listen(uint16_t port) override {
        if (udp_.begin(port)) return true;
        udp_.stop();
        return false;
    }
    void unlisten() override { udp_.stop(); }
    bool receiveUdp(char* data, size_t capacity, size_t& actualSize, uint32_t& ip, uint16_t& port) override {
        const int length = udp_.parsePacket();
        if (length <= 0) return false;
        // WiFiUDP binds to all interfaces in core 3.1.2. Reject packets whose
        // destination is not the original STA address, including broadcast/AP.
        if (ipv4(udp_.destinationIP()) != local_) return false;
        ip = ipv4(udp_.remoteIP()); port = udp_.remotePort();
        actualSize = static_cast<size_t>(length);
        if (actualSize <= capacity && udp_.read(data,actualSize) != length) return false;
        // parsePacket()/UdpContext::next() discards the previous datagram, even unread.
        return true;
    }
    bool sendUdp(uint32_t ip, uint16_t port, const char* data, size_t size) override {
        return udp_.beginPacket(ipAddress(ip),port) && udp_.write(reinterpret_cast<const uint8_t*>(data),size) == size && udp_.endPacket();
    }
    bool connectTcp(uint32_t ip, uint16_t port, uint32_t timeoutMs) override {
        client_.setTimeout(timeoutMs);
        if (!client_.connect(ipAddress(ip),port)) return false;
        client_.setNoDelay(true);
        return true;
    }
    int readTcp(uint8_t* data, size_t capacity) override {
        const int available = client_.available();
        if (available <= 0) return client_.connected() ? 0 : -1;
        const size_t count = static_cast<size_t>(available) < capacity ? static_cast<size_t>(available) : capacity;
        const int result = client_.read(data,count);
        return result < 0 && client_.connected() ? 0 : result;
    }
    bool canWriteTcp(size_t size) override {
        return client_.connected() && client_.availableForWrite() >= static_cast<int>(size);
    }
    bool writeTcp(const char* data, size_t size) override {
        return canWriteTcp(size) && client_.write(reinterpret_cast<const uint8_t*>(data),size) == size;
    }
    void closeTcp(bool graceful) override {
        // Core abort() itself calls flush(0), whose default wait can be long.
        // stop(maxWaitMs) closes even if the bounded flush reports failure.
        client_.stop(graceful ? 250 : 1);
    }
    bool randomBytes(uint8_t* data, size_t size) override { return os_get_random(data,size) == 0; }
    bool hashText(const char* text, size_t size, char (&digest)[33]) override {
        if (size > UINT16_MAX) return false;
        MD5Builder md5; md5.begin(); md5.add(reinterpret_cast<const uint8_t*>(text),static_cast<uint16_t>(size));
        md5.calculate(); md5.getChars(digest); return true;
    }
    bool hashBegin() override { md5_.begin(); return true; }
    bool hashAdd(const uint8_t* data, size_t size) override {
        if (size > UINT16_MAX) return false;
        md5_.add(data,static_cast<uint16_t>(size)); return true;
    }
    bool hashEnd(char (&digest)[33]) override { md5_.calculate(); md5_.getChars(digest); return true; }
private:
    WiFiUDP udp_;
    WiFiClient client_;
    MD5Builder md5_;
    uint32_t local_ = 0;
};
}

class ArduinoChannel {
public:
    explicit ArduinoChannel(ArduinoOtaSink& sink) : core_(platform_,sink) {}
    bool open(uint32_t now, const char* password, uint32_t expectedSize, const IPAddress& permittedIP) {
        if (core_.active()) return false;
        platform_.prepareSession();
        return core_.open(now,password,expectedSize,detail::EspArduinoChannelPlatform::ipv4(permittedIP));
    }
    void close() { core_.close(); }
    void poll(uint32_t now) { core_.poll(now); }
    bool active() const { return core_.active(); }
    bool transferring() const { return core_.transferring(); }
    uint32_t remainingMs(uint32_t now) const { return core_.remainingMs(now); }
    uint32_t received() const { return core_.received(); }
    ArduinoChannelResult result() const { return core_.result(); }
private:
    detail::EspArduinoChannelPlatform platform_;
    ArduinoChannelCore core_;
};
}
