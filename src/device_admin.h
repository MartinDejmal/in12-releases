// Foreground handlers included by main.cpp inside the board's private namespace.
class WireClock final : public RtcBus {
public:
    bool read(uint8_t reg,uint8_t* data,size_t n) override {
        return n<=7 && readRegisters(reg,data,n);
    }
    bool write(uint8_t reg,const uint8_t* data,size_t n) override {
        if (!n || n>7) return false;
        Wire.beginTransmission(0x68);
        const bool sent = Wire.write(reg)==1 && Wire.write(data,n)==n;
        return Wire.endTransmission()==0 && sent;
    }
};

void setManualTime() {
    if (!allow()) return;
    if (cathodeServiceRunning()) return reply(409,R"({"error":"service"})");
    ManualTimeRequest input;
    switch (decodeManualTimeForm(HttpForm(),revision,config.zone,input)) {
    case ManualTimeResult::staleRevision: return reply(409,R"({"error":"revision"})");
    case ManualTimeResult::ambiguousLocalTime: return reply(422,R"({"error":"ambiguous"})");
    case ManualTimeResult::nonexistentLocalTime: return reply(422,R"({"error":"nonexistent"})");
    case ManualTimeResult::ok: break;
    default: return reply(422,R"({"error":"invalid"})");
    }
    // A torn calendar write must leave a durable unknown basis across reboot.
    if (input.writeRtc && storageMode!=AdminStorage::flash)
        return reply(503,R"({"error":"storage"})");
    Settings next = config;
    next.ntpEnabled = false;
    CalendarSample target;
    if (input.writeRtc) {
        target.legacy=true;
        if (!utcToLocal(input.utc,config.zone,target.civil))
            return reply(422,R"({"error":"invalid"})");
        distrustCalendar(next,RtcEvidence::pending);
    }
    if (!persist(next)) return reply(503,R"({"error":"storage"})");
    config = next;
    ++revision;
    if (bound) udp.stop();
    bound = synced = comparePending = false;
    ntp = NtpSync{};
    ntp.setEnabled(false,millis());
    manual.set(input.utc,millis());
    lastRead = millis()-500;
    if (input.writeRtc) {
        WireClock clock;
        rtcOk=false;
        rawCalendar[0]=0;
        if (writeLegacyVerified(clock,target.civil)!=RtcWriteResult::ok ||
            selectCalendar(next,target,RtcBasis::local,RtcEvidence::manual)!=RtcReadResult::ok)
            return reply(503,R"({"error":"rtc"})");
        if (!persist(next)) return reply(503,R"({"error":"rtcStorage"})");
        config = next;
        manual.stop();
    }
    ok();
}

AlertSettings alertConfig;
AlertScheduler scheduler;
AdminStorage alertMode = AdminStorage::blocked;
uint32_t alertRevision = 1;
unsigned long alarmEvents = 0, signalEvents = 0;
#ifdef IN12_AUDIO_DFPLAYER
constexpr bool audioEnabled = true;
AudioController audio;
EspAudioTransport audioBus;
unsigned long audioFrames() { return audio.sentFrames(); }
unsigned long audioReplies() { return audio.receivedFrames(); }
unsigned long audioFailures() {
    return audio.moduleErrors()+audio.sendFailures()+audio.playbackTimeouts();
}
#else
constexpr bool audioEnabled = false;
unsigned long audioFrames() { return 0; }
unsigned long audioReplies() { return 0; }
unsigned long audioFailures() { return 0; }
#endif

unsigned long ledFrames = 0;
#ifdef IN12_ENABLE_WS2812
constexpr bool ledEnabled = true;
LedEspOutput ledOutput;
bool palettePending = false;
#else
constexpr bool ledEnabled = false;
#endif

void peripheralTick() {
#ifdef IN12_AUDIO_DFPLAYER
    audio.poll(audioBus,millis());
#endif
#ifdef IN12_ENABLE_WS2812
    if (!palettePending || showingKey || showingCode || cathodeServiceRunning()) return;
    const auto result = ledOutput.apply(alertConfig.leds,started,true);
    palettePending = result==LedApplyResult::deferred;
    if (result==LedApplyResult::applied) {
        ++ledFrames;
        lastRead = millis()-500;
    }
#endif
}

void configureAlerts() {
#ifdef IN12_ENABLE_WS2812
    palettePending = alertMode!=AdminStorage::blocked;
#endif
    scheduler.configure(alertConfig.alerts);
    scheduler.restoreState(alertConfig.state);
}
bool persistAlerts(const AlertSettings& next) {
    if (alertMode==AdminStorage::ram) return true;
    if (alertMode==AdminStorage::flash) {
        stopDisplay();
        const bool saved = saveAlertSettings(alertDisk,next);
        started = startDisplay();
        if (saved && started) return true;
        alertMode = AdminStorage::blocked;
    }
    return false;
}
void pollAlerts(uint32_t day,uint16_t minute) {
    // A scheduled alarm takes precedence over cathode service. Flash writes
    // blank the display and abort service, so do not defer a once-only alarm.
    if (alertMode==AdminStorage::blocked) return;
    const auto events = scheduler.poll(day,minute,true);
    alertConfig.state = scheduler.state();
    if (events.alarmMask) {
        ++alertRevision;
        const bool accepted = persistAlerts(alertConfig);
        uint16_t code;
        if (showingCode && admin.pairingCode(millis(),code)) showPairDigits(code);
        if (!accepted) return;
        for (unsigned i=0;i<3;i++) if (events.alarmMask & (1u<<i)) ++alarmEvents;
    }
    if (events.signal) ++signalEvents;
#ifdef IN12_AUDIO_DFPLAYER
    if (events.alarmMask || events.signal)
        audio.enqueue(events,alertConfig.alerts,minute,alertConfig.alerts.signal.speakHour);
#endif
}

void setCalendarBasis() {
    if (!allow()) return;
    if (storageMode!=AdminStorage::flash) return reply(503,R"({"error":"storage"})");
    if (cathodeServiceRunning()) return reply(409,R"({"error":"service"})");
    const auto basis=http.arg("basis");
    if (http.args()!=3 || http.arg("confirm")!="1" || !http.hasArg("revision") ||
        (basis!="utc" && basis!="local" && basis!="unknown") || basis.length()!=strlen(basis.c_str()))
        return reply(422,R"({"error":"invalid"})");
    if (http.arg("revision")!=String(revision)) return reply(409,R"({"error":"revision"})");
    CalendarSample snapshot;
    if (basis!="unknown" && !readCalendar(snapshot)) return reply(503,R"({"error":"rtc"})");
    Settings next=config;
    const auto kind=basis=="utc"?RtcBasis::utc:basis=="local"?RtcBasis::local:RtcBasis::unknown;
    switch (selectCalendar(next,snapshot,kind,RtcEvidence::manual)) {
    case RtcReadResult::ok: break;
    case RtcReadResult::ambiguousLocalTime: return reply(422,R"({"error":"ambiguous"})");
    case RtcReadResult::nonexistentLocalTime: return reply(422,R"({"error":"nonexistent"})");
    default: return reply(422,R"({"error":"invalid"})");
    }
    if (!persist(next)) return reply(503,R"({"error":"storage"})");
    config=next;
    ++revision;
    comparePending=false;
    lastRead=millis()-500;
    ok();
}

void deviceRoutes() {
    http.on("/api/rtc",HTTP_POST,setCalendarBasis);
    http.on("/api/audio/stop",HTTP_POST,[] {
        if (!allow()) return;
#ifdef IN12_AUDIO_DFPLAYER
        if (http.args()) return reply(400,R"({"error":"invalid"})");
        audio.stop();
        ok();
#else
        reply(409,R"({"error":"disabled"})");
#endif
    });
    http.on("/api/time",HTTP_GET,[] {
        if (!allow()) return;
        char json[320], offset[12]="null";
        if (config.rtcOffset!=noRtcOffset) snprintf(offset,sizeof offset,"%d",int(config.rtcOffset));
        const char* name = source==TimeSource::ntp ? "NTP" : source==TimeSource::manual ?
            "manual" : source==TimeSource::rtc ? "RTC" : "";
        snprintf(json,sizeof(json),R"({"local":"%s","source":"%s","revision":%lu,)"
                 R"("rtcBasis":"%s","rtcValid":%s,"rtcEvidence":"%s","rtcRaw":"%s","rtcOffsetMinutes":%s})",
                 currentLocal,name,(unsigned long)revision,basisName(config.rtcBasis),rtcOk?"true":"false",
                 evidenceName(config.rtcEvidence),rawCalendar,offset);
        reply(200,json);
    });
    http.on("/api/time",HTTP_POST,setManualTime);
    http.on("/api/alerts",HTTP_GET,[] {
        if (!allow()) return;
        static char json[768];
        if (!alertSettingsJson(alertConfig,alertRevision,alertMode,json,sizeof(json),audioEnabled,ledEnabled))
            return reply(500,R"({"error":"serialization"})");
        reply(200,json);
    });
    http.on("/api/alerts",HTTP_POST,[] {
        if (!allow()) return;
        if (cathodeServiceRunning()) return reply(409,R"({"error":"service"})");
        AlertSettings next;
        const auto result = decodeAlertSettingsForm(HttpForm(),alertRevision,alertConfig,next);
        if (result==SettingsFormResult::staleRevision) return reply(409,R"({"error":"revision"})");
        if (result!=SettingsFormResult::ok) return reply(422,R"({"error":"invalid"})");
        if (!persistAlerts(next)) return reply(503,R"({"error":"storage"})");
        alertConfig = next;
        ++alertRevision;
        configureAlerts();
        ok();
    });
}
