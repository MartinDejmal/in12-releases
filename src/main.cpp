// Local firmware uploads only. No legacy FS access or remote rollout.
#include <Arduino.h>
#ifdef IN12_TRIAL
#include "trial_app.h"
#endif
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Wire.h>
#include <WiFiUdp.h>
#include <ESP8266mDNS.h>
#include <user_interface.h>
#include <flash_hal.h>
#include <Updater.h>
#include <BearSSLHelpers.h>
#include "arduino_channel.h"
#include "local_writer.h"
#include "manual_time.h"
#include "rtc_wire.h"
#include "rtc_auto_init.h"
#ifndef IN12_LAB_LITTLEFS
#include "sector_esp.h"
#endif
#include "wifi_setup.h"
#include "alert_settings.h"
#include "led_esp.h"
#ifdef IN12_AUDIO_DFPLAYER
#include "audio_esp.h"
#endif
#include "settings.h"
#include "restart.h"
#include "admin.h"
#include "lab_storage.h"
#include "ntp_sync.h"
#include "ntp_server.h"
#include "clock_time.h"
#include "display_view.h"
#include "web_asset.h"
#include "boot_rtc.h"
#include "rescue_auth.h"
#include "rescue_window.h"
#include "device_keys_esp.h"

namespace {
using namespace in12;
ESP8266WebServer http(80);
BootGuard bootGuard;
EspBootRtc bootRtc;
RescueSession rescueSession;
DeviceKeys deviceKeys;
uint32_t pairedAt=0;
bool backupAllowed=false;
bool rescuing=false, rescueAp=false;
TimeSource source = TimeSource::unavailable;
bool online = false, started = false;
Settings config;
AdminSession admin;
RestartController restart;
uint32_t revision = 1;
char bootId[9], imageSha256[65]={};
bool showingCode = false;
AdminStorage storageMode = AdminStorage::blocked;
SettingsLoadResult clockLoad=SettingsLoadResult::ioError,alertLoad=SettingsLoadResult::ioError;
const char* loadName(SettingsLoadResult result) {
    switch (result) {
        case SettingsLoadResult::loaded: return "loaded";
        case SettingsLoadResult::empty: return "empty";
        case SettingsLoadResult::corrupt: return "corrupt";
        case SettingsLoadResult::unsupported: return "unsupported";
        default: return "ioError";
    }
}
bool freshCalendar=false, calendarDirty=false, comparePending=false;
CalendarSample calendar;
char rawCalendar[32]={};
const char* storageName(AdminStorage mode) {
    return mode==AdminStorage::flash?"flash":mode==AdminStorage::ram?"ram":"blocked";
}
#ifdef IN12_LAB_LITTLEFS
LabStorage disk, alertDisk(true);
#else
EspSectorFlash sectorFlash;
SectorStorage disk(sectorFlash,SectorStorageKind::clock);
SectorStorage alertDisk(sectorFlash,SectorStorageKind::alerts);
#endif
bool persist(const Settings& candidate) {
    if (storageMode == AdminStorage::ram) return true;
    if (storageMode == AdminStorage::flash) {
        stopDisplay();
        const bool saved = saveSettings(disk,candidate);
        started = startDisplay();
        if (saved && started) {
            calendarDirty=false;
            freshCalendar=false;
            return true;
        }
        storageMode = AdminStorage::blocked;
    }
    return false;
}
ManualClock manual;
char currentLocal[28] = {};
bool recovery = false, showingKey = false, keyAvailable = false;
NtpSync ntp;
WiFiUDP udp;
NtpSample sample{};
bool synced = false, bound = false, mdns = false, rtcOk = false;
uint32_t lastSample = 0;
uint32_t ipv4(const IPAddress& a) {
    return uint32_t(a[0])<<24 | uint32_t(a[1])<<16 | uint32_t(a[2])<<8 | a[3];
}

void syncNetwork(uint32_t now) {
    ntp.setOnline(online,now);
    ntp.poll(now);
    if (!ntp.pending() && bound) { udp.stop(); bound = false; }
    if (ntp.due(now)) {
        IPAddress server;
        const auto kind = classifyNtpServer(config.ntpServer);
        const bool resolved = kind == ServerKind::ipv4 ? server.fromString(config.ntpServer) :
            kind == ServerKind::hostname && WiFi.hostByName(config.ntpServer,server,750) == 1;
        uint8_t packet[ntpPacketSize];
        const uint64_t nonce = (uint64_t(os_random()) << 32) | os_random();
        bound = resolved && udp.begin(0);
        if (!bound || !ntp.begin(millis(),ipv4(server),nonce,packet) ||
            !udp.beginPacket(server,ntpPort) || udp.write(packet,sizeof(packet)) != sizeof(packet) ||
            !udp.endPacket()) ntp.networkFailure(millis());
    } else if (ntp.pending() && udp.parsePacket() > 0) {
        uint8_t packet[ntpPacketSize];
        const auto server = ipv4(udp.remoteIP());
        const auto port = udp.remotePort();
        const int n = udp.read(packet,sizeof(packet));
        if (n > 0 && ntp.receive(now,server,port,packet,n,sample) == NtpResult::ok) {
            lastSample = now;
            manual.stop();
            synced = true;
            comparePending = true;
        }
    }
}
BrightnessControl brightness;
BrightnessConfig& light = config.brightness;
#ifdef IN12_BUTTONS
Buttons buttons;
#endif
PreventionScheduler prevention;
uint32_t lastRead, lastAdc;
uint16_t adc = 0;
uint32_t failures = 0;

RtcReadDiagnostic rtcReadDiagnostic;
RtcAutoInit rtcAutoInit=RtcAutoInit::waitingForBoot;
bool readRegisters(uint8_t reg, uint8_t* out, uint8_t count,
                   RtcTransferDiagnostic* diagnostic = nullptr) {
    return readRtcRegisters(Wire,reg,out,count,diagnostic);
}

void pollAlerts(uint32_t day, uint16_t minute);
bool readCalendar(CalendarSample& out) {
    rtcReadDiagnostic=RtcReadDiagnostic{};
    readRegisters(0,rtcReadDiagnostic.regs,7,&rtcReadDiagnostic.calendar);
    readRegisters(15,&rtcReadDiagnostic.statusByte,1,&rtcReadDiagnostic.status);
    return evaluateCalendarRead(rtcReadDiagnostic,out)==RtcReadResult::ok;
}
void updateClock() {
    EpochSeconds utc=0, localEpoch;
    CivilTime local;
    DisplayFrame frame{};
    rtcOk=readCalendar(calendar);
    rawCalendar[0]=0;
    const uint32_t age=millis()-lastSample;
    if (age>=86400000UL) synced=false;
    const EpochSeconds networkUtc=synced ? sample.utc+(age+sample.millisecond)/1000 : 0;
    if (rtcOk) {
        const auto& c=calendar.civil;
        snprintf(rawCalendar,sizeof rawCalendar,"%04u-%02u-%02uT%02u:%02u:%02u",
                 c.year,c.month,c.day,c.hour,c.minute,c.second);
        if (freshCalendar && calendar.legacy &&
            selectCalendar(config,calendar,RtcBasis::local,RtcEvidence::legacy)==RtcReadResult::ok) {
            freshCalendar=false;
            calendarDirty=true;
        }
        if (comparePending && synced && age<10000) {
            comparePending=false;
            if (compareCalendar(config,calendar,networkUtc)) {
                freshCalendar=false;
                calendarDirty=true;
            }
        }
    } else ++failures;
    const bool usable=rtcOk && calendarUtc(config,calendar,utc)==RtcReadResult::ok;
    if (calendarDirty && bootGuard.healthy() && storageMode==AdminStorage::flash &&
        !showingCode && !showingKey && !cathodeServiceRunning() && !rescueAp)
        persist(config);
    if (synced) utc=networkUtc;
    const bool adjusted = !synced && manual.read(millis(),utc);
    currentLocal[0] = 0;
    if ((!usable && !synced && !adjusted) ||
        !utcToLocal(utc,config.zone,local) || !toEpoch(local,localEpoch) ||
        !clockFrame(utc,config.zone,config.hour24,brightness.level(),local.second % 2 == 0,frame)) {
        source = TimeSource::unavailable;
        if (!showingCode && !showingKey) showDisplay({});
        return;
    }
    source = synced ? TimeSource::ntp : adjusted ? TimeSource::manual : TimeSource::rtc;
    snprintf(currentLocal,sizeof(currentLocal),"%04u-%02u-%02uT%02u:%02u:%02u",
             local.year,local.month,local.day,local.hour,local.minute,local.second);
    const uint32_t day = localEpoch / 86400;
    pollAlerts(day,local.hour*60 + local.minute);
    if (!started || showingCode || showingKey) return;
    showDisplay(frame,config.transition);
    if (frame.brightness && !cathodeServiceRunning() &&
        prevention.due(day,local.hour*60 + local.minute,true)) {
        // Reserve the day before activation so a power cut cannot replay it.
        Settings next = config;
        next.lastStartedDay = day;
        if (persist(next)) {
            prevention.markStarted(day);
            config.lastStartedDay = day;
            showDisplay(frame,config.transition);
            startCathodeService(prevention.program());
        }
    }
}

class HttpForm final : public AdminForm {
    static bool copy(const String& s, char* out, size_t cap) {
        if (s.length() >= cap || s.length() != strlen(s.c_str())) return false;
        memcpy(out,s.c_str(),s.length()+1);
        return true;
    }
public:
    size_t count() const override { return http.args(); }
    bool read(size_t i,char* key,size_t kc,char* val,size_t vc) const override {
        return i<count() && copy(http.argName(i),key,kc) && copy(http.arg(i),val,vc);
    }
};

void reply(int status,const char* json) {
    http.sendHeader("Cache-Control","no-store");
    http.sendHeader("X-Content-Type-Options","nosniff");
    http.send(status,"application/json",json);
}
void ok() { reply(200,R"({"ok":true})"); }
bool channelLocked();
bool allow(bool pairing = false) {
    const auto& host = http.hostHeader();
    const auto& origin = http.header("Origin");
    const auto& marker = http.header("X-IN12");
    const auto& token = http.header("X-IN12-Session");
    const bool post = http.method()==HTTP_POST;
    if (rescueAp && !rescuing && http.client().localIP()==WiFi.softAPIP() &&
        !http.uri().startsWith("/api/rescue/")) {
        reply(403,R"({"error":"rescue"})");
        return false;
    }
    if ((host != http.client().localIP().toString() &&
         (host != "in12-lab.local" || !online || http.client().localIP()!=WiFi.localIP())) ||
        !requestHeader(host) || !requestHeader(origin) || !requestHeader(marker) || !requestHeader(token) ||
        !adminHeaders(requestHeader(marker),requestHeader(origin),requestHeader(host),post)) {
        reply(403,R"({"error":"origin"})");
        return false;
    }
    if (post && channelLocked() && http.uri()!="/api/arduino/close" && http.uri()!="/api/logout") {
        reply(409,R"({"error":"busy"})");
        return false;
    }
    if (!pairing && !admin.authorized(millis(),requestHeader(token),requestHeader(marker),
                                      requestHeader(origin),requestHeader(host),post)) {
        reply(401,R"({"error":"session"})");
        return false;
    }
    return true;
}

#include "device_admin.h"

bool firmwareBusy();
void tickRtcAutoInit() {
    static bool attempted=false, requestedFreshNtp=false;
    if (attempted) return;
#ifdef IN12_TRIAL
    if (!trialConfirmed) return;
#endif
    if (!bootGuard.healthy() || !bootGuard.persistenceAvailable() || !started ||
        storageMode!=AdminStorage::flash || alertMode!=AdminStorage::flash ||
        recovery || rescueAp || showingCode || showingKey ||
        cathodeServiceRunning() || firmwareBusy()) return;
    if (config.rtcEvidence==RtcEvidence::pending) {
        rtcAutoInit=RtcAutoInit::pending;
        return;
    }
    if (rtcReadDiagnostic.result!=RtcReadResult::oscillatorStopped) {
        rtcAutoInit=RtcAutoInit::noOsf;
        return;
    }
    const uint32_t now=millis();
    const uint32_t age=now-lastSample;
    if (!online || !config.ntpEnabled || !synced || age>=10000) {
        rtcAutoInit=RtcAutoInit::waitingForNtp;
        if (online && config.ntpEnabled && synced && !requestedFreshNtp && ntp.requestNow(now))
            requestedFreshNtp=true;
        return;
    }
    // Re-read both transfers immediately before committing a pending record.
    if (readCalendar(calendar) || rtcReadDiagnostic.result!=RtcReadResult::oscillatorStopped) return;
    attempted=true;
    comparePending=false;
    WireClock clock;
    rtcAutoInit=initializeRtcFromNtp(clock,rtcReadDiagnostic,config,
                                    sample.utc+(age+sample.millisecond)/1000,persist);
    ++revision;
    rtcOk=readCalendar(calendar);
    lastRead=millis()-500;
}
#include "network_admin.h"
bool rescuePeer() {
    auto& client=http.client();
    const auto peer=ipv4(client.remoteIP());
    const auto local=client.localIP();
    if (!peer || !ipv4(local)) return false;
    if (rescueAp && local==WiFi.softAPIP())
        return ((peer^ipv4(local))&0xffffff00u)==0;
    return WiFi.status()==WL_CONNECTED && local==WiFi.localIP() && ipv4(WiFi.subnetMask()) &&
           ((peer^ipv4(local))&ipv4(WiFi.subnetMask()))==0;
}
bool rescueAllowed() {
    if (!allow(true)) return false;
    if (rescuePeer() && rescueSession.authorized(millis(),ipv4(http.client().remoteIP()),
                                               requestHeader(http.header("X-IN12-Session")))) return true;
    reply(401,R"({"error":"session"})");
    return false;
}
bool uploadAllowed() { return rescuing ? rescueAllowed() : allow(); }
#include "firmware_routes.h"
bool channelLocked() { return channel.active(); }

void pairClient() {
    if (!allow(true)) return;
    if (recovery && !apClient()) return reply(403,R"({"error":"recovery"})");
    char key[8], code[5], token[33];
    if (http.args()!=1 || !HttpForm().read(0,key,sizeof(key),code,sizeof(code)) || strcmp(key,"code")) {
        reply(400,R"({"error":"code"})");
        return;
    }
    for (unsigned i=0;i<4;i++) snprintf(token+8*i,9,"%08lx",(unsigned long)os_random());
    const auto result = admin.pair(millis(),code,token,requestHeader(http.header("X-IN12")),
        requestHeader(http.header("Origin")),requestHeader(http.hostHeader()));
    if (result != PairResult::ok) {
        if (result==PairResult::locked) reply(429,R"({"error":"locked"})");
        else reply(403,R"({"error":"pairing"})");
        return;
    }
    pairedAt=millis();
    backupAllowed=true;
    char json[64];
    snprintf(json,sizeof(json),R"({"token":"%s"})",token);
    reply(200,json);
}

void applySettings() {
    if (!allow()) return;
    if (storageMode==AdminStorage::blocked) return reply(503,R"({"error":"storage"})");
    if (cathodeServiceRunning()) return reply(409,R"({"error":"service"})");
    Settings candidate;
    const auto result = decodeSettingsForm(HttpForm(),revision,config,candidate);
    if (result==SettingsFormResult::staleRevision) return reply(409,R"({"error":"revision"})");
    if (result!=SettingsFormResult::ok) return reply(422,R"({"error":"invalid"})");
    if (!persist(candidate)) return reply(503,R"({"error":"storage"})");
    const bool changed = candidate.ntpEnabled!=config.ntpEnabled ||
                         strcmp(candidate.ntpServer,config.ntpServer);
    config = candidate;
    ++revision;
    if (changed) {
        comparePending=false;
        if (bound) udp.stop();
        bound = synced = false;
        ntp = NtpSync{};
        ntp.setEnabled(config.ntpEnabled,millis());
    }
    brightness.configure(light);
    brightness.update(adc);
    prevention.configure(config.prevention);
    prevention.restoreLastStartedDay(config.lastStartedDay);
    lastRead = millis()-500;
    ok();
}

void adminRoutes() {
    deviceRoutes();
    wifiRoutes();
    firmwareRoutes();
    http.on("/api/device-backup",HTTP_POST,[] {
        if (!allow()) return;
        if (!deviceKeys.ready()) return reply(503,R"({"error":"sector"})");
        if (!backupAllowed || millis()-pairedAt>=120000 || http.args()!=1 || http.arg("confirm")!="1")
            return reply(403,R"({"error":"pairAgain"})");
        backupAllowed=false;
        char key[33],pass[21],data[112];
        deviceKeys.key(key);
        deviceKeys.password(pass);
        snprintf(data,sizeof data,R"({"rescueKey":"%s","apPassword":"%s"})",key,pass);
        reply(200,data);
        scrub(key,sizeof key);
        scrub(pass,sizeof pass);
        scrub(data,sizeof data);
    });
    http.on("/api/pair/open",HTTP_POST,[] {
        if (!allow(true)) return;
        if (recovery && !apClient()) return reply(403,R"({"error":"recovery"})");
        const uint16_t code = os_random()%10000;
        if (http.args() || !started || !admin.requestPairing(millis(),code))
            return reply(409,R"({"error":"busy"})");
        keyAvailable = showingKey = false;
        showingCode = true;
        showPairDigits(code);
        ok();
    });
    http.on("/api/pair",HTTP_POST,pairClient);
    http.on("/api/settings",HTTP_GET,[] {
        if (!allow()) return;
        static char json[1024];
        if (!settingsJson(config,revision,storageMode,json,sizeof(json)))
            return reply(500,R"({"error":"serialization"})");
        reply(200,json);
    });
    http.on("/api/settings",HTTP_POST,applySettings);
    http.on("/api/logout",HTTP_POST,[] {
        if (!allow()) return;
        admin.revoke();
        ok();
    });
    http.on("/api/ntp",HTTP_POST,[] {
        if (!allow()) return;
        if (http.args() || !ntp.requestNow(millis())) return reply(409,R"({"error":"ntp"})");
        ok();
    });
    http.on("/api/service",HTTP_POST,[] {
        if (!allow()) return;
        if (http.args()!=1 || !http.hasArg("action")) return reply(400,R"({"error":"action"})");
        if (http.arg("action")=="stop") stopCathodeService();
        else if (http.arg("action")!="start" || source==TimeSource::unavailable ||
                 !startCathodeService(config.prevention.program))
            return reply(409,R"({"error":"service"})");
        ok();
    });
    http.on("/api/restart",HTTP_POST,[] {
        if (!allow()) return;
        uint32_t ticket = 0;
        const bool confirm = http.args()==1 && http.arg("confirm")=="1";
        if (restart.request({true,true,true,confirm},ticket)!=RestartResult::accepted)
            return reply(409,R"({"error":"confirm"})");
        char json[64];
        snprintf(json,sizeof(json),R"({"ok":true,"bootId":"%s"})",bootId);
        reply(200,json);
        const bool delivered = http.client().flush(1000);
        restart.responseFinished(ticket,delivered);
    });
}

void page(const uint8_t* bytes, size_t size) {
    http.sendHeader("Content-Encoding","gzip");
    http.sendHeader("Cache-Control","no-store");
    http.sendHeader("X-Frame-Options","DENY");
    http.sendHeader("Referrer-Policy","no-referrer");
    http.send_P(200,"text/html; charset=utf-8",reinterpret_cast<const char*>(bytes),size);
}

#include "rescue_routes.h"

void routes() {
    rescueRoutes();
    adminRoutes();
    http.on("/", HTTP_GET, [] { page(indexGz,sizeof(indexGz)); });
    http.on("/index.html", HTTP_GET, [] { page(indexGz,sizeof(indexGz)); });
    http.on("/settings.html", HTTP_GET, [] { page(settingsGz,sizeof(settingsGz)); });
    http.on("/about.html", HTTP_GET, [] { page(aboutGz,sizeof(aboutGz)); });
    http.on("/about", HTTP_GET, [] { page(aboutGz,sizeof(aboutGz)); });
    http.on("/api/display", HTTP_GET, [] {
        char json[240];
        http.sendHeader("Cache-Control","no-store");
        if (displayJson(readDisplay(),source,json,sizeof(json)))
            http.send(200,"application/json",json);
        else http.send(503,"application/json","{}");
    });
    http.on("/api/cathodes", HTTP_GET, [] {
        // Read counters individually under short locks. Do not mask an entire frame.
        char json[512];
        size_t used = 0;
        json[used++] = '[';
        for (unsigned i = 0; i < 40; ++i) {
            unsigned long seconds = cathodeTicks(i/10,i%10) / 40000u;
            const int n = snprintf(json+used,sizeof(json)-used,"%lu%c",seconds,i==39?']':',');
            if (n < 0 || size_t(n) >= sizeof(json)-used) {
                http.send(503,"application/json","[]");
                return;
            }
            used += n;
        }
        http.sendHeader("Cache-Control","no-store");
        http.send(200,"application/json",json);
    });
    http.on("/debug", HTTP_GET, [] {
#if !defined(IN12_LAB_LITTLEFS) && !defined(IN12_BUTTONS) && !defined(IN12_AUDIO_DFPLAYER) && !defined(IN12_ENABLE_WS2812)
#ifdef IN12_TRIAL
        static const char profile[] PROGMEM = "IN12-HV1.0-TRIAL-I2E-4M1M";
#else
        static const char profile[] PROGMEM = "IN12-HV1.0-LOCAL-I1-LAB-4M1M";
#endif
        http.sendHeader("X-IN12-Profile",FPSTR(profile));
#endif
        static char json[1792];
        const auto& rtc=rtcReadDiagnostic;
#ifndef IN12_LAB_LITTLEFS
        auto slot=[](const SectorStorage& store,unsigned index) {
            return sectorSlotStateName(store.slotState(store.selectedBank(),index));
        };
#endif
        const int n = snprintf(json,sizeof(json),
            R"({"build":"2.0.2","bootId":"%s","imageSha256":"%s","uptimeMs":%lu,"heap":%lu,"flashBytes":%lu,"reset":%u,)"
            R"("storage":"%s","alertStorage":"%s","rtcEvidence":"%s",)"
            R"("clockLoad":"%s","alertLoad":"%s","rtcAutoInit":"%s",)"
            R"("rtcRead":"%s","rtcCalendarBus":"%s","rtcStatusBus":"%s","rtcEndCodes":[%d,%d],"rtcBytes":[%u,%u],"rtcOsf":%s,)"
#ifndef IN12_LAB_LITTLEFS
            R"("clockGeometry":%s,"clockBank":%u,"clockFree":%u,"clockSlots":["%s","%s"],)"
            R"("alertGeometry":%s,"alertBank":%u,"alertFree":%u,"alertSlots":["%s","%s"],)"
#endif
            R"("rssi":%ld,"display":%s,"rtcValid":%s,"rtcBasis":"%s","readFailures":%lu,)"
            R"("audioEnabled":%s,"audioFrames":%lu,"audioReplies":%lu,"audioFailures":%lu,"ledEnabled":%s,"ledFrames":%lu,)"
#ifdef IN12_TRIAL
            R"("alarmEvents":%lu,"signalEvents":%lu,"adc":%u,"brightness":%u,"service":%s,"ota":"%s","trialConfirmed":%s,)"
#else
            R"("alarmEvents":%lu,"signalEvents":%lu,"adc":%u,"brightness":%u,"service":%s,"ota":"local",)"
#endif
            R"("ntpEnabled":%s,"ntpSynced":%s,"ntpPending":%s,"ntpAgeSec":%lu,"ntpRttMs":%u})",
            bootId,imageSha256,millis(),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getFlashChipRealSize(),
            unsigned(ESP.getResetInfoPtr()->reason),storageName(storageMode),storageName(alertMode),
            evidenceName(config.rtcEvidence),
            loadName(clockLoad),loadName(alertLoad),rtcAutoInitName(rtcAutoInit),
            rtcReadName(rtc.result),rtcTransferName(rtc.calendar),rtcTransferName(rtc.status),
            int(rtc.calendar.endCode),int(rtc.status.endCode),unsigned(rtc.calendar.read),unsigned(rtc.status.read),
            rtc.status.ok()?((rtc.statusByte&0x80)?"true":"false"):"null",
#ifndef IN12_LAB_LITTLEFS
            disk.geometryOk()?"true":"false",unsigned(disk.selectedBank()),
            disk.blankPairCount(),slot(disk,0),slot(disk,1),
            alertDisk.geometryOk()?"true":"false",unsigned(alertDisk.selectedBank()),
            alertDisk.blankPairCount(),slot(alertDisk,0),slot(alertDisk,1),
#endif
            (long)WiFi.RSSI(),started?"true":"false",
            rtcOk?"true":"false",basisName(config.rtcBasis),
            (unsigned long)failures,audioEnabled?"true":"false",audioFrames(),audioReplies(),audioFailures(),
            ledEnabled?"true":"false",ledFrames,alarmEvents,signalEvents,unsigned(adc),unsigned(brightness.level()),
            cathodeServiceRunning()?"true":"false",
#ifdef IN12_TRIAL
            trialConfirmed?"local":"disabled",trialConfirmed?"true":"false",
#endif
            config.ntpEnabled?"true":"false",
            synced?"true":"false",ntp.pending()?"true":"false",
            (unsigned long)((millis()-lastSample)/1000),unsigned(sample.roundTripMs));
        http.sendHeader("Cache-Control","no-store");
        if (n < 0 || size_t(n) >= sizeof(json)) http.send(503,"application/json","{}");
        else http.send(200,"application/json",json);
    });
}
}

void setup() {
    blankAtBoot();
#ifdef IN12_TRIAL
    // The SV1.2 eboot copies the entire bundle, then jumps straight to
    // this app without executing the new loader. Always cross a reset first.
    if (trialDirectEntry()) {
        uint32_t empty[bootGuardWords]={};
        bootRtc.write(empty);
        ESP.restart();
        return;
    }
    if (!beginTrial()) return startRescue();
#endif
    uint32_t imageId=0;
    ESP.flashRead(0x1014,&imageId,sizeof imageId);
    bootGuard.begin(bootRtc,espBootReset(),millis(),imageId);
    snprintf(bootId,sizeof(bootId),"%08lx",(unsigned long)os_random());
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    KeySector keys;
    deviceKeys.begin(keys);
    if (bootGuard.rescue()) return startRescue();
#ifdef IN12_LAB_LITTLEFS
    const bool clockReady=disk.mount();
    const bool alertsReady=clockReady && alertDisk.ready();
#else
    const bool clockReady=disk.probe();
    const bool alertsReady=alertDisk.probe();
#endif
    clockLoad=clockReady ? loadSettings(disk,config) : SettingsLoadResult::ioError;
    alertLoad=alertsReady ? loadAlertSettings(alertDisk,alertConfig) : SettingsLoadResult::ioError;
    if (clockLoad==SettingsLoadResult::empty || clockLoad==SettingsLoadResult::loaded)
        storageMode=AdminStorage::flash;
    if (alertLoad==SettingsLoadResult::empty || alertLoad==SettingsLoadResult::loaded)
        alertMode=AdminStorage::flash;
#ifndef IN12_LAB_LITTLEFS
    if (disk.blocked()) storageMode=AdminStorage::blocked;
    if (alertDisk.blocked()) alertMode=AdminStorage::blocked;
#endif
    freshCalendar=clockLoad==SettingsLoadResult::empty && storageMode==AdminStorage::flash;
    configureAlerts();
    // Blank before starting any potentially slow network operations.
    started = startDisplay();
    if (!started) {
        bootGuard.requestRescue(BootRescueReason::display);
        return startRescue();
    }
#ifdef IN12_AUDIO_DFPLAYER
    if (audioBus.begin()) audio.enable(millis());
#endif
    identifyImage();
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.begin();
    Wire.begin(4,5);
    Wire.setClock(100000);
#ifdef IN12_BUTTONS
    pinMode(0,INPUT_PULLUP);
    pinMode(2,INPUT_PULLUP);
#endif
    brightness.configure(light);
    prevention.configure(config.prevention);
    prevention.restoreLastStartedDay(config.lastStartedDay);
    ntp.setEnabled(config.ntpEnabled,millis());
    routes();
    lastRead = millis()-500;
}

void loop() {
#ifdef IN12_TRIAL
    // Give the initial AP its full 5 minutes, then 60 seconds of stable
    // service plus margin. Rescue-only boots keep the original short limit.
    const uint32_t trialLimit = rescuing ? 180000u : 420000u;
    if (trialArmed && !trialConfirmed && millis()>=trialLimit) {
        if (started) stopDisplay();
        ESP.restart();
        return;
    }
#endif
    firmwarePoll();
    if (writer.running() || writer.committed() || channel.transferring()) {
        yield();
        return;
    }
    const uint32_t now = millis();
    rescueSession.tick(now);
    if (rescuing) {
        if (!rescueAp && now-rescueApAttempt>=30000) startRescueAp();
        handleWeb();
        yield();
        return;
    }
    if (!started) {
        // A failed display restart must not strand an unpairable admin UI.
        bootGuard.requestRescue(BootRescueReason::display);
        ESP.restart();
        return yield();
    }
#ifdef IN12_BUTTONS
    const bool first = !digitalRead(0), second = !digitalRead(2);
    auto keys = handleButtons(now,first,second);
#ifdef IN12_AUDIO_DFPLAYER
    if (keys.button1!=ButtonEvent::none && audio.busy()) {
        audio.stop();
        keys.button1 = ButtonEvent::none;
    }
#endif
    if (keys.button1 == ButtonEvent::shortPress) {
        ++revision;
        light.autoMode = !light.autoMode;
        brightness.configure(light);
    }
    if (keys.button1 == ButtonEvent::longPress) ntp.requestNow(now);
    if (keys.button2 == ButtonEvent::shortPress) stopCathodeService();
    if (keys.button2 == ButtonEvent::longPress && started && (online || recovery)) {
        const uint16_t code = os_random()%10000;
        if (admin.openPairing(now,code)) {
            keyAvailable = showingKey = false;
            showPairDigits(code);
            showingCode = true;
        }
    }
#endif
    if (setupWindow.updateConnection(now,WiFi.status()==WL_CONNECTED)) openRecovery(now);
    admin.tick(now);
    uint16_t privateCode;
    if (showingCode && !admin.pairingCode(now,privateCode)) {
        showingCode = false;
        lastRead = now-500;
    }
    if (now-lastAdc >= 100) {
        lastAdc = now;
        adc = analogRead(A0);
        brightness.update(adc);
    }
    if (now-lastRead >= 500) {
        lastRead = now;
        updateClock();
    }
    peripheralTick();
    wifiTick(millis());
    const bool connected = WiFi.status() == WL_CONNECTED;
    fallbackWindow(millis(),connected);
    if (connected != online) {
        online = connected;
        if (online) {
            mdns = MDNS.begin("in12-lab");
            if (mdns) MDNS.addService("http","tcp",80);
        } else {
            if (!recovery) admin.revoke();
            if (mdns) MDNS.close();
            mdns = false;
        }
    }
    syncNetwork(millis());
    if (mdns) MDNS.update();
    static bool serving = false;
    if (serving != (online || recovery || rescueAp)) {
        serving = online || recovery || rescueAp;
        if (serving) http.begin();
        else http.stop();
    }
    if (serving) {
        handleWeb();
        if (writer.committed() || rescueRestart) return;
    }
    // Writes run synchronously in this foreground loop. Never reset in a handler.
    if (restart.nextAction(true)==RestartAction::blankDisplay) {
        admin.revoke();
        stopDisplay();
        restart.displayStopped(restart.ticket(),true);
        if (restart.nextAction(true)==RestartAction::restartDevice) {
            bootGuard.plannedRestart();
            ESP.restart();
            return;
        }
    }
#ifdef IN12_TRIAL
    const bool ready=started && serving && online && !recovery && !rescueAp &&
        storageMode==AdminStorage::flash && alertMode==AdminStorage::flash;
    bootGuard.poll(millis(),trialConfirmed ? started && serving : ready);
    if (!trialConfirmed && ready && bootGuard.healthy() && bootGuard.persistenceAvailable() &&
        !showingCode && !showingKey && !cathodeServiceRunning()) {
        stopDisplay();
        trialConfirmed=confirmTrial();
        if (!trialConfirmed) { ESP.restart(); return; }
        started=startDisplay();
    }
#else
    bootGuard.poll(millis(),started && serving);
#endif
    tickRtcAutoInit();
    yield();
}
