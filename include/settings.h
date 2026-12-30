#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "secrets.h"

// Persistent settings (NVS). One binary, two deployments: profile
// selects work/home schedules; everything else is shared.
struct Settings {
  String wifiSsid;
  String wifiPass;
  String settingsPass;
  bool   passIsDefault = true;   // prompt to change after login
  uint8_t profile = 0;           // 0 = work, 1 = home
  uint8_t maxBright = 150;
  uint8_t dimBright = 15;
  bool   flipPanel = false;
  // LDR calibration (ADC counts): at/below ldrDark -> dimmest,
  // at/above ldrBright -> schedule brightness. Tuned in situ.
  uint16_t ldrDark = 400;
  uint16_t ldrBright = 2500;
  bool   ldrEnabled = true;
};

inline Settings loadSettings() {
  Settings s;
  Preferences p;
  p.begin("clock", true);
  s.wifiSsid = p.getString("ssid", "");
  s.wifiPass = p.getString("wpass", "");
  s.settingsPass = p.getString("spass", DEFAULT_SETTINGS_PASSWORD);
  s.passIsDefault = p.getBool("spdef", true);
  s.profile = p.getUChar("profile", 0);
  s.maxBright = p.getUChar("maxbr", 150);
  s.dimBright = p.getUChar("dimbr", 15);
  s.flipPanel = p.getBool("flip", false);
  s.ldrDark = p.getUShort("ldrdark", 400);
  s.ldrBright = p.getUShort("ldrbright", 2500);
  s.ldrEnabled = p.getBool("ldren", true);
  p.end();
  return s;
}

inline void saveSettings(const Settings &s) {
  Preferences p;
  p.begin("clock", false);
  p.putString("ssid", s.wifiSsid);
  p.putString("wpass", s.wifiPass);
  p.putString("spass", s.settingsPass);
  p.putBool("spdef", s.passIsDefault);
  p.putUChar("profile", s.profile);
  p.putUChar("maxbr", s.maxBright);
  p.putUChar("dimbr", s.dimBright);
  p.putBool("flip", s.flipPanel);
  p.putUShort("ldrdark", s.ldrDark);
  p.putUShort("ldrbright", s.ldrBright);
  p.putBool("ldren", s.ldrEnabled);
  p.end();
}

inline void factoryResetSettings() {
  Preferences p;
  p.begin("clock", false);
  p.clear();
  p.end();
}
