// SkipBox v1.0.3 — production release. Auto-skips YouTube ads and mutes
// the TV while ads play. Mute design (Tom, Nov 30): per-TV mute on the
// status page, OFF by default since v1.0.3 (Tom, Dec 6: muting is not
// worth the trouble); mute when an ad starts, restore the
// previous volume when it ends; never re-mute after the user unmutes by
// hand; unmute on disconnect. Revised Dec 1 (Tom): mute ALL ads until the
// regular show is back — the mute window is the whole ad break, so it
// stays muted through every ad in a pod and only unmutes when the show
// resumes (break ends on a Chromecast; a short hold after the last
// buffering episode on a Vizio).
// v0.8.8 (Tom, Dec 4-5): per-TV mute (the global toggle is gone — each
// TV has its own mute checkbox), OTA firmware update from the status
// page, a Skip Now button per TV, and a fix for the v0.8.7 log spam
// (the stale-state reset logged every second; now it logs once per
// stale episode). OTA fits the stock partition layout — the default
// 4MB table already has two app slots (app0/app1) + otadata, so no
// partition change was needed and the version stays 0.8.8, not 0.9.0.
// v0.8.9 (Dec 6): the v0.8.8 log fix FAILED live — the stale line still
// appeared ~once per second during a quiet episode (two screenshots,
// Dec 6) and static reading cannot explain the re-trigger. So the
// reset itself is now once-per-episode: a single flag (staleApplied)
// guards the whole reset and is cleared ONLY by a fresh MEDIA_STATUS.
// The log line also names the state before the reset and the seconds
// since the last MEDIA_STATUS, so the next screenshot shows the trigger.
// v0.8.10 (Dec 6): ROOT CAUSE, proven by the v0.8.9 diagnostic line —
// "was PLAYING, 4294967s since media" (2^32 ms is an unsigned underflow,
// not a real time). loop() captures now once at the top; pollMedia() can
// take up to 3 s and stamps lastMediaMs with a LATER millis(), so the
// stale check's (now - lastMediaMs) underflowed and was true on every
// poll, re-armed by each fresh MEDIA_STATUS. Fix: the stale check now
// takes a FRESH millis() reading instead of the captured now. Also: the
// status page shows only the last octet of each TV's IP (.13, .7, .6),
// and the first log line after a firmware change reads "Updated to
// vX.Y.Z — log cleared" (version stored in NVS key "fwver").
// v0.8.11 (Dec 6): the OTA upload gave no feedback — clicking
// "Upload & update" left the page silent until the success/failure
// page arrived (Tom, Dec 6). The form now shows feedback the instant
// it is submitted: the button disables and reads "Uploading...", and
// a line appears — "Uploading... please wait — do not close this page.
// The box reboots when it is done." The file input is also required,
// so an empty submit is blocked by the browser instead of sending a
// blank upload. Nothing else changes.
// v1.0 (Dec 6): production release — the v0.8.11 mute-test code, proven
// live, promoted as-is with no behavior change. The "(mute test)" label
// is gone from the title and header; mute is a production feature now,
// still on by default per TV. Version is v1.0 (header, FW_VERSION, and
// the status-page <h1> all agree). The phase2/ and phase3/ folders stay
// as history; this v1.0/ folder is the production line.
// v1.0.1 (Dec 6): the Guest stayed muted after "Ad ended — volume
// restored" was logged (Tom, Dec 6, 6:28 PM — a new show started, the
// box muted it, and it stayed muted until he unmuted it with the
// remote). Two causes. (1) unmuteAd() ignored whether its message
// actually sent — unlike muteAd(), which only claims success when the
// send works — so a failed unmute still cleared mutedByBox and logged
// "volume restored", and the box never retried. Now unmuteAd() returns
// true only when the send works; a failed send keeps mutedByBox set and
// logs "Unmute send FAILED — will retry.", and updateMute() only clears
// the ad state on a successful unmute, so the next poll retries at once.
// The reconnect-restore path (unmute on drop) gets the same check.
// (2) The mute itself was a false positive — the log said "Ad started"
// but it was a show. The box mutes on the TV's breakStatus clip, so the
// mute log now names the clip it saw ("Ad started — muted (was 1.00,
// clip <id>)", or "(no break clip)" when there is none), so the next
// false mute can be traced to the exact clip the TV reported. The
// toggle-off and untick unmute paths are unchanged (user-initiated,
// best-effort sends, user present to verify).
// v1.0.2 (Dec 6): the Guest kept unmuting on the 2nd ad of a pod, even
// on v1.0.1 (Tom, Dec 6, 7:26 PM). The log showed every Guest mute as
// "(no break clip)" and the box skipping by the BUFFERING rule (21
// skips) — it was treating the Guest, a real Chromecast, like a Vizio.
// Cause: hasBreak (this TV has ever reported breakStatus) lives only in
// RAM, so a reboot — here the v1.0.1 flash — wipes it. Until the Guest
// reports an ad break again, the box mutes on ANY buffering, including
// a show loading, then unmutes when the show plays, then mutes again
// on the next buffer. Fix: hasBreak is now persisted in NVS (key
// "hasbrk", a "\n"-joined list of TV names, same pattern as "muteyes").
// A TV that once reported a break stays a known Chromecast across
// reboots, so the box only mutes it on a real breakStatus, never on
// buffering alone. The buffering mute rule itself is unchanged — it
// already keys off hasBreak, so persisting the flag is the whole fix.
// Note: on the first v1.0.2 boot the list is empty, so a Chromecast
// is learned again on its first ad break after the flash.
// v1.0.3 (Dec 6): mute is OFF by default (Tom: the muting feature is
// not worth the trouble — false mutes, unmute timing). The per-TV
// mute toggle stays, but it is opt-in now: a TV mutes only if it is
// in the new NVS "muteyes" list. The old "nomute" list is no longer
// read (it stays in NVS harmlessly); on the first v1.0.3 boot the
// "muteyes" list is empty, so ALL TVs start with mute OFF, including
// the Guest, which was ON. Skipping is untouched — the box still
// skips ads; it just no longer mutes the audio unless a TV is opted in.
// ---------------------------------------------------------------
// Phase 1 rev 4's proven watch engine, plus the setup flow Tom
// approved Nov 30, 2026:
//
//  1. Captive-portal WiFi setup. First boot (or no saved WiFi) the
//     box starts its own access point "SkipBox-Setup". Join it from
//     a phone, pick the home WiFi from a list, type the password.
//     No IDE, no serial, no hardcoded network.
//  2. Credentials persisted. WiFi password + TV picks live in flash
//     (Preferences/NVS) and survive reboots.
//  3. TV picker. The status page lists every Cast receiver found by
//     mDNS with a checkbox per TV. Tick = watch it; untick = don't.
//     New TVs are watched by default. No more editing a list in the
//     sketch. (Practical limit: 4 TVs at once — each held TLS
//     connection costs ~35 KB of RAM; the picker refuses a 5th with
//     a plain error instead of letting the box run out of memory.)
//  4. Reset. "Reset setup" on the status page wipes the saved WiFi
//     + TV picks and reboots back into the portal. Auto-fallback:
//     if the saved WiFi won't connect within ~30 s at boot, the box
//     starts the portal on its own — it can never get locked out.
//  5. Auto-start. After setup completes the box reboots onto home
//     WiFi and starts watching the picked TVs by itself.
//
// Ethernet / W5500: DROPPED by Tom's call Nov 30 ("Don't do module.
// Just keep wifi."). Phase 2 is WiFi-only; there is no Ethernet code
// in this sketch. It can come back as a later phase if wanted.
//
// Kept from Phase 1 rev 4, unchanged in behavior: the skip engine
// (breakStatus for real Chromecasts, buffering heuristic for Vizio;
// first skip 1 s delay, 3 s gaps, 1 s polls, max 5 tries per
// buffering episode), the 60 s summary, the status page (receivers
// + skips + Tries histogram + last-40-events), the VERBOSE flag
// (default off), per-receiver TLS/retry/mDNS logic.
//
// Differences from Phase 1 to know about:
//  - No hardcoded WiFi or TV list anywhere in this sketch.
//  - Receivers come only from mDNS discovery. If mDNS finds nothing,
//    the box watches nothing and the status page says so plainly;
//    it re-scans every 5 minutes, so a TV that appears later is
//    picked up (and watched by default).
//  - Counters are still RAM-only and reset on reboot; times are
//    still "x min ago" (no clock on the box). OTA update from the status
//    page (since v0.8.8) — upload a .bin, the box reboots into it.
//  - No LED — the XIAO/SuperMini boards have no user-controllable
//    LED, so the page is the status indicator.
//
// Board: Seeed XIAO ESP32C3 (also fits the ESP32-C3 SuperMini).
// Core: esp32 3.3.12. Tools -> USB CDC On Boot: Enabled.

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>  // OTA firmware update from the status page (v0.8.8)

// ---------------- setup-mode constants -------------------------
const char* SETUP_AP_SSID = "SkipBox-Setup";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 30000;  // ~30 s, then portal
const int MAX_RECEIVERS = 6;   // discovery slots (not all need watching)
const int MAX_PICKED = 4;      // TVs watched at once (TLS RAM limit)
// ---------------------------------------------------------------

const uint16_t CAST_PORT = 8009;
const char* SENDER_ID   = "sender-0";
const char* RECEIVER_ID = "receiver-0";

const char* NS_CONNECTION = "urn:x-cast:com.google.cast.tp.connection";
const char* NS_HEARTBEAT  = "urn:x-cast:com.google.cast.tp.heartbeat";
const char* NS_RECEIVER   = "urn:x-cast:com.google.cast.receiver";
const char* NS_MEDIA      = "urn:x-cast:com.google.cast.media";

const unsigned long POLL_INTERVAL_MS   = 1000;  // media status poll
const unsigned long PING_INTERVAL_MS   = 5000;  // Cast heartbeat
const unsigned long RECV_REFRESH_MS    = 15000; // re-check running app
const unsigned long MDNS_RESYNC_MS     = 300000; // re-scan for receivers

// Firmware version — must match the header line 1 and the status-page
// <h1>. Stored in NVS ("fwver") so a version change is logged on boot.
const char* FW_VERSION = "v1.0.3";
const unsigned long SUMMARY_MS         = 60000; // skip-counter summary
const unsigned long CONNECT_TIMEOUT_MS = 2500;
const unsigned long READ_TIMEOUT_MS    = 2500;

// Receivers are discovered by mDNS, not configured. Identity is the
// Cast friendly name ("Bedroom TV"); the IP is whatever the TV has
// now and is updated when mDNS reports a move.
struct Receiver {
  String name;        // Cast friendly name from mDNS
  IPAddress ip;
  WiFiClientSecure client;
  bool connected = false;
  bool picked = true;
  String transportId = "";
  unsigned long lastPollMs = 0;
  unsigned long lastPingMs = 0;
  unsigned long lastRecvRefreshMs = 0;
  unsigned long nextRetryMs = 0;
  int failCount = 0;
  String episodeKey = "";
  unsigned long episodeStartMs = 0;
  int episodeSends = 0;
  unsigned long lastSendMs = 0;  // when the last SKIP_AD of this episode was sent
  String lastBreakKey = "";
  String lastState = "";
  unsigned long lastMediaMs = 0; // when the last MEDIA_STATUS arrived (v0.8.7 stale-state timeout)
  int lastSession = -2;
  unsigned long skips = 0;
  unsigned long lastSkipMs = 0;
  double curLevel = -1;    // last volume level from RECEIVER_STATUS (-1 = unknown)
  bool curMuted = false;   // last muted flag from RECEIVER_STATUS
  bool mutedByBox = false; // box muted this TV for the current ad
  double savedLevel = 0;   // volume level to restore when the ad ends
  bool userUnmuted = false; // user unmuted by hand during this ad — don't re-mute
  bool inBreak = false;    // a breakStatus ad break is active (real Chromecast)
  bool hasBreak = false;    // this TV has ever reported breakStatus (real Chromecast)
  String curBreakClip = ""; // breakClipId the TV last reported ("" = none) — logged on mute (v1.0.1)
  unsigned long muteHoldUntilMs = 0; // Vizio: unmute only after this time (bridges ads in a pod)
  unsigned long noAdSinceMs = 0; // when the ad was last seen over (0 = an ad is running)
  bool muteOn = false;      // per-TV mute toggle (v0.8.8) — persisted in NVS "muteyes" list, OFF by default (v1.0.3)
  bool staleApplied = false; // the stale-state reset already ran for this quiet episode — guards the whole reset, not just its log line (v0.8.9)
};

Receiver receivers[MAX_RECEIVERS];
int receiverCount = 0;

int nextRequestId = 1;
unsigned long lastMdnsMs = 0;
unsigned long lastSummaryMs = 0;
bool mdnsStarted = false;
unsigned long triesHist[6] = {0, 0, 0, 0, 0, 0};  // episodes ended after N tries (index = tries)

// Serial chatter switch (rev 4): the PoC-era debug lines (handshake
// steps, payload dumps, per-receiver mDNS list) are behind this flag.
// Default off — the monitor shows only connects, skips, episode ends,
// state changes, IP moves and the 60 s summary. Set true to debug.
const bool VERBOSE = false;

// --- persisted config (Preferences/NVS, namespace "skipbox") ---
Preferences prefs;
String savedSsid = "";   // WiFi the box joins (empty = never set up)
String skippedStr = "";  // "\n"-joined friendly names the user unticked
String muteYesStr = "";  // "\n"-joined friendly names with mute ON (v1.0.3 —
// per-TV mute; a name NOT in the list has mute OFF by default). The old
// NVS key "nomute" is no longer read; it stays in NVS harmlessly.
String hasBrkStr = "";   // "\n"-joined friendly names that have ever
// reported breakStatus (real Chromecasts, v1.0.2). A name in this list
// keeps hasBreak=true across reboots, so the box never again treats a
// known Chromecast like a Vizio (mute on any buffering) after a flash.

// --- mode: setup portal vs watching ---
bool setupMode = false;
WebServer server(80);
DNSServer dnsServer;
int scanCount = 0;  // WiFi networks found by the last portal scan

// --- status page: web server + recent-event log ring buffer ---
const int LOG_LINES = 40;
String logBuf[LOG_LINES];
int logHead = 0;
int logCount = 0;

String uptimeStr(unsigned long ms) {
  unsigned long s = ms / 1000;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", s / 3600, (s / 60) % 60, s % 60);
  return String(buf);
}

// Record one event line for the status page (Serial keeps its own copy).
void weblog(const String& line) {
  logBuf[logHead] = "T+" + uptimeStr(millis()) + " " + line;
  logHead = (logHead + 1) % LOG_LINES;
  if (logCount < LOG_LINES) logCount++;
}

void weblogR(Receiver& r, const String& msg) {
  weblog("[" + r.name + "] " + msg);
}

// Escape &, <, >, " for HTML text and attribute values.
String htmlEsc(const String& s) {
  String out;
  out.reserve(s.length());
  for (int i = 0; i < (int)s.length(); i++) {
    char c = s[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

// ---------- persisted TV picks ----------

// True when the user unticked this friendly name (it stays unticked
// across reboots; anything not in the list is watched by default).
bool isSkipped(const String& name) {
  if (skippedStr.length() == 0) return false;
  String hay = "\n" + skippedStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

// Add or remove one name from the unticked list and save it.
void setSkipped(const String& name, bool skip) {
  String out;
  int start = 0;
  while (start <= (int)skippedStr.length()) {
    int nl = skippedStr.indexOf('\n', start);
    String line = (nl < 0) ? skippedStr.substring(start) : skippedStr.substring(start, nl);
    if (line.length() > 0 && line != name) {
      if (out.length() > 0) out += "\n";
      out += line;
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  if (skip) {
    if (out.length() > 0) out += "\n";
    out += name;
  }
  skippedStr = out;
  prefs.putString("skipped", skippedStr);
}

int pickedCount() {
  int n = 0;
  for (int i = 0; i < receiverCount; i++) if (receivers[i].picked) n++;
  return n;
}

// ---------- persisted per-TV mute (v0.8.8, default OFF since v1.0.3) ----------
// Same "\n"-joined list pattern as the unticked list above: a name in
// muteYesStr has mute ON; anything not in the list has mute OFF.
bool isMuteYes(const String& name) {
  if (muteYesStr.length() == 0) return false;
  String hay = "\n" + muteYesStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

// Add or remove one name from the mute-yes list and save it.
void setMuteYes(const String& name, bool muteYes) {
  String out;
  int start = 0;
  while (start <= (int)muteYesStr.length()) {
    int nl = muteYesStr.indexOf('\n', start);
    String line = (nl < 0) ? muteYesStr.substring(start) : muteYesStr.substring(start, nl);
    if (line.length() > 0 && line != name) {
      if (out.length() > 0) out += "\n";
      out += line;
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  if (muteYes) {
    if (out.length() > 0) out += "\n";
    out += name;
  }
  muteYesStr = out;
  prefs.putString("muteyes", muteYesStr);
}

// ---------- persisted known-Chromecast list (v1.0.2) ----------
// Same "\n"-joined list pattern as muteYesStr: a name in hasBrkStr has
// reported breakStatus before (a real Chromecast). Anything not in the
// list has never reported a break in this box's memory — most likely a
// Vizio, so the buffering heuristic applies to it.
bool isHasBreak(const String& name) {
  if (hasBrkStr.length() == 0) return false;
  String hay = "\n" + hasBrkStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

// Add one name to the known-Chromecast list and save it. Only ever
// adds — a TV that once reported a break is a Chromecast for good
// (a Vizio never reports one). Called the first time a TV's hasBreak
// flips true, so the flag survives the next reboot.
void setHasBreak(const String& name) {
  if (isHasBreak(name)) return;  // already listed — no NVS write
  if (hasBrkStr.length() > 0) hasBrkStr += "\n";
  hasBrkStr += name;
  prefs.putString("hasbrk", hasBrkStr);
}

// ---------- tiny protobuf helpers (mirror CastVolume.java) ----------

// Append one varint to a String used as a byte buffer.
void putVarint(String& out, uint32_t v) {
  while (v > 0x7F) {
    out += (char)((v & 0x7F) | 0x80);
    v >>= 7;
  }
  out += (char)(v & 0x7F);
}

void putStringField(String& out, int field, const String& s) {
  out += (char)((field << 3) | 2);  // length-delimited
  putVarint(out, s.length());
  out += s;
}

void putVarintField(String& out, int field, uint32_t v) {
  out += (char)((field << 3) | 0);  // varint
  putVarint(out, v);
}

// One CastMessage + 4-byte big-endian length prefix.
String encodeMessage(const String& dest, const char* ns, const String& payload) {
  String body;
  putVarintField(body, 1, 0);                 // protocol_version = CASTV2_1_0
  putStringField(body, 2, SENDER_ID);
  putStringField(body, 3, dest);
  putStringField(body, 4, ns);
  putVarintField(body, 5, 0);                 // payload_type = STRING
  putStringField(body, 6, payload);
  String frame;
  uint32_t len = body.length();
  frame += (char)((len >> 24) & 0xFF);
  frame += (char)((len >> 16) & 0xFF);
  frame += (char)((len >> 8) & 0xFF);
  frame += (char)(len & 0xFF);
  frame += body;
  return frame;
}

String connectJson() { return "{\"type\":\"CONNECT\"}"; }
String pingJson()    { return "{\"type\":\"PING\"}"; }
String getStatusJson(int id) {
  return "{\"type\":\"GET_STATUS\",\"requestId\":" + String(id) + "}";
}
String skipAdJson(int id, int mediaSessionId) {
  return "{\"type\":\"SKIP_AD\",\"requestId\":" + String(id)
       + ",\"mediaSessionId\":" + String(mediaSessionId) + "}";
}

// SET_VOLUME messages (receiver namespace). Muting sends muted=true;
// restoring sends the saved level + muted=false, so the TV comes back
// to exactly the volume it had before the ad.
String muteJson(int id) {
  return String(R"({"type":"SET_VOLUME","volume":{"muted":true},"requestId":)") + String(id) + "}";
}
// Unmute: send ONLY the muted flag, mirroring muteJson. Muting never
// changes the volume level (it only sets the flag), so there is no
// level to restore — and sending a level with the flag confused the
// Vizio's older Cast receiver, which left the Bedroom muted even after
// the box logged "volume restored" (v0.8.5 bug, Dec 1).
String unmuteJson(int id) {
  return String(R"({"type":"SET_VOLUME","volume":{"muted":false},"requestId":)") + String(id) + "}";
}
// Extract a JSON boolean after "key": — returns false when absent.
bool extractBool(const String& json, const char* key, bool* out) {
  String pat;
  pat += char(34);
  pat += key;
  pat += char(34);
  int at = json.indexOf(pat);
  if (at < 0) return false;
  int colon = json.indexOf(':', at + pat.length());
  if (colon < 0) return false;
  int i = colon + 1;
  while (i < (int)json.length() && json[i] == ' ') i++;
  if (json.substring(i, i + 4) == "true") { *out = true; return true; }
  if (json.substring(i, i + 5) == "false") { *out = false; return true; }
  return false;
}

// Parse level + muted out of a RECEIVER_STATUS payload into the Receiver.
// Also spots the user unmuting by hand while the box had it muted.
void parseVolume(Receiver& r, const String& payload) {
  double level = 0;
  if (extractNumber(payload, "level", &level)) r.curLevel = level;
  bool muted = false;
  if (extractBool(payload, "muted", &muted)) {
    if (r.mutedByBox && !muted) {
      r.mutedByBox = false;
      r.userUnmuted = true;
      logPrefix(r);
      Serial.println("User unmuted during ad — will not re-mute this ad.");
      weblogR(r, "User unmuted during ad — will not re-mute this ad.");
    }
    r.curMuted = muted;
  }
}

// Mute this TV for an ad: save the current level, send muted=true.
void muteAd(Receiver& r) {
  if (!r.muteOn || r.mutedByBox || r.userUnmuted) return;  // v0.8.8: per-TV mute
  if (r.curLevel < 0) return;  // no volume seen yet — skip muting this ad
  r.savedLevel = r.curLevel;
  if (sendCastTo(r, RECEIVER_ID, NS_RECEIVER, muteJson(nextId()))) {
    r.mutedByBox = true;
    // (v1.0.1) Log the break clip the TV reported, so a false "ad"
    // (the box muting a show) can be traced to the exact clip.
    String clipNote = r.curBreakClip.length() > 0
        ? (" clip " + r.curBreakClip) : " (no break clip)";
    logPrefix(r);
    Serial.print("Ad started — muted (was ");
    Serial.print(r.savedLevel, 2);
    Serial.print(clipNote);
    Serial.println(").");
    weblogR(r, "Ad started — muted (was " + String(r.savedLevel, 2) + clipNote + ").");
  }
}

// Restore the saved volume when the ad ends (or the toggle goes off).
// Returns true only when the unmute actually reached the TV. A failed
// send leaves mutedByBox set, so the next poll retries instead of
// believing the log and leaving the TV muted (v1.0.1 bug, Dec 6 — the
// Guest stayed muted after "volume restored" was logged).
bool unmuteAd(Receiver& r) {
  if (!r.mutedByBox) return true;
  if (!sendCastTo(r, RECEIVER_ID, NS_RECEIVER, unmuteJson(nextId()))) {
    logPrefix(r);
    Serial.println("Unmute send FAILED — will retry.");
    weblogR(r, "Unmute send FAILED — will retry.");
    return false;
  }
  r.mutedByBox = false;
  logPrefix(r);
  Serial.print("Ad ended — volume restored to ");
  Serial.print(r.savedLevel, 2);
  Serial.println(".");
  weblogR(r, "Ad ended — volume restored to " + String(r.savedLevel, 2) + ".");
  return true;
}

const unsigned long MUTE_GRACE_MS = 3000;  // Vizio: hold the mute this
// long after an episode ends, in case the next ad in the pod starts.
const unsigned long UNMUTE_GRACE_MS = 1000;  // Chromecast: hold the
// unmute this long after the break seems over — a single poll with no
// break info is often just the gap between two ads in the same pod,
// not the show coming back (v0.8.4, tuned to 1 s in v0.8.5 — the log
// showed the mid-pod gap is 1 s).

// Mute ALL ads until the regular show is back (Tom, Dec 1). The mute
// window is the whole ad break, not one ad: once an ad starts, stay
// muted through every ad in the pod. Unmute only when the show is back
// — on a real Chromecast that's the moment the break ends; on a Vizio
// (no break info) it's when no new buffering episode has started for
// MUTE_GRACE_MS after the last one.
void updateMute(Receiver& r, bool adNow, unsigned long now) {
  if (adNow) {
    r.muteHoldUntilMs = 0;  // an ad is running — cancel any pending unmute
    r.noAdSinceMs = 0;      // an ad is running — cancel the no-ad timer
    muteAd(r);
    return;
  }
  // No ad right now — start (or keep) the no-ad timer.
  if (r.noAdSinceMs == 0) r.noAdSinceMs = now;
  unsigned long noAdFor = now - r.noAdSinceMs;
  if (!r.mutedByBox) {
    // The user already unmuted (or the box never muted). Only clear
    // the "user opted out" flag once the ad has been over for a while.
    // A single poll with no break info is often just a gap in the TV's
    // status, not the ad ending — clearing it there let the box re-mute
    // right after the user unmuted by hand (v0.8.2 bug, Dec 1).
    r.muteHoldUntilMs = 0;
    if (noAdFor >= MUTE_GRACE_MS) {
      r.userUnmuted = false;
      r.noAdSinceMs = 0;
    }
    return;
  }
  if (r.hasBreak) {
    // Real Chromecast: the break ending means the show is back — but
    // only once the break has been over for a short grace. A single
    // poll with no break info is often just the gap between two ads in
    // the same pod, and unmuting there let the sound pop back on in
    // the middle of the 2nd ad (v0.8.3 bug, Dec 1).
    if (noAdFor >= UNMUTE_GRACE_MS) {
      // (v1.0.1) Only clear the ad state when the unmute really
      // sent — a failed send keeps mutedByBox set and leaves
      // noAdSinceMs alone, so the next poll retries at once.
      if (unmuteAd(r)) {
        r.muteHoldUntilMs = 0;
        r.userUnmuted = false;
        r.noAdSinceMs = 0;
      }
    }
    return;
  }
  // Vizio: hold the mute for a grace period — the next ad in the pod
  // usually starts buffering within a couple of seconds.
  if (r.muteHoldUntilMs == 0) r.muteHoldUntilMs = now + MUTE_GRACE_MS;
  if (now >= r.muteHoldUntilMs) {
    if (unmuteAd(r)) {
      r.muteHoldUntilMs = 0;
      r.userUnmuted = false;
      r.noAdSinceMs = 0;
    }
    // (v1.0.1) A failed unmute leaves muteHoldUntilMs set (its
    // deadline already passed), so the next poll retries at once.
  }
}

int nextId() {
  int id = nextRequestId++;
  if (nextRequestId > 1000000) nextRequestId = 1;
  return id;
}

// ---------- minimal protobuf decode (payload + namespace only) ----------

// Read one varint from buf at *pos. Returns false on overrun.
bool readVarint(const uint8_t* buf, int len, int* pos, uint32_t* v) {
  uint32_t result = 0;
  int shift = 0;
  while (*pos < len) {
    uint8_t b = buf[(*pos)++];
    result |= (uint32_t)(b & 0x7F) << shift;
    if ((b & 0x80) == 0) { *v = result; return true; }
    shift += 7;
    if (shift > 28) return false;
  }
  return false;
}

// ---------- tiny JSON extraction (same style as CastMedia.java) ----------

String extractString(const String& json, const char* key) {
  String pat = String("\"") + key + "\"";
  int at = json.indexOf(pat);
  if (at < 0) return "";
  int colon = json.indexOf(':', at + pat.length());
  if (colon < 0) return "";
  int q1 = json.indexOf('"', colon);
  if (q1 < 0) return "";
  int q2 = json.indexOf('"', q1 + 1);
  if (q2 < 0) return "";
  return json.substring(q1 + 1, q2);
}

// Extract a JSON number after "key": — returns false when absent.
bool extractNumber(const String& json, const char* key, double* out) {
  String pat = String("\"") + key + "\"";
  int at = json.indexOf(pat);
  if (at < 0) return false;
  int colon = json.indexOf(':', at + pat.length());
  if (colon < 0) return false;
  int i = colon + 1;
  while (i < (int)json.length() && (json[i] == ' ' || json[i] == '\t')) i++;
  int j = i;
  if (j < (int)json.length() && (json[j] == '-' || json[j] == '+')) j++;
  while (j < (int)json.length()
         && (isdigit(json[j]) || json[j] == '.' || json[j] == 'e'
             || json[j] == 'E' || json[j] == '-' || json[j] == '+')) j++;
  if (j == i) return false;
  *out = json.substring(i, j).toDouble();
  return true;
}

// First transportId inside a RECEIVER_STATUS payload ("").
String parseTransportId(const String& json) {
  return extractString(json, "transportId");
}

// ---------- per-receiver Cast client ----------

void logPrefix(Receiver& r) {
  Serial.print("[");
  Serial.print(r.name);
  Serial.print("] ");
}

bool sendCastTo(Receiver& r, const String& dest, const char* ns, const String& payload) {
  // v2 fix, kept: guard on the live socket, NOT on r.connected — the
  // handshake sends happen while connected is still false.
  if (!r.client.connected()) return false;
  String frame = encodeMessage(dest, ns, payload);
  size_t n = r.client.write((const uint8_t*)frame.c_str(), frame.length());
  return n == frame.length();
}

// Read exactly n bytes before deadlineMs. False on timeout/disconnect.
bool readExactFrom(Receiver& r, uint8_t* buf, int n, unsigned long deadlineMs) {
  int got = 0;
  while (got < n) {
    if (millis() > deadlineMs || !r.client.connected()) return false;
    int avail = r.client.available();
    if (avail <= 0) { delay(5); continue; }
    int rd = r.client.read(buf + got, n - got);
    if (rd > 0) got += rd;
  }
  return got == n;
}

// Read one length-prefixed frame; returns payload + namespace.
// Empty payload means: no message (timeout / disconnect / bad frame).
bool readMessageFrom(Receiver& r, String& nsOut, String& payloadOut) {
  uint8_t hdr[4];
  if (!readExactFrom(r, hdr, 4, millis() + READ_TIMEOUT_MS)) return false;
  uint32_t len = ((uint32_t)hdr[0] << 24) | ((uint32_t)hdr[1] << 16)
               | ((uint32_t)hdr[2] << 8) | hdr[3];
  if (len == 0 || len > 1024 * 1024) return false;
  uint8_t* body = (uint8_t*)malloc(len);
  if (!body) return false;
  bool ok = readExactFrom(r, body, len, millis() + READ_TIMEOUT_MS);
  nsOut = "";
  payloadOut = "";
  if (ok) {
    int pos = 0;
    while (pos < (int)len) {
      uint32_t tag;
      if (!readVarint(body, len, &pos, &tag)) break;
      int field = tag >> 3, wire = tag & 0x07;
      if (wire == 0) {
        uint32_t v;
        if (!readVarint(body, len, &pos, &v)) break;
      } else if (wire == 2) {
        uint32_t n;
        if (!readVarint(body, len, &pos, &n)) break;
        if (pos + (int)n > (int)len) break;
        String s;
        s.reserve(n);
        for (uint32_t i = 0; i < n; i++) s += (char)body[pos + i];
        if (field == 4) nsOut = s;
        if (field == 6) payloadOut = s;
        pos += n;
      } else break;
    }
  }
  free(body);
  return ok && payloadOut.length() > 0;
}

void dropReceiver(Receiver& r, const char* why) {
  logPrefix(r);
  Serial.print(why);
  Serial.println(" — reconnecting.");
  weblogR(r, String(why) + " — reconnecting.");
  r.connected = false;
  r.transportId = "";
  r.client.stop();
  r.nextRetryMs = millis() + 5000;
}

bool castConnect(Receiver& r) {
  r.client.stop();
  r.connected = false;
  r.transportId = "";
  r.client.setInsecure();  // trust-all, local TV only (same as the app)
  if (VERBOSE) {
    logPrefix(r);
    Serial.print("TLS to ");
    Serial.print(r.ip);
    Serial.println(":8009 ...");
  }
  if (!r.client.connect(r.ip, CAST_PORT)) {
    logPrefix(r);
    Serial.println("TLS connect FAILED");
    weblogR(r, "TLS connect FAILED");
    return false;
  }
  r.client.setTimeout(READ_TIMEOUT_MS);
  if (VERBOSE) {
    logPrefix(r);
    Serial.println("TLS OK — sending CONNECT + GET_STATUS ...");
  }
  bool okC = sendCastTo(r, RECEIVER_ID, NS_CONNECTION, connectJson());
  bool okG = sendCastTo(r, RECEIVER_ID, NS_RECEIVER, getStatusJson(nextId()));
  if (VERBOSE) {
    logPrefix(r);
    Serial.print("CONNECT sent=");
    Serial.print(okC ? "yes" : "NO");
    Serial.print(" GET_STATUS sent=");
    Serial.println(okG ? "yes" : "NO");
  }
  String ns, payload;
  unsigned long deadline = millis() + 5000;
  while (millis() < deadline) {
    if (!readMessageFrom(r, ns, payload)) break;
    if (VERBOSE) {
      logPrefix(r);
      Serial.print("got ns=");
      Serial.print(ns);
      Serial.print(" payload=");
      Serial.println(payload.substring(0, 120));
    }
    if (ns == NS_RECEIVER && payload.indexOf("RECEIVER_STATUS") >= 0) {
      r.connected = true;
      r.failCount = 0;
      logPrefix(r);
      Serial.println("Cast connected.");
      weblogR(r, "Cast connected.");
      r.transportId = parseTransportId(payload);
      parseVolume(r, payload);
      // The box dropped this TV while it was muted for an ad — restore it now.
      if (r.mutedByBox) {
        if (r.curMuted) {
          // (v1.0.1) Only clear the flag when the unmute really
          // sent — a failed send keeps mutedByBox set so the next
          // poll retries instead of leaving the TV muted.
          if (sendCastTo(r, RECEIVER_ID, NS_RECEIVER, unmuteJson(nextId()))) {
            r.mutedByBox = false;
            weblogR(r, "Reconnected — restored volume left muted by the drop.");
          } else {
            weblogR(r, "Reconnected — unmute send FAILED, will retry.");
          }
        } else {
          r.mutedByBox = false;  // TV already unmuted itself
        }
      }
      if (VERBOSE) {
        if (r.transportId.length() > 0) {
          logPrefix(r);
          Serial.print("App running, transportId=");
          Serial.println(r.transportId);
        } else {
          logPrefix(r);
          Serial.println("TV idle — no app running.");
        }
      }
      r.lastRecvRefreshMs = millis();
      return true;
    }
  }
  logPrefix(r);
  Serial.println("No RECEIVER_STATUS back — closing.");
  weblogR(r, "No RECEIVER_STATUS back — closing.");
  r.client.stop();
  return false;
}

// Refresh the running app (RECEIVER_STATUS). Keeps transportId fresh
// when YouTube starts/stops. Returns false when the link is dead.
bool refreshReceiverStatus(Receiver& r) {
  sendCastTo(r, RECEIVER_ID, NS_RECEIVER, getStatusJson(nextId()));
  String ns, payload;
  unsigned long deadline = millis() + 3000;
  while (millis() < deadline) {
    if (!readMessageFrom(r, ns, payload)) return false;
    if (ns == NS_RECEIVER && payload.indexOf("RECEIVER_STATUS") >= 0) {
      String t = parseTransportId(payload);
      parseVolume(r, payload);
      if (t != r.transportId) {
        r.transportId = t;
        r.episodeKey = "";
        r.episodeSends = 0;
        r.lastBreakKey = "";
        if (t.length() > 0) {
          logPrefix(r);
          Serial.print("App changed, transportId=");
          Serial.println(t);
          weblogR(r, "App changed, transportId=" + t);
        } else {
          logPrefix(r);
          Serial.println("App ended — TV idle.");
          weblogR(r, "App ended — TV idle.");
          // (v0.8.7) The app is gone, so the displayed state must go
          // back to idle right away — don't leave a stale BUFFERING
          // on the page, and don't let it reappear if the app
          // restarts without a new MEDIA_STATUS yet.
          r.lastState = "idle";
          r.episodeKey = "";
          r.episodeSends = 0;
        }
        // The old app (and its ad) is gone — unmute. Without this the
        // box only unmuted when it saw the ad end, and if the app
        // closed first the TV stayed muted (v0.8.1 bug, Dec 1).
        updateMute(r, false, millis());
      }
      r.lastRecvRefreshMs = millis();
      return true;
    }
  }
  return false;
}

// One media poll: GET_STATUS on the media namespace, decide, maybe skip.
void pollMedia(Receiver& r) {
  if (r.transportId.length() == 0) return;
  // (Re)connect to the app's transport before asking it anything.
  sendCastTo(r, r.transportId, NS_CONNECTION, connectJson());
  sendCastTo(r, r.transportId, NS_MEDIA, getStatusJson(nextId()));
  String ns, payload;
  unsigned long deadline = millis() + 3000;
  while (millis() < deadline) {
    if (!readMessageFrom(r, ns, payload)) return;  // link died; loop reconnects
    if (ns != NS_MEDIA || payload.indexOf("MEDIA_STATUS") < 0) continue;

    r.lastMediaMs = millis();  // a MEDIA_STATUS arrived — the session is alive (v0.8.7)
    r.staleApplied = false;  // fresh MEDIA_STATUS — a later stale reset may run again (v0.8.9: cleared ONLY on fresh media)
    String state = extractString(payload, "playerState");
    double msd = 0;
    bool hasSession = extractNumber(payload, "mediaSessionId", &msd);
    int mediaSessionId = hasSession ? (int)msd : -1;

    // State lines only on change (1 s polls would drown the monitor
    // otherwise); skips and connects are always logged.
    if (state != r.lastState || mediaSessionId != r.lastSession) {
      r.lastState = state;
      r.lastSession = mediaSessionId;
      logPrefix(r);
      Serial.print("state=");
      Serial.print(state);
      Serial.print(" session=");
      Serial.println(mediaSessionId);
    }

    if (!hasSession || mediaSessionId < 0) { updateMute(r, false, millis()); return; }

    // --- Strategy A: breakStatus (real Chromecasts report this) ---
    int bsAt = payload.indexOf("\"breakStatus\"");
    if (bsAt >= 0) {
      String clip = extractString(payload.substring(bsAt), "breakClipId");
      double whenSk = 0, curT = 0;
      bool hasWhen = extractNumber(payload.substring(bsAt), "whenSkippable", &whenSk);
      bool hasCur = extractNumber(payload.substring(bsAt), "currentBreakClipTime", &curT);
      if (clip.length() > 0 && hasWhen && hasCur) {
        String key = String(mediaSessionId) + "|" + clip;
        if (curT >= whenSk && key != r.lastBreakKey) {
          r.lastBreakKey = key;
          sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
          r.skips++;
          r.lastSkipMs = millis();
          logPrefix(r);
          Serial.print("breakStatus skippable (clip ");
          Serial.print(clip);
          Serial.print(") — sent SKIP_AD, total ");
          Serial.println(r.skips);
          weblogR(r, "breakStatus skippable — sent SKIP_AD, total " + String(r.skips));
        }
      }
    }

    // A breakStatus clip means a real Chromecast ad break is running.
    // (Re-scanned here so the mute logic never disturbs the skip logic.)
    {
      String pat;
      pat += char(34);
      pat += "breakStatus";
      pat += char(34);
      int at = payload.indexOf(pat);
      r.inBreak = false;
      r.curBreakClip = "";
      if (at >= 0) {
        String clipNow = extractString(payload.substring(at), "breakClipId");
        r.curBreakClip = clipNow;  // (v1.0.1) remember the clip — muteAd logs it
        r.inBreak = clipNow.length() > 0;
        if (r.inBreak && !r.hasBreak) {
          r.hasBreak = true;
          setHasBreak(r.name);  // v1.0.2: remember this Chromecast across reboots
        }
      }
    }

    // --- Strategy B: buffering heuristic (Vizio built-in) ---
    // v3/v4 timings: #1 delayed 1 s, then 3 s gaps. Rev 2: max 5 tries
    // (#1 ~1 s, #2 ~4 s, #3 ~7 s, #4 ~10 s, #5 ~13 s); when an episode
    // ends, log how many tries it took, so the timing can be tuned.
    unsigned long now = millis();
    if (state != "BUFFERING") {
      if (r.episodeKey.length() > 0) {
        if (r.episodeSends > 0) {
          unsigned long sinceSend = (now - r.lastSendMs) / 1000;
          triesHist[r.episodeSends]++;
          logPrefix(r);
          Serial.print("Episode ended after ");
          Serial.print(r.episodeSends);
          Serial.print(r.episodeSends == 1 ? " try, " : " tries, ");
          Serial.print(sinceSend);
          Serial.print("s after last send, now ");
          Serial.println(state);
          weblogR(r, "Episode ended after " + String(r.episodeSends) + (r.episodeSends == 1 ? " try, " : " tries, ") + String(sinceSend) + "s after last send, now " + state);
        } else {
          triesHist[0]++;
        }
      }
      r.episodeKey = "";
      r.episodeSends = 0;
      updateMute(r, r.inBreak, now);
      return;
    }
    String key = String(mediaSessionId);
    if (key != r.episodeKey) {
      r.episodeKey = key;
      r.episodeStartMs = now;
      r.episodeSends = 0;
      logPrefix(r);
      Serial.println("BUFFERING — first SKIP_AD in 1 s");
    } else if (r.episodeSends == 0 && now - r.episodeStartMs >= 1000) {
      r.episodeSends = 1;
      sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
      r.skips++;
      r.lastSkipMs = now;
      r.lastSendMs = now;
      logPrefix(r);
      Serial.print("BUFFERING — sent SKIP_AD (#1, total ");
      Serial.print(r.skips);
      Serial.println(")");
      weblogR(r, "BUFFERING — sent SKIP_AD (#1, total " + String(r.skips) + ")");
    } else if (r.episodeSends == 1 && now - r.episodeStartMs >= 4000) {
      r.episodeSends = 2;
      sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
      r.skips++;
      r.lastSkipMs = now;
      r.lastSendMs = now;
      logPrefix(r);
      Serial.print("still BUFFERING ~4s — sent SKIP_AD (#2, total ");
      Serial.print(r.skips);
      Serial.println(")");
      weblogR(r, "still BUFFERING ~4s — sent SKIP_AD (#2, total " + String(r.skips) + ")");
    } else if (r.episodeSends == 2 && now - r.episodeStartMs >= 7000) {
      r.episodeSends = 3;
      sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
      r.skips++;
      r.lastSkipMs = now;
      r.lastSendMs = now;
      logPrefix(r);
      Serial.print("still BUFFERING ~7s — sent SKIP_AD (#3, total ");
      Serial.print(r.skips);
      Serial.println(")");
      weblogR(r, "still BUFFERING ~7s — sent SKIP_AD (#3, total " + String(r.skips) + ")");
    } else if (r.episodeSends == 3 && now - r.episodeStartMs >= 10000) {
      r.episodeSends = 4;
      sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
      r.skips++;
      r.lastSkipMs = now;
      r.lastSendMs = now;
      logPrefix(r);
      Serial.print("still BUFFERING ~10s — sent SKIP_AD (#4, total ");
      Serial.print(r.skips);
      Serial.println(")");
      weblogR(r, "still BUFFERING ~10s — sent SKIP_AD (#4, total " + String(r.skips) + ")");
    } else if (r.episodeSends == 4 && now - r.episodeStartMs >= 13000) {
      r.episodeSends = 5;
      sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
      r.skips++;
      r.lastSkipMs = now;
      r.lastSendMs = now;
      logPrefix(r);
      Serial.print("still BUFFERING ~13s — sent SKIP_AD (#5, total ");
      Serial.print(r.skips);
      Serial.println(")");
      weblogR(r, "still BUFFERING ~13s — sent SKIP_AD (#5, total " + String(r.skips) + ")");
    }
    // Buffering is an ad on a Vizio (no break info). On a real Chromecast
    // the break is authoritative: buffering with no break is the show
    // loading after the ad, so unmute at once instead of waiting for it
    // to finish loading (that wait was ~5 s of silence after the show
    // resumed).
    updateMute(r, r.inBreak || !r.hasBreak, now);
    return;
  }
  // No MEDIA_STATUS arrived before the deadline — the app closed or the
  // session ended, so the ad is over. Unmute (same stuck-muted bug: if
  // the box only unmutes when it sees the ad end, and the session ends
  // first, the TV stays muted).
  updateMute(r, false, millis());
}

// ---------- mDNS discovery (watch mode) ----------
// Re-scans _googlecast._tcp. A receiver seen for the first time gets
// a slot and is watched by default (unless the user unticked that
// name before). Known receivers get their IP updated on a move. There
// is no configured list any more — if mDNS finds nothing, the box
// watches nothing and says so on the status page.
void mdnsRescan() {
  if (!mdnsStarted) return;
  Serial.println("[SkipBox] mDNS re-scan ...");
  int n = MDNS.queryService("googlecast", "tcp");
  Serial.print("[SkipBox] mDNS: found ");
  Serial.print(n);
  Serial.println(" Cast receiver(s).");
  for (int i = 0; i < n; i++) {
    IPAddress ip = MDNS.address(i);
    String fn = MDNS.hasTxt(i, "fn") ? MDNS.txt(i, "fn") : "";
    String disp = fn.length() ? fn : MDNS.hostname(i);
    if (disp.length() == 0) disp = ip.toString();
    if (VERBOSE) {
      Serial.print("[SkipBox] mDNS: ");
      Serial.print(disp);
      Serial.print(" at ");
      Serial.println(ip);
    }
    int slot = -1;
    for (int j = 0; j < receiverCount; j++) {
      if (receivers[j].name == disp || receivers[j].ip == ip) { slot = j; break; }
    }
    if (slot >= 0) {
      Receiver& r = receivers[slot];
      if (fn.length() > 0 && r.name != fn) r.name = fn;  // TV renamed
      if (ip != r.ip) {
        logPrefix(r);
        Serial.print("IP moved ");
        Serial.print(r.ip);
        Serial.print(" -> ");
        Serial.println(ip);
        weblogR(r, "IP moved " + r.ip.toString() + " -> " + ip.toString());
        r.ip = ip;
        if (r.connected) dropReceiver(r, "IP changed");
        r.nextRetryMs = millis();
      }
      continue;
    }
    if (receiverCount >= MAX_RECEIVERS) {
      Serial.print("[SkipBox] mDNS: receiver list full, ignoring: ");
      Serial.println(disp);
      continue;
    }
    Receiver& r = receivers[receiverCount++];
    r.name = disp;
    r.ip = ip;
    r.picked = !isSkipped(disp);
    r.muteOn = isMuteYes(disp);  // v0.8.8: per-TV mute, OFF by default (v1.0.3)
    r.hasBreak = isHasBreak(disp);  // v1.0.2: a known Chromecast stays one across reboots
    Serial.print("[SkipBox] Found receiver: ");
    Serial.print(disp);
    Serial.print(" at ");
    Serial.print(ip);
    Serial.println(r.picked ? " (watching)" : " (not watched — unticked before)");
    weblog("Found receiver: " + disp + (r.picked ? " (watching)" : " (not watched)"));
  }
}

// ---------- status page (watch mode) ----------

String agoStr(unsigned long ms) {
  if (ms == 0) return "—";
  unsigned long mins = (millis() - ms) / 60000;
  if (mins == 0) return "just now";
  if (mins == 1) return "1 min ago";
  if (mins < 60) return String(mins) + " min ago";
  return String(mins / 60) + "h " + String(mins % 60) + "m ago";
}

void handleRoot() {
  String html = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta http-equiv="refresh" content="10"><title>SkipBox</title><style>body{font-family:sans-serif;margin:16px}table{border-collapse:collapse}td,th{border:1px solid #ccc;padding:6px 10px;text-align:left}pre{background:#f4f4f4;padding:10px;overflow:auto;font-size:13px}</style></head><body><h1>SkipBox v1.0.3</h1>)HTML";
  html += "<p>WiFi: " + htmlEsc(savedSsid) + " | Uptime " + uptimeStr(millis()) + " | Free heap " + String(ESP.getFreeHeap()) + " bytes | Box IP " + WiFi.localIP().toString() + "</p>";
  html += "<h2>Receivers</h2>";
  if (receiverCount == 0) {
    html += "<p>No Cast receivers found yet — make sure a TV is on and on the same WiFi. The box re-scans every 5 minutes.</p>";
  } else {
    html += "<table><tr><th>Watch</th><th>TV</th><th>IP</th><th>Status</th><th>State</th><th>Skips</th><th>Last skip</th><th>Mute</th><th>Skip</th></tr>";
    for (int i = 0; i < receiverCount; i++) {
      Receiver& r = receivers[i];
      html += "<tr><td><form method=\"POST\" action=\"/pick\" style=\"margin:0\"><input type=\"hidden\" name=\"name\" value=\"" + htmlEsc(r.name) + "\"><input type=\"checkbox\" name=\"on\" value=\"1\"";
      if (r.picked) html += " checked";
      html += " onchange=\"this.form.submit()\"></form></td>";
      html += "<td>" + htmlEsc(r.name) + "</td><td>." + String(r.ip[3]) + "</td><td>";  // v0.8.10: last octet only — all TVs are 192.168.1.x and the name column identifies them; the full box IP is in the status line above
      if (!r.picked) html += "not watched";
      else html += r.connected ? "connected" : "offline";
      html += "</td><td>";
      String st = "—";
      if (r.picked) {
        if (r.connected && r.transportId.length() > 0 && r.lastState.length() > 0) st = r.lastState;
        else if (r.connected && r.transportId.length() == 0) st = "idle";
      }
      html += st + "</td><td>" + String(r.skips) + "</td><td>" + agoStr(r.lastSkipMs) + "</td>";
      // v0.8.8: per-TV mute checkbox (instant-save, like the Watch box).
      html += "<td><form method=\"POST\" action=\"/mutetv\" style=\"margin:0\"><input type=\"hidden\" name=\"name\" value=\"" + htmlEsc(r.name) + "\"><input type=\"checkbox\" name=\"on\" value=\"1\"";
      if (r.muteOn) html += " checked";
      html += " onchange=\"this.form.submit()\"></form></td>";
      // v0.8.8: Skip Now button — sends one SKIP_AD to this TV right away.
      html += "<td><form method=\"POST\" action=\"/skipnow\" style=\"margin:0\"><input type=\"hidden\" name=\"name\" value=\"" + htmlEsc(r.name) + "\"><input type=\"submit\" value=\"Skip now\"></form></td></tr>";
    }
    html += "</table>";
    html += "<p>Tick a box to watch that TV — it saves right away. New TVs are watched by default. Up to " + String(MAX_PICKED) + " TVs at once (memory).</p>";
    html += "<p>Tick Mute on a TV to mute it while an ad is playing — the volume comes back when the regular show is back. Each TV remembers its own setting.</p>";
  }
  html += "<p><a href=\"/update\">Update firmware (OTA)</a> — upload a new SkipBox .bin to update the box over WiFi, no USB needed.</p>";
  html += "<h2>Tries</h2><p>Episodes ended after N tries: ";
  for (int t = 0; t <= 5; t++) {
    html += String(t) + ":" + String(triesHist[t]) + " ";
  }
  html += "</p>";
  html += "<h2>Recent events</h2><pre>";
  for (int i = 0; i < logCount; i++) {
    int idx = logHead - 1 - i;
    while (idx < 0) idx += LOG_LINES;
    html += logBuf[idx];
    html += "\n";
  }
  html += "</pre>";
  html += "<p><a href=\"/reset\">Reset setup</a> — wipes the saved WiFi password and TV choices and reboots into setup.</p>";
  html += "<p>Counters reset on reboot. Refreshes every 10 s.</p></body></html>";
  server.send(200, "text/html", html);
}

// One picker tick/untick. Each checkbox submits its own form the
// moment it changes, so the 10 s page refresh can never lose a pick.
void handlePick() {
  String name = server.arg("name");
  bool on = server.hasArg("on");
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    if (on && !r.picked && pickedCount() >= MAX_PICKED) {
      // Fail fast, plainly: picking a 5th TV would run the box out
      // of memory (each held TLS connection is ~35 KB).
      String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox</title></head><body><h1>Too many TVs picked</h1><p>This box can watch up to " + String(MAX_PICKED) + " TVs at once — each TV holds an encrypted connection of about 35 KB and there is not enough memory for a 5th. Untick one first, then tick this one.</p><p><a href=\"/\">Back to SkipBox</a></p></body></html>";
      server.send(400, "text/html", html);
      return;
    }
    r.picked = on;
    setSkipped(name, !on);
    if (!on) {
      // Stop watching it right now: drop the connection and forget
      // any half-finished episode, so a later re-pick starts clean.
      r.connected = false;
      r.transportId = "";
      r.episodeKey = "";
      r.episodeSends = 0;
      r.lastBreakKey = "";
      if (r.mutedByBox) {
        r.mutedByBox = false;
        sendCastTo(r, RECEIVER_ID, NS_RECEIVER, unmuteJson(nextId()));
      }
      r.client.stop();
    }
    logPrefix(r);
    Serial.println(on ? "Picked for watching." : "Unticked — no longer watched.");
    weblogR(r, on ? "Picked for watching." : "Unticked — no longer watched.");
    break;
  }
  server.sendHeader("Location", "/", true);
  server.send(303, "text/plain", "");
}

// POST /mutetv — flip one TV's mute-during-ads toggle (instant-save,
// like the picker). Turning it off unmutes that TV if the box muted it
// for an ad. Each TV's setting is persisted in NVS ("muteyes" list).
void handleMuteTv() {
  String name = server.arg("name");
  bool on = server.hasArg("on");
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    r.muteOn = on;
    setMuteYes(name, on);
    if (!on) {
      if (r.mutedByBox) {
        r.mutedByBox = false;
        sendCastTo(r, RECEIVER_ID, NS_RECEIVER, unmuteJson(nextId()));
        weblogR(r, "Mute turned off — volume restored.");
      }
      r.userUnmuted = false;
    }
    Serial.print("[");
    Serial.print(r.name);
    Serial.print("] Mute during ads ");
    Serial.println(on ? "ON." : "OFF.");
    weblogR(r, on ? "Mute during ads ON." : "Mute during ads OFF.");
    break;
  }
  server.sendHeader("Location", "/", true);
  server.send(303, "text/plain", "");
}

// POST /skipnow — send one SKIP_AD to this TV's current session right
// away. If the TV is idle (no app/session) it does nothing at all:
// no send, no crash, one log line at most. If a show (not an ad) is
// playing, the TV ignores the SKIP_AD — harmless.
void handleSkipNow() {
  String name = server.arg("name");
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    if (!r.connected || r.transportId.length() == 0 || r.lastSession < 0) {
      logPrefix(r);
      Serial.println("Skip Now: TV idle — nothing to skip.");
      weblogR(r, "Skip Now: TV idle — nothing to skip.");
      break;
    }
    if (sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), r.lastSession))) {
      r.skips++;
      r.lastSkipMs = millis();
      logPrefix(r);
      Serial.print("Skip Now — sent SKIP_AD, total ");
      Serial.println(r.skips);
      weblogR(r, "Skip Now — sent SKIP_AD, total " + String(r.skips));
    } else {
      logPrefix(r);
      Serial.println("Skip Now: send failed — TV link down.");
      weblogR(r, "Skip Now: send failed — TV link down.");
    }
    break;
  }
  server.sendHeader("Location", "/", true);
  server.send(303, "text/plain", "");
}

// ---------- OTA firmware update (v0.8.8) ----------
// Upload a new SkipBox .bin from the status page; the box writes it to
// the spare app slot and reboots into it. The stock partition table
// already has two app slots (app0/app1) + otadata, so no partition
// change is needed. WiFi, TV picks and mute settings live in NVS, so
// they survive the update. A bad file (wrong magic byte, too big) is
// rejected and the box keeps running the old version — it never
// reboots on a failed update.

// GET /update — the upload form. No auto-refresh here: a refresh
// mid-upload would kill it.
void handleUpdatePage() {
  String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox — Update firmware</title><style>body{font-family:sans-serif;margin:16px}</style><script>function upStart(){var b=document.getElementById('upbtn');b.disabled=true;b.value='Uploading...';document.getElementById('upmsg').textContent='Uploading... please wait — do not close this page. The box reboots when it is done.';return true;}</script></head><body><h1>Update firmware (OTA)</h1><p>Upload a new SkipBox firmware file (.bin) — the one Arduino IDE exports with Sketch &gt; Export Compiled Binary. The box writes it to its spare app slot and reboots into it. Your WiFi, TV picks and mute settings are kept.</p><p>Only upload a SkipBox .bin built for this box. A wrong file is rejected and the box keeps running the current version.</p><form method=\"POST\" action=\"/update\" enctype=\"multipart/form-data\" onsubmit=\"return upStart()\"><p><input type=\"file\" name=\"firmware\" accept=\".bin\" required></p><p><input id=\"upbtn\" type=\"submit\" value=\"Upload &amp; update\"></p></form><p id=\"upmsg\"></p><p><a href=\"/\">Cancel — back to SkipBox</a></p></body></html>";
  server.send(200, "text/html", html);
}

// The upload stream itself. Called repeatedly while the file arrives;
// a failure here sets the Update error, which the reply handler
// reports instead of rebooting.
void handleUpdateUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    Serial.print("[SkipBox] OTA update started: ");
    Serial.println(upload.filename);
    weblog("OTA update started: " + upload.filename);
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Serial.print("[SkipBox] OTA begin FAILED: ");
      Update.printError(Serial);
      weblog("OTA begin FAILED — update rejected.");
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      Serial.print("[SkipBox] OTA write FAILED: ");
      Update.printError(Serial);
      weblog("OTA write FAILED — update rejected.");
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (Update.end(true)) {
      Serial.print("[SkipBox] OTA update written OK (");
      Serial.print(upload.totalSize);
      Serial.println(" bytes) — rebooting into it.");
      weblog("OTA update written OK (" + String(upload.totalSize) + " bytes) — rebooting.");
    } else {
      Serial.print("[SkipBox] OTA end FAILED: ");
      Update.printError(Serial);
      weblog("OTA update FAILED — still running the old version.");
    }
  }
}

// POST /update reply — sent after the upload finishes. Only reboots
// on success; a failed update gets a plain error and the box keeps
// running the old version.
void handleUpdateReply() {
  if (Update.hasError()) {
    String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox — Update failed</title></head><body><h1>Update failed</h1><p>The firmware file was rejected (error " + String(Update.getError()) + "). The box is still running the old version — nothing changed. Check that the file is a SkipBox .bin for this box and try again.</p><p><a href=\"/update\">Try again</a> — <a href=\"/\">Back to SkipBox</a></p></body></html>";
    server.send(500, "text/html", html);
    return;
  }
  server.send(200, "text/html", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox — Update OK</title></head><body><h1>Update OK</h1><p>New firmware written. Rebooting into it…</p><p>Open <a href='http://skipbox.local'>http://skipbox.local</a> in about 30 seconds.</p></body></html>");
  delay(1500);
  ESP.restart();
}

// GET /reset — confirm page. The wipe itself is a POST, so a stray
// link or refresh can never reset the box by accident.
void handleResetPage() {
  String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox — Reset setup</title></head><body><h1>Reset setup?</h1><p>This wipes the saved WiFi password and TV choices and reboots the box into setup mode (the SkipBox-Setup hotspot). You will have to pick your WiFi again.</p><form method=\"POST\" action=\"/reset\"><input type=\"submit\" value=\"Yes, reset setup\"></form><p><a href=\"/\">Cancel — back to SkipBox</a></p></body></html>";
  server.send(200, "text/html", html);
}

void handleResetDo() {
  prefs.clear();  // wipes ssid, pass, skipped — the whole namespace
  server.send(200, "text/html", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox</title></head><body><h1>Reset</h1><p>Setup wiped. Rebooting into the SkipBox-Setup hotspot…</p></body></html>");
  delay(1500);
  ESP.restart();
}

// ---------- setup portal ----------

// GET / — the setup page: nearby WiFi networks as radio buttons,
// one password field. The phone's captive-portal sheet opens this
// on its own when the hotspot is joined.
void handleSetup() {
  String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox setup</title><style>body{font-family:sans-serif;margin:16px}</style></head><body><h1>SkipBox setup</h1><p>Pick your home WiFi network. The box saves it and reboots onto it.</p><form method=\"POST\" action=\"/save\">";
  if (scanCount <= 0) {
    html += "<p>No networks found. <a href=\"/rescan\">Rescan</a></p>";
  } else {
    for (int i = 0; i < scanCount; i++) {
      String ssid = WiFi.SSID(i);
      bool locked = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
      html += "<label><input type=\"radio\" name=\"ssid\" value=\"" + htmlEsc(ssid) + "\"" + (i == 0 ? " checked" : "") + "> " + htmlEsc(ssid) + " (" + String(WiFi.RSSI(i)) + " dBm" + (locked ? ", locked" : ", open") + ")</label><br>";
    }
  }
  html += "<p>Password: <input type=\"password\" name=\"pass\" size=\"24\"></p>";
  html += "<p><input type=\"submit\" value=\"Save &amp; connect\"></p></form>";
  html += "<p><a href=\"/rescan\">Rescan networks</a></p>";
  html += "<p>After saving, the box reboots onto your WiFi and starts watching your TVs by itself. Then open http://skipbox.local to see it working and pick which TVs to watch.</p></body></html>";
  server.send(200, "text/html", html);
}

void handleRescan() {
  scanCount = WiFi.scanNetworks(false);
  server.sendHeader("Location", "/", true);
  server.send(303, "text/plain", "");
}

// POST /save — store the WiFi credentials and reboot onto home WiFi.
void handleSave() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  if (ssid.length() == 0) {
    server.send(400, "text/html", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox setup</title></head><body><h1>No network picked</h1><p>Go back and pick your WiFi network.</p><p><a href=\"/\">Back to setup</a></p></body></html>");
    return;
  }
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  Serial.print("[SkipBox] Saved WiFi '");
  Serial.print(ssid);
  Serial.println("' — rebooting onto it.");
  server.send(200, "text/html", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox setup</title></head><body><h1>Saved</h1><p>Saved WiFi '" + htmlEsc(ssid) + "'. Rebooting onto your WiFi…</p><p>Once the box has rebooted (about 30 seconds), open the status page: <a href='http://skipbox.local'>http://skipbox.local</a></p></body></html>");
  delay(1500);
  ESP.restart();
}

// Phones and laptops probe these URLs to detect a captive portal.
// Redirecting them to the setup page is what makes the portal sheet
// pop up on its own when the hotspot is joined.
void handleCaptiveRedirect() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

// ---------- mode startup ----------

void startSetupMode() {
  setupMode = true;
  WiFi.disconnect();  // stop the failed station trying in the background
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SETUP_AP_SSID);  // open hotspot — standard for setup portals
  IPAddress apIP = WiFi.softAPIP();
  dnsServer.start(53, "*", apIP);  // every DNS lookup -> the portal
  scanCount = WiFi.scanNetworks(false);
  server.on("/", handleSetup);
  server.on("/rescan", handleRescan);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/generate_204", handleCaptiveRedirect);
  server.on("/hotspot-detect.html", handleCaptiveRedirect);
  server.on("/connecttest.txt", handleCaptiveRedirect);
  server.on("/ncsi.txt", handleCaptiveRedirect);
  server.onNotFound(handleCaptiveRedirect);
  server.begin();
  Serial.print("[SkipBox] Setup portal up: join WiFi '");
  Serial.print(SETUP_AP_SSID);
  Serial.print("', then open http://");
  Serial.print(apIP);
  Serial.println("/ (it should open on its own).");
}

void startWatchMode() {
  if (MDNS.begin("skipbox")) {
    mdnsStarted = true;
    Serial.println("[SkipBox] mDNS started as skipbox.");
  } else {
    Serial.println("[SkipBox] mDNS start FAILED — receivers will not be found until it starts.");
  }
  Serial.print("[SkipBox] Free heap: ");
  Serial.print(ESP.getFreeHeap());
  Serial.println(" bytes");
  server.on("/", handleRoot);
  server.on("/pick", HTTP_POST, handlePick);
  server.on("/mutetv", HTTP_POST, handleMuteTv);   // v0.8.8: per-TV mute (was global /mute)
  server.on("/skipnow", HTTP_POST, handleSkipNow);  // v0.8.8
  server.on("/update", HTTP_GET, handleUpdatePage); // v0.8.8: OTA form
  server.on("/update", HTTP_POST, handleUpdateReply, handleUpdateUpload);  // v0.8.8: OTA upload
  server.on("/reset", HTTP_GET, handleResetPage);
  server.on("/reset", HTTP_POST, handleResetDo);
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();
  Serial.println("[SkipBox] Status page at http://skipbox.local (or this IP).");
  lastMdnsMs = millis();
  lastSummaryMs = millis();
  mdnsRescan();  // find receivers before the first connects
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("[SkipBox] Phase 2 — setup flow (WiFi-only) + watch engine");
  prefs.begin("skipbox", false);
  skippedStr = prefs.getString("skipped", "");
  muteYesStr = prefs.getString("muteyes", "");  // v1.0.3: per-TV mute, OFF by default (replaces "nomute")
  hasBrkStr = prefs.getString("hasbrk", "");  // v1.0.2: known Chromecasts (reported breakStatus before)
  savedSsid = prefs.getString("ssid", "");

  // v0.8.10: first log line names the firmware version when it changes.
  // The event log is RAM-only, so it is already empty on reboot — this
  // is the visible marker that the update took and everything below it
  // is from the new version. Runs on every boot; only logs on a change.
  if (prefs.getString("fwver", "") != FW_VERSION) {
    prefs.putString("fwver", FW_VERSION);
    weblog(String("Updated to ") + FW_VERSION + " — log cleared.");
    Serial.print("[SkipBox] Updated to ");
    Serial.println(FW_VERSION);
  }

  if (savedSsid.length() == 0) {
    Serial.println("[SkipBox] No saved WiFi — starting setup portal.");
    startSetupMode();
    return;
  }
  Serial.print("[SkipBox] WiFi: ");
  Serial.println(savedSsid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(savedSsid.c_str(), prefs.getString("pass", "").c_str());
  Serial.print("[SkipBox] Joining WiFi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_CONNECT_TIMEOUT_MS) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    // Auto-fallback: saved WiFi won't connect (wrong password, router
    // changed, box moved) — start the portal instead of sitting dead.
    Serial.println("[SkipBox] Saved WiFi FAILED (30 s) — starting setup portal.");
    startSetupMode();
    return;
  }
  Serial.print("[SkipBox] WiFi OK, IP ");
  Serial.println(WiFi.localIP());
  startWatchMode();
}

void loop() {
  if (setupMode) {
    // Setup portal only: answer DNS + web requests, nothing else.
    dnsServer.processNextRequest();
    server.handleClient();
    delay(10);
    return;
  }

  server.handleClient();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[SkipBox] WiFi lost — reconnecting...");
    WiFi.reconnect();
    delay(2000);
    return;
  }
  if (!mdnsStarted) {
    if (MDNS.begin("skipbox")) {
      mdnsStarted = true;
      Serial.println("[SkipBox] mDNS started as skipbox.");
      mdnsRescan();
      lastMdnsMs = millis();
    }
  }

  unsigned long now = millis();

  if (mdnsStarted && now - lastMdnsMs >= MDNS_RESYNC_MS) {
    lastMdnsMs = now;
    mdnsRescan();
  }

  for (int i = 0; i < receiverCount; i++) {
    Receiver& r = receivers[i];
    if (!r.picked) continue;  // unticked in the picker — leave it alone

    if (!r.connected) {
      if ((long)(now - r.nextRetryMs) >= 0) {
        if (castConnect(r)) {
          r.lastPollMs = 0;  // poll right away
          r.lastPingMs = now;
        } else {
          r.failCount++;
          r.nextRetryMs = now + (r.failCount >= 2 ? 30000UL : 5000UL);
        }
      }
      continue;
    }

    // Heartbeat: the TV drops idle Cast connections (~5 s).
    if (now - r.lastPingMs >= PING_INTERVAL_MS) {
      r.lastPingMs = now;
      if (!sendCastTo(r, RECEIVER_ID, NS_HEARTBEAT, pingJson())) {
        dropReceiver(r, "PING failed");
        continue;
      }
    }

    // Re-check which app is running (YouTube started/stopped).
    if (now - r.lastRecvRefreshMs >= RECV_REFRESH_MS) {
      if (!refreshReceiverStatus(r)) {
        dropReceiver(r, "Receiver refresh failed");
        continue;
      }
    }

    // Media poll.
    if (now - r.lastPollMs >= POLL_INTERVAL_MS) {
      r.lastPollMs = now;
      if (r.transportId.length() > 0) {
        pollMedia(r);
        if (!r.client.connected()) {
          dropReceiver(r, "Cast link dropped");
        }
      }
      // else: TV idle — refresh() already logs app changes; no spam here.
    }

    // Stale-state timeout (v0.8.7, Dec 4): if no MEDIA_STATUS has
    // arrived for 30 s, the displayed state is stale — the app ended
    // (or the session died) without the box noticing, so the page
    // would keep showing a stuck BUFFERING/PLAYING. An ad never
    // lasts that long, so reset to idle and clear the episode so a
    // new one starts fresh. This is display/state only — the mute
    // and skip logic already run off fresh media status, not this.
    // (v0.8.9, Dec 6: the v0.8.8 fix only guarded the LOG line and
    // FAILED live — the stale line still appeared ~once per second
    // during a quiet episode, and static reading cannot explain the
    // re-trigger (the block sets lastState="idle", which should block
    // re-entry). So ONE flag (staleApplied) now guards the WHOLE
    // reset: once it runs for a quiet episode it cannot run again,
    // even if lastState gets re-set by some unknown path. The flag
    // clears ONLY on a fresh MEDIA_STATUS, never on reconnect or
    // app change. The log line names the state before the reset and
    // the seconds since the last MEDIA_STATUS, so the next screenshot
    // shows the actual trigger instead of us guessing again.)
    // (v0.8.10, Dec 6: ROOT CAUSE — the captured `now` above predates
    // pollMedia(), which can take up to 3 s and stamps lastMediaMs with
    // a LATER millis(). (now - lastMediaMs) then underflowed to ~2^32 ms
    // and was true on every poll, re-armed by each fresh MEDIA_STATUS.
    // Take a FRESH reading here, after pollMedia returned, so the
    // subtraction is the true time since last media. Nothing else in
    // this loop needs it — the other intervals only compare against
    // timestamps taken from the same captured `now`.)
    unsigned long nowStale = millis();
    if (r.connected && r.transportId.length() > 0 && r.lastState.length() > 0
        && r.lastState != "idle" && r.lastState != "IDLE"
        && r.lastMediaMs > 0 && nowStale - r.lastMediaMs >= 30000UL
        && !r.staleApplied) {
      String wasState = r.lastState;
      unsigned long idleForS = (nowStale - r.lastMediaMs) / 1000;
      r.staleApplied = true;
      r.lastState = "idle";
      r.episodeKey = "";
      r.episodeSends = 0;
      String msg = "state stale 30s — reset to idle (was " + wasState + ", " + String(idleForS) + "s since media).";
      logPrefix(r);
      Serial.println(msg);
      weblogR(r, msg);
    }
  }

  if (now - lastSummaryMs >= SUMMARY_MS) {
    lastSummaryMs = now;
    Serial.print("[SkipBox] Skips — ");
    bool first = true;
    for (int i = 0; i < receiverCount; i++) {
      if (!receivers[i].picked) continue;
      if (!first) Serial.print(", ");
      first = false;
      Serial.print(receivers[i].name);
      Serial.print(": ");
      Serial.print(receivers[i].skips);
    }
    if (first) Serial.print("(no receivers watched)");
    Serial.print(" | Tries: ");
    for (int t = 0; t <= 5; t++) {
      Serial.print(t);
      Serial.print(":");
      Serial.print(triesHist[t]);
      if (t < 5) Serial.print(" ");
    }
    Serial.print(" | heap: ");
    Serial.print(ESP.getFreeHeap());
    Serial.println(" bytes");
  }

  delay(50);
}
