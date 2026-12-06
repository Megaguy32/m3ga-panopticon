# Using M3ga Panopticon

Everything the program does, and every default shortcut. For a first look, start with the [README](../README.md).

## Features

- **Native KDE Kirigami Interface**: `Kirigami.ApplicationWindow`, `Kirigami.Page` + `Kirigami.ActionToolBar`, Dolphin-style clickable breadcrumbs, `Kirigami.SearchField` (`Ctrl+F` or `/`, matching file names, folder paths and subfolder chips, every word must match), `Kirigami.Chip` subfolder badges, `Kirigami.ShadowedRectangle` cards, `Kirigami.InlineMessage` undo banner, and native Breeze Light/Dark theming.
- **Recursive `ls -R` Overview with Selectable & Collapsible Folders**:
  - Displays the current directory (`.:`) and recursively all child directories (`./child:`, `./child/nested:`) as clear section headers followed by virtualized N-column photo grids.
  - Both **photos and folders** are selectable, and folders can be collapsed/expanded via the chevron button or **`Alt+'`**.
- **Expandable Left File Tree Sidebar (`Alt+F1`)**:
  - 3-state shortcut: **Hidden → Show & Focus**, **Shown & Unfocused → Focus**, **Shown & Focused → Hide**.
  - Dolphin-style resizable panel whose top is the **prime folder** (the folder shown in the main view). Optionally keep `/` at the top instead (menu or `Ctrl+Alt+R`).
  - A single click focuses an entry and scrolls to it if it lies below the prime folder. `Enter` / double-click moves the keyboard to that folder in the main view, where a second `Enter` makes it the prime folder; a folder outside the prime folder becomes the prime folder at once.
  - `Up`/`Down`/`Left`/`Right`/`Home`/`End`/`PgUp`/`PgDn` navigate; `Tab` returns to the main view; `Esc` closes the panel.
- **Aggregates Pane (`Alt+F2`)**:
  - The same 3-state shortcut and look as the folders panel, in the same column below it (or alone when the folders panel is hidden), resizable with the same borders and resize mode.
  - Every aggregate (`Ctrl+G`) is kept, newest first, as *name, age*: `Trip  12s ago`, counting up live. The tooltip says what it holds and where it was made. Making the same aggregate again finds the one that exists.
  - `F2` renames, `Enter` or a double click opens it again (`Alt+Left` returns), `Delete` forgets it. An aggregate is only a list of folders and photos: forgetting one never touches a file.
  - Aggregates are kept in memory for the session only (nothing is written to disk: they are quick to make again). An aggregate whose prime folder has gone says so when opened.
- **Prime Folder Navigation**: `Alt+Up` moves the prime folder up one; inside the folders panel it instead raises the tree's top (`Alt+Down` lowers it) without changing the prime folder. `Alt+L` focuses the prime folder in the breadcrumbs (`Left`/`Right`, `Enter`, `Esc`). `Alt+Left`/`Alt+Right` return to earlier prime folders with their selection and its history, collapsed folders, tree expansion and scroll position.
- **Scoped Shortcuts**: every command belongs to the views it works in (overview, photo view, folders panel), shown in the shortcut editor.
- **Two Zooms**: the view zoom (first slider, `Ctrl`+`+`/`-`/`0`, `Ctrl+Wheel`, pinch) sizes text, folders and images together; the image factor next to it (0.1×–5×; second slider, `+`/`-`, `Ctrl+Shift+Wheel`) sizes images only. Everything resizes and re-wraps live.
- **Polite on Memory**: thumbnails stay loaded for the session within a memory budget that follows a power curve of the RAM the program could have, A (what it holds plus what the system has free): `budget = 0.0694 × A^1.555` (GiB), at most 70% of A and at least 256 MiB. That is 15% of a 4 GiB machine, 33% of 16 GiB, 70% from 64 GiB. Over budget, the least recently used thumbnails go and reading ahead pauses; other programs needing memory shrinks the budget.
- **Smooth Scrolling**: cards persist while the view scrolls and the view follows the cursor like a camera. Text is laid out at its real size so KDE's antialiasing applies.
- **Focus and Shadow Cursor**: the cursor is solid while the main view has the keyboard and a faint shadow otherwise; `Alt+F3` returns to it.
- **Pane Resize Mode** (`Alt+%`): starts on the pane with the keyboard; `Right`/`Left` widen or narrow the highlighted pane, `Up`/`Down` change its height, the others sharing in proportion; `Tab` / `Shift+Tab` and `Alt+Arrows` choose the pane; `Esc` or `Alt+Esc` returns to normal mode. Borders can also be dragged with the mouse, in this mode or outside it.
- **KDE File Actions**: trash/delete (system confirmation settings), rename, create folder, properties, open with, show in file manager, undo, hidden files, all in context menus (`Menu` / `Shift+F10`). Drops onto folders, tree entries or breadcrumbs offer Dolphin's Move / Copy / Link menu.
- **Location Bar** (`Ctrl+L` or click the empty trail): KDE URL completion, recent folders, `~`, `$VARIABLES` and relative paths; `Ctrl+Space` completes.
- **Live Folders**: changes on disk appear automatically (`KDirWatch`), and previous folders are kept ready so Back is immediate.
- **Selection History**: `Ctrl+Shift+Z` / `Ctrl+Shift+Y` step through every selection without discarding any.
- **Drag and Drop**: dragging a selected item starts a native drag to other applications; dragging anything else draws a selection box (folders included, switchable in the menu).
- **Minimap Scrollbar**:
  - Kate-style minimap on the right edge showing all `ls -R` folder sections, photo rows, selected items and cursor position; drag the slider for 1:1 smooth scrolling, click to glide there, with hover section tooltip and animated mouse-wheel scrolling.
- **Gwenview-Style Multi-Selection & Undoable Clear Banner**:
  - Corner `+` / `−` toggle button on every photo card and folder header.
  - `Ctrl+Space` toggles selection, `Ctrl+Arrows` moves cursor without changing selection, `Shift+Arrows` / `Shift+Click` adds a range, and plain `Arrows` clears selection and moves cursor.
  - Clearing a multi-selection (`≥2` items) displays a `Kirigami.InlineMessage` banner with **Restore (`Ctrl+Shift+Z` / `Alt+Z`)** and **Don't show again** (re-enableable anytime in **Settings (`Ctrl+,`)**).
- **Configurable Shortcuts (`Ctrl+Alt+,`)**: an editor modelled on System Settings' Shortcuts page, with search, switchable default shortcuts, any number of custom ones (including multi-key sequences) and conflict prompts.
- **Clipboard & File Operations (Right-Click Context Menu & Shortcuts)**:
  - **Copy Image Pixels (`Ctrl+Shift+C` or context menu)**, **Copy File(s) (`Ctrl+C`)**, **Copy File Location (`Ctrl+Alt+C`)**, **Cut (`Ctrl+X`)**, and **Paste (`Ctrl+V`)** (Dolphin-compatible `application/x-kde-cutselection` + `QUrl` MIME data).
  - Pasting goes into the folder you're currently under; if multiple folders are selected (or selection spans multiple folders), a **Choose Paste Destination** dialog pops up.
- **Persistent Pixel-Exact Zoom (Zero Blur)**:
  - Zooming to `200%`, `800%`, `1600%`, etc. stays locked across `Left`/`Right` photo navigation (until `0` resets to Fit).
  - Pixel-exact viewer: nearest-neighbor rendering (`Qt::FastTransformation`, `smooth: false`, `mipmap: false`, `antialiasing: false`) with optional 1px pixel grid (`G`) and live `(x, y) #RRGGBB` pixel color swatch.

- **Click-Drag Selection**: drag a rubber band from anywhere in the overview (`Ctrl` toggles, `Shift` adds), auto-scrolling at the edges; click empty space to deselect.
- **Touchpad Gestures**: kinetic scrolling with momentum; flicks compound (about ten in a row reach top speed, scaled to the size of the view, so a huge tree like `/` can be crossed in a few seconds) and a flick against the glide slows it before turning it; pinch zooms continuously and eases to the nearest step on release; in the viewer a sideways swipe on a fitted photo changes photo.
- **Filter (`/` or `Ctrl+F`)**: narrows every folder at once and stays as you change prime folder. The text is matched against each photo's path below the prime folder (`Holiday/Coast/coast_01.jpg`), ignoring case, in one of three readings chosen with the button beside the field: **Regex** (default; e.g. `holiday/.*_0[1-3]`, `\.png$`, `(coast|woods)`; the syntax is [PCRE2](https://www.pcre.org/current/doc/html/pcre2syntax.html), so look-ahead `(?!…)` or `(*nla:…)`, look-behind `(?<!…)` or `(*nlb:…)` and back-references work), **Glob** (`*`, `?`, `[abc]`, `[!abc]`; a pattern with a wildcard must match a whole file name or path) or **Fixed text**. An invalid pattern turns red, says why, and hides nothing. Hover the (i) for a short reminder, click it for links to the documentation. `Down` or `Enter` returns the keyboard to the view; `Esc` clears the filter.
- **Viewer trail and panning**: while viewing a photo, the breadcrumbs continue in grey from the prime folder to the photo (the folders on the way can be clicked). `Shift+Up` / `Shift+Down` pan a zoomed photo vertically, `Shift+Left` / `Shift+Right` sideways (the arrow keys, `WASD` and `HJKL` pan too). A held pan key moves the view like a game character: at once, smoothly, at a steady speed (a diagonal is no faster) and it eases to rest when let go. A tap shorter than about a fifth of a second settles on exactly one step.
- **KDE Common Actions**: the shortcuts you set under System Settings > Shortcuts > Common Actions (Full Screen, Open Main Menu, Show/Hide Hidden Files, Back, Forward, Reload, Rename, Zoom, ...) are added to the program's own for the matching commands; a key the program already uses for something else keeps its meaning. They can still be changed per command in `Ctrl+Alt+,`.
- **Keyboard Access to Widgets**: `Tab` / `Shift+Tab` walk the widget hierarchy depth-first and `Ctrl+Shift+Tab` undoes a focus jump; `Enter`/`Space` presses the focused button. Holding `Alt` badges each icon-only button (menu button included, `m`) with its Kirigami accelerator letter: `Alt+<char>` presses it, `Alt+Shift+<char>` focuses it. Characters used by `Alt` shortcuts are never assigned to buttons.
- **Asynchronous Loading**: folders open immediately and are listed on background threads, with a buffering bar in the status bar (greyed out when idle) and on folder headers still loading and placeholders until each thumbnail is read.
- **Flatten and Aggregate**: `Ctrl+Shift+F` shows a folder's whole subtree as one section (pasting there goes into that folder). `Ctrl+G` / `Ctrl+Shift+G` open a flat view of the selected images and folders, with or without subfolders; `Alt+Left` or `Esc` returns. Collapsing a folder also hides its subfolders.

## Keyboard Shortcuts

Defaults; commands can be rebound with **Configure Keyboard Shortcuts…** (view and tree cursor keys are fixed).

| Context | Key | Action |
|---|---|---|
| **Global** | `Tab` / `Shift+Tab` | Next / previous widget or element |
| **Global** | `Alt` / `Alt+Shift+<char>` | Button accelerator tooltips / Focus a button |
| **Overview** | `Ctrl+A` | Select all shown photos and folders |
| **Global** | `Alt+M` / `Alt+F3` | Application menu / Focus the main view |
| **Global** | `Alt+%` / `Alt+Esc` | Pane resize mode / Normal mode |
| **Global** | `Alt+F1` | File Tree Sidebar 3-state toggle (Hidden → Show+Focus → Hide) |
| **Global** | `Alt+F2` | Aggregates pane 3-state toggle (the same three states) |
| **Aggregates pane** | `Up`/`Down`/`Home`/`End`/`PgUp`/`PgDn` | Move through the aggregates |
| **Aggregates pane** | `Enter` / `Space` | Open the aggregate |
| **Aggregates pane** | `F2` | Rename the aggregate (`Enter` saves, `Esc` cancels) |
| **Aggregates pane** | `Delete` | Forget the aggregate (its photos are never touched) |
| **Overview** | `Ctrl+G` | Aggregate the selection (or the cursor's item) |
| **Main view** | `Alt+Up` / `Alt+Down` | Move the prime folder up / Enter the cursor's subfolder |
| **Folders panel** | `Alt+Up` / `Alt+Down` | Raise / lower the tree's top |
| **Overview** | `Alt+Shift+Up` | Move the cursor to the enclosing folder |
| **Global** | `Alt+L` / `Ctrl+Shift+Tab` | Move focus to the breadcrumbs / Undo focus jump |
| **Global** | `Delete` / `Shift+Delete` / `F2` | Move to trash / Delete / Rename |
| **Global** | `Ctrl+Shift+N` / `Alt+Return` / `Ctrl+Z` | Create folder / Properties / Undo file operation |
| **Global** | `Menu` or `Shift+F10` / `Ctrl+H` | Context menu / Show hidden files |
| **Overview** | `Ctrl+Shift+A` / `Ctrl+Shift+I` | Deselect all / Invert selection |
| **Global** | `Alt+Left` / `Alt+Right` | Previous / next prime folder, restoring its state |
| **Global** | `Esc` | Deselect, or close the photo view / folders panel |
| **Global** | `Ctrl+Alt+R` | Keep `/` at the top of the folder tree |
| **Global** | `Ctrl+O` / `Ctrl+L` / `Ctrl+F` (or `/`) / `Ctrl+,` / `Ctrl+Alt+,` | Open folder / Edit path / Filter / Settings / Shortcuts |
| **Global** | `F11` / `F5` / `Q` | Fullscreen / Refresh / Quit |
| **File Tree** | `Up`/`Down` / `Left`/`Right` / `Enter` / `Tab` | Navigate / Collapse & Expand / Go to the folder (again to open it) / Focus main view |
| **Overview** | `Up`/`Down`/`Left`/`Right` | Clear selection (with undo banner) & move cursor |
| **Overview** | `Ctrl+Arrows` / `Ctrl+Space` | Move cursor without selecting / Toggle selection |
| **Overview** | `Shift+Arrows` | Add a contiguous range to the selection |
| **Overview** | `Ctrl+Shift+Z` (`Alt+Z`) / `Ctrl+Shift+Y` | Undo / redo selection change |
| **Overview** | `Ctrl+Shift+F` | Flatten / unflatten subfolders |
| **Overview** | `Ctrl+G` / `Ctrl+Shift+G` | Aggregate selection (with / without subfolders) |
| **Overview** | `Alt+'` | Collapse / Expand current or selected folders |
| **Overview** | `Ctrl+C` / `Ctrl+Shift+C` / `Ctrl+Alt+C` | Copy files (also in the viewer) / Copy image pixels / Copy file location |
| **Overview** | `Ctrl+X` / `Ctrl+V` | Cut / Paste into current or chosen folder |
| **Overview** | `Enter` / `R` / `E` / `+`/`−` | Open photo/folder / Toggle `ls -R` / Empty dirs / Thumb size |
| **Viewer** | `Left` / `Right` | Previous / Next photo (**keeps exact zoom & pan!**) |
| **Viewer** | `+`/`−`/Wheel / `1`/`2`/`3`/`4`/`8`/`9` / `0`/`F` | Persistent pixel-exact zoom / Fit to window |
| **Viewer** | `W`/`A`/`S`/`D` / Drag / `G` / `Esc` | Pan / Toggle 1px pixel grid / Return to Overview |
