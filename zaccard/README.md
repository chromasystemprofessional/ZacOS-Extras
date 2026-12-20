# ZacCard

ZacCard (`zacos9-zaccard`) opens and edits Macintosh HyperCard stacks. The
target is HyperCard 2.4.1 behaviour. It is a ZacOS extra: Software installs
it from the `zaccard-vVERSION` release, and removing it stops the program and
removes the application, its desktop entry and its file type.

Dedicated to Bill Atkinson (1951–2025), the creator of HyperCard and
QuickDraw.

## Layout

| Part | Path | Notes |
|---|---|---|
| Stack reader | `core/stack.*` | STAK/MAST/LIST/PAGE/CARD/BKGD/BMAP/STBL/FTBL, 1.x and 2.x; WOBA bitmap decoder; edited pictures |
| Stack writer | `core/stackwriter.*` | New stacks and saves: the same blocks, parts, text, scripts, pictures, style and font tables |
| Containers, resource forks | `core/macfile.*`, `core/resources.*` | MacBinary I–III, AppleSingle/Double, `..namedfork/rsrc`, `rsrc`, `._name`, `.AppleDouble/`, `.rsrc/name` (Old Dog's shared folders), `name.rsrc`; `ICON` |
| HyperTalk | `hypertalk/hypertalk.*` | Lexer, handlers and block structure, evaluator, message path |
| Renderer | `render/cardrenderer.*` | Qt, 1-bit output |
| Native PICT | `render/pictimage.*` | Version 1/2 bitmap, indexed and direct-colour PICT decoding for `picture` windows |
| Window, card view, palettes | `ui/` | Window is the HyperTalk `Host` |
| Alerts | `alert.*` | `QMessageBox` with the desktop's Platinum Qt style |

The core and HyperTalk use no Qt (library `zaccard-core`). The extra keeps
its own small Platinum-facing pieces (`alert.*`, the double-click setting in
`main.cpp`) instead of linking ZacOS's panelkit, which is not a public
library.

## XCMD/XFCN host

`docs/xcmd-host.md` describes running original 68k external commands in a
sandboxed Toolbox host. HyperTalk dispatches unknown commands/functions to
`Host::external`; `core/xcmd.*` inventories and finds XCMD/XFCN resources,
`core/xcmdclient.*` starts `zacos9-zaccard-xcmd` (built from the After Dark
68k Toolbox in ZacOS 9), and `--info` lists a stack's externals.
`tools/xcmd-census.py` scans a library or HFS image to show which externals
real stacks use, and `tools/xcmd-matrix.py` runs the curated real-external
compatibility cases into `docs/xcmd-compat.md`.

Each ZacCard window keeps one helper process alive, so XCMDs that install
trap patches or retain GWorlds (such as `ColorizeHC`) keep state between
commands. The helper confines untrusted externals with Landlock read-only
access to the Mac volume, seccomp network/exec syscall denial, `no_new_privs`
and resource limits; its 640x480
colour screen is composited onto ZacCard's 1-bit card renderer, and patched
`CopyBits` flushes receive the live card bitmap. `DrawPictRes` and
`ColorizeHC` (`Add`/`Erase`) are working end to end, along with `Search`,
`FlashRect`, `FontExists`, `Resources`, `XDiskSpace`, `GetCaption`, `Ants`
and `ShowList` (with live or scripted input), and the helper has Window/Control,
Event, Dialog, List Manager and QuickTime Movie Toolbox support for
`TextWindow`, interactive dialogs, classic list dialogs, QuickTime Tools'
`MovieInfo`/`MoviePath` and the Pyramids `movie` command. That includes
QuickTime XCMD windows (`show`/`hide`/`close window`, `send` to window and
window properties) and Cinepak/QuickTime Animation video decoding, frame
drawing, playback timing and `closeOnFinish` callbacks, with the card colour
overlay refreshed from a 30 Hz timer. Live Qt mouse and key events are
forwarded to the helper while an external is running. Sidecar resource forks
are available to `OpenResFile`/`Resources`, each external call restores the
stack's own resource fork as current (so `DrawPictRes empty,...` still finds
the stack's named PICTs after a script opens another file), and stacks or
resources opened directly from a Linux-mounted HFS CD are read from the
loop-backed CD image when the kernel mount exposes only data forks.
`GetVolInfo`/`HGetVInfo` answer `XDiskSpace`, and `GetFNum`/`RealFont` cover
`FontExists`. QuickTime `moov`
metadata is read from data forks or resource-fork sidecars. QuickTime audio
tracks (`raw ` 8-bit and 16-bit `twos`/`sowt` PCM) are decoded, resampled to
44.1 kHz stereo and played through SDL while the movie runs, with seeks,
pauses and window closes flushing queued audio. HyperTalk shares globals
across stack windows, keeps the Home stack at the bottom of the message path,
resolves colon-path stacks/photos across windows and accepts omitted comma
arguments, concatenated object names and native `play` statements; external
command arguments evaluate HyperTalk word constants such as `empty` and `true`
while leaving other bare words literal; the PICT
decoder also draws direct-colour (`DirectBitsRect`) pictures such as
Pyramids' main menu. The bundled MacroMind Player runtime for VideoWorks/
Director (`VWMD`) movies also runs in the helper: Pyramids' `Opening` animation
loads from its resource fork, plays and returns cleanly, and opening `Click Me`
alone auto-loads the sibling `Home` stack hidden so `PlayMovie`, `ColorizeHC`
and the rest of Home's externals are available before the launcher's `openCard`
runs. Other QuickTime audio codecs and the MovieController UI remain missing. Set
`ZACCARD_XCMD_HELPER` to the built `zacos9-zaccard-xcmd` when running from a
build tree; otherwise it is found on `PATH`. `ZACCARD_XCMD_VOLUME_ROOT` and
`ZACCARD_XCMD_VOLUME_NAME` override volume detection, and
`ZACCARD_XCMD_FONTS` supplies classic `FONT`/`NFNT` resource forks for text;
without them the helper falls back to a built-in 7x13 bitmap font so
QuickDraw text (TextWindow, dialogs and externals) remains readable.

External windows are interactive: hit testing (`FindWindow`, `FindControl`,
title-bar `TrackGoAway` and `FrontWindow`), classic 20-pixel title bars and
close boxes, scrollbar drawing, synchronous `TrackControl` action callbacks and
paused-handler scrollbar thumb dragging let `TextWindow` and movie windows
scroll, play and close. Mouse-wheel scrolling and focused-window
arrow/PageUp/PageDown scrolling work through synthetic scrollbar clicks, while
other keys are forwarded to the focused XCMD window. Clicks on its media icons
and red link words route
back to HyperTalk (`WinCommand`), including Home's map/photo/glossary links,
slideshow navigation and video Quit; `ScrollRect` snapshots and clears to the
background colour so transparent text does not smear. `send print to window`
prints an XCMD window's pixmap through Qt's print dialog. `ShowHide` keeps
`VisibleOn`/`VisibleOff` window state in sync, messages to closed windows are
silent no-ops, and the first visible stack opened at launch receives `startUp`.
HyperTalk also accepts two-argument `doMenu` through stack handlers, dispatches
`escape` on the Escape key, treats out-of-range `delete chunk` as a no-op,
parses `the visible of window <name> is true` without swallowing `is true`,
ends a quoted object name before a following `&` (so
`first line of field "FileName" & ".PICT"` names the field `FileName`),
implements `the mouseClick` (latching a click made while the current handler
runs), decodes and draws `picture` windows from PICT files or resources
(borderless card overlays and scrollable viewer windows, reusing a window
when the same picture name and style are shown again), handles scripted
`click at` on buttons and word selection in fields, reads and writes a
field's `scroll` in pixels, keeps arithmetic outside unquoted object names
(so `the scroll of bg fld 1 + 26` is field 1 plus 26), accepts
`go to card ... of stack ... in a new window`, splits menu messages on
returns as well as commas, repaints button hilites as scripts set them (so
History of Psychology's Flashy Madness strobes visibly), and supports
`keyDown`, `open`, and `snd ` playback, shares `push card`/`pop card` across
stack windows so Help's Back button returns to the previous card, resolves
`start using stack` library stacks so their stack scripts, XCMDs and `snd `
resources join the message path and resource search (including Farallon's
FPlay sound command, played through ZacCard's native `snd ` decoder with
standard, extended, MACE 3:1/6:1 and SoundEdit 4:1/8:1 compressed
resources), and keeps a background window's old card from receiving
`closeCard` when navigation moves it to another card (preserving Pyramids'
Home state across Slideshow/Video).

## Format research

HyperTalk behaviour is checked against *The Complete HyperCard Handbook*,
Expanded 2nd Edition (Danny Goodman); comments cite its page numbers where a
rule is easy to get wrong (object references, `go`, `sort`, `delete`, the
`number of` forms). The stack file format follows **HyperCardPreview**'s
`StackFormat.md` (Pierre Lorenzi et al., MIT). ZacCard is an independent C++
implementation of that document;
its bitmap decoder was checked against HyperCardPreview's decoder. No code
was copied from **stackimport** (no license given) or **hc2html** (license
unclear). HyperCardPreview's test stacks, which include Apple's Home stack,
are **not committed**. To compare against them, point `ZACCARD_SAMPLE_STACKS`
at a local copy (test `zaccard-render`).

## Safety

- Files are read when opened. Existing writable stacks save themselves a
  couple of seconds after a change and again on close, without asking, as
  HyperCard did; a new untitled stack still asks where to save. **Save** and
  **Save As** are available for an immediate copy.
- Saves write a HyperCard 2.x data fork and the resource fork in a `.rsrc`
  file beside it (or inside MacBinary/AppleSingle). Color resources are
  updated when colors change.
- Every read is bounds-checked (`Reader`), and sizes and counts are capped.
  Corruption is fuzzed in `zaccard-core`.
- Password-protected and Private Access stacks use HyperCard's password hash
  and encrypted-header procedure; the password is requested when opening,
  and saving a Private Access stack re-encrypts its header. A missing or
  wrong password is rejected without guessing at the header.
- XCMDs/XFCNs are never loaded in-process; they run only in the separate
  `zacos9-zaccard-xcmd` helper. HyperTalk has no shell, file or network
  access.
- **File > Run Stack Scripts** and `--no-scripts` turn scripts off.

## Desktop integration

- `data/zacos9-zaccard.xml` defines `application/x-hypercard-stack`, matched
  by content: `STAK` at offset 4, or MacBinary type/creator `STAKWILD`.
- `data/zaccard.desktop` registers the application.
- The icons are installed in the hicolor theme (16 and 32 px, original art).
- ZacOS's `zacos9-mimeapps.list` names ZacCard as the default, so a stack
  opens in it from the Sniffer. On a system that predates that line, Open
  With… finds it.
- `ZACCARD_STACK_PATH` adds colon-separated folders where `go to stack
  "name"` and Go > Home look for stacks, after the current stack's folder.

## What works

- Browse tool:
  - Every card and background, with pictures (pixel-exact against
    HyperCardPreview's reference).
  - All 12 button styles and 5 field styles, styled text, show lines,
    scrolling fields, and auto-select lists.
  - Icons from the stack's resource fork.
  - The classic Macintosh pointing-hand cursor over enabled buttons and
    scripted locked fields, an I-beam over editable text, and an arrow
    elsewhere.
- Messages: `mouseDown`/`mouseUp` (with autoHilite, check-box and radio
  families, pop-ups), `keyDown`, `arrowKey`, `mouseEnter`/`mouseWithin`,
  `idle`, and open/close for stack, background and card. `the destination` /
  `destination()` names the target stack during closeCard, closeBackground,
  closeStack and suspendStack transitions, and the current stack otherwise.
  Floating native **Message Watcher** and **Variable Watcher** windows can
  be shown/hidden with `show/hide [window] "…"`, keep the last 150 messages
  (handled/unhandled, with `hideIdle`/`hideUnused` filters), and display
  globals/locals updated as scripts assign them (`rect`, `loc`, `hBarLoc`,
  `vBarLoc` are readable/settable). `debug checkpoint` (at userLevel 5) opens
  a native Debugger window showing the handler's script at the current line;
  Continue, Step, Trace and Stop drive the interpreter, with Step pausing at
  the next statement and Trace pausing inside called handlers.
- Key-event commands: `keyDown`, `commandKeyDown`, `controlKey`,
  `functionKey`, `arrowKey`, `enterInField`, `returnInField`, `enterKey`,
  `returnKey` and `tabKey` dispatch their messages and fall back to built-in
  behavior: key input, menu shortcuts, card navigation/back, field editor
  commit or newline, Message Box typing and Enter/Return execution, or
  moving to the next editable field.
- Button families: assigning a 1–15 `family` turns autoHilite on, setting
  `hilite` true or clicking any autoHilite member leaves only that button
  highlighted, and `selectedButton` returns its `card`/`bkgnd button`
  descriptor through both `the selectedButton of family N` and
  `selectedButton(family)` forms. Assigning family 0 restores the prior
  autoHilite state.
- `picture` windows: PICT files and `PICT` resources decode with the native
  decoder. The borderless `rect` style is drawn over the card in card
  coordinates; framed styles such as `zoom` open a separate viewer with
  scroll bars and a close box, sending `closePicture` when closed. Picture
  window properties (`rect`, `globalRect`, `loc`, `visible`, `scroll`,
  `scale`, `zoom`, `bitDepth`, `pictureWidth`, `pictureHeight`) are
  readable and settable.
- Go menu, Back, arrow keys and the Message Box.
- Apple's **Home** stack: all nine cards, the Welcome screen and the Stack
  Kit open with HyperCard's built-in icons; their stack buttons find stacks
  in subfolders such as HyperCard Stacks and More Stacks as well as the
  current folder, `ZACCARD_STACK_PATH`, and the usual Classic/HyperCard
  folders. The arrows and card buttons navigate, Preferences changes the
  user level and the typing options, Search Paths switches between Stacks,
  Applications and Documents, and `go home` raises Home from any stack.
  Home's own menu is built from the stack's menu script: it marks the
  current card, enables Rename and Reorder only on the Home cards, renames
  and reorders cards, and New Link chooses a file with `answer file` and
  creates its button. `startUp` runs once so Home reads the saved
  preferences. The Stack Templates gallery navigates by `clickLine`, and
  its native palette (Create Stack, prev/next, Templates, Home, About)
  writes a new one-card stack from the current template background.
  Power Tools opens its topics and its List of Tools navigation palette
  (previous, next, categories). Super Grouper and Window Manager are native
  ZacCard palettes: Super Grouper selects real buttons and fields and moves,
  aligns, spaces, duplicates or deletes the group; Window Manager lists the
  open stacks and raises, closes, cascades or positions them. The remaining
  tools (Paint Palettes, Menu Maker, Resource Mover and the XFCN demos) use
  Apple XCMDs and are not emulated.
- Authoring:
  - The floating 3 × 6 **Tools** palette opens with the first stack. There
    is no Tools menu; **Control-Shift-T** shows or hides the palette.
  - **File > New Stack…** and a blank untitled stack when ZacCard starts with
    no document; **Save** and **Save As…** write it back, keeping the
    original MacBinary or AppleSingle container and resource fork.
  - Painting with Pencil, Brush, Eraser, Line, Spray, Rectangle, Round
    Rectangle, Oval, Curve, Bucket, Text, Regular Polygon and Polygon, on
    the card or (Edit > Background) the background. Select and Lasso make a
    pixel selection; drag it to move it, Cut/Copy/Paste it, Delete to clear
    it, or Escape to drop it.
  - Paint properties (`pattern`, `brush`, `lineSize`, `filled`, `centered`,
    `grid`, `polySides`, `multiple`, `multiSpace`, `dragSpeed`, `textFont`,
    `textSize`, `textStyle`, `textAlign`, `textHeight`) are readable and
    settable; `reset paint` restores defaults. Filled shapes, brushes and
    the Bucket use the stack's 8×8 patterns (with an internal fallback for
    stacks without a pattern table); `multiple` leaves nested copies
    `multiSpace` pixels apart, `dragSpeed` throttles scripted drags, and
    the 32 brushes select HyperCard's 16×16 stamps in palette order (four
    sizes each of squares, circles, `/` and `\` diagonals, vertical and
    horizontal lines, plus dotted diagonals, dotted rules, scattered dots
    and the 2×2 dot; brush 8 is the default 4×4 round). The Patterns palette
    (Shift-Tab or `show window "Patterns"`) displays the stack's 40 patterns
    and selects `the pattern`; double-clicking a swatch opens an 8x8 editor
    (with Clear/Invert) and writes the pattern back to the stack. The Paint
    Text tool sets an insertion point on the card and types with the paint
    text properties; `click at` and `type` drive it from scripts.
  - Button and Field tools: drag out a new part, move it, double-click for
    an editable Info box (name, style, icon, family, rectangle, font, text
    size/style/alignment, flags, script, field text), Delete to remove it,
    and Cut/Copy/Paste/Clear.
  - Clicking an unlocked field with the Browse tool edits its text in place;
    Return commits a single-line field, Control-Return a multi-line one,
    Escape cancels. Text Style applies font, size, style and alignment to
    the selected text (or the whole field when nothing is selected).
  - Edit > New Card, Delete Card, Cut/Copy/Paste Card and Text Style;
    Objects > New Background; File > Compact, Protect and Delete Stack.
    Protect Stack sets or removes a password, optionally turns on Private
    Access encryption, and saves the protection flags with the stack.
  - Printing the current card or every card in the stack, through the Print
    menu or HyperTalk's `print card`, `print all cards`, `print marked cards`,
    `print N cards`, `print field`/`button`, `print expression` and
    `open/close printing`. `open report printing` lays out cards using a
    stack's PRNT/PRFT report templates (with per-item HyperTalk expressions,
    frames, inversion and fonts); `copy template` copies a template to
    another stack, and `the reportTemplates` lists them. The printing
    properties `printMargins`, `printTextAlign`, `printTextFont`,
    `printTextSize`, `printTextHeight`, `printTextStyle` and
    `reset printing` work.
  - Undo and Redo keep the last twenty changes.
- Card, Background and Stack Info show their facts with an editable name
  (card/background) and script. The Info boxes' **Check Script** button
  compiles the script and reports syntax errors.
- HyperTalk:
  - Expressions, chunks, `the` properties and functions.
  - `if`/`repeat`, globals, `pass`, `send`, `do`, user handlers and functions.
  - `go`, `answer` (including `answer file`, `answer folder` and
    `answer program`), `ask` (including `ask password` with HyperCard's
    Atkinson hash and `ask password clear`), `put`, `get`,
    `add`/`subtract`/`multiply`/`divide`, `show`/`hide`, `set` (common part
    properties), `wait`, `beep`, `push`/`pop`, `find`, `sort`,
    `save`, `mark`/`unmark`, `help`, `reset` (painting and printing),
    `close` (stack, file, window and printing), `delete` chunks,
    `delete button`/`delete field` parts (sending `deleteButton` or
    `deleteField` first), `copy template`, `run`, `request`/`reply`, and
    `enable`/`disable` for buttons and menu items. `open printing` and
    `close printing` queue and emit a real print job instead of closing the
    stack.
  - Object references chain with `of` as in the handbook (page 400):
    `bg fld "Paths" of cd "Stacks" of bg "Paths"`, and background-field
    contents follow the named card; fields and properties in another open
    stack window resolve too. `the number of this card` and
    `the number of this bg` give positions; `the stacks` lists open stacks
    frontmost first; `the menus` and `there is a menu` see the real menu bar.
  - The Home stack's menu calls (`create menu`, `menuItem` check marks,
    enabled state, ⌘ keys, `put item after menu` and `the menumessage of
    menuItem`) reach the window's menu bar.
  - `flash n` inverts the card window and restores it n times.
    `dial` synthesizes DTMF touch tones for phone numbers (modem dialing is
    accepted without a serial backend).
  - `export paint to file name` writes the current card (or background
    while Background editing is chosen) as a MacPaint document;
    `import paint from file name` loads a MacPaint picture onto the current
    card or background bitmap as the current selection. Both require a
    paint or selection tool.
  - `drag from x,y to x,y [with shiftKey, optionKey or commandKey]` performs
    the drag with the current tool (painting, moving parts or selecting);
    the actual pointer does not move. `type text` inserts at the active
    field editor's insertion point, and `type key with commandKey` sends
    `commandKeyDown` then triggers the matching menu shortcut.
  - Text selection: `select` records the field and line, highlights it
    and scrolls it into view; `select text of`, `select before/after text`
    and chunk forms place the field editor's cursor or selected range, and
    `select button`/`select field` selects an object; `select line` on a
    pop-up button chooses its menu line, and `select empty` clears the
    field selection (preserving list-field and pop-up highlights).
    `the selectedText`, `the selectedLine`, `the selectedChunk` and
    `the selectedField` read it, including their explicit `of button`/
    `of field` and function forms. Part properties include `autoSelect`,
    `multipleLines`, `fixedLineHeight`, `sharedText`, `sharedHilite`,
    `wideMargins`, `dontSearch`, `autoTab` and `titleWidth`.
    `the clickLine` and its relatives name
    the line under the press; `the clickLoc` is the last click; `click at`
    opens an unlocked field's editor, selects the word under a locked field
    point (`the selection` returns it), or clicks a button.
    ReadyMade Buttons, Stack Templates and People at Leisure use these.
  - Menu items by name or place (`last menuItem`), quoted words stay one
    word even when an HFS path contains spaces, and `the stacks` lists
    open stacks as colon paths, which Apple's `wrongStack()` tests compare.
    `the windows` lists the open windows for Power Tools' palette tests.
  - `doMenu` dispatches to stack handlers (including the optional menu-name
    argument) before HyperCard's built-in action; `push card` and `pop card`
    cross stack windows. `edit script of object` opens the matching Info box
    (card, background, stack, button or field) for editing its script.
  - Command statements are sent up the message path before ZacCard's
    built-in action, so handlers can intercept commands and `pass` to let
    them through; `the param of n` / `param(n)` see the raw command words.
  - `go home` and `go help` open Apple's Home and Help stacks when they are
    next to the current stack (or in `ZACCARD_STACK_PATH`); otherwise
    ZacCard's own Home and Help windows. `go stack "name"` opens a stack by
    name or file in its own window, including HyperCard's `in a new window`
    form. `go back`, `go forth`/`go recent card` and the up/down arrow-key
    default actions move through the recent-card history.
  - `push recent card` keeps the current card, and the commands original
    stacks use while opening — `choose`, and `start`/`stop using` — are
    accepted; screen locking is a no-op. `palette` shows the native Super
    Grouper and Window Manager palettes, and opens custom PLTE/PICT palette
    resources (with optional point placement): the PICT image is displayed,
    invisible PLTE buttons run their HyperTalk commands, `openPalette`/
    `closePalette` are sent, and `buttonCount`, `commands`, `hilitedButton`,
    `properties`, `rect`, `loc` and `visible` window properties work.
  - `visual [effect]` queues transitions for the next `go`: dissolve,
    checkerboard, wipes, pushes, scrolls, iris, barn door, venetian blinds,
    zoom and shrink/stretch effects, optionally to black, white, gray or the
    inverted card, with fast/slow speeds and stacked effects. The pointer
    stays put; unknown effects fall back to a dissolve.
  - `play` decodes `snd ` resources (format 1 and 2, standard, extended,
    MACE 3:1/6:1 and SoundEdit 4:1/8:1 compressed headers) and plays them
    through SDL's audio output; `play stop` flushes the queue.
  - `open` opens stacks, displays PICT files as picture windows, opens text
    documents in a native read-only viewer (including `with "SimpleText"`,
    `"TeachText"` or `"TextEdit"`), reads text files with `open file`/`read
    from file`/`close file`, and explains that standalone classic Mac
    applications (such as Farallon MediaTracks tutorials) cannot run in
    ZacCard.  Text-file streams track read and write
    positions per open file; `read` supports `at` (including negative offsets
    from the end), `for`, and `until` (single character or constant,
    including the delimiter in `it`).  `write` replaces contents on the first
    sequential write, continues sequentially afterward, accepts
    `at` offsets/`eof`/`end`, and reports errors through `the result`.
  - `convert` changes dates and times between `seconds`, `dateItems`,
    short/long/abbreviated dates and times, and date+time pairs, with an
    optional `from` format. Container and chunk input is written back in
    place; literal input goes to `it`; an impossible date sets `the result`
    to `Invalid date`.

- AddColor color databases (`HCcd`/`HCbg`): colored buttons, fields,
  rectangles and PICT resources/files are drawn under the black-and-white
  card in the documented `colorCard`/`colorCardLayered`/`colorBackground`
  orders and saved back to the stack's resource fork. PICT files are looked
  up beside the stack and scaled into their bounds, with transparent white
  and opaque modes. The AddColor selectors cover adding, changing, removing,
  hiding (`enableObject`/`disableObject`), layering/moving/sorting/compacting,
  `getObjectClicked` with all five type filters, `getObjectBounds/Color/
  Bevel/Type/PictName`, `getButtonIndex`/`getFieldIndex`, duplicate-picture
  checks, `install` color depth and `depth`, and `enable`/`disable`/`remove`.
  Temporary `colorButton`/`colorField`/`colorRect`/`colorPict`/`colorPictFile`
  previews display immediately and are cleared by a color redraw, which also
  accepts Color Tools transition effects and durations. `AddColorpalette`
  opens a native 256-color palette with Button/Field/Pict/Rect modes; the
  Color menu opens it in any stack, and Color Tools' Install button adds a
  Color Tools button to Home plus the Home script marker. In the palette,
  Pict and Rect modes select picture and rectangle overlays (with a dashed
  selection outline on the card), dragging the middle of a selected overlay
  moves it and dragging an edge or corner resizes it; swatches and Custom
  Color edit the selected overlay, and New Rect, Place Picture…, Delete,
  Front/Back, Forward/Backward and Item Info… drive the color database
  directly.
  Double-clicking the Pict/Rect mode buttons or empty card creates or places
  an overlay; double-clicking a selected overlay opens Item Info. Paint opens
  a native PICT editor for the selected PICT resource/file (or a new picture)
  with pencil, brush, eraser, line, rectangle, oval, bucket fill, color
  palette/color picker, undo, marquee selection, crop/clear, proportional or
  free resize, and PICT/PNG/other image import/export; Save writes the edited
  image back as a version-2 PICT resource or file, and new pictures are saved
  as stack PICT resources.

## Known gaps

- The native Patterns palette (Shift-Tab, `show window "Patterns"`) shows
  the stack's 40 patterns, selects `the pattern`, and double-clicking a
  swatch opens an 8x8 pattern editor (Clear/Invert) whose changes are saved
  with the stack. Paint text supports typing/flush-left/multi-line editing;
  the full quick-draw caret/mouse selection editing UI is simplified.
- `open` can open stacks, PICT files and text documents (in a native viewer)
  and read text files. It cannot launch classic Macintosh applications or
  documents with an arbitrary classic Mac application; self-running Farallon
  MediaTracks tutorial applications and APPL files show an explanation
  instead.
- Color Tools' Install button adds a Color Tools button to Home and the
  Home script marker, and every stack window has a Color menu with Open
  Color Tools, Close Color Tools and overlay control. The native Color
  Editor palette selects and edits button/field/rectangle/picture overlays
  and drives the color database; the native PICT editor paints, selects,
  resizes, crops, imports and exports PICT resources/files, while the AddColor
  scripting database, PICT display/previews and color-redraw transitions
  work.
- Native Message Watcher/Variable Watcher windows and the Debugger window
  are implemented, with `debug checkpoint` pausing and Continue/Step/Trace/
  Stop controls; the `debugger`, `messageWatcher`, `variableWatcher` and
  `traceDelay` properties keep their values (traceDelay is not applied to
  stepping). `edit script of object` opens the object's Info box for its
  script. `palette` opens the native Super Grouper and Window Manager
  palettes as well as custom PLTE/PICT palettes; unknown palette names are
  no-ops. `start`/`stop using` are accepted, as is screen locking. `choose`
  switches ZacCard's tool. `doMenu` drives a stack's own menu and the common
  built-in card commands.
- `picture` decodes PICT v1/v2 bitmaps, indexed and direct-colour PixMaps
  (including font-name, line-justify, glyph-state and reserved opcodes),
  compressed QuickTime PICT still images (`0x8200` JPEG/PNG payloads), and
  edited pictures are encoded as direct-colour v2 PICTs; AddColor pictures
  draw resources and files with scaling and transparency, while animated
  and other QuickTime-only PICT nuances remain simplified. `open` cannot
  launch classic Mac applications.
- Saved stack pictures use WOBA row compression (white/black rows, repeated
  bytes and repeated-row opcodes); PICT resources/files written by the PICT
  editor use component-packed PackBits v2 PICTs (24-bit data in 32-bit
  pixels). Round-trip through ZacCard is tested; opening a saved stack in
  HyperCard 2.4.1 itself has not been checked here.
- Damaged resource forks whose map/data split is offset (some classic
  shared-folder copies, including the New Features AddColor XCMD and Color
  Tools PICT/AddColor resources) are recovered by finding the map header
  copy and tolerating small inter-resource shifts. Copies with the
  four-byte `\x01src` marker inserted after every 64K of the original
  stream are cleaned first, so resources crossing a 64K boundary stay
  intact (all Color Tools and New Features PICTs decode).
- The standard HyperCard icons that Home uses are built in; application
  icons outside that set still lay out without the icon.
- Font stand-ins:
  - Chicago: ZacOS 9 System (12 px and under).
  - Geneva: ZacOS 9 Views (9/10 px).
  - Korinna and its bold/italic faces: P052 (Palatino).
  - Otherwise Nimbus fonts; metrics differ slightly from the originals.
- HyperTalk gaps:
  - `go home`, `go help` and `go stack "name"` open other stacks; object
    references reach cards, backgrounds and parts in other open stacks.
  - Unsupported commands say so in an error.
- Not supported: launching classic Mac applications.

## Build and test

```sh
scripts/build.sh                 # from the repository root
meson test -C build zaccard zaccard-core zaccard-hypertalk zaccard-render zaccard-writer
scripts/install-user.sh zaccard  # try it for this user, no sudo
scripts/release.sh zaccard 0.1.0 "What's new."
```
