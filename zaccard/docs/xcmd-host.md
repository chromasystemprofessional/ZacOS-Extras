# Running classic XCMD/XFCN externals in ZacCard

Status: working slice. This document is the plan for making ZacCard run the
original 68k external commands that most useful HyperCard stacks depend on.
It is not a promise that every stack will work; it defines the boundary between
what ZacCard does natively and what a sandboxed 68k host does. The helper
(`zacos9-zaccard-xcmd`) now runs `DrawPictRes`, `ColorizeHC`, `TextWindow`,
`ShowList`, `Ants`, QuickTime Tools' `MovieInfo`/`MoviePath` and Pyramids'
`movie` end to end, including GWorlds, patched `_CopyBits` trap chaining,
offscreen dialogs, the List Manager, scripted/live input and the QuickTime
Movie Toolbox metadata/window slice and Cinepak/Animation movie playback;
the client protocol, persistent per-window helper, external-window routing and
colour overlay are wired into ZacCard. The bundled MacroMind Player runtime
used by `PlayMovie` for VideoWorks/Director movies also runs: Pyramids'
`Opening` animation plays, and `Click Me` opens it and continues to the Main
Menu.

## The problem

ZacCard parses and runs HyperCard stacks natively. It reads the stack's data
fork, its resource fork and its HyperTalk. It deliberately does **not** load
XCMD/XFCN resources: those are 68k code with access to the Mac Toolbox.

That is the right default for a native application, but it is also the reason
a stack like *The Egyptian Pyramids* opens to a blank card. `Home` calls
`colorizeHC`, `movie`, `PlayMovie`, `TextWindow`, `DrawPictRes` and friends.
Reimplementing each one gets that stack and little else. The general solution
is to run the original external code against a focused Mac Toolbox host.

## What stays native

- stack files, resource forks and HFS volumes
- HyperTalk parsing and execution
- cards, backgrounds, buttons, fields, painting and menus
- the card renderer and the window
- file and resource lookup
- the decision to run or refuse an external

## What runs in the host

- the 68k XCMD/XFCN code resource
- the Mac Toolbox calls it makes
- QuickDraw/Color QuickDraw drawing into a surface
- File Manager and Resource Manager access to the stack's Mac volume
- QuickTime movie playback
- external windows and dialogs, mirrored to Qt

The host is not a Mac OS emulator. It is a small, capability-limited Toolbox
around a 68k CPU, sized by what real externals call.

## Architecture

```
ZacCard (Qt/C++, native)
  Stack / ResourceFork / HyperTalk / CardRenderer
  MacVolume: HFS+, HFS, resource forks, colon paths
  color compositor: QImage RGB32
  external dispatch: Host::external(name, args, function)
        |
        |  Unix socket, shared-memory surfaces, window events
        v
zacos9-zaccard-xcmd (Rust, sandboxed)
  Musashi 68k core
  ad-memory: handles, pointers, Mac heap model
  HyperCard XCMD/XFCN ABI
  Toolbox:
    Memory Manager
    QuickDraw / Color QuickDraw / GWorld
    Resource Manager
    File Manager (read-only Mac volume)
    Window Manager / TextEdit / Dialog Manager / List Manager
    Event Manager / Time Manager
    QuickTime Movie Toolbox ($AAAA metadata/windows; Cinepak/Animation video)
  trap allowlist, cycle and memory limits
```

The process split is deliberate. XCMD code is untrusted third-party code from
a 1990s stack. It must not be able to read the host's memory, open a shell,
use the network, or bring down the ZacCard UI. A separate process gives us
restartability, limits and a trap allowlist.

## Why reuse the After Dark engine

The After Dark work in `Zac-OS-9/emulation/afterdark` already vendors Musashi
and a Mac Toolbox reimplementation:

- `ad-m68k` — 68000 execution, A-line trap gate, condition codes
- `ad-memory` — handles, pointers, a Mac-like heap
- `ad-toolbox` — QuickDraw, blit, PICT, fonts, resources, SND
- `ad-resource` — HFS, HFS+, MacBinary and resource-fork readers

It is MIT-licensed and already built for original 68k module code. It is not a
full Mac OS and does not implement the HyperCard XCMD ABI, File Manager,
GWorld, TextEdit or QuickTime. Those are the work.

## XCMD/XFCN ABI

An XCMD or XFCN is a 68k code resource. The first instructions are ordinary
68k code (`LINK A6,...`), so the entry point is the start of the resource. The
host must:

1. Load the code resource into emulated memory and keep it alive for the call.
2. Build HyperCard's parameter block: parameter count, parameter records,
   return slots and `thisXCMD`.
3. Push the parameter-block pointer using HyperCard's calling convention.
4. Run until the sentinel return address is reached.
5. Marshal `the result`, numeric/string function values, or an error back to
   ZacCard.
6. Release temporary handles and surfaces.

XFCNs are the same calling convention with a return value. A stack may carry
an XCMD and an XFCN with the same name; the lookup must distinguish them.

Some XCMDs live in the stack; some are in separate resource files; some are
HyperCard built-ins. The host needs all three. Built-ins can be read from the
user's own HyperCard 2.4.1 installation at runtime; ZacCard does not ship
Apple code.

## MacVolume

The host and ZacCard need the same view of a Mac volume:

- read data and resource forks
- resolve `Pyramids:Egypt data:Egypt:Wonder`, case-insensitively
- handle HFS and HFS+ images, Apple partition maps, MacBinary/AppleDouble
- keep the original resource forks when a stack is opened from an image

The Linux HFS driver exposes only data forks. ZacCard's stack loader and the
XCMD helper therefore trace a path on a mounted HFS volume through
`/proc/self/mountinfo` and sysfs to the loop device's backing image (the CD
image file) and read the resource fork directly from the HFS catalog. The
helper's sandbox adds only that specific image file, read-only, alongside the
mounted volume. Sidecar forks still take precedence, so `tools/mac-hfs.py`
or `ad-resource` extractions keep working too.

## Color and PICT

The host draws into a 32-bit QuickDraw surface. ZacCard composites that surface
under the black-and-white card, the same way it already composites AddColor.

This is what makes `colorizeHC`, `DrawPictRes`, `DrawPict`, `EraseRect` and
most color externals work without reimplementing them. The After Dark PICT
decoder and blitter are the starting point; GWorld and Color QuickDraw traps
must be added. The PICT decoder handles indexed `PackBitsRect` pictures as
well as direct-colour `DirectBitsRect`/`DirectBitsRgn` pictures (16-bit RGB555
and 32-bit RGB/A, including PackBits row compression and component-separated
rows), which Pyramids' main-menu PICT uses.

## Windows and TextWindow

`TextWindow` and many other externals create Mac windows. The host needs a
small Window Manager/TextEdit layer:

- create, show, hide, move and resize windows
- draw into a window surface
- scroll and update text
- forward mouse and keyboard events to the 68k event queue
- expose the HyperTalk `windows` list
- support print and close

The host sends window create/update/destroy messages to ZacCard, which owns
the actual Qt windows. This is the general replacement for reverse-engineering
one XFCN's private markup. `ShowWindow`/`HideWindow` keep both window
visibility flags in sync, so `TextWindow` windows created by stack scripts
become visible and participate in the composited screen.

Across stack windows, HyperTalk globals are application-wide (as in
HyperCard), the Home stack stays at the bottom of the message path for
shared handlers, and names such as `stack VolumName&"Wonder"` resolve through
colon-separated HFS paths and cross-window object references. Command parsing
accepts omitted comma arguments and native `play` statements without aborting
the handler. Handler arguments keep bare words as literal text (`newLink
stack`) while HyperTalk's word constants (`empty`, `true`, `false`, and the
punctuation/control words) still evaluate; Pyramids' `DrawPictRes
empty,"PrevDepressed",475,345` now passes an empty filename rather than the
literal word `empty`.

## QuickTime

Most HyperCard multimedia uses QuickTime, not Director. The Pyramids `V001`-
`V016` files are QuickTime `MooV` movies stored in the data fork; `Check` is
an older movie whose `moov` metadata lives in the resource fork with its
media in the data fork. `ad-xcmd` now implements the QuickTime Movie Toolbox
slice those stacks call:

- `_QuickTimeDispatch` (`$AAAA`) with QuickTime's stack convention: the
  selector is in `D0.W`, first argument is deepest on the stack, and the trap
  removes its arguments and writes the result to the new `SP` slot.
- Movie file opening/reading/closing (`OpenMovieFile` `$192`,
  `NewMovieFromFile` `$F0`, `CloseMovieFile` `$D5`) using host HFS path
  resolution and `moov` atom parsing from either the data fork (`mdat` +
  `moov`) or a resource-fork `moov` resource (including the usual sidecar
  forks).
- `moov`/`mvhd`/`trak`/`tkhd`/`mdia`/`mdhd`/`hdlr` metadata: movie box,
  preferred rate and volume, timescale, duration, preview time/duration and
  poster time. `ConvertTimeScale` (`$B7`) converts `TimeRecord` values in
  guest memory.
- Video sample descriptions and tables (`stsd`, `stts`, `stsc`, `stsz`,
  `stco`/`co64`, `stss`), loaded from the data fork for data-fork movies or
  the resource-fork `moov` plus data fork for older movies such as `Check`.
- Classic video codecs: Apple Compact Video/Cinepak (`cvid`, persistent strip
  codebooks, V1/V4 vectors, 24-bit RGB frames) and QuickTime Animation
  (`rle `, 8/16/24/32-bit RLE and raw spans). Decoded frames are mapped to
  the GWorld palette and drawn into the movie's box within its HyperCard
  XCMD window; seeking decodes from the nearest sync sample and playback
  reuses the persistent Cinepak state.
- `GetMovieBox`, `GetMoviePreferredRate`, `GetMoviePreferredVolume`,
  `GetMovieTimeScale`, `GetMovieDuration`, `GetMoviePreviewTime`,
  `GetMovieSelection`, `GetMoviePosterTime`, `GetMovieTime`, `GetMovieRate`,
  `SetMovieRate`, `GetMovieVolume`/`SetMovieVolume`, `SetMovieActive`,
  `PrerollMovie`, `ShowMoviePoster`, and the related playback/update getters
  and setters used by the QuickTime Tools and Pyramids movie XCMDs.
- Legacy sound sample descriptions (`raw ` unsigned 8-bit, `twos`/`sowt`
  signed 16-bit PCM): the helper concatenates the audio chunks, decodes and
  resamples the playing movie's soundtrack to 44.1 kHz S16LE stereo, and
  returns it with the polled screen frame for ZacCard's SDL audio output.
  Pausing, seeking, changing time scale and disposing a movie flush queued
  audio.
- Movie Controller and Component Manager glue (`NewMovieController` `$18A`,
  `DisposeMovieController` `$18B`, `_ComponentDispatch` `$A82A` for
  `MCSetControllerAttached`, `MCSetVisible`, `MCGetControllerBoundsRect`,
  `MCMovieChanged`, `MCDoAction` play/pause/go-to-time/step/volume, `MCIdle`,
  `MCIsPlayerEvent`, `MCGetIndMovie`, and `CloseComponent`), plus
  `NewCallback`/`DisposeCallback`/`CallMeWhen` timers for `closeOnFinish` and
  callback times. The helper advances playing movies as the client polls the
  screen and dispatches the XCMD window events that close finished movies.
- HyperCard XCMD window protocol: the helper tracks `NewXWindow` windows
  (port, title, owning XCMD code), lists them to ZacCard, and dispatches the
  special `paramCount = -1` event record for show/hide/update/close, `send`
  window messages (`Play`, `Pause`, `MovieIdle`, ...) and HyperTalk window
  properties (`controllerVisible`, `closeOnFinish`, `badge`, ...). ZacCard
  routes `show/hide/close window`, `there is a window`, `the windows`,
  `send ... to window`, and window property get/set through this protocol and
  polls the helper's screen on a 30 Hz timer so frames animate.
- HyperCard callback request 41 path rewriting, 44 rectangle-to-string,
  15 long-to-hex (used by `MovieInfo(".")`/`QuickTimeVersion`), and the
  stack-based `_HighLevelFSDispatch` `FSMakeFSSpec` selector.
- `_CodecDispatch` (`$AAA3`) handles `CodecManagerVersion` and the Standard
  File preview selectors used by `MoviePath`; because the helper has no file
  dialog, these cancel cleanly and leave `StandardFileReply.sfGood` false.

Still missing from QuickTime playback: other classic video codecs (Photo
JPEG/JPEG, Sorenson, etc.), other audio codecs beyond legacy PCM, and real
MovieController widgets (the controller bar/bookmark UI is not drawn, while
playback actions and `closeOnFinish` work). A resource-fork movie such as
`Check` needs a volume that exposes resource-fork sidecars; a raw Linux HFS
mount only exposes data forks, so `MovieInfo`/`MoviePath` work there for
data-fork movies like `V001`, while `movie Check` needs the extracted volume.

## MacroMind Player / VideoWorks-Director playback

VideoWorks/Director (`VWMD`, used by Pyramids' `PlayMovie`/`Opening`) is a
separate MacroMind Player runtime, not QuickTime Movie Toolbox. The helper now
runs it far enough for the real Pyramids `Opening` animation: `PlayMovie`
executes the 68k MacroMind Player CODE segments, opens the movie resource fork
(`OpenRFPerm`), decompresses its `BITD` frames with `UnpackBits`, sets up
Color QuickDraw devices and palettes, and renders the movie. Supporting that
path added general Toolbox/Segment-Loader behaviour rather than
per-external cases:

- XCMDs execute against an initialized A5 world (`InitGraf` stores thePort
  pointer at A5 and lays QuickDraw globals *below* `thePort`; it must not walk
  forward into the jump table at A5+32). The working directory is the stack's
  folder, and the Segment Loader searches every open resource file for `CODE`
  segments after the movie's resource fork becomes current.
- Resource Manager distinguishes a missing resource ID from a missing resource
  type for `ResError` (`resNotFound` only when the type exists), and
  `OpenRFPerm`, file-info lookup (including Finder type/creator from `.finf`
  sidecars or resource signatures), `GetVol`, `GetFileInfo`, and
  `HighLevelFSDispatch`/`HFSDispatch` paths are available.
- Toolbox support added for `NewGDevice`/`DisposeGDevice`, `NewPixMap`,
  `ProtectEntry`/`ReserveEntry`, `HandToHand`, `PackBits`/`UnpackBits`,
  `GetNewDialog` with `DLOG`/`DITL` parsing (and `SetIText` growing item
  handles safely), `ScriptUtil` selectors for
  `CharacterByteType` and `GetScriptManagerVariable`/`GetEnvirons`, and the
  QuickDraw/Cursor/Sound traps the player touches.

Still missing from this runtime: other Director/VideoWorks versions, sound
cast members, and full MovieController-style UI.

## Palette and resource externals

Census-driven probes of the installed HyperCard library added the palette and
resource-management externals: `GeneralPalette`, `FieldPalette`,
`ExportPalette`, `StackTemplatePal`, `NewPalette`, `CopyRes`, `ResRemove` and
`EditResource`, plus Pyramids' `OpenResFile`. The Toolbox support they needed
is general:

- Scrap Manager (`$A9F9`–`$A9FE`): `InfoScrap`, `ZeroScrap`, `GetScrap` and
  `PutScrap`, with per-type scrap entries, offsets, handle resizing on read and
  an in-memory `ScrapStuff` record; `LoadScrap`/`UnloadScrap` are memory-only
  no-ops.
- Resource Manager `SetResInfo` renames/re-IDs a loaded resource and moves its
  lookup key, `UniqueID` returns an unused ID greater than 500 across all open
  resource files, and `CreateResFile` reports `wrPermErr` because the helper's
  mounted volume is read-only.
- The dialog `SetIText` overflow fix grows a static/edit text item's handle
  instead of writing past its block; heap disposal and resizing use the
  allocator's aligned span sizes.

Resource edits from `CopyRes`/`ResRemove`/`EditResource` stay in memory in the
read-only helper; the matrix verifies the Toolbox paths and returned IDs.

## Dispatch in ZacCard

The first slice is already in the tree:

- `hypertalk::Host::external(name, args, function, value, error)` is called
  after normal message dispatch and before the "can't understand" error.
- `core/xcmd.*` inventories `XCMD`/`XFCN` resources and finds them by name or
  ID.
- `tools/xcmd-census.py` scans stacks and reports which externals they use.
- `--info` lists a stack's externals.

`Host::external` now sends the external's resource fork and parameters to a
persistent `zacos9-zaccard-xcmd` process over a small length-prefixed binary
protocol (`core/xcmdclient.*`). The helper also accepts a flush request that
lets a patched `_CopyBits` composite its colour overlay, and returns its
640x480 RGB screen for the renderer to merge under the card's black ink.

The flush request carries ZacCard's rendered live 1-bit card bitmap, so a
patched `_CopyBits` builds its overlay against the current card instead of a
blank buffer.

The helper now has the beginnings of the Window and Control Managers:
HyperCard 2.x `NewXWindow` callbacks allocate GWorld-backed ports, `ShowWindow` /
`HideWindow` and `ShowHide` control visibility, `FindWindow` and `FindControl`
hit-test visible windows and controls, and visible windows are composited into
the screen surface returned to ZacCard. `NewControl` uses the standard classic
`ControlRecord` layout, and `MoveControl` (positioning), `SizeControl`,
`ShowControl`, `HideControl`, `HiliteControl`, `TrackControl`, title/value/
min/max and control-reference traps let `TextWindow` create, draw and scroll
its window. `TrackControl` updates scrollbar values, draws the control and
queues the stack's Pascal action procedures for one-shot execution; window
local/global conversions use the window origin. HyperCard callback requests
1/5 queue messages such as `WinCommand G024`, which ZacCard dispatches through
HyperTalk after the event. Font strikes can be supplied with `--fonts` or
`ZACCARD_XCMD_FONTS`; with none supplied, a built-in 7x13 bitmap fallback keeps
QuickDraw text readable. Classic QuickDraw `ForeColor` constants now resolve
to the correct red/green/blue/cyan/magenta/yellow palette positions.

The Event Manager now serves a real `EventRecord` queue instead of always
returning null events: `PostEvent`, `FlushEvents`, `GetNextEvent`,
`EventAvail`, `WaitNextEvent`, `GetOSEvent` and `OSEventAvail` match masks and
honour After Dark's `_GetOSEvent` presence handshake, while `Button`,
`StillDown`, `WaitMouseUp` and the low-memory `KeyMap` reflect current input.
The helper accepts input through its stdio protocol (`OP_POST_EVENT`) and the
probe CLI's `--event WHAT,MESSAGE,H,V[,MODIFIERS[,DELAY]]`; delayed events are
applied by the emulated tick loop so an external inside its own event loop can
receive them. A no-reply `OP_POST_EVENT_LIVE` opcode feeds a shared event queue
from the helper's stdio reader thread while an XCMD is running. `XcmdClient`
pumps Qt events while waiting for an invoke reply and `CardView` forwards
mouse and key events into that queue, so an interactive external's own event
loop or `ModalDialog` can receive real clicks and keystrokes. `Ants` animates
and exits when given a timed mouse down/up pair, and `ShowList` responds to
live row and button clicks.

The Dialog Manager creates offscreen colour dialog ports from classic `DITL`
item lists (`placeholder`, `Rect`, type, length, data) and composites visible
dialogs into the helper's 640x480 screen. It implements `NewDialog`,
`DisposeDialog`/`CloseDialog`, `DrawDialog`, `UpdtDialog`, `GetDItem`,
`SetDItem`, `HideDialogItem`/`ShowDialogItem`, `GetIText`/`SetIText`,
`ModalDialog`, `FindDialogItem`, `IsDialogEvent`, `DialogSelect`,
`SelectDialogItemText` and `MoveWindow`. Modal dialogs consume queued mouse
and keyboard input deterministically, and route clicks in a hosted list back
to the List Manager (the work ShowList's filterProc otherwise does).

The List Manager implements the classic Pack0 (`$A9E7`) selectors used by
real externals: `LNew`, `LAddRow`, `LSetCell`, `LDraw`, `LSetSelect`,
`LGetSelect`, `LClick`, `LSearch`, `LAutoScroll`, `LActivate`, `LUpdate` and
`LDispose`. Lists expose the standard guest `ListRec` layout (`rView`,
`port`, `cellSize`, selection flags, `dataBounds`, store handle and
`maxIndex`), draw cells into their window or dialog port, and handle
selection, double-clicks and cell search. HyperCard callback request 28 scans
a C string to its next CR/NUL delimiter, which `ShowList` and `NewPalette` use
to split multi-line parameters. `ShowList` now creates its dialog and list,
processes scripted row clicks and button presses, and returns the selected
line. Regression tests cover the Event Manager, Dialog Manager and List
Manager slices in addition to the existing resource, callback and QuickDraw
tests.

The helper now installs real OS-level confinement before running stack code.
`ad-xcmd` closes inherited descriptors, applies `setrlimit` caps (CPU, address
space, open files, core dumps, file sizes), sets `no_new_privs`, restricts
filesystem access with Landlock to read-only beneath the mounted Mac volume
(plus an explicit probe output directory when requested), and installs a
seccomp-BPF denylist blocking networking, process creation/execution, ptrace,
mount/namespace changes and kernel-control syscalls. The rust integration test
`ad-xcmd/tests/sandbox.rs` runs the real helper in a child process and checks
that ordinary volume reads succeed while ambient reads, writes to the volume
and socket creation fail.

Text editing in external windows, the full Qt window mirror, non-PCM QuickTime
audio codecs and the MovieController UI remain.

## Compatibility matrix

`tools/xcmd-matrix.py` runs a curated set of real 68k externals in the
sandboxed helper using `tools/xcmd-matrix-cases.json` and emits a Markdown
table; the checked-in result is [`xcmd-compat.md`](xcmd-compat.md).  It is
driven by the installed HyperCard library (override its root with
`ZACCARD_HYPERCARD_STACKS`) and the extracted Pyramids fork/volume, and marks
unexpected pass-to-fail changes as failures. The current matrix has 23 passing
externals (including `ShowList`, `TextWindow`, `Ants`, `Search`, `ColorizeHC`,
`DrawPictRes` and the palette/resource tools) plus the fixed `MovieInfo`,
`MoviePath`, `movie` and `PlayMovie` cases; nothing is marked blocked.

Interactive `TextWindow` and media-link flows were verified against the real
Pyramids stacks: scrolling arrows and page clicks, clickable paragraph icons,
red link words that reveal a top-right target icon, glossary popups, slideshow
Prev/Next/Quit buttons (drawn by `DrawPictRes`/`ColorizeHC`, visible and
clickable, advancing/retreating the numbered slides), maps, Help Back, video
playback/Quit and closing windows from
their close boxes. The Great Wall's `Click Me` launcher was also verified
directly from the Linux-mounted HFS CD: its resource forks (including Home's
XCMDs, the Logo/Check movies and the Main Menu picture) now come from the
backing image, so the logo plays and the Main Menu appears instead of a blank
card; History and the photo slideshow open normally from that mount.
ZacCard routes mouse events over visible XCMD windows to their owning XCMD
instead of the card beneath. `TrackControl` follows classic
semantics: it leaves the control value alone and runs the Pascal `actionProc`
synchronously inside the trap through a custom A-line return trampoline,
restoring the caller's registers, PC and SP; this keeps `TextWindow`'s
line-pointer table in its absolute form for the duration of its event handler.
`ScrollRect` snapshots the whole source rect, clears the rect to the background
colour and copies the shifted overlap, so transparent-text redraws cannot
smear. Scrollbar thumb presses pause the 68k handler inside `TrackControl` and
resume it on mouseUp after drag updates (with saved CPU registers, stack and
script frame), so dragging the thumb scrolls text in both directions. Mouse
wheel events over an XCMD window become synthetic scrollbar arrow clicks
(one line per notch); clicking an XCMD window focuses it for keyboard events,
and arrow/PageUp/PageDown keys click the matching scrollbar arrows/page track
while other keys are forwarded as classic keyDown/keyUp events to the owning
XCMD. XCMD windows now render a 20-pixel title bar and close box above their
content;
`FindWindow` reports `inContent`/`inDrag`/`inGoAway`, `TrackGoAway` and
`FrontWindow` are implemented, and title-bar hit testing is part of the
compositor. Cross-window `go` suppresses `closeCard`/`closeBackground` on the
background window's already-closed card, preserving Pyramids' Home state for
its next Slideshow/Video card. Messages sent to a closed window are silent
no-ops (which Pyramids' `showTextWin`/`hideTextWin` rely on), and the Escape
key dispatches HyperTalk's `escape` message. `the visible of window <name>`
parses the window name as an operand instead of swallowing a following `is
true`, so Pyramids' `textWinVisible` returns true and its Print button reaches
`send print to window W1`; the helper returns an RGB snapshot of the window's
content pixmap and ZacCard prints it through its Qt print dialog. The QuickDraw
`Pt2Rect` trap was
added for `TextWindow`'s scrolling layout, and callback request 2 now answers
`the version`/`the long version` so QuickTime-aware XCMDs get past their
HyperCard version gate. ZacCard also passes the calling handler's `it`
variable to the helper, so request 2 evaluates `item N of It` (People at
Leisure's `BarButton` reads the ScrollBar rect that way). The register Memory Manager trap `_HandAndHand`
(`$A9E4`) concatenates handles for `GetCaption` captions, and the PICT decoder
draws direct-colour pictures such as Pyramids' main menu. QuickTime movies
with legacy PCM audio tracks now play sound through the helper's per-screen
audio stream and ZacCard's SDL output. Guest-supplied lengths in memory reads
and returned string handles are also bounded so malformed 68k results (for
example `PlayMovie`'s bogus handle) report an error instead of aborting the
helper. Rust tests cover synchronous `TrackControl` action calls, suspended
thumb-drag handlers, scrollbar click-point geometry, `ScrollRect` clearing/
overlap, window snapshots and per-call stack resource-file restoration;
ZacCard HyperTalk/window tests cover the `visible of window` operand parse,
word-constant handler arguments, Escape delivery, missing-window sends and
cross-window `closeCard` suppression.

Resource and file lookups now cover the common stack helpers too. `OpenResFile`
resolves Mac paths against the mounted volume and loads sidecar resource forks
(`AppleSingle`/`AppleDouble` `._name` or `.AppleDouble/name`, `.rsrc/name`,
`name.rsrc`, `..namedfork/rsrc`), falling back to the backing HFS image for a
volume mounted by Linux's data-fork-only HFS driver; stack loading, named
resources and QuickTime `moov` lookup all use that fallback. `UseResFile`,
`CloseResFile`, `CurResFile`/`HomeResFile`, `Count1Types` and `Get1IxType`
switch and enumerate open resource files; Power Tools' `Resources` XFCN uses
these to list a stack's resources. Each external call starts with the
stack's own resource fork current, as HyperCard does, while files opened by
`OpenResFile` stay open by refnum for a later `CloseResFile`. That keeps
`show1Map`'s `OpenResFile(I029)`
from hiding Home's `PrevDepressed`/`NextButton`/`QuitButton` PICTs from
`DrawPictRes empty,...` and the `ColorizeHC` update scripts. `GetVolInfo`/`HGetVInfo`
expose a single read-only volume with a fixed 1 GiB / 512 MiB free geometry for
`XDiskSpace`, and `GetFNum`/`RealFont` map the classic System font names for
`FontExists`. The Rust unit tests cover sidecar selection, `OpenResFile`,
volume parameters, resource-file switching/restoration, mounted-HFS
catalog/backing-image lookup and font lookup; the env-gated `zaccard-xcmdhost`
test still runs `ColorizeHC` and `DrawPictRes` against the real Pyramids data
end to end.

Other installed-library externals now work through the same traps and
callbacks: `Search` uses IntlUtils `Pack6` (`IUMagString`/`IUMagIDString`) plus
HyperCard callback requests 4 and 27 for case-folding substring lookup and
parameter conversion, and `FlashRect` uses QuickDraw `InverRect`. `ParamText`
and the point-to-string callback (request 43) cover palette setup paths, while
the Pyramids `OpenResFile`/`CloseResFile`, `EraseRect` and `GetCaption`
wrappers exercise the resource, callback and QuickDraw layers. Regression
tests cover `InverRect`, `Pack6` (including its auto-pop glue form),
`ParamText`, and callback requests 4, 27 and 43.

## Toolbox trap strategy

Implement traps on demand. The After Dark dispatcher already stops on an
unimplemented trap and reports the exact trap word. That is the correct
failure mode: a silent zero produces a subtly wrong card, which is much more
expensive to debug.

Order:

1. Memory Manager
2. QuickDraw, Color QuickDraw, CopyBits, regions, GWorld
3. Resource Manager
4. File Manager
5. Window Manager, TextEdit, Dialog Manager
6. Event Manager, Time Manager
7. QuickTime
8. Everything else: explicit refusal

## Security

Running an XCMD is running arbitrary 1990s code. The host must:

- run in a separate process
- use a read-only Mac volume
- have no network, shell or ambient file access
- enforce a trap allowlist
- enforce cycle, memory and wall-clock limits
- be restartable without losing the stack
- report unsupported/trap-denied calls to ZacCard, which can offer
  **Open in Classic**

The current helper applies these at the OS level: Landlock restricts file
access to read-only beneath the Mac volume (and an explicit probe `--out`
directory), seccomp denies socket/exec/namespace/ptrace/kernel syscalls, and
resource limits bound memory, descriptors, core/file sizes and CPU time. The
Yama/ptrace surface is additionally reduced with `PR_SET_DUMPABLE=0`.

## Coverage plan

Use the census before choosing work:

1. Scan the installed HyperCard library and a wider corpus.
2. Rank external names by number of stacks, not just by count.
3. Run the top externals and log unimplemented traps.
4. Implement traps, not commands.
5. Keep a compatibility matrix: stack, external, trap, status.

The installed library already shows the shape: `ShowList`, `FontExists`,
`GeneralPalette`, `FieldPalette`, `FlashRect`, `CopyRes`, `ResRemove`,
`MovieInfo` and `MoviePath` are common. The Pyramids CD adds `ColorizeHC`,
`movie`, `PlayMovie`, `TextWindow`, `DrawPictRes`, `EraseRect`, `OpenResFile`,
`CloseResFile` and `GetCaption`.

## Phases

### 0. Census and harness

- census tool and corpus
- a trivial XCMD run in the host
- IPC, surfaces, sandbox
- reference screenshots from HyperCard 2.4.1 under SheepShaver

### 1. Core host

- XCMD ABI
- Memory, QuickDraw/Color QuickDraw, Resource Manager, File Manager
- GWorld surfaces and color compositing
- `DrawPictRes`, `ColorizeHC`, `EraseRect`
- Pyramids static tour

### 2. Windows and multimedia

- Window Manager/TextEdit; `TextWindow`
- QuickTime Movie Toolbox; `MovieInfo`, `MoviePath`, `movie` (Cinepak/Animation video playback; audio and MovieController UI later)
- Pyramids with video

### 3. Coverage and hardening

- corpus-driven traps
- PPC XCMD fallback
- pressure, fuzz and security tests
- compatibility matrix and Classic fallback

## Non-goals

- a full Mac OS in ZacCard
- shipping Apple ROMs, system software, HyperCard or stack assets
- reimplementing every XCMD by name
- running arbitrary Mac applications
- silently ignoring an unimplemented trap

## First acceptance test

A stack that uses `ColorizeHC` and `DrawPictRes` should render the same
512x384 card as HyperCard 2.4.1, with the color PICT visible under the native
button/field layer, and the same script result. `The Egyptian Pyramids` is the
first target.
