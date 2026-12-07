# zacOrganizer

`zacos9-organizer` is a four-module personal organizer for ZacOS 9, in the
spirit of Claris Organizer: **Calendar**, **Contacts**, **Tasks** and
**Notes** in one window, drawn in ZacOS's Platinum style.  It is an independent
extra; no Claris artwork or code is used.

## What it does

- **Calendar**: day, week and month views.  Double-click a day or a time to
  make an appointment; double-click an appointment to edit it.  The day view
  also shows Claris Organizer's task list for that day.  Daily, weekly, monthly
  and yearly repeating appointments and all-day events are supported.
- **Contacts**: a card file with two addresses, four phone numbers, two email
  addresses, web page, birthday and notes, with search.  A Google account adds
  its contacts two-way beside your own; they are marked **Google Contacts** in
  violet and are created, edited and deleted in place.
- **Tasks**: five priority levels, due dates, completion and a show-completed
  switch; overdue tasks are red.
- **Notes**: a title and free text for each note, saved as you type.
- **Phone calendar**: reads the `.ics` files the [Phone extra](../phone/README.md)
  brings over with Syncthing and KDE Connect.  Phone appointments appear in
  teal and stay read-only; **Duplicate to My Calendar** makes an editable copy.
  **Phone ▸ Import Calendar from USB Phone…** also reads an export from a
  phone's MTP storage when it is plugged in by cable.
- **Google account**: an optional two-way Google Calendar and Google Contacts
  account through the Google APIs and OAuth 2.0.  Google appointments and
  contacts appear in violet; creating, editing or deleting one is sent to
  Google immediately.
- **Open files**: your own modules are stored as iCalendar, vCard 3.0 and JSON
  under `~/.local/share/zacos9/organizer/`, so other programs can read them.

## Phone calendar

Install **Phone** from Software ▸ Extras for the wireless phone import.
zacOrganizer's installer warns if it is missing, but My Calendar, a Google
Calendar account and the USB import work without it; the running program also
offers to open Software if it cannot find the Phone extra.

On the phone, export the calendar as an `.ics` file and either:

1. put it in the Syncthing **ZacOS Share** folder (or its **Calendar**
   subfolder), or
2. share it with KDE Connect to this computer (it lands in Downloads).

zacOrganizer watches both places, imports new or changed files, and keeps their
appointments in `phone.ics`.  Re-exporting the same calendar replaces its old
appointments; it does not duplicate them.  The phone is the source, so the
phone appointments are read-only.  The phone import is one-way; use a Google
Calendar account below for a two-way calendar that does not need the phone.

### USB cable

Android does not expose its calendar database over USB.  The practical USB
route is the same exported `.ics`:

1. On the phone, export the calendar and save it in **Download** or
   **Documents**.
2. Plug in the USB cable and choose **File transfer** (or **Android Auto**) on
   the phone's USB notification.
3. In zacOrganizer choose **Phone ▸ Import Calendar from USB Phone…**.  Choose
   **Mount Phone** if the phone is not listed, then **Scan Again**.
4. Select the `.ics` and choose **Import Selected**.

The files are imported through the phone's MTP storage and stay read-only in
the same way as the Syncthing and KDE Connect files.  If the phone only offers
charging over USB, use the wireless Phone extra route instead.

**Phone ▸ Phone Calendar Info…** lists the watched folders and imported files,
and **Phone ▸ Sync Calendar Now** checks immediately.  If the Phone extra is
not installed, the organizer still works with the local Calendar, Contacts,
Tasks and Notes.

## Google account: Calendar and Contacts (two-way)

Google stopped accepting passwords for CalDAV, so this uses the **Google
Calendar API v3** and the **People API** with OAuth 2.0 for desktop
applications.  Nothing needs to be installed on the phone; the account is read
and written directly.  If the phone's contacts are stored in the same Google
account, Google syncs them to the phone as usual, so edits in zacOrganizer
reach the phone through Google.

### Signing in

1. Choose **Calendars ▸ Google Account…** or **Contacts ▸ Google Account…**.
2. Choose **Sign in with Google…** and finish in the browser.  The consent
   screen asks for Calendar and Contacts; leave **Sync contacts with Google**
   ticked to include contacts.
3. Tick the calendars to keep in sync and choose **Save and Sync**.  Contacts
   sync at the same time.

Release packages ship with zacOrganizer's own Google OAuth client, so there is
no client ID or secret to create or paste.  A source build without that client
offers the advanced path below.  The refresh token is kept in the Secret
Service keychain through `secret-tool`, never in the organizer's files; if the
keychain is locked, unlock it from The Collar's Keychain module first.

### Using your own OAuth client (advanced)

Forks, testers and self-hosted builds can use their own Google Cloud project:
create an OAuth client of type **Desktop app**, then in the account window
choose **Use my own OAuth client** and paste the client ID and secret.  The
client secret is stored in `google-account.json` (owner-only); it is not
confidential for an installed desktop app.

### Notes for the project maintainer

The shipped client lives in `data/google-client.json` and installs to
`/usr/share/zacos9/google-client.json`.  It is deliberately untracked: the
public tree carries `data/google-client.example.json` instead, so the client
secret is not in git.  Put the real file in place before building a release;
`scripts/release.sh` refuses to publish the organizer without it, and
`scripts/build-deb.sh` copies it into the package.  A source build without it
still works and offers the advanced per-user client.  The client belongs to the
ZacOS Google Cloud project, which owns the OAuth consent screen and the API
quota.  Before offering it to the general public:

- Publish the OAuth consent screen and complete Google's verification for the
  sensitive `calendar` and `contacts` scopes.  An unverified app shows Google's
  warning page and may be blocked for new users.
- While the consent screen is in **Testing**, only listed test users can sign
  in and refresh tokens expire after 7 days.
- Enable both the **Google Calendar API** and the **People API**, and watch
  their quotas and the project's usage limits.
- Existing users who signed in before contacts were added must sign in again
  once to grant the contacts scope.
- Set `ZACOS9_GOOGLE_CLIENT_FILE` to test another client file without
  reinstalling.

### How the sync behaves

- **Calendars ▸ Sync Google Calendar Now** (or F6) does a full sync.  With
  **Sync automatically every 15 minutes** ticked, it also syncs at startup and
  every 15 minutes.
- Google events are violet.  Editing one updates Google; deleting one removes
  it from Google; a new event can be saved to **My Calendar** or to a Google
  calendar from the event's **Calendar** popup.
- Google's ETag is sent with updates.  If the event changed on another device,
  Google returns a conflict and zacOrganizer asks you to sync and try again
  rather than overwriting it.
- The cache in `google.ics` is shown when offline, but a create, edit or delete
  that cannot reach Google is reported and not queued.
- Reader calendars (holidays and shared read-only calendars) are listed but
  cannot be selected.  Exceptions to a repeating Google series are not expanded
  yet; the series follows its `RRULE`.  Recurring series edited in a different
  time zone are written with this computer's time zone.

### Google Contacts

- **Contacts ▸ Sync Google Contacts Now** (F7) syncs immediately; the
  automatic 15-minute sync covers contacts too.
- A new contact can be saved to **My Contacts** or to Google from the **Save
  to** popup.  Google contacts carry a violet **Google Contacts** badge;
  editing or deleting one updates Google immediately.
- Google's ETag is sent with updates.  If the contact changed on another
  device, Google returns a conflict and zacOrganizer asks you to sync and try
  again rather than overwriting it.
- The cache in `google-contacts.vcf` is shown when offline; a create, edit or
  delete that cannot reach Google is reported and not queued.
- The phone's local contacts are not read directly.  Contacts stored in the
  same Google account sync through Google; contacts that exist only on the
  phone must be copied into Google first.

Only one Google account is supported in this version; it can contain several
calendars and all of the account's contacts.

## Files

| File | Holds |
|---|---|
| `calendar.ics` | appointments made in zacOrganizer |
| `phone.ics` | appointments imported from the phone (read-only in the UI) |
| `tasks.ics` | tasks (VTODO) |
| `contacts.vcf` | contacts (vCard 3.0) |
| `notes.json` | notes |
| `phone-imports.json` | which `.ics` files were imported and their contents' fingerprints |
| `google.ics` | the Google events cache, with Google's id and ETag |
| `google-contacts.vcf` | the Google contacts cache, with the People API resource name and ETag |
| `google-contacts.json` | contacts sync setting, last sync and incremental sync token |
| `google-account.json` | chosen calendars, last sync and sync setting (client id/secret only when using your own OAuth client) |

The directory is `~/.local/share/zacos9/organizer/`; set
`ZACOS9_ORGANIZER_DIR` to use another one.  Writes go through `QSaveFile`, so a
crash leaves the previous file intact.  The Google refresh token is not in this
directory; it is in the Secret Service keychain.

## Building and testing

```sh
scripts/build.sh organizer/zacos9-organizer
meson test -C build organizer-ical organizer-vcard organizer-store organizer-phone organizer-google organizer-google-contacts organizer
```

The tests cover the iCalendar reader/writer and recurrence expansion, vCard 3.0
and 2.1 reading, the store, the Syncthing/KDE Connect folder watcher, Google
Calendar and Google Contacts against local fake Google servers (token refresh,
full and incremental sync, create/update/delete), and an offscreen window that
opens every module.  The window test writes screenshots to the temporary folder
(or `$ZACOS9_ORGANIZER_SCREENSHOT_DIR`).

To install just this extra for the current user:

```sh
scripts/install-user.sh organizer
```

Then open **zacOrganizer** from Applications.  The package installs the
program, its desktop entry and 16/32/64-pixel icons.  The desktop entry is
named `zacorganizer.desktop`, not `zacos9-organizer.desktop`: the Sniffer keeps
IDs beginning `zacos9-` for the Zac menu, so an application extra must use its
own ID to get a folder in Applications.

## Limits in this version

- The phone calendar is one-way and read-only on the desktop side.
- Google is one account: Calendar syncs multiple calendars and Contacts syncs
  the account's contacts.  Calendar is full-sync only; there is no offline edit
  queue, no Google Tasks, and no exception expansion for repeating series.
- Recurrence covers the common RRULE forms (daily, weekly, monthly, yearly with
  `INTERVAL`, `COUNT`, `UNTIL`, `BYDAY`, `BYMONTHDAY` and `BYMONTH`).  A phone
  rule outside those keeps its original text when edited, but is displayed
  from its start time only.
- No printing, alarms, categories or attachments yet.
- The contact card edits four phones, two emails and two addresses; extra
  Google values are kept but not shown in the card.
- The month view shows a multi-day appointment on each day it covers rather
  than as one continuous banner.
