# Photos Overview (Rust + Qt6 QML + KDE Kirigami)

A fast, memory-safe Linux photo overview and pixel-exact image viewer written in **Rust** with **Qt6 QML (`QtQuick`)** and **KDE Frameworks 6 (`org.kde.kirigami`, `KIconThemes`, `KCoreAddons`, `org.kde.desktop`, and `kimageformats`)**.

## Key Features

- **Native KDE Kirigami Interface**: Built with `Kirigami.ApplicationWindow`, `Kirigami.GlobalDrawer`, `Kirigami.Page`, `Kirigami.ActionToolBar` actions, `Kirigami.Chip` subfolder badges, `Kirigami.SearchField`, `Kirigami.ShadowedRectangle` cards, `Kirigami.AboutPage`, and native `org.kde.desktop` Breeze theme colors (automatically matching Breeze Light & Breeze Dark).
- **Recursive `ls -R` Folder Overview**: Displays the current directory (`.:`) and recursively all child directories (`./child:`, `./child/nested:`) as clear section headers followed by virtualized N-column photo grids.
- **Full 2D Keyboard Navigation**:
  - **Overview**: `Up`, `Down`, `Left`, `Right`, `PageUp`, `PageDown`, `Home`, `End` navigate photos across rows and across subfolder section headers (preserving your preferred column across partial rows).
  - **Open / Close Photo**: Press `Enter` (or `Space` / double-click) on a photo to open it; press `Esc`, `Enter`, or `Backspace` to return to the overview at the photo you navigated to.
  - **Directory Navigation**: `Alt+Up` ascends to the parent directory (`..`), `Alt+Down` (or clicking any `./subfolder:` header or folder chip) scopes into a child directory, `Alt+Left` / `Alt+Right` traverse folder history, `Ctrl+L` edits the location path, and `Ctrl+F` filters photos.
- **Persistent Zoom Across Photos**: Zooming to `200%`, `800%`, or any custom scale locks that exact zoom percentage and normalized pan offset across `Left` / `Right` photo transitions—never resetting back to fit unless you press `0` or `F`.
- **Strict Pixel-Exact Nearest-Neighbor Rendering**: Every thumbnail and full-resolution image uses `Qt::FastTransformation` / `GL_NEAREST` (`smooth: false`, `mipmap: false`, `antialiasing: false`) with zero blurring, filtering, or antialiasing, zooming cleanly up to **12,800% (128× per pixel)** with an optional 1px pixel-boundary grid (`G`) and live `(x, y) #RRGGBB` pixel color swatch.
- **Wide Format Support via KDE `kimageformats`**: Supports PNG, JPEG, WebP, AVIF, HEIF/HEIC, JPEG XL (`.jxl`), GIF, TIFF, BMP, QOI, SVG, PSD, Krita (`.kra`), GIMP (`.xcf`), OpenEXR, HDR, and camera RAW files.

## Building & Running

```bash
# Build native release binary
cargo build --release

# Run (opens ~/Pictures or current directory)
./target/release/photos-overview
# or via launcher wrapper:
./photos-overview

# Open a specific folder recursively
./photos-overview /path/to/photos

# Open a specific image directly in viewer mode at 200% persistent zoom
./photos-overview --zoom 200 /path/to/photos/sprite.png
```

## Keyboard Shortcuts

| Context | Key | Action |
|---|---|---|
| **Both** | `Alt+Up` | Go up to parent directory (`..`) |
| **Both** | `Alt+Down` | Scope into selected photo's subfolder |
| **Both** | `Alt+Left` / `Alt+Right` | Directory history Back / Forward |
| **Both** | `Ctrl+O` / `Ctrl+L` / `Ctrl+F` | Open folder dialog / Edit location path / Filter |
| **Both** | `F11` / `F5` / `Q` | Fullscreen / Refresh / Quit |
| **Overview** | `Up` / `Down` / `Left` / `Right` | 2D grid navigation across rows & subfolder sections |
| **Overview** | `Enter` / `Space` | Open selected photo in viewer |
| **Overview** | `+` / `−` / `Ctrl+Wheel` | Resize overview thumbnails |
| **Overview** | `R` / `E` | Toggle recursive `ls -R` scan / Show empty folders |
| **Viewer** | `Left` / `Right` | Previous / Next photo (**keeps exact zoom & pan!**) |
| **Viewer** | `+` / `−` / `Mouse Wheel` | Zoom in / out (persists across photos) |
| **Viewer** | `1` / `2` / `3` / `4` / `8` / `9` | Set persistent `100%` / `200%` / `300%` / `400%` / `800%` / `1600%` zoom |
| **Viewer** | `0` or `F` | Reset to Fit-to-Window mode |
| **Viewer** | `W`/`A`/`S`/`D` or `Up`/`Down` or `Shift+Left`/`Right` or Drag | Pan around zoomed image |
| **Viewer** | `G` | Toggle 1px pixel-boundary grid (at ≥600% zoom) |
| **Viewer** | `Esc` / `Enter` / `Backspace` | Return to recursive overview |
