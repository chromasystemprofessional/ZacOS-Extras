# ZacCard

ZacCard (`zacos9-zaccard`) opens Macintosh HyperCard stacks read-only. The
target is HyperCard 2.4.1 behaviour. It is a ZacOS extra: Software installs
it from the `zaccard-vVERSION` release, and removing it stops the program and
removes the application, its desktop entry and its file type.

## Layout

| Part | Path | Notes |
|---|---|---|
| Stack reader | `core/stack.*` | STAK/MAST/LIST/PAGE/CARD/BKGD/BMAP/STBL/FTBL, 1.x and 2.x; WOBA bitmap decoder |
| Containers, resource forks | `core/macfile.*`, `core/resources.*` | MacBinary I–III, AppleSingle/Double, `..namedfork/rsrc`, `rsrc`, `._name`, `.AppleDouble/`, `name.rsrc`; `ICON` |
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

- Files are only read; nothing is ever written back. Scripts change text and
  properties in memory only.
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

## What works

- Browse tool:
  - Every card and background, with pictures (pixel-exact against
    HyperCardPreview's reference).
  - All 12 button styles and 5 field styles, styled text, show lines,
    scrolling fields, and auto-select lists.
  - Icons from the stack's resource fork.
- Messages: `mouseDown`/`mouseUp` (with autoHilite, check-box and radio
  families, pop-ups), `arrowKey`, and open/close for stack, background and
  card.
- Go menu, Back, arrow keys and the Message Box.
- Button and Field tools: select a part and read its Info (script shown
  read-only), plus Card, Bkgnd and Stack Info.
- HyperTalk:
  - Expressions, chunks, `the` properties and functions.
  - `if`/`repeat`, globals, `pass`, `send`, `do`, user handlers and functions.
  - `go`, `answer`, `ask`, `put`, `get`, `add`/`subtract`/`multiply`/`divide`,
    `show`/`hide`, `set` (common part properties), `wait`, `beep`,
    `push`/`pop`.

## Known gaps

- No editing, painting, saving, or new stacks. Paint tools are shown disabled.
- HyperCard's own icons, from the application's resources (Home's buttons),
  aren't available. Buttons that need them lay out without the icon.
- Font stand-ins:
  - Chicago: ZacOS 9 System (12 px and under).
  - Geneva: ZacOS 9 Views (9/10 px).
  - Otherwise Nimbus fonts; metrics differ slightly from the originals.
- HyperTalk gaps:
  - Not implemented: `find`, `sort`, `visual` effects (accepted, not shown),
    `idle`/`mouseEnter`/`mouseWithin`, references to objects on other cards,
    other stacks, and Home.
  - Built-in commands can't be intercepted by handlers.
  - Unsupported commands say so in an error.
- Not supported: AddColor, sounds (`snd `), `PICT` resources, Private Access
  stacks, and the script editor or debugger.

## Build and test

```sh
scripts/build.sh                 # from the repository root
meson test -C build zaccard zaccard-core zaccard-hypertalk zaccard-render
scripts/install-user.sh zaccard  # try it for this user, no sudo
scripts/release.sh zaccard 0.1.0 "What's new."
```
