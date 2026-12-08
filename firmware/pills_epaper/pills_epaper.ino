// ESPill32 v1.1 - pill logger for Waveshare ESP32-S3-ePaper-1.54G (200x200, black/white/yellow/red).
//
//   PWR key   wakes the board. Waking IS the registration: a 1 s beep, then the wake is sent to your Google Sheet,
//             which decides which pill it counts for (schedule = the "Pills" tab) and the screen shows today's pills.
//   BOOT key  no function (there is no reset menu).
//   Setup     on first start, and after a reset: scan the QR on the screen to join the device's Wi-Fi, scan the second
//             QR to open its page, enter your Wi-Fi + the link to your sheet (the Apps Script "DEVICE LINK").
//
// No extra libraries needed (QR encoder is built in: qr_tiny.h). Core: arduino-esp32 >= 3.2.
// Uses the manufacturer's EPD_1in54g / GUI_Paint / es8311 files (from their sdAudio example).
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <time.h>
#include "driver/rtc_io.h"
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_random.h"
#include "esp_check.h"
#include "ESP_I2S.h"
#include "Wire.h"
#include "qr_tiny.h"
#include "config.h"
#include "EPD_1in54g.h"
#include "GUI_Paint.h"
#include "fonts.h"
#include "es8311.h"
#include "pills_logic.h"

#define PIN_BTN_BOOT    0    // BOOT key (top)
#define PIN_BTN_PWR     18   // PWR key (BAT_KEY)
#define PIN_VBAT_HOLD   17   // battery latch: must stay HIGH, also during deep sleep
#define PIN_EPD_PWR     6    // panel supply, active LOW (as in the manufacturer example)
// audio (from the manufacturer example)
#define I2C_SDA 47
#define I2C_SCL 48
#define I2S_MCK_PIN 14
#define I2S_BCK_PIN 15
#define I2S_LRCK_PIN 38
#define I2S_DOUT_PIN 45
#define I2S_DIN_PIN 16
#define PA_CTRL 46
#define PA_EN 42

#define IMG_BYTES       10000
#define MIN_VALID_EPOCH 1700000000UL

// Beep on wake: BEEP_MS long, BEEP_HZ pitch, BEEP_AMPL (0..32767) and BEEP_VOLUME (0..100) = how loud.
#define BEEP_RATE   24000
#define BEEP_MS     1000
#define BEEP_HZ     1000
#define BEEP_AMPL   7500
#define BEEP_VOLUME 75
// After waking: how long a BOOT press still opens the menu, and how long PWR must be seen held at power-on.
#define PWR_DETECT_MS  600
// Power-off mode: after each use the battery latch (GPIO17) is released, so the board draws ~nothing until the
// PWR key powers it on again. On USB power the board cannot switch itself off and sleeps instead.
#ifndef POWER_OFF_BETWEEN_USES
#define POWER_OFF_BETWEEN_USES 1
#endif

static const char* TAG = "pills";
static UBYTE img[IMG_BYTES];     // 200x200 @ 2bpp, same layout as the driver's frame buffer (picture + status)
static UBYTE nextBuf[IMG_BYTES]; // the next picture (kept in flash, shown after the next confirmed registration)
static UBYTE base[IMG_BYTES];    // the plain picture, before the status strip is drawn on it
static bool fsOk = false;
static Preferences prefs;
static I2SClass i2s;
static uint32_t t0ms;
// One timestamped line per action on the Serial Monitor (115200 baud): "[ 1234] text"
#define LOG(...) do { Serial.printf("[%6lu] ", (unsigned long)(millis() - t0ms)); Serial.printf(__VA_ARGS__); Serial.println(); } while (0)
static int g_wifi = 0, g_sheetCode = 0, g_imgCode = 0;   // diagnostics shown on screen
static String g_sheetBody = "";
static bool g_sheetBad = false;      // the link answered with a web page / 401 / 404 = wrong link or access
static bool g_sheetGood = false;     // the sheet answered properly at least once this wake

struct Status {
  Cell cells[PL_MAX_CELLS];
  int n = 0;                    // pills known
  int result = PL_RES_NONE;     // what the sheet said about this wake
  int hit = -1;                 // index of the pill that was counted
  bool known = false;           // true once the sheet answered
  bool dup = false;
};

static String maskKey(String u) {            // never print the secret key in the log
  int k = u.indexOf("key=");
  if (k < 0) return u;
  int e = u.indexOf('&', k);
  return u.substring(0, k + 4) + "***" + (e < 0 ? String("") : u.substring(e));
}

// The Apps Script TEST link (ends in /dev) only works for the owner, never for the device.
static bool isDevLink(const String& l) { return l.indexOf("/dev?") >= 0 || l.endsWith("/dev"); }

static bool validTime() { return time(nullptr) > (time_t)MIN_VALID_EPOCH; }

// ---------- settings (kept in flash; filled in through the setup page) ----------
struct Settings { String ssid, pass, link; bool ok = false; bool builtin = false; };
static Settings cfg;

#define SETUP_EPOCH 5
static void loadSettings() {
  prefs.begin("cfg", false);
  // First start of this firmware generation: forget older saved Wi-Fi/sheet details so the setup QR codes come first.
  // (Raise SETUP_EPOCH only when you want every device to ask again.)
  if (prefs.getUInt("epoch", 0) != SETUP_EPOCH) {
    prefs.remove("ssid"); prefs.remove("pass"); prefs.remove("link");
    prefs.putUInt("epoch", SETUP_EPOCH);
  }
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.link = prefs.getString("link", "");
  bool noLegacy = prefs.getBool("noLegacy", false);
  prefs.end();
  if (isDevLink(cfg.link)) cfg.link = "";            // a saved test link can never work: forget it
  cfg.ok = cfg.ssid.length() && cfg.link.length();   // not set yet -> the setup QR screens appear
  if (cfg.ok && prefs.begin("cfg", false)) {          // the sheet link was rejected 3 wakes in a row: ask for it again
    if (prefs.getUInt("bad", 0) >= 3) { prefs.remove("link"); prefs.putUInt("bad", 0); cfg.link = ""; cfg.ok = false; }
    prefs.end();
  }
  // Nothing saved from the setup page: use the built-in values from config.h, if you filled them in.
  if (!cfg.ok && String(DEFAULT_WIFI_SSID).length() && String(DEFAULT_SHEET_URL).length()) {
    cfg.ssid = DEFAULT_WIFI_SSID;
    cfg.pass = DEFAULT_WIFI_PASS;
    cfg.link = String(DEFAULT_SHEET_URL) + "?key=" + DEFAULT_SHEET_KEY;
    cfg.ok = true;
    cfg.builtin = true;
  }
  // Testing: built-in values from config_local.h always win over anything saved from the setup page.
  if (FORCE_BUILTIN && String(DEFAULT_WIFI_SSID).length() && String(DEFAULT_SHEET_URL).length()) {
    cfg.ssid = DEFAULT_WIFI_SSID;
    cfg.pass = DEFAULT_WIFI_PASS;
    cfg.link = String(DEFAULT_SHEET_URL) + "?key=" + DEFAULT_SHEET_KEY;
    cfg.ok = true;
    cfg.builtin = true;
  }
  (void)noLegacy;
}

static void saveSettings(const String& ssid, const String& pass, const String& link) {
  prefs.begin("cfg", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.putString("link", link);
  prefs.putUInt("bad", 0);
  prefs.putBool("noLegacy", true);
  prefs.end();
}

static void resetSettings() {
  prefs.begin("cfg", false);
  prefs.clear();
  prefs.putBool("noLegacy", true);
  prefs.end();
  prefs.begin("pills", false);
  prefs.clear();                 // forget queued presses and pill names too
  prefs.end();
}

// Pill names are remembered so the first (instant) screen can show them before the sheet answers.
static void saveNames(const Status& st) {
  String s;
  for (int i = 0; i < st.n; i++) { if (i) s += '|'; s += st.cells[i].name; }
  prefs.begin("pills", false);
  prefs.putString("names", s);
  prefs.end();
}

static void loadNames(Status& st) {
  prefs.begin("pills", false);
  String s = prefs.getString("names", "");
  prefs.end();
  st.n = 0;
  int pos = 0;
  while (pos <= (int)s.length() && s.length() && st.n < PL_MAX_CELLS) {
    int e = s.indexOf('|', pos);
    if (e < 0) e = s.length();
    String nm = s.substring(pos, e);
    strlcpy(st.cells[st.n].name, nm.c_str(), sizeof(st.cells[st.n].name));
    strcpy(st.cells[st.n].time, "?");
    st.n++;
    pos = e + 1;
  }
}

// ---------- power / sleep ----------
static void releaseHolds() {
  const gpio_num_t pins[2] = {(gpio_num_t)PIN_VBAT_HOLD, (gpio_num_t)PIN_EPD_PWR};
  for (int i = 0; i < 2; i++) {
    gpio_set_direction(pins[i], GPIO_MODE_OUTPUT);
    gpio_set_level(pins[i], 1);        // preset digital level so the pad does not glitch
    rtc_gpio_hold_dis(pins[i]);
    rtc_gpio_deinit(pins[i]);
  }
}

static void holdHigh(gpio_num_t pin) {
  rtc_gpio_init(pin);
  rtc_gpio_set_direction(pin, RTC_GPIO_MODE_OUTPUT_ONLY);
  rtc_gpio_set_level(pin, 1);
  rtc_gpio_hold_en(pin);
}

static void enterSleep() {
  uint32_t t = millis();
  while ((!digitalRead(PIN_BTN_BOOT) || !digitalRead(PIN_BTN_PWR)) && millis() - t < 5000) delay(20);
  delay(50);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  holdHigh((gpio_num_t)PIN_VBAT_HOLD);   // keep the board powered on battery
  holdHigh((gpio_num_t)PIN_EPD_PWR);     // panel off (HIGH); the image stays on e-paper
  const uint64_t mask = (1ULL << PIN_BTN_BOOT) | (1ULL << PIN_BTN_PWR);
  esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_BOOT);
  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_BOOT);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_PWR);
  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_PWR);
  esp_deep_sleep_start();
}


// ---------- power ----------
// Full power-off (battery only). If USB keeps the board alive this returns after 3 s and the caller sleeps instead.
static void powerOff() {
  uint32_t t = millis();
  while ((!digitalRead(PIN_BTN_BOOT) || !digitalRead(PIN_BTN_PWR)) && millis() - t < 5000) delay(20);
  delay(50);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  digitalWrite(PIN_EPD_PWR, HIGH);     // panel supply off (the picture stays on e-paper)
  digitalWrite(PIN_VBAT_HOLD, LOW);    // release the battery latch -> power off
  delay(3000);
}

static void finish() {
  Serial.flush();
  if (DEBUG_WAIT_MS) delay(1000);   // let the last log lines reach the monitor before power-off
#if POWER_OFF_BETWEEN_USES
  powerOff();   // returns only when USB power keeps the board alive
#endif
  enterSleep();
}

// ---------- beep ----------
static bool codecInit() {
  es8311_handle_t h = es8311_create(I2C_NUM_0, ES8311_ADDRESS_0);
  if (!h) return false;
  const es8311_clock_config_t clk = {
    .mclk_inverted = false,
    .sclk_inverted = false,
    .mclk_from_mclk_pin = true,
    .mclk_frequency = BEEP_RATE * 256,
    .sample_frequency = BEEP_RATE
  };
  if (es8311_init(h, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) return false;
  es8311_voice_volume_set(h, BEEP_VOLUME, NULL);
  es8311_microphone_config(h, false);
  return true;
}

// "Okay" chirp: two quick rising notes (C6 then G6) with a soft attack and a gentle decay, ~0.35 s.
static void playNote(float hz, int ms, float decay) {
  const int total = (int)((long)BEEP_RATE * ms / 1000);
  const int attack = BEEP_RATE / 200;     // 5 ms
  const int chunk = 240;
  int16_t buf[chunk];
  int pos = 0;
  float ph = 0, dph = 2.0f * (float)PI * hz / BEEP_RATE;
  while (pos < total) {
    int n = (total - pos < chunk) ? (total - pos) : chunk;
    for (int i = 0; i < n; i++) {
      int k = pos + i;
      float env = expf(-decay * (float)k / total);                 // gentle decay
      if (k < attack) env *= (float)k / attack;
      if (k > total - attack) env *= (float)(total - k) / attack;  // no click at the end
      buf[i] = (int16_t)((sinf(ph) + 0.25f * sinf(2 * ph)) * 0.8f * BEEP_AMPL * env);   // a touch of 2nd harmonic = warmer
      ph += dph;
      if (ph > 2.0f * (float)PI) ph -= 2.0f * (float)PI;
    }
    i2s.write((uint8_t*)buf, n * 2);
    pos += n;
  }
}

static void beepOk() {
  Wire.begin(I2C_SDA, I2C_SCL);
  pinMode(PA_EN, OUTPUT);
  pinMode(PA_CTRL, OUTPUT);
  digitalWrite(PA_EN, LOW);
  digitalWrite(PA_CTRL, HIGH);
  bool ok = codecInit();
  if (ok) {
    i2s.setPins(I2S_BCK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN, I2S_DIN_PIN, I2S_MCK_PIN);
    ok = i2s.begin(I2S_MODE_STD, BEEP_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  }
  if (ok) {
    playNote(1046.5f, 110, 1.0f);   // C6
    playNote(1568.0f, 230, 2.5f);   // G6, rings out
    int16_t z[240]; memset(z, 0, sizeof(z));
    i2s.write((uint8_t*)z, sizeof(z));   // a little silence so the end is not cut off
    i2s.end();
  } else {
    ESP_LOGE(TAG, "beep: codec/I2S init failed");
  }
  digitalWrite(PA_CTRL, LOW);
}

// ---------- network ----------
static bool connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.ssid.c_str(), cfg.pass.length() ? cfg.pass.c_str() : nullptr);
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) delay(100);
  g_wifi = (int)WiFi.status();
  if (WiFi.status() == WL_CONNECTED) LOG("wifi: connected to \"%s\" ip=%s rssi=%d (%lu ms)", cfg.ssid.c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI(), (unsigned long)(millis() - t));
  else LOG("wifi: FAILED to join \"%s\" status=%d (3=no AP found/5=bad password/6=disconnected) after %lu ms", cfg.ssid.c_str(), g_wifi, (unsigned long)(millis() - t));
  return WiFi.status() == WL_CONNECTED;
}

static void syncTime() {
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  uint32_t t = millis();
  while (!validTime() && millis() - t < 6000) delay(100);
  if (validTime()) LOG("time: synced (epoch %lu)", (unsigned long)time(nullptr));
  else LOG("time: NTP sync FAILED");
}

// click == false: status only. Reply: OK;DUP=0;RES=0;P=AM,07:52|PM,-
static bool sendLog(bool click, uint32_t ts, Status& st) {
  WiFiClientSecure c;
  c.setInsecure();   // no cert pinning; the key travels inside TLS but the server is not verified
  HTTPClient http;
  String url = cfg.link;
  if (url.indexOf("v=2") < 0) url += (url.indexOf('?') >= 0) ? "&v=2" : "?v=2";
  if (click) {
    url += "&click=1";
    if (ts) url += String("&ts=") + String((unsigned long)ts);
  }
  LOG("sheet: GET %s", maskKey(url).c_str());
  if (!http.begin(c, url)) { LOG("sheet: bad link (http.begin failed)"); return false; }
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);   // Apps Script answers via a 302
  http.setTimeout(20000);
  int code = http.GET();
  String body = (code == 200) ? http.getString() : String("");
  http.end();
  g_sheetCode = code;
  g_sheetBody = body.substring(0, 8);
  if ((code == 200 && body.length() && body[0] == '<') || code == 401 || code == 403 || code == 404) g_sheetBad = true;
  LOG("sheet: HTTP %d, reply: %s", code, body.length() ? body.substring(0, 70).c_str() : "(empty or not 200)");
  Cell tmp[PL_MAX_CELLS];
  int res = PL_RES_NONE, hit = -1;
  int n = plParse(body.c_str(), tmp, PL_MAX_CELLS, &res, &hit);
  if (n < 0) { LOG("sheet: reply not understood -> NOT confirmed (is the link the /exec URL with ?key=...?)"); return false; }
  LOG("sheet: confirmed. result=%s pills=%d", res == PL_RES_COUNTED ? "COUNTED" : res == PL_RES_DUP ? "ALREADY TODAY" : res == PL_RES_OUT ? "OUTSIDE TIMES" : "status only", n);
  g_sheetGood = true;
  memcpy(st.cells, tmp, sizeof(tmp));
  st.n = n;
  st.result = res;
  st.hit = hit;
  st.dup = (res == PL_RES_DUP);
  st.known = true;
  return true;
}

// ---------- offline queue (presses made while Wi-Fi/sheet was unreachable) ----------
static String loadQueue() {
  prefs.begin("pills", false);
  String q = prefs.getString("q", "");
  prefs.end();
  return q;
}
static void saveQueue(const String& q) {
  prefs.begin("pills", false);
  prefs.putString("q", q);
  prefs.end();
}
static void enqueue(uint32_t ts) {
  String q = loadQueue();
  if (q.length() > 400) return;
  q += String((unsigned long)ts) + "\n";
  saveQueue(q);
  LOG("queue: saved wake %lu for later (offline)", (unsigned long)ts);
}
static void flushQueue(Status& st) {
  String q = loadQueue();
  if (!q.length()) return;
  LOG("queue: sending earlier unsent wakes");
  String left = "";
  int pos = 0;
  while (pos < (int)q.length()) {
    int nl = q.indexOf('\n', pos);
    if (nl < 0) nl = q.length();
    String line = q.substring(pos, nl);
    pos = nl + 1;
    int c = line.indexOf(',');   // old format "am,<ts>"; new format "<ts>"
    uint32_t ts = (uint32_t)line.substring(c + 1).toInt();
    if (ts < MIN_VALID_EPOCH) continue;
    if (!sendLog(true, ts, st)) left += line + "\n";
  }
  saveQueue(left);
}

static String localHHMM(uint32_t ts) {
  setenv("TZ", TZ_POSIX, 1);
  tzset();
  time_t t = ts;
  struct tm tmv;
  localtime_r(&t, &tmv);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  return String(buf);
}


// ---------- image ----------
static bool fetchImage(UBYTE* dst) {
  WiFiClientSecure c;
  c.setInsecure();
  HTTPClient http;
  String iurl = IMG_URL;
  if (String(IMG_KEY).length()) iurl += String("?key=") + IMG_KEY;   // the public server needs no key
  if (!http.begin(c, iurl)) return false;
  http.setTimeout(20000);
  int icode = http.GET();
  int isize = http.getSize();
  g_imgCode = (icode == 200 && isize != IMG_BYTES) ? 1000 + (isize < 0 ? 0 : isize % 1000) : icode;
  LOG("image: HTTP %d, size %d (expected %d)", icode, isize, IMG_BYTES);
  if (icode != 200 || isize != IMG_BYTES) { http.end(); return false; }
  WiFiClient* s = http.getStreamPtr();
  size_t got = 0;
  uint32_t t = millis();
  while (got < IMG_BYTES && millis() - t < 20000) {
    int n = s->readBytes(dst + got, IMG_BYTES - got);
    if (n > 0) got += n;
    else if (!http.connected()) break;
    else delay(10);
  }
  http.end();
  return got == IMG_BYTES;
}

// Two pictures live in flash: /cur.bin = the one on the panel now, /next.bin = the one that replaces it
// after the next registration that the sheet confirmed.
static bool loadImg(const char* path, UBYTE* dst) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  bool ok = (f.size() == IMG_BYTES) && (f.read(dst, IMG_BYTES) == IMG_BYTES);
  f.close();
  return ok;
}
static bool saveImg(const char* path, const UBYTE* src) {
  File f = LittleFS.open(path, "w");
  if (!f) return false;
  bool ok = f.write(src, IMG_BYTES) == IMG_BYTES;
  f.close();
  return ok;
}


// ---------- drawing ----------
static void newCanvas() {
  Paint_NewImage(img, EPD_1IN54G_WIDTH, EPD_1IN54G_HEIGHT, 0, EPD_1IN54G_WHITE);
  Paint_SetScale(4);
  Paint_SelectImage(img);
}

static void drawBanner(const String& banner, bool isError) {
  UWORD bg = isError ? EPD_1IN54G_RED : EPD_1IN54G_YELLOW;
  UWORD fg = isError ? EPD_1IN54G_WHITE : EPD_1IN54G_BLACK;
  Paint_DrawRectangle(0, 0, 199, 17, bg, DOT_PIXEL_1X1, DRAW_FILL_FULL);
  Paint_DrawString_EN(4, 3, banner.c_str(), &Font12, fg, bg);
}

// Today's pills along the bottom: name on top, time below; the pill counted by this wake is yellow.
static void drawStrip(const Status& st) {
  if (st.n <= 0) {
    Paint_DrawRectangle(0, 172, 199, 173, EPD_1IN54G_BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    Paint_DrawRectangle(0, 174, 199, 199, EPD_1IN54G_WHITE, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    Paint_DrawString_EN(4, 182, st.known ? "NO PILLS IN SHEET" : "SCHEDULE NOT LOADED YET", &Font12, EPD_1IN54G_BLACK, EPD_1IN54G_WHITE);
    return;
  }
  PlLayout L = plLayout(st.n);
  Paint_DrawRectangle(0, L.y0 - 2, 199, L.y0 - 1, EPD_1IN54G_BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
  for (int i = 0; i < st.n && i < PL_MAX_CELLS; i++) {
    int x, y, w;
    plCellPos(L, i, &x, &y, &w);
    UWORD bg = (st.result == PL_RES_COUNTED && i == st.hit) ? EPD_1IN54G_YELLOW : EPD_1IN54G_WHITE;
    Paint_DrawRectangle(x, y, x + w - 1, y + L.h - 1, bg, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    if (x > 0) Paint_DrawRectangle(x, y, x, y + L.h - 1, EPD_1IN54G_BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
    char nm[14];
    strlcpy(nm, st.cells[i].name, sizeof(nm));
    nm[plNameChars(w) < 13 ? plNameChars(w) : 13] = 0;
    Paint_DrawString_EN(x + 3, y + 2, nm, &Font12, EPD_1IN54G_BLACK, bg);
    const char* t = st.cells[i].time;
    String ts = (t[0] == '-') ? "--:--" : (t[0] == '?') ? "?:??" : String(t);
    Paint_DrawString_EN(x + 3, y + 15, ts.c_str(), &Font16, EPD_1IN54G_BLACK, bg);
  }
}

// base (the picture) + pills strip + banner -> img
static void drawScreen(const Status& st, const String& banner, bool bannerIsError) {
  memcpy(img, base, IMG_BYTES);
  newCanvas();                      // keep the downloaded picture; draw on top
  drawStrip(st);
  if (banner.length()) drawBanner(banner, bannerIsError);
}

// ---------- QR codes ----------
static QrTiny qrBuf;
static void drawQr(const char* text, int x0, int y0, int scale) {
  if (!qrTinyEncode(text, qrBuf)) return;
  for (int y = 0; y < QT_N; y++)
    for (int x = 0; x < QT_N; x++)
      if (qrBuf.m[y][x])
        // Waveshare's filled rectangle excludes the last row, so Yend is one past the module
        Paint_DrawRectangle(x0 + x * scale, y0 + y * scale, x0 + x * scale + scale - 1, y0 + y * scale + scale,
                            EPD_1IN54G_BLACK, DOT_PIXEL_1X1, DRAW_FILL_FULL);
}

static void showQrScreen(const char* head, const char* qrText, const char* footer) {
  newCanvas();
  Paint_Clear(EPD_1IN54G_WHITE);
  // No black bars next to the code: phone cameras need a clean white margin (quiet zone) around it.
  Paint_DrawString_EN(4, 2, head, &Font12, EPD_1IN54G_WHITE, EPD_1IN54G_BLACK);
  drawQr(qrText, 27, 29, 5);                       // 29 modules x 5 px = 145 px
  Paint_DrawString_EN(4, 187, footer, &Font12, EPD_1IN54G_WHITE, EPD_1IN54G_BLACK);
  EPD_1IN54G_Init();
  EPD_1IN54G_Display(img);
  EPD_1IN54G_Sleep();
}

static String htmlEscape(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '&') o += "&amp;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

// ---------- setup web page (served by the device, no internet needed: logo is inline SVG) ----------
static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html lang=en><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><meta name=theme-color content="#0f766e">
<title>ESPill32 v1.1 - Setup</title><style>
*{box-sizing:border-box}body{margin:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;background:#eef2f1;color:#1b2b2a}
.top{background:linear-gradient(135deg,#0f766e,#115e59);color:#fff;padding:26px 20px 30px;text-align:center}
.top svg{width:68px;height:68px;filter:drop-shadow(0 2px 4px rgba(0,0,0,.25))}
.top h1{margin:10px 0 2px;font-size:22px;letter-spacing:.2px}.top p{margin:0;opacity:.85;font-size:14px}
.wrap{max-width:480px;margin:-18px auto 0;padding:0 14px 24px}
.card{background:#fff;border-radius:14px;padding:18px;box-shadow:0 2px 10px rgba(15,60,55,.12);margin-bottom:14px}
.card h2{margin:0 0 4px;font-size:16px}.hint{color:#5b6b69;font-size:13px;margin:4px 0 0;line-height:1.4}
label{display:block;margin:16px 0 6px;font-weight:600;font-size:14px}
input[type=text],input[type=password],input[type=url]{width:100%;padding:12px;font-size:16px;border:1.5px solid #c5d3d1;border-radius:10px;background:#fafdfc}
input:focus{outline:none;border-color:#0f766e;box-shadow:0 0 0 3px rgba(15,118,110,.18)}
.show{display:flex;align-items:center;gap:6px;margin-top:8px;font-size:13px;font-weight:400;color:#5b6b69}
button{width:100%;margin-top:20px;padding:14px;font-size:17px;font-weight:600;color:#fff;background:#0f766e;border:0;border-radius:10px}
button:active{background:#115e59}.ft{text-align:center;color:#6b7b79;font-size:13px;line-height:1.6;padding:6px 14px 26px}
.ft a{color:#0f766e;font-weight:600;text-decoration:none}.ok{text-align:center;padding:30px 10px}.ok b{font-size:20px;color:#0f766e}
</style></head><body>
<div class=top><svg viewBox="0 0 64 64" aria-hidden=true>
<rect x=10 y=10 width=44 height=44 rx=9 fill="#fff" opacity=".14"/>
<g stroke="#fff" stroke-width=3 stroke-linecap=round><path d="M20 6v6M32 6v6M44 6v6M20 52v6M32 52v6M44 52v6M6 20h6M6 32h6M6 44h6M52 20h6M52 32h6M52 44h6"/></g>
<rect x=12 y=12 width=40 height=40 rx=8 fill="none" stroke="#fff" stroke-width=3 />
<g transform="rotate(-40 32 32)"><rect x=17 y=24 width=30 height=16 rx=8 fill="#fff"/><path d="M32 24h7a8 8 0 0 1 0 16h-7z" fill="#f5b942"/></g></svg>
<h1>ESPill32</h1><p>v1.1 &middot; Device setup</p></div><div class=wrap>)HTML";

static const char PAGE_FORM[] PROGMEM = R"HTML(<form class=card method=post action=/save autocomplete=off>
<h2>Connect your tracker</h2><p class=hint>Two details and you are done. They are saved only on this device.</p>
<label for=s>Your Wi-Fi name</label><input id=s type=text name=ssid list=nets required autocapitalize=none autocorrect=off spellcheck=false>
<datalist id=nets>%NETS%</datalist>
<label for=p>Wi-Fi password</label><input id=p type=password name=pass autocapitalize=none autocorrect=off spellcheck=false>
<label class=show><input type=checkbox onclick="document.getElementById('p').type=this.checked?'text':'password'"> Show password</label>
<p class=hint>Leave empty for an open network.</p>
<label for=l>Link to your Google Sheet</label><input id=l type=url name=link required placeholder="https://script.google.com/macros/s/.../exec?key=...">
<p class=hint>In Apps Script, run <b>deviceLink()</b> and paste the DEVICE LINK it prints.</p>
<button type=submit>Save and start</button></form>)HTML";

static const char PAGE_FOOT[] PROGMEM = R"HTML(<div class=ft>ESPill32 v1.1<br>More information: <a href="https://esp32b.com" target=_blank rel=noopener>esp32b.com</a><br>
<span style="font-size:12px">(opens once your phone is back on its normal Wi-Fi or mobile data)</span></div></div></body></html>)HTML";

static String setupPage(const String& nets) {
  String form = FPSTR(PAGE_FORM);
  form.replace("%NETS%", nets);
  return String(FPSTR(PAGE_HEAD)) + form + FPSTR(PAGE_FOOT);
}

static String savedPage() {
  return String(FPSTR(PAGE_HEAD)) +
         F("<div class='card ok'><b>Saved</b><p class=hint style='font-size:15px;margin-top:10px'>The tracker restarts now.<br>Reconnect your phone to its normal Wi-Fi and close this page.</p></div>") +
         FPSTR(PAGE_FOOT);
}

// Never returns: saves and restarts, or powers off after 10 minutes without a save.
static void runSetup() {
  char sfx[5];
  snprintf(sfx, sizeof(sfx), "%04X", (unsigned)(ESP.getEfuseMac() & 0xFFFF));
  String apName = String("ESPill32-") + sfx;
  char pw[9];
  const char* alphabet = "abcdefghjkmnpqrstuvwxyz23456789";
  for (int i = 0; i < 8; i++) pw[i] = alphabet[esp_random() % strlen(alphabet)];
  pw[8] = 0;

  WiFi.mode(WIFI_AP_STA);
  String nets;
  int found = WiFi.scanNetworks();
  for (int i = 0; i < found && i < 15; i++) {
    String s = WiFi.SSID(i);
    if (s.length()) nets += "<option value=\"" + htmlEscape(s) + "\">";
  }
  WiFi.scanDelete();
  WiFi.softAP(apName.c_str(), pw);

  WebServer server(80);
  bool saved = false;
  server.on("/", HTTP_GET, [&]() { server.send(200, "text/html", setupPage(nets)); });
  server.on("/save", HTTP_POST, [&]() {
    String ssid = server.arg("ssid"), pass = server.arg("pass"), link = server.arg("link");
    ssid.trim(); link.trim();
    if (isDevLink(link)) {
      server.send(400, "text/html", String(FPSTR(PAGE_HEAD)) + F("<div class=card><b>That is the test link</b><p class=hint style='font-size:15px'>It ends in /dev and only works for you. In Apps Script open Deploy &gt; Manage deployments and copy the Web app URL that ends in /exec, then add ?key=YOURKEY.</p><a href=/>Back</a></div>") + FPSTR(PAGE_FOOT));
      return;
    }
    if (!ssid.length() || !link.startsWith("http")) {
      server.send(400, "text/html", String(FPSTR(PAGE_HEAD)) + F("<div class=card><b>Almost there</b><p class=hint style='font-size:15px'>Wi-Fi name and a link starting with https:// are required.</p><a href=/>Back</a></div>") + FPSTR(PAGE_FOOT));
      return;
    }
    saveSettings(ssid, pass, link);
    LOG("setup: saved ssid=\"%s\" link=%s -> restarting", ssid.c_str(), maskKey(link).c_str());
    server.send(200, "text/html", savedPage());
    saved = true;
  });
  server.onNotFound([&]() {
    server.sendHeader("Location", "http://192.168.4.1/");
    server.send(302, "text/plain", "");
  });
  server.begin();
  LOG("setup: Wi-Fi \"%s\" password %s, page http://192.168.4.1/", apName.c_str(), pw);

  String wifiQr = String("WIFI:T:WPA;S:") + apName + ";P:" + pw + ";;";
  String footer1 = apName + "  " + pw;
  showQrScreen("1: JOIN THIS WI-FI", wifiQr.c_str(), footer1.c_str());

  // Screen follows the phone: QR 1 (join Wi-Fi) while nobody is connected, QR 2 (open page) while a phone is connected.
  // If the phone drops off (Android often does when a Wi-Fi has no internet), it goes back to QR 1.
  int shown = 1;                 // which screen is on the panel
  uint32_t changeSince = 0;      // when the wanted screen last differed from the shown one
  uint32_t lastBeat = 0;
  uint32_t t = millis();
  while (!saved && millis() - t < 1800000UL) {
    server.handleClient();
    if (millis() - lastBeat > 5000) { lastBeat = millis(); Serial.printf("setup: stations=%d\n", WiFi.softAPgetStationNum()); }
    int want = WiFi.softAPgetStationNum() > 0 ? 2 : 1;
    if (want == shown) changeSince = 0;
    else {
      if (!changeSince) changeSince = millis();
      // wait a little so a brief reconnect does not cause a slow panel refresh
      if (millis() - changeSince > (want == 2 ? 1500UL : 8000UL)) {
        shown = want; changeSince = 0;
        LOG("setup: phone %s -> showing QR %d", want == 2 ? "connected" : "disconnected", want);
        if (shown == 2) showQrScreen("2: OPEN THE SETUP PAGE", "http://192.168.4.1/", "or type 192.168.4.1");
        else showQrScreen("1: JOIN THIS WI-FI", wifiQr.c_str(), footer1.c_str());
      }
    }
    delay(5);
  }
  if (saved) {
    uint32_t w = millis();
    while (millis() - w < 1500) { server.handleClient(); delay(5); }   // let the "Saved" page reach the phone
    ESP.restart();
  }
  finish();
}

// ---------- main ----------
void setup() {
  t0ms = millis();
  Serial.begin(115200);
  if (DEBUG_WAIT_MS) delay(DEBUG_WAIT_MS);   // lets the Serial Monitor reconnect after wake, so you see the first lines
  releaseHolds();
  pinMode(PIN_VBAT_HOLD, OUTPUT);
  digitalWrite(PIN_VBAT_HOLD, HIGH);
  pinMode(PIN_EPD_PWR, OUTPUT);
  digitalWrite(PIN_EPD_PWR, LOW);
  pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
  pinMode(PIN_BTN_PWR, INPUT_PULLUP);

  // Who woke us?  PWR = register this wake.
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool wantLog = false;
  if (cause == ESP_SLEEP_WAKEUP_EXT1) {
    uint64_t m = esp_sleep_get_ext1_wakeup_status();
    if (m & (1ULL << PIN_BTN_PWR)) wantLog = true;
  } else if (cause == ESP_SLEEP_WAKEUP_UNDEFINED) {
    // Power-on: only a held PWR key counts (plugging in USB, a restart or flashing just refresh the screen).
    uint32_t w = millis();
    while (millis() - w < PWR_DETECT_MS) {
      if (!digitalRead(PIN_BTN_PWR)) { wantLog = true; break; }
      delay(5);
    }
  }

  LOG("boot: wake cause=%d, PWR registered=%s", (int)cause, wantLog ? "yes" : "no");
  loadSettings();
  DEV_Module_Init();
  LOG("settings: %s ssid=\"%s\" link=%s", cfg.ok ? (cfg.builtin ? "built-in (config.h)" : "saved from setup page") : "NOT SET -> setup screens", cfg.ssid.c_str(), maskKey(cfg.link).c_str());
  if (!cfg.ok) runSetup();                 // Wi-Fi / sheet link not set yet: show the setup QR codes

  if (wantLog) {
    LOG("beep: wake received");
    beepOk();                              // the "okay" chirp = wake received
  }

  Status st;
  String banner;
  bool bannerErr = false;

  fsOk = LittleFS.begin(true);
  bool haveCur = fsOk && loadImg("/cur.bin", base);     // the picture that is on the panel now
  bool haveNext = fsOk && loadImg("/next.bin", nextBuf); // the one that replaces it after a confirmed registration
  if (!haveCur && haveNext) {           // first run: the downloaded picture becomes the current one, and stays until a registration is confirmed
    memcpy(base, nextBuf, IMG_BYTES); haveCur = true; haveNext = false;
    if (fsOk) saveImg("/cur.bin", base);
  }
  if (!haveCur) memset(base, 0x55, IMG_BYTES);           // 0x55 = four white pixels
  LOG("pictures: current=%s next=%s flash=%s", haveCur ? "yes" : "no", haveNext ? "yes" : "no", fsOk ? "ok" : "NO FILESYSTEM (pick a partition scheme with SPIFFS)");

  // Screen 1 (registered wakes only): starts at once, before Wi-Fi. Same picture as now, only the status changes.
  if (wantLog) {
    Status pre;
    loadNames(pre);
    uint32_t t = validTime() ? (uint32_t)time(nullptr) : 0;
    String b1 = "SAVING";
    if (t) b1 += " " + localHHMM(t);
    b1 += "...";
    drawScreen(pre, b1, false);
    EPD_1IN54G_Init();
    EPD_1IN54G_DisplayStart(img);          // returns immediately; the panel refreshes while we use Wi-Fi
    LOG("screen 1 started: current picture + \"%s\"", b1.c_str());
  }

  bool online = connectWifi();
  if (online) syncTime();
  uint32_t ts = validTime() ? (uint32_t)(time(nullptr) - (millis() - t0ms) / 1000) : 0;
  const bool noTime = wantLog && !ts;

  bool confirmed = false;                  // the sheet answered this wake: only then does the picture change
  if (online) {
    flushQueue(st);
    st.result = PL_RES_NONE;
    st.hit = -1;
    if (wantLog && ts) {
      if (sendLog(true, ts, st)) {
        confirmed = true;
        if (st.result == PL_RES_COUNTED && st.hit >= 0) banner = String("REGISTERED ") + st.cells[st.hit].name;
        else if (st.result == PL_RES_DUP) banner = "ALREADY REGISTERED TODAY";
        else if (st.result == PL_RES_OUT) { banner = "NOT COUNTED - OUTSIDE TIMES"; bannerErr = true; }
      } else {
        enqueue(ts);   // the sheet did not confirm: keep the wake and send it later
        banner = g_sheetBad ? "SHEET LINK REJECTED" : "SAVED OFFLINE - WILL SYNC"; bannerErr = true;
      }
    } else {
      sendLog(false, 0, st);
      if (noTime) { banner = "NOT LOGGED - NO TIME"; bannerErr = true; }
    }
    if (st.known && st.n > 0) saveNames(st);
  } else if (wantLog) {
    if (ts) { enqueue(ts); banner = "SAVED OFFLINE - WILL SYNC"; bannerErr = true; }
    else { banner = "NOT LOGGED - NO WIFI"; bannerErr = true; }
  }
  if (!st.known) loadNames(st);            // offline: at least show the pill names
  LOG("status: %s", banner.length() ? banner.c_str() : "(none)");

  // Confirmed -> the next picture replaces the current one. Not confirmed -> the picture stays as it is.
  bool advanced = false;
  if (confirmed) {
    if (!haveNext && online) haveNext = fetchImage(nextBuf);   // first run: nothing prefetched yet
    if (haveNext) { memcpy(base, nextBuf, IMG_BYTES); advanced = true; }
  }
  LOG("picture: %s", advanced ? "NEW (confirmed)" : "unchanged (not confirmed or no new picture)");

  // On-screen diagnostics when anything failed (only if no other banner is showing).
  bool needPrefetch = online && (advanced || !haveNext);
  if (!banner.length()) {
    String diag;
    if (!online) diag = "WIFI FAIL st=" + String(g_wifi);
    else if (!st.known) diag = g_sheetBad ? String("SHEET LINK REJECTED") : String("SHEET UNREACHABLE ") + String(g_sheetCode);
    if (diag.length()) { banner = diag; bannerErr = true; }
  }

  // Screen 2: the confirmed result. Wait for screen 1 to finish first.
  if (wantLog) {
    EPD_1IN54G_WaitIdle();
    EPD_1IN54G_Sleep();
  }
  drawScreen(st, banner, bannerErr);
  EPD_1IN54G_Init();
  EPD_1IN54G_DisplayStart(img);            // the panel refreshes (~15-20 s) while we download the next picture
  LOG("screen 2 started: %s picture + \"%s\"", advanced ? "new" : "same", banner.length() ? banner.c_str() : "(no banner)");

  if (advanced && fsOk) LOG("flash: /cur.bin %s", saveImg("/cur.bin", base) ? "saved" : "FAILED");
  if (needPrefetch) {
    bool ok = fetchImage(nextBuf);
    if (ok && fsOk) { bool sv = saveImg("/next.bin", nextBuf); LOG("flash: next picture %s", sv ? "saved for the next wake" : "save FAILED"); }
    else LOG("next picture: download FAILED (image code %d)", g_imgCode);
  }

  EPD_1IN54G_WaitIdle();
  EPD_1IN54G_Sleep();
  if (online) {                            // remember how the link behaves; after 3 rejected wakes in a row the setup screens come back
    prefs.begin("cfg", false);
    uint32_t bad = prefs.getUInt("bad", 0);
    if (g_sheetGood) bad = 0; else if (g_sheetBad) bad++;
    prefs.putUInt("bad", bad);
    prefs.end();
    LOG("link health: rejected wakes in a row = %u%s", (unsigned)bad, bad >= 3 ? " -> setup screens next time" : "");
  }
  LOG("screen 2 finished; powering off");
  finish();
}

void loop() {}
