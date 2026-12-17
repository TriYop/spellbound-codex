# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

MasterTweak is a standalone **offline auto-mastering** application:

- **Input:** WAV / FLAC / AIFF.
- **Profile:** a MixAdvice preset XML — a preset XML from the Spellbound preset library (user dir `~/.local/share/spellbound/presets`, system dir `/usr/share/spellbound/presets`; the legacy `~/.config/MixAdvice/Presets` is still read as a fallback). Presets are produced by Codex's own preset builder (the former Python `preset-builder` is retired) or exported by MixAdvice.
- **Output:** mastered WAV / FLAC rendered offline at high quality (no real-time constraints during render).
- **Frontends:** Qt6 GUI + CLI, both driving the same `mastertweak_core` static lib.
- **Preview:** post-render playback via miniaudio (re-render on parameter change).

MasterTweak's `core/` now consumes `AudioPlugins/Common`'s `common/dsp`/`common/analysis` modules (the same shared library TrueSight, MixAdvice's current name, also consumes or will consume) — this replaces what used to be independently-duplicated implementations of the band layout and advice algorithm. It's still **JUCE-free**, and `Common` is pulled in via CMake `FetchContent`, not a git submodule. The only remaining external contract is MixAdvice's preset XML schema (v1 core: `bandRmsDb[7]`, `bandMinCorr[7]`, `bandTransientDb[7]`, `overallRmsDb`, `overallMinCorr`, `name`, `description`).

## Build Commands

### Linux prerequisites (one-time)

```bash
sudo apt install cmake ninja-build build-essential git curl \
    libsndfile1-dev libtag-dev libsqlite3-dev qt6-base-dev pkg-config libasound2-dev
```

### Configure / build

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build --parallel
```

CLI and GUI binaries land in `build/cli/mastertweak` and `build/gui/MasterTweak`.

### Tests

```bash
ctest --test-dir build --output-on-failure
# or
./build/tests/mastertweak_tests
```

### Headless build (CI / CLI-only environments)

```bash
cmake -B build -G Ninja -DMASTERTWEAK_BUILD_GUI=OFF
```

### Release tarball *(Phase 9, not yet wired)*

```bash
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
cd build-release && cpack
```

## Preset builder and library

Codex is the only preset builder. `preset_builder/` is a Qt-free hexagonal library (domain, ports, SQLite adapters, services) used by the GUI dialog and the CLI.

- **Paths (XDG, resolved by Common's `SpellboundDirs`):** user presets `~/.local/share/spellbound/presets`, system presets `/usr/share/spellbound/presets`, database `~/.local/share/spellbound/preset_builder.db`. Legacy `~/.config/MixAdvice/Presets` is a read-only fallback handled by Common. `resolvePreset` order: literal path, preset name (user overrides system), then file stem.
- **Schema:** SQLite, versioned with `PRAGMA user_version` (v1, v2). Migrations live in `preset_builder/.../schema_migrations`; v2 adds loudness, width and codec/duration columns.
- **Analysis:** besides per-band RMS/correlation/crest, tracks get integrated LUFS, true peak, PLR, LRA and per-band stereo width (Common v0.20.0, pinned in `CMakeLists.txt`).
- **Export:** presets are written as v2 XML to the user presets dir. File names are sanitised; when sanitisation changes a name (or a different file already owns it), a hash suffix is appended so nothing is silently overwritten.
- **Legacy import:** one-shot, read-only import of the old Python database: `mastertweak library import-legacy [--from PATH]` (default `~/.config/MixAdvice/preset_builder.db`). Imported tracks are flagged for re-analysis.
- **Re-analysis:** `mastertweak library reanalyse [--jobs N]` is resumable and parallel; exit codes 0 = done, 1 = error, 2 = some tracks still pending.
- **Supersede:** a lossy track can be replaced by a lossless twin (same title and artist ignoring case, durations known and within 3 s). Tracks whose metadata is only filename-derived are never eligible, on either side. `mastertweak library supersede --list` is read-only; applying requires explicit confirmation in the GUI (Bibliothèque tab).
- **Similar selection:** a `TrackIndex` port (in-memory adapter) finds neighbours of a selection using the enriched distance; used by the GUI.

## Architecture

### Layout

```
core/                     # static lib, pure C++20, no Qt, no JUCE
  include/mastertweak/
    io.hpp                # libsndfile wrapper: AudioFile, read/write WAV/FLAC/AIFF
    preset.hpp            # PresetData + XML loader (via AudioPluginsCommon::analysis::PresetIO) matching MixAdvice schema;
                          #  resolvePreset(name|path, SpellboundDirs) / enumeratePresets()
    analysis.hpp          # SevenBandAnalyser: LR cascade, per-band RMS/corr/crest
    advice.hpp            # AdviceSet + deriveAdvice(analysis, preset) → AdviceSet
    pipeline.hpp          # load → analyse → derive → render → save
    dsp/
      biquad.hpp          # cookbook biquads (bell, low/high shelf)
      linkwitz_riley.hpp  # 4th-order LR crossover
      parametric_eq.hpp   # 7-band cascaded biquads driven by AdviceSet
      compressor.hpp      # RMS-detector compressor
      multiband_comp.hpp  # split → 7× compressor → sum
      mixbus_comp.hpp
      saturator.hpp       # tanh / soft-clip
      stereo_width.hpp    # M/S decode → per-band width → encode
      limiter.hpp         # lookahead brickwall, true-peak via 4× oversampling
      dither.hpp          # TPDF dither for 16-bit output
  src/                    # implementations
cli/                      # CLI (CLI11): render/analyse + `library` subcommands (library_commands.cpp)
gui/                      # Qt6 frontend; Preset Builder dialog (tabs: Ingest, Browse/Tag, Create Preset,
                          #  Manage Presets, Bibliothèque)
preset_builder/           # hexagonal preset builder (domain / ports / adapters / services), Qt-free
tests/                    # doctest unit tests
third_party/              # vendored single-header deps (miniaudio 0.11.21,
                          #  CLI11 v2.4.2, doctest v2.4.11, pugixml, picosha2, RtMidi)
```

### Data flow

```
file → libsndfile (f64) → SevenBandAnalyser
                                ↓
                       {RMS, L/R corr, crest}[7]
                                ↓
                  deriveAdvice(analysis, preset) → AdviceSet
                                ↓                       ↑
                       (optional user overrides from GUI/CLI)
                                ↓
   ParametricEQ → MultibandComp → Saturator → StereoWidth → MixbusComp → Limiter → Dither
                                ↓
                       libsndfile write → out.wav
                                ↓
                       miniaudio plays out.wav (preview)
```

### AdviceSet algorithm

Ported from MixAdvice. Identical formulas so MasterTweak's `--analyze-only` output agrees with MixAdvice's Markdown export for the same input + preset:

- **Per-band EQ:** `gain = clamp(preset.bandRmsDb[i] − measured.avgRms[i], ±12 dB)`; zero if `|gain| < 0.5 dB`; `Q` scaled to gain magnitude (0.7–2.0); Sub & Air = shelves, others = bell.
- **Per-band multiband comp:** `threshold = preset.bandRmsDb[i] − 3 dB`; `ratio = clamp(1 + excess × 0.25, 1.1, 8.0)`; attack/release from `bandTransientDb[i]` and band index.
- **Mixbus comp:** same shape against `overallRmsDb`.
- **Saturator drive:** function of `(measuredCrest − preset.bandTransientDb)` averaged across bands; clamp [0, 6 dB].
- **Per-band stereo width:** drive width up where `bandMinCorr[i]` has headroom; pull in when correlation falls below the floor.
- **Limiter target:** `targetLufs ≈ preset.overallRmsDb + crest_offset`; ceiling = −1.0 dBTP.

### Key design constraints

- **No JUCE.** **No Python runtime dependency.** Single binary per frontend.
- **Internal sample format:** `double` for the limiter and multiband sum (headroom-critical); `float` elsewhere is fine.
- **Two-pass limiter:** lookahead requires the render pipeline to buffer ahead of the writer; structure the pipeline as a streaming consumer chain rather than per-block.
- **Preset XML compatibility:** MasterTweak's loader must accept the MixAdvice XML format unchanged so reference-built XMLs from the preset library (or the legacy `~/.config/MixAdvice/Presets/`) work without conversion. v2 XMLs add optional enriched fields (integrated LUFS, true peak, PLR, LRA, per-band width), omitted when absent; v1 files remain valid.
- **No real-time DSP variant in v1.** Preview = render-then-play. The DSP code can be written for offline simplicity (variable block size, double precision, allocations OK in `prepare()`).
