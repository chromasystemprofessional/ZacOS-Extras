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
  - The classic Macintosh pointing-hand cursor over enabled buttons and
    scripted locked fields, an I-beam over editable text, and an arrow
    elsewhere.
- Messages: `mouseDown`/`mouseUp` (with autoHilite, check-box and radio
  families, pop-ups), `arrowKey`, `mouseEnter`/`mouseWithin`, `idle`, and
  open/close for stack, background and card.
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
  - Printing the current card or every card in the stack.
  - Undo and Redo keep the last twenty changes.
- Card, Background and Stack Info show their facts with an editable name
  (card/background) and script. The Info boxes' **Check Script** button
  compiles the script and reports syntax errors.
- HyperTalk:
  - Expressions, chunks, `the` properties and functions.
  - `if`/`repeat`, globals, `pass`, `send`, `do`, user handlers and functions.
  - `go`, `answer` (including `answer file`), `ask`, `put`, `get`,
    `add`/`subtract`/`multiply`/`divide`, `show`/`hide`, `set` (common part
    properties), `wait`, `beep`, `push`/`pop`, `find`, `sort`,
    `save`, `mark`/`unmark`, `help`, `reset`, `close`, `delete` chunks, and
    `enable`/`disable` for buttons and menu items.
  - Object references chain with `of` as in the handbook (page 400):
    `bg fld "Paths" of cd "Stacks" of bg "Paths"`, and background-field
    contents follow the named card. `the number of this card` and
    `the number of this bg` give positions; `the stacks` lists open stacks
    frontmost first; `the menus` and `there is a menu` see the real menu bar.
  - The Home stack's menu calls (`create menu`, `menuItem` check marks,
    enabled state and ⌘ keys) reach the window's menu bar.
  - Text selection: `select` records the field and line, and
    `the selectedText`, `the selectedLine`, `the selectedChunk` and
    `the selectedField` read it; `the clickLine` and its relatives name
    the line under the press; `is within` compares a point with a
    rectangle. ReadyMade Buttons and Stack Templates use these.
  - Menu items by name or place (`last menuItem`), quoted words stay one
    word even when an HFS path contains spaces, and `the stacks` lists
    open stacks as colon paths, which Apple's `wrongStack()` tests compare.
    `the windows` lists the open windows for Power Tools' palette tests.
  - `go home` and `go help` open Apple's Home and Help stacks when they are
    next to the current stack (or in `ZACCARD_STACK_PATH`); otherwise
    ZacCard's own Home and Help windows. `go stack "name"` opens a stack by
    name or file in its own window, including HyperCard's `in a new window`
    form.
  - `push recent card` keeps the current card, and the commands original
    stacks use while opening — `choose`, `select`, and `start`/`stop using` —
    are accepted and do nothing rather than stopping the stack with an error.

- AddColor color databases (`HCcd`/`HCbg`): colored buttons, fields and
  rectangles are drawn under the black-and-white card and saved back to the
  stack's resource fork. The core AddColor selectors for adding, changing,
  removing and layering color objects are implemented, and `AddColorpalette`
  opens a native 256-color palette with Button/Field/Picture/Rectangle modes.
  The Color menu opens it in any stack, and Color Tools' Install button adds
  a Color Tools button to Home plus the Home script marker.

## Known gaps

- Painting has one-pixel lines and no patterns or custom brushes.
- New Link can choose a file and create its button, but the `open` command
  is not implemented: buttons linked to applications or documents report
  that, while buttons linked to stacks use `go` and work.
- Color Tools' Install button adds a Color Tools button to Home and the
  Home script marker, and every stack window has a Color menu with Open
  Color Tools, Close Color Tools and overlay control. The native palette
  can color a selected button or field directly. The rest of Apple's
  Color Tools editor (picture editing, temporary previews, transitions)
  and PICT color pictures are still missing.
- Object references can name another card or background in the same open
  stack, but not an object in a different stack (Home's `of stack "Home"`
  works while Home is the current stack). HyperCard's `destination()` and
  the 2.4 button-family `selectedButton` are not implemented, and the
  New Features stack's AddColor XCMD is not loaded.
- No script debugger, tracing or variable watcher (scripts are edited and
  checked in the Info boxes). The remaining HyperTalk commands are
  `open`, `edit`, `click`, `drag`, `type`, `dial`, `play`, `flash`,
  `palette`, `picture`, `convert`, `export`, `import`, `debug`, `read` and
  `write`; `select` is accepted as a no-op, as are `start`/`stop using`.
  `choose` switches ZacCard's tool. `doMenu` drives a stack's own menu and
  the common built-in card commands.
- Sounds (`snd `) and PICT resources are not drawn; AddColor rectangles,
  buttons and fields are drawn, but color PICT objects and PICT scaling are
  still missing.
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
  - `visual` effects are accepted but not shown.
  - An object reference can reach another card or background in the current
    stack, not an object in a different stack. `go home`, `go help` and
    `go stack "name"` do open other stacks.
  - Built-in commands can't be intercepted by handlers.
  - Unsupported commands say so in an error.
- Not supported: sounds (`snd `), `PICT` resources, Private Access stacks,
  and the script editor or debugger.

## Build and test

```sh
scripts/build.sh                 # from the repository root
meson test -C build zaccard zaccard-core zaccard-hypertalk zaccard-render zaccard-writer
scripts/install-user.sh zaccard  # try it for this user, no sudo
scripts/release.sh zaccard 0.1.0 "What's new."
```
