# Publishing the Google Sheet template (owner steps)

Goal: users click one link, press **Make a copy**, and get the sheet with the script - none of your data, keys or settings.

## Why this is safe
- Copying a sheet copies its **bound script's code**, but **not** Script Properties (your KEY, NTFY topic, relay settings),
  **not** triggers, and **not** deployments. Each user's `setup()` creates their own.
- A user with **view-only** access to the template can't open its script or version history.

## Build the template (10 minutes)
Use a **brand-new** sheet. Do not turn one of your own working sheets into the template.

1. Google Sheets > **Blank spreadsheet**. Name it `ESPill32 template`.
2. **Extensions > Apps Script**. Delete the sample code, paste all of `apps_script/Code.gs`, name the project `ESPill32`, **Save**.
3. **Do not run `setup()` in the template.** (It would create a KEY and triggers in your template's project - harmless for copies,
   but keep it clean.)
4. Add a first tab called **Start here**: **File > Import > Upload** `docs/template_start_here.csv` > **Insert new sheet(s)**,
   then delete the empty `Sheet1`. Edit the link text in it if you like.
5. Check the template is clean:
   - **Project Settings > Script Properties**: empty
   - **Triggers**: none; **Deploy > Manage deployments**: none
   - the sheet has only the **Start here** tab, no comments, no named editors
   - no personal email, name or address anywhere in the sheet or code

## Share it
1. **Share > General access > Anyone with the link > Viewer** (never Editor).
2. Copy the link. It looks like `https://docs.google.com/spreadsheets/d/<ID>/edit?usp=sharing`.
3. Change the end from `/edit?usp=sharing` to **`/copy`**:
   `https://docs.google.com/spreadsheets/d/<ID>/copy`
   People who open this go straight to the "Make a copy" screen.
4. Put that link in the guide (`TEMPLATE_COPY_URL`) and on your page.

## Test it like a user (do this before publishing)
1. Open the `/copy` link in a **private window signed in to a different Google account** (a spare one).
2. **Make a copy**, then **Extensions > Apps Script**: `Code.gs` must be there; **Script Properties** must be empty.
3. Follow `GUIDE.md` Part 2 and 3 end to end. Your own sheet must not show anything from the test.

## Updating later
Existing users' copies do **not** update when you change the template. When you change `Code.gs`, publish a new version
number in the release notes and tell users to paste the new code into their Apps Script and deploy a **New version**.
