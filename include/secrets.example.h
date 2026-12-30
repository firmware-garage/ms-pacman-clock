#pragma once
// Copy to secrets.h (same folder) and fill in. secrets.h is gitignored
// and must never be committed. Note: these values are compiled into
// the firmware binary, so anyone with the release binary can extract
// them with strings(1). Treat them as convenience defaults, not as
// strong secrets; the settings password should be changed per clock.

// Access point broadcast for provisioning and the settings window.
#define AP_SSID "MsPacMan-Clock"
#define AP_PASSWORD "change-me"

// Settings menu password before first change, and the value the
// BOOT-hold reset restores. Change it in the menu after setup.
#define DEFAULT_SETTINGS_PASSWORD "change-me-too"
