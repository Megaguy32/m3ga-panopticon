# Contributing

Thanks for looking. This is a small, opinionated program; please read the [README](README.md) and the
philosophy in [DevJournal.md](DevJournal.md) first, because most "obvious" improvements were already tried.

## Ground rules

1. **The UI thread never waits.** No disk access, decoding, or locks that something slow can hold, on the
   GUI thread. If you must, measure it with `PANOPTICON_PROFILE=1` and say so.
2. **Things stay loaded.** Don't add pooling, recycling or eviction on leaving the view; memory is shed
   only through the budget in `cpp/memorypressure.h`.
3. **Use KDE's implementations** (KIO, KActionCollection, KDirWatch, ...) unless the profiler shows a bottleneck.
4. **Measure, don't assume.** Performance changes come with a before/after number; behaviour changes come
   with a test or a probe.
5. **Never test on someone's real desktop.** Run the UI offscreen (`QT_QPA_PLATFORM=offscreen`) or in a nested
   compositor (`kwin_wayland --virtual`).

## Building and testing

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cargo test --release                       # engine tests
cargo fmt && cargo clippy --release        # must be clean
QT_QPA_PLATFORM=offscreen ./build/bin/m3ga-panopticon --self-test
```

Use a throwaway `XDG_CONFIG_HOME` when running the self-test so your own settings are untouched.

Switches for investigating: `PANOPTICON_PROFILE=1` (per-thread timing, overruns, stalls),
`PANOPTICON_MEMORY_BUDGET_MIB=N` (force the memory budget), `PANOPTICON_FAKE_LOW_MEMORY=1` (force the low-memory
path), `PANOPTICON_NO_COMPRESSED_THUMBS=1` (turn off BC7).

## Layout

Rust (`src/`) is the engine and has no GUI types in its logic; C++ (`cpp/`) holds the Qt and KDE side and
everything that runs per frame; QML (`qml/`) is chrome only.

| Path | What |
|---|---|
| `src/` | `core.rs` (state and commands), `model.rs`, `builder.rs` (sections, rows), `filter.rs` (the filter), `scan.rs` and `intake.rs` (listing threads), `grid.rs`, and the CXX-Qt bridge `core_api.rs` |
| `cpp/` | `bridge.cpp` (KIO, actions, providers), `photogrid.cpp` and `cardlayer.cpp` (the scene-graph grid), `photoview.cpp` (the viewer), `navigation.cpp` (keyboard), `momentum.h` (touchpad), `memorypressure.h`, `bc7.h` |
| `qml/` | window, pages, menus and dialogs, compiled ahead of time into a QML module |
| `icons/`, `packaging/`, `docs/` | the Lookout icon, distribution packaging, usage guide and screenshots |

## Commits and pull requests

- Small commits with a message that says *why*; `feat:`, `fix:`, `perf:`, `docs:`, `build:`, `refactor:`.
- Update `CHANGELOG.md` under *Unreleased*.
- New shortcuts go into the action table in `cpp/bridge.cpp` (so the shortcut editor lists them) and `docs/USAGE.md`.
