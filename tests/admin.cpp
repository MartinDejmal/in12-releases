#include "admin.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

using namespace in12;

namespace {
constexpr const char* host = "192.0.2.1";
constexpr const char* origin = "http://192.0.2.1";
constexpr const char* token = "0123456789abcdef0123456789abcdef";
constexpr const char* wrongToken = "0123456789abcdef0123456789abcdee";

struct Field { const char* name; const char* value; };
class Form : public AdminForm {
public:
    Field values[18] = {
        {"revision","7"}, {"ntpServer","192.0.2.42"}, {"ntpEnabled","0"},
        {"hour24","0"}, {"offsetMinutes","-330"}, {"dst","us"},
        {"transition","12"}, {"brightness","10"}, {"autoBrightness","1"},
        {"thresholds","0,10,20,30,40,50,100,1023"}, {"hysteresis","0"},
        {"prevention","1"}, {"minuteOfDay","1439"}, {"everyDays","2"},
        {"position","255"}, {"digit","9"}, {"cycleMs","500"}, {"durationSeconds","1800"}
    };
    size_t items = 18;
    bool broken = false;
    size_t count() const override { return items; }
    bool read(size_t i, char* name, size_t nameCap, char* value, size_t valueCap) const override {
        if (broken || i >= 18 || strlen(values[i].name) >= nameCap ||
            strlen(values[i].value) >= valueCap) return false;
        strcpy(name,values[i].name);
        strcpy(value,values[i].value);
        return true;
    }
};
}

int main(int argc, char** argv) {
    // Bridge for the browser test. The browser's form goes through the firmware parser.
    if (argc > 1) {
        Settings s;
        uint32_t rev = 1;
        if (argc != 2) {
            if (argc != 37) return 2;
            Form values;
            for (int i=0;i<18;i++) values.values[i]={argv[2*i+1],argv[2*i+2]};
            Settings next;
            if (decodeSettingsForm(values,rev,s,next)!=SettingsFormResult::ok) return 3;
            s = next;
            ++rev;
        } else if (strcmp(argv[1],"--defaults")) return 2;
        char data[1024];
        if (!settingsJson(s,rev,AdminStorage::ram,data,sizeof(data))) return 4;
        puts(data);
        return 0;
    }
    struct Header {
        const char* bytes;
        size_t used;
        size_t length() const { return used; }
        const char* c_str() const { return bytes; }
    };
    Header oldOrigin{origin,strlen(origin)}, oldMarker{"1",1}, oldToken{token,32};
    assert(adminHeaders(requestHeader(oldMarker),requestHeader(oldOrigin),host,true));
    oldOrigin.used=0; // same-origin GET /api/settings after POST /api/pair
    assert(strlen(oldOrigin.c_str())!=oldOrigin.length());
    assert(!*requestHeader(oldOrigin));
    assert(adminHeaders(requestHeader(oldMarker),requestHeader(oldOrigin),host,false));
    assert(!adminHeaders(requestHeader(oldMarker),requestHeader(oldOrigin),host,true));
    oldMarker.used=oldToken.used=0;
    assert(!adminHeaders(requestHeader(oldMarker),origin,host,true));
    assert(!*requestHeader(oldToken));
    assert(!requestHeader(Header{"a\0b",3}));
    assert(adminHeaders("1",origin,host,true));
    assert(adminHeaders("1","http://nixie.local:80","nixie.local:80",true));
    assert(adminHeaders("1",nullptr,nullptr,false));
    assert(!adminHeaders("0",origin,host,true));
    assert(!adminHeaders(nullptr,origin,host,true));
    assert(!adminHeaders("1",nullptr,host,true));
    assert(!adminHeaders("1","null",host,true));
    assert(!adminHeaders("1","https://192.0.2.1",host,true));
    assert(!adminHeaders("1","http://192.0.2.1/",host,true));
    assert(!adminHeaders("1","http://192.0.2.1.evil.example",host,true));
    assert(!adminHeaders("1","http://evil.example","192.0.2.1",true));
    assert(!adminHeaders("1","http://evil/abc","evil/abc",true));

    AdminSession web;
    const uint32_t t = UINT32_MAX-900;
    assert(web.requestPairing(t,17));
    assert(!web.requestPairing(t+1,19));
    assert(web.pair(t+2,"0017",token,"1",origin,host)==PairResult::ok);
    assert(web.requestPairing(t+3,23));
    assert(web.authorized(t+4,token,"1",origin,host,true));
    for (unsigned i=0;i<3;i++) {
        assert(!web.requestPairing(t+5+i,31));
        assert(web.pair(t+5+i,"0000",wrongToken,"1",origin,host)==
               (i==2 ? PairResult::locked : PairResult::badCode));
    }
    assert(web.authorized(t+8,token,"1",origin,host,true));
    assert(!web.requestPairing(t+300006,42));
    assert(web.requestPairing(t+300007,42));
    assert(web.pair(t+300008,"0042",wrongToken,"1",origin,host)==PairResult::ok);
    assert(!web.authorized(t+300009,token,"1",origin,host,true));
    assert(web.authorized(t+300009,wrongToken,"1",origin,host,true));
    AdminSession session;
    uint16_t code = 1234;
    assert(!session.pairingCode(0,code) && code == 1234);
    assert(!session.authorized(0,token,"1",origin,host,false));
    assert(!session.openPairing(0,10000));
    const uint32_t start = UINT32_MAX-400;
    assert(session.openPairing(start,7));
    assert(session.pairingCode(start+59999,code) && code == 7);
    assert(!session.pairingCode(start+60000,code));
    assert(session.pair(start+60000,"0007",token,"1",origin,host) == PairResult::closed);
    assert(session.openPairing(start,7));
    assert(session.pair(start,"7",token,"1","http://evil.example",host) == PairResult::badHeaders);
    assert(session.pair(start,"0007",token,"0",origin,host) == PairResult::badHeaders);
    assert(session.pair(start,"7",token,"1",origin,host) == PairResult::badCode);
    assert(session.pair(start,"0007","too-short","1",origin,host) == PairResult::badToken);
    assert(session.pair(start,"0008",token,"1",origin,host) == PairResult::badCode);
    assert(session.pair(start,"0007",token,"1",origin,host) == PairResult::ok);
    assert(!session.pairingCode(start,code));
    assert(session.pair(start,"0007",token,"1",origin,host) == PairResult::closed);
    assert(session.authorized(start+899999,token,"1",origin,host,true));
    assert(session.authorized(start+899999,token,"1",nullptr,nullptr,false));
    assert(!session.authorized(start+899999,wrongToken,"1",origin,host,true));
    assert(!session.authorized(start+899999,"short","1",origin,host,true));
    assert(!session.authorized(start+899999,token,"1","http://evil.example",host,true));
    assert(!session.authorized(start+899999,token,nullptr,origin,host,true));
    assert(!session.authorized(start+900000,token,"1",origin,host,true));

    assert(session.openPairing(100,9999));
    assert(session.pair(100,"9999",token,"1",origin,host) == PairResult::ok);
    assert(session.openPairing(200,0));
    assert(!session.authorized(200,token,"1",origin,host,false));
    assert(session.pair(200,"0001",token,"1",origin,host) == PairResult::badCode);
    assert(session.pair(201,"0002",token,"1",origin,host) == PairResult::badCode);
    assert(session.pair(202,"0003",token,"1",origin,host) == PairResult::locked);
    assert(!session.pairingCode(202,code));
    assert(session.pair(203,"0000",token,"1",origin,host) == PairResult::closed);
    assert(session.openPairing(204,0));
    assert(session.pair(204,"0000",token,"1",origin,host) == PairResult::ok);
    session.revoke();
    assert(!session.authorized(205,token,"1",origin,host,false));

    Settings current, out;
    current.rtcBasis = RtcBasis::local;
    current.lastStartedDay = 20000;
    Form form;
    assert(decodeSettingsForm(form,7,current,out) == SettingsFormResult::ok);
    assert(!strcmp(out.ntpServer,"192.0.2.42") && !out.ntpEnabled && !out.hour24);
    assert(out.zone.offsetMinutes == -330 && out.zone.dst == DstRule::us);
    assert(out.transition == 12 && out.brightness.manual == 10 && out.brightness.autoMode);
    assert(out.brightness.thresholds[0] == 0 && out.brightness.thresholds[7] == 1023);
    assert(out.prevention.enabled && out.prevention.minuteOfDay == 1439);
    assert(out.prevention.program.position == 255 && out.prevention.program.digit == 9);
    assert(out.prevention.program.cycleMs == 500 && out.prevention.program.durationSeconds == 1800);
    assert(out.rtcBasis == RtcBasis::local && out.lastStartedDay == 20000);
    // Aliasing requested output and active settings remains transactional.
    Settings same = current;
    assert(decodeSettingsForm(form,7,same,same) == SettingsFormResult::ok && same.transition == 12);

    char json[900];
    assert(settingsJson(out,UINT32_MAX,AdminStorage::flash,json,sizeof json));
    assert(strstr(json,"\"revision\":4294967295") && strstr(json,"\"storage\":\"flash\""));
    assert(strstr(json,"\"ntpServer\":\"192.0.2.42\"") && strstr(json,"\"ntpEnabled\":false"));
    assert(strstr(json,"\"offsetMinutes\":-330") && strstr(json,"\"dst\":\"us\""));
    assert(strstr(json,"\"thresholds\":\"0,10,20,30,40,50,100,1023\""));
    assert(!strstr(json,"rtcBasis") && !strstr(json,"lastStartedDay") && !strstr(json,"token"));
    assert(settingsJson(out,1,AdminStorage::ram,json,sizeof json) && strstr(json,"\"storage\":\"ram\""));
    assert(settingsJson(out,1,AdminStorage::blocked,json,sizeof json) && strstr(json,"\"storage\":\"blocked\""));
    assert(!settingsJson(out,1,AdminStorage::ram,json,10) && !json[0]);

    // Rejected writes never change the active or candidate output.
    Settings untouched = current;
    auto expect = [&](SettingsFormResult result) {
        assert(decodeSettingsForm(form,7,current,untouched) == result);
        assert(untouched.zone.offsetMinutes == 60 && untouched.brightness.manual == 5 &&
               untouched.rtcBasis == RtcBasis::local && untouched.lastStartedDay == 20000);
    };
    form.values[0].value = "6"; expect(SettingsFormResult::staleRevision);
    form.values[0].value = "4294967296"; expect(SettingsFormResult::invalidValue);
    form.values[0].value = "+7"; expect(SettingsFormResult::invalidValue);
    form.values[0].value = "07"; expect(SettingsFormResult::invalidValue);
    form.values[0].value = "7";
    form.values[1].name = "revision"; expect(SettingsFormResult::duplicateField);
    form.values[1].name = "rtcBasis"; expect(SettingsFormResult::unknownField);
    form.values[1].name = "ntpServer";
    form.values[1].value = "http://server"; expect(SettingsFormResult::invalidValue);
    form.values[1].value = "example.xyz\""; expect(SettingsFormResult::invalidValue);
    form.values[1].value = "192.0.2.42";
    form.values[2].value = "true"; expect(SettingsFormResult::invalidValue);
    form.values[2].value = "0";
    form.values[4].value = "-841"; expect(SettingsFormResult::invalidValue);
    form.values[4].value = " 60"; expect(SettingsFormResult::invalidValue);
    form.values[4].value = "-0"; expect(SettingsFormResult::invalidValue);
    form.values[4].value = "-330";
    form.values[5].value = "else"; expect(SettingsFormResult::invalidValue);
    form.values[5].value = "us";
    form.values[9].value = "0,10,20,30,40,50,100"; expect(SettingsFormResult::invalidValue);
    form.values[9].value = "0,10,20,30,40,50,100,1024"; expect(SettingsFormResult::invalidValue);
    form.values[9].value = "0,10,20,30,40,50,100,99"; expect(SettingsFormResult::invalidValue);
    form.values[9].value = "0,10,20,30,40,50,100,1023,"; expect(SettingsFormResult::invalidValue);
    form.values[9].value = "0,10,20,30,40,50,100,1023";
    form.values[13].value = "0"; expect(SettingsFormResult::invalidValue);
    form.values[13].value = "2";
    form.values[14].value = "5"; expect(SettingsFormResult::invalidValue);
    form.values[14].value = "255";
    form.values[16].value = "123"; expect(SettingsFormResult::invalidValue);
    form.values[16].value = "500";
    form.values[17].value = "4294967295"; expect(SettingsFormResult::invalidValue);
    form.values[17].value = "1800";
    form.items = 17; expect(SettingsFormResult::malformed);
    form.items = 19; expect(SettingsFormResult::malformed);
    form.items = 18;
    form.broken = true; expect(SettingsFormResult::malformed);
    form.broken = false;
    assert(decodeSettingsForm(form,7,current,untouched) == SettingsFormResult::ok);

    // Longest valid server name is still serializable and safe.
    char maxHost[254];
    memset(maxHost,'a',253);
    maxHost[63] = maxHost[127] = maxHost[191] = '.';
    maxHost[253] = 0;
    form.values[1].value = maxHost;
    assert(decodeSettingsForm(form,7,current,out) == SettingsFormResult::ok);
    assert(settingsJson(out,UINT32_MAX,AdminStorage::blocked,json,sizeof json));
    assert(strstr(json,maxHost));
}
