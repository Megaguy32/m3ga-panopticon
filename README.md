<p align="center">
  <img src="icons/hicolor/1024x1024/apps/io.github.megaguy32.panopticon.png" width="128" alt="M3ga Panopticon icon">
</p>

<h1 align="center">M3ga Panopticon</h1>

<p align="center">
  <b>See every photo in every folder at once.</b><br>
  A recursive, <code>ls -R</code>-style photo overview for KDE Plasma: your whole tree on one scrolling screen,
  real file-manager operations, and a UI that never makes you wait.
</p>

<p align="center">
  <a href="https://github.com/Megaguy32/m3ga-panopticon/releases"><img alt="release" src="https://img.shields.io/github/v/release/Megaguy32/m3ga-panopticon?include_prereleases"></a>
  <img alt="license" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue">
  <img alt="platform" src="https://img.shields.io/badge/platform-KDE%20Plasma%20%C2%B7%20Linux-1d99f3">
</p>

![Panopticon: City, Family, Holiday/Coast and Holiday/Mountains all in one view, with the folders panel and the minimap](docs/screenshot-panopticon.png)

## The Panopticon

Other viewers show one folder at a time. Panopticon shows **all of them, together**. Open a folder and every
subfolder, however deep, becomes a section in one continuous view, with its photos laid out under it, exactly like
`ls -R` but with pictures. Nothing is hidden behind a click.

- **Whole trees, one view.** Scroll through hundreds of folders without opening any of them. The minimap on the right
  shows every section, row and selection at a glance; drag it, or click to glide there.
- **Fold, flatten, filter.** Collapse folders (`Alt+'`), flatten a subtree into one section (`Ctrl+Shift+F`), or
  filter by words in file names and folder paths (`/`); the subfolder chips follow the filter.
- **Select across folders.** Rubber-band, `Shift`/`Ctrl` click, `Ctrl+A`: a selection can span any number of folders
  and everything you do next applies to all of it.
- **Live.** Folders update as files change on disk, and Back returns to where you were, folded as you left it.

## Supa smooth

The whole design serves one rule: **the interface never waits.** The goal is a steady 120 fps and a keyboard that
always answers, on a 3,000-photo tree, on `/`, and on a slow USB drive.

![Compounding touchpad flicks carry the view through the whole tree](docs/demo-scroll.gif)

- **No photo is a widget.** The cards are drawn by Qt's scene graph straight from plain data, so the cost per frame
  does not grow with the number of photos, and a scroll moves a single transform.
- **A viewport appears as one batch.** The thumbnails you can see are always decoded first (they fill in within about
  150 ms of a jump, even with thousands of large files queued behind them), and the folders around the view are
  prepared while it is still.
- **Instant folders.** Changing folder shows the new folder and its reserved space in the first frame; the rest
  streams in, nearest the view first. Folding never reloads anything.
- **Never forgets.** Thumbnails stay loaded for the session, GPU-compressed (BC7, a quarter of the memory), within a
  memory budget that grows with your RAM, so scrolling back is instant.
- **Disks cannot stall it.** Reading, decoding, watching and listing run on lower-priority threads that give way to the
  interface; one slow file or mount cannot freeze the keyboard.
- **Touchpads that mean it.** Flicks compound: about ten in a row reach a top speed scaled to the size of the view, so
  crossing a huge tree takes a few flicks, and a flick against the glide slows it first.

## A real file manager, KDE-native

Panopticon does not pretend to manage files; it uses the same KDE machinery as Dolphin, so it behaves like the
rest of your desktop.

![Selecting photos across a folder, then KDE's rename and properties dialogs](docs/demo-fileops.gif)

- **Drag and drop.** Drag any selection to another application, or onto a folder, a folders-panel entry or a
  breadcrumb, and you get Dolphin's *Move / Copy / Link* menu (or hold a modifier to choose). Dragging empty space
  draws a selection box.
- **Every operation goes through KIO.** Trash and delete with your system's confirmation settings, rename (including
  enumerating many files at once), create folder, paste and move with conflict handling and progress, properties,
  *Open with…*, *Show in file manager*, and **undo** through KDE's own undo manager.
- **Clipboard that other apps understand.** Copy files, copy a path, or copy an image's pixels; cut and paste are
  Dolphin-compatible.
- **Fits in.** Kirigami interface in your Breeze theme, shortcuts you can rebind in KDE's usual style, "Open with" from
  Dolphin, and live updates through `KDirWatch`.

## And a pixel-exact viewer

Press `Enter` on any photo. Zoom is nearest-neighbour and **stays locked as you step through photos**, with a 1 px grid
and a live colour readout, for sprites, screenshots and anything where every pixel matters.

![Zooming to 400% with the pixel grid, then stepping to the next photos](docs/demo-viewer.gif)

![Typing a filter narrows every folder at once](docs/demo-filter.gif)

## Install

### Arch Linux

```bash
git clone https://github.com/Megaguy32/m3ga-panopticon.git
cd m3ga-panopticon/packaging/arch
makepkg -si
```

### From source

You need Rust (cargo), CMake 3.24+, Ninja, Qt 6.8+ (base, declarative, svg), Extra CMake Modules and KDE Frameworks 6
(Kirigami, KIO, KXmlGui, KConfig, KCompletion, KCoreAddons, KIconThemes, KWidgetsAddons, KJobWidgets, KDeclarative,
qqc2-desktop-style). The first configure downloads two CMake helpers and the pinned CXX-Qt crates, so it needs network.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix ~/.local      # program, desktop entry and icons
```

The installed desktop entry registers Panopticon for folders and common image formats, so it appears under **Open with** in Dolphin.

## Usage

```bash
m3ga-panopticon                      # ~/Pictures
m3ga-panopticon ~/Pictures/Trip      # a folder
m3ga-panopticon photo.png            # an image: opens in the viewer
m3ga-panopticon --zoom 800 sprite.png
```

| | |
|---|---|
| `Ctrl+L` | edit the path |
| `Ctrl+F` or `/` | filter by file name or folder |
| `Alt+F1` | folders panel |
| `Alt+Up` | move the prime folder up |
| `Enter` | open the photo or folder |
| `Alt+'` | fold or unfold folders |
| `Ctrl+Space`, `Shift+Arrows` | select |
| `Alt+M` | application menu |
| `Ctrl+Alt+,` | edit every shortcut |

## Design in one paragraph

The UI thread is sacred. Anything that touches the disk, decodes an image or walks a tree runs somewhere else,
at a lower priority than the interface, and anything on screen is drawn from plain data in one pass. The engine
(scanning, the section model, selection and undo, the filter) is Rust and tested with `cargo test`; everything
that touches Qt and KDE is C++; the chrome is QML. [DevJournal.md](DevJournal.md) tells the story: what was tried,
what was measured, what was thrown away and why.

## Development

```bash
cargo test --release                       # the engine's unit and integration tests
cargo fmt && cargo clippy --release        # keep it tidy
./build/bin/m3ga-panopticon --self-test    # end-to-end UI test (run it offscreen: QT_QPA_PLATFORM=offscreen)
PANOPTICON_PROFILE=1 ./build/bin/m3ga-panopticon ~/Pictures   # per-thread timing, overruns, stalls
```

Other switches: `PANOPTICON_MEMORY_BUDGET_MIB=N` forces the memory budget, `PANOPTICON_FAKE_LOW_MEMORY=1` forces
the low-memory path, `PANOPTICON_NO_COMPRESSED_THUMBS=1` turns off BC7. See [CONTRIBUTING.md](CONTRIBUTING.md).

### Layout

| Path | What |
|---|---|
| `src/` | the Rust engine: `core.rs` (state and commands), `model.rs`, `builder.rs` (sections, rows, filter), `scan.rs` and `intake.rs` (listing threads), `grid.rs`, and the CXX-Qt bridge `core_api.rs` |
| `cpp/` | the Qt and KDE side: `bridge.cpp` (KIO, actions, providers), `photogrid.cpp` and `cardlayer.cpp` (the scene-graph grid), `photoview.cpp` (the viewer), `momentum.h` (touchpad), `memorypressure.h`, `bc7.h` |
| `qml/` | window, pages, menus and dialogs, compiled ahead of time into a QML module |
| `icons/` | the Lookout icon, full colour and symbolic |
| `packaging/` | distribution packaging |
| `docs/` | usage guide and screenshots |

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
