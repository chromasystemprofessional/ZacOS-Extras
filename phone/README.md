# Phone

`zacos9-extra-phone` connects a ZacOS 9 computer to a phone.  It installs and
starts two services:

- **KDE Connect**, for pairing, notifications, the shared clipboard, sending
  files, finding the phone and the Collar's Phone module.
- **Syncthing**, for keeping a folder in step with the phone.  The first time
  the extra runs it opens Syncthing's web interface so the phone can be paired.

## Setting up

1. Install **Phone** from **Software** (Apple menu > New Tricks > Extras), or
   run `scripts/install-user.sh phone` from this tree.  Software installs
   Debian's `kdeconnect` and `syncthing`; a source-tree install assumes they
   are already present.
2. **KDE Connect**: open the KDE Connect app on the phone and pair it with this
   computer.  The Collar grows a Phone module with the phone's battery, Send
   Files, Ring Device and the phone's remote commands.
3. **Syncthing**: the web interface opens at <http://127.0.0.1:8384> the first
   time.  Add the phone as a device, then share the **ZacOS Share** folder.  It
   lives at `~/Documents/ZacOS Share`.

## The calendar, with zacOrganizer

If the phone's calendar is a Google account, the **zacOrganizer** extra can
connect to Google directly with OAuth (Calendars ▸ Google Account…); the phone
isn't needed for that.  The export route below is for
phone-local calendars and for getting an `.ics` copy over this connection.

The **zacOrganizer** extra reads the phone's calendar exports through this
connection.  Phone appointments are shown in a separate teal colour and stay
read-only; your own appointments are edited in zacOrganizer.

On the phone, export or share the calendar as an `.ics` file:

- **Syncthing**: put the `.ics` in the phone's copy of **ZacOS Share**, or in
  its **Calendar** subfolder.  Syncthing brings it to this computer, and
  zacOrganizer imports it automatically.  Re-exporting the same calendar
  replaces its old appointments instead of duplicating them.
- **KDE Connect**: use the phone's Share action and send the `.ics` to this
  computer.  KDE Connect saves it in the Downloads folder, which zacOrganizer
  also watches.
- **USB cable**: plug the phone in, choose **File transfer** on its USB
  notification, and use **Phone ▸ Import Calendar from USB Phone…** in
  zacOrganizer.  The export must be in the phone's Download or Documents
  folder.  Android does not expose the calendar database itself over USB, so
  this still starts from an exported `.ics`.

zacOrganizer's **Phone ▸ Phone Calendar Info…** window lists the folders it
watches and the files it has imported.  **Phone ▸ Sync Calendar Now** checks
again immediately.

The phone is the source of the phone appointments: editing one in zacOrganizer
offers **Duplicate to My Calendar**, which makes an editable copy.  Two-way
sync is not part of this version.

## Contacts

The Phone extra does not read the phone's contact database.  If the phone's
contacts are stored in a Google account, connect that account in zacOrganizer
(**Contacts ▸ Google Account…**) and they sync two-way through Google, the same
way the phone syncs them.  Contacts that exist only on the phone must be copied
into Google first.

## Removing it

Remove **Phone** from Software's Extras page.  Unpairing the phone is done in
the KDE Connect app; Syncthing's devices and folders are managed in its web
interface.
