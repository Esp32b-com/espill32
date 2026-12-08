/**
 * Pill log -> Google Sheet, with phone reminders via ntfy.
 *
 * Setup (once) - full guide: https://esp32b.com/espill32
 *  1. Make a copy of the ESPill32 template sheet (it already contains this script), or paste this file into
 *     your own sheet via Extensions > Apps Script.
 *  2. Run setup() (authorize). It creates the tabs Log, Clicks and Pills and prints your KEY and your ntfy topic
 *     in the Execution log.
 *  3. Deploy > New deployment > type: Web app > Execute as: Me > Who has access: Anyone > Deploy.
 *     Copy the Web app URL (ends in /exec). After later code changes: Deploy > Manage deployments > pencil >
 *     Version: New version > Deploy.
 *  4. Your device link = the Web app URL + ?key=YOUR_KEY. Open it once in a browser (you should see "OK;...").
 *     After that, run deviceLink(): it prints the full link ready to copy. Give it to the board on its setup page.
 *  5. Install the ntfy app on your phone and subscribe to the printed topic (optional phone alerts).
 *
 * Tabs
 *  Pills  - your schedule, one row per pill: Name | From | To | Alert   (times as HH:mm, 24 h)
 *           From/To = the time range in which a device wake counts as this pill (To is exclusive, 24:00 = midnight).
 *           Alert   = if the pill is not registered by then, you get ONE phone alert (empty = no alert).
 *  Log    - the counted doses (Date | Slot = pill name | Time | Epoch | Note). Edit freely.
 *  Clicks - every device wake, counted or not, with the result.
 */
const TZ = Session.getScriptTimeZone() || 'Asia/Jerusalem';   // your Apps Script project time zone (Project Settings)
const SHEET_NAME = 'Log';        // counted doses (what reminders and the device read)
const CLICKS_NAME = 'Clicks';    // every wake of the device, counted or not
const PILLS_NAME = 'Pills';      // the schedule
const DEFAULT_PILLS = [['AM', '04:00', '12:00', '08:00'], ['PM', '17:00', '24:00', '20:00']];
const MAX_PILLS_ON_DEVICE = 6;

function sheet_() {
  const ss = SpreadsheetApp.getActiveSpreadsheet();
  let sh = ss.getSheetByName(SHEET_NAME);
  if (!sh) {
    sh = ss.insertSheet(SHEET_NAME);
    sh.appendRow(['Date', 'Slot', 'Time', 'Epoch', 'Note']);
    sh.setFrozenRows(1);
    sh.getRange('A:C').setNumberFormat('@'); // keep date/time as text so hand edits stay simple
  }
  return sh;
}

function clicksSheet_() {
  const ss = SpreadsheetApp.getActiveSpreadsheet();
  let sh = ss.getSheetByName(CLICKS_NAME);
  if (!sh) {
    sh = ss.insertSheet(CLICKS_NAME);
    sh.appendRow(['Date', 'Time', 'Epoch', 'Result']);
    sh.setFrozenRows(1);
    sh.getRange('A:D').setNumberFormat('@');
  }
  return sh;
}

function pillsSheet_() {
  const ss = SpreadsheetApp.getActiveSpreadsheet();
  let sh = ss.getSheetByName(PILLS_NAME);
  if (!sh) {
    sh = ss.insertSheet(PILLS_NAME);
    sh.getRange('A:D').setNumberFormat('@'); // text, so 08:00 stays 08:00
    sh.appendRow(['Name', 'From', 'To', 'Alert']);
    DEFAULT_PILLS.forEach(r => sh.appendRow(r));
    sh.setFrozenRows(1);
    sh.getRange('F1').setValue('One row per pill. Times are HH:mm (24 h). A device wake between From and To counts as that pill '
      + '(To is exclusive; use 24:00 for midnight). Alert = time of the single phone alert if the pill is not registered yet '
      + '(leave empty for no alert). Keep names short, letters and digits only (the device screen is ASCII).');
  }
  return sh;
}

function text_(s) {
  return ContentService.createTextOutput(s).setMimeType(ContentService.MimeType.TEXT);
}

function fmt_(d, pattern) { return Utilities.formatDate(d, TZ, pattern); }

// 'H:mm' / 'HH:mm' / 'H' (also with seconds or AM/PM) -> minutes since midnight, or -1 if empty/invalid.
function hm_(v) {
  const m = /^\s*(\d{1,2})(?::(\d{2}))?(?::\d{2})?\s*([AaPp][Mm])?\s*$/.exec(String(v == null ? '' : v));
  if (!m) return -1;
  let h = parseInt(m[1], 10);
  const mi = m[2] ? parseInt(m[2], 10) : 0;
  if (m[3]) {
    if (h < 1 || h > 12) return -1;
    h = (h % 12) + (m[3].toLowerCase() === 'pm' ? 12 : 0);
  }
  return (h > 24 || mi > 59 || (h === 24 && mi > 0)) ? -1 : h * 60 + mi;
}

function hmText_(min) {
  return ('0' + Math.floor(min / 60)).slice(-2) + ':' + ('0' + (min % 60)).slice(-2);
}

// The schedule from the Pills tab: [{name, label, from, to, alert}] (minutes; alert -1 = none).
// name = as typed (used in Log); label = ASCII, short, safe for the device screen.
function pills_() {
  const sh = pillsSheet_();
  const n = sh.getLastRow();
  const rows = n < 2 ? [] : sh.getRange(2, 1, n - 1, 4).getDisplayValues();
  const out = [];
  rows.forEach((r, i) => {
    const name = String(r[0]).trim();
    const from = hm_(r[1]), to = hm_(r[2]), alert = hm_(r[3]);
    if (!name || from < 0 || to < 0 || to <= from) return; // incomplete or invalid row: ignored
    const label = name.replace(/[^A-Za-z0-9 .\-_]/g, '').trim().slice(0, 12) || ('Pill' + (out.length + 1));
    out.push({ name: name, label: label, from: from, to: to, alert: alert });
  });
  return out;
}

// First logged time (HH:mm) for a date and pill name, or '' if none.
function taken_(rows, date, name) {
  const want = String(name).trim().toLowerCase();
  for (const r of rows) {
    if (String(r[0]).trim() === date && String(r[1]).trim().toLowerCase() === want && String(r[2]).trim()) {
      return String(r[2]).trim().slice(0, 5);
    }
  }
  return '';
}

function rows_(sh) {
  const n = sh.getLastRow();
  return n < 2 ? [] : sh.getRange(2, 1, n - 1, 5).getValues();
}

function listText_(pills, rows, today) {
  return pills.slice(0, MAX_PILLS_ON_DEVICE)
    .map(p => p.label + ',' + (taken_(rows, today, p.name) || '-')).join('|');
}

/**
 * GET ?key=..[&click=1][&ts=<epoch seconds>]
 * click=1: the device woke up. The wake is always written to the Clicks tab. It also counts as a dose (Log tab)
 * when the local time falls inside a pill's From-To range and that pill has no dose today.
 * Replies: OK;DUP=0;RES=0;P=AM,07:52|PM,-
 *   RES = index of the pill that was counted now (0 = first row of Pills), DUP (that pill is already logged
 *   today), OUT (no pill range fits this time), - (status request).  P = today's status, one item per pill.
 */
function doGet(e) {
  const p = (e && e.parameter) || {};
  const key = PropertiesService.getScriptProperties().getProperty('KEY');
  if (!key || p.key !== key) return text_('ERR;auth');
  learnExecUrl_();

  const lock = LockService.getScriptLock();
  lock.waitLock(20000);
  try {
    const sh = sheet_();
    const pills = pills_();
    let dup = 0;
    let res = '-';
    if (p.click === '1') {
      const ts = parseInt(p.ts, 10);
      const when = ts > 1700000000 ? new Date(ts * 1000) : new Date();
      const date = fmt_(when, 'yyyy-MM-dd');
      const csh = clicksSheet_();
      const n = csh.getLastRow();
      const clicks = n < 2 ? [] : csh.getRange(2, 1, n - 1, 4).getValues();
      const seen = ts > 0 ? clicks.find(r => String(r[2]) === String(ts)) : null;
      if (seen) {
        dup = 1; // replay of a wake already recorded
        res = 'DUP';
      } else {
        const minute = parseInt(fmt_(when, 'H'), 10) * 60 + parseInt(fmt_(when, 'm'), 10);
        const rows = rows_(sh);
        const fits = pills.map((q, i) => ({ q: q, i: i })).filter(x => minute >= x.q.from && minute < x.q.to);
        let hit = null;
        if (!fits.length) {
          res = 'OUT';
        } else {
          hit = fits.find(x => !taken_(rows, date, x.q.name));
          if (!hit) {
            dup = 1; // every matching pill is already logged: keep the first timestamps
            res = 'DUP';
          } else {
            const r = sh.getLastRow() + 1;
            sh.getRange(r, 1, 1, 5).setNumberFormats([['@', '@', '@', '@', '@']])
              .setValues([[date, hit.q.name, fmt_(when, 'HH:mm:ss'), ts > 0 ? String(ts) : '', '']]);
            res = String(hit.i);
          }
        }
        const label = res === 'OUT' ? 'outside all pill ranges - not counted'
          : res === 'DUP' ? 'duplicate - not counted' : hit.q.name + ' counted';
        const cr = csh.getLastRow() + 1;
        csh.getRange(cr, 1, 1, 4).setNumberFormats([['@', '@', '@', '@']])
          .setValues([[date, fmt_(when, 'HH:mm:ss'), ts > 0 ? String(ts) : '', label]]);
      }
    }
    const today = fmt_(new Date(), 'yyyy-MM-dd');
    return text_('OK;DUP=' + dup + ';RES=' + res + ';P=' + listText_(pills, rows_(sh), today));
  } finally {
    lock.releaseLock();
  }
}

// Send a reminder. Order: (1) your own server relay (RELAY_URL + RELAY_KEY Script Properties), so ntfy sees
// your VPS IP instead of Google's shared one; (2) ntfy directly; (3) email to yourself.
// Returns 'relay', 'ntfy' or 'email'.
function notify_(title, message) {
  const props = PropertiesService.getScriptProperties();
  const topic = props.getProperty('NTFY_TOPIC');
  const token = props.getProperty('NTFY_TOKEN');
  const relay = props.getProperty('RELAY_URL');
  const relayKey = props.getProperty('RELAY_KEY');
  if (relay && relayKey && topic) {
    try {
      const q = '?key=' + encodeURIComponent(relayKey) + '&topic=' + encodeURIComponent(topic) +
                '&title=' + encodeURIComponent(title) + '&msg=' + encodeURIComponent(message);
      const r = UrlFetchApp.fetch(relay + q, { muteHttpExceptions: true });
      if (r.getResponseCode() === 200) return 'relay';
      console.warn('relay ' + r.getResponseCode() + ': ' + r.getContentText().slice(0, 120));
    } catch (e) {
      console.warn('relay error: ' + e);
    }
  }
  if (topic) {
    const headers = { Title: title, Priority: 'high', Tags: 'pill' };
    if (token) headers.Authorization = 'Bearer ' + token;
    try {
      const r = UrlFetchApp.fetch('https://ntfy.sh/' + topic, {
        method: 'post', payload: message, headers: headers, muteHttpExceptions: true,
      });
      if (r.getResponseCode() === 200) return 'ntfy';
      console.warn('ntfy ' + r.getResponseCode() + ': ' + r.getContentText().slice(0, 120));
    } catch (e) {
      console.warn('ntfy error: ' + e);
    }
  }
  MailApp.sendEmail(Session.getEffectiveUser().getEmail(), title, message);
  return 'email';
}

// Time-driven (every 30 min): ONE alert per pill per day if it is still not registered at its Alert time.
function remind() {
  const now = new Date();
  const minute = parseInt(fmt_(now, 'H'), 10) * 60 + parseInt(fmt_(now, 'm'), 10);
  const today = fmt_(now, 'yyyy-MM-dd');
  const rows = rows_(sheet_());
  const props = PropertiesService.getScriptProperties();
  pills_().forEach(p => {
    if (p.alert < 0 || minute < p.alert || minute >= p.to) return;
    if (taken_(rows, today, p.name)) return;
    const k = 'SENT_' + p.name;
    if (props.getProperty(k) === today) return;
    props.setProperty(k, today);
    notify_('Pill: ' + p.label, p.name + ' is not registered yet (due ' + hmText_(p.alert) + '). Wake the device.');
  });
}

// Run by hand to check that notifications reach you.
function testNotify() {
  Logger.log('sent via ' + notify_('Pill test', 'test'));
}

// The one link the device needs (its setup page asks for it). Needs the web app to be deployed first.
// When the web app answers a request, remember its real public (/exec) URL, so deviceLink() can print it in full.
function learnExecUrl_() {
  try {
    const u = ScriptApp.getService().getUrl();
    const props = PropertiesService.getScriptProperties();
    if (u && /\/exec$/.test(u) && props.getProperty('EXEC_URL') !== u) props.setProperty('EXEC_URL', u);
  } catch (err) {}
}

// Prints the full link to paste into the device setup page (or into config_local.h).
function deviceLink() {
  const props = PropertiesService.getScriptProperties();
  const key = props.getProperty('KEY');
  const exec = props.getProperty('EXEC_URL');
  if (exec) { Logger.log('DEVICE LINK (copy all of it): ' + exec + '?key=' + key); return; }
  Logger.log('The public link is not known yet. Do this once:\n' +
    '1. Deploy > Manage deployments > copy the Web app URL (ends in /exec).\n' +
    '2. Open it in a browser with  ?key=' + key + '  added at the end (you should see a short text reply).\n' +
    '3. Run deviceLink() again - it will now print the full link.');
}

// Run once by hand.
function setup() {
  sheet_();
  clicksSheet_();
  pillsSheet_();
  const props = PropertiesService.getScriptProperties();
  if (!props.getProperty('KEY')) props.setProperty('KEY', Utilities.getUuid().replace(/-/g, ''));
  if (!props.getProperty('NTFY_TOPIC')) props.setProperty('NTFY_TOPIC', 'pills-' + Utilities.getUuid().replace(/-/g, ''));
  ScriptApp.getProjectTriggers().filter(t => t.getHandlerFunction() === 'remind').forEach(t => ScriptApp.deleteTrigger(t));
  ScriptApp.newTrigger('remind').timeBased().everyMinutes(30).create();
  Logger.log('KEY: ' + props.getProperty('KEY'));
  Logger.log('NTFY topic (subscribe in the ntfy app): ' + props.getProperty('NTFY_TOPIC'));
  deviceLink();
}
