#include "ntp_sync.h"
#include <assert.h>
#include <string.h>

using namespace in12;
constexpr uint32_t server = 0xc0000201;
constexpr uint64_t nonce = 0xfedcba9876543210ULL;

static uint64_t timestamp(EpochSeconds seconds, unsigned milliseconds) {
    return (uint64_t(uint32_t(seconds + 2208988800LL)) << 32) |
        ((uint64_t(milliseconds) << 32) / 1000);
}

static void write64(uint8_t* bytes, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
        bytes[i] = static_cast<uint8_t>(value >> (56-8*i));
}

static void answer(uint8_t (&response)[48], const uint8_t (&request)[48],
                   EpochSeconds receiveSeconds, unsigned receiveMs,
                   EpochSeconds transmitSeconds, unsigned transmitMs) {
    memset(response, 0, sizeof(response));
    response[0] = 0x24; // version 4, mode 4
    response[1] = 2;
    memcpy(response + 24, request + 40, 8);
    write64(response + 32, timestamp(receiveSeconds,receiveMs));
    write64(response + 40, timestamp(transmitSeconds,transmitMs));
}

static void ready(NtpSync& sync, uint32_t now) {
    sync.setEnabled(true,now);
    sync.setOnline(true,now);
    assert(sync.due(now));
}

int main() {
    uint8_t request[48], response[48];
    NtpSample sample{1234,123,999};
    NtpSync sync;
    assert(!sync.due(0));
    sync.setOnline(true,0);
    assert(!sync.due(0));
    sync.setEnabled(true,0);
    assert(sync.due(0) && !sync.pending());
    assert(!sync.begin(0,0,nonce,request));
    assert(!sync.begin(0,server,0,request));
    assert(sync.begin(0,server,nonce,request));
    assert(request[0] == 0x23 && request[1] == 0);
    assert(request[40] == 0xfe && request[47] == 0x10);
    assert(sync.pending() && !sync.due(0) && !sync.requestNow(0));
    constexpr EpochSeconds unix2026 = 1767225600;
    answer(response,request,unix2026,0,unix2026,250);
    assert(sync.receive(500,server+1,123,response,sizeof(response),sample) == NtpResult::wrongEndpoint);
    assert(sync.receive(500,server,124,response,sizeof(response),sample) == NtpResult::wrongEndpoint);
    assert(sync.receive(500,server,123,response,47,sample) == NtpResult::malformed);
    assert(sync.receive(500,server,123,nullptr,48,sample) == NtpResult::malformed);
    response[0] = 0x23;
    assert(sync.receive(500,server,123,response,48,sample) == NtpResult::notServer);
    response[0] = 0x24;
    response[31] ^= 1;
    assert(sync.receive(500,server,123,response,48,sample) == NtpResult::badOriginate);
    response[31] ^= 1;
    assert(sample.utc == 1234 && sample.millisecond == 123 && sample.roundTripMs == 999);
    assert(sync.pending());
    assert(sync.receive(500,server,123,response,48,sample) == NtpResult::ok);
    assert(sample.utc == unix2026 && sample.millisecond == 375 && sample.roundTripMs == 500);
    assert(!sync.pending() && sync.hasSuccess() && sync.lastSuccessMs() == 500);
    assert(sync.receive(501,server,123,response,48,sample) == NtpResult::unsolicited);
    assert(!sync.due(500 + ntpSuccessIntervalMs - 1));
    assert(sync.due(500 + ntpSuccessIntervalMs));

    // At the era rollover a pre-wrap receive time and later transmit time
    // are in different 32-bit timestamp eras.
    NtpSync rollover;
    const uint32_t start = UINT32_MAX-100;
    ready(rollover,start);
    assert(rollover.begin(start,server,nonce,request));
    constexpr EpochSeconds eraBoundary = 2085978496LL; // 2036-02-07 06:28:16 UTC
    answer(response,request,eraBoundary-1,750,eraBoundary,250);
    assert(response[32] == 0xff && response[40] == 0);
    assert(rollover.receive(start+1000,server,123,response,48,sample) == NtpResult::ok);
    assert(sample.utc == eraBoundary && sample.millisecond == 500);
    assert(sample.roundTripMs == 1000);
    assert(rollover.requestNow(1000));
    assert(!rollover.begin(1000,server,nonce,request));
    assert(rollover.begin(1000,server,nonce+1,request));
    constexpr EpochSeconds unix2099 = 4102444790LL;
    answer(response,request,unix2099,0,unix2099,0);
    assert(rollover.receive(1000,server,123,response,48,sample) == NtpResult::ok);
    assert(sample.utc == unix2099);

    // Timeouts and retry intervals, with the millisecond counter wrapping.
    NtpSync retry;
    ready(retry,start);
    assert(retry.begin(start,server,nonce,request));
    retry.poll(start+2999);
    assert(retry.pending());
    retry.poll(start+3000);
    assert(!retry.pending() && retry.lastResult() == NtpResult::timeout);
    assert(!retry.due(start+3000+59999));
    assert(retry.due(start+3000+60000));
    uint32_t now = start+3000+60000;
    uint32_t nextWait = 120000;
    for (unsigned i = 0; i < 9; ++i) {
        assert(retry.due(now));
        retry.networkFailure(now);
        assert(!retry.due(now+nextWait-1));
        assert(retry.due(now+nextWait));
        now += nextWait;
        nextWait = nextWait >= 1800000 ? 3600000 : nextWait*2;
    }
    assert(retry.begin(now,server,nonce+1,request));
    retry.setOnline(false,now);
    assert(!retry.pending() && !retry.due(now));
    retry.setOnline(true,now+1);
    assert(retry.due(now+1));
    retry.setEnabled(false,now+2);
    assert(!retry.due(now+3));

    for (unsigned failure = 0; failure < 6; ++failure) {
        NtpSync bad;
        ready(bad,0);
        assert(bad.begin(0,server,nonce,request));
        answer(response,request,unix2026,0,unix2026,0);
        NtpResult expected = NtpResult::implausible;
        switch (failure) {
            case 0: response[0] = 0xe4; expected = NtpResult::unsynchronized; break;
            case 1: response[1] = 16; expected = NtpResult::unsynchronized; break;
            case 2: memset(response+40,0,8); break;
            case 3: write64(response+40,timestamp(unix2026-1,0)); break;
            case 4: write64(response+40,timestamp(unix2026+5,0)); break;
            case 5: write64(response+40,timestamp(0,0)); break;
        }
        NtpSample unchanged{99,900,77};
        assert(bad.receive(500,server,123,response,48,unchanged) == expected);
        assert(unchanged.utc == 99 && unchanged.millisecond == 900);
        assert(!bad.pending() && !bad.hasSuccess());
    }

    NtpSync kod;
    ready(kod,0);
    assert(kod.begin(0,server,nonce,request));
    answer(response,request,unix2026,0,unix2026,0);
    response[1] = 0;
    response[0] = 0xe4;
    response[2] = 13;
    memcpy(response+12,"RATE",4);
    assert(kod.receive(500,server,123,response,48,sample) == NtpResult::kissOfDeath);
    assert(!kod.requestNow(501));
    kod.setOnline(false,502);
    kod.setOnline(true,503);
    assert(!kod.due(503));
    assert(!kod.due(500+8192000-1));
    assert(kod.due(500+8192000));

    NtpSync deny;
    ready(deny,0);
    assert(deny.begin(0,server,nonce,request));
    answer(response,request,unix2026,0,unix2026,0);
    response[1] = 0;
    memcpy(response+12,"DENY",4);
    assert(deny.receive(500,server,123,response,48,sample) == NtpResult::denied);
    assert(!deny.due(500+86400000-1));
    assert(deny.due(500+86400000));

    NtpSync late;
    ready(late,0);
    assert(late.begin(0,server,nonce,request));
    answer(response,request,unix2026,0,unix2026,0);
    assert(late.receive(3000,server,123,response,48,sample) == NtpResult::timeout);
    assert(!late.pending() && !late.hasSuccess());
}
