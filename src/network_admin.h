// Board-specific Wi-Fi operations, called only from the foreground.
WifiSetup setupWindow;
char apName[16];
uint32_t keyDigits, keySince, trialSince, scanSince;
const char* trialStatus = "idle";
const char* scanStatus = "idle";
bool scanning = false, trial = false, closing = false, remember = false;
station_config previous{}, candidate{};

void scrub(void* data,size_t n) {
    auto p = static_cast<volatile uint8_t*>(data);
    while (n--) *p++ = 0;
}
void clearTrial() {
    trial = remember = false;
    scrub(&previous,sizeof(previous));
    scrub(&candidate,sizeof(candidate));
}
void rollback() {
    wifi_station_disconnect();
    const bool restored = wifi_station_set_config_current(&previous) &&
        (!previous.ssid[0] || wifi_station_connect());
    trialStatus = restored ? "failed" : "restoreFailed";
    clearTrial();
}
void endRecovery() {
    if (trial) rollback();
    setupWindow.close();
    admin.revoke();
    keyAvailable = showingKey = showingCode = false;
    lastRead = millis()-500;
    keyDigits = 0;
    WiFi.scanDelete();
    scanning = false;
    // Disable the AP without switching its authentication to open first.
    WiFi.mode(WIFI_STA);
    recovery = closing = false;
}
void openRecovery(uint32_t now) {
    admin.revoke();
    showingCode = false;
    snprintf(apName,sizeof(apName),"IN12-%06lX",(unsigned long)ESP.getChipId());
    keyDigits = os_random()%100000000;
    char pass[9];
    snprintf(pass,sizeof(pass),"%08lu",(unsigned long)keyDigits);
    recovery = started && WiFi.mode(WIFI_AP_STA) && WiFi.softAP(apName,pass,1,false,1);
    scrub(pass,sizeof(pass));
    if (!recovery) return endRecovery();
    keySince = now;
    keyAvailable = showingKey = true;
    trialStatus = scanStatus = "idle";
}
#ifdef IN12_BUTTONS
ButtonEvents handleButtons(uint32_t now,bool first,bool second) {
    static bool chord = false;
    if (first && second) chord = true;
    if (setupWindow.updateButtons(now,first,second)) openRecovery(now);
    if (!chord) return buttons.update(now,first,second);
    buttons = Buttons{};
    if (!first && !second) chord = false;
    return {};
}
#endif
bool apClient() {
    return recovery && setupWindow.remainingMs(millis()) && http.client().localIP()==WiFi.softAPIP();
}
bool wifiAllowed() {
    if (!allow()) return false;
    if (apClient()) return true;
    reply(403,R"({"error":"recovery"})");
    return false;
}
void tryProfile() {
    if (!wifiAllowed()) return;
    if (trial || scanning || cathodeServiceRunning() || !setupWindow.canTest(millis()))
        return reply(409,R"({"error":"busy"})");
    WifiProfile profile{};
    if (decodeWifiSetupForm(HttpForm(),setupWindow,millis(),profile)!=WifiFormResult::ok) {
        clearWifiProfile(profile);
        return reply(422,R"({"error":"credentials"})");
    }
    memcpy(candidate.ssid,profile.ssid,strlen(profile.ssid));
    memcpy(candidate.password,profile.password,strlen(profile.password));
    candidate.threshold.rssi = -127;
    candidate.threshold.authmode = AUTH_WPA2_PSK;
#if NONOSDK >= 0x30000
    candidate.open_and_wep_mode_disable = true;
#endif
    remember = profile.remember;
    clearWifiProfile(profile);
    if (!wifi_station_get_config(&previous) || !setupWindow.beginTest(millis())) {
        clearTrial();
        return reply(409,R"({"error":"busy"})");
    }
    ok();
    http.client().flush(500);
    WiFi.scanDelete();
    scanStatus = "idle";
    trial = true;
    trialStatus = "trying";
    trialSince = millis();
    wifi_station_disconnect();
    if (!wifi_station_set_config_current(&candidate) ||
        !wifi_station_connect()) {
        setupWindow.testFinished(millis(),false);
        rollback();
    }
}
bool saveProfile() {
    station_config saved{};
    stopDisplay();
    const bool verified = wifi_station_set_config(&candidate) &&
        wifi_station_get_config_default(&saved) &&
        !memcmp(candidate.ssid,saved.ssid,sizeof(saved.ssid)) &&
        !memcmp(candidate.password,saved.password,sizeof(saved.password));
    scrub(&saved,sizeof(saved));
    started = startDisplay();
    return verified;
}
void wifiTick(uint32_t now) {
    if (!recovery) {
        if (!rescueAp && (WiFi.getMode() & WIFI_AP)) WiFi.mode(WIFI_STA);
        return;
    }
    const auto event = setupWindow.poll(now);
    if (closing || event==WifiSetupEvent::expired || !setupWindow.remainingMs(now)) return endRecovery();
    // With a valid clock alternate the secret and HH:MM during an outage.
    const bool visible = keyAvailable && (source==TimeSource::unavailable ||
                                          (now-keySince)%60000 < 12000);
    if (showingKey && !visible) lastRead = now-500;
    showingKey = visible;
    if (showingKey) {
        const bool second = ((now-keySince)/2000)%2;
        showPairDigits(second ? keyDigits%10000 : keyDigits/10000,second);
    } else if (!keyAvailable) keyDigits = 0;
    if (scanning) {
        const int n = WiFi.scanComplete();
        if (n!=WIFI_SCAN_RUNNING || now-scanSince>=12000) {
            scanning = false;
            scanStatus = n>=0 ? "done" : "failed";
        }
    }
    if (!trial) return;
    if (event==WifiSetupEvent::testTimedOut) return rollback();
    if (now-trialSince<500 || WiFi.status()!=WL_CONNECTED || !ipv4(WiFi.localIP())) return;
    char expected[33] = {};
    memcpy(expected,candidate.ssid,sizeof(candidate.ssid));
    if (WiFi.SSID()!=expected) return;
    if (setupWindow.testFinished(now,true)!=WifiSetupEvent::connected) return rollback();
    trialStatus = !remember ? "connected" : saveProfile() ? "saved" : "saveFailed";
    clearTrial();
}

String escapedSsid(const String& name) {
    if (strlen(name.c_str())!=name.length() || !validWifiSsid(name.c_str())) return "";
    String value = name;
    value.replace("\\","\\\\");
    value.replace("\"","\\\"");
    return value;
}
void wifiInfo() {
    if (!allow()) return;
    const bool edit = apClient();
    String json;
    if (!json.reserve(2048)) return reply(503,R"({"error":"busy"})");
    char head[440];
    snprintf(head,sizeof(head),
        R"({"connected":%s,"ssid":"%s","ip":"%s","rssi":%ld,"recovery":%s,"canEdit":%s,)"
        R"("apName":"%s","apIp":"%s","secondsLeft":%lu,"state":"%s","scan":"%s","networks":[)",
        online?"true":"false",online?escapedSsid(WiFi.SSID()).c_str():"",
        online?WiFi.localIP().toString().c_str():"",online?long(WiFi.RSSI()):0L,
        recovery?"true":"false",edit?"true":"false",recovery?apName:"",
        recovery?WiFi.softAPIP().toString().c_str():"",
        (unsigned long)((setupWindow.remainingMs(millis())+999)/1000),
        edit?trialStatus:"idle",edit?scanStatus:"idle");
    json += head;
    const int count = edit && !strcmp(scanStatus,"done") ? WiFi.scanComplete() : 0;
    for (int i=0,added=0;i<count && added<12;++i) {
        const String ssid = escapedSsid(WiFi.SSID(i));
        if (!ssid.length()) continue;
        const auto info = WiFi.getScanInfoByIndex(i);
        const bool secure = info && (info->authmode==AUTH_WPA2_PSK ||
                                     info->authmode==AUTH_WPA_WPA2_PSK);
        snprintf(head,sizeof(head),R"(%s{"ssid":"%s","rssi":%ld,"secure":%s})",
                 added++?",":"",ssid.c_str(),long(WiFi.RSSI(i)),secure?"true":"false");
        json += head;
    }
    json += "]}";
    reply(200,json.c_str());
}
void wifiRoutes() {
    http.on("/api/wifi/open",HTTP_POST,[] {
        if (!allow()) return;
        if (http.args()!=1 || http.arg("confirm")!="1")
            return reply(409,R"({"error":"confirm"})");
        if (!started || recovery || !setupWindow.open(millis()))
            return reply(409,R"({"error":"busy"})");
        ok();
        http.client().flush(500);
        openRecovery(millis());
    });
    http.on("/api/wifi",HTTP_GET,wifiInfo);
    http.on("/api/wifi",HTTP_POST,tryProfile);
    http.on("/api/wifi/scan",HTTP_POST,[] {
        if (!wifiAllowed()) return;
        if (http.args() || scanning || trial || !setupWindow.canTest(millis()))
            return reply(409,R"({"error":"busy"})");
        scanSince = millis();
        scanning = WiFi.scanNetworks(true)==WIFI_SCAN_RUNNING;
        scanStatus = scanning ? "running" : "failed";
        ok();
    });
    http.on("/api/wifi/close",HTTP_POST,[] {
        if (!wifiAllowed()) return;
        if (http.args()) return reply(400,R"({"error":"invalid"})");
        ok();
        http.client().flush(500);
        closing = true;
    });
}
