# SkipBox v1.3.2

Auto-skips YouTube ads on your TVs. Runs on a Seeed XIAO ESP32C3 (also fits
the ESP32-C3 SuperMini), powered from a TV USB port. WiFi only — no
Ethernet, no extra hardware.

## 👉 [Flash from your browser](https://tsonnn.github.io/skipbox/flasher/)

Plug the board into your computer with USB, open that page in Chrome or
Edge, click Install. No tools to install. Then join the "SkipBox-Setup"
hotspot it creates, pick your WiFi and your TVs, done.

## What it does

- Watches up to 4 Cast receivers (Chromecasts and Vizio built-in Cast)
  found by mDNS. New TVs are watched by default.
- Skips ads: sends SKIP_AD while a TV is buffering an ad (up to 5 fast
  tries per ad episode, then slower retries). In practice every TV we
  have tested — Vizio built-in Cast and real Chromecasts alike — is
  skipped via the buffering signal.
- Mutes during ads (opt-in per TV, OFF by default): a TV you opt in is
  muted for the ad break and the volume comes back when the show
  resumes. Unmute by hand and the box stays out of the way until the
  next ad.
- Dashboard at http://skipbox.local — TV list, skip counts, watch/mute
  switches, recent events log.
- Statistics page at http://skipbox.local/stats — confirmed skips,
  time saved, per-TV numbers, heap health, self-heal history.
- OTA update from the dashboard — upload a new .ino.bin, the box
  reboots into it. WiFi, TV picks, and mute settings survive.
- First boot (or no saved WiFi) starts an open hotspot "SkipBox-Setup"
  with a captive portal: pick your WiFi, pick your TVs, done.

## Self-heal (new since v1.3.0)

On the ESP32-C3, days of TLS connections fragment the heap until a
dropped TV can no longer reconnect — the TV is on and announcing, but
the box cannot reach it. SkipBox detects that wedge and reboots itself
once to recover:

- Fast tier: TV announcing via mDNS but unreachable 60+ min with the
  heap badly fragmented (largest block under 12 KB).
- Long tier: TV announcing but unreachable 60+ min with 50+ failed
  attempts (about 95 min in practice), whatever the heap looks like.
- A TV that is off or unplugged is not announcing, so it never
  triggers a reboot. A latch prevents reboot loops: one heal per TV
  until it reconnects.
- Skip counters are saved hourly and survive reboots.

Proven in daily use: 5 self-heals in the first 5 days of v1.3.2, every
wedge recovered with no hands on the box, 448 confirmed skips.

Known limit: after several days the dashboard/stats pages can load
slowly or blank out for a while (heap pressure). Skipping keeps
working and the pages recover on their own.

## Build it yourself

Source is `skipbox/skipbox.ino`. Arduino IDE / arduino-cli, esp32 core
3.3.12, board "XIAO_ESP32C3", USB CDC On Boot: Enabled. Prebuilt
firmware is in `firmware/` — see `firmware/README.md` for which file
does what.

## License

Code: PolyForm Noncommercial 1.0.0 (see LICENSE). Guide/docs:
CC BY-NC 4.0 (see LICENSE-GUIDE). Free for personal, noncommercial use.
