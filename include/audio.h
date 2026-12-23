#pragma once
#include <stddef.h>
#include <stdint.h>
#include "alerts.h"

namespace in12 {
constexpr size_t audioFrameSize = 10;
// DFPlayer binary UART framing, independent of the platform.
void audioFrame(uint8_t command, uint16_t parameter, uint8_t (&frame)[audioFrameSize], bool acknowledgement = false);
bool decodeAudioFrame(const uint8_t (&frame)[audioFrameSize], uint8_t& command, uint16_t& parameter);

class AudioTransport {
public:
    virtual ~AudioTransport() {}
    // Return true only if all bytes were queued. False must queue no bytes.
    // Both operations must return immediately; no blocking on serial buffers.
    virtual bool send(const uint8_t* frame, size_t size) = 0;
    virtual bool readByte(uint8_t& byte) = 0;
};

class AudioController {
public:
    static constexpr unsigned queueCapacity = 8;
    static constexpr uint32_t startupMs = 2200;
    static constexpr uint32_t commandGapMs = 100;
    static constexpr uint32_t sendTimeoutMs = 1000;
    static constexpr uint32_t playbackTimeoutMs = 120000;

    void enable(uint32_t now);
    // Submit events after the application has accepted them and persisted their state.
    // The local minute is required only when speakHour is selected for the signal.
    unsigned enqueue(const AlertEvents& events, const AlertConfig& config,
                     uint16_t localMinute, bool speakHour = false);
    void stop(); // Cancel queued sounds and schedule stop of active playback.
    void poll(AudioTransport& transport, uint32_t now);
    bool enabled() const { return phase_ != Phase::disabled; }
    bool busy() const { return enabled() && (phase_ != Phase::idle || queued_ != 0); }
    unsigned queued() const { return queued_; }
    uint32_t sentFrames() const { return sent_; }
    uint32_t receivedFrames() const { return received_; }
    uint32_t finishedTracks() const { return finished_; }
    uint32_t droppedTracks() const { return dropped_; }
    uint32_t sendFailures() const { return sendFailures_; }
    uint32_t playbackTimeouts() const { return playbackTimeouts_; }
    uint32_t moduleErrors() const { return moduleErrors_; }

private:
    enum class Phase : uint8_t { disabled, resetting, warming, idle, volume, gap, play, playing, stopping, cooldown };
    struct Track { uint8_t folder, file, volume; };
    Phase phase_ = Phase::disabled;
    Track pending_[queueCapacity] = {}, current_{};
    unsigned queued_ = 0;
    uint32_t phaseAt_ = 0, lastSend_ = 0;
    bool sentBefore_ = false, stopTimed_ = false;
    uint32_t sent_ = 0, received_ = 0, finished_ = 0, dropped_ = 0;
    uint32_t sendFailures_ = 0, playbackTimeouts_ = 0, moduleErrors_ = 0;
    uint8_t rx_[audioFrameSize] = {}, rxUsed_ = 0;

    bool add(uint8_t folder, uint16_t file, uint8_t volume);
    void transition(Phase phase, uint32_t now);
    bool send(AudioTransport& transport, uint32_t now, uint8_t command, uint16_t parameter);
    void receive(AudioTransport& transport, uint32_t now);
    void receiveFrame(uint8_t command, uint32_t now);
    void dropPending();
    void sendFailed(uint32_t now, bool includeCurrent);
};
}
