# Changelog

All notable changes. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [Semantic Versioning](https://semver.org/) (0.x: anything may change).

## [0.0.1] - unreleased

### Added
- An About window with the icon, version, and GitHub and release links.
- The Lookout icon (full colour and symbolic), installed in the icon theme and built in.
- Desktop entry for folders and image types, so it appears under "Open with" in Dolphin; several selected files open one window.
- A memory budget that is a power curve of the RAM the program could have (15% at 4 GiB, up to 70%).
- `/` opens the filter; the filter matches file names, folder paths and subfolder chips.
- Compounding touchpad flicks: about ten reach top speed; opposing flicks slow the glide first.
- GPL-3.0-or-later `LICENSE`, `DevJournal.md`, `CONTRIBUTING.md`, a PKGBUILD for Arch Linux, README demos (Breeze Dark).
- Icon PNGs from 16 to 1024 px alongside the SVG.

### Changed
- Thumbnails of the view always decode before background prefetch; quitting drops queued work (4.3 s to 0.2 s on 3,000 large files).
- A prime-folder change (Alt+Up) keeps the focused item, at the same place on screen.
- The watcher classifies changed paths on its own thread, so slow disks cannot stall the interface.
- Thumbnails are read from disk before Qt works out their format, so one slow file cannot hold up every decode.
- The Rust sources are formatted with `cargo fmt`.

### Fixed
- Flick speed is px per real second: stalls (scanning `/`) no longer reset compounding.
- The low-memory check never read `/proc/meminfo`; it does now.
- A click in the view takes the keyboard back; `Tab` keeps the arrow keys.

## [0.0.0] - 2026-12-03

First release.
