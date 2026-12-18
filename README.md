# HvervEffects

**HvervEffects** is a native multi-effect **VST3** plugin (macOS Universal `arm64` + `x86_64`, Windows x64) packaging the 60-effect [Hverv Zoom MS-70CDR+ Faust collection](https://github.com/nealstewart/faust2zd2) into a single flat-vector stompbox plugin.

This repository also contains the **`faust2zd22vst3`** CLI tool, which can take *any* directory of `faust2zd2`-formatted Faust effects (`<input_dir>/<name>/<name>.dsp`) and compile them into a standalone native multi-effect VST3 plugin.

## Download & Install HvervEffects

Grab the latest prebuilt `.vst3.zip` from [**GitHub Releases**](https://github.com/nealstewart/hverv_effects/releases):

- **Windows (x64):** Unzip `HvervEffects.vst3` into `C:\Program Files\Common Files\VST3\`.
- **macOS (Universal — Apple Silicon & Intel, macOS 11+):** Unzip `HvervEffects.vst3` into `~/Library/Audio/Plug-Ins/VST3/`. If Gatekeeper flags the downloaded bundle, run:
  ```bash
  xattr -cr ~/Library/Audio/Plug-Ins/VST3/HvervEffects.vst3
  ```

## Plugin Features

- **60 Effects Across 6 Pedal Categories:** `DYNAMICS`, `FILTER`, `MODULATION`, `SFX`, `DELAY`, and `REVERB` — automatically grouped using Zoom's `zd2_id` category table.
- **Search & Category Browser:** Click `FIND` or the effect counter (`01 / 60`) to filter live by name, badge, filename, category, or description.
- **DAW-to-Pedal Gain Staging (`IN` / `OUT` + `LINK` + `PEDAL`):** Defaults to `-12 dB` pre-DSP / `+12 dB` post-DSP so hot DAW tracks hit the Faust nonlinear effects at Zoom's `-18 dBFS` pedal bus sweet spot. Includes live `DSP IN` (`SWEET` / `DRIVE` / `HOT!`) and `OUT` (`CLIP!`) meters.
- **Polyphase Oversampling (`1x / 2x / 4x`):** Built-in `juce::dsp::Oversampling` with automatic PDC latency reporting to the DAW.
- **Flat-Vector Pedal UI:** Non-skeuomorphic cobalt-blue enclosure, charcoal controls/pills, mint-green LCD, horizontal radio rows for `[values:...]`, compact 5-column rotary knob grid with hover tooltips, and `LATCH` / `UNLATCH` + `ENGAGED` LED footswitch bar for `zd2_footswitch` effects.

## Using the `faust2zd22vst3` CLI

You can use the bundled `faust2zd22vst3` CLI to build HvervEffects locally or compile any other collection of `faust2zd2`-formatted Faust `.dsp` effects into a VST3:

```bash
# Build HvervEffects from a local checkout of faust2zd2 (using Pixi):
pixi run build

# Or build any <input_dir>/<name>/<name>.dsp collection into a custom VST3:
python -m faust2zd22vst3 <input_dir> <output_dir> --name "MyMultiFX" --manufacturer "MyBrand"
```

### How `faust2zd22vst3` Works
- **Discovery & Metadata:** Globs `<input_dir>/*/*.dsp` and parses `zd2_*` declarations (`zd2_display`, `zd2_filename`, `zd2_badge`, `zd2_dspload`, `zd2_id`, `zd2_footswitch`), standard `declare` fields (`name`, `description`, `credits`, `author`, `version`), and `hslider` tags (`[values:...]`, `[unit:...]`, `[tooltip:...]`, `[time_sync:...]`, `[lfo_sync:...]`, `[curve:stock_vol]`).
- **Include Shadowing:** Passes `include/pedal_config.lib` (`PD_BUF_SCALE = 8`) ahead of `<input_dir>` when invoking `faust` so oversampled desktop builds have 8x delay headroom without modifying hardware builds.
- **Persistent Caching:** Content-hashes `.dsp`, `.lib`, and `.h` files and caches JUCE 8 in `.build-cache/` so incremental rebuilds only recompile changed effects.

### CLI Options
- `--name NAME` — Plugin display & `.vst3` bundle name (default: `"HvervEffects"`).
- `--manufacturer NAME` — Plugin manufacturer name (default: `"Hverv"`).
- `--version X.Y.Z` — Semantic version (default: `"1.2.0"`).
- `--install` / `--install-dir DIR` — Copy the built `.vst3` bundle to the VST3 install folder.
- `--osx-arch ARCHS` — macOS architectures (e.g. `"arm64;x86_64"` for Universal builds).
- `--cache-dir DIR` — Persistent build & JUCE cache directory (default: `.build-cache/`).
- `-j, --jobs N` — Parallel compilation jobs.
- `--only SLUG [SLUG ...]` / `--exclude SLUG [SLUG ...]` — Filter effects.
- `--clean` — Wipe cached build objects for this plugin name before building.
