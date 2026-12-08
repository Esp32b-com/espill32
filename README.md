# ESPill32

**Wake it, and your pill is logged.** A pill logger for the Waveshare ESP32-S3 e-Paper 1.54" (G) board. Press the power key, hear a chirp, and the time goes into your own Google Sheet. The screen shows what you took today and a NASA picture. Forgot one? Your phone gets a single alert.

**[⚡ Install in your browser → esp32b.com/espill32](https://esp32b.com/espill32/)**  ·  [Full step-by-step guide](docs/GUIDE.md)

![ESPill32 screens: setup, saving, then registered with a new NASA picture each day](docs/img/screens.gif)

## Quick start (about 20 minutes, once)

You need: the board, a USB-C **data** cable, desktop **Chrome or Edge**, a Google account, a **2.4 GHz** Wi-Fi network and a phone.

### 1. Install the firmware (3 min)
1. Open **https://esp32b.com/espill32** in Chrome or Edge and plug the board in.
2. Click **Install ESPill32 v1.1**, pick the board's port, click **Install**.
3. Wait until it finishes. The board restarts and shows a QR code.

![Install section on esp32b.com/espill32](docs/img/install_page.png)

No port in the list? Try another cable. If the board is asleep, hold the **BOOT** key (upper key, right edge) while plugging it in.

### 2. Make your Google Sheet (10 min)
1. Open the template link in the [guide](docs/GUIDE.md#21-copy-the-template) and click **Make a copy**.
2. In your copy: **Extensions > Apps Script**, pick **`setup`**, click **Run**, and allow access (**Advanced > Go to ESPill32 > Allow**).
3. Open the **Execution log** and note the **`KEY`** and the **`NTFY topic`**.

![Execution log after running setup (example values)](docs/img/log.png)

4. **Deploy > New deployment > Web app**, **Execute as: Me**, **Who has access: Anyone**. Copy the Web app URL (ends in `/exec`).
5. Your **device link** is that URL plus `?key=YOUR_KEY`. Paste it into a browser. You should see a short line starting with `OK;`.

![A working device link shows a line starting with OK;](docs/img/ok.png)

6. Set the time zone in the sheet (**File > Settings**) and in Apps Script (**Project Settings**).
7. Edit the **Pills** tab: one row per pill with a name, a From/To time range and an optional Alert time.

![The Pills tab](docs/img/sheet.png)

### 3. Connect the board (3 min)
1. Turn **mobile data off** on your phone for now.
2. Scan the first QR code on the board to join its Wi-Fi (**ESPill32-XXXX**).
3. The screen changes. Scan the second QR code, or open `http://192.168.4.1/`.

![Setup screens on the board](docs/img/board_qr.png)

4. Enter your home **Wi-Fi name and password** and your **device link**, then tap **Save and start**.

![The setup page on your phone](docs/img/phone_setup.png)

### 4. Use it every day
Press the **PWR** key (lower key, right edge).

![Where the keys are](docs/img/board_keys.png)

1. You hear a chirp.
2. The screen shows **SAVING**.
3. Then **REGISTERED**, today's pills and a new NASA picture.

![SAVING, then REGISTERED](docs/img/board_registered.png)

Other messages you may see:

![Already registered, outside times, saved offline, link rejected](docs/img/board_messages.png)

### 5. Phone alerts (optional, 5 min)
Install the free **ntfy** app, subscribe to your **NTFY topic**, and test with **`testNotify`** in Apps Script. You get one alert if a pill isn't registered by its Alert time.

Something not working? See [Troubleshooting](docs/GUIDE.md#troubleshooting) in the guide.

---

## For developers

### 1. Google Sheet + Apps Script
1. Sheet -> Extensions > Apps Script -> paste `apps_script/Code.gs`. Run `setup()` (authorize).
2. Deploy > New deployment > Web app > Execute as: Me > Access: Anyone. (Later changes: Manage deployments > pencil > New version.)
3. Run `deviceLink()`; the log prints the DEVICE LINK (you give it to the device). Subscribe to the ntfy topic from the log.
4. Edit the `Pills` tab: Name | From | To | Alert, times as HH:mm. One row per pill, as many as you want (the screen shows 6).
   A wake between From and To counts for that pill; Alert = single phone alert if not registered by then (empty = none).
   `Log` = counted doses, `Clicks` = every wake with its result.

### 2. Image server (esp32b.com/pills) - see server/DEPLOY_esp32b.md
    pip install flask pillow requests
    APOD_KEY=<secret> python server/apod_server.py     # behind your HTTPS reverse proxy: /pills/ -> 127.0.0.1:8765

### 3. Firmware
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
