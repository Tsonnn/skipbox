# Firmware

Prebuilt SkipBox firmware. Current version: **v1.3.2**.

- `SkipBox-v1.3.2.merged.bin` (4 MB) — full flash image (bootloader +
  partitions + app). This is what the
  [web flasher](https://tsonnn.github.io/skipbox/flasher/) uses.
  Flash it to a fresh board.
- `SkipBox-v1.3.2.ino.bin` (1.2 MB) — app only. Use it for OTA updates
  from the SkipBox dashboard ("Update firmware"), or to re-flash just
  the app. Settings survive an OTA update.

Older versions (v1.0, v1.0.1, v1.0.3) are kept for rollback.

All are built from `skipbox/skipbox.ino` with esp32 core 3.3.12,
board "XIAO_ESP32C3", USB CDC On Boot: Enabled.
