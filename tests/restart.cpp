#include "restart.h"
#include <assert.h>

using namespace in12;

int main() {
    RestartController restart;
    assert(restart.state() == RestartState::idle);
    uint32_t ticket = 123;
    assert(restart.request({false,true,true,true},ticket) == RestartResult::methodNotAllowed);
    assert(restart.request({true,false,true,true},ticket) == RestartResult::unauthorized);
    assert(restart.request({true,true,false,true},ticket) == RestartResult::csrfFailed);
    assert(restart.request({true,true,true,false},ticket) == RestartResult::confirmationRequired);
    assert(ticket == 123 && restart.state() == RestartState::idle);
    assert(restart.nextAction(true) == RestartAction::none);

    const RestartRequest valid{true,true,true,true};
    assert(restart.request(valid,ticket) == RestartResult::accepted && ticket != 0);
    uint32_t extra = 0;
    assert(restart.request(valid,extra) == RestartResult::busy && extra == 0);
    assert(!restart.responseFinished(ticket+1,true));
    assert(!restart.displayStopped(ticket,true));
    assert(restart.nextAction(true) == RestartAction::none);
    assert(restart.responseFinished(ticket,true));
    assert(!restart.responseFinished(ticket,false));
    assert(!restart.displayStopped(ticket,true));
    assert(restart.nextAction(false) == RestartAction::none);
    assert(restart.state() == RestartState::waitingStorage);
    assert(restart.nextAction(true) == RestartAction::blankDisplay);
    assert(restart.request(valid,extra) == RestartResult::busy);
    assert(restart.nextAction(true) == RestartAction::none);
    assert(!restart.displayStopped(ticket+1,true));
    assert(restart.nextAction(true) == RestartAction::none);
    assert(restart.displayStopped(ticket,true));
    assert(!restart.displayStopped(ticket,true));

    // New storage work appeared after the display was shut down.
    assert(restart.nextAction(false) == RestartAction::none);
    assert(restart.state() == RestartState::waitingRestart);
    assert(restart.nextAction(true) == RestartAction::restartDevice);
    assert(restart.state() == RestartState::issued);
    assert(restart.nextAction(true) == RestartAction::none);
    assert(restart.request(valid,extra) == RestartResult::busy);

    RestartController cancelled;
    assert(cancelled.request(valid,ticket) == RestartResult::accepted);
    const uint32_t old = ticket;
    assert(cancelled.responseFinished(ticket,false));
    assert(cancelled.state() == RestartState::cancelled);
    assert(cancelled.nextAction(true) == RestartAction::none);
    assert(cancelled.request(valid,ticket) == RestartResult::accepted && ticket != old);
    assert(!cancelled.responseFinished(old,true));
    assert(cancelled.responseFinished(ticket,true));
    assert(cancelled.nextAction(true) == RestartAction::blankDisplay);
    assert(!cancelled.displayStopped(old,true));
    assert(cancelled.displayStopped(ticket,false));
    assert(cancelled.state() == RestartState::failed);
    assert(cancelled.nextAction(true) == RestartAction::none);
    assert(cancelled.request(valid,ticket) == RestartResult::accepted);
}
