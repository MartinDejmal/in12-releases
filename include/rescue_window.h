#pragma once
#include <stdint.h>

namespace in12 {
// One independent, password-protected entry window per outage. Never
// preempt a normal Wi-Fi provisioning attempt or interrupt the clock.
class RescueWindow {
public:
    enum class Action { none, open, close };
    Action poll(uint32_t now,bool connected,bool configuring) {
        if (connected || configuring) {
            const bool close=state_==State::open;
            state_=State::idle;
            return close?Action::close:Action::none;
        }
        switch (state_) {
        case State::idle:
            since_=now;
            state_=State::waiting;
            break;
        case State::waiting:
            if (now-since_>=60000) {
                since_=now;
                state_=State::open;
                return Action::open;
            }
            break;
        case State::open:
            if (now-since_>=300000) {
                state_=State::expired;
                return Action::close;
            }
            break;
        case State::expired: break;
        }
        return Action::none;
    }
private:
    enum class State { idle, waiting, open, expired };
    State state_=State::idle;
    uint32_t since_=0;
};
}
