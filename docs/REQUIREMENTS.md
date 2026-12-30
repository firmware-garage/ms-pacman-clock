# Ms. Pac-Man Clock — Program Requirements

Status: DRAFT for discussion, 2026-12-29. Captures Greg's stated
requirements plus gaps/decisions identified in review. Nothing here is
implemented yet. The demo firmware under `Ms_Pacman_Clock_Demo/` is
reference material (sprites, scenes, web UI patterns), not the clock
firmware.

Hardware: ESP32-S3 (N16R8), 64x32 P5 HUB75 panel (ICN2037BP drivers,
default library config), GM5539 photoresistor (5 mm LDR, 50–100 kΩ at
10 lux, 100 mW) for ambient light.

Two deployments from one codebase: **work clock** (classroom) and
**home clock** (living room). Preference: one binary, deployment
profile + settings stored in NVS, so the GitHub auto-update serves both.

## Stated requirements

### Provisioning and networking
- First boot: AP mode requesting WiFi credentials; AP SSID and password
  shown on the panel.
- Subsequent boots: join saved WiFi, NTP sync, then open AP silently
  for menu/settings access (work clock: school WiFi blocks
  node-to-node traffic, so the AP is the only way in).
- Boot with an on-board button held: return to AP WiFi setup page
  (recovery for a forgotten settings-menu password).
- Home clock: once WiFi credentials are stored, no AP; settings via
  mDNS on the home network.

### Display behavior
- Main screen is scene 0 (big clock + chase) with real time/date.
- Random cutscene on the quarter hours (:00/:15/:30/:45).
- Monday scene only on Monday, Friday scene only on Friday.
- Start-of-day cutscene 8:00 a.m.; end-of-day 4:00 p.m. Mon–Thu,
  12:00 p.m. Friday (work profile).
- Dim to brightness 15 or lower 4:00 p.m.–7:30 a.m. and all weekend
  (work profile). Home profile: no evening dimming, different
  SOD/EOD times.
- Maximum brightness 150 (no visible gain beyond).
- Photoresistor adjusts brightness with ambient light.
- Auto-update from a binary on GitHub, checking once a day.

## Gaps and decisions needed

### Time
- Timezone/DST: POSIX TZ string for America/Chicago
  (`CST6CDT,M3.2.0,M11.1.0`) so DST is automatic. Confirm both clocks
  stay Central.
- NTP on school WiFi: UDP 123 may be blocked. Fallback plan if NTP
  never answers (HTTP Date header? retry forever showing unset time?).
- No RTC: after a power outage with WiFi down, the clock has no time.
  What does it show — setup screen, blinking 12:00, last known time
  plus millis drift? Resync interval while running (hourly is cheap).
- Cutscene corner clock and scene 0 date must show real time/date
  (demo hardcodes 10:30 / WED NOV 11).

### Provisioning and security
- Which button, hold how long, and what exactly it resets: WiFi
  credentials only, settings password only, or full factory reset?
  (BOOT/GPIO0 is the usual candidate; check it is not needed at
  runtime for anything else.)
- Settings-menu password: separate from AP password? Default value,
  changeable in menu, lockout after failed attempts? Students in a
  classroom will find the AP; assume they try.
- "Silent" AP: hidden SSID, or just not announced on screen? Hidden
  SSIDs are still discoverable; the password is the real gate. AP
  timeout (e.g. closes 30 min after boot unless a button press
  reopens it) would shrink the exposure window — but then settings
  access needs physical access each time. Decide.
- AP+STA run simultaneously on the school AP's channel (ESP32
  constraint); fine, but range/channel follow the school network.
- School WiFi flavor: WPA2-PSK, WPA2-Enterprise (802.1X), captive
  portal, MAC registration? ESP32-S3 is 2.4 GHz only — confirm a
  2.4 GHz SSID exists in the classroom. Setup page should offer a
  scanned SSID list, not just free text.
- Credentials and settings in NVS; settings survive OTA updates.

### Scheduling and scenes
- Quarter-hour cutscene: pool definition. Exclude SOD/EOD/boot/kill
  screen from the random pool; tag day-specific scenes (Monday,
  Friday — also Weekend No Alarm only Sat/Sun? Lunch Truce only near
  noon?). No-repeat until the pool is exhausted, or pure random?
- Cutscene duration vs. return to clock: scenes are 6–12 s in the
  demo; keep per-scene durations?
- SOD/EOD triggers: fire once at the minute; if the clock boots at
  8:02, skip or play late? Weekends: no SOD/EOD (work). Home times
  TBD.
- Dimming schedule edges: bright 7:30 a.m.–4:00 p.m. Mon–Fri (work);
  Friday dim starts at noon EOD or 4 p.m.? Fade vs. step change.
- Manual brightness override from the menu: expires when (next
  schedule edge, next boot, never)?

### Photoresistor
- Divider design: GM5539 is 50–100 kΩ at 10 lux and ~1 MΩ dark, so
  a 10 kΩ fixed resistor to 3.3 V gives a usable ADC swing; confirm
  against measured values in the classroom. Which ADC1 pin is free
  given the HUB75 pinout (GPIO 4–18 largely used)? 3 and 10 available.
- Placement: sensor must face the room, shielded from the panel's own
  glow, or brightness will chase its own tail. Smoothing/hysteresis
  so passing shadows do not pump the brightness.
- Interaction with schedule dimming: LDR sets brightness within the
  schedule's cap (150 day / 15 night), or LDR overrides schedule?
  Calibration values exposed in the settings menu with a live light
  readout for setup. Sensor failure fallback: schedule-only.

### Auto-update
- Mechanism: GitHub Releases asset (`firmware.bin`) + version check
  against the release tag; HTTPS with certificate validation.
  Version embedded at build time, shown in settings and on boot.
- One binary for both clocks (profile in NVS)
- When: daily check at what time — avoid updating mid-class;
  2 a.m. check-and-apply.
- Failure handling: bad download, power loss mid-flash (dual OTA
  partitions + rollback cover this), GitHub unreachable — retry next
  day, never brick. Manual "check now" in settings. Keep the
  ArduinoOTA path as a bench fallback. This is from AP mode?
- Release process: who builds and uploads the binary, version
  numbering scheme.  I build locally and push.  I need instruction
  on numbering scheme.

### Settings menu contents (proposed)
Profile (work/home), brightness + override, dim schedule, SOD/EOD
times, cutscene pool/frequency on-off, timezone, NTP server, WiFi
change, settings password change, LDR calibration + live readout,
firmware version + update check, status (IP, RSSI, last NTP sync,
uptime), restart, factory reset, scene preview.

### Robustness
- Watchdog and brownout behavior; 5 V supply sized for panel peaks
  (up to ~4 A at full white; brightness cap 150 helps).
- WiFi drop mid-run: reconnect with backoff, clock keeps time from
  last sync; AP settings stay available on the work clock.
- Long-run stability: no memory leaks in the web server, millis()
  rollover (~49 days) handled.
- Second panel proven.  All hardware present for second deployment.

## Decisions (2026-12-29, Greg)

- **NTP verified** on school WiFi with a test sketch flashed to an S3:
  serial monitor showed pass on all tests (open "Student" SSID, DHCP,
  DNS, raw NTP local + public pools, HTTP Date fallback,
  configTzTime). Test sketch to be kept with the project.
- **No WiFi / no NTP fallback:** keep showing current time from last
  sync, unsynced, for up to 24 hours. After 24 hours without sync,
  flashing 12:00 like an old-school clock after a power failure.
- **No WiFi / no NTP on power up:** After appropriate retry time,
  flash 12:00.  All cutscenes available at approximate 15 min intervals.
- **School WiFi:** 2.4 GHz, open student network, no security. No
  Enterprise/captive-portal handling needed for the work clock.
- **Silent AP timeout:** 10 minutes after boot, then AP closes.
  Normal power failures trigger the window, which is fine; for
  settings access Greg interrupts power himself with phone ready.
- **Password reset:** press and hold BOOT for 10 seconds while the
  software is running normally (explicitly NOT held during power
  cycle — that would enter download mode). Rewrites the settings
  password to default; on next power cycle the AP accepts the
  default and prompts for a password change.
- **Scene pool:** no-repeat until the eligible pool is exhausted,
  except gated scenes. Lunch Truce is pinned to 11:30 a.m. (not in
  the random pool, so it cannot hang up no-repeat). Weekend No Alarm
  enters the pool only Sat/Sun; Monday scene only Monday, Friday
  scene only Friday.
- **LDR purpose:** the odd day with no class — lights off means
  display stays at dimmest even inside the bright schedule window.
  Sensor faces upward behind the panel, in a hole in the support
  frame that houses the circuit board and power barrel jack; white
  ceiling with large LED panels above. Scaling/calibration needed so
  daylight through windows with lights off still knocks brightness
  back.
- **Dimming window (work):** starts at EOD, Friday 12:00 p.m.,
  through SOD Monday 7:30 a.m. (i.e. dim from Friday noon all
  weekend; weekday evenings dim from 4:00 p.m. EOD to 7:30 a.m.).
- **Dimming window (home):** starts at 9:00 p.m., through 6:00 a.m.,
  7 days a week.  

## Decisions (2026-12-29, Greg, round 2)

- LDR pin candidates GPIO 3 and 10. **Use GPIO 10** (ADC1): GPIO 3 is
  a strapping pin (JTAG signal source select) whose boot-time level
  matters; a divider hanging on it is asking for a weird boot. GPIO 10
  has no strapping role.
- One binary for both clocks, profile in NVS. Confirmed.
- Update check-and-apply at 2:00 a.m. daily.
- ArduinoOTA bench fallback: yes, from AP mode — join the clock's AP
  and upload to 192.168.4.1 (the demo's `esp32-s3-ota` env pattern).
  On the home clock it also works over the LAN via mDNS hostname.
- Release process: Greg builds locally and pushes. Version numbering:
  semantic `vMAJOR.MINOR.PATCH` (e.g. `v1.0.0` first release,
  `v1.1.0` new feature, `v1.1.1` fix). The version string is compiled
  in (`FIRMWARE_VERSION`), the GitHub Release tag matches it exactly,
  and the release asset is always named `firmware.bin`. The clock
  compares its compiled version against the latest release tag and
  updates only if the tag is newer. Never reuse or move a tag.
- Second panel proven; all hardware present for second deployment.
- Unsynced boot: after appropriate retry time, flashing 12:00, with
  all cutscenes still available at approximate 15-minute intervals
  (millis-based cadence, no day-gating since the day is unknown).
- Dimming window (work) ends SOD Monday 7:30 a.m. (bright from 7:30,
  SOD scene at 8:00).
- Dimming window (home): 9:00 p.m.–6:00 a.m., 7 days a week.
- **LDR divider wiring:** 3.3 V -> LDR -> GPIO 10 node -> 10 kΩ -> GND,
  so ADC voltage rises with light. Expected node voltage: ~2.75 V
  bright classroom (LDR ~2 kΩ), ~1.65 V lit room (~10 kΩ),
  0.30–0.55 V at 10 lux (50–100 kΩ), ~0.03 V dark (~1 MΩ). Node
  never exceeds 3.3 V. Optional 100 nF from GPIO 10 to GND for
  noise smoothing. ADC attenuation 11 dB for full 3.3 V range.
- **AP SSID / default password:** in `include/secrets.h`, gitignored,
  with committed `include/secrets.example.h` template. Caveat: values
  compile into the public release binary and are extractable, so they
  are convenience defaults, not strong secrets. Per-clock settings
  password change after setup is the real protection. (Alternative
  considered: derive default from MAC address; rejected for now in
  favor of a known default Greg controls.)

## Decisions (2026-12-29, Greg, round 3)

- Home SOD 7:00 a.m., EOD 5:00 p.m., 7 days a week.
- Event priority: pinned events (SOD/EOD/Lunch Truce) win; random
  quarter-hour cutscene is lowest priority and skips a colliding
  slot without advancing the pool.
- Random pool: all scenes except boot sequence, kill screen, SOD,
  EOD, Lunch Truce; day-gated scenes (Monday/Friday/Weekend) enter
  only on their days. No-repeat until pool exhausted.
- Settings lockout: three failed password attempts closes the AP
  until next power cycle.
- mDNS hostname: `mspacman.local`.
- Brightness fades over several seconds at SOD/EOD and on ambient
  (LDR) changes. Brightness 15 verified visible with correct colors;
  below 15 untested.
- LDR limits adjustable in situ: live readout in settings, thresholds
  stored in NVS.
- Panel orientation flip option in setup menu.
- No factory-reset beyond BOOT-hold password reset: forgotten
  password + changed WiFi is still covered (reset password, next
  boot's AP window changes WiFi). A menu factory-reset item remains
  cheap insurance against corrupted NVS; include it in settings.
