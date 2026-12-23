#pragma once
#include <stdint.h>

namespace in12 {
// All checks are supplied by the HTTP/authentication layer. A request
// cannot derive authorization or CSRF validity from user-submitted flags.
struct RestartRequest {
    bool post;
    bool authorized;
    bool csrfValid;
    bool confirmed;
};

enum class RestartResult {
    accepted, methodNotAllowed, unauthorized, csrfFailed, confirmationRequired, busy
};
enum class RestartState {
    idle, waitingResponse, waitingStorage, waitingDisplayStop, waitingRestart,
    issued, cancelled, failed
};
enum class RestartAction { none, blankDisplay, restartDevice };

// Single foreground executor. Callbacks carry an internal ticket, distinct
// from the request's authentication credentials or CSRF token.
class RestartController {
public:
    RestartResult request(const RestartRequest& request, uint32_t& ticket);

    // Report completion of the successful HTTP response, or its failure.
    bool responseFinished(uint32_t ticket, bool delivered);

    // storageIdle includes the absence of queued/in-progress writes.
    // The returned action is emitted exactly once. For blankDisplay use
    // stopDisplay() and then report the outcome using displayStopped().
    RestartAction nextAction(bool storageIdle);
    bool displayStopped(uint32_t ticket, bool success);

    RestartState state() const { return state_; }
    uint32_t ticket() const { return ticket_; }

private:
    RestartState state_ = RestartState::idle;
    uint32_t ticket_ = 0;
};
}
