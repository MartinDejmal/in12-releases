#include "display_view.h"
#include <cassert>
#include <cstring>
#include <cstdio>

struct Bus { void set(unsigned, bool) {} };
int main() {
    using namespace in12;
    Bus bus;
    DisplayScan scan;
    CathodeStats stats;
    auto frame = [&]() { for (int i=0; i<400; ++i) scan.tick(bus,&stats); };
    char json[240];
    assert(displayJson(scan.snapshot(),TimeSource::unavailable,json,sizeof(json)));
    assert(strstr(json, R"("valid":false)") && strstr(json,"[-1,-1,-1,-1]"));
    assert(!displayJson(scan.snapshot(),TimeSource::rtc,json,10));
    scan.submit(hhmm(12,39,5,true),3);
    frame();
    assert(stats.ticks(0,1)==49 && stats.ticks(3,9)==49);
    scan.submit(hhmm(12,40,5,false),3);
    for(int i=0;i<18;i++) frame();
    assert(displayJson(scan.snapshot(),TimeSource::rtc,json,sizeof(json)));
    assert(strstr(json, R"("digits":[1,2,4,0],"previous":[1,2,3,9],"blend":[1.00,1.00,0.50,0.50])"));
    assert(strstr(json, R"("colon":false,"brightness":5,"service":false,"source":"RTC","valid":true)"));
    puts(json);
    assert(scan.startService({1,7,100,900}));
    frame();
    assert(displayJson(scan.snapshot(),TimeSource::rtc,json,sizeof(json)));
    assert(strstr(json,"[-1,-1,-1,7]") && strstr(json,R"("service":true)"));
    puts(json);
    scan.stopService();
    const auto before = stats.ticks(0,7);
    // Both halves of the AP passphrase, including the separator, stay private.
    scan.pairDigits(7777,false);
    frame();
    scan.pairDigits(7654,true);
    for (int i=0;i<5;++i) {
        frame();
        assert(displayJson(scan.snapshot(),TimeSource::rtc,json,sizeof(json)));
        assert(strstr(json,R"("colon":false)") && strstr(json,R"("pairing":true)") && !strstr(json,"7"));
    }
    assert(before == stats.ticks(0,7));
    scan.submit(hhmm(12,40,5,false),3);
    for (int i=0;i<400;++i) {
        scan.tick(bus,&stats);
        assert(displayJson(scan.snapshot(),TimeSource::rtc,json,sizeof(json)));
        assert(!strstr(json,"7"));
    }
    frame();
    assert(displayJson(scan.snapshot(),TimeSource::rtc,json,sizeof(json)));
    assert(strstr(json,"[1,2,4,0]") && strstr(json,R"("service":false)"));
}
