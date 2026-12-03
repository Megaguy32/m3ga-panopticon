# Dev Journal

How M3ga Panopticon came to be the way it is: the philosophy, the decisions and the reasons behind them, and
the lessons that cost something to learn. Newest lessons are not at the bottom; they are grouped by theme.
If you are about to "improve" something, read the matching section first. Most of the odd-looking choices
here exist because the obvious alternative was tried and measured.

## 1. Philosophy

**Smoothness is a feature, not a metric.** The goal is a view that never drops a frame (120 fps on a
120 Hz display is the target) and never makes the keyboard wait. If a change makes a number better but the
interface feels worse, the change is wrong. If it makes the interface feel better and the number can't see it,
the number is wrong.

**The UI thread is sacred.** Anything that touches the disk, decodes an image, walks a tree or waits for a
lock belongs on another thread, at lower priority than the interface. "It's only a `stat`" is how a slow USB
drive freezes a window for two seconds (section 5).

**Instant means instant.** Changing folder shows the new folder and empty space in the first frame; the rest
streams in, nearest the view first. Folding a folder does not re-fetch its photos. A whole viewport appears as
one batch, never card by card.

**Things stay loaded.** Once a photo's thumbnail is in, it stays in for the session; scrolling back is
instant. We built pooling and recycling once; it was the wrong idea (section 3.6). Memory is given back only
when the machine needs it (section 3.7).

**Look like KDE because it is KDE.** Kirigami chrome, KIO for every file operation, `KActionCollection`
shortcuts, `KDirWatch`, Breeze icons, Dolphin's drop menu. We use the official implementations unless the
built-in profiler (`PANOPTICON_PROFILE=1`) shows one is the bottleneck, and then we replace only that part.

**Measure first, then say so.** Claims about speed are measured or marked as guesses. When we were wrong we
wrote it down (section 6).

**Vibe-coded, so the checks are the reviewer.** The maintainer does not read the code. Therefore: tests that
run, a self-test that drives the real UI, probes that measure the real app, and plain-language reports that say
what was and wasn't verified. Never trust "it should work".

## 2. The shape of it

```
 QML (chrome: window, menus, dialogs)          qml/
   │   typed singleton: AppController
 C++ (Qt + KDE integration; per-frame work)    cpp/
   │   scene-graph grid, viewer, thumbnails, KIO, actions, watcher
 CXX-Qt bridge                                 src/core_api.rs
   │
 Rust engine (no GUI types)                    src/
       scan → intake → build → model; selection, undo, history, filter
```

- **Rust owns the domain**: folder scanning on worker threads, the section/row model, multi-selection with
  undo, navigation history, flatten/aggregate/collapse, the filter. It has no Qt types in its logic and is
  covered by `cargo test`.
- **C++ owns everything that touches Qt and KDE**, including the scene-graph grid that draws the photos.
- **QML is chrome only.** Nothing per-photo exists as a QML item.

### Why this split

An early review (with measurements) looked at three options: keep the hand-written C interface, port the Rust to
C++, or generate the bridge with CXX-Qt. The Rust/C++ language choice does not decide whether frames drop; what
runs on the GUI thread each frame does. So:

- We kept Rust for the engine because ~3,000 lines of subtle, *tested* selection/undo/collapse semantics were
  at real regression risk in a port, and the borrow checker earns its keep in the multi-threaded scanner.
- We replaced the hand-written FFI (125 exported functions, each declared four times: Rust export, C
  declaration, C++ wrapper, `Q_PROPERTY`/`Q_INVOKABLE`) with CXX-Qt, one slice at a time.
- We kept KDE integration in C++ because the Rust KDE bindings don't cover KIO, KXmlGui, KDirWatch or
  KUrlCompletion, and the Rust substitutes (`notify`, `trash`, `open`) would lose remote-URL support, KDE's
  confirmation settings, undo through `FileUndoManager` and Dolphin's Copy/Move/Link drop menu.
- **Ruled out, and not to be re-proposed without measurements:** moving the controller into Rust, an adapter
  crate, cross-desktop skins, rewrites on egui/Slint/GPUI/Flutter. An egui spike was built once as a
  performance reference and paused.

## 3. Decisions and their reasons

### 3.1 QML is compiled ahead of time
Originally the QML was embedded as strings, written to a temp directory on every launch and loaded from there.
Nothing was compiled and the controller was an untyped context property, which blinded both the QML compiler
and `qmllint`. Now the QML is an ECM/CMake module (`ecm_add_qml_module`) compiled into the binary and the
controller is a typed singleton. This is how KDE's own apps do it, and it is the same fix under every
language option, so it went first.

### 3.2 The photos are not QML items
Creating a QML item per photo cost about **0.86 ms per card** on the UI thread. A screenful of new cards is
a dropped frame by construction. The cards are now described as plain data each frame (`cpp/cardlayer.cpp`)
and drawn directly by Qt's scene graph: one batch of geometry for frames, borders and wells, a texture node and
a text node per card, one batch for badges. Scrolling moves *one transform*. The per-frame cost is flat in the
number of photos.

Input moved into the grid (it hit-tests cards itself): click, Ctrl/Shift click, the corner button, right
click, double click, hover, rubber band.

*Fallback we did not need:* if primitives-only QML cards had passed a stall gate at 16k/50k/100k photos we'd
have skipped the scene-graph item. They didn't.

### 3.3 A folder arrives in stages
Header fades in; its space is reserved from its photo count as soon as it appears (so nothing below jumps);
then names and pictures fade in. The view anchors to *a folder and a place within it*, not a photo number, so
folders arriving above the view don't move what you are looking at. Fades are animators on the render thread,
so a busy GUI thread never leaves anything half-faded.

### 3.4 Thumbnails: two queues, GPU-compressed
- **Two tiers.** What the view wants (in view and just around it) is *replaced every frame*, so places the view
  has left are dropped, and it is always decoded before the background prefetch. With the background queue
  full of large decodes, a jump to a new place fills in within ~150 ms.
- **BC7.** A thumbnail that was reduced and has no transparency is encoded as BC7 on the decode thread and
  handed to Qt Quick as a compressed texture: the cache, Qt's pixmap cache and the GPU all hold a quarter of
  the bytes, and the GPU samples the blocks directly. The encoder is written from the format description
  (`cpp/bc7.h`): about 2 ms per 128 px thumbnail, 8 ms per 256 px; 50+ dB PSNR on photographs, 35-41 dB on
  text-heavy screenshots. Small pictures and anything with transparency stay uncompressed so they can still be
  enlarged pixel-exactly. A GPU without BC7 gets the blocks unpacked.
- **Decode straight to size.** `QImageReader::setScaledSize` decodes JPEGs several times faster than reading
  every pixel first.

### 3.5 Threads give way to the interface
Linux's normal scheduler ignores `QThread` priorities, so scanning, taking in listings, building, watching and
decoding competed with the GUI and render threads as equals. Each background thread now lowers its own `nice`
value on start. Threads are named (`pano-scan`, `pano-intake`, `pano-build`, `pano-watch`, `pano-thumbs`) so
the built-in profiler can say which one overran a frame.

A collector thread owns the directory listings and publishes a snapshot at most once a frame; the GUI thread
reads the latest snapshot (a persistent map keyed by shared strings, so taking one costs a few reference
counts). The build computes, on its worker, everything proportional to the number of photos (rows for the
current column count, the index by path, a stamp per folder of what it shows). Applying it is a swap.

### 3.6 No pooling, no recycling
We pooled cards and headers once: scrolling away put an item in a shared pool, coming back handed it whatever
item was free, blanked and refilled a few per frame with a fade-in. It looked like a memory saving and was a
visible regression: "scroll back and it is *loading again*". Items are now made once, when their photo or folder
streams in, and only hidden after, with their thumbnail loaded.

### 3.7 Memory: stay loaded, but be polite
The thumbnail cache first had a size limit and evicted by recency (384 MB, about 1,400 thumbnails, so a large
library lost them as the view moved on). Then it had no limit and a "system is low" release. Now it has a
**budget that is a power curve of the RAM the program could have**:

```
A      = resident memory of the app + MemAvailable        (the RAM it could have)
budget = a · A^c      with A in GiB, a = 0.0694 GiB, c = 1.556
         never more than 70% of A, never under 256 MiB
```

The curve was fitted through two points: 15% of A at 4 GiB, 70% at 64 GiB. It grows faster than linearly, so a
cramped machine gets a small share and a roomy one gets most of what it has:

| A | budget | share |
|---|---|---|
| 4 GiB | 0.6 GiB | 15% |
| 8 GiB | 1.8 GiB | 22% |
| 16 GiB | 5.2 GiB | 32% |
| 32 GiB | 15 GiB | 48% |
| 64 GiB+ | 70% of A | 70% |

Because A includes *free* RAM, other programs using more shrinks the budget and we give way. Over budget, the
least recently used thumbnails go (down to 85% of the budget, to avoid being at the edge again at once) and
reading ahead pauses; thumbnails in view are never gated. Measured on 3,000 large JPEGs: unbudgeted, resident
memory kept creeping (477 to 530 MiB even idle); with a 500 MiB budget it levelled off at 496 MiB.

### 3.8 The filter
The text is read against each photo's path below the prime folder (`Holiday/Coast/coast_01.jpg`), ignoring case,
in one of three modes: a regular expression (the default; `src/filter.rs`, the Rust `regex` crate, so no
look-around or back-references), a glob (`*`, `?`, `[abc]`, `[!abc]`; with a wildcard it must match a whole file
name or path) or fixed text. A pattern that does not parse hides nothing and the field says why, instead of
emptying the view while the user is mid-type. Subfolder chips follow the filter: kept while their path passes it
or while the subfolder has matching images. `/` and `Ctrl+F` open it.

The filter belongs to the window, not to a folder: it stays when the prime folder changes (it used to be cleared
in the core while the field kept its text, so the field lied). Back / Forward snapshots remember the filter they
were built with and are rebuilt quietly if it differs now.

Keyboard lessons: a click that lands on a header button (collapse, select, a chip) does not take the focus, so a
filter field that had it kept swallowing the arrow keys; any click outside the field now hands the keyboard back to
the view. Kirigami's toolbar was also a Tab stop of its own that merely forwarded focus to its first button, so one
`Tab` appeared to do nothing; it is no longer a stop. Subfolder chips are Tab stops (Enter opens).

### 3.9 Touchpad momentum
The model: `cpp/momentum.h`. Release velocity comes from the last 100 ms of samples. The glide decays
exponentially (τ = 0.325 s). *Flicks compound*: a flick in the glide's direction, within 1.5 s of the last,
multiplies the flick's own speed by a boost that climbs one step per flick; the step is sized so about ten
flicks reach the top speed, which is scaled to the view (the whole content in about 3 s), so a small folder
tops out at a few screens a second and `/` at about a million px/s. A flick *against* the glide takes steps
back off the boost, and once the glide is slower than the flick the flick takes over and the view turns. A
resting touch or a slow drag just stops. The constants (`kFlicksToTop`, `kRunMs`, the divisor of 3) are tuned by
feel and expected to change.

### 3.10 Memory-safe shutdown, filesystem-safe watching
`KDirWatch` runs on its own thread and classifies changed paths (file, folder, gone) *there*. Quitting drops
queued decodes and folders still waiting to be watched instead of finishing them.

### 3.11 Packaging and identity
App id `io.github.megaguy32.panopticon`; the desktop entry registers for folders and common image formats so
it shows under "Open with". The icon ("Lookout": a watchtower between two photographs) ships as a full-colour
and a symbolic SVG and is also compiled in, so a build-tree run shows it.

## 4. How we test

Anything that opens a window can disturb the person using the machine, so **tests run headless or in a
nested compositor**, never on the real desktop.

- `cargo test --release`: the engine, including a test for the filter and for focus surviving a prime-folder
  change.
- `m3ga-panopticon --self-test`: drives the real UI (selection and undo banner, folding, prime-folder
  navigation, shortcut editing, clipboard paste, persistent zoom, 1600% zero-blur pixels).
- **Nested KWin** (`kwin_wayland --virtual`) renders on the real GPU, so layout, textures and input are
  real; but it has no real vblank, so **frame-pacing numbers from it are not reliable**. Use it for
  behaviour and for stalls, not for fps.
- **Probes**: a throwaway block of code compiled into the app that drives it (keys, wheel events with
  explicit timestamps, window grabs) and prints what happened. Probe code is never committed.
- **A slow-disk shim** (`LD_PRELOAD`) that makes `stat` slow under one prefix, to reproduce the `/media`
  problem on a fast disk.
- **A watchdog**: on a stall, `SIGUSR2` dumps every thread's backtrace, which is how stalls get names.
- **A large dataset**: 3,001 big JPEG hardlinks across 100 folders, to make the thread and memory behaviour
  show itself.

## 5. Lessons

**The lock you can't see.** Qt takes one lock shared by *every* image reader while it works out a file's
format, and that includes reading the file's first bytes. On a slow disk, one slow read held up every decode
and the interface's own icon loading. Fix: read the file first, with no lock held, and decode from memory. On
`/media` the worst interface stall went from 1.5-2.3 s to under 140 ms, and Ctrl+L from up to 1.3 s to under 90 ms.

**`stat` on the UI thread.** The watcher's signal handler asked the disk about each changed path. With slow
mounts that froze the keyboard (Ctrl+L, Alt+M stopped responding). The watcher's thread now reads what
changed; with every `stat` under the tree made slow, the UI thread saw 0 stalls over 60 ms (1.1 s before).

**Events carry their own clock.** Touchpad flicks "reset" when scanning `/`: the interface stalled for a moment,
events were handled late, and timing taken at *handling* time made a flick look slow or expired its samples. A
flick's speed must come from the event's own timestamp so it is px per real second whatever the app is doing.
The glide likewise advances by the real time between frames (we had capped it at 50 ms, which made a stall
slow the glide).

**Qt sends some events twice.** The scroll-begin of a touchpad gesture arrives twice in the grid. The second
wiped the glide the first had saved, which cancelled compounding. Dedupe on the first.

**Compounding must not decay.** The first compounding attempt added to the speed the glide had *left*, which at
a natural flicking pace is a third of the previous speed, so speed settled around 1.5x. A boost *level* that
persists across a run of flicks is what the feel needed.

**`QFile::atEnd()` lies on `/proc`.** `/proc` files report no size, so `atEnd()` is true from the start and
the loop that read `/proc/meminfo` never ran. The "system is about to run out of memory" safety net had never
worked; it was silently disabled. Read the whole content and split it.

**Optimising a thing can reverse a requirement.** Pooling (3.6) and a size-limited cache (3.7) both made the
code "more efficient" and broke the requirement that scrolling back is instant. When in doubt, re-read the
requirement, not the profiler.

**A fix that doesn't reproduce isn't done.** "Fails to draw after rapidly folding and unfolding" was reported
and could not be reproduced; we made folding not change the folder's content stamp (so it doesn't refetch and
fade in again) and said plainly that the reported failure was not seen.

**The keyboard is a first-class input.** A click in the view takes the keyboard from a text field or a button;
`Tab` leaves the arrows working on the prime cursor; a new prime folder keeps the item that had the focus, and
the view stays anchored to it at the same place on screen even in a very large view.

**Aggregates are session data.** An aggregate is a list of paths and a flag, so the pane that lists them is a
plain list model held in memory. A first version saved them to a file; that was dropped, because a list this short
of things this quick to make again is not worth a file to keep in step. The same things aggregated twice are one
entry.

**The filter builds off the interface thread.** Each keystroke used to rebuild the view on the UI thread: 1-2 s on
180,000 photos, and the whole of `/` is far more. The change is now handed to the same worker that builds while a
scan runs; a result made for a filter that has changed since is dropped, so at most one build runs and the last
keystroke wins. The view shows the previous result until the new one arrives (like any search-as-you-type), and the
first-photo selection after a filter that empties the selection is made when the result lands.

**Held keys are state, not events.** Panning on every key-repeat event waits for the keyboard's repeat delay and then
steps at its repeat rate, which looks like a stutter. The viewer now follows the key's press and release and moves
at a speed ramp while it is down; a press shorter than 180 ms ends with an ease to exactly one step.

**Typing must not eat commands.** A text field used to swallow every key. Now only text editing belongs to it
(characters, cursor keys, `Ctrl+A/C/V/X/Z/Y`); every other shortcut runs as it does in the view.

## 6. Mistakes worth remembering

- Added pooling and a recycling cache because they are "standard virtualization". The requirement said
  otherwise. (3.6, 3.7)
- Fitted the first memory curve the wrong way round: a *shrinking* share on bigger machines (57% at 4 GiB),
  when the intent was a small share on small machines. The numbers looked reasonable in isolation; restating
  the behaviour in words ("15% at 4 GB") caught it. Describe a formula's behaviour in a sentence and check it.
- Ran the real app with an unhandled flag (`--version`) while testing, which opened a window on the real
  desktop. Test binaries are only run with the isolated settings and a nested compositor, always.
- Wrote scratch files outside the session's scratch folder. Don't.
- Made the README demos from a handful of screenshots, which is a slideshow, not a demonstration of smoothness. They
  are now recordings of the real program at 60 fps: a headless wlroots compositor (`cage`, GPU rendering on a render
  node, output set to 120 Hz), `wf-recorder`, input from inside the program, trimmed and halved to 60 fps in an
  animated WebP (the drag-and-drop demo uses real pointer input: a small program on wdotool's wlr virtual-pointer backend, because its one-shot commands release the button when they exit; a GIF cannot go above about 33 fps and browsers slow down short frame delays).
- Recorded README GIFs by grabbing frames continuously and got blank cards: grabbing every frame starved the
  app's streaming. Recording changes what it records; compare against a run that doesn't.

## 7. What is not done

- A real touchpad has not been tested; flicks were verified with synthetic events carrying device timestamps.
  The compounding constants are guesses to tune by hand.
- Opening a folder still canonicalises and checks the path on the UI thread.
- Small (50-137 ms) UI stalls remain while `/media` loads (list growth on reload).
- The budget counts the whole process; only the thumbnail cache is shed, so a giant tree could still push the
  program past it.
- No CI yet; the self-test needs a display or offscreen Qt and the KDE Frameworks.
