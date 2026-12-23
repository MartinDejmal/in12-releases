#include "wifi_setup.h"
#include <assert.h>
#include <string.h>

using namespace in12;

namespace {
class Form : public AdminForm {
public:
    const char* names[4] = {"ssid","password","remember","confirm"};
    const char* values[4] = {"Home network","password123","1","1"};
    size_t items = 4;
    bool broken = false;
    size_t count() const override { return items; }
    bool read(size_t i,char* key,size_t kc,char* value,size_t vc) const override {
        if (broken || i >= 4 || strlen(names[i])>=kc || strlen(values[i])>=vc)
            return false;
        strcpy(key,names[i]);
        strcpy(value,values[i]);
        return true;
    }
};
}

int main() {
    WifiSetup automatic;
    const uint32_t boot = UINT32_MAX-16000;
    assert(!automatic.updateConnection(boot,false));
    assert(!automatic.updateConnection(boot+29999,false));
    assert(automatic.updateConnection(boot+30000,false));
    assert(!automatic.open(boot+30100));
    assert(automatic.poll(boot+330000)==WifiSetupEvent::expired);
    assert(!automatic.updateConnection(boot+330001,false));
    assert(!automatic.updateConnection(boot+330002,true));
    assert(!automatic.updateConnection(boot+330010,false));
    assert(!automatic.updateConnection(boot+360011,false));
    assert(!automatic.updateConnection(boot+360012,true));
    assert(!automatic.updateConnection(boot+390012,true));
    assert(!automatic.updateConnection(boot+390013,false));
    assert(automatic.updateConnection(boot+420013,false));
    automatic.close();
    assert(!automatic.updateConnection(boot+420014,false));
    assert(automatic.open(boot+420015));
    assert(automatic.remainingMs(boot+420015)==300000);
    // Valid UTF-8 includes printable Czech, non-Latin scripts and emoji.
    assert(validWifiSsid("Home network"));
    assert(validWifiSsid("Praha-\xc5\xbd" "i\xc5\xbe" "kov"));
    assert(validWifiSsid("\xe6\x97\xa5\xe6\x9c\xac"));
    assert(validWifiSsid("\xf0\x9f\x8c\x90"));
    assert(!validWifiSsid(""));
    assert(!validWifiSsid(nullptr));
    assert(!validWifiSsid("A\nB"));
    assert(!validWifiSsid("A\x7f"));
    assert(!validWifiSsid("A\xc2\x85"));
    assert(!validWifiSsid("\x80"));
    assert(!validWifiSsid("\xc0\xaf"));
    assert(!validWifiSsid("\xe0\x80\xaf"));
    assert(!validWifiSsid("\xed\xa0\x80"));
    assert(!validWifiSsid("\xf4\x90\x80\x80"));
    assert(!validWifiSsid("\xf0\x9f"));
    assert(!validWifiSsid("\xe2\x80\xae"));
    assert(!validWifiSsid("\xef\xbb\xbf"));
    char ssid[34];
    memset(ssid,'s',32);
    ssid[32]=0;
    assert(validWifiSsid(ssid));
    ssid[32]='s'; ssid[33]=0;
    assert(!validWifiSsid(ssid));

    WifiSetup setup;
    assert(setup.state()==WifiSetupState::inactive);
    assert(!setup.canTest(0) && !setup.beginTest(0));
    assert(!setup.updateButtons(0,true,false));
    assert(!setup.updateButtons(1000,true,true));
    assert(!setup.updateButtons(3999,true,true));
    assert(!setup.updateButtons(3999,false,true));
    assert(!setup.updateButtons(4000,true,true));
    assert(setup.updateButtons(7000,true,true));
    assert(setup.state()==WifiSetupState::recovery && setup.remainingMs(7000)==300000);
    assert(!setup.updateButtons(7001,true,true));
    assert(setup.canTest(282000));  // Exactly 25 s remain.
    assert(!setup.canTest(282001));
    assert(!setup.beginTest(282001));
    assert(setup.beginTest(8000));
    assert(setup.state()==WifiSetupState::testing && setup.testRemainingMs(8000)==25000);
    assert(!setup.beginTest(8001));
    assert(setup.poll(32999)==WifiSetupEvent::none);
    assert(setup.poll(33000)==WifiSetupEvent::testTimedOut);
    assert(setup.state()==WifiSetupState::recovery);
    assert(setup.testFinished(33000,true)==WifiSetupEvent::none);
    assert(setup.beginTest(33001));
    assert(setup.testFinished(33010,false)==WifiSetupEvent::testFailed);
    assert(setup.state()==WifiSetupState::recovery);
    assert(setup.beginTest(33011));
    assert(setup.testFinished(33020,true)==WifiSetupEvent::connected);
    assert(setup.state()==WifiSetupState::succeeded && setup.remainingMs(33020)==273980);
    assert(!setup.canTest(33020));
    assert(!setup.updateButtons(34000,true,true));
    assert(!setup.updateButtons(34001,false,true));
    assert(!setup.updateButtons(34002,true,true));
    assert(!setup.updateButtons(37002,true,true));
    assert(setup.poll(306999)==WifiSetupEvent::none);
    assert(setup.poll(307000)==WifiSetupEvent::expired);
    assert(setup.state()==WifiSetupState::expired);
    assert(!setup.updateButtons(340002,true,true));

    // Window and test clocks cross uint32_t rollover.
    WifiSetup wrap;
    const uint32_t start=UINT32_MAX-400;
    assert(!wrap.updateButtons(start,true,true));
    assert(wrap.updateButtons(start+3000,true,true));
    assert(wrap.beginTest(start+3001));
    assert(wrap.testFinished(start+3001+25000,true)==WifiSetupEvent::testTimedOut);
    const uint32_t end=start+3000+300000;
    assert(wrap.beginTest(end-25000));
    assert(wrap.testFinished(end,true)==WifiSetupEvent::expired);
    assert(!wrap.remainingMs(end));
    assert(!wrap.updateButtons(end,true,true));
    assert(!wrap.updateButtons(end,false,false));
    assert(!wrap.updateButtons(end+1,true,true));
    assert(wrap.updateButtons(end+3001,true,true));
    wrap.close();
    assert(wrap.state()==WifiSetupState::inactive);
    assert(!wrap.updateButtons(end+7000,true,true));

    Form form;
    WifiProfile profile{};
    strcpy(profile.ssid,"previous");
    strcpy(profile.password,"oldpassword");
    assert(decodeWifiSetupForm(form,wrap,end+7000,profile)==WifiFormResult::closed);
    WifiSetup admin;
    assert(!admin.updateButtons(0,true,true));
    assert(admin.updateButtons(3000,true,true));
    assert(decodeWifiSetupForm(form,admin,3000,profile)==WifiFormResult::ok);
    assert(!strcmp(profile.ssid,"Home network") && !strcmp(profile.password,"password123"));
    assert(profile.remember);
    form.values[2]="0";
    assert(decodeWifiSetupForm(form,admin,3000,profile)==WifiFormResult::ok && !profile.remember);
    auto expect = [&](WifiFormResult result) {
        assert(decodeWifiSetupForm(form,admin,3000,profile)==result);
        assert(!strcmp(profile.ssid,"Home network") && !strcmp(profile.password,"password123"));
    };
    form.values[0]=""; expect(WifiFormResult::invalidValue);
    form.values[0]="bad\nname"; expect(WifiFormResult::invalidValue);
    form.values[0]=ssid; expect(WifiFormResult::invalidValue);
    form.values[0]="Home network";
    form.values[1]="1234567"; expect(WifiFormResult::invalidValue);
    form.values[1]="password\n"; expect(WifiFormResult::invalidValue);
    form.values[1]="password\xc3\xa9"; expect(WifiFormResult::invalidValue);
    char password[65];
    memset(password,'p',64);
    password[64]=0;
    form.values[1]=password; expect(WifiFormResult::malformed);
    password[63]=0;
    assert(decodeWifiSetupForm(form,admin,3000,profile)==WifiFormResult::ok);
    assert(strlen(profile.password)==63);
    form.values[1]="password123";
    assert(decodeWifiSetupForm(form,admin,3000,profile)==WifiFormResult::ok);
    form.values[2]="true"; expect(WifiFormResult::invalidValue);
    form.values[2]="1";
    form.values[3]="0"; expect(WifiFormResult::confirmationRequired);
    form.values[3]="1";
    form.names[1]="ssid"; expect(WifiFormResult::duplicateField);
    form.names[1]="extra"; expect(WifiFormResult::unknownField);
    form.names[1]="password";
    form.items=3; expect(WifiFormResult::malformed);
    form.items=4;
    form.broken=true; expect(WifiFormResult::malformed);
    form.broken=false;
    assert(decodeWifiSetupForm(form,admin,278001,profile)==WifiFormResult::closed);
    assert(admin.beginTest(3001));
    assert(decodeWifiSetupForm(form,admin,3001,profile)==WifiFormResult::closed);
    clearWifiProfile(profile);
    assert(!profile.ssid[0] && !profile.password[0] && !profile.remember);
}
