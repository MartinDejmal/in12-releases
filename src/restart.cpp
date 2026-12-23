#include "restart.h"

namespace in12 {
RestartResult RestartController::request(const RestartRequest& request, uint32_t& ticket) {
    if (!request.post) return RestartResult::methodNotAllowed;
    if (!request.authorized) return RestartResult::unauthorized;
    if (!request.csrfValid) return RestartResult::csrfFailed;
    if (!request.confirmed) return RestartResult::confirmationRequired;
    if (state_ != RestartState::idle && state_ != RestartState::cancelled &&
        state_ != RestartState::failed) return RestartResult::busy;

    ++ticket_;
    if (!ticket_) ++ticket_;
    ticket = ticket_;
    state_ = RestartState::waitingResponse;
    return RestartResult::accepted;
}

bool RestartController::responseFinished(uint32_t ticket, bool delivered) {
    if (ticket != ticket_ || state_ != RestartState::waitingResponse) return false;
    state_ = delivered ? RestartState::waitingStorage : RestartState::cancelled;
    return true;
}

RestartAction RestartController::nextAction(bool storageIdle) {
    if (!storageIdle) return RestartAction::none;
    if (state_ == RestartState::waitingStorage) {
        state_ = RestartState::waitingDisplayStop;
        return RestartAction::blankDisplay;
    }
    if (state_ == RestartState::waitingRestart) {
        state_ = RestartState::issued;
        return RestartAction::restartDevice;
    }
    return RestartAction::none;
}

bool RestartController::displayStopped(uint32_t ticket, bool success) {
    if (ticket != ticket_ || state_ != RestartState::waitingDisplayStop) return false;
    state_ = success ? RestartState::waitingRestart : RestartState::failed;
    return true;
}
}
