#pragma once
#include "admin.h"
#include "alerts.h"

namespace in12 {

struct AlertSettings {
    AlertConfig alerts;
    LedPalette leds;
    AlertState state;
    AlertSettings();
};

bool validateAlertSettings(const AlertSettings& settings);
// Form must contain every editable field and the current, independent revision.
// Hidden scheduler state is preserved except when an alarm is deliberately rearmed.
SettingsFormResult decodeAlertSettingsForm(const AdminForm& form, uint32_t expectedRevision,
                                           const AlertSettings& current, AlertSettings& out);
// No last-fired timestamps or administrative session information.
bool alertSettingsJson(const AlertSettings& settings, uint32_t revision, AdminStorage storage,
                       char* out, size_t capacity, bool audioEnabled=false, bool ledEnabled=false);

constexpr uint16_t alertSettingsVersion = 2;
// Supply a separate SettingsStorage instance with two independent 320-byte regions.
// Never point it at the clock settings' regions.
SettingsLoadResult loadAlertSettings(SettingsStorage& storage, AlertSettings& settings);
bool saveAlertSettings(SettingsStorage& storage, const AlertSettings& settings);

}
