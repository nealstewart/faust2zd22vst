# faust2zd22vst

`faust2zd22vst` compiles a folder of `faust2zd2` Faust effects into one native VST3 plugin. It uses Faust, Python, CMake, and JUCE (C++17).

The [**HvervEffects**](https://github.com/nealstewart/hverv_effects) project uses this tool to build its 60-effect VST3 plugin.

---

## Features

- **Automatic discovery:** The CLI reads all `<input_dir>/<name>/<name>.dsp` files. It extracts `zd2_*` metadata, standard `declare` fields, and `hslider` tags (`[values:...]`, `[unit:...]`, `[tooltip:...]`, `[time_sync:...]`, `[lfo_sync:...]`, `[curve:stock_vol]`).
- **Include shadowing:** The CLI puts `include/pedal_config.lib` (`PD_BUF_SCALE = 8`) before `<input_dir>` in the Faust search path. This gives oversampled desktop builds 8x delay buffer space. It does not modify hardware builds.
- **Persistent cache:** The CLI hashes `.dsp`, `.lib`, and `.h` files and caches JUCE in `.build-cache/`. Unchanged effects do not recompile.
- **DAW parameters:** The plugin exposes `Effect`, `Bypass`, `Oversampling` (`1x`, `2x`, `4x`), `Input Gain`, `Output Gain`, `Gain Link`, and `Param 1` through `Param N`. The plugin reports oversampling latency to the host for PDC.
- **Flat-vector pedal UI:** The editor uses a fixed `580 x 572 px` layout with no gradients or textures. It includes a mint-green LCD, a search and category browser, a gain strip with live headroom and clip meters, horizontal radio rows, a 5-column knob grid, and a footswitch bar.

---

## Prerequisites

Install these tools before you run the CLI:
1. Python 3.11 or newer.
2. Faust (`faust` on `PATH`, or pass `--faust`).
3. CMake 3.22 or newer and a C++17 compiler (MSVC on Windows, Clang on macOS or Linux).
4. Optional: Pixi (`pixi install` installs Python, CMake, Ninja, and Clang).

---

## Usage

Run the CLI from the repository root:

```bash
python -m faust2zd22vst3 <input_dir> <output_dir> [options]
```

### Example

```bash
python -m faust2zd22vst3 ../hverv_effects/effects ./out \
  -I ../zoom-faust-fx/faust2zd2/lib \
  --name "HvervEffects" \
  --manufacturer "Hverv"
```

---

## CLI Options

| Flag | Description |
|---|---|
| `input_dir` | Folder that contains `<name>/<name>.dsp` subfolders and shared `.lib` files. |
| `output_dir` | Folder where the CLI writes the `.vst3` bundle. |
| `--name NAME` | Plugin display name and `.vst3` bundle name (default: `"Faust MultiFX"`). |
| `--manufacturer NAME` | Plugin manufacturer name (default: `"Faust2ZD2"`). |
| `--version X.Y.Z` | Plugin version number (default: `"1.0.0"`). |
| `-I DIR`, `--include-dir DIR` | Extra Faust library folder (repeatable). The CLI also reads `FAUST_LIB_PATH`. |
| `--install` | Copy the compiled `.vst3` bundle to the system or user VST3 folder. |
| `--install-dir DIR` | Copy the compiled `.vst3` bundle to a custom folder. |
| `--osx-arch ARCHS` | macOS architectures (for example, `"arm64;x86_64"` for a Universal binary). |
| `--osx-deployment-target VER` | Minimum macOS version (default: `"11.0"`). |
| `--cache-dir DIR` | Persistent cache folder for generated C++ files and JUCE (default: `.build-cache/`). |
| `--faust PATH` | Explicit path to the `faust` executable. |
| `-j N`, `--jobs N` | Number of parallel compile jobs (default: CPU count). |
| `--only SLUG [...]` | Build only the listed effect slugs. |
| `--exclude SLUG [...]` | Skip the listed effect slugs. |
| `--clean` | Delete cached build files for the selected plugin name before the build starts. |
