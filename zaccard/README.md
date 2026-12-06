# ZacCard

ZacCard (`zacos9-zaccard`) opens and edits Macintosh HyperCard stacks. The
target is HyperCard 2.4.1 behaviour. It is a ZacOS extra: Software installs
it from the `zaccard-vVERSION` release, and removing it stops the program and
removes the application, its desktop entry and its file type.

## Layout

| Part | Path | Notes |
|---|---|---|
| Stack reader | `core/stack.*` | STAK/MAST/LIST/PAGE/CARD/BKGD/BMAP/STBL/FTBL, 1.x and 2.x; WOBA bitmap decoder; edited pictures |
| Stack writer | `core/stackwriter.*` | New stacks and saves: the same blocks, parts, text, scripts, pictures, style and font tables |
| Containers, resource forks | `core/macfile.*`, `core/resources.*` | MacBinary I–III, AppleSingle/Double, `..namedfork/rsrc`, `rsrc`, `._name`, `.AppleDouble/`, `.rsrc/name` (Old Dog's shared folders), `name.rsrc`; `ICON` |
| HyperTalk | `hypertalk/hypertalk.*` | Lexer, handlers and block structure, evaluator, message path |
| Renderer | `render/cardrenderer.*` | Qt, 1-bit output |
| Window, card view, palettes | `ui/` | Window is the HyperTalk `Host` |
| Alerts | `alert.*` | `QMessageBox` with the desktop's Platinum Qt style |

The core and HyperTalk use no Qt (library `zaccard-core`). The extra keeps
its own small Platinum-facing pieces (`alert.*`, the double-click setting in
`main.cpp`) instead of linking ZacOS's panelkit, which is not a public
library.

## Format research

The format follows **HyperCardPreview**'s `StackFormat.md` (Pierre Lorenzi et
al., MIT). ZacCard is an independent C++ implementation of that document;
its bitmap decoder was checked against HyperCardPreview's decoder. No code
was copied from **stackimport** (no license given) or **hc2html** (license
unclear). HyperCardPreview's test stacks, which include Apple's Home stack,
are **not committed**. To compare against them, point `ZACCARD_SAMPLE_STACKS`
at a local copy (test `zaccard-render`).

## Safety

- Files are read when opened; **Save** writes the stack back, and **Save As**
  writes a new one. Nothing is written without one of those commands, and
  closing a changed stack asks first.
- Saves write a HyperCard 2.x data fork and keep the original resource fork
  in a `.rsrc` file beside it. MacBinary or AppleSingle containers come back
  as a raw data fork plus that resource file.
- Every read is bounds-checked (`Reader`), and sizes and counts are capped.
  Corruption is fuzzed in `zaccard-core`.
- Private Access stacks are refused rather than decrypted.
- XCMDs/XFCNs are never loaded. HyperTalk has no shell, file or network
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
- Messages: `mouseDown`/`mouseUp` (with autoHilite, check-box and radio
  families, pop-ups), `arrowKey`, `mouseEnter`/`mouseWithin`, `idle`, and
  open/close for stack, background and card.
- Go menu, Back, arrow keys and the Message Box.
- Apple's **Home** stack: all nine cards and the Welcome screen open with
  HyperCard's built-in icons, the arrows and card buttons navigate, and the
  stack buttons open a stack by name from the current stack's folder,
  `ZACCARD_STACK_PATH`, or the usual Classic/HyperCard folders. `go home`
  raises the Home stack when it is open or nearby. Home's own menu is built
  from the stack's menu script; Home Cards, Preferences and Search Paths
  navigate.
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
  - Button and Field tools: drag out a new part, move it, double-click for
    an editable Info box (name, style, rectangle, flags, script, field
    text), Delete to remove it, and Cut/Copy/Paste/Clear.
  - Clicking an unlocked field with the Browse tool edits its text in place;
    Return commits a single-line field, Control-Return a multi-line one,
    Escape cancels. Text Style applies font, size, style and alignment to
    the selected text (or the whole field when nothing is selected).
  - Edit > New Card, Delete Card, Cut/Copy/Paste Card and Text Style;
    Objects > New Background; File > Compact, Protect and Delete Stack.
  - Printing the current card or every card in the stack.
  - Undo and Redo keep the last twenty changes.
- Card, Background and Stack Info show their facts with an editable name
  (card/background) and script. The Info boxes' **Check Script** button
  compiles the script and reports syntax errors.
- HyperTalk:
  - Expressions, chunks, `the` properties and functions.
  - `if`/`repeat`, globals, `pass`, `send`, `do`, user handlers and functions.
  - `go`, `answer`, `ask`, `put`, `get`, `add`/`subtract`/`multiply`/`divide`,
    `show`/`hide`, `set` (common part properties), `wait`, `beep`,
    `push`/`pop`, `find`, `sort`, `save`, `mark`/`unmark`, `help`, `reset`,
    `close`.
  - `go home` and `go help` open Apple's Home and Help stacks when they are
    next to the current stack (or in `ZACCARD_STACK_PATH`); otherwise
    ZacCard's own Home and Help windows. `go stack "name"` opens a stack by
    name or file in its own window, including HyperCard's `in a new window`
    form.
  - `push recent card` keeps the current card, and the commands original
    stacks use while opening — `choose`, `select`, and `start`/`stop using` —
    are accepted and do nothing rather than stopping the stack with an error.

## Known gaps

- Painting has one-pixel lines and no patterns or custom brushes.
- Home's own **Home menu** appears, but its New Link items still need
  HyperCard's file picker (`answer file`) and `open`, and Rename This Card
  and Reorder Cards still need HyperCard's card-editing commands; those
  items report that they aren't available. Home's Help button opens Apple's
  Help stack when one is nearby, or ZacCard Help otherwise.
- No script debugger, tracing or variable watcher (scripts are edited and
  checked in the Info boxes). The remaining HyperTalk commands are
  `open`, `edit`, `click`, `drag`, `type`, `dial`, `play`, `flash`,
  `palette`, `picture`, `convert`, `export`, `import`, `debug`, `read` and
  `write`; `choose` and `select` are accepted as no-ops, as are `start`/`stop
  using`. `create`/`delete` handle menu names, and `doMenu` drives a stack's
  own menu. Some of the rest are deliberately not file or network access.
  `go stack "name"` opens a stack by name or file; HyperCard's separate
  stack-name property is not implemented.
- Sounds (`snd `), PICT resources and color are not drawn; the target is
  HyperCard 2.x's black-and-white stacks.
- Saved pictures are written uncompressed, so an edited stack can be larger
  than HyperCard's own. Round-trip through ZacCard is tested; opening a
  saved stack in HyperCard 2.4.1 itself has not been checked here.
- The standard HyperCard icons that Home uses are built in; application
  icons outside that set still lay out without the icon.
- Font stand-ins:
  - Chicago: ZacOS 9 System (12 px and under).
  - Geneva: ZacOS 9 Views (9/10 px).
  - Otherwise Nimbus fonts; metrics differ slightly from the originals.
- HyperTalk gaps:
  - `visual` effects are accepted but not shown; references to objects on
    other cards are not implemented. `go home`, `go help` and `go stack
    "name"` do open other stacks.
  - `the menus` and `there is a menu` report no menus. A stack's own menu is
    drawn and its items run, but menu-status scripts don't see it.
  - Built-in commands can't be intercepted by handlers.
  - Unsupported commands say so in an error.
- Not supported: AddColor, sounds (`snd `), `PICT` resources, Private Access
  stacks, and the script editor or debugger.

## Build and test

```sh
scripts/build.sh                 # from the repository root
meson test -C build zaccard zaccard-core zaccard-hypertalk zaccard-render zaccard-writer
scripts/install-user.sh zaccard  # try it for this user, no sudo
scripts/release.sh zaccard 0.1.0 "What's new."
```
