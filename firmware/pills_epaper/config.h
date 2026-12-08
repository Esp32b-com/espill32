#pragma once
// ESPill32 v1.1 settings (safe to publish).

// Image server. Public, no key needed.
#define IMG_URL    "https://esp32b.com/pills/apod.bin"
#define IMG_KEY    ""

// Time zone for the offline "saved at hh:mm" text (POSIX format). Israel shown; see esp32b.com for other zones.
#define TZ_POSIX   "IST-2IDT,M3.4.4/26,M10.5.0"

// Optional built-in Wi-Fi + sheet link for testing. Put them in config_local.h (not published),
// or leave empty and the device shows the setup QR codes on first start.
#if __has_include("config_local.h")
#include "config_local.h"
#endif
#ifndef DEFAULT_WIFI_SSID
#define DEFAULT_WIFI_SSID  ""
#define DEFAULT_WIFI_PASS  ""
#define DEFAULT_SHEET_URL  ""
#define DEFAULT_SHEET_KEY  ""
#endif

// Debugging: wait this long (ms) after wake so the Serial Monitor can reconnect. 0 = off (set it in config_local.h).
#ifndef DEBUG_WAIT_MS
#define DEBUG_WAIT_MS 0
#endif

// Testing only (set in config_local.h): built-in values always win over saved ones.
#ifndef FORCE_BUILTIN
#define FORCE_BUILTIN 0
#endif
