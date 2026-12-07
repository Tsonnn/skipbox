# SkipBox v1.0

Auto-skips YouTube ads on your TVs and mutes the TV while an ad plays.
Runs on a Seeed XIAO ESP32C3 (also fits the ESP32-C3 SuperMini), powered
from a TV USB port. WiFi only — no Ethernet, no extra hardware.

## Flash it (easiest)

No Arduino IDE, no code. Plug the XIAO into your computer by USB, open the
flasher page in Chrome or Edge, and click flash:

**https://tsonnn.github.io/skipbox/flasher/**

(If that page isn't live yet, enable GitHub Pages on this repo first —
Settings → Pages → Deploy from a branch → `main`.)

## What it does

- Watches up to 4 Cast receivers (Chromecasts and Vizio built-in Cast)
  found by mDNS. New TVs are watched by default.
- Skips ads: sends SKIP_AD while a TV is buffering an ad (up to 5 tries
  per ad episode). Vizio built-in receivers never report ads, so the box
  uses the buffering state as the ad signal; real Chromecasts report the
  ad break directly.
- Mutes during ads: each TV has its own mute checkbox on the status page,
  on by default. The TV is muted for the whole ad break and the volume
  comes back when the show resumes. If you unmute by hand, the box stays
  out of the way until the next ad.
- Status page at http://skipbox.local — TV list, skip counts, recent
  events log. Refreshes every 10 s.
- OTA update from the status page — upload a new .bin, the box reboots
  into it. WiFi, TV picks, and mute settings survive.
- First boot (or no saved WiFi) starts an open hotspot "SkipBox-Setup"
  with a captive portal: pick your home WiFi, type the password, done.
  No IDE, no hardcoded network.

## Parts

- Seeed XIAO ESP32C3 (or ESP32-C3 SuperMini) — the whole box.
- USB-C cable (data, not charge-only) — to flash it, and to power it from
  the TV.
- That's it. No case, no extra parts. It lives on the TV USB port.

## Files

- `skipbox/skipbox.ino` — the whole firmware, one file. Board
  "XIAO_ESP32C3", USB CDC On Boot: Enabled, esp32 core 3.3.12.
- `firmware/SkipBox-v1.0.merged.bin` — full flash image (bootloader +
  partitions + app) for the web flasher and for a fresh chip.
- `firmware/SkipBox-v1.0.ino.bin` — app only, for OTA updates and
  manual flashing.
- `flasher/` — the web flasher page (`index.html`) and its
  `manifest.json`. Served by GitHub Pages.

## License

- Code: PolyForm Noncommercial 1.0.0 (`LICENSE`). Free for personal,
  noncommercial use.
- Build guide and docs: CC BY-NC 4.0 (`LICENSE-GUIDE`).
- Not for sale as a kit until 2028.
