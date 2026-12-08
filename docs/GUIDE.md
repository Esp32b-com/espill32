# ESPill32 setup guide

ESPill32 turns a **Waveshare ESP32-S3 e-Paper 1.54" (G) board** into a pill logger. **Wake it and your pill is logged.** There is
nothing to press except the power key. It records the time in your own Google Sheet, shows what you have taken today, shows a NASA
picture, and can alert your phone if you forget.

**Setup takes about 20 minutes, once.** You need:

- the board (ESP32-S3-ePaper-1.54G) and a USB-C **data** cable (some cables only charge)
- a computer with **desktop Chrome or Edge** (for the install step)
- a **Google account** (the free one is fine)
- a **2.4 GHz Wi-Fi** network (the board cannot use 5 GHz-only networks)
- an Android or iPhone, for setup and for optional alerts

---

## Part 1 - Install the firmware (3 minutes)

1. Open **https://esp32b.com/espill32** in desktop Chrome or Edge.
2. Plug the board into your computer with the USB-C cable.
3. Click **Install ESPill32 v1.1**, choose the board's port in the pop-up, and click **Install**.
4. Wait until it says it finished. The board restarts and shows a QR code. Leave it for now.


![The install section on esp32b.com/espill32 (desktop Chrome or Edge).](img/install_page.png)
*The install section on esp32b.com/espill32 (desktop Chrome or Edge).*

> Nothing in the port list? Try another cable or USB port. If the board is asleep, hold the **upper key on the right edge (BOOT)** while plugging in
> the cable, then release it.

---

## Part 2 - Make your own Google Sheet (10 minutes)

The sheet is where your pills are logged and where you set your schedule. It belongs to you; nobody else can see it.

### 2.1 Copy the template

1. Open the template link: **TEMPLATE_COPY_URL**
2. Click **Make a copy**. You now own your copy.

### 2.2 Turn it on (run `setup` once)

1. In your copy: **Extensions > Apps Script**.
2. In the toolbar, pick the function **`setup`** and click **Run**.
3. Google asks for permission. Choose your account. If you see **"Google hasn't verified this app"**, that is normal for a script
   you copied yourself: click **Advanced > Go to ESPill32 (unsafe) > Allow**. The script only touches your own sheet, and sends
   your reminders.
4. When it finishes, open **Execution log** (bottom of the screen). Write down the line **`KEY: ...`** and the line
   **`NTFY topic: ...`**.


![Example of the Execution log after running setup. The KEY and topic shown here are made-up examples; yours are different.](img/log.png)
*Example of the Execution log after running setup. The KEY and topic shown here are made-up examples; yours are different.*

### 2.3 Publish it as a web app (this is what the board talks to)

1. **Deploy > New deployment**.
2. Click the gear next to "Select type" and choose **Web app**.
3. Set **Execute as: Me** and **Who has access: Anyone**.
4. Click **Deploy**, allow access if asked, and **copy the Web app URL**. It ends in **`/exec`**.

### 2.4 Build your device link

Your device link is the Web app URL, then `?key=`, then your KEY:

```
https://script.google.com/macros/s/AKfycb.../exec?key=YOUR_KEY
```

Test it: paste it into a browser. You should see one short line starting with **`OK;`**. Keep this link - you need it in Part 3.
(Shortcut: after the test works, run **`deviceLink`** in Apps Script and it prints the full link in the Execution log.)

![Pasting your device link into a browser should show one short line starting with OK; (example link).](img/ok.png)
*Pasting your device link into a browser should show one short line starting with OK; (example link).*


> **Use the `/exec` link only.** A link that ends in `/dev` is a test link that works only for you, not for the board.
> **Keep your link private.** The KEY in it is the password to your log.

### 2.5 Time zone

Set it in both places so the times are right: **File > Settings > Time zone** (in the sheet) and, in Apps Script,
**Project Settings (gear) > Time zone**.

### 2.6 Your pill schedule

The script created a tab called **Pills**. One row per pill:

| Name | From | To | Alert |
|---|---|---|---|
| AM | 04:00 | 12:00 | 08:00 |
| PM | 17:00 | 24:00 | 20:00 |

- **Name** - up to 12 letters or digits, no accents or emoji (it is shown on the board).
- **From / To** - the time range in which a wake counts as this pill. Use 24-hour time like `07:30`. `To` is not included;
  `24:00` means midnight.
- **Alert** - if the pill is not registered by this time, you get **one** phone alert that day. Leave empty for no alert.

![The Pills tab with the default schedule. Edit the cells to match your pills.](img/sheet.png)
*The Pills tab with the default schedule. Edit the cells to match your pills.*

- Add as many rows as you like (the board shows up to 6). Changes apply the next time the board wakes.

---

## Part 3 - Connect the board (3 minutes)

The board shows **"1: JOIN THIS WI-FI"** with a QR code.


![Setup screens on the board: first join the Wi-Fi (left), then open the setup page (right). The Wi-Fi name and password are different on every board.](img/board_qr.png)
*Setup screens on the board: first join the Wi-Fi (left), then open the setup page (right). The Wi-Fi name and password are different on every board.*

1. On your phone, **turn mobile data off** for now (otherwise the phone may refuse to use the board's Wi-Fi).
2. Scan the QR code with your camera, or join the Wi-Fi shown at the bottom of the screen (**ESPill32-XXXX**, with its password).
   If Android says "no internet", choose **Stay connected**.
3. The screen changes to **"2: OPEN THE SETUP PAGE"**. Scan it, or type **`http://192.168.4.1/`** in your browser
   (with the `http://`).
4. On the page, enter:
   - **Your Wi-Fi name** and **password** (your home 2.4 GHz network)
   - **Link to your Google Sheet** - the device link from step 2.4
5. Tap **Save and start**. The board restarts. You can turn mobile data back on.


![The setup page on your phone, after joining the board's Wi-Fi.](img/phone_setup.png)
*The setup page on your phone, after joining the board's Wi-Fi.*

If the QR code will not scan, join the Wi-Fi by hand with the name and password under it. That works the same.

---

## Part 4 - Using it every day

**Press the power key to wake the board.** (If it is fully off, hold the key for about one second.)

![Where the keys are: both are on the right edge. The lower key, PWR, wakes the board and registers your pill. The upper key, BOOT, is only needed to install or recover the firmware.](img/board_keys.png)
*Where the keys are: both are on the right edge. The lower key, PWR, wakes the board and registers your pill. The upper key, BOOT, is only needed to install or recover the firmware.*

1. You hear a short **chirp** - the wake arrived.
2. The screen shows **SAVING hh:mm...** with the same picture as before.
3. When your sheet confirms it, the screen shows **REGISTERED + the pill name**, today's pills with their times, and a **new NASA
   picture**. The picture only changes after a confirmed registration.


![Waking the board: first SAVING (left), then REGISTERED with the pill's time in yellow (right). The picture is an example of the daily NASA picture.](img/board_registered.png)
*Waking the board: first SAVING (left), then REGISTERED with the pill's time in yellow (right). The picture is an example of the daily NASA picture.*

Other messages you may see:

| Message | Meaning |
|---|---|
| **ALREADY REGISTERED TODAY** | That pill was already taken today. Nothing new is counted. |
| **NOT COUNTED - OUTSIDE TIMES** | You woke it outside every pill's time range. It is noted in your sheet's **Clicks** tab only. |
| **SAVED OFFLINE - WILL SYNC** | No connection to the sheet. The time is kept on the board and sent next time, with the right time. |
| **NOT LOGGED - NO WIFI / NO TIME** | It could not get online or learn the time. Wake it again near your Wi-Fi. |
| **SHEET LINK REJECTED** | The link is wrong. See Troubleshooting. |


![Other messages, left to right: already registered, outside times, saved offline, sheet link rejected.](img/board_messages.png)
*Other messages, left to right: already registered, outside times, saved offline, sheet link rejected.*

Your sheet has three tabs: **Pills** (your schedule), **Log** (every counted pill - you can edit it), and **Clicks** (every wake,
counted or not).

> Between uses the board is fully powered down to save battery, so its screen keeps the last picture without using power.

---

## Part 5 - Phone alerts (optional, 5 minutes)

If a pill has an **Alert** time and you have not registered it by then, you get one alert.

1. Install the free **ntfy** app (Android or iPhone).
2. In ntfy, tap **+** and **Subscribe to topic**, then enter your **NTFY topic** from step 2.2 (it looks like `pills-...`).
3. To test: in Apps Script, run **`testNotify`**. A notification should arrive.

Alerts are checked every 30 minutes, so one can arrive up to 30 minutes after the Alert time. If ntfy is busy, the script sends
the alert to your Google account's email instead.

---

## Changing Wi-Fi or the sheet later

Reinstall from **https://esp32b.com/espill32** with the **Erase device** box ticked. The board shows the setup QR codes again, and
you do Part 3 again. (Your sheet and its data are not touched.)
The setup screens also come back by themselves if the board is told "sheet link rejected" three wakes in a row.

---

## Troubleshooting

**"SHEET LINK REJECTED"** - open your device link in a browser. If you do not see `OK;...`:
- It must be the **`/exec`** Web app link with `?key=YOUR_KEY` at the end (not `/dev`).
- In **Deploy > Manage deployments**, **Who has access** must be **Anyone**.
- After you change the script code, publish it: **Deploy > Manage deployments > pencil > Version: New version > Deploy**.

**The setup page "can't connect"** - turn mobile data off, choose "Stay connected" if Android asks, and type
`http://192.168.4.1/` with the `http://`. Wait until the screen has finished refreshing.

**The Wi-Fi name does not appear** - the board needs a 2.4 GHz network, close to the board.

**Nothing is logged but no error** - check the **Clicks** tab. If the wake is there but not in **Log**, it was outside every
pill's time range.

**No new picture** - the picture only changes after a confirmed registration, and downloads need Wi-Fi.

**Wrong times** - check both time-zone settings in step 2.5.

---

## Good to know

- **Not a medical device.** ESPill32 is a hobby logger and reminder. It can fail (battery, Wi-Fi, Google, your phone). Do not
  rely on it for medication that matters to your health.
- **Your data stays with you.** Pill times go only to your own Google Sheet. The picture server sees your IP address when the
  board downloads a picture (ordinary web-server logs) and nothing else.
- **Pictures** are NASA-owned images from the Astronomy Picture of the Day. Credit: NASA. Not affiliated with or endorsed by NASA.
- The firmware is open and free (MIT license). Source and updates: https://esp32b.com/espill32
