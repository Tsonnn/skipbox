

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>

const char* SETUP_AP_SSID = "SkipBox-Setup";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 30000;
const int MAX_RECEIVERS = 6;
const int MAX_PICKED = 4;

const uint16_t CAST_PORT = 8009;
const char* SENDER_ID   = "sender-0";
const char* RECEIVER_ID = "receiver-0";

const char* NS_CONNECTION = "urn:x-cast:com.google.cast.tp.connection";
const char* NS_HEARTBEAT  = "urn:x-cast:com.google.cast.tp.heartbeat";
const char* NS_RECEIVER   = "urn:x-cast:com.google.cast.receiver";
const char* NS_MEDIA      = "urn:x-cast:com.google.cast.media";

const unsigned long POLL_INTERVAL_MS   = 250;
const unsigned long POLL_WAIT_MS       = 150;
const unsigned long RETRY_GAP_MS       = 1750;
const unsigned long SLOW_RETRY_GAP_MS  = 5000;
const int FAST_EPISODE_SENDS           = 5;
const unsigned long PING_INTERVAL_MS   = 5000;
const unsigned long RECV_REFRESH_MS    = 15000;
const unsigned long MDNS_RESYNC_MS     = 300000;

const char* FW_VERSION = "v1.3.2";
const unsigned long SUMMARY_MS         = 60000;
const unsigned long CONNECT_TIMEOUT_MS = 2500;
const unsigned long READ_TIMEOUT_MS    = 2500;

struct Receiver {
  String name;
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
  unsigned long lastSendMs = 0;
  String lastBreakKey = "";
  String lastState = "";
  unsigned long lastMediaMs = 0;
  bool mediaSeen = false;
  int lastSession = -2;
  unsigned long skips = 0;
  unsigned long lastSkipMs = 0;
  double curLevel = -1;
  bool curMuted = false;
  bool mutedByBox = false;
  double savedLevel = 0;
  bool userUnmuted = false;
  bool inBreak = false;
  bool hasBreak = false;
  String curBreakClip = "";
  unsigned long muteHoldUntilMs = 0;
  unsigned long noAdSinceMs = 0;
  bool muteOn = false;
  bool staleApplied = false;
  unsigned long lastRefreshOkMs = 0;
  bool streamBad = false;
  String pendingMedia = "";
  bool hasPendingMedia = false;
  String model = "";
  unsigned long seenSinceMs = 0;
  unsigned long connectAttempts = 0;
  unsigned long connectFailures = 0;
  unsigned long connectedSinceMs = 0;
  unsigned long connectedMsTotal = 0;
  unsigned long outageStartMs = 0;
  unsigned long lastFailLogMs = 0;
  int outageAttempts = 0;
  unsigned long lastConnectFailMs = 0;
  bool healNeedsFreshFail = false;
  unsigned long breakSends = 0;
  unsigned long bufferSends = 0;
  unsigned long manualSends = 0;
  unsigned long episodes = 0;
  unsigned long triesHistR[6] = {0, 0, 0, 0, 0, 0};
  unsigned long confirmedSkips = 0;
  unsigned long breakConfirmed = 0;
  unsigned long episodeMsTotal = 0;
  unsigned long lastBreakSendMs = 0;
  String lastBreakSendClip = "";
  bool breakConfirmPending = false;
  unsigned long lastSeenMs = 0;
  bool everConnected = false;
  String castId = "";
  char lastTlsErr[64] = "";
  char lastTcp[16] = "not probed";
  unsigned long lastTcpMs = 0;
};

Receiver receivers[MAX_RECEIVERS];
int receiverCount = 0;

int nextRequestId = 1;
unsigned long lastMdnsMs = 0;
unsigned long lastSummaryMs = 0;
bool mdnsStarted = false;
bool wifiWasDown = false;
unsigned long triesHist[6] = {0, 0, 0, 0, 0, 0};
unsigned long durHist[6] = {0, 0, 0, 0, 0, 0};
bool globalsRestored = false;

const int HIST_HOURS = 24;
unsigned long histSkips[HIST_HOURS] = {0};
unsigned long histEpisodes[HIST_HOURS] = {0};
unsigned long histHeapKB[HIST_HOURS] = {0};
unsigned long histLargestKB[HIST_HOURS] = {0};
int histHead = 0;
int histCount = 0;
unsigned long histHourStartSkips = 0;
unsigned long histHourStartEpisodes = 0;
unsigned long histHourStartMs = 0;

unsigned long totalSkipsNow() {
  unsigned long total = 0;
  for (int i = 0; i < receiverCount; i++) total += receivers[i].skips;
  return total;
}

unsigned long totalEpisodesNow() {
  unsigned long total = 0;
  for (int i = 0; i < receiverCount; i++) total += receivers[i].episodes;
  return total;
}

String extractString(const String& json, const char* key, int startAt = 0);
bool extractNumber(const String& json, const char* key, double* out, int startAt = 0);

String heapNote() {
  return "heap " + String(ESP.getFreeHeap() / 1024) + " KB, largest block "
       + String(ESP.getMaxAllocHeap() / 1024) + " KB";
}

const bool VERBOSE = false;

Preferences prefs;
String savedSsid = "";
String skippedStr = "";
String muteYesStr = "";

String hasBrkStr = "";
String healNamesStr = "";
unsigned long healCount = 0;
String healInfoStr = "";

bool setupMode = false;
WebServer server(80);
DNSServer dnsServer;
int scanCount = 0;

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

void weblog(const String& line) {
  String& slot = logBuf[logHead];
  slot = "";
  slot.reserve(line.length() + 16);
  slot += "T+";
  slot += uptimeStr(millis());
  slot += " ";
  slot += line;
  logHead = (logHead + 1) % LOG_LINES;
  if (logCount < LOG_LINES) logCount++;
}

void weblogR(Receiver& r, const String& msg) {
  weblog("[" + r.name + "] " + msg);
}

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

bool isSkipped(const String& name) {
  if (skippedStr.length() == 0) return false;
  String hay = "\n" + skippedStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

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

bool isMuteYes(const String& name) {
  if (muteYesStr.length() == 0) return false;
  String hay = "\n" + muteYesStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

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

bool isHasBreak(const String& name) {
  if (hasBrkStr.length() == 0) return false;
  String hay = "\n" + hasBrkStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

void setHasBreak(const String& name) {
  if (isHasBreak(name)) return;
  if (hasBrkStr.length() > 0) hasBrkStr += "\n";
  hasBrkStr += name;
  prefs.putString("hasbrk", hasBrkStr);
}

bool isHealPending(const String& name) {
  if (healNamesStr.length() == 0) return false;
  String hay = "\n" + healNamesStr + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

void setHealPending(const String& name) {
  if (isHealPending(name)) return;
  if (healNamesStr.length() > 0) healNamesStr += "\n";
  healNamesStr += name;
  prefs.putString("healnames", healNamesStr);
}

void clearHealPending(const String& name) {
  String out;
  int start = 0;
  while (start <= (int)healNamesStr.length()) {
    int nl = healNamesStr.indexOf('\n', start);
    String line = (nl < 0) ? healNamesStr.substring(start) : healNamesStr.substring(start, nl);
    if (line.length() > 0 && line != name) {
      if (out.length() > 0) out += "\n";
      out += line;
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  healNamesStr = out;
  prefs.putString("healnames", healNamesStr);
}

void persistCounters() {
  if (receiverCount == 0) return;
  String out;
  out.reserve(512);
  out = "v1\n*";
  for (int t = 0; t < 6; t++) { out += "\t"; out += String(triesHist[t]); }
  for (int t = 0; t < 6; t++) { out += "\t"; out += String(durHist[t]); }
  for (int i = 0; i < receiverCount; i++) {
    Receiver& r = receivers[i];
    out += "\n";
    out += r.name;
    out += "\t"; out += String(r.skips);
    out += "\t"; out += String(r.breakSends);
    out += "\t"; out += String(r.bufferSends);
    out += "\t"; out += String(r.manualSends);
    out += "\t"; out += String(r.episodes);
    out += "\t"; out += String(r.confirmedSkips);
    out += "\t"; out += String(r.breakConfirmed);
    out += "\t"; out += String(r.episodeMsTotal);
    for (int t = 0; t < 6; t++) { out += "\t"; out += String(r.triesHistR[t]); }
  }
  String old = prefs.getString("counters", "");
  if (old.startsWith("v1\n")) {
    int start = 3;
    while (start <= (int)old.length()) {
      int nl = old.indexOf('\n', start);
      String line = (nl < 0) ? old.substring(start) : old.substring(start, nl);
      int tab = line.indexOf('\t');
      if (tab > 0 && !line.startsWith("*\t")) {
        String name = line.substring(0, tab);
        bool known = false;
        for (int i = 0; i < receiverCount; i++) if (receivers[i].name == name) known = true;
        if (!known) { out += "\n"; out += line; }
      }
      if (nl < 0) break;
      start = nl + 1;
    }
  }
  prefs.putString("counters", out);
}

unsigned long fieldUlong(const String& line, int want) {
  int start = 0;
  for (int f = 0; ; f++) {
    int tab = line.indexOf('\t', start);
    if (f == want) return strtoul(line.c_str() + start, nullptr, 10);
    if (tab < 0) return 0;
    start = tab + 1;
  }
}

void restoreCountersFor(Receiver& r) {
  String blob = prefs.getString("counters", "");
  if (!blob.startsWith("v1\n")) { globalsRestored = true; return; }
  int start = 3;
  while (start <= (int)blob.length()) {
    int nl = blob.indexOf('\n', start);
    String line = (nl < 0) ? blob.substring(start) : blob.substring(start, nl);
    if (line.startsWith("*\t") && !globalsRestored) {
      for (int t = 0; t < 6; t++) triesHist[t] = fieldUlong(line, 1 + t);
      for (int t = 0; t < 6; t++) durHist[t] = fieldUlong(line, 7 + t);
      globalsRestored = true;
    } else if (line.startsWith(r.name + "\t")) {
      r.skips = fieldUlong(line, 1);
      r.breakSends = fieldUlong(line, 2);
      r.bufferSends = fieldUlong(line, 3);
      r.manualSends = fieldUlong(line, 4);
      r.episodes = fieldUlong(line, 5);
      r.confirmedSkips = fieldUlong(line, 6);
      r.breakConfirmed = fieldUlong(line, 7);
      r.episodeMsTotal = fieldUlong(line, 8);
      for (int t = 0; t < 6; t++) r.triesHistR[t] = fieldUlong(line, 9 + t);
      histHourStartSkips += r.skips;
      histHourStartEpisodes += r.episodes;
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  globalsRestored = true;
}

bool nameListHas(const String& list, const String& name) {
  if (list.length() == 0) return false;
  String hay = "\n" + list + "\n";
  return hay.indexOf("\n" + name + "\n") >= 0;
}

String nameListWith(const String& list, const String& name, bool present) {
  String out;
  int start = 0;
  while (start <= (int)list.length()) {
    int nl = list.indexOf('\n', start);
    String line = (nl < 0) ? list.substring(start) : list.substring(start, nl);
    if (line.length() > 0 && line != name) {
      if (out.length() > 0) out += "\n";
      out += line;
    }
    if (nl < 0) break;
    start = nl + 1;
  }
  if (present) {
    if (out.length() > 0) out += "\n";
    out += name;
  }
  return out;
}

// Rename: the new name inherits the old name's membership (not any orphan
// entry already sitting under the new name), so persisted state keeps
// matching this slot's RAM picked/mute/hasBreak/heal-latch state.
void migrateNameList(String& list, const char* key, const String& oldName, const String& newName) {
  String migrated = nameListWith(nameListWith(list, oldName, false), newName,
                                 nameListHas(list, oldName));
  if (migrated != list) {
    list = migrated;
    prefs.putString(key, list);
  }
}

// Caller sets r.name = newName first. Counters: drop the old- and new-name
// lines from the saved blob, then persistCounters rewrites this slot's RAM
// counters under the new name and preserves other TVs' saved lines.
void migrateRenamedReceiver(const String& oldName, const String& newName) {
  migrateNameList(healNamesStr, "healnames", oldName, newName);
  migrateNameList(skippedStr, "skipped", oldName, newName);
  migrateNameList(muteYesStr, "muteyes", oldName, newName);
  migrateNameList(hasBrkStr, "hasbrk", oldName, newName);
  String blob = prefs.getString("counters", "");
  if (blob.startsWith("v1\n")) {
    String out = "v1";
    int start = 3;
    while (start <= (int)blob.length()) {
      int nl = blob.indexOf('\n', start);
      String line = (nl < 0) ? blob.substring(start) : blob.substring(start, nl);
      if (line.length() > 0 && !line.startsWith(oldName + "\t")
          && !line.startsWith(newName + "\t")) {
        out += "\n";
        out += line;
      }
      if (nl < 0) break;
      start = nl + 1;
    }
    prefs.putString("counters", out);
  }
  persistCounters();
}

void putVarint(String& out, uint32_t v) {
  while (v > 0x7F) {
    out += (char)((v & 0x7F) | 0x80);
    v >>= 7;
  }
  out += (char)(v & 0x7F);
}

void putStringField(String& out, int field, const String& s) {
  out += (char)((field << 3) | 2);
  putVarint(out, s.length());
  out += s;
}

void putVarintField(String& out, int field, uint32_t v) {
  out += (char)((field << 3) | 0);
  putVarint(out, v);
}

String encodeMessage(const String& dest, const char* ns, const String& payload) {
  String body;
  body.reserve(dest.length() + strlen(ns) + payload.length() + 24);
  putVarintField(body, 1, 0);
  putStringField(body, 2, SENDER_ID);
  putStringField(body, 3, dest);
  putStringField(body, 4, ns);
  putVarintField(body, 5, 0);
  putStringField(body, 6, payload);
  String frame;
  uint32_t len = body.length();
  frame.reserve(len + 4);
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

String muteJson(int id) {
  return String(R"({"type":"SET_VOLUME","volume":{"muted":true},"requestId":)") + String(id) + "}";
}

String unmuteJson(int id) {
  return String(R"({"type":"SET_VOLUME","volume":{"muted":false},"requestId":)") + String(id) + "}";
}

bool extractBool(const String& json, const char* key, bool* out) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  int at = json.indexOf(pat);
  if (at < 0) return false;
  int colon = json.indexOf(':', at + (int)strlen(pat));
  if (colon < 0) return false;
  int i = colon + 1;
  while (i < (int)json.length() && json[i] == ' ') i++;
  if (strncmp(json.c_str() + i, "true", 4) == 0) { *out = true; return true; }
  if (strncmp(json.c_str() + i, "false", 5) == 0) { *out = false; return true; }
  return false;
}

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

void muteAd(Receiver& r) {
  if (!r.muteOn || r.mutedByBox || r.userUnmuted) return;
  if (r.curLevel < 0) return;
  r.savedLevel = r.curLevel;
  if (sendCastTo(r, RECEIVER_ID, NS_RECEIVER, muteJson(nextId()))) {
    r.mutedByBox = true;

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

const unsigned long MUTE_GRACE_MS = 3000;

const unsigned long UNMUTE_GRACE_MS = 1000;

void updateMute(Receiver& r, bool adNow, unsigned long now) {
  if (adNow) {
    r.muteHoldUntilMs = 0;
    r.noAdSinceMs = 0;
    muteAd(r);
    return;
  }

  if (r.noAdSinceMs == 0) r.noAdSinceMs = now;
  unsigned long noAdFor = now - r.noAdSinceMs;
  if (!r.mutedByBox) {

    r.muteHoldUntilMs = 0;
    if (noAdFor >= MUTE_GRACE_MS) {
      r.userUnmuted = false;
      r.noAdSinceMs = 0;
    }
    return;
  }
  if (r.hasBreak) {

    if (noAdFor >= UNMUTE_GRACE_MS) {

      if (unmuteAd(r)) {
        r.muteHoldUntilMs = 0;
        r.userUnmuted = false;
        r.noAdSinceMs = 0;
      }
    }
    return;
  }

  if (r.muteHoldUntilMs == 0) r.muteHoldUntilMs = now + MUTE_GRACE_MS;
  if (now >= r.muteHoldUntilMs) {
    if (unmuteAd(r)) {
      r.muteHoldUntilMs = 0;
      r.userUnmuted = false;
      r.noAdSinceMs = 0;
    }

  }
}

int nextId() {
  int id = nextRequestId++;
  if (nextRequestId > 1000000) nextRequestId = 1;
  return id;
}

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

String extractString(const String& json, const char* key, int startAt) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  int at = json.indexOf(pat, startAt);
  if (at < 0) return "";
  int colon = json.indexOf(':', at + (int)strlen(pat));
  if (colon < 0) return "";
  int q1 = json.indexOf('"', colon);
  if (q1 < 0) return "";
  int q2 = json.indexOf('"', q1 + 1);
  if (q2 < 0) return "";
  return json.substring(q1 + 1, q2);
}

bool extractNumber(const String& json, const char* key, double* out, int startAt) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  int at = json.indexOf(pat, startAt);
  if (at < 0) return false;
  int colon = json.indexOf(':', at + (int)strlen(pat));
  if (colon < 0) return false;
  int i = colon + 1;
  while (i < (int)json.length() && (json[i] == ' ' || json[i] == '\t')) i++;
  int j = i;
  if (j < (int)json.length() && (json[j] == '-' || json[j] == '+')) j++;
  while (j < (int)json.length()
         && (isdigit(json[j]) || json[j] == '.' || json[j] == 'e'
             || json[j] == 'E' || json[j] == '-' || json[j] == '+')) j++;
  if (j == i) return false;
  *out = strtod(json.c_str() + i, nullptr);
  return true;
}

String parseTransportId(const String& json) {
  return extractString(json, "transportId");
}

void logPrefix(Receiver& r) {
  Serial.print("[");
  Serial.print(r.name);
  Serial.print("] ");
}

bool sendCastTo(Receiver& r, const String& dest, const char* ns, const String& payload) {

  if (!r.client.connected()) return false;
  String frame = encodeMessage(dest, ns, payload);
  size_t n = r.client.write((const uint8_t*)frame.c_str(), frame.length());
  return n == frame.length();
}

bool readExactFrom(Receiver& r, uint8_t* buf, int n, unsigned long deadlineMs) {
  int got = 0;
  while (got < n) {
    if (millis() > deadlineMs || !r.client.connected()) {
      if (got > 0) r.streamBad = true;
      return false;
    }
    int avail = r.client.available();
    if (avail <= 0) { delay(5); continue; }
    int rd = r.client.read(buf + got, n - got);
    if (rd > 0) got += rd;
  }
  return got == n;
}

bool readMessageFrom(Receiver& r, String& nsOut, String& payloadOut, unsigned long waitMs = READ_TIMEOUT_MS) {
  unsigned long waitDeadline = millis() + waitMs;
  while (r.client.available() <= 0) {
    if (millis() > waitDeadline || !r.client.connected()) return false;
    delay(2);
  }
  uint8_t hdr[4];
  unsigned long frameDeadline = millis() + 1000;
  if (!readExactFrom(r, hdr, 4, frameDeadline)) return false;
  uint32_t len = ((uint32_t)hdr[0] << 24) | ((uint32_t)hdr[1] << 16)
               | ((uint32_t)hdr[2] << 8) | hdr[3];
  if (len == 0 || len > 1024 * 1024) { r.streamBad = true; return false; }
  uint8_t* body = (uint8_t*)malloc(len);
  if (!body) { r.streamBad = true; return false; }
  bool ok = readExactFrom(r, body, len, frameDeadline);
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
        if (field == 4) nsOut = String((const char*)(body + pos), n);
        if (field == 6) payloadOut = String((const char*)(body + pos), n);
        pos += n;
      } else break;
    }
  }
  free(body);
  return ok && payloadOut.length() > 0;
}

void noteDisconnected(Receiver& r) {
  if (r.connected && r.connectedSinceMs > 0) {
    r.connectedMsTotal += millis() - r.connectedSinceMs;
  }
  r.connectedSinceMs = 0;
}

void dropReceiver(Receiver& r, const char* why) {
  logPrefix(r);
  Serial.print(why);
  Serial.println(" — reconnecting.");
  weblogR(r, String(why) + " — reconnecting.");
  noteDisconnected(r);
  r.connected = false;
  r.transportId = "";
  r.inBreak = false;
  r.streamBad = false;
  r.mediaSeen = false;
  r.pendingMedia = "";
  r.hasPendingMedia = false;
  r.client.stop();
  r.nextRetryMs = millis() + 5000;
}

const unsigned long HEAL_FAST_OUTAGE_MS = 3600000UL;
const unsigned long HEAL_LONG_OUTAGE_MS = 3600000UL;
const int HEAL_LONG_MIN_ATTEMPTS = 50;
const unsigned long HEAL_ANNOUNCE_MS = 600000UL;
const unsigned long HEAL_LOW_BLOCK_BYTES = 12288UL;
const unsigned long HEAL_MIN_UPTIME_MS = 3600000UL;
// Retry backoff caps at 120 s, so a genuinely unreachable watched TV fails
// an attempt at least every ~2.5 min. Heal evidence older than this (or
// from before an IP move / WiFi return) is stale and must not fire.
const unsigned long HEAL_FRESH_FAIL_MS = 600000UL;

bool healAnnouncing(Receiver& r, unsigned long now) {
  return r.lastSeenMs > 0 && now - r.lastSeenMs <= HEAL_ANNOUNCE_MS;
}

bool healFastTier(Receiver& r, unsigned long now) {
  return r.outageStartMs > 0 && now - r.outageStartMs >= HEAL_FAST_OUTAGE_MS
      && ESP.getMaxAllocHeap() < HEAL_LOW_BLOCK_BYTES;
}

bool healLongTier(Receiver& r, unsigned long now) {
  return r.outageStartMs > 0 && now - r.outageStartMs >= HEAL_LONG_OUTAGE_MS
      && r.outageAttempts >= HEAL_LONG_MIN_ATTEMPTS;
}

bool healEvidenceFresh(Receiver& r, unsigned long now) {
  return !r.healNeedsFreshFail && r.lastConnectFailMs > 0
      && now - r.lastConnectFailMs <= HEAL_FRESH_FAIL_MS;
}

String healBlockReason(Receiver& r, unsigned long now) {
  if (!r.picked) return "not watched";
  if (r.connected) return "connected";
  if (isHealPending(r.name)) return "heal already fired - latched until this TV reconnects";
  if (!r.everConnected) return "never connected since boot - heal latched off until first connect";
  if (r.outageStartMs == 0) return "no outage recorded yet";
  unsigned long outageMin = (now - r.outageStartMs) / 60000UL;
  if (!healAnnouncing(r, now)) {
    if (r.lastSeenMs == 0) return "not seen via mDNS yet - a TV that is off never triggers heal";
    return "not announcing (mDNS last seen " + String((now - r.lastSeenMs) / 60000UL)
      + " min ago) - a TV that is off never triggers heal";
  }
  if (r.healNeedsFreshFail) {
    return "announcing, outage " + String(outageMin)
      + " min - waiting for a fresh failed connect attempt after IP/WiFi change before heal can fire";
  }
  if (!healEvidenceFresh(r, now)) {
    return "announcing, outage " + String(outageMin)
      + " min - last failed attempt is stale, waiting for a fresh one before heal can fire";
  }
  if (healFastTier(r, now) || healLongTier(r, now)) return "heal conditions met - reboot imminent";
  if (outageMin < 60UL) {
    return "announcing, outage " + String(outageMin)
      + " min - fast heal needs 60 min + largest block under 12 KB; long heal needs 60 min + 50 attempts (have "
      + String(r.outageAttempts) + ")";
  }
  if (r.outageAttempts < HEAL_LONG_MIN_ATTEMPTS) {
    return "announcing, outage " + String(outageMin) + " min, largest block "
      + String(ESP.getMaxAllocHeap() / 1024UL)
      + " KB is not under 12 KB - fast heal blocked; long heal needs 50 attempts (have "
      + String(r.outageAttempts) + "/50)";
  }
  if (now < HEAL_MIN_UPTIME_MS) return "box uptime under 60 min";
  return "announcing, outage " + String(outageMin) + " min - long heal needs 50 attempts (have "
    + String(r.outageAttempts) + ")";
}

void captureTlsError(Receiver& r) {
  char buf[48];
  buf[0] = 0;
  int code = r.client.lastError(buf, sizeof(buf));
  if (code == 0) {
    snprintf(r.lastTlsErr, sizeof(r.lastTlsErr), "no TLS error code (TCP refused or timeout)");
  } else {
    snprintf(r.lastTlsErr, sizeof(r.lastTlsErr), "%d %s", code, buf);
  }
}

void tcpProbe(Receiver& r) {
  WiFiClient probe;
  bool ok = probe.connect(r.ip, CAST_PORT, 1500) == 1;
  probe.stop();
  snprintf(r.lastTcp, sizeof(r.lastTcp), "%s", ok ? "ok" : "fail");
  r.lastTcpMs = millis();
}

void noteConnectFailure(Receiver& r, const char* what) {
  r.connectFailures++;
  r.outageAttempts++;
  unsigned long now = millis();
  r.lastConnectFailMs = now;
  r.healNeedsFreshFail = false;
  String detail = String(what);
  if (r.lastTlsErr[0]) detail += " [TLS: " + String(r.lastTlsErr) + "]";
  detail += " [TCP 8009: " + String(r.lastTcp) + "]";
  detail += " (" + heapNote() + ")";
  logPrefix(r);
  Serial.println(detail);
  if (r.outageStartMs == 0) {
    r.outageStartMs = now;
    r.lastFailLogMs = now;
    weblogR(r, detail);
  } else if (now - r.lastFailLogMs >= 1800000UL) {
    r.lastFailLogMs = now;
    weblogR(r, "still unreachable at " + r.ip.toString() + ", " + String(r.outageAttempts)
      + " attempts over " + String((now - r.outageStartMs) / 60000)
      + " min, mDNS last seen "
      + (r.lastSeenMs ? String((now - r.lastSeenMs) / 60000UL) + " min ago" : String("never"))
      + ", TCP 8009 " + String(r.lastTcp)
      + (r.lastTlsErr[0] ? ", TLS " + String(r.lastTlsErr) : String(""))
      + " (" + heapNote() + ") heal: " + healBlockReason(r, now));
  }
}

void maybeSelfHeal(Receiver& r, unsigned long now) {
  if (!r.picked || r.connected) return;
  if (now < HEAL_MIN_UPTIME_MS) return;
  if (!r.everConnected) return;
  if (!healAnnouncing(r, now)) return;
  if (!healEvidenceFresh(r, now)) return;
  bool fast = healFastTier(r, now);
  bool longTier = healLongTier(r, now);
  if (!fast && !longTier) return;
  if (isHealPending(r.name)) return;
  String tier = fast && longTier ? "fast+long" : fast ? "fast" : "long";
  String reason = "Self-heal reboot (" + tier + " tier): " + r.name
    + " announcing but unreachable "
    + String((now - r.outageStartMs) / 60000) + " min, " + String(r.outageAttempts)
    + " attempts, TCP 8009 " + String(r.lastTcp)
    + (r.lastTlsErr[0] ? ", TLS " + String(r.lastTlsErr) : String(""))
    + " (" + heapNote() + ")";
  Serial.print("[SkipBox] ");
  Serial.println(reason);
  weblog(reason);
  healCount++;
  healInfoStr = r.name + " (" + tier + " tier) after " + String((now - r.outageStartMs) / 60000)
    + " min outage (" + heapNote() + ")";
  prefs.putULong("healcount", healCount);
  prefs.putString("healinfo", healInfoStr);
  setHealPending(r.name);
  persistCounters();
  delay(500);
  ESP.restart();
}

bool castConnect(Receiver& r) {
  r.connectAttempts++;
  r.client.stop();
  r.connected = false;
  r.transportId = "";
  r.streamBad = false;
  r.mediaSeen = false;
  r.pendingMedia = "";
  r.hasPendingMedia = false;
  r.client.setInsecure();
  if (VERBOSE) {
    logPrefix(r);
    Serial.print("TLS to ");
    Serial.print(r.ip);
    Serial.println(":8009 ...");
  }
  if (!r.client.connect(r.ip, CAST_PORT)) {
    captureTlsError(r);
    r.client.stop();
    if (r.outageStartMs == 0 || r.connectFailures % 10UL == 0UL) tcpProbe(r);
    noteConnectFailure(r, "TLS connect FAILED");
    return false;
  }
  r.lastTlsErr[0] = 0;
  snprintf(r.lastTcp, sizeof(r.lastTcp), "ok");
  r.lastTcpMs = millis();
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
      r.connectedSinceMs = millis();
      r.everConnected = true;
      r.healNeedsFreshFail = false;
      r.failCount = 0;
      logPrefix(r);
      Serial.println("Cast connected.");
      weblogR(r, "Cast connected.");
      if (isHealPending(r.name)) {
        clearHealPending(r.name);
        weblogR(r, "Self-heal complete — reconnected after heal reboot.");
      }
      if (r.outageStartMs > 0) {
        unsigned long outageMin = (millis() - r.outageStartMs) / 60000;
        weblogR(r, "Recovered after " + String(outageMin) + " min outage, "
          + String(r.outageAttempts) + " attempts (" + heapNote() + ")");
        r.outageStartMs = 0;
        r.outageAttempts = 0;
      }
      r.transportId = parseTransportId(payload);
      r.lastRefreshOkMs = millis();
      r.lastMediaMs = millis();
      r.mediaSeen = false;
      parseVolume(r, payload);

      if (r.mutedByBox) {
        if (r.curMuted) {

          if (sendCastTo(r, RECEIVER_ID, NS_RECEIVER, unmuteJson(nextId()))) {
            r.mutedByBox = false;
            weblogR(r, "Reconnected — restored volume left muted by the drop.");
          } else {
            weblogR(r, "Reconnected — unmute send FAILED, will retry.");
          }
        } else {
          r.mutedByBox = false;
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
  noteConnectFailure(r, "No RECEIVER_STATUS back — closing.");
  r.client.stop();
  return false;
}

void handleReceiverPayload(Receiver& r, const String& payload) {
  String t = parseTransportId(payload);
  parseVolume(r, payload);
  r.lastRefreshOkMs = millis();
  r.lastRecvRefreshMs = millis();
  if (t != r.transportId) {
    r.transportId = t;
    r.episodeKey = "";
    r.episodeSends = 0;
    r.lastBreakKey = "";
    r.lastMediaMs = millis();
    r.mediaSeen = false;
    if (t.length() > 0) {
      logPrefix(r);
      Serial.print("App changed, transportId=");
      Serial.println(t);
      weblogR(r, "App changed, transportId=" + t);
    } else {
      logPrefix(r);
      Serial.println("App ended — TV idle.");
      weblogR(r, "App ended — TV idle.");
      r.lastState = "idle";
      r.inBreak = false;
    }
    updateMute(r, false, millis());
  }
}

bool refreshReceiverStatus(Receiver& r) {
  sendCastTo(r, RECEIVER_ID, NS_RECEIVER, getStatusJson(nextId()));
  String ns, payload;
  unsigned long deadline = millis() + 1000;
  while (millis() < deadline) {
    if (!readMessageFrom(r, ns, payload, deadline - millis())) break;
    if (ns == NS_RECEIVER && payload.indexOf("RECEIVER_STATUS") >= 0) {
      handleReceiverPayload(r, payload);
      return true;
    }
    if (ns == NS_MEDIA && payload.indexOf("MEDIA_STATUS") >= 0) {
      r.pendingMedia = payload;
      r.hasPendingMedia = true;
    }
  }
  if (!r.client.connected() || r.streamBad) return false;
  unsigned long nowMs = millis();
  r.lastRecvRefreshMs = nowMs > RECV_REFRESH_MS ? nowMs - RECV_REFRESH_MS + 2000 : 0;
  return true;
}

void pollMedia(Receiver& r) {
  if (r.transportId.length() == 0) return;
  sendCastTo(r, r.transportId, NS_CONNECTION, connectJson());
  sendCastTo(r, r.transportId, NS_MEDIA, getStatusJson(nextId()));
  String payload;
  bool haveMedia = false;
  if (r.hasPendingMedia) {
    payload = r.pendingMedia;
    r.pendingMedia = "";
    r.hasPendingMedia = false;
    haveMedia = true;
  }
  unsigned long deadline = millis() + POLL_WAIT_MS;
  for (int frames = 0; frames < 12; frames++) {
    unsigned long nowMs = millis();
    unsigned long wait = haveMedia ? 0 : (deadline > nowMs ? deadline - nowMs : 0);
    if (!haveMedia && wait == 0 && r.client.available() <= 0) break;
    String ns, p;
    if (!readMessageFrom(r, ns, p, wait)) break;
    if (ns == NS_MEDIA && p.indexOf("MEDIA_STATUS") >= 0) {
      payload = p;
      haveMedia = true;
    } else if (ns == NS_RECEIVER && p.indexOf("RECEIVER_STATUS") >= 0) {
      handleReceiverPayload(r, p);
      if (r.transportId.length() == 0) return;
    }
    if (r.client.available() <= 0) break;
  }
  if (!haveMedia) {
    if (r.lastMediaMs > 0 && millis() - r.lastMediaMs >= 3000) {
      updateMute(r, false, millis());
    }
    return;
  }
  r.lastMediaMs = millis();
  r.mediaSeen = true;
  r.staleApplied = false;
  String state = extractString(payload, "playerState");
  double msd = 0;
  bool hasSession = extractNumber(payload, "mediaSessionId", &msd);
  int mediaSessionId = hasSession ? (int)msd : -1;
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
  int bsAt = payload.indexOf("\"breakStatus\"");
  if (bsAt >= 0) {
    String clip = extractString(payload, "breakClipId", bsAt);
    double whenSk = 0, curT = 0;
    bool hasWhen = extractNumber(payload, "whenSkippable", &whenSk, bsAt);
    bool hasCur = extractNumber(payload, "currentBreakClipTime", &curT, bsAt);
    if (clip.length() > 0 && hasWhen && hasCur) {
      String key = String(mediaSessionId) + "|" + clip;
      if (curT >= whenSk && key != r.lastBreakKey) {
        r.lastBreakKey = key;
        sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
        r.skips++;
        r.breakSends++;
        r.lastBreakSendMs = millis();
        r.lastBreakSendClip = clip;
        r.breakConfirmPending = true;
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
  {
    r.inBreak = false;
    r.curBreakClip = "";
    if (bsAt >= 0) {
      String clipNow = extractString(payload, "breakClipId", bsAt);
      r.curBreakClip = clipNow;
      r.inBreak = clipNow.length() > 0;
      if (r.inBreak && !r.hasBreak) {
        r.hasBreak = true;
        setHasBreak(r.name);
      }
    }
    if (r.breakConfirmPending) {
      if (r.curBreakClip != r.lastBreakSendClip) {
        if (millis() - r.lastBreakSendMs <= 3000) r.breakConfirmed++;
        r.breakConfirmPending = false;
      } else if (millis() - r.lastBreakSendMs > 3000) {
        r.breakConfirmPending = false;
      }
    }
  }
  unsigned long now = millis();
  if (state != "BUFFERING") {
    if (r.episodeKey.length() > 0) {
      unsigned long episodeMs = now - r.episodeStartMs;
      int bucket = r.episodeSends > 5 ? 5 : r.episodeSends;
      r.episodes++;
      r.triesHistR[bucket]++;
      r.episodeMsTotal += episodeMs;
      if (r.episodeSends > 0 && episodeMs < 12000) r.confirmedSkips++;
      int durBucket = episodeMs < 3000 ? 0 : episodeMs < 6000 ? 1
                    : episodeMs < 10000 ? 2 : episodeMs < 16000 ? 3
                    : episodeMs < 31000 ? 4 : 5;
      durHist[durBucket]++;
      if (r.episodeSends > 0) {
        unsigned long sinceSend = (now - r.lastSendMs) / 1000;
        triesHist[bucket]++;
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
  }
  unsigned long retryGap = (r.episodeSends < FAST_EPISODE_SENDS) ? RETRY_GAP_MS : SLOW_RETRY_GAP_MS;
  if (r.episodeSends == 0 || now - r.lastSendMs >= retryGap) {
    r.episodeSends++;
    sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), mediaSessionId));
    r.skips++;
    r.bufferSends++;
    r.lastSkipMs = now;
    r.lastSendMs = now;
    String msg = String(r.episodeSends == 1 ? "BUFFERING" : "still BUFFERING") +
                 " — sent SKIP_AD (#" + String(r.episodeSends) +
                 ", total " + String(r.skips) + ")";
    logPrefix(r);
    Serial.println(msg);
    weblogR(r, msg);
  }
  updateMute(r, r.inBreak || !r.hasBreak, now);
}

void mdnsRescan() {
  if (!mdnsStarted) return;
  Serial.println("[SkipBox] mDNS re-scan ...");
  int n = MDNS.queryService("googlecast", "tcp");
  Serial.print("[SkipBox] mDNS: found ");
  Serial.print(n);
  Serial.println(" Cast receiver(s).");
  bool claimed[MAX_RECEIVERS] = {false};
  for (int i = 0; i < n; i++) {
    IPAddress ip = MDNS.address(i);
    String fn = MDNS.hasTxt(i, "fn") ? MDNS.txt(i, "fn") : "";
    String md = MDNS.hasTxt(i, "md") ? MDNS.txt(i, "md") : "";
    String cid = MDNS.hasTxt(i, "id") ? MDNS.txt(i, "id") : "";
    String disp = fn.length() ? fn : MDNS.hostname(i);
    if (disp.length() == 0) disp = ip.toString();
    if (VERBOSE) {
      Serial.print("[SkipBox] mDNS: ");
      Serial.print(disp);
      Serial.print(" at ");
      Serial.println(ip);
    }
    int slot = -1;
    const char* matchHow = "";
    if (cid.length() > 0) {
      for (int j = 0; j < receiverCount; j++) {
        if (!claimed[j] && receivers[j].castId == cid) { slot = j; matchHow = "Cast ID"; break; }
      }
    }
    if (slot < 0) {
      for (int j = 0; j < receiverCount; j++) {
        if (claimed[j] || receivers[j].name != disp) continue;
        if (cid.length() > 0 && receivers[j].castId.length() > 0 && receivers[j].castId != cid) continue;
        slot = j; matchHow = "name"; break;
      }
    }
    if (slot < 0) {
      for (int j = 0; j < receiverCount; j++) {
        if (claimed[j] || receivers[j].ip != ip) continue;
        if (cid.length() > 0 && receivers[j].castId.length() > 0 && receivers[j].castId != cid) continue;
        slot = j; matchHow = "IP"; break;
      }
    }
    if (slot >= 0) {
      claimed[slot] = true;
      Receiver& r = receivers[slot];
      r.lastSeenMs = millis();
      if (cid.length() > 0 && r.castId.length() == 0) {
        r.castId = cid;
        weblogR(r, "Cast ID learned: " + cid);
      }
      if (fn.length() > 0 && r.name != fn) {
        String oldName = r.name;
        weblogR(r, "Renamed " + oldName + " -> " + fn + " (matched by " + String(matchHow) + ")");
        r.name = fn;
        migrateRenamedReceiver(oldName, fn);
      }
      if (md.length() > 0 && r.model != md) r.model = md;
      if (ip != r.ip) {
        logPrefix(r);
        Serial.print("IP moved ");
        Serial.print(r.ip);
        Serial.print(" -> ");
        Serial.println(ip);
        weblogR(r, "IP moved " + r.ip.toString() + " -> " + ip.toString()
          + " (matched by " + String(matchHow) + ")");
        r.ip = ip;
        // Failures at the old IP are stale evidence: try the new IP and
        // fail there before heal can fire.
        r.healNeedsFreshFail = true;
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
    claimed[receiverCount] = true;
    Receiver& r = receivers[receiverCount++];
    r.name = disp;
    r.castId = cid;
    r.model = md;
    r.seenSinceMs = millis();
    r.lastSeenMs = millis();
    restoreCountersFor(r);
    r.ip = ip;
    r.picked = !isSkipped(disp);
    r.muteOn = isMuteYes(disp);
    r.hasBreak = isHasBreak(disp);
    Serial.print("[SkipBox] Found receiver: ");
    Serial.print(disp);
    Serial.print(" at ");
    Serial.print(ip);
    Serial.println(r.picked ? " (watching)" : " (not watched — unticked before)");
    weblog("Found receiver: " + disp + (r.picked ? " (watching)" : " (not watched)"));
  }
}

String agoStr(unsigned long ms) {
  if (ms == 0) return "—";
  unsigned long mins = (millis() - ms) / 60000;
  if (mins == 0) return "just now";
  if (mins == 1) return "1 min ago";
  if (mins < 60) return String(mins) + " min ago";
  return String(mins / 60) + "h " + String(mins % 60) + "m ago";
}

const char DASHBOARD_HTML[] PROGMEM = R"SBHTML(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><meta name="theme-color" content="#070b16"><title>SkipBox v1.3.2</title><style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;padding:0}
body{height:100vh;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;background:#070b16;color:#eef2ff;height:100dvh;overflow:hidden}
body::before{content:"";position:fixed;inset:0;background:radial-gradient(600px 400px at 85% -10%,rgba(56,189,248,.22),transparent 60%),radial-gradient(700px 500px at -20% 110%,rgba(167,139,250,.18),transparent 60%),linear-gradient(180deg,#0a1122,#070b16);pointer-events:none}
.app{position:relative;max-width:540px;margin:0 auto;height:100vh;height:100dvh;padding:14px 14px 10px;display:flex;flex-direction:column;gap:10px}
header{display:flex;align-items:center;gap:12px;padding:2px 2px 0}
.logo{width:44px;height:44px;border-radius:13px;background:linear-gradient(135deg,#22d3ee,#818cf8);display:flex;align-items:center;justify-content:center;box-shadow:0 6px 18px rgba(56,189,248,.35);flex:none}
.logo svg{width:24px;height:24px;fill:#fff}
.htitle{flex:1;min-width:0}
.htitle h1{margin:0;font-size:21px;letter-spacing:.2px;line-height:1.1}
.htitle p{margin:2px 0 0;font-size:12px;color:#93a4c7;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.total{text-align:right;flex:none}
.total b{display:block;font-size:27px;line-height:1;font-variant-numeric:tabular-nums}
.total span{font-size:10px;letter-spacing:.14em;text-transform:uppercase;color:#93a4c7}
.conn{width:9px;height:9px;border-radius:50%;background:#34d399;box-shadow:0 0 8px #34d399;flex:none}
.conn.bad{background:#f87171;box-shadow:0 0 8px #f87171}
#cards{display:flex;flex-direction:column;gap:10px;flex:1;min-height:0}
.card{flex:1;min-height:0;display:flex;flex-direction:column;justify-content:center;gap:10px;padding:12px 14px;border-radius:18px;background:linear-gradient(160deg,rgba(255,255,255,.075),rgba(255,255,255,.03));border:1px solid rgba(255,255,255,.1);box-shadow:0 10px 26px rgba(0,0,0,.35)}
.card.dim{opacity:.52}
.cardtop{display:flex;align-items:center;gap:9px}
.dot{width:11px;height:11px;border-radius:50%;background:#64748b;flex:none}
.dot.playing{background:#34d399;box-shadow:0 0 10px rgba(52,211,153,.8)}
.dot.buffering{background:#fbbf24;box-shadow:0 0 10px rgba(251,191,36,.8);animation:pulse 1s ease-in-out infinite}
.dot.offline{background:#f87171;box-shadow:0 0 10px rgba(248,113,113,.7)}
@keyframes pulse{50%{transform:scale(1.45);opacity:.65}}
.name{flex:1;min-width:0}
.name b{display:block;font-size:16.5px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.name span{font-size:11.5px;color:#93a4c7}
.pill{font-size:10.5px;font-weight:700;letter-spacing:.09em;text-transform:uppercase;padding:4px 9px;border-radius:999px;background:rgba(148,163,184,.16);color:#c3cfe8;flex:none}
.pill.playing{background:rgba(52,211,153,.16);color:#6ee7b7}
.pill.buffering{background:rgba(251,191,36,.18);color:#fcd34d}
.pill.ad{background:rgba(248,113,113,.2);color:#fca5a5}
.skips{text-align:right;flex:none;min-width:52px}
.skips b{display:block;font-size:24px;line-height:1;font-variant-numeric:tabular-nums}
.skips span{font-size:10px;color:#93a4c7}
.controls{display:flex;align-items:center;gap:14px}
.diag{font-size:11px;line-height:1.45;color:#fcd34d;display:none}
.diag.show{display:block}
.ctl{display:flex;align-items:center;gap:8px;background:none;border:0;color:#c3cfe8;font:inherit;padding:6px 2px;min-height:44px;cursor:pointer}
.ctl label{font-size:11px;font-weight:700;letter-spacing:.1em;text-transform:uppercase;cursor:pointer}
.sw{width:50px;height:29px;border-radius:999px;background:#26314f;position:relative;transition:background .18s;flex:none;box-shadow:inset 0 1px 3px rgba(0,0,0,.5)}
.sw::after{content:"";position:absolute;top:3px;left:3px;width:23px;height:23px;border-radius:50%;background:#e8edf9;transition:transform .18s;box-shadow:0 2px 6px rgba(0,0,0,.45)}
.ctl[aria-checked="true"] .sw{background:linear-gradient(90deg,#0ea5e9,#34d399)}
.ctl[aria-checked="true"] .sw::after{transform:translateX(21px)}
.skipbtn{margin-left:auto;height:44px;padding:0 18px;border:0;border-radius:13px;background:linear-gradient(135deg,#fbbf24,#f59e0b);color:#241a02;font:inherit;font-weight:800;font-size:14.5px;cursor:pointer;box-shadow:0 6px 16px rgba(245,158,11,.3);transition:transform .08s,opacity .15s}
.skipbtn:active{transform:scale(.96)}
.skipbtn:disabled{opacity:.55}
footer{flex:none;display:flex;justify-content:center;gap:22px;padding:2px 0 0}
footer a{color:#7dd3fc;text-decoration:none;font-size:13px;font-weight:600;padding:6px 4px}
#toast{position:fixed;left:50%;bottom:22px;transform:translate(-50%,16px);background:#1e293b;color:#f1f5f9;border:1px solid rgba(255,255,255,.16);padding:11px 16px;border-radius:12px;font-size:13.5px;opacity:0;pointer-events:none;transition:.22s;max-width:88vw;text-align:center;box-shadow:0 12px 30px rgba(0,0,0,.5);z-index:9}
#toast.show{opacity:1;transform:translate(-50%,0)}
.empty{flex:1;display:flex;align-items:center;justify-content:center;text-align:center;color:#93a4c7;font-size:14.5px;line-height:1.6;padding:20px}
body[data-count="5"] .card,body[data-count="6"] .card{gap:4px;padding:7px 12px}
body[data-count="5"] .skips b,body[data-count="6"] .skips b{font-size:19px}
body[data-count="5"] .name b,body[data-count="6"] .name b{font-size:14.5px}
@media (max-height:640px){.app{gap:8px;padding-top:10px}.card{gap:6px;padding:9px 13px}.htitle h1{font-size:19px}.total b{font-size:23px}}
</style></head><body>
<div class="app">
<header>
<div class="logo"><svg viewBox="0 0 24 24"><path d="M5 5.5v13l9-6.5z"/><rect x="15.5" y="5.5" width="3.2" height="13" rx="1"/></svg></div>
<div class="htitle"><h1>SkipBox</h1><p id="sub">v1.3.2</p></div>
<div class="conn" id="conn" title="Box connection"></div>
<div class="total"><b id="total">0</b><span>ads skipped</span></div>
</header>
<main id="cards"></main>
<footer><a href="/stats">Statistics</a><a href="/update">Update firmware</a><a href="/reset">Reset setup</a></footer>
</div>
<div id="toast"></div>
<script>
const $=id=>document.getElementById(id);
let sig="",pending={},toastT=null;
function toast(m){const t=$("toast");t.textContent=m;t.classList.add("show");clearTimeout(toastT);toastT=setTimeout(()=>t.classList.remove("show"),2600);}
function esc(s){return String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));}
function stateClass(r){if(!r.picked)return"";if(r.status!=="connected")return"offline";const s=(r.state||"").toLowerCase();if(s==="playing")return"playing";if(s==="buffering")return"buffering";return"";}
function buildCards(list){
  const main=$("cards");main.innerHTML="";
  if(!list.length){main.innerHTML='<div class="empty">No TVs found yet.<br>Make sure a TV is on and on the same WiFi.<br>The box re-scans every 5 minutes.</div>';return;}
  list.forEach(r=>{
    const c=document.createElement("section");c.className="card";c.dataset.name=r.name;
    c.innerHTML='<div class="cardtop"><div class="dot"></div><div class="name"><b>'+esc(r.name)+'</b><span class="meta"></span></div><div class="pill"></div><div class="skips"><b></b><span></span></div></div>'
      +'<div class="controls">'
      +'<button class="ctl watch" role="switch" aria-checked="'+(r.picked?"true":"false")+'" aria-label="Watch '+esc(r.name)+'"><span class="sw"></span><label>Watch</label></button>'
      +'<button class="ctl mute" role="switch" aria-checked="'+(r.muteOn?"true":"false")+'" aria-label="Mute ads on '+esc(r.name)+'"><span class="sw"></span><label>Mute</label></button>'
      +'<button class="skipbtn">Skip now</button></div><div class="diag"></div>';
    c.querySelector(".watch").onclick=e=>toggle(r.name,"/pick","picked",e.currentTarget);
    c.querySelector(".mute").onclick=e=>toggle(r.name,"/mutetv","muteOn",e.currentTarget);
    c.querySelector(".skipbtn").onclick=e=>skipNow(r.name,e.currentTarget);
    main.appendChild(c);
  });
}
function render(d){
  document.body.dataset.count=d.receivers.length;
  $("sub").textContent=d.version+" \u00b7 up "+d.uptime+" \u00b7 "+d.ssid+" \u00b7 "+d.ip;
  $("total").textContent=d.totalSkips;
  const s=d.receivers.map(r=>r.name).join("|");
  if(s!==sig){sig=s;buildCards(d.receivers);}
  d.receivers.forEach(r=>{
    const c=document.querySelector('.card[data-name="'+CSS.escape(r.name)+'"]');if(!c)return;
    const cls=stateClass(r);
    c.classList.toggle("dim",!r.picked);
    c.querySelector(".dot").className="dot "+cls;
    c.querySelector(".meta").textContent=(r.fullIp||("."+r.ip))+" \u00b7 "+(!r.picked?"not watched":r.status)+(r.lastSkip?" \u00b7 last skip "+r.lastSkip:"");
    const diag=c.querySelector(".diag");
    const showDiag=r.picked&&r.status!=="connected";
    diag.className="diag"+(showDiag?" show":"");
    if(showDiag){const age=r.mdnsAgeSec<0?"mDNS never seen":"mDNS "+Math.floor(r.mdnsAgeSec/60)+" min ago";diag.textContent=age+" \u00b7 TCP 8009 "+r.tcpProbe+(r.tlsError?" \u00b7 TLS "+r.tlsError:"")+" \u00b7 Heal: "+r.healBlock;}
    const pill=c.querySelector(".pill");
    const ad=r.inBreak&&r.picked&&r.status==="connected";
    pill.textContent=ad?"ad":(r.picked?r.state:"off");
    pill.className="pill "+(ad?"ad":cls);
    c.querySelector(".skips b").textContent=r.skips;
    c.querySelector(".skips span").textContent=r.skips===1?"skip":"skips";
    syncSwitch(c.querySelector(".watch"),r.name+"picked",r.picked);
    syncSwitch(c.querySelector(".mute"),r.name+"muteOn",r.muteOn);
  });
}
function syncSwitch(el,key,val){
  if(pending[key]&&Date.now()-pending[key]<2500&&el.hasAttribute("aria-checked"))return;
  el.setAttribute("aria-checked",val?"true":"false");
}
async function post(path,name,on){
  const body=new URLSearchParams({name:name});if(on)body.set("on","1");
  const res=await fetch(path,{method:"POST",body:body});
  let j={};try{j=await res.json();}catch(e){}
  if(!res.ok||j.ok===false)throw new Error(j.error||j.message||("Request failed ("+res.status+")"));
  return j;
}
async function toggle(name,path,field,el){
  if(el.dataset.busy)return;
  el.dataset.busy="1";
  const on=el.getAttribute("aria-checked")!=="true";
  el.setAttribute("aria-checked",on?"true":"false");
  pending[name+field]=Date.now();
  try{await post(path,name,on);pending[name+field]=Date.now();refreshSoon();}
  catch(e){el.setAttribute("aria-checked",on?"false":"true");toast(e.message);}
  delete el.dataset.busy;
}
async function skipNow(name,btn){
  if(btn.disabled)return;
  btn.disabled=true;const old=btn.textContent;btn.textContent="Sending\u2026";
  try{const j=await post("/skipnow",name,false);btn.textContent=j.sent===false?old:"Sent \u2713";if(j.message)toast(j.message);refreshSoon();}
  catch(e){toast(e.message);}
  setTimeout(()=>{btn.disabled=false;btn.textContent=old;},900);
}

let timer=null;
async function refresh(){
  try{
    const res=await fetch("/status.json",{cache:"no-store"});
    if(!res.ok)throw new Error(res.status);
    render(await res.json());
    $("conn").classList.remove("bad");
  }catch(e){$("conn").classList.add("bad");}
  clearTimeout(timer);timer=setTimeout(refresh,1500);
}
function refreshSoon(){clearTimeout(timer);timer=setTimeout(refresh,350);}
refresh();
</script></body></html>)SBHTML";

String jsonEsc(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (int i = 0; i < (int)s.length();) {
    uint8_t c = (uint8_t)s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += (char)c; i++; }
    else if (c == '\n') { out += "\\n"; i++; }
    else if (c == '\r') { out += "\\r"; i++; }
    else if (c == '\t') { out += "\\t"; i++; }
    else if (c < 0x20) { i++; }
    else if (c < 0x80) { out += (char)c; i++; }
    else {
      int extra = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
      bool valid = extra > 0 && i + extra < (int)s.length();
      for (int k = 1; valid && k <= extra; k++) {
        valid = ((uint8_t)s[i + k] & 0xC0) == 0x80;
      }
      if (valid) {
        for (int k = 0; k <= extra; k++) out += s[i + k];
        i += extra + 1;
      } else {
        out += '?';
        i++;
      }
    }
  }
  return out;
}

String diagJsonFields(Receiver& r, unsigned long now) {
  String d;
  d.reserve(384);
  d += ",\"fullIp\":\"" + r.ip.toString() + "\"";
  d += ",\"castId\":\"" + jsonEsc(r.castId) + "\"";
  d += ",\"mdnsAgeSec\":" + String(r.lastSeenMs ? (long)((now - r.lastSeenMs) / 1000UL) : -1L);
  d += ",\"outageMin\":" + String(r.outageStartMs ? (now - r.outageStartMs) / 60000UL : 0UL);
  d += ",\"outageAttempts\":" + String(r.outageAttempts);
  d += ",\"everConnected\":" + String(r.everConnected ? "true" : "false");
  d += ",\"healPending\":" + String(isHealPending(r.name) ? "true" : "false");
  d += ",\"healBlock\":\"" + jsonEsc(healBlockReason(r, now)) + "\"";
  d += ",\"tcpProbe\":\"" + String(r.lastTcp) + "\"";
  d += ",\"tcpAgeSec\":" + String(r.lastTcpMs ? (long)((now - r.lastTcpMs) / 1000UL) : -1L);
  d += ",\"tlsError\":\"" + jsonEsc(String(r.lastTlsErr)) + "\"";
  return d;
}

String receiverStateStr(Receiver& r) {
  if (!r.picked) return "off";
  if (r.connected && r.transportId.length() > 0 && r.lastState.length() > 0) return r.lastState;
  if (r.connected) return "idle";
  return "offline";
}

void handleRoot() {
  server.send_P(200, "text/html", DASHBOARD_HTML);
}

void handleStatusJson() {
  unsigned long totalSkips = totalSkipsNow();
  String j;
  j.reserve(2800);
  j = "{\"version\":\"" + String(FW_VERSION) + "\"";
  j += ",\"uptime\":\"" + uptimeStr(millis()) + "\"";
  j += ",\"ssid\":\"" + jsonEsc(savedSsid) + "\"";
  j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"heap\":" + String(ESP.getFreeHeap());
  j += ",\"totalSkips\":" + String(totalSkips);
  j += ",\"receivers\":[";
  for (int i = 0; i < receiverCount; i++) {
    Receiver& r = receivers[i];
    if (i > 0) j += ",";
    j += "{\"name\":\"" + jsonEsc(r.name) + "\"";
    j += ",\"ip\":" + String(r.ip[3]);
    j += ",\"status\":\"" + String(!r.picked ? "not watched" : (r.connected ? "connected" : "offline")) + "\"";
    j += ",\"state\":\"" + jsonEsc(receiverStateStr(r)) + "\"";
    j += ",\"skips\":" + String(r.skips);
    j += ",\"lastSkip\":\"" + jsonEsc(r.lastSkipMs ? agoStr(r.lastSkipMs) : String("")) + "\"";
    j += ",\"picked\":" + String(r.picked ? "true" : "false");
    j += ",\"muteOn\":" + String(r.muteOn ? "true" : "false");
    j += ",\"inBreak\":" + String(r.inBreak ? "true" : "false");
    j += diagJsonFields(r, millis());
    j += "}";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

const char STATS_HTML[] PROGMEM = R"SBSTATS(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><meta name="theme-color" content="#111217"><title>SkipBox Statistics</title><style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:#111217;color:#d8d9da;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;padding:10px}
.wrap{max-width:1100px;margin:0 auto}
header{display:flex;align-items:baseline;gap:12px;flex-wrap:wrap;padding:4px 2px 12px}
header h1{font-size:20px;font-weight:600;color:#f2f3f5;margin:0}
header .sub{font-size:12px;color:#8e8e9e}
header a{margin-left:auto;color:#5794f2;text-decoration:none;font-size:13px;font-weight:600}
.conn{width:9px;height:9px;border-radius:50%;background:#73bf69;box-shadow:0 0 8px #73bf69;align-self:center}
.conn.bad{background:#f2495c;box-shadow:0 0 8px #f2495c}
.grid{display:grid;grid-template-columns:repeat(12,1fr);gap:10px}
.panel{background:#181b1f;border:1px solid #24272e;border-radius:4px;padding:12px 14px;min-width:0}
.panel h2{font-size:12px;font-weight:500;letter-spacing:.06em;text-transform:uppercase;color:#9fa7b3;margin:0 0 10px}
.span3{grid-column:span 3}.span4{grid-column:span 4}.span6{grid-column:span 6}.span8{grid-column:span 8}.span12{grid-column:span 12}
@media (max-width:700px){.span3{grid-column:span 6}.span4,.span6,.span8{grid-column:span 12}}
.stat .num{font-size:34px;font-weight:600;line-height:1.05;font-variant-numeric:tabular-nums}
.stat .lbl{font-size:12px;color:#8e8e9e;margin-top:2px}
.green{color:#73bf69}.yellow{color:#fade2a}.blue{color:#5794f2}.orange{color:#ff9830}.purple{color:#b877d9}.red{color:#f2495c}
.bars{display:flex;align-items:flex-end;gap:10px;height:140px;padding-top:18px}
.bar-col{flex:1;display:flex;flex-direction:column;align-items:center;height:100%;justify-content:flex-end;min-width:0}
.bar-val{font-size:12px;margin-bottom:4px;font-variant-numeric:tabular-nums}
.bar{width:100%;max-width:54px;border-radius:3px 3px 0 0;min-height:2px}
.bar-lbl{font-size:11px;color:#8e8e9e;margin-top:6px;text-align:center}
.hrow{display:grid;grid-template-columns:118px 1fr 52px;align-items:center;gap:10px;margin:12px 0;font-size:13px}
.htrack{background:#24272e;border-radius:3px;height:18px;overflow:hidden}
.hfill{height:100%;border-radius:3px}
.hval{text-align:right;font-weight:600;font-variant-numeric:tabular-nums}
.note{font-size:11px;color:#6e7681;margin-top:8px;line-height:1.5}
.log{font-family:ui-monospace,"SF Mono",Menlo,Consolas,monospace;font-size:11.5px;line-height:1.65;max-height:320px;overflow-y:auto;overflow-x:hidden;white-space:normal;overflow-wrap:anywhere;word-break:break-word}
.log div{overflow-wrap:anywhere;word-break:break-word}
.log div:first-child{color:#f2f3f5}
svg{width:100%;height:auto;display:block}
.axis{font-size:10px;fill:#6e7681}
.tvhead{display:flex;align-items:baseline;gap:10px;flex-wrap:wrap;margin-bottom:8px}
.tvhead b{font-size:16px;color:#f2f3f5}
.tvhead .model{font-size:12px;color:#8e8e9e}
.tvhead .state{margin-left:auto;font-size:11px;font-weight:700;letter-spacing:.08em;text-transform:uppercase;color:#9fa7b3}
.kv{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin:10px 0}
@media (max-width:700px){.kv{grid-template-columns:repeat(2,1fr)}}
.kv div{background:#111217;border:1px solid #24272e;border-radius:4px;padding:8px 10px}
.kv b{display:block;font-size:18px;font-variant-numeric:tabular-nums}
.kv span{font-size:10.5px;color:#8e8e9e;text-transform:uppercase;letter-spacing:.05em}
.mini{display:flex;align-items:flex-end;gap:6px;height:74px;padding-top:14px}
.legend{font-size:11px;color:#8e8e9e;margin-top:6px}
.legend i{display:inline-block;width:10px;height:10px;border-radius:2px;margin:0 4px 0 10px;vertical-align:-1px}
.legend i:first-child{margin-left:0}
</style></head><body>
<div class="wrap">
<header><h1>SkipBox Statistics</h1><span class="sub" id="sub">loading…</span><span class="conn" id="conn"></span><a href="/">← Dashboard</a></header>
<div class="grid">
<div class="panel stat span3"><h2>SKIP_AD sends</h2><div class="num green" id="stSkips">–</div><div class="lbl">all paths, lifetime (saved hourly)</div></div>
<div class="panel stat span3"><h2>Ad episodes</h2><div class="num blue" id="stEpisodes">–</div><div class="lbl">buffering breaks ended</div></div>
<div class="panel stat span3"><h2>Confirmed skips</h2><div class="num yellow" id="stConfirmed">–</div><div class="lbl">episodes ended &lt;12s after sends</div></div>
<div class="panel stat span3"><h2>Time saved (est.)</h2><div class="num purple" id="stSaved">–</div><div class="lbl">confirmed × 20s assumed remainder</div></div>
<div class="panel stat span3"><h2>Free heap</h2><div class="num orange" id="stHeap">–</div><div class="lbl">total free</div></div>
<div class="panel stat span3"><h2>Largest block</h2><div class="num orange" id="stLargest">–</div><div class="lbl">biggest single piece — TLS needs this</div></div>
<div class="panel stat span3"><h2>WiFi signal</h2><div class="num blue" id="stRssi">–</div><div class="lbl">dBm, closer to 0 is stronger</div></div>
<div class="panel stat span3"><h2>First-try kills</h2><div class="num yellow" id="stFirst">–</div><div class="lbl">episodes ended after 1 try</div></div>
<div class="panel span12"><h2>Per TV</h2><div id="tvPanels"></div></div>
<div class="panel span6"><h2>Tries per ad episode — all TVs</h2><div class="bars" id="triesBars"></div><div class="note">0 tries = break ended before a send was needed. 5+ includes slow-retry long ads.</div></div>
<div class="panel span6"><h2>Episode duration — all TVs</h2><div class="bars" id="durBars"></div><div class="note">How long each buffering episode held the screen, detection to end.</div></div>
<div class="panel span8"><h2>Skips &amp; episodes per hour — last 24 h</h2><div id="hourChart"></div><div class="legend"><i style="background:#5794f2"></i>SKIP_AD sends<i style="background:#73bf69"></i>episodes</div><div class="note" id="hourNote"></div></div>
<div class="panel span4"><h2>Heap — last 24 h</h2><div id="heapChart"></div><div class="legend"><i style="background:#73bf69"></i>free heap<i style="background:#ff9830"></i>largest block</div><div class="note">Largest block shrinking while free heap holds = fragmentation.</div></div>
<div class="panel span12"><h2>Self-heal reboots</h2><div id="healInfo" class="note" style="font-size:13px;color:#d8d9da;margin-top:0">–</div><div class="note">Two tiers, both need a watched TV announcing via mDNS (seen within 10 min), connected at least once since boot, and no heal already latched for that TV. Fast tier: unreachable 60+ min with largest block under 12 KB. Long tier: unreachable 60+ min with 50+ failed attempts, whatever the heap looks like. A TV that is off or unplugged is not announcing and never triggers it. After a heal reboot the latch stays until that TV reconnects, so it cannot reboot-loop. Heal never fires on stale evidence: re-watching a TV restarts its outage clock, and after an IP move or WiFi return a fresh failed attempt is required first. Counters are saved hourly and survive reboots; hourly charts restart each boot.</div></div>
<div class="panel span12"><h2>Log — last 40 lines</h2><div class="log" id="loglines"></div></div>
</div>
</div>
<script>
const $=id=>document.getElementById(id);
function esc(s){return String(s).replace(/[&<>"]/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]));}
const TRY_COLORS=["#8e8e9e","#73bf69","#fade2a","#ff9830","#ff780a","#f2495c"];
const DUR_LBL=["0–3s","3–6s","6–10s","10–16s","16–31s","31s+"];
function bars(el,vals,labels,colors,cls){
  const mx=Math.max.apply(null,vals.concat([1]));
  el.innerHTML=vals.map((v,i)=>'<div class="bar-col"><div class="bar-val">'+v+'</div><div class="bar" style="height:'+Math.max(2,100*v/mx)+'%;background:'+colors[i%colors.length]+'"></div><div class="bar-lbl">'+labels[i]+'</div></div>').join("");
}
function lineChart(el,series,partial){
  const n=Math.max.apply(null,series.map(s=>s.vals.length).concat([0]));
  if(!n){el.innerHTML='<div class="note">Collecting data — first point lands after the first hour.</div>';return;}
  const W=720,H=200,L=44,R=8,T=14,B=26;
  let max=1,min=0;
  series.forEach(s=>{s.vals.forEach(v=>{if(v>max)max=v;});});
  if(series[0].kb){min=Math.floor(Math.min.apply(null,series[0].vals.concat(series[1]?series[1].vals:[]))*0.85);if(min<0)min=0;}
  if(max===min)max=min+1;
  const X=i=>L+(W-L-R)*(n===1?0.5:i/(n-1));
  const Y=v=>T+(H-T-B)*(1-(v-min)/(max-min));
  let g="";
  for(let k=0;k<=3;k++){const v=min+(max-min)*k/3,y=Y(v);g+='<line x1="'+L+'" y1="'+y+'" x2="'+(W-R)+'" y2="'+y+'" stroke="#24272e"/><text class="axis" x="2" y="'+(y+3)+'">'+Math.round(v)+'</text>';}
  series.forEach(s=>{
    if(!s.vals.length)return;
    const pts=s.vals.map((v,i)=>X(i).toFixed(1)+","+Y(v).toFixed(1)).join(" ");
    g+='<polyline points="'+pts+'" fill="none" stroke="'+s.color+'" stroke-width="2"/>';
    if(partial&&s.vals.length>1)g+='<circle cx="'+X(s.vals.length-1)+'" cy="'+Y(s.vals[s.vals.length-1])+'" r="4" fill="#111217" stroke="'+s.color+'" stroke-width="2"/>';
    if(s.vals.length===1)g+='<circle cx="'+X(0)+'" cy="'+Y(s.vals[0])+'" r="4" fill="'+s.color+'"/>';
  });
  const xl=n>1?'<text class="axis" x="'+L+'" y="'+(H-6)+'">'+(n-1)+'h ago</text><text class="axis" x="'+(W-R-24)+'" y="'+(H-6)+'">now</text>':"";
  el.innerHTML='<svg viewBox="0 0 '+W+' '+H+'">'+g+xl+'</svg>';
}
function fmtSaved(sec){
  if(sec<60)return sec+"s";
  if(sec<3600)return Math.round(sec/60)+" min";
  return (sec/3600).toFixed(1)+" h";
}
function tvPanel(r){
  const avg=r.episodes?(r.episodeMs/1000/r.episodes).toFixed(1)+"s":"–";
  const rate=r.episodes?Math.round(100*r.confirmed/r.episodes)+"%":"–";
  const cap=r.hasBreak?"breakStatus + buffering":"buffering only";
  let h='<div class="tvhead"><b>'+esc(r.name)+'</b><span class="model">'+esc(r.model||"model unknown")+' · '+cap+'</span><span class="state">'+esc(r.state)+'</span></div>';
  h+='<div class="kv">'
    +'<div><b>'+r.skips+'</b><span>sends total</span></div>'
    +'<div><b>'+r.breakSends+' / '+r.bufferSends+'</b><span>break / buffering sends</span></div>'
    +'<div><b>'+r.episodes+'</b><span>episodes</span></div>'
    +'<div><b>'+r.confirmed+' ('+rate+')</b><span>confirmed &lt;12s</span></div>'
    +'<div><b>'+avg+'</b><span>avg ad seconds</span></div>'
    +'<div><b>'+r.breakConfirmed+'</b><span>break clip cleared ≤3s</span></div>'
    +'<div><b>'+r.connectFailures+' / '+r.connectAttempts+'</b><span>connect fails / tries</span></div>'
    +'<div><b>'+r.connectedPct+'%</b><span>connected time</span></div>'
    +'</div>';
  const age=r.mdnsAgeSec<0?"mDNS never seen":"mDNS "+Math.floor(r.mdnsAgeSec/60)+" min ago";
  h+='<div class="note" style="font-size:12.5px;color:#d8d9da">'+esc(r.fullIp||"")+' · '+age+' · outage '+r.outageMin+' min, '+r.outageAttempts+' attempts · TCP 8009 '+esc(r.tcpProbe)+(r.tlsError?' · TLS '+esc(r.tlsError):'')+'<br>Heal: '+esc(r.healBlock)+'</div>';
  h+='<div class="mini" id="mini-'+esc(r.name)+'"></div><div class="note">Tries per episode on this TV: 0, 1, 2, 3, 4, 5+.</div>';
  return h;
}
let lastLog="";
function render(d){
  $("sub").textContent=d.version+" · up "+d.uptime+" · "+d.ssid+" · "+d.ip;
  $("stSkips").textContent=d.totalSkips;
  $("stEpisodes").textContent=d.episodes;
  $("stConfirmed").textContent=d.confirmed;
  $("stSaved").textContent=fmtSaved(d.timeSavedSec);
  $("stHeap").textContent=Math.round(d.heap/1024)+" KB";
  $("stLargest").textContent=Math.round(d.largest/1024)+" KB";
  $("stRssi").textContent=d.rssi;
  $("stFirst").textContent=d.episodes?Math.round(100*d.tries[1]/d.episodes)+"%":"–";
  $("healInfo").textContent="Count: "+(d.healCount||0)+(d.healInfo?" · Last: "+d.healInfo:"")+(d.healPending?" · Waiting for reconnect: "+d.healPending:"");
  $("tvPanels").innerHTML=d.receivers.map(tvPanel).join("");
  d.receivers.forEach(r=>{
    const el=document.getElementById("mini-"+r.name);
    if(el)bars(el,r.tries,["0","1","2","3","4","5+"],TRY_COLORS);
  });
  bars($("triesBars"),d.tries,["0 tries","1 try","2 tries","3 tries","4 tries","5+ tries"],TRY_COLORS);
  bars($("durBars"),d.durHist,DUR_LBL,TRY_COLORS);
  lineChart($("hourChart"),[
    {vals:d.hourly.concat([d.partial]),color:"#5794f2"},
    {vals:d.episodesHourly.concat([d.partialEpisodes]),color:"#73bf69"}
  ],true);
  const peak=d.hourly.length?Math.max.apply(null,d.hourly):0;
  $("hourNote").textContent="Hollow dots = current hour so far ("+d.partial+" sends, "+d.partialEpisodes+" episodes, "+d.partialMins+" min in)."+(peak?" Peak full hour: "+peak+" sends.":"");
  lineChart($("heapChart"),[
    {vals:d.heapHist,color:"#73bf69",kb:true},
    {vals:d.largestHist,color:"#ff9830",kb:true}
  ],false);
  const joined=d.log.join("\n");
  if(joined!==lastLog){
    lastLog=joined;
    const el=$("loglines"),st=el.scrollTop;
    el.innerHTML=d.log.map(l=>"<div>"+esc(l)+"</div>").join("");
    el.scrollTop=st;
  }
}
let timer=null;
async function refresh(){
  try{
    const res=await fetch("/stats.json",{cache:"no-store"});
    if(!res.ok)throw new Error(res.status);
    render(await res.json());
    $("conn").classList.remove("bad");
  }catch(e){$("conn").classList.add("bad");}
  clearTimeout(timer);timer=setTimeout(refresh,5000);
}
refresh();
</script></body></html>)SBSTATS";

void handleStats() {
  server.send_P(200, "text/html", STATS_HTML);
}

void handleStatsJson() {
  unsigned long episodes = 0;
  for (int t = 0; t < 6; t++) episodes += triesHist[t];
  unsigned long confirmed = 0;
  for (int i = 0; i < receiverCount; i++) confirmed += receivers[i].confirmedSkips;
  unsigned long nowMs = millis();
  String healPending = healNamesStr;
  healPending.replace("\n", ", ");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  String j;
  j.reserve(640);
  j = "{\"version\":\"" + String(FW_VERSION) + "\"";
  j += ",\"uptime\":\"" + uptimeStr(nowMs) + "\"";
  j += ",\"ssid\":\"" + jsonEsc(savedSsid) + "\"";
  j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"heap\":" + String(ESP.getFreeHeap());
  j += ",\"largest\":" + String(ESP.getMaxAllocHeap());
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"totalSkips\":" + String(totalSkipsNow());
  j += ",\"episodes\":" + String(episodes);
  j += ",\"confirmed\":" + String(confirmed);
  j += ",\"timeSavedSec\":" + String(confirmed * 20UL);
  j += ",\"healCount\":" + String(healCount);
  j += ",\"healInfo\":\"" + jsonEsc(healInfoStr) + "\"";
  j += ",\"healPending\":\"" + jsonEsc(healPending) + "\"";
  j += ",\"tries\":[";
  for (int t = 0; t < 6; t++) {
    if (t > 0) j += ",";
    j += String(triesHist[t]);
  }
  j += "],\"durHist\":[";
  for (int t = 0; t < 6; t++) {
    if (t > 0) j += ",";
    j += String(durHist[t]);
  }
  j += "],\"receivers\":[";
  server.sendContent(j);
  for (int i = 0; i < receiverCount; i++) {
    Receiver& r = receivers[i];
    unsigned long connectedMs = r.connectedMsTotal
      + (r.connected && r.connectedSinceMs > 0 ? nowMs - r.connectedSinceMs : 0);
    unsigned long seenMs = r.seenSinceMs > 0 && nowMs > r.seenSinceMs
      ? nowMs - r.seenSinceMs : 1;
    String c;
    c.reserve(1024);
    if (i > 0) c += ",";
    c += "{\"name\":\"" + jsonEsc(r.name) + "\"";
    c += ",\"model\":\"" + jsonEsc(r.model) + "\"";
    c += ",\"skips\":" + String(r.skips);
    c += ",\"breakSends\":" + String(r.breakSends);
    c += ",\"bufferSends\":" + String(r.bufferSends);
    c += ",\"manualSends\":" + String(r.manualSends);
    c += ",\"episodes\":" + String(r.episodes);
    c += ",\"confirmed\":" + String(r.confirmedSkips);
    c += ",\"breakConfirmed\":" + String(r.breakConfirmed);
    c += ",\"episodeMs\":" + String(r.episodeMsTotal);
    c += ",\"connectAttempts\":" + String(r.connectAttempts);
    c += ",\"connectFailures\":" + String(r.connectFailures);
    c += ",\"connectedPct\":" + String((unsigned long)((uint64_t)connectedMs * 100ULL / seenMs));
    c += ",\"hasBreak\":" + String(r.hasBreak ? "true" : "false");
    c += ",\"tries\":[";
    for (int t = 0; t < 6; t++) {
      if (t > 0) c += ",";
      c += String(r.triesHistR[t]);
    }
    c += "]";
    c += ",\"state\":\"" + jsonEsc(receiverStateStr(r)) + "\"";
    c += ",\"picked\":" + String(r.picked ? "true" : "false");
    c += diagJsonFields(r, nowMs);
    c += "}";
    server.sendContent(c);
  }
  String a;
  a.reserve(512);
  a = "],\"hourly\":[";
  for (int i = 0; i < histCount; i++) {
    int idx = histHead - histCount + i;
    while (idx < 0) idx += HIST_HOURS;
    if (i > 0) a += ",";
    a += String(histSkips[idx]);
  }
  a += "],\"episodesHourly\":[";
  for (int i = 0; i < histCount; i++) {
    int idx = histHead - histCount + i;
    while (idx < 0) idx += HIST_HOURS;
    if (i > 0) a += ",";
    a += String(histEpisodes[idx]);
  }
  a += "],\"heapHist\":[";
  for (int i = 0; i < histCount; i++) {
    int idx = histHead - histCount + i;
    while (idx < 0) idx += HIST_HOURS;
    if (i > 0) a += ",";
    a += String(histHeapKB[idx]);
  }
  a += "],\"largestHist\":[";
  for (int i = 0; i < histCount; i++) {
    int idx = histHead - histCount + i;
    while (idx < 0) idx += HIST_HOURS;
    if (i > 0) a += ",";
    a += String(histLargestKB[idx]);
  }
  a += "],\"partial\":" + String(totalSkipsNow() - histHourStartSkips);
  a += ",\"partialEpisodes\":" + String(totalEpisodesNow() - histHourStartEpisodes);
  a += ",\"partialMins\":" + String((nowMs - histHourStartMs) / 60000);
  a += ",\"log\":[";
  server.sendContent(a);
  for (int i = 0; i < logCount; i++) {
    int idx = logHead - 1 - i;
    while (idx < 0) idx += LOG_LINES;
    String line;
    line.reserve(logBuf[idx].length() + 8);
    if (i > 0) line += ",";
    line += "\"";
    line += jsonEsc(logBuf[idx]);
    line += "\"";
    server.sendContent(line);
  }
  server.sendContent("]}");
}

void handlePick() {
  String name = server.arg("name");
  bool on = server.hasArg("on");
  bool found = false;
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    found = true;
    if (on && !r.picked && pickedCount() >= MAX_PICKED) {

      server.send(400, "application/json", "{\"ok\":false,\"error\":\"This box can watch up to " + String(MAX_PICKED) + " TVs at once. Turn Watch off for one first.\"}");
      return;
    }
    if (on && !r.picked) {
      // Watching again: outage evidence from before it was unticked is
      // stale - the heal clock restarts from the next failed attempt.
      r.outageStartMs = 0;
      r.outageAttempts = 0;
      r.healNeedsFreshFail = false;
    }
    r.picked = on;
    setSkipped(name, !on);
    if (!on) {

      noteDisconnected(r);
      r.connected = false;
      r.transportId = "";
      r.inBreak = false;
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
  if (!found) {
    server.send(404, "application/json", "{\"ok\":false,\"message\":\"TV not found.\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleMuteTv() {
  String name = server.arg("name");
  bool on = server.hasArg("on");
  bool found = false;
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    found = true;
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
  if (!found) {
    server.send(404, "application/json", "{\"ok\":false,\"message\":\"TV not found.\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleSkipNow() {
  String name = server.arg("name");
  for (int i = 0; i < receiverCount; i++) {
    if (receivers[i].name != name) continue;
    Receiver& r = receivers[i];
    if (!r.connected || r.transportId.length() == 0 || r.lastSession < 0) {
      logPrefix(r);
      Serial.println("Skip Now: TV idle — nothing to skip.");
      weblogR(r, "Skip Now: TV idle — nothing to skip.");
      server.send(200, "application/json", "{\"ok\":true,\"sent\":false,\"message\":\"TV is idle — nothing to skip.\"}");
      return;
    }
    if (sendCastTo(r, r.transportId, NS_MEDIA, skipAdJson(nextId(), r.lastSession))) {
      r.skips++;
      r.manualSends++;
      r.lastSkipMs = millis();
      logPrefix(r);
      Serial.print("Skip Now — sent SKIP_AD, total ");
      Serial.println(r.skips);
      weblogR(r, "Skip Now — sent SKIP_AD, total " + String(r.skips));
      server.send(200, "application/json", "{\"ok\":true,\"sent\":true}");
    } else {
      logPrefix(r);
      Serial.println("Skip Now: send failed — TV link down.");
      weblogR(r, "Skip Now: send failed — TV link down.");
      server.send(200, "application/json", "{\"ok\":false,\"sent\":false,\"message\":\"Send failed — TV link is down.\"}");
    }
    return;
  }
  server.send(404, "application/json", "{\"ok\":false,\"message\":\"TV not found.\"}");
}

void handleUpdatePage() {
  String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox — Update firmware</title><style>body{font-family:sans-serif;margin:16px}</style><script>function upStart(){var b=document.getElementById('upbtn');b.disabled=true;b.value='Uploading...';document.getElementById('upmsg').textContent='Uploading... please wait — do not close this page. The box reboots when it is done.';return true;}</script></head><body><h1>Update firmware (OTA)</h1><p>Upload a new SkipBox firmware file (.bin) — the one Arduino IDE exports with Sketch &gt; Export Compiled Binary. The box writes it to its spare app slot and reboots into it. Your WiFi, TV picks and mute settings are kept.</p><p>Only upload a SkipBox .bin built for this box. A wrong file is rejected and the box keeps running the current version.</p><form method=\"POST\" action=\"/update\" enctype=\"multipart/form-data\" onsubmit=\"return upStart()\"><p><input type=\"file\" name=\"firmware\" accept=\".bin\" required></p><p><input id=\"upbtn\" type=\"submit\" value=\"Upload &amp; update\"></p></form><p id=\"upmsg\"></p><p><a href=\"/\">Cancel — back to SkipBox</a></p></body></html>";
  server.send(200, "text/html", html);
}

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

void handleResetPage() {
  String html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SkipBox — Reset setup</title></head><body><h1>Reset setup?</h1><p>This wipes the saved WiFi password and TV choices and reboots the box into setup mode (the SkipBox-Setup hotspot). You will have to pick your WiFi again.</p><form method=\"POST\" action=\"/reset\"><input type=\"submit\" value=\"Yes, reset setup\"></form><p><a href=\"/\">Cancel — back to SkipBox</a></p></body></html>";
  server.send(200, "text/html", html);
}

void handleResetDo() {
  prefs.clear();
  server.send(200, "text/html", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>SkipBox</title></head><body><h1>Reset</h1><p>Setup wiped. Rebooting into the SkipBox-Setup hotspot…</p></body></html>");
  delay(1500);
  ESP.restart();
}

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

void handleCaptiveRedirect() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void startSetupMode() {
  setupMode = true;
  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(SETUP_AP_SSID);
  IPAddress apIP = WiFi.softAPIP();
  dnsServer.start(53, "*", apIP);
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
  server.on("/status.json", HTTP_GET, handleStatusJson);
  server.on("/stats", HTTP_GET, handleStats);
  server.on("/stats.json", HTTP_GET, handleStatsJson);
  server.on("/pick", HTTP_POST, handlePick);
  server.on("/mutetv", HTTP_POST, handleMuteTv);
  server.on("/skipnow", HTTP_POST, handleSkipNow);
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/update", HTTP_POST, handleUpdateReply, handleUpdateUpload);
  server.on("/reset", HTTP_GET, handleResetPage);
  server.on("/reset", HTTP_POST, handleResetDo);
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();
  Serial.println("[SkipBox] Status page at http://skipbox.local (or this IP).");
  lastMdnsMs = millis();
  lastSummaryMs = millis();
  mdnsRescan();
  histHourStartSkips = totalSkipsNow();
  histHourStartEpisodes = totalEpisodesNow();
  histHourStartMs = millis();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println(String("[SkipBox] ") + FW_VERSION);
  prefs.begin("skipbox", false);
  skippedStr = prefs.getString("skipped", "");
  muteYesStr = prefs.getString("muteyes", "");
  hasBrkStr = prefs.getString("hasbrk", "");
  healNamesStr = prefs.getString("healnames", "");
  healCount = prefs.getULong("healcount", 0);
  healInfoStr = prefs.getString("healinfo", "");
  savedSsid = prefs.getString("ssid", "");
  {
    int start = 0;
    while (start <= (int)healNamesStr.length() && healNamesStr.length() > 0) {
      int nl = healNamesStr.indexOf('\n', start);
      String line = (nl < 0) ? healNamesStr.substring(start) : healNamesStr.substring(start, nl);
      if (line.length() > 0) {
        weblog("Recovered via self-heal reboot (" + line + ") — waiting for reconnect.");
        Serial.print("[SkipBox] Self-heal reboot for ");
        Serial.println(line);
      }
      if (nl < 0) break;
      start = nl + 1;
    }
  }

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

    dnsServer.processNextRequest();
    server.handleClient();
    delay(10);
    return;
  }

  server.handleClient();
  if (WiFi.status() != WL_CONNECTED) {
    wifiWasDown = true;
    Serial.println("[SkipBox] WiFi lost — reconnecting...");
    WiFi.reconnect();
    delay(2000);
    return;
  }
  if (wifiWasDown) {
    wifiWasDown = false;
    // Failures from before the WiFi drop are stale evidence: each TV must
    // fail a fresh attempt now that WiFi is back before heal can fire.
    for (int i = 0; i < receiverCount; i++) receivers[i].healNeedsFreshFail = true;
    Serial.println("[SkipBox] WiFi back — fresh connect attempt required before self-heal.");
    weblog("WiFi back — fresh connect attempt required before self-heal.");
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
    if (!r.picked) continue;

    if (!r.connected) {
      maybeSelfHeal(r, now);
      if ((long)(now - r.nextRetryMs) >= 0) {
        if (castConnect(r)) {
          r.lastPollMs = now > POLL_INTERVAL_MS ? now - POLL_INTERVAL_MS + (unsigned long)i * 70UL : 0;
          r.lastPingMs = now;
        } else {
          r.failCount++;
          r.nextRetryMs = now + (r.failCount >= 3 ? 120000UL
                               : r.failCount == 2 ? 30000UL : 5000UL);
        }
      }
      continue;
    }

    if (now - r.lastPingMs >= PING_INTERVAL_MS) {
      r.lastPingMs = now;
      if (!sendCastTo(r, RECEIVER_ID, NS_HEARTBEAT, pingJson())) {
        dropReceiver(r, "PING failed");
        continue;
      }
    }

    if (now - r.lastRecvRefreshMs >= RECV_REFRESH_MS) {
      if (!refreshReceiverStatus(r)) {
        dropReceiver(r, "Receiver refresh failed");
        continue;
      }
    }

    if (now - r.lastPollMs >= POLL_INTERVAL_MS) {
      r.lastPollMs = now;
      if (r.transportId.length() > 0) {
        pollMedia(r);
        if (!r.client.connected()) {
          dropReceiver(r, "Cast link dropped");
        }
      }

    }

    if (r.connected && r.streamBad) {
      dropReceiver(r, "Cast stream desynced");
      continue;
    }
    if (r.connected && r.transportId.length() > 0 && r.mediaSeen && r.lastMediaMs > 0 &&
        millis() - r.lastMediaMs > 10000) {
      dropReceiver(r, "No media status for 10 s");
      continue;
    }
    if (r.connected && r.transportId.length() == 0 && r.lastRefreshOkMs > 0 &&
        millis() - r.lastRefreshOkMs > 45000) {
      dropReceiver(r, "No receiver status for 45 s");
      continue;
    }
    if (r.connected && r.transportId.length() == 0 && r.mutedByBox) {
      updateMute(r, false, millis());
    }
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

  bool hourRolled = false;
  while (now - histHourStartMs >= 3600000UL) {
    histSkips[histHead] = totalSkipsNow() - histHourStartSkips;
    histEpisodes[histHead] = totalEpisodesNow() - histHourStartEpisodes;
    histHeapKB[histHead] = ESP.getFreeHeap() / 1024;
    histLargestKB[histHead] = ESP.getMaxAllocHeap() / 1024;
    histHead = (histHead + 1) % HIST_HOURS;
    if (histCount < HIST_HOURS) histCount++;
    histHourStartSkips = totalSkipsNow();
    histHourStartEpisodes = totalEpisodesNow();
    histHourStartMs += 3600000UL;
    hourRolled = true;
  }
  if (hourRolled) persistCounters();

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
    Serial.print(" bytes, largest block: ");
    Serial.print(ESP.getMaxAllocHeap());
    Serial.println(" bytes");
  }

  delay(5);
}
