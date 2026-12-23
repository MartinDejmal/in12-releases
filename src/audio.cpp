#include "audio.h"
#include <string.h>

namespace in12 {
namespace {
constexpr uint8_t resetCommand = 0x0c;
constexpr uint8_t volumeCommand = 0x06;
constexpr uint8_t folderCommand = 0x0f;
constexpr uint8_t stopCommand = 0x16;
constexpr uint8_t finishedUsb = 0x3c, finishedCard = 0x3d, errorResponse = 0x40;

uint16_t checksum(const uint8_t* frame) {
    unsigned sum = 0;
    for (unsigned i = 1; i <= 6; ++i) sum += frame[i];
    return static_cast<uint16_t>(0u - sum);
}
bool elapsed(uint32_t now, uint32_t since, uint32_t interval) {
    return uint32_t(now - since) >= interval;
}
}

void audioFrame(uint8_t command, uint16_t parameter, uint8_t (&frame)[audioFrameSize], bool acknowledgement) {
    frame[0] = 0x7e;
    frame[1] = 0xff;
    frame[2] = 0x06;
    frame[3] = command;
    frame[4] = acknowledgement ? 1 : 0;
    frame[5] = static_cast<uint8_t>(parameter >> 8);
    frame[6] = static_cast<uint8_t>(parameter);
    const uint16_t sum = checksum(frame);
    frame[7] = static_cast<uint8_t>(sum >> 8);
    frame[8] = static_cast<uint8_t>(sum);
    frame[9] = 0xef;
}

bool decodeAudioFrame(const uint8_t (&frame)[audioFrameSize], uint8_t& command, uint16_t& parameter) {
    if (frame[0] != 0x7e || frame[1] != 0xff || frame[2] != 0x06 || frame[4] > 1 || frame[9] != 0xef ||
        checksum(frame) != (uint16_t(frame[7]) << 8 | frame[8])) return false;
    command = frame[3];
    parameter = uint16_t(frame[5]) << 8 | frame[6];
    return true;
}

void AudioController::transition(Phase phase, uint32_t now) {
    phase_ = phase;
    phaseAt_ = now;
}

void AudioController::enable(uint32_t now) {
    if (enabled()) return;
    queued_ = 0;
    rxUsed_ = 0;
    sentBefore_ = false;
    stopTimed_ = false;
    transition(Phase::resetting, now);
}

bool AudioController::add(uint8_t folder, uint16_t file, uint8_t volume) {
    if (!file || !volume) return false; // No sound or silent volume.
    if (file > 255 || volume > 30) { ++dropped_; return false; }
    if (queued_ == queueCapacity) {
        // A pending signal must not displace a newly requested alarm. Never interrupt active playback.
        if (folder != 1 || pending_[queued_-1].folder == 1) { ++dropped_; return false; }
        --queued_;
        ++dropped_;
    }
    unsigned index = queued_;
    if (folder == 1) {
        while (index && pending_[index-1].folder != 1) {
            pending_[index] = pending_[index-1];
            --index;
        }
    }
    pending_[index] = {folder,static_cast<uint8_t>(file),volume};
    ++queued_;
    return true;
}

unsigned AudioController::enqueue(const AlertEvents& events, const AlertConfig& config,
                                  uint16_t localMinute, bool speakHour) {
    if (!enabled()) return 0;
    unsigned accepted = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& alarm = config.alarms[i];
        if (events.alarmMask & (1u << i)) accepted += add(1, alarm.sound, alarm.volume);
    }
    if (events.signal) {
        if (speakHour && localMinute >= 1440) ++dropped_;
        else if (speakHour && localMinute % 60 == 0) {
            // Legacy midnight announcement is track 24, all others use the hour 1..23.
            const unsigned hour = localMinute / 60;
            accepted += add(3, static_cast<uint16_t>(hour ? hour : 24), config.signal.volume);
        } else accepted += add(2, config.signal.sound, config.signal.volume);
    }
    return accepted;
}

void AudioController::dropPending() {
    dropped_ += queued_;
    queued_ = 0;
}

void AudioController::stop() {
    if (!enabled()) return;
    dropPending();
    if (phase_ == Phase::resetting || phase_ == Phase::warming || phase_ == Phase::stopping) return;
    phase_ = Phase::stopping;
    stopTimed_ = false;
}

bool AudioController::send(AudioTransport& transport, uint32_t now, uint8_t command, uint16_t parameter) {
    if (sentBefore_ && !elapsed(now, lastSend_, commandGapMs)) return false;
    uint8_t frame[audioFrameSize];
    audioFrame(command, parameter, frame);
    if (!transport.send(frame, sizeof frame)) return false;
    lastSend_ = now;
    sentBefore_ = true;
    ++sent_;
    return true;
}

void AudioController::sendFailed(uint32_t now, bool includeCurrent) {
    ++sendFailures_;
    if (includeCurrent) ++dropped_;
    dropPending();
    transition(phase_ == Phase::resetting ? Phase::disabled : Phase::idle, now);
}

void AudioController::receiveFrame(uint8_t command, uint32_t now) {
    ++received_;
    if ((command == finishedUsb || command == finishedCard) && phase_ == Phase::playing) {
        ++finished_;
        transition(Phase::cooldown, now);
    } else if (command == errorResponse) {
        ++moduleErrors_;
        if (phase_ == Phase::playing || phase_ == Phase::play || phase_ == Phase::gap) {
            phase_ = Phase::stopping;
            stopTimed_ = false;
        }
    }
}

void AudioController::receive(AudioTransport& transport, uint32_t now) {
    // Bounded input budget per foreground iteration even with a noisy serial line.
    uint8_t byte;
    for (unsigned budget = 0; budget < 32 && transport.readByte(byte); ++budget) {
        if (!rxUsed_ && byte != 0x7e) continue;
        rx_[rxUsed_++] = byte;
        if ((rxUsed_ == 2 && rx_[1] != 0xff) || (rxUsed_ == 3 && rx_[2] != 0x06)) {
            rxUsed_ = byte == 0x7e ? 1 : 0;
            if (rxUsed_) rx_[0] = byte;
        }
        if (rxUsed_ < audioFrameSize) continue;
        uint8_t command; uint16_t parameter;
        if (decodeAudioFrame(rx_, command, parameter)) {
            rxUsed_ = 0;
            receiveFrame(command, now);
        } else {
            // Keep a possible frame prefix after an interrupted or corrupted message.
            unsigned start = 1;
            while (start < audioFrameSize && rx_[start] != 0x7e) ++start;
            rxUsed_ = static_cast<uint8_t>(audioFrameSize - start);
            if (rxUsed_) memmove(rx_, rx_ + start, rxUsed_);
        }
    }
}

void AudioController::poll(AudioTransport& transport, uint32_t now) {
    if (!enabled()) return;
    receive(transport, now);
    switch (phase_) {
        case Phase::disabled: return;
        case Phase::resetting:
            if (send(transport, now, resetCommand, 0)) transition(Phase::warming, now);
            else if (elapsed(now, phaseAt_, sendTimeoutMs)) sendFailed(now, false);
            return;
        case Phase::warming:
            if (elapsed(now, phaseAt_, startupMs)) transition(Phase::idle, now);
            return;
        case Phase::idle:
            if (queued_) {
                current_ = pending_[0];
                --queued_;
                for (unsigned i = 0; i < queued_; ++i) pending_[i] = pending_[i+1];
                transition(Phase::volume, now);
            }
            return;
        case Phase::volume:
            if (send(transport, now, volumeCommand, current_.volume)) transition(Phase::gap, now);
            else if (elapsed(now, phaseAt_, sendTimeoutMs)) sendFailed(now, true);
            return;
        case Phase::gap:
            if (elapsed(now, phaseAt_, commandGapMs)) transition(Phase::play, now);
            return;
        case Phase::play:
            if (send(transport, now, folderCommand, uint16_t(current_.folder) << 8 | current_.file))
                transition(Phase::playing, now);
            else if (elapsed(now, phaseAt_, sendTimeoutMs)) sendFailed(now, true);
            return;
        case Phase::playing:
            if (elapsed(now, phaseAt_, playbackTimeoutMs)) {
                ++playbackTimeouts_;
                phase_ = Phase::stopping;
                stopTimed_ = false;
            }
            return;
        case Phase::stopping:
            if (!stopTimed_) { stopTimed_ = true; phaseAt_ = now; }
            if (send(transport, now, stopCommand, 0)) transition(Phase::cooldown, now);
            else if (elapsed(now, phaseAt_, sendTimeoutMs)) sendFailed(now, false);
            return;
        case Phase::cooldown:
            if (elapsed(now, phaseAt_, commandGapMs)) transition(Phase::idle, now);
            return;
    }
}
}
