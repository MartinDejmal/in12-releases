#include "rescue_auth.h"
#include <assert.h>
#include <string.h>

using namespace in12;
namespace {
using R = RescueAuthResult;
constexpr uint32_t first = 0xc0a80402;
constexpr uint32_t second = 0xc0a80403;
constexpr const char* correct = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char* incorrect = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr const char* token = "0123456789abcdef0123456789abcdef";
constexpr const char* otherToken = "abcdef0123456789abcdef0123456789";

void testSession() {
    RescueSession session;
    assert(!session.active(0) && !session.locked(0));
    assert(!session.authorized(0,first,token));
    assert(session.authenticate(5,0,correct,correct,token) == R::badClient);
    assert(session.authenticate(5,0xe0000001,correct,correct,token) == R::badClient);
    assert(session.authenticate(5,UINT32_MAX,correct,correct,token) == R::badClient);
    assert(session.authenticate(5,first,correct,nullptr,token) == R::badKey);
    assert(session.authenticate(5,first,correct,correct,"short") == R::badToken);
    assert(session.authenticate(5,first,correct,correct,token) == R::ok);
    assert(session.active(5));
    assert(session.authorized(5,first,token));
    assert(!session.authorized(5,second,token));
    assert(!session.authorized(5,first,otherToken));
    assert(!session.authorized(5,first,nullptr));
    assert(!session.authorized(5,first,"0123456789abcdef0123456789abcdef0"));
    assert(session.authenticate(6,second,correct,correct,otherToken) == R::occupied);
    assert(session.authorized(6,first,token));
    assert(session.authenticate(7,first,correct,correct,otherToken) == R::ok);
    assert(!session.authorized(7,first,token) && session.authorized(7,first,otherToken));
    assert(session.authorized(7 + RescueSession::sessionMs - 1,first,otherToken));
    assert(!session.authorized(7 + RescueSession::sessionMs,first,otherToken)); // No sliding expiry.
    assert(!session.active(7 + RescueSession::sessionMs));
    assert(session.authenticate(8 + RescueSession::sessionMs,second,correct,correct,token) == R::ok);
    session.revoke();
    assert(!session.authorized(9 + RescueSession::sessionMs,second,token));
}

void testThrottle() {
    RescueSession session;
    assert(session.authenticate(0,first,correct,correct,token) == R::ok);
    for (unsigned i = 0; i < RescueSession::maxAttempts-1; ++i) {
        assert(session.authenticate(100+i, i % 2 ? first : second, incorrect,correct,otherToken) == R::badKey);
        assert(!session.locked(100+i));
    }
    const uint32_t lockAt = 100+RescueSession::maxAttempts-1;
    assert(session.authenticate(lockAt,second,nullptr,correct,otherToken) == R::locked);
    assert(session.authorized(lockAt,first,token)); // Guessing cannot evict the live session.
    assert(session.authenticate(lockAt+1,first,correct,correct,otherToken) == R::locked);
    session.revoke();
    assert(session.locked(lockAt+2) && !session.active(lockAt+2));
    assert(session.authenticate(lockAt+RescueSession::lockMs-1,first,correct,correct,otherToken) == R::locked);
    assert(!session.locked(lockAt+RescueSession::lockMs));
    assert(session.authenticate(lockAt+RescueSession::lockMs,first,correct,correct,otherToken) == R::ok);
}

void testWindowsAndWrap() {
    RescueSession session;
    const uint32_t start = UINT32_MAX-10;
    for (unsigned i=0;i<RescueSession::maxAttempts-1;++i)
        assert(session.authenticate(start+i,first,nullptr,correct,token)==R::badKey);
    // The failed-attempt interval expires even when the clock wraps.
    uint32_t later = start + RescueSession::attemptWindowMs;
    assert(session.authenticate(later,second,incorrect,correct,token)==R::badKey);
    assert(!session.locked(later));
    assert(session.authenticate(later+1,first,correct,correct,token)==R::ok);
    // Invalid tokens do not rotate a live token.
    assert(session.authenticate(later+2,first,correct,correct,"0123456789abcdef0123456789abcdeF")==R::badToken);
    assert(session.authorized(later+2,first,token));
    session.revoke();
    assert(session.authenticate(start,first,correct,correct,token)==R::ok);
    assert(session.authorized(start+RescueSession::sessionMs-1,first,token));
    assert(!session.authorized(start+RescueSession::sessionMs,first,token));

    RescueSession lock;
    for (unsigned i=0;i<RescueSession::maxAttempts-1;++i)
        assert(lock.authenticate(start+i,first,incorrect,correct,token)==R::badKey);
    assert(lock.authenticate(start+RescueSession::maxAttempts-1,first,incorrect,correct,token)==R::locked);
    const uint32_t lockedAt=start+RescueSession::maxAttempts-1;
    assert(lock.locked(lockedAt+RescueSession::lockMs-1));
    assert(!lock.locked(lockedAt+RescueSession::lockMs));
    assert(lock.authenticate(lockedAt+RescueSession::lockMs,first,correct,correct,token)==R::ok);
}

void testMalformedHashes() {
    RescueSession session;
    const char* invalid[] = {nullptr, "", token, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    for (unsigned i=0;i<sizeof invalid/sizeof invalid[0];++i) {
        assert(session.authenticate(i,first,invalid[i],correct,token)==(i==4 ? R::locked : R::badKey));
    }
    assert(!session.active(5));
}
}
int main() {testSession();testThrottle();testWindowsAndWrap();testMalformedHashes();}
