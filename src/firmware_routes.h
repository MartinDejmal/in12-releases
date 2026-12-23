// Included from main.cpp in the foreground-only board namespace.
// Include the bootloader, application, padding and final checksum, just as
// they appear in the raw .bin. Empty means the running image was not verified.
void identifyImage() {
    const uint32_t size=ESP.getSketchSize();
    if (!size || size>labImageLimit || size%16) return;
    BearSSL::HashSHA256 digest;
    digest.begin();
    uint32_t buf[64];
    for (uint32_t i=0;i<size;i+=sizeof buf) {
        const uint32_t n=size-i<sizeof buf?size-i:sizeof buf;
        if (!ESP.flashRead(i,buf,n)) return;
        digest.add(buf,n);
        if (!(i&4095)) yield();
    }
    digest.end();
    auto hash=static_cast<const uint8_t*>(digest.hash());
    for (int i=0;i<32;++i) snprintf(imageSha256+2*i,3,"%02x",unsigned(hash[i]));
}
uint32_t capacity() {
    // Reserve the device key sector even in rescue mode.
    constexpr bool compact=true;
    const auto available=imageCapacity(ESP.getFlashChipRealSize(),ESP.getFlashChipSize(),FS_PHYS_ADDR,
                         ESP.getSketchSize(),ESP.getFreeSketchSpace(),
                         ESP.getFlashChipMode()==FM_DIO && ESP.getFlashChipSpeed()==40000000);
    return protectStorage(available,compact);
}
bool firmwareReady() {
#ifdef IN12_TRIAL
    if (!trialArmed || !trialConfirmed) return false;
#endif
    if (rescuing) return rescuePeer() && capacity()>=legacySv12Size;
    return imageSha256[0] && online && started && !recovery && !showingKey && !showingCode &&
           !cathodeServiceRunning() && WiFi.status()==WL_CONNECTED &&
           restart.state()!=RestartState::waitingResponse && capacity()>=0x1020;
}
bool localClient() {
    if (rescuing) return rescuePeer();
    const IPAddress peer=http.client().remoteIP();
    return http.client().localIP()==WiFi.localIP() && ipv4(peer) &&
           ((ipv4(peer)^ipv4(WiFi.localIP()))&ipv4(WiFi.subnetMask()))==0;
}
LocalWriter writer;
char otaToken[33]={};
bool sessionLive() {
    if (rescuing) return rescuePeer() && rescueSession.authorized(millis(),ipv4(http.client().remoteIP()),otaToken);
    return admin.authorized(millis(),otaToken,"1","","",false);
}
class BoardSink final : public ArduinoOtaSink {
    bool paused_=false;
    sleep_type_t previousSleep_=NONE_SLEEP_T;
public:
    bool begin(uint32_t size,const char* md5) override {
        if (paused_ || !sessionLive() || !firmwareReady() || size>capacity()) return false;
        previousSleep_=wifi_get_sleep_type();
        paused_=true;
        stopDisplay();
        started=false;
        if (writer.begin(size,md5)) return true;
        abort();
        return false;
    }
    bool write(uint8_t* data,size_t n) override { return writer.write(data,n); }
    bool commit() override {
        if (sessionLive() && (rescuing || WiFi.status()==WL_CONNECTED) && writer.commit()) return true;
        abort();
        return false;
    }
    void abort() override {
        if (!paused_ || writer.committed()) return;
        writer.abort();
        wifi_set_sleep_type(previousSleep_);
        if (!rescuing) started=startDisplay();
        lastRead=millis()-500;
        paused_=false;
    }
} boardSink;
ArduinoChannel channel(boardSink);
bool firmwareBusy() { return channel.active() || writer.running() || writer.committed(); }

bool exactString(const String& s) { return s.length()==strlen(s.c_str()); }
uint32_t approvedAt;
bool canCommit() {
    return millis()-approvedAt<120000 && sessionLive() && (rescuing || WiFi.status()==WL_CONNECTED);
}
bool preparePlan(const String& target,const String& size,const String& sha,const String& confirm,
                 UpdatePlan& plan) {
    if (!exactString(target)||!exactString(size)||!exactString(sha)||!exactString(confirm) ||
        !planUpdate(target.c_str(),size.c_str(),sha.c_str(),confirm.c_str(),capacity(),plan,rescuing) ||
        !writer.arm(plan,canCommit)) return false;
    approvedAt=millis();
    http.header("X-IN12-Session").toCharArray(otaToken,sizeof(otaToken));
    return true;
}
void firmwareStatus() {
    if (!allow()) return;
    char json[240];
    snprintf(json,sizeof json,
        R"({"ready":%s,"freeBytes":%lu,"flashBytes":%lu,"bootId":"%s","state":"%s","secondsLeft":%lu})",
        firmwareReady() && localClient() && !firmwareBusy()?"true":"false",
        (unsigned long)capacity(),(unsigned long)ESP.getFlashChipRealSize(),bootId,
        writer.committed()?"restarting":channel.active()?"arduino":"idle",
        (unsigned long)((channel.remainingMs(millis())+999)/1000));
    reply(200,json);
}
void openArduino() {
    if (!allow()) return;
    if (!firmwareReady() || !localClient() || firmwareBusy()) return reply(409,R"({"error":"busy"})");
    UpdatePlan plan;
    if (http.args()!=4 || !preparePlan(http.arg("target"),http.arg("size"),http.arg("sha256"),
                                    http.arg("confirm"),plan)) return reply(422,R"({"error":"image"})");
    char password[25], json[128];
    for (unsigned i=0;i<3;i++) snprintf(password+8*i,9,"%08lx",(unsigned long)os_random());
    if (!channel.open(millis(),password,plan.size,http.client().remoteIP())) {
        scrub(password,sizeof password);
        scrub(otaToken,sizeof otaToken);
        return reply(503,R"({"error":"busy"})");
    }
    snprintf(json,sizeof json,R"({"ok":true,"password":"%s","port":8266,"secondsLeft":120})",password);
    scrub(password,sizeof password);
    reply(200,json);
    scrub(json,sizeof json);
}

// The HTTP library parses all parts synchronously in handleClient(). Do
// not commit in UPLOAD_FILE_END: a second part or an abort can still follow.
struct UploadState {
    bool seen=false, ended=false, replied=false, failed=false;
    uint32_t expected=0, since=0;
} uploadState;
void uploadPart() {
    auto& state=uploadState;
    auto& file=http.upload();
    if (state.failed) return;
    switch (file.status) {
    case UPLOAD_FILE_START: {
        if (state.seen) { state.failed=true; break; }
        state.seen=true;
        if (!uploadAllowed()) { state.failed=state.replied=true; break; }
        if (!firmwareReady() || !localClient() || firmwareBusy()) {
            reply(409,R"({"error":"busy"})");
            state.failed=state.replied=true;
            break;
        }
        UpdatePlan plan;
        if (http.args() || file.name!="firmware" || !file.filename.length() ||
            !preparePlan(http.header("X-IN12-Target"),http.header("X-IN12-Size"),
                         http.header("X-IN12-SHA256"),http.header("X-IN12-Confirm"),plan) ||
            file.contentLength<=plan.size || file.contentLength>plan.size+2048) {
            state.failed=true;
            break;
        }
        state.since=millis();
        state.expected=plan.size;
        state.failed=!boardSink.begin(plan.size,nullptr);
        break;
    }
    case UPLOAD_FILE_WRITE:
        state.failed=!state.seen || state.ended || millis()-state.since>=120000 ||
                     !boardSink.write(file.buf,file.currentSize);
        break;
    case UPLOAD_FILE_END:
        state.ended=state.seen && file.totalSize==state.expected;
        state.failed=!state.ended;
        break;
    default:
        state.failed=true;
        break;
    }
    if (state.failed && !channel.active()) boardSink.abort();
}
void uploadComplete() {
    auto& state=uploadState;
    if (state.replied || !uploadAllowed()) return;
    if (state.failed || !state.ended || http.args() || millis()-state.since>=120000 ||
        !http.client().connected()) return reply(422,R"({"error":"image"})");
    if (!boardSink.commit()) return reply(422,R"({"error":"verify"})");
    ok();
    http.client().flush(1500);
}
void firmwareRoutes() {
    http.on("/api/firmware",HTTP_GET,firmwareStatus);
    http.on("/api/firmware",HTTP_POST,uploadComplete,uploadPart);
    http.on("/api/arduino",HTTP_POST,openArduino);
    http.on("/api/arduino/close",HTTP_POST,[] {
        if (!allow()) return;
        if (http.args()) return reply(400,R"({"error":"confirm"})");
        channel.close();
        scrub(otaToken,sizeof otaToken);
        ok();
    });
}
void afterHttp() {
    if (!uploadState.seen) return;
    if (!channel.active()) {
        boardSink.abort();
        scrub(otaToken,sizeof otaToken);
    }
    uploadState=UploadState{};
}
void firmwarePoll() {
    if (channel.active()) {
        if (!writer.committed() && (recovery || WiFi.status()!=WL_CONNECTED || !sessionLive()))
            channel.close();
        else channel.poll(millis());
        if (!channel.active()) scrub(otaToken,sizeof otaToken);
    }
    if (writer.committed() && !channel.active()) {
        admin.revoke();
        bootGuard.plannedRestart(true);
        ESP.restart();
    }
}
