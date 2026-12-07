# SkipBox v1.0.3 — production release

Auto-skips YouTube ads on your TVs. Runs on a Seeed XIAO ESP32C3 (also fits
the ESP32-C3 SuperMini), powered from a TV USB port. WiFi only — no
Ethernet, no extra hardware.

v1.0.3 makes mute OFF by default (Dec 6, 2026): the muting feature turned
out to be more trouble than it was worth (false mutes, unmute timing
between ads in a pod), so it is opt-in now. A TV mutes during ads only if
it is in the new NVS "muteyes" list. On the first v1.0.3 boot the list is
empty, so ALL TVs start with mute OFF. The mute checkbox is still on the
status page — check it for a TV to opt that TV back in. Skipping is
untouched: the box still skips ads, it just no longer mutes the audio
unless a TV is opted in. See the v1.0.3 note at the top of
`skipbox/skipbox.ino`.

## What it does

- Watches up to 4 Cast receivers (Chromecasts and Vizio built-in Cast)
  found by mDNS. New TVs are watched by default.
- Skips ads: sends SKIP_AD while a TV is buffering an ad (up to 5 tries
  per ad episode). Vizio built-in receivers never report ads, so the box
  uses the buffering state as the ad signal; real Chromecasts report the
  ad break directly.
- Mutes during ads (opt-in): each TV has its own mute checkbox on the
  status page, OFF by default. A TV that is opted in is muted for the
  whole ad break and the volume comes back when the show resumes. If you
  unmute by hand, the box stays out of the way until the next ad.
- Status page at http://skipbox.local — TV list, skip counts, recent
  events log. Refreshes every 10 s.
- OTA update from the status page — upload a new .bin, the box reboots
  into it. WiFi, TV picks, and mute settings survive.
- First boot (or no saved WiFi) starts an open hotspot "SkipBox-Setup"
  with a captive portal: pick your WiFi, pick your TVs, done.
