// Ms. Pac-Man Clock — real build. Requirements: docs/REQUIREMENTS.md
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <time.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "secrets.h"
#include "settings.h"
#include "scenes.h"

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "0.0.0"
#endif
#define UPDATE_REPO "firmware-garage/ms-pacman-clock"

// Hardware (ESP32-S3 N16R8 -> 64x32 HUB75, ICN2037BP default driver)
#define PANEL_RES_X 64
#define PANEL_RES_Y 32
#define PANEL_CHAIN 1
#define R1_PIN 4
#define G1_PIN 5
#define B1_PIN 6
#define R2_PIN 7
#define G2_PIN 15
#define B2_PIN 16
#define A_PIN  17
#define B_PIN  18
#define C_PIN  8
#define D_PIN  9
#define E_PIN  -1
#define LAT_PIN 11
#define OE_PIN  12
#define CLK_PIN 13
#define LDR_PIN 10        // ADC1, divider: 3.3V-LDR-GPIO10-10k-GND
#define BOOT_PIN 0

MatrixPanel_I2S_DMA *dma_display = nullptr;
WebServer server(80);
Settings cfg;

uint16_t C_BLACK, C_YELLOW, C_RED, C_PINK, C_CYAN, C_ORANGE, C_BLUE,
         C_WHITE, C_GREEN, C_PELLET, C_GRAY, C_BROWN;

// Clock state (read by scenes.h)
int clkHour12 = 12, clkMin = 0, clkSec = 0, clkWday = 0, clkMonth = 1, clkDay = 1;
bool clkSynced = false;
static time_t lastSyncEpoch = 0;
static uint32_t lastSyncMs = 0;
static bool everSynced = false;

// Scheduler state
static int activeScene = 0;
static uint32_t sceneStartMs = 0;
static int lastQuarter = -1;      // minute/15 already handled
static int lastPinnedMinute = -1; // minute-of-day already handled
static uint32_t bootMs = 0;
static bool apOpen = false;
static uint32_t apCloseAtMs = 0;
static bool provisioning = false;
static int failedLogins = 0;
static bool otaInProgress = false;
static float curBright = 60;
static uint16_t ldrRaw = 0;
static int lastUpdateCheckDay = -1;
// 2. FONTS & SPRITES (NATIVE 64x32)
// ==========================================
const uint8_t FONT_5X8[11][8] = {
  {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E,0x00}, // 0
  {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E,0x00}, // 1
  {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F,0x00}, // 2
  {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E,0x00}, // 3
  {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02,0x00}, // 4
  {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E,0x00}, // 5
  {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E,0x00}, // 6
  {0x1F,0x01,0x02,0x04,0x08,0x08,0x08,0x00}, // 7
  {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E,0x00}, // 8
  {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C,0x00}, // 9
  {0x00,0x00,0x04,0x00,0x00,0x04,0x00,0x00}  // :
};

void drawBigChar(int x, int y, char c, uint16_t color) {
  int idx = (c >= '0' && c <= '9') ? (c - '0') : (c == ':' ? 10 : -1);
  if (idx < 0) return;
  for (int r = 0; r < 8; r++)
    for (int col = 0; col < 5; col++)
      if (FONT_5X8[idx][r] & (1 << (4 - col)))
        dma_display->fillRect(x + col * 2, y + r * 2, 2, 2, color);
}

const uint8_t FONT_3X5[40][5] = {
  {0x2,0x5,0x7,0x5,0x5}, {0x6,0x5,0x6,0x5,0x6}, {0x3,0x4,0x4,0x4,0x3}, {0x6,0x5,0x5,0x5,0x6},
  {0x7,0x4,0x6,0x4,0x7}, {0x7,0x4,0x6,0x4,0x4}, {0x3,0x4,0x5,0x5,0x3}, {0x5,0x5,0x7,0x5,0x5},
  {0x7,0x2,0x2,0x2,0x7}, {0x1,0x1,0x1,0x5,0x2}, {0x5,0x5,0x6,0x5,0x5}, {0x4,0x4,0x4,0x4,0x7},
  {0x5,0x7,0x5,0x5,0x5}, {0x5,0x7,0x7,0x5,0x5}, {0x2,0x5,0x5,0x5,0x2}, {0x6,0x5,0x6,0x4,0x4},
  {0x2,0x5,0x5,0x7,0x3}, {0x6,0x5,0x6,0x5,0x5}, {0x3,0x4,0x2,0x1,0x6}, {0x7,0x2,0x2,0x2,0x2},
  {0x5,0x5,0x5,0x5,0x7}, {0x5,0x5,0x5,0x5,0x2}, {0x5,0x5,0x5,0x7,0x5}, {0x5,0x5,0x2,0x5,0x5},
  {0x5,0x5,0x2,0x2,0x2}, {0x7,0x1,0x2,0x4,0x7},
  {0x7,0x5,0x5,0x5,0x7}, {0x2,0x6,0x2,0x2,0x7}, {0x7,0x1,0x7,0x4,0x7}, {0x7,0x1,0x3,0x1,0x7},
  {0x5,0x5,0x7,0x1,0x1}, {0x7,0x4,0x7,0x1,0x7}, {0x7,0x4,0x7,0x5,0x7}, {0x7,0x1,0x1,0x2,0x2},
  {0x7,0x5,0x7,0x5,0x7}, {0x7,0x5,0x7,0x1,0x7},
  {0x0,0x2,0x0,0x2,0x0}, {0x2,0x2,0x2,0x0,0x2}, {0x0,0x0,0x7,0x0,0x0}, {0x6,0x1,0x2,0x0,0x2}
};

void drawSmallText(int x, int y, const char* str, uint16_t color) {
  int cx = x;
  for (int i = 0; str[i] != '\0'; i++) {
    char c = str[i];
    int idx = -1;
    if (c >= 'A' && c <= 'Z') idx = c - 'A';
    else if (c >= 'a' && c <= 'z') idx = c - 'a';
    else if (c >= '0' && c <= '9') idx = 26 + (c - '0');
    else if (c == ':') idx = 36;
    else if (c == '!') idx = 37;
    else if (c == '-') idx = 38;
    else if (c == '?') idx = 39;

    if (idx >= 0) {
      // Lowercase 'm': one pixel shorter than cap height, and the middle
      // pixel of the top row dropped one row, so it reads as an m (two
      // stems with a dip) instead of an n. Rows: 101 / 111 / 101 / 101.
      if (c == 'm') {
        static const uint8_t M_ROWS[4] = {0x5, 0x7, 0x5, 0x5};
        for (int r = 0; r < 4; r++)
          for (int col = 0; col < 3; col++)
            if (M_ROWS[r] & (1 << (2 - col)))
              dma_display->drawPixel(cx + col, y + 1 + r, color);
        cx += 4;
        continue;
      }
      for (int r = 0; r < 5; r++)
        for (int col = 0; col < 3; col++)
          if (FONT_3X5[idx][r] & (1 << (2 - col)))
            dma_display->drawPixel(cx + col, y + r, color);
    }
    cx += 4;
  }
}

const uint8_t SPRITE_GHOST[7] = {0x1C, 0x3E, 0x7F, 0x5D, 0x7F, 0x7F, 0x55};
const uint8_t SPRITE_PAC_OPEN[7] = {0x1C, 0x3E, 0x78, 0x70, 0x78, 0x3E, 0x1C};
const uint8_t SPRITE_PAC_CLOSED[7] = {0x1C, 0x3E, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C};

void drawGhost(int x, int y, uint16_t bodyColor, bool shades) {
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 7; c++)
      if (SPRITE_GHOST[r] & (1 << (6 - c)))
        dma_display->drawPixel(x + c, y + r, bodyColor);
  if (shades) {
    dma_display->fillRect(x + 1, y + 2, 2, 2, C_BLACK);
    dma_display->fillRect(x + 4, y + 2, 2, 2, C_BLACK);
    dma_display->drawFastHLine(x + 1, y + 2, 5, C_WHITE);
  } else {
    dma_display->drawPixel(x + 2, y + 2, C_WHITE);
    dma_display->drawPixel(x + 5, y + 2, C_WHITE);
    dma_display->drawPixel(x + 2, y + 3, C_BLUE);
    dma_display->drawPixel(x + 5, y + 3, C_BLUE);
  }
}

void drawMsPacMan(int x, int y, bool mouthOpen, bool flipX, bool hasBow) {
  const uint8_t* bmp = mouthOpen ? SPRITE_PAC_OPEN : SPRITE_PAC_CLOSED;
  for (int r = 0; r < 7; r++) {
    for (int c = 0; c < 7; c++) {
      int srcCol = flipX ? c : (6 - c);
      if (bmp[r] & (1 << srcCol))
        dma_display->drawPixel(x + c, y + r, C_YELLOW);
    }
  }
  if (hasBow) {
    int bx = flipX ? (x + 3) : (x + 1);
    dma_display->drawPixel(bx, y - 1, C_RED);
    dma_display->drawPixel(bx + 1, y, C_RED);
    dma_display->drawPixel(bx + 2, y - 1, C_RED);
  }
}
/*
void drawJunior(int x, int y, bool mouthOpen, bool hasPropeller) {
  const uint8_t* bmp = mouthOpen ? SPRITE_PAC_OPEN : SPRITE_PAC_CLOSED;
  for (int r = 1; r < 6; r++)
    for (int c = 1; c < 6; c++)
      if (bmp[r] & (1 << (6 - c)))
        dma_display->drawPixel(x + c - 1, y + r - 1, C_YELLOW);
  if (hasPropeller) {
    dma_display->drawPixel(x + 2, y - 1, C_BLUE);
    dma_display->drawFastHLine(x + 1, y - 2, 3, C_CYAN);
  }
}
*/

void drawJunior(int x, int y, bool mouthOpen, bool hasPropeller) {
  const uint8_t* bmp = mouthOpen ? SPRITE_PAC_OPEN : SPRITE_PAC_CLOSED;
  for (int r = 1; r < 6; r++) {
    for (int c = 1; c < 6; c++) {
      if ((r == 1 || r == 5) && (c == 1 || c == 5)) continue;
      if (bmp[r] & (1 << (6 - c)))
        dma_display->drawPixel(x + c - 1, y + r - 1, C_YELLOW);
    }
  }
  if (hasPropeller) {
    dma_display->drawPixel(x + 2, y - 1, C_BLUE);
    dma_display->drawFastHLine(x + 1, y - 2, 3, C_CYAN);
  }
}

void drawMinivan(int x, int y, uint16_t color, uint16_t windowColor) {
  if (windowColor == 0xFFFF) windowColor = C_CYAN; // default sentinel
  // Cabin filled out to the rear edge so the back runs straight down;
  // only the nose (right) steps in.
  dma_display->fillRect(x, y, 15, 3, color);
  dma_display->fillRect(x, y + 3, 16, 4, color);
  dma_display->fillRect(x + 2, y + 1, 3, 2, windowColor);
  dma_display->fillRect(x + 8, y + 1, 4, 2, windowColor);
  dma_display->drawPixel(x + 15, y + 4, C_WHITE); // Headlight
  dma_display->fillRect(x + 2, y + 7, 3, 2, C_GRAY);
  dma_display->fillRect(x + 11, y + 7, 3, 2, C_GRAY);
}

void drawCarTilted(int x, int y, uint16_t color, int frontLift, int rearLift) {
  // Body and cabin drawn column by column, lift interpolated between
  // the rear wheel (col 2) and front wheel (col 8), so the car pitches
  // as each wheel rides over a bump.
  for (int col = 0; col < 12; col++) {
    float f = (col - 2) / 6.0f;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    int lift = (int)(rearLift + (frontLift - rearLift) * f + 0.5f);
    dma_display->drawFastVLine(x + col, y + 2 - lift, 3, color);
    if (col >= 3 && col <= 8)
      dma_display->drawFastVLine(x + col, y - lift, 2, color);
  }
  dma_display->fillRect(x + 2, y + 5 - rearLift, 2, 2, C_GRAY);
  dma_display->fillRect(x + 8, y + 5 - frontLift, 2, 2, C_GRAY);
}

void drawCar(int x, int y, uint16_t color) {
  drawCarTilted(x, y, color, 0, 0);
}

void drawBattery(int x, int y) {
  dma_display->fillRect(x + 1, y, 2, 2, C_RED);
  dma_display->fillRect(x + 7, y, 2, 2, C_BLUE);
  dma_display->fillRect(x, y + 2, 10, 8, C_GRAY);
  dma_display->drawFastHLine(x + 1, y + 4, 8, C_WHITE);
}
/*
void drawStork(int x, int y, bool hasBundle, bool flipX) {
  dma_display->drawFastHLine(x, y + 2, 4, C_ORANGE);
  dma_display->fillRect(x + 4, y + 1, 3, 3, C_WHITE);
  dma_display->fillRect(x + 6, y + 3, 5, 3, C_WHITE);
  dma_display->drawFastHLine(x + 6, y + 1, 4, C_CYAN);
  if (hasBundle) dma_display->fillCircle(x + 2, y + 6, 2, C_WHITE);
}
*/

void drawStork(int x, int y, bool hasBundle, bool flipX) {
  if (!flipX) {
    dma_display->drawFastHLine(x, y + 2, 4, C_ORANGE);
    dma_display->fillRect(x + 4, y + 1, 3, 3, C_WHITE);
    dma_display->fillRect(x + 6, y + 3, 5, 3, C_WHITE);
    dma_display->drawFastHLine(x + 6, y + 1, 4, C_CYAN);
    if (hasBundle) dma_display->fillCircle(x + 2, y + 6, 2, C_WHITE);
  } else {
    dma_display->drawFastHLine(x + 7, y + 2, 4, C_ORANGE); // 11 - 0 - 4 = 7
    dma_display->fillRect(x + 4, y + 1, 3, 3, C_WHITE);      // 11 - 4 - 3 = 4
    dma_display->fillRect(x, y + 3, 5, 3, C_WHITE);          // 11 - 6 - 5 = 0
    dma_display->drawFastHLine(x + 1, y + 1, 4, C_CYAN);     // 11 - 6 - 4 = 1
    if (hasBundle) dma_display->fillCircle(x + 8, y + 6, 2, C_WHITE); // 10 - 2 = 8
  }
}


void drawCherry(int x, int y) {
  dma_display->drawLine(x + 1, y + 3, x + 3, y, C_GREEN);
  dma_display->drawLine(x + 4, y + 3, x + 3, y, C_GREEN);
  dma_display->fillRect(x, y + 3, 2, 2, C_RED);
  dma_display->fillRect(x + 3, y + 3, 2, 2, C_RED);
}

void drawPretzel(int x, int y) {
  dma_display->drawRect(x, y + 1, 3, 3, C_ORANGE);
  dma_display->drawRect(x + 2, y + 1, 3, 3, C_ORANGE);
}

void drawHeart(int x, int y) {
  dma_display->drawPixel(x + 1, y, C_PINK);
  dma_display->drawPixel(x + 3, y, C_PINK);
  dma_display->fillRect(x, y + 1, 5, 2, C_PINK);
  dma_display->fillRect(x + 1, y + 3, 3, 1, C_PINK);
  dma_display->drawPixel(x + 2, y + 4, C_PINK);
}

// ==========================================

// ---------- time ----------
static void updateClockState() {
  struct tm tmv;
  if (getLocalTime(&tmv, 0) && tmv.tm_year > 120) {
    if (!everSynced || (millis() - lastSyncMs > 3600000UL)) {
      // Treat a fresh NTP-backed reading as a sync point hourly.
      lastSyncEpoch = mktime(&tmv);
      lastSyncMs = millis();
      everSynced = true;
    }
    clkHour12 = tmv.tm_hour % 12; if (clkHour12 == 0) clkHour12 = 12;
    clkMin = tmv.tm_min; clkSec = tmv.tm_sec;
    clkWday = tmv.tm_wday; clkMonth = tmv.tm_mon + 1; clkDay = tmv.tm_mday;
    // Unsynced grace: 24 h from last sync, then flashing 12:00.
    clkSynced = (millis() - lastSyncMs) < 24UL * 3600UL * 1000UL;
  } else {
    clkSynced = false;
  }
}
static int minuteOfDay() {
  struct tm tmv;
  if (!getLocalTime(&tmv, 0)) return -1;
  return tmv.tm_hour * 60 + tmv.tm_min;
}

// ---------- schedule ----------
struct ProfileTimes { int sodMin, eodMin[7]; int dimStartMin[7], dimEndMin; };
// wday 0=Sun..6=Sat. Work: SOD 8:00, EOD 16:00 Mon-Thu, 12:00 Fri,
// dim from EOD to 7:30 next morning, all weekend from Fri noon.
// Home: SOD 7:00, EOD 17:00 daily, dim 21:00-6:00 daily.
static bool isDimPeriod(int wday, int mod) {
  if (cfg.profile == 1) return mod >= 21 * 60 || mod < 6 * 60;
  if (wday == 0 || wday == 6) return true;              // weekend
  if (wday == 5) return mod >= 12 * 60 || mod < 7 * 60 + 30; // Fri
  if (wday == 1) return mod >= 16 * 60 || mod < 7 * 60 + 30; // Mon
  return mod >= 16 * 60 || mod < 7 * 60 + 30;
}
static int pinnedSceneAt(int wday, int mod) {
  if (cfg.profile == 1) {
    if (mod == 7 * 60) return 1;    // SOD
    if (mod == 17 * 60) return 2;   // EOD
  } else {
    if (wday >= 1 && wday <= 5 && mod == 8 * 60) return 1;
    if (wday >= 1 && wday <= 4 && mod == 16 * 60) return 2;
    if (wday == 5 && mod == 12 * 60) return 2;
    if (wday >= 1 && wday <= 5 && mod == 11 * 60 + 30) return 22; // Lunch
  }
  return -1;
}
// Random pool: exclude 0 main, 1 SOD, 2 EOD, 22 lunch; day-gate
// 15 Monday, 16 Friday, 26 Weekend. No-repeat until exhausted.
static bool poolEligible(int id, int wday) {
  if (id == 0 || id == 1 || id == 2 || id == 22) return false;
  if (id == 15) return wday == 1;
  if (id == 16) return wday == 5;
  if (id == 26) return wday == 0 || wday == 6;
  return true;
}
static int pickRandomScene(int wday) {
  static bool used[TOTAL_SCENES] = {false};
  int avail[TOTAL_SCENES], n = 0;
  for (int i = 0; i < TOTAL_SCENES; i++)
    if (poolEligible(i, wday) && !used[i]) avail[n++] = i;
  if (n == 0) {
    memset(used, 0, sizeof(used));
    for (int i = 0; i < TOTAL_SCENES; i++)
      if (poolEligible(i, wday)) avail[n++] = i;
  }
  int pick = avail[random(n)];
  used[pick] = true;
  return pick;
}
static void startScene(int id) {
  activeScene = id;
  sceneStartMs = millis();
}

// ---------- brightness ----------
static uint8_t targetBrightness(int wday, int mod) {
  uint8_t cap = isDimPeriod(wday, mod) ? cfg.dimBright : cfg.maxBright;
  if (!cfg.ldrEnabled) return cap;
  // LDR works under the schedule cap: lights off -> dimmest.
  if (ldrRaw <= cfg.ldrDark) return cfg.dimBright;
  if (ldrRaw >= cfg.ldrBright) return cap;
  float f = (float)(ldrRaw - cfg.ldrDark) / (cfg.ldrBright - cfg.ldrDark);
  return cfg.dimBright + (uint8_t)(f * (cap - cfg.dimBright));
}
static void updateBrightness(int wday, int mod) {
  static uint32_t lastMs = 0;
  static float ldrSmooth = 0;
  uint32_t now = millis();
  if (now - lastMs < 100) return;
  float dt = (now - lastMs) / 1000.0f;
  lastMs = now;
  ldrSmooth += (analogRead(LDR_PIN) - ldrSmooth) * 0.05f;
  ldrRaw = (uint16_t)ldrSmooth;
  float target = targetBrightness(wday, mod);
  float step = 30.0f * dt;  // fade ~30 counts/sec: several seconds
  if (curBright < target) curBright = min(target, curBright + step);
  else if (curBright > target) curBright = max(target, curBright - step);
  dma_display->setBrightness8((uint8_t)curBright);
}

// ---------- web / settings ----------
static bool authed() {
  return server.hasArg("pw") && server.arg("pw") == cfg.settingsPass;
}
static String pageHead(const char *title) {
  String h = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>"; h += title; h += "</title><style>body{background:#111;color:#ff0;font-family:monospace;padding:16px;max-width:480px;margin:auto}";
  h += "input,select,button{width:100%;padding:10px;margin:6px 0;font-size:16px;background:#222;color:#fff;border:1px solid #44f;border-radius:6px;box-sizing:border-box}";
  h += "button{background:#22f;font-weight:bold}label{color:#0ff}</style></head><body>";
  return h;
}
static void handleRoot() {
  if (provisioning) {
    String h = pageHead("Clock Setup");
    h += "<h2>MS. PAC-MAN CLOCK SETUP</h2><form method='POST' action='/provision'>";
    h += "<label>WiFi SSID</label><input name='ssid' required>";
    h += "<label>WiFi password (blank if open)</label><input name='wpass' type='password'>";
    h += "<label>Profile</label><select name='profile'><option value='0'>Work</option><option value='1'>Home</option></select>";
    h += "<button>Save and restart</button></form></body></html>";
    server.send(200, "text/html", h);
    return;
  }
  String h = pageHead("Clock Settings");
  h += "<h2>MS. PAC-MAN CLOCK</h2>";
  h += "<p>Firmware " FIRMWARE_VERSION " | LDR <span id='ldr'>?</span> | Brightness ";
  h += String((int)curBright) + "</p>";
  if (cfg.passIsDefault) h += "<p style='color:#f80'>Default password in use - change it below.</p>";
  h += "<form method='POST' action='/save'>";
  h += "<label>Settings password</label><input name='pw' type='password' required>";
  h += "<label>New password (blank = keep)</label><input name='newpw' type='password'>";
  h += "<label>Profile</label><select name='profile'>";
  h += String("<option value='0'") + (cfg.profile == 0 ? " selected" : "") + ">Work</option>";
  h += String("<option value='1'") + (cfg.profile == 1 ? " selected" : "") + ">Home</option></select>";
  h += "<label>WiFi SSID</label><input name='ssid' value='" + cfg.wifiSsid + "'>";
  h += "<label>WiFi password</label><input name='wpass' type='password' placeholder='unchanged'>";
  h += "<label>Max brightness (<=150)</label><input name='maxbr' type='number' min='15' max='150' value='" + String(cfg.maxBright) + "'>";
  h += "<label>Dim brightness</label><input name='dimbr' type='number' min='1' max='60' value='" + String(cfg.dimBright) + "'>";
  h += "<label>LDR dark threshold</label><input name='ldrdark' type='number' value='" + String(cfg.ldrDark) + "'>";
  h += "<label>LDR bright threshold</label><input name='ldrbright' type='number' value='" + String(cfg.ldrBright) + "'>";
  h += "<label><input type='checkbox' name='ldren' style='width:auto'" + String(cfg.ldrEnabled ? " checked" : "") + "> LDR enabled</label><br>";
  h += "<label><input type='checkbox' name='flip' style='width:auto'" + String(cfg.flipPanel ? " checked" : "") + "> Flip panel orientation</label>";
  h += "<button>Save</button></form>";
  h += "<form method='POST' action='/update'><input name='pw' type='password' placeholder='password'><button>Check for update now</button></form>";
  h += "<form method='POST' action='/factory'><input name='pw' type='password' placeholder='password'><button>Factory reset</button></form>";
  h += "<script>setInterval(()=>fetch('/status').then(r=>r.text()).then(t=>document.getElementById('ldr').innerText=t),1000)</script>";
  h += "</body></html>";
  server.send(200, "text/html", h);
}
static void denyOrLock() {
  if (++failedLogins >= 3 && apOpen) {
    WiFi.softAPdisconnect(true);
    apOpen = false;
    Serial.println("AP closed: 3 failed logins");
  }
  server.send(403, "text/plain", "bad password");
}
static void handleProvision() {
  cfg.wifiSsid = server.arg("ssid");
  cfg.wifiPass = server.arg("wpass");
  cfg.profile = server.arg("profile").toInt();
  saveSettings(cfg);
  server.send(200, "text/plain", "saved, restarting");
  delay(500);
  ESP.restart();
}
static void handleSave() {
  if (!authed()) return denyOrLock();
  failedLogins = 0;
  if (server.arg("newpw").length()) {
    cfg.settingsPass = server.arg("newpw");
    cfg.passIsDefault = false;
  }
  cfg.profile = server.arg("profile").toInt();
  cfg.wifiSsid = server.arg("ssid");
  if (server.arg("wpass").length()) cfg.wifiPass = server.arg("wpass");
  cfg.maxBright = constrain(server.arg("maxbr").toInt(), 15, 150);
  cfg.dimBright = constrain(server.arg("dimbr").toInt(), 1, 60);
  cfg.ldrDark = server.arg("ldrdark").toInt();
  cfg.ldrBright = server.arg("ldrbright").toInt();
  cfg.ldrEnabled = server.hasArg("ldren");
  cfg.flipPanel = server.hasArg("flip");
  saveSettings(cfg);
  server.send(200, "text/plain", "saved");
}
static void handleFactory() {
  if (!authed()) return denyOrLock();
  factoryResetSettings();
  server.send(200, "text/plain", "reset, restarting");
  delay(500);
  ESP.restart();
}

// ---------- GitHub auto-update ----------
static bool versionNewer(const String &tag) {
  int a[3] = {0,0,0}, b[3] = {0,0,0};
  sscanf(FIRMWARE_VERSION, "%d.%d.%d", &a[0], &a[1], &a[2]);
  sscanf(tag.c_str() + (tag.startsWith("v") ? 1 : 0), "%d.%d.%d", &b[0], &b[1], &b[2]);
  for (int i = 0; i < 3; i++) if (b[i] != a[i]) return b[i] > a[i];
  return false;
}
static void checkForUpdate() {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClientSecure client;
  client.setInsecure();  // TODO: pin GitHub CA bundle
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, "https://api.github.com/repos/" UPDATE_REPO "/releases/latest")) return;
  http.addHeader("User-Agent", "ms-pacman-clock");
  if (http.GET() != 200) { http.end(); return; }
  String body = http.getString();
  http.end();
  int ti = body.indexOf("\"tag_name\"");
  int ui = body.indexOf("\"browser_download_url\"");
  if (ti < 0 || ui < 0) return;
  String tag = body.substring(body.indexOf('"', body.indexOf(':', ti) + 1) + 1);
  tag = tag.substring(0, tag.indexOf('"'));
  String url = body.substring(body.indexOf('"', body.indexOf(':', ui) + 1) + 1);
  url = url.substring(0, url.indexOf('"'));
  if (!versionNewer(tag)) { Serial.println("update: current"); return; }
  Serial.printf("update: %s available\n", tag.c_str());
  otaInProgress = true;
  dma_display->clearScreen();
  drawSmallText(16, 8, "UPDATING", C_YELLOW);
  dma_display->flipDMABuffer();
  if (!http.begin(client, url)) { otaInProgress = false; return; }
  if (http.GET() != 200) { http.end(); otaInProgress = false; return; }
  int len = http.getSize();
  if (!Update.begin(len > 0 ? len : UPDATE_SIZE_UNKNOWN)) { http.end(); otaInProgress = false; return; }
  size_t written = Update.writeStream(*http.getStreamPtr());
  http.end();
  if (Update.end() && Update.isFinished() && (len <= 0 || (int)written == len)) {
    drawSmallText(22, 12, "DONE!", C_GREEN);
    dma_display->flipDMABuffer();
    delay(1000);
    ESP.restart();
  }
  otaInProgress = false;
}
static void handleUpdate() {
  if (!authed()) return denyOrLock();
  server.send(200, "text/plain", "checking");
  checkForUpdate();
}

// ---------- setup / loop ----------
static void openAP(bool showOnPanel) {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  apOpen = true;
  apCloseAtMs = millis() + 10UL * 60UL * 1000UL;  // 10-minute window
  if (showOnPanel) {
    dma_display->clearScreen();
    drawSmallText(2, 2, "WIFI SETUP", C_CYAN);
    drawSmallText(2, 10, AP_SSID, C_YELLOW);
    drawSmallText(2, 18, AP_PASSWORD, C_WHITE);
    drawSmallText(2, 26, "192.168.4.1", C_GREEN);
    dma_display->flipDMABuffer();
  }
}

void setup() {
  Serial.begin(115200);
  bootMs = millis();
  cfg = loadSettings();
  pinMode(BOOT_PIN, INPUT_PULLUP);
  analogReadResolution(12);
  analogSetPinAttenuation(LDR_PIN, ADC_11db);

  HUB75_I2S_CFG::i2s_pins pins = {R1_PIN,G1_PIN,B1_PIN,R2_PIN,G2_PIN,B2_PIN,
    A_PIN,B_PIN,C_PIN,D_PIN,E_PIN,LAT_PIN,OE_PIN,CLK_PIN};
  HUB75_I2S_CFG mx(PANEL_RES_X, PANEL_RES_Y, PANEL_CHAIN, pins);
  mx.clkphase = false;
  mx.i2sspeed = HUB75_I2S_CFG::HZ_10M;
  mx.min_refresh_rate = 120;
  mx.double_buff = true;
  dma_display = new MatrixPanel_I2S_DMA(mx);
  dma_display->begin();
  dma_display->setBrightness8((uint8_t)curBright);
  if (cfg.flipPanel) dma_display->setRotation(2);
  C_BLACK=dma_display->color565(0,0,0); C_YELLOW=dma_display->color565(255,220,0);
  C_RED=dma_display->color565(255,25,25); C_PINK=dma_display->color565(255,160,210);
  C_CYAN=dma_display->color565(0,240,255); C_ORANGE=dma_display->color565(255,165,0);
  C_BLUE=dma_display->color565(33,33,255); C_WHITE=dma_display->color565(255,255,255);
  C_GREEN=dma_display->color565(0,220,60); C_PELLET=dma_display->color565(255,190,160);
  C_GRAY=dma_display->color565(150,150,160); C_BROWN=dma_display->color565(160,90,30);

  provisioning = cfg.wifiSsid.length() == 0;
  if (provisioning) {
    openAP(true);
  } else {
    WiFi.mode(WIFI_STA);
    WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(200);
    configTzTime("CST6CDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.google.com", "time.cloudflare.com");
    if (cfg.profile == 0) openAP(false);  // work: silent settings AP, 10 min
    else MDNS.begin("mspacman");          // home: mspacman.local
  }

  ArduinoOTA.setHostname("mspacman");
  ArduinoOTA.setPassword(AP_PASSWORD);
  ArduinoOTA.onStart([](){ otaInProgress = true; });
  ArduinoOTA.onEnd([](){});
  ArduinoOTA.onError([](ota_error_t){ otaInProgress = false; });
  ArduinoOTA.begin();

  server.on("/", handleRoot);
  server.on("/provision", HTTP_POST, handleProvision);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/factory", HTTP_POST, handleFactory);
  server.on("/update", HTTP_POST, handleUpdate);
  server.on("/status", [](){ server.send(200, "text/plain", String(ldrRaw)); });
  server.begin();
  startScene(0);
}

void loop() {
  server.handleClient();
  ArduinoOTA.handle();
  if (otaInProgress) { delay(10); return; }

  // BOOT held 10 s while running: reset settings password to default.
  static uint32_t bootHeldSince = 0;
  if (digitalRead(BOOT_PIN) == LOW) {
    if (!bootHeldSince) bootHeldSince = millis();
    else if (millis() - bootHeldSince > 10000) {
      cfg.settingsPass = DEFAULT_SETTINGS_PASSWORD;
      cfg.passIsDefault = true;
      saveSettings(cfg);
      bootHeldSince = 0;
      dma_display->clearScreen();
      drawSmallText(4, 12, "PW RESET", C_GREEN);
      dma_display->flipDMABuffer();
      delay(1500);
    }
  } else bootHeldSince = 0;

  if (apOpen && !provisioning && millis() > apCloseAtMs) {
    WiFi.softAPdisconnect(true);
    apOpen = false;
    if (cfg.profile == 0) WiFi.mode(WIFI_STA);
  }
  if (provisioning) { delay(50); return; }  // setup screen stays up

  updateClockState();
  int mod = minuteOfDay();
  updateBrightness(clkWday, mod < 0 ? 12 * 60 : mod);

  uint32_t now = millis();
  bool sceneDone = now - sceneStartMs >= SCENES[activeScene].durationMs;
  if (clkSynced && mod >= 0) {
    int pinned = pinnedSceneAt(clkWday, mod);
    if (pinned >= 0 && lastPinnedMinute != mod) {
      lastPinnedMinute = mod;
      lastQuarter = mod / 15;  // pinned wins, random skips this slot
      startScene(pinned);
    } else if (mod % 15 == 0 && lastQuarter != mod / 15) {
      lastQuarter = mod / 15;
      startScene(pickRandomScene(clkWday));
    } else if (activeScene != 0 && sceneDone) {
      startScene(0);
    }
    // Daily update check at 2:00 a.m.
    struct tm tmv;
    if (getLocalTime(&tmv, 0) && tmv.tm_hour == 2 && tmv.tm_min == 0 &&
        lastUpdateCheckDay != tmv.tm_yday) {
      lastUpdateCheckDay = tmv.tm_yday;
      checkForUpdate();
    }
  } else {
    // Unsynced: flashing 12:00 main screen, cutscene ~every 15 min.
    static uint32_t lastUnsyncedScene = 0;
    if (now - lastUnsyncedScene > 15UL * 60UL * 1000UL && activeScene == 0) {
      lastUnsyncedScene = now;
      startScene(pickRandomScene(3));  // day unknown: ungated pool
    } else if (activeScene != 0 && sceneDone) {
      startScene(0);
    }
  }

  renderScene(activeScene, now - sceneStartMs, SCENES[activeScene].durationMs);
  dma_display->flipDMABuffer();
  delay(25);
}
