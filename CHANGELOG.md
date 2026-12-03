# Changelog

All notable changes. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [Semantic Versioning](https://semver.org/) (0.x: anything may change).

## [0.0.1] - 2026-12-03

### Added
- An About window with the icon, version, and GitHub and release links.
- The Lookout icon (full colour and symbolic), installed in the icon theme and built in.
- Desktop entry for folders and image types, so it appears under "Open with" in Dolphin; several selected files open one window.
- A memory budget that is a power curve of the RAM the program could have (15% at 4 GiB, up to 70%).
- `/` opens the filter. It reads a regular expression (default), a glob or fixed text, matched against the photo's path
  below the prime folder (and the subfolder chips). A mode button picks the reading, an invalid pattern is shown in red
  with the reason and hides nothing, and the (i) button explains the syntax on hover and links the documentation.
- Subfolder chips are `Tab` stops; `Enter` opens one.
- `Down` in the filter field returns the keyboard to the view.
- While viewing a photo, the breadcrumbs continue, greyed out, from the prime folder to the photo.
- `Shift+Up` / `Shift+Down` pan a zoomed photo vertically (as `Shift+Left` / `Shift+Right` do sideways).
- KDE's Common Actions (System Settings > Shortcuts) apply: standard shortcuts such as Full Screen, Open Main Menu
  (`F10`), Show/Hide Hidden Files, Back, Forward, Reload and Rename are added to the program's own, unless the
  program already uses the key for something else.
- When a filter leaves a folder with no photos of its own, the empty message offers to go to its first subfolder.
- The keyboard shortcuts window is keyboard-driven: `Down` from the search field, `Up`/`Down` through the commands,
  `Enter`/`Space` or `Right`/`Left` to open and close one, `Tab` through its editors.
- The aggregates pane (`Alt+F2`, the same three states as the folders panel): every aggregate is kept, newest first, as
  *name, age* (`Trip  12s ago`, live), renamed with `F2`, opened again with `Enter`, forgotten with `Delete`. They are
  kept in memory for the session.
- Shortcuts work while a text field has the keyboard (the filter, the path): anything that is not text editing, such as
  `Ctrl+Shift+F`, `Alt+Left`, `F5` or `Ctrl+H`, runs as in the view; `Ctrl+A/C/V/X/Z/Y` and the cursor keys edit text.
- README demos are real recordings at 60 fps (animated WebP, Breeze Dark) instead of slideshows; a new section on what
  the program is for.
- Held pan keys (`Shift+Arrows`, `WASD`, `HJKL`) move a zoomed photo like a game character: smooth from the first
  frame instead of waiting for the keyboard's repeat delay, steady in speed, easing to rest; a quick tap settles on
  exactly one step.
- Compounding touchpad flicks: about ten reach top speed; opposing flicks slow the glide first.
- GPL-3.0-or-later `LICENSE`, `DevJournal.md`, `CONTRIBUTING.md`, a PKGBUILD for Arch Linux, README demos (Breeze Dark).
- Icon PNGs from 16 to 1024 px alongside the SVG.

### Changed
- Focus main view moved from `Alt+F2` to `Alt+F3`; `Alt+F2` is the aggregates pane.
- Thumbnails of the view always decode before background prefetch; quitting drops queued work (4.3 s to 0.2 s on 3,000 large files).
- A prime-folder change (Alt+Up) keeps the focused item, at the same place on screen.
- The watcher classifies changed paths on its own thread, so slow disks cannot stall the interface.
- Thumbnails are read from disk before Qt works out their format, so one slow file cannot hold up every decode.
- The Rust sources are formatted with `cargo fmt`.

### Fixed
- Typing in the filter over a huge tree (`/`) held the interface for seconds per key, because every key rebuilt the
  whole view on the interface thread. The result is now built on a worker and shown when it arrives, so the keyboard
  and the scrolling stay live meanwhile (60,000 photos: the longest stall went from the length of the build to
  about 100-250 ms).
- Flick speed is px per real second: stalls (scanning `/`) no longer reset compounding.
- The low-memory check never read `/proc/meminfo`; it does now.
- A click in the view takes the keyboard back; `Tab` keeps the arrow keys.
- The filter stays when the prime folder changes (the field kept its text while the core had dropped the filter).
- Clicking a header button or chip while the filter field had the keyboard no longer swallows the arrow keys.
- Typing in the filter no longer loses the keyboard when the matches change under the cursor (typing `jpgg` where
  nothing matched sent the focus to the view mid-word).
- *Open as Prime Folder* in the folders panel's context menu did nothing (the QML called a C++ method that was not
  exposed to it); it now opens the folder, with or without a filter.
- `Ctrl+L` gives the path field the keyboard for real: `Tab` carries on from it, not from where the view had been.
- Kirigami's toolbar is no longer a `Tab` stop that only forwarded to its first button (one `Tab` did nothing there).
- Menus of the filter bar take the keys while they are open.
- A view that changes once, such as an aggregate, could stay half drawn (grey cards without pictures or names) until
  the next event: the fade-in is now followed to its end.

## [0.0.0] - 2026-12-03

First release.
