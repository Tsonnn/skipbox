# Firmware

Prebuilt SkipBox v1.0 firmware.

- `SkipBox-v1.0.merged.bin` (4 MB) — full flash image (bootloader +
  partitions + app). This is what the web flasher uses. Flash it to a
  fresh board.
- `SkipBox-v1.0.ino.bin` (1.2 MB) — app only. Use it for OTA updates
  from the SkipBox status page, or to re-flash just the app.

Both are built from `skipbox/skipbox.ino` with esp32 core 3.3.12,
board "XIAO_ESP32C3", USB CDC On Boot: Enabled.
