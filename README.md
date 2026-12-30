# ms-pacman-clock
A 64x32 LED panel wall clock with Ms. Pacman themes

Design and program requirements: [docs/REQUIREMENTS.md](docs/REQUIREMENTS.md). Demo firmware is under `Ms_Pacman_Clock_Demo/` as reference.

## Build

1. Copy `include/secrets.example.h` to `include/secrets.h`, fill in
   AP SSID/password and the default settings password.
2. First flash over USB: `pio run -e esp32-s3-devkitc-1 -t upload`
   (OTA partition table). After that: GitHub auto-update daily at
   2 a.m., or bench OTA via `pio run -e esp32-s3-ota -t upload`
   joined to the clock's AP.
3. Release: bump `FIRMWARE_VERSION` in platformio.ini, build, tag
   `vX.Y.Z`, attach `firmware.bin` to the GitHub Release.
