<p align="center">
  <img src="icons/hicolor/1024x1024/apps/io.github.megaguy32.panopticon.png" width="128" alt="M3ga Panopticon icon">
</p>

<h1 align="center">M3ga Panopticon</h1>

<p align="center">
  <b>See every photo in every folder at once.</b><br>
  A recursive, ls -R style photo overview for KDE Plasma: your whole tree on one scrolling screen,
  real file-manager operations, and a UI that never makes you wait.
</p>

<p align="center">
  <a href="https://github.com/Megaguy32/m3ga-panopticon/releases"><img alt="release" src="https://img.shields.io/github/v/release/Megaguy32/m3ga-panopticon?include_prereleases"></a>
  <img alt="license" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue">
  <img alt="platform" src="https://img.shields.io/badge/platform-KDE%20Plasma%20%C2%B7%20Linux-1d99f3">
</p>

<p align="center">
  <a href="https://youtu.be/63sfIqw0QVY"><img src="docs/video-thumbnail.png" width="100%" alt="Watch the M3ga Panopticon demo video on YouTube"></a><br>
  <a href="https://youtu.be/63sfIqw0QVY"><b>▶ Watch the demo on YouTube</b></a>
</p>

![Panopticon: City, Family, Holiday/Coast and Holiday/Mountains all in one view, with the folders panel and the minimap](docs/screenshot-panopticon.png)

## The Panopticon

Other viewers show one folder at a time. Panopticon shows **all of them, together**. Open a folder and every
subfolder, however deep, becomes a section in one continuous view, with its photos laid out under it, exactly like
`ls -R` but with pictures. The minimap on the right shows every section, row and selection at a glance; drag it, or
click to glide there.

### Filter

Type `/` and every folder narrows at once. The filter reads a **regular expression** (default), a **glob** or
**fixed text** against each photo's path; the (i) button explains the syntax and links the documentation. It stays as
you change folder, and the subfolder chips follow it.

Regular expressions are [PCRE2](https://www.pcre.org/current/doc/html/pcre2syntax.html), so look-around and
back-references work: `coast_(*nla:01)` is `coast_` not followed by `01`, `(*nlb:coast_)01` is `01` not preceded by
`coast_`, and `^(*nla:.*private).*$` hides every path that mentions `private`. The short forms `(?!…)` and `(?<!…)`
mean the same.

![Typing a filter narrows every folder at once](docs/demo-filter.webp)

### Select across folders, and get it back

Rubber-band, `Shift`/`Ctrl` click, `Ctrl+A`: a selection can span any number of folders and everything you do next
applies to all of it. Clear it by accident and a banner offers it back (`Ctrl+Shift+Z`); selection changes have
undo and redo of their own.

![Selecting five photos, clearing the selection by accident, and restoring it](docs/demo-recover.webp)

### Flatten and aggregate

Flatten (`Ctrl+Shift+F`) merges a folder and everything under it into one section. Aggregate (`Ctrl+G`) opens a flat
view of whatever you have selected, from any number of folders, and `Alt+Left` returns to where you were.

![Flattening a folder tree into one section, then aggregating two folders](docs/demo-flatten.webp)

Folders can also be folded (`Alt+'`), update live as files change on disk, and Back returns to where you were, folded
as you left it.

### Aggregates keep their place

Every aggregate you make is kept, newest first, in the **aggregates pane** (`Alt+F2`, the same three states as the
folders panel: show and focus, focus, hide). Each entry reads *name, how long ago*: `Trip  12s ago`. `F2` renames it,
`Enter` opens it again, `Delete` forgets it (the photos are never touched, an aggregate is only a list). They are kept
in memory for the session, like thumbnails. `Alt+F3` returns to the main view.

![Making two aggregates, naming one, and opening them again from the aggregates pane](docs/demo-aggregates.webp)

## Supa smooth

The whole design serves one rule: **the interface never waits.** The goal is a steady 120 fps and a keyboard that
always answers, on a 3,000-photo tree, on `/`, and on a slow USB drive. Every demo on this page is a real recording
of the running program in the Breeze Dark theme, at 60 frames a second.

![Compounding touchpad flicks carry the view through the whole tree](docs/demo-scroll.webp)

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

![Selecting photos across a folder, then KDE's rename and properties dialogs](docs/demo-fileops.webp)

- **Drag and drop.** Drag any selection to another application, or onto a folder, a folders-panel entry or a
  breadcrumb, and you get Dolphin's *Move / Copy / Link* menu (or hold a modifier to choose). Dragging empty space
  draws a selection box.

  ![Selecting three photos and dragging them onto a folder in the folders panel, then Copy Here](docs/demo-dragdrop.webp)

- **Every operation goes through KIO.** Trash and delete with your system's confirmation settings, rename (including
  enumerating many files at once), create folder, paste and move with conflict handling and progress, properties,
  *Open with…*, *Show in file manager*, and **undo** through KDE's own undo manager.
- **Clipboard that other apps understand.** Copy files, copy a path, or copy an image's pixels; cut and paste are
  Dolphin-compatible.
- **Fits in.** Kirigami interface in your Breeze theme, shortcuts you can rebind in KDE's usual style (and KDE's
  Common Actions shortcuts are honoured), "Open with" from Dolphin, and live updates through `KDirWatch`.

## A pixel-exact viewer

Press `Enter` on any photo. Zoom is nearest-neighbour and **stays locked as you step through photos**, with a 1 px grid
and a live colour readout, for sprites, screenshots and anything where every pixel matters. A greyed-out trail in the
breadcrumbs shows the way from the prime folder to the photo.

![Zooming to 400% with the pixel grid, then stepping to the next photos](docs/demo-viewer.webp)

## What it is for

- **Culling a shoot that spans folders.** Two cameras, three days, one card dump per day: scroll it as a single
  contact sheet, select the rejects across every folder at once and trash them in one go.
- **Building a shortlist from everywhere.** Pick the best frames from a dozen folders, aggregate them, name the
  aggregate "Client picks" and come back to it tomorrow; copy or drag the lot into one folder when it is final.
- **Merging imports and spotting duplicates.** After copying phones and cards into one tree, flatten it and look
  for the same shot twice; filter on `IMG_04\d\d` to line up one burst, whichever folder each frame landed in.
- **Finding the photo whose folder you forgot.** One regex or glob over the whole tree, and the chips lead to the
  folder it is in.
- **Sprites, screenshots and UI checks.** Open a frame at 800% with the pixel grid, then step through the rest at
  the same zoom and position: animation frames, icon sets, before and after screenshots, texture atlases.
- **Timelapse, microscopy, astronomy and drone runs.** Thousands of frames in dated folders: the minimap is a film
  strip, and the viewer keeps zoom and position so a focus drift or a hot pixel stands out frame to frame.
- **Reviewing a pile of generated images.** Render or training outputs in one folder per run: flatten them,
  filter by seed or run name, and compare runs side by side without opening anything.
- **Rescuing an old drive.** Point it at a USB disk or NAS you no longer remember and see what is on it, in the
  time it takes to scroll, while the slow disk is read in the background and never blocks the window; then move the
  keepers with Dolphin's own Move / Copy menu.

## Install

### Arch Linux (AUR)

Two packages are on the [AUR](https://aur.archlinux.org/):

```bash
yay -S m3ga-panopticon        # builds from source
yay -S m3ga-panopticon-bin    # prebuilt, installs in seconds
```

(or any other AUR helper, or `git clone https://aur.archlinux.org/m3ga-panopticon.git && cd m3ga-panopticon && makepkg -si`).
The PKGBUILDs are also kept in this repository, under `packaging/arch` and `packaging/arch-bin`.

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
| `Ctrl+F` or `/` | filter (regex, glob or fixed text) |
| `Alt+F1` | folders panel |
| `Alt+F2` | aggregates panel |
| `Alt+F3` | back to the main view |
| `Ctrl+G` | aggregate the selection |
| `Alt+Up` | move the prime folder up |
| `Enter` | open the photo or folder |
| `Alt+'` | fold or unfold folders |
| `Alt+Shift+'` | unfold the selected folders (never folds) |
| `Ctrl+Space`, `Shift+Arrows` | select |
| `Alt+M` | application menu |
| `Ctrl+Alt+,` | edit every shortcut |

## More

[docs/USAGE.md](docs/USAGE.md) lists every feature and shortcut. [DevJournal.md](DevJournal.md) tells the story: the
philosophy, what was tried, measured and thrown away, and why. [CONTRIBUTING.md](CONTRIBUTING.md) covers building,
testing and the code layout.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
