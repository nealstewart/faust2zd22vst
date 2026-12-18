# faust2zd22vst

Standalone CLI tool (`faust2zd22vst3`) that compiles a directory of `faust2zd2`-formatted Faust `.dsp` effects (`<input_dir>/<name>/<name>.dsp`) into a single native multi-effect **VST3** plugin using **Faust**, **Python**, **CMake**, and **JUCE (C++17)**.

Used to build [**HvervEffects**](https://github.com/nealstewart/hverv_effects) from [nealstewart/faust2zd2](https://github.com/nealstewart/faust2zd2).

## Features

- **Automatic Discovery & Metadata Extraction:** Globs `<input_dir>/*/*.dsp` and extracts `zd2_*` properties (`zd2_display`, `zd2_filename`, `zd2_badge`, `zd2_dspload`, `zd2_id`, `zd2_footswitch`), standard `declare` fields (`name`, `description`, `credits`, `author`, `version`), and `hslider` tags (`[values:...]`, `[unit:...]`, `[tooltip:...]`, `[time_sync:...]`, `[lfo_sync:...]`, `[curve:stock_vol]`, ranges, defaults).
- **Include Shadowing:** Bundles `include/pedal_config.lib` (`PD_BUF_SCALE = 8`) ahead of `<input_dir>` when invoking `faust` so oversampled desktop builds have 8x delay headroom without modifying hardware builds.
- **Persistent Build Cache:** Content-hashes `.dsp`, `.lib`, and `.h` files and caches JUCE 8 in `.build-cache/` so unchanged effects aren't recompiled on subsequent runs.
- **DAW Integration:** Exposes host-automatable `Effect`, `Bypass`, `Oversampling` (`1x / 2x / 4x` with PDC latency reporting), `Input Gain`, `Output Gain`, `Gain Link`, and `Param 1..N`.
- **Flat-Vector Pedal UI:** Compact `580 × 572 px` non-skeuomorphic pedal UI (blue enclosure, charcoal controls/pills, mint-green LCD), live search & Zoom pedal category browser, linked `IN` / `OUT` `-12/+12 dB` DAW-to-pedal gain staging with live `-18 dBFS` headroom & clip meters, horizontal radio rows for `[values:...]`, 5-column rotary knob grid with tooltips, and `LATCH` / `UNLATCH` + `ENGAGED` LED footswitch bar for `zd2_footswitch` effects.

## Usage

```bash
python -m faust2zd22vst3 <input_dir> <output_dir> [options]
```

Example:
```bash
python -m faust2zd22vst3 ../zoom-faust-fx/effects ./out --name "HvervEffects" --manufacturer "Hverv"
```

### Options
- `--name NAME` — Plugin display & `.vst3` bundle name (default: `"Faust MultiFX"`).
- `--manufacturer NAME` — Plugin manufacturer name (default: `"Faust2ZD2"`).
- `--version X.Y.Z` — Semantic version (default: `"1.0.0"`).
- `--install` / `--install-dir DIR` — Copy the built `.vst3` bundle to the system/user VST3 folder.
- `--osx-arch ARCHS` — macOS architectures (e.g. `"arm64;x86_64"` for Universal Apple Silicon + Intel builds).
- `--osx-deployment-target VER` — macOS minimum deployment target (default: `"11.0"`).
- `--cache-dir DIR` — Persistent build & JUCE cache directory (default: `.build-cache/`).
- `--faust PATH` — Explicit path to the `faust` executable.
- `-j, --jobs N` — Parallel compilation jobs (default: CPU count).
- `--only SLUG [SLUG ...]` / `--exclude SLUG [SLUG ...]` — Filter discovered effects.
- `--clean` — Wipe cached build objects for this plugin name before building.
