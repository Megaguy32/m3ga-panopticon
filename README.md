<p align="center">
  <img src="icons/hicolor/scalable/apps/io.github.megaguy32.panopticon.svg" width="128" alt="M3ga Panopticon icon">
</p>

<h1 align="center">M3ga Panopticon</h1>

<p align="center">
  Every photo under a folder at once, <code>ls -R</code> style, and a pixel-exact viewer.<br>
  A fast photo overview for KDE Plasma, written in Rust, C++ and Qt Quick with Kirigami.
</p>

<p align="center">
  <a href="https://github.com/Megaguy32/m3ga-panopticon/releases"><img alt="release" src="https://img.shields.io/github/v/release/Megaguy32/m3ga-panopticon?include_prereleases"></a>
  <img alt="license" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue">
  <img alt="platform" src="https://img.shields.io/badge/platform-KDE%20Plasma%20%C2%B7%20Linux-1d99f3">
</p>

![The overview: a folder's photos in sections, the folders panel on the left, the minimap on the right](docs/screenshot-overview.png)

Open a folder and see **all** of its photos, with every subfolder as a section, in one scrolling view.
Photos stay loaded for the whole session, so scrolling back is instant, and the interface never waits
for the disk: not on a 3,000-photo tree, not on `/`, not on a slow USB drive.

## See it

**Flicks compound.** Each flick in the same direction speeds the glide up (about ten reach top speed); a flick against it slows it first.

![Touchpad flicks compounding through the overview](docs/demo-scroll.gif)

**Filter as you type.** File names, folder paths and subfolder chips all follow the filter.

![Typing a filter](docs/demo-filter.gif)

**Pixel-exact viewer.** Zoom stays locked while you step through photos; `G` toggles a 1 px grid.

![Zooming to 400% with the pixel grid, then stepping to the next photos](docs/demo-viewer.gif)

## Highlights

- **The whole tree at once.** Subfolders become sections with chips; fold, flatten, filter and select across them.
- **Instant and smooth.** The photo cards are drawn by Qt's scene graph with flat per-frame cost; thumbnails are
  GPU-compressed (BC7), decoded on background threads, and the ones in view always go first.
- **Polite with memory.** Thumbnails are kept for the session within a budget that grows with your RAM
  (15% of a 4 GiB machine, 33% of 16 GiB, at most 70%).
- **Pixel-exact viewer.** Nearest-neighbour zoom that stays put as you step through photos; a 1 px grid and a live colour readout.
- **Touchpad that means it.** Kinetic scrolling where repeated flicks compound, so crossing a huge tree takes a few flicks.
- **A KDE citizen.** Kirigami look, KIO for every file operation (trash, rename, paste, drag between apps),
  configurable shortcuts, live folders through KDirWatch, "Open with" from Dolphin.
- **Keyboard first.** Every command has a shortcut; `Alt` shows accelerators for buttons; `/` filters.

The full feature list and every shortcut are in [docs/USAGE.md](docs/USAGE.md).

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
