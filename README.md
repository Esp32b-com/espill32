# ESPill32 v1.1

**[⚡ Install in your browser → esp32b.com/espill32](https://esp32b.com/espill32/)**  ·  [Step-by-step guide](docs/GUIDE.md)


**Users: start with `docs/GUIDE.md` (also as `docs/espill32-guide.html`).** Template publishing: `docs/PUBLISHING_THE_TEMPLATE.md`. (ESP32-S3 e-Paper 1.54G pill logger)

Wake the device (PWR key) = a pill is registered. 1 s beep -> the wake goes to your Google Sheet -> the sheet decides
which pill it is (schedule in the `Pills` tab) -> the screen shows NASA APOD + today's pills. One phone alert per
missed pill.

## 1. Google Sheet + Apps Script
1. Sheet -> Extensions > Apps Script -> paste `apps_script/Code.gs`. Run `setup()` (authorize).
2. Deploy > New deployment > Web app > Execute as: Me > Access: Anyone. (Later changes: Manage deployments > pencil > New version.)
3. Run `deviceLink()`; the log prints the DEVICE LINK (you give it to the device). Subscribe to the ntfy topic from the log.
4. Edit the `Pills` tab: Name | From | To | Alert, times as HH:mm. One row per pill, as many as you want (the screen shows 6).
   A wake between From and To counts for that pill; Alert = single phone alert if not registered by then (empty = none).
   `Log` = counted doses, `Clicks` = every wake with its result.

## 2. Image server (esp32b.com/pills) - see server/DEPLOY_esp32b.md
    pip install flask pillow requests
    APOD_KEY=<secret> python server/apod_server.py     # behind your HTTPS reverse proxy: /pills/ -> 127.0.0.1:8765

## 3. Firmware
Arduino IDE: arduino-esp32 >= 3.2, ESP32S3 Dev Module, 8MB flash, partition scheme with SPIFFS, USB CDC On Boot enabled.
No extra libraries needed. `config.h`: IMG_URL (public, no key), TZ_POSIX; private test Wi-Fi/sheet in `config_local.h` (never publish it) (WIFI_* and SHEET_* are only
a first-start fallback; the setup page replaces them). Open `pills_epaper.ino`, upload.

First start (Wi-Fi or sheet link not set): the screen shows QR 1 (join the device's Wi-Fi), then QR 2 (open its page). On the page enter
your Wi-Fi name + password and the DEVICE LINK. The device restarts and is ready.


---
## Important notes

**Not a medical device.** ESPill32 is a hobby logger and reminder. It can fail (battery, Wi-Fi, Google, your phone).
Do not rely on it for medication that matters to your health; keep your own routine and check with your doctor or pharmacist.

**Pictures / NASA.** Pictures are NASA-owned images from the Astronomy Picture of the Day (copyrighted APOD pictures are
skipped). Credit: NASA. Not affiliated with or endorsed by NASA.

**Privacy.** Your pill times live in your own Google Sheet and Apps Script. The image server (esp32b.com) only sees your IP
address when the device downloads a picture, and keeps it in ordinary web-server logs. The device sends no pill data to it.

**License.** MIT, see `LICENSE`. Third-party parts: `THIRD_PARTY_NOTICES.md`.
**Running your own image server?** You need your own NASA API key (https://api.nasa.gov); never publish it.
