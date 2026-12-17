# faust2vst3

Standalone CLI tool that compiles a directory of `faust2zd2`-formatted Faust `.dsp` effects (`<input_dir>/<name>/<name>.dsp`) into a single native multi-effect **VST3** plugin using **Faust**, **Python**, **CMake**, and **JUCE (C++17)**.

## Features

- **Automatic Discovery & Metadata Extraction**: Globs `<input_dir>/*/*.dsp` and extracts `zd2_*` properties (`zd2_display`, `zd2_filename`, `zd2_badge`, `zd2_dspload`, `zd2_footswitch`), standard `declare` fields (`name`, `description`, `credits`, `author`, `version`), and `hslider` tags (`[values:...]`, `[unit:...]`, `[tooltip:...]`, `[time_sync:...]`, `[lfo_sync:...]`, `[curve:stock_vol]`, ranges, and defaults).
- **Include Shadowing**: Bundles `include/pedal_config.lib` (`PD_BUF_SCALE = 8`) ahead of `<input_dir>` when invoking `faust` so oversampled desktop builds never overflow delay buffers while leaving hardware builds untouched.
- **Persistent Build Cache**: Hashes each `.dsp` + shared `.lib` files so unchanged effects and JUCE aren't recompiled on subsequent runs.
- **Host Integration**: Exposes host-automatable `Effect`, `Bypass`, `Oversampling` (`1x / 2x / 4x`), and `Param 1..N` parameters, with polyphase IIR oversampling and PDC latency reporting.
- **Flat-Vector Pedal UI**: Non-skeuomorphic cobalt-blue enclosure, charcoal controls/pills, mint-green LCD, horizontal radio rows for `[values:...]`, 2-column flat rotary knob grid with tooltips and value/unit pills, and `LATCH` / `UNLATCH` + `ENGAGED` footswitch bar for `zd2_footswitch` effects.

## Usage

```bash
# Using the bundled Pixi environment (CMake + Ninja + Clang + Python):
pixi run python -m faust2vst3 ../zoom-faust-fx/effects ./out --name "Zoom Faust FX"

# Or with any Python 3.11+ environment (if CMake + C++17 compiler are installed):
python -m faust2vst3 <input_dir> <output_dir> [options]
```

### Options

- `--name NAME` — Plugin display & `.vst3` bundle name (default: `"Faust MultiFX"`).
- `--manufacturer NAME` — Manufacturer name (default: `"Faust2VST3"`).
- `--version X.Y.Z` — Semantic plugin version (default: `"1.0.0"`).
- `--install` — Copy the compiled `.vst3` bundle into the system/user VST3 directory.
- `--install-dir DIR` — Copy the compiled `.vst3` bundle into a custom directory.
- `--cache-dir DIR` — Persistent build & JUCE cache directory (default: `.build-cache/`).
- `-j, --jobs N` — Parallel compilation jobs (default: CPU count).
- `--only SLUG [SLUG ...]` — Build only specific effect slugs.
- `--clean` — Wipe cached build objects for this plugin name before building.
