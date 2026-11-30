# Photos Overview (Rust + Qt6 QML + KDE Kirigami)

A fast, memory-safe Linux photo overview and pixel-exact image viewer written in **Rust** with **Qt6 QML (`QtQuick`)** and **KDE Frameworks 6 (`org.kde.kirigami`, `KIconThemes`, `KCoreAddons`, `org.kde.desktop`, and `kimageformats`)**.

## Key Features

- **Native KDE Kirigami Interface**: `Kirigami.ApplicationWindow`, `Kirigami.GlobalDrawer`, `Kirigami.Page` + `Kirigami.ActionToolBar`, Dolphin-style clickable breadcrumbs, `Kirigami.SearchField` (`Ctrl+F`), `Kirigami.Chip` subfolder badges, `Kirigami.ShadowedRectangle` cards, `Kirigami.InlineMessage` undo banner, and native Breeze Light/Dark theming.
- **Recursive `ls -R` Overview with Selectable & Collapsible Folders**:
  - Displays the current directory (`.:`) and recursively all child directories (`./child:`, `./child/nested:`) as clear section headers followed by virtualized N-column photo grids.
  - Both **photos and folders** are selectable, and folders can be collapsed/expanded via the chevron button or **`Alt+'`**.
- **Expandable Left File Tree Sidebar (`Alt+F1`)**:
  - 3-state shortcut: **Hidden → Show & Focus**, **Shown & Unfocused → Focus**, **Shown & Focused → Hide**.
  - Navigate folders with `Up`/`Down`/`Left`/`Right`; `Enter` / click / double-click shifts the main viewport directly to that section if visible, or opens that folder as root if not visible in the main pane.
- **Minimap Scrollbar**:
  - Interactive minimap on the right edge showing all `ls -R` folder sections, photo rows, selected items, cursor position, draggable viewport lens, and hover section tooltip.
- **Gwenview-Style Multi-Selection & Undoable Clear Banner**:
  - Corner `+` / `−` toggle button on every photo card and folder header.
  - `Ctrl+Space` toggles selection, `Ctrl+Arrows` moves cursor without changing selection, `Shift+Arrows` drags range selection, and plain `Arrows` clears selection and moves cursor.
  - Clearing a multi-selection (`≥2` items) displays a `Kirigami.InlineMessage` banner with **Restore (`Ctrl+Shift+Z` / `Alt+Z`)** and **Don't show again** (re-enableable anytime in **Settings (`Ctrl+,`)**).
- **Clipboard & File Operations (Right-Click Context Menu & Shortcuts)**:
  - **Copy Image (`Ctrl+Shift+C` / `Ctrl+C` in Viewer)**, **Copy File(s) (`Ctrl+C`)**, **Copy File Location (`Ctrl+Alt+C`)**, **Cut (`Ctrl+X`)**, and **Paste (`Ctrl+V`)** (Dolphin-compatible `application/x-kde-cutselection` + `QUrl` MIME data).
  - Pasting goes into the folder you're currently under; if multiple folders are selected (or selection spans multiple folders), a **Choose Paste Destination** dialog pops up.
- **Persistent Pixel-Exact Zoom (Zero Blur)**:
  - Zooming to `200%`, `800%`, `1600%`, etc. stays locked across `Left`/`Right` photo navigation (until `0` or `F` resets to Fit).
  - Strict nearest-neighbor rendering (`Qt::FastTransformation`, `smooth: false`, `mipmap: false`, `antialiasing: false`) with optional 1px pixel grid (`G`) and live `(x, y) #RRGGBB` pixel color swatch.

## Building & Running

```bash
cargo build --release
./photos-overview [PATH]
./photos-overview --zoom 200 /path/to/photos/sprite.png
./target/release/photos-overview --self-test
```

## Keyboard Shortcuts

| Context | Key | Action |
|---|---|---|
| **Global** | `Alt+F1` | File Tree Sidebar 3-state toggle (Hidden → Show+Focus → Hide) |
| **Global** | `Alt+Up` / `Alt+Down` | Parent directory (`..`) / Scope into current subfolder |
| **Global** | `Alt+Left` / `Alt+Right` | Folder history Back / Forward |
| **Global** | `Ctrl+O` / `Ctrl+L` / `Ctrl+F` / `Ctrl+,` | Open folder / Edit path / Filter / Settings |
| **Global** | `F11` / `F5` / `Q` | Fullscreen / Refresh / Quit |
| **File Tree** | `Up`/`Down` / `Left`/`Right` / `Enter` / `Esc` | Navigate folders / Collapse & Expand / Jump or Open / Unfocus |
| **Overview** | `Up`/`Down`/`Left`/`Right` | Clear selection (with undo banner) & move cursor |
| **Overview** | `Ctrl+Arrows` / `Ctrl+Space` | Move cursor without selecting / Toggle selection |
| **Overview** | `Shift+Arrows` | Drag contiguous multi-selection |
| **Overview** | `Ctrl+Shift+Z` or `Alt+Z` | Restore cleared multi-selection |
| **Overview** | `Alt+'` | Collapse / Expand current or selected folders |
| **Overview** | `Ctrl+C` / `Ctrl+Shift+C` / `Ctrl+Alt+C` | Copy files / Copy image pixels / Copy file location |
| **Overview** | `Ctrl+X` / `Ctrl+V` | Cut / Paste into current or chosen folder |
| **Overview** | `Enter` / `R` / `E` / `+`/`−` | Open photo/folder / Toggle `ls -R` / Empty dirs / Thumb size |
| **Viewer** | `Left` / `Right` | Previous / Next photo (**keeps exact zoom & pan!**) |
| **Viewer** | `+`/`−`/Wheel / `1`/`2`/`3`/`4`/`8`/`9` / `0`/`F` | Persistent pixel-exact zoom / Fit to window |
| **Viewer** | `W`/`A`/`S`/`D` / Drag / `G` / `Esc` | Pan / Toggle 1px pixel grid / Return to Overview |
