#include "alert_settings.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

using namespace in12;
namespace {
struct Field { const char* name; const char* value; };
struct Form : AdminForm {
    Field values[28] = {
        {"revision","7"},
        {"mode1","2"},{"minute1","420"},{"days1","127"},{"sound1","255"},{"volume1","30"},
        {"mode2","1"},{"minute2","1439"},{"days2","65"},{"sound2","1"},{"volume2","0"},
        {"mode3","0"},{"minute3","0"},{"days3","0"},{"sound3","0"},{"volume3","4"},
        {"interval","5"},{"signalSound","254"},{"signalVolume","29"},
        {"led0","#123456"},{"led1","#FF00aa"},{"led2","#000000"},{"led3","#ffffff"},
        {"led4","#08090a"},{"led5","#0b0c0d"},{"led6","#010101"},{"led7","#eeddcc"},{"speakHour","1"}
    };
    size_t items = 28;
    bool broken = false;
    size_t count() const override { return items; }
    bool read(size_t i, char* name, size_t nameCap, char* value, size_t valueCap) const override {
        if (broken || i >= 28 || strlen(values[i].name) >= nameCap || strlen(values[i].value) >= valueCap) return false;
        strcpy(name, values[i].name);
        strcpy(value, values[i].value);
        return true;
    }
};

struct MemoryStorage : SettingsStorage {
    uint8_t bytes[settingsSlotCount][settingsSlotSize];
    size_t budget = SIZE_MAX;
    unsigned ioErrorSlot = UINT_MAX;
    unsigned flushCalls = 0, failAtFlush = UINT_MAX;
    bool corruptReadback = false;
    MemoryStorage() { memset(bytes, 0xff, sizeof bytes); }
    bool read(unsigned slot, size_t offset, uint8_t* data, size_t size) override {
        assert(slot < settingsSlotCount && offset + size <= settingsSlotSize);
        if (slot == ioErrorSlot) return false;
        memcpy(data, bytes[slot] + offset, size);
        if (corruptReadback && flushCalls >= 2 && size) data[0] ^= 1;
        return true;
    }
    bool erase(unsigned slot) override {
        assert(slot < settingsSlotCount);
        for (auto& b : bytes[slot]) {
            if (!budget) return false;
            --budget;
            b = 0xff;
        }
        return true;
    }
    bool write(unsigned slot, size_t offset, const uint8_t* data, size_t size) override {
        assert(slot < settingsSlotCount && offset + size <= settingsSlotSize);
        for (size_t i = 0; i < size; ++i) {
            if (!budget) return false;
            --budget;
            if ((bytes[slot][offset+i] & data[i]) != data[i]) return false;
            bytes[slot][offset+i] = data[i];
        }
        return true;
    }
    bool flush(unsigned) override { return ++flushCalls != failAtFlush; }
};

void equal(const AlertSettings& a, const AlertSettings& b) {
    for (unsigned i = 0; i < 3; ++i) {
        const auto& x = a.alerts.alarms[i]; const auto& y = b.alerts.alarms[i];
        assert(x.mode == y.mode && x.minuteOfDay == y.minuteOfDay && x.weekdays == y.weekdays && x.sound == y.sound && x.volume == y.volume);
        assert(a.state.lastAlarmDay[i] == b.state.lastAlarmDay[i]);
    }
    assert(a.alerts.signal.speakHour == b.alerts.signal.speakHour);
    assert(a.alerts.signal.interval == b.alerts.signal.interval && a.alerts.signal.volume == b.alerts.signal.volume && a.alerts.signal.sound == b.alerts.signal.sound);
    assert(a.alerts.alarmSounds == b.alerts.alarmSounds && a.alerts.signalSounds == b.alerts.signalSounds);
    assert(a.state.lastSignalMinute == b.state.lastSignalMinute && a.state.onceConsumedMask == b.state.onceConsumedMask);
    for (unsigned i = 0; i < LedPalette::size; ++i) {
        const auto x = a.leds.color(i), y = b.leds.color(i);
        assert(x.red == y.red && x.green == y.green && x.blue == y.blue);
    }
}
void set32(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(value >> (8*i));
}
void fixCrc(uint8_t* record) {
    uint32_t crc = 0xffffffffu;
    for (unsigned i = 0; i < 312; ++i) {
        crc ^= record[i];
        for (unsigned j = 0; j < 8; ++j) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    set32(record+312, ~crc);
}

AlertSettings configured() {
    AlertSettings initial, changed;
    Form form;
    assert(decodeAlertSettingsForm(form,7,initial,changed) == SettingsFormResult::ok);
    assert(changed.alerts.alarms[0].mode == AlarmMode::once && changed.alerts.alarms[0].sound == 255);
    assert(changed.alerts.alarms[1].weekdays == 65 && changed.alerts.alarms[1].minuteOfDay == 1439);
    assert(changed.alerts.signal.interval == SignalInterval::fiveMinutes && changed.alerts.signal.sound == 254);
    assert(changed.leds.color(1).red == 255 && changed.leds.color(1).blue == 170);
    AlertScheduler scheduler;
    assert(scheduler.configure(changed.alerts) && scheduler.restoreState(changed.state));
    const auto events = scheduler.poll(22000,420,true);
    assert(events.alarmMask == 1 && events.signal);
    changed.state = scheduler.state();
    assert(changed.state.onceConsumedMask == 1);
    return changed;
}

void testForms() {
    AlertSettings initial, changed = configured(), out;
    Form form;
    assert(validateAlertSettings(initial) && validateAlertSettings(changed));
    assert(decodeAlertSettingsForm(form,7,changed,out) == SettingsFormResult::ok);
    equal(changed,out);
    form.values[1].value = "0";
    assert(decodeAlertSettingsForm(form,7,changed,out) == SettingsFormResult::ok);
    assert(out.state.onceConsumedMask == 0);
    assert(out.state.lastSignalMinute == changed.state.lastSignalMinute);
    AlertSettings off = out;
    form.values[1].value = "2";
    assert(decodeAlertSettingsForm(form,7,off,out) == SettingsFormResult::ok);
    assert(out.state.onceConsumedMask == 0 && out.state.lastAlarmDay[0] == UINT32_MAX);
    AlertScheduler scheduler;
    assert(scheduler.configure(out.alerts) && scheduler.restoreState(out.state));
    assert(scheduler.poll(22000,420,true).alarmMask == 1);
    form.values[2].value = "421";
    assert(decodeAlertSettingsForm(form,7,changed,out) == SettingsFormResult::ok);
    assert(out.state.onceConsumedMask == 0 && out.state.lastAlarmDay[0] == UINT32_MAX);

    out = changed;
    form = Form{};
    assert(decodeAlertSettingsForm(form,8,initial,out) == SettingsFormResult::staleRevision);
    equal(out,changed);
    form.items = 27;
    assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::malformed);
    form = Form{}; form.items = 29;
    assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::malformed);
    form = Form{}; form.broken = true;
    assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::malformed);
    form = Form{}; form.values[2].name = "consumed";
    assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::unknownField);
    form = Form{}; form.values[2].name = "mode1";
    assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::duplicateField);
    const struct { unsigned field; const char* value; } invalid[] = {
        {27,"2"},{0,"07"},{0,"4294967296"},{1,"3"},{2,"1440"},{3,"128"},{4,"256"},
        {5,"31"},{6,"2.0"},{8,"0"},{16,"20"},{17,"-1"},{18,"+10"},
        {19,"#fffffg"},{19,"ffffff"},{19,"#fff"},{19,"#00112233"},{19,"#112233 "}
    };
    for (const auto& bad : invalid) {
        form = Form{}; form.values[bad.field].value = bad.value;
        assert(decodeAlertSettingsForm(form,7,initial,out) == SettingsFormResult::invalidValue);
        equal(out,changed);
    }
    char json[1024];
    assert(alertSettingsJson(changed,UINT32_MAX,AdminStorage::flash,json,sizeof json));
    assert(strstr(json,"\"revision\":4294967295") && strstr(json,"\"storage\":\"flash\""));
    assert(strstr(json,"\"mode1\":2") && strstr(json,"\"days2\":65") && strstr(json,"\"led1\":\"#ff00aa\"") && strstr(json,"\"consumed\":1"));
    assert(!strstr(json,"lastAlarmDay") && !strstr(json,"lastSignalMinute"));
    assert(alertSettingsJson(initial,1,AdminStorage::blocked,json,sizeof json) && strstr(json,"\"storage\":\"blocked\""));
    assert(alertSettingsJson(initial,1,AdminStorage::ram,json,sizeof json) && strstr(json,"\"storage\":\"ram\""));
    assert(strstr(json,R"("audioEnabled":false,"ledEnabled":false)"));
    assert(alertSettingsJson(initial,1,AdminStorage::ram,json,sizeof json,true,true));
    assert(strstr(json,R"("audioEnabled":true,"ledEnabled":true)"));
    assert(!alertSettingsJson(initial,1,AdminStorage::ram,json,10) && !json[0]);
    assert(!alertSettingsJson(initial,1,static_cast<AdminStorage>(99),json,sizeof json) && !json[0]);
    AlertSettings invalidState = initial;
    invalidState.state.onceConsumedMask = 1;
    assert(!validateAlertSettings(invalidState) && !alertSettingsJson(invalidState,1,AdminStorage::ram,json,sizeof json));
}

void testStorage() {
    AlertSettings initial, changed = configured(), loaded = changed;
    MemoryStorage storage;
    assert(loadAlertSettings(storage,loaded) == SettingsLoadResult::empty); equal(loaded,changed);
    assert(saveAlertSettings(storage,initial));
    assert(loadAlertSettings(storage,loaded) == SettingsLoadResult::loaded); equal(loaded,initial);
    const unsigned flushCalls = storage.flushCalls;
    assert(saveAlertSettings(storage,initial) && storage.flushCalls == flushCalls);
    assert(saveAlertSettings(storage,changed));
    assert(loadAlertSettings(storage,loaded) == SettingsLoadResult::loaded); equal(loaded,changed);
    for (size_t cut = 0; cut < 2*settingsSlotSize; ++cut) {
        MemoryStorage interrupted = storage;
        interrupted.budget = cut;
        assert(!saveAlertSettings(interrupted,initial));
        assert(loadAlertSettings(interrupted,loaded) == SettingsLoadResult::loaded); equal(loaded,changed);
        interrupted.budget = SIZE_MAX;
        assert(saveAlertSettings(interrupted,initial));
        assert(loadAlertSettings(interrupted,loaded) == SettingsLoadResult::loaded); equal(loaded,initial);
        MemoryStorage first;
        first.budget = cut;
        assert(!saveAlertSettings(first,changed));
        assert(loadAlertSettings(first,loaded) == SettingsLoadResult::empty);
        first.budget = SIZE_MAX;
        assert(saveAlertSettings(first,changed));
        assert(loadAlertSettings(first,loaded) == SettingsLoadResult::loaded); equal(loaded,changed);
    }
    for (unsigned phase = 1; phase <= 3; ++phase) {
        MemoryStorage interrupted = storage;
        interrupted.failAtFlush = interrupted.flushCalls + phase;
        assert(!saveAlertSettings(interrupted,initial));
        assert(loadAlertSettings(interrupted,loaded) == SettingsLoadResult::loaded);
        equal(loaded,phase == 3 ? initial : changed);
    }
    MemoryStorage badReadback;
    badReadback.corruptReadback = true;
    assert(!saveAlertSettings(badReadback,changed));
    badReadback.corruptReadback = false;
    assert(loadAlertSettings(badReadback,loaded) == SettingsLoadResult::empty);
    for (size_t byte = 0; byte < settingsSlotSize; ++byte) {
        MemoryStorage corrupt = storage;
        corrupt.bytes[1][byte] ^= 1;
        assert(loadAlertSettings(corrupt,loaded) == SettingsLoadResult::loaded); equal(loaded,initial);
    }
    MemoryStorage future = storage;
    MemoryStorage legacy = storage;
    legacy.bytes[1][4] = 1;
    legacy.bytes[1][6] = 74;
    legacy.bytes[1][86] = 0;
    fixCrc(legacy.bytes[1]);
    AlertSettings migrated;
    assert(loadAlertSettings(legacy,migrated)==SettingsLoadResult::loaded);
    assert(changed.alerts.signal.speakHour && !migrated.alerts.signal.speakHour);
    migrated.alerts.signal.speakHour = true;
    equal(migrated,changed);
    assert(saveAlertSettings(legacy,migrated));
    assert(loadAlertSettings(legacy,migrated)==SettingsLoadResult::loaded);
    equal(migrated,changed);
    future.bytes[1][4] = 3;
    fixCrc(future.bytes[1]);
    assert(loadAlertSettings(future,loaded) == SettingsLoadResult::unsupported); equal(loaded,initial);
    assert(!saveAlertSettings(future,changed));
    MemoryStorage invalidPayload = storage;
    invalidPayload.bytes[1][12] = 7; // Invalid mode with recomputed CRC.
    fixCrc(invalidPayload.bytes[1]);
    assert(loadAlertSettings(invalidPayload,loaded) == SettingsLoadResult::loaded); equal(loaded,initial);
    MemoryStorage wrapped = storage;
    set32(wrapped.bytes[0]+8,UINT32_MAX); set32(wrapped.bytes[1]+8,0);
    fixCrc(wrapped.bytes[0]); fixCrc(wrapped.bytes[1]);
    assert(loadAlertSettings(wrapped,loaded) == SettingsLoadResult::loaded); equal(loaded,changed);
    assert(saveAlertSettings(wrapped,initial));
    assert(loadAlertSettings(wrapped,loaded) == SettingsLoadResult::loaded); equal(loaded,initial);
    MemoryStorage ambiguous = storage;
    set32(ambiguous.bytes[1]+8,0); fixCrc(ambiguous.bytes[1]);
    assert(loadAlertSettings(ambiguous,loaded) == SettingsLoadResult::corrupt);
    assert(!saveAlertSettings(ambiguous,initial));
    set32(ambiguous.bytes[1]+8,0x80000000u); fixCrc(ambiguous.bytes[1]);
    assert(loadAlertSettings(ambiguous,loaded) == SettingsLoadResult::corrupt);
    storage.ioErrorSlot = 0;
    assert(loadAlertSettings(storage,loaded) == SettingsLoadResult::loaded); equal(loaded,changed);
    assert(!saveAlertSettings(storage,initial));
    storage.ioErrorSlot = UINT_MAX;
    storage.bytes[0][7] ^= 1; storage.bytes[1][6] ^= 1;
    assert(loadAlertSettings(storage,loaded) == SettingsLoadResult::corrupt);
    assert(!saveAlertSettings(storage,initial));
    MemoryStorage foreign;
    set32(foreign.bytes[0],0x32314e49);
    set32(foreign.bytes[0]+316,0x4b4f3231);
    assert(loadAlertSettings(foreign,loaded) == SettingsLoadResult::corrupt);
    assert(!saveAlertSettings(foreign,initial));
}
}

int main(int argc, char** argv) {
    if (argc > 1) {
        AlertSettings initial, draft;
        uint32_t revision = 1;
        if (argc == 2) { if (strcmp(argv[1],"--defaults")) return 2; }
        else {
            if (argc != 57) return 2;
            Form form;
            for (unsigned i = 0; i < 28; ++i) form.values[i] = {argv[2*i+1],argv[2*i+2]};
            if (decodeAlertSettingsForm(form,revision,initial,draft) != SettingsFormResult::ok) return 3;
            initial = draft;
            ++revision;
        }
        char json[1024];
        if (!alertSettingsJson(initial,revision,AdminStorage::ram,json,sizeof json)) return 4;
        puts(json);
        return 0;
    }
    testForms();
    testStorage();
}
