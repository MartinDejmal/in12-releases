// Foreground only. Include after the shared I.1 writer and page() helper.
bool rescueRestart=false;
const char* rescueReason() {
    if (!rescuing) return "normal";
    if (!bootGuard.persistenceAvailable()) return "memory";
    switch (bootGuard.reason()) {
    case BootRescueReason::failedStarts: return "bootLoop";
    case BootRescueReason::display: return "display";
    case BootRescueReason::manual: return "manual";
    default: return "memory";
    }
}
void rescueStatus() {
    char json[300];
    snprintf(json,sizeof json,
        R"({"rescue":%s,"reason":"%s","failures":%u,"uptimeMs":%lu,"flashBytes":%lu,"freeBytes":%lu,"bootId":"%s","ready":%s,"rtcOk":%s,"healthy":%s})",
        rescuing?"true":"false",rescueReason(),unsigned(bootGuard.failures()),(unsigned long)millis(),
        (unsigned long)ESP.getFlashChipRealSize(),(unsigned long)capacity(),bootId,
        rescuing && firmwareReady() && !firmwareBusy()?"true":"false",
        bootGuard.persistenceAvailable()?"true":"false",bootGuard.healthy()?"true":"false");
    reply(200,json);
}
void rescueLogin() {
    if (!allow(true)) return;
    if (!rescuePeer()) return reply(403,R"({"error":"peer"})");
    if (http.args()!=1 || !http.hasArg("key")) return reply(400,R"({"error":"form"})");
    if (!deviceKeys.ready()) return reply(503,R"({"error":"sector"})");
    String key=http.arg("key");
    char token[33]={}, expected[65]={}, supplied[65]={};
    uint8_t random[16];
    if (os_get_random(random,sizeof random)!=0) return reply(503,R"({"error":"random"})");
    for (unsigned i=0;i<16;++i) snprintf(token+2*i,3,"%02x",unsigned(random[i]));
    scrub(random,sizeof random);
    bool valid=key.length()==32 && exactString(key);
    for (unsigned i=0;valid && i<32;++i)
        valid=(key[i]>='a' && key[i]<='f') || (key[i]>='0' && key[i]<='9');
    if (valid) {
        BearSSL::HashSHA256 h;
        h.begin();
        h.add(key.c_str(),32);
        h.end();
        const auto bytes=static_cast<const uint8_t*>(h.hash());
        for (unsigned i=0;i<32;++i) snprintf(supplied+2*i,3,"%02x",unsigned(bytes[i]));
    }
    if (key.length()) scrub(&key[0],key.length());
    char saved[33];
    deviceKeys.key(saved);
    BearSSL::HashSHA256 digest;
    digest.begin();
    digest.add(saved,32);
    digest.end();
    scrub(saved,sizeof saved);
    const auto bytes=static_cast<const uint8_t*>(digest.hash());
    for (unsigned i=0;i<32;++i) snprintf(expected+2*i,3,"%02x",unsigned(bytes[i]));
    const auto result=rescueSession.authenticate(millis(),ipv4(http.client().remoteIP()),
                                                 valid?supplied:nullptr,expected,token);
    scrub(expected,sizeof expected);
    scrub(supplied,sizeof supplied);
    if (result==RescueAuthResult::ok) {
        char json[54];
        snprintf(json,sizeof json,R"({"token":"%s"})",token);
        reply(200,json);
        scrub(json,sizeof json);
    } else if (result==RescueAuthResult::locked) reply(429,R"({"error":"locked"})");
    else if (result==RescueAuthResult::occupied) reply(409,R"({"error":"busy"})");
    else reply(401,R"({"error":"key"})");
    scrub(token,sizeof token);
}
void rescueAction(bool logout) {
    if (!rescueAllowed()) return;
    if (http.args()!=1 || http.arg("confirm")!="1") return reply(400,R"({"error":"confirm"})");
    if (logout) { rescueSession.revoke(); return ok(); }
    if (firmwareBusy() || trial || restart.state()==RestartState::waitingResponse)
        return reply(409,R"({"error":"busy"})");
    if (!(rescuing ? bootGuard.requestRetry() : bootGuard.requestRescue()))
        return reply(503,R"({"error":"memory"})");
    rescueRestart=true;
    rescueSession.revoke();
    ok();
    http.client().flush(1000);
}
void rescuePage() { page(rescueGz,sizeof rescueGz); }
void rescueRoutes() {
    http.collectHeaders("Origin","X-IN12","X-IN12-Session","X-IN12-Target",
                        "X-IN12-Size","X-IN12-SHA256","X-IN12-Confirm");
    http.on("/rescue",HTTP_GET,rescuePage);
    http.on("/api/rescue",HTTP_GET,rescueStatus);
    http.on("/api/rescue/login",HTTP_POST,rescueLogin);
    http.on("/api/rescue/logout",HTTP_POST,[]{rescueAction(true);});
    if (rescuing) {
        http.on("/",HTTP_GET,rescuePage);
        http.on("/api/rescue/retry",HTTP_POST,[]{rescueAction(false);});
        http.on("/api/firmware",HTTP_POST,uploadComplete,uploadPart);
    } else {
        http.on("/api/rescue/enter",HTTP_POST,[]{rescueAction(false);});
    }
}
uint32_t rescueApAttempt=0;
void startRescueAp() {
    rescueApAttempt=millis();
    char name[24], pass[21];
    snprintf(name,sizeof name,"IN12-Rescue-%06lX",(unsigned long)ESP.getChipId());
    if (!deviceKeys.ready()) return;
    deviceKeys.password(pass);
    rescueAp=WiFi.softAP(name,pass,1,false,1);
    scrub(pass,sizeof pass);
    if (!rescueAp) WiFi.mode(WIFI_STA);
}
void startRescue() {
    rescuing=true;
    // Keep the display latched off. No Wire, timer, file system or normal routes.
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.begin();
    startRescueAp();
    rescueRoutes();
    http.begin();
}
void handleWeb() {
    http.handleClient();
    afterHttp();
    if (rescueRestart) {
        admin.revoke();
        stopDisplay();
        ESP.restart();
    }
}
// If the normal pairing display is unreadable AND STA is offline, offer
// an independent entry after the ordinary Wi-Fi setup window has expired.
void fallbackWindow(uint32_t now,bool connected) {
    static RescueWindow window;
    const auto action=window.poll(now,connected,recovery);
    if (action==RescueWindow::Action::open) startRescueAp();
    if (action==RescueWindow::Action::close && rescueAp) {
        rescueAp=false;
        rescueSession.revoke();
        if (!recovery) WiFi.mode(WIFI_STA);
    }
}
