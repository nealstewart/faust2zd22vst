"""Faust -> C++ transpilation with persistent content-hash caching and EffectRegistry generation."""

from __future__ import annotations

import concurrent.futures
import hashlib
import json
import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Tuple

from .parser import EffectSpec, ParamSpec


@dataclass
class TranspileResult:
    effect: EffectSpec
    cpp_path: Path
    rebuilt: bool


def _hash_bytes(parts: List[bytes]) -> str:
    h = hashlib.sha256()
    for p in parts:
        h.update(p)
        h.update(b"\0")
    return h.hexdigest()


def _shared_lib_hash(search_dirs: List[Path]) -> str:
    parts: List[bytes] = []
    for base in search_dirs:
        if not base.is_dir():
            continue
        for lib in sorted(base.glob("*.lib")):
            parts.append(str(lib.name).encode("utf-8"))
            parts.append(lib.read_bytes())
    return _hash_bytes(parts)


def _cpp_escape(s: str) -> str:
    out: List[str] = ['"']
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            continue
        elif ch == "\t":
            out.append("\\t")
        elif ord(ch) < 32:
            out.append(" ")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def _write_if_changed(path: Path, content: str) -> bool:
    """Write file only if content changed so CMake/Ninja preserves build cache."""
    if path.is_file():
        try:
            if path.read_text(encoding="utf-8") == content:
                return False
        except OSError:
            pass
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8", newline="\n")
    return True


def _transpile_one(
    effect: EffectSpec,
    faust_exe: Path,
    input_dir: Path,
    extra_include_dirs: List[Path],
    vst_include_dir: Path,
    out_dir: Path,
    shared_hash: str,
    cached_hashes: Dict[str, str],
) -> Tuple[TranspileResult, str]:
    dsp_bytes = effect.dsp_path.read_bytes()
    # Include any sibling .lib or .h files inside the effect's own directory
    local_parts: List[bytes] = [
        b"faust2vst3-v3",
        shared_hash.encode("utf-8"),
        dsp_bytes,
    ]
    for extra in sorted(list(effect.dsp_path.parent.glob("*.lib")) + list(effect.dsp_path.parent.glob("*.h"))):
        local_parts.append(extra.name.encode("utf-8"))
        local_parts.append(extra.read_bytes())
    content_hash = _hash_bytes(local_parts)

    cpp_path = out_dir / f"fx_{effect.slug}.cpp"
    if cached_hashes.get(effect.slug) == content_hash and cpp_path.is_file():
        return TranspileResult(effect=effect, cpp_path=cpp_path, rebuilt=False), content_hash

    # IMPORTANT: Faust searches `-I` directories in LIFO order (last `-I` wins).
    # Order (lowest -> highest priority):
    #   extra_include_dirs (e.g. faust2zd2 pedal.lib) -> input_dir -> dsp_dir -> vst_include_dir (PD_BUF_SCALE = 8)
    inc_flags: List[str] = []
    for d in extra_include_dirs:
        if d.is_dir():
            inc_flags.extend(["-I", str(d)])
    inc_flags.extend([
        "-I",
        str(input_dir),
        "-I",
        str(effect.dsp_path.parent),
        "-I",
        str(vst_include_dir),
    ])
    cmd = [
        str(faust_exe),
        "-lang",
        "cpp",
        "-cn",
        effect.cpp_class,
        *inc_flags,
        str(effect.dsp_path),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    if proc.returncode != 0:
        err = (proc.stderr or proc.stdout or "unknown Faust error").strip()
        raise RuntimeError(f"Faust failed compiling {effect.dsp_path}:\n{err}")

    faust_cpp = proc.stdout

    # If the effect has a local helpers.h, ensure it is included inside the
    # effect's namespace (even when ffunction() specified an empty header name),
    # and provide a thread-local `pstate->extra` shim when required.
    helpers_h = effect.dsp_path.parent / "helpers.h"
    helpers_prelude = ""
    if helpers_h.is_file():
        h_text = helpers_h.read_text(encoding="utf-8", errors="replace")
        shim = ""
        if "pstate->extra" in h_text:
            shim = (
                "struct _f2v_pstate_t { sh_extra_state_t extra; };\n"
                "static thread_local _f2v_pstate_t _f2v_pstate_inst{};\n"
                "static inline _f2v_pstate_t* _f2v_get_pstate() {\n"
                "    static thread_local bool inited = false;\n"
                "    if (!inited) { sh_extra_state_init(&_f2v_pstate_inst.extra); inited = true; }\n"
                "    return &_f2v_pstate_inst;\n"
                "}\n"
                "#define pstate (_f2v_get_pstate())\n"
            )
        if '#include "helpers.h"' in faust_cpp:
            if shim:
                faust_cpp = faust_cpp.replace('#include "helpers.h"', '#include "helpers.h"\n' + shim, 1)
        else:
            helpers_prelude = '#include "helpers.h"\n' + shim + "\n"

    # Wrap generated Faust class inside a per-effect namespace so helper structs
    # (e.g. SIG0 tables, static functions, etc.) never collide across effects.
    ns = f"fx_ns_{effect.cpp_class}"
    wrapped = (
        f"// Auto-generated by faust2vst3 from {effect.dsp_path.name}\n"
        f'#include "FaustMinimal.h"\n'
        f'#include "EffectRegistry.h"\n'
        f"#include <memory>\n\n"
        f"#if defined(__clang__)\n"
        f"#pragma clang diagnostic push\n"
        f'#pragma clang diagnostic ignored "-Wunused-parameter"\n'
        f'#pragma clang diagnostic ignored "-Wunused-variable"\n'
        f'#pragma clang diagnostic ignored "-Wshadow"\n'
        f'#pragma clang diagnostic ignored "-Wsign-conversion"\n'
        f'#pragma clang diagnostic ignored "-Wfloat-conversion"\n'
        f"#elif defined(_MSC_VER)\n"
        f"#pragma warning(push)\n"
        f"#pragma warning(disable: 4100 4189 4244 4305 4458)\n"
        f"#endif\n\n"
        f"namespace {ns} {{\n"
        f"using ::dsp;\n"
        f"using ::UI;\n"
        f"using ::Meta;\n"
        f"using ::Soundfile;\n\n"
        f"{helpers_prelude}"
        f"{faust_cpp}\n\n"
        f"}} // namespace {ns}\n\n"
        f"#if defined(__clang__)\n"
        f"#pragma clang diagnostic pop\n"
        f"#elif defined(_MSC_VER)\n"
        f"#pragma warning(pop)\n"
        f"#endif\n\n"
        f"namespace faust2vst3 {{\n"
        f"std::unique_ptr<::dsp> create_{effect.cpp_class}() {{\n"
        f"    return std::make_unique<{ns}::{effect.cpp_class}>();\n"
        f"}}\n"
        f"}} // namespace faust2vst3\n"
    )

    _write_if_changed(cpp_path, wrapped)
    return TranspileResult(effect=effect, cpp_path=cpp_path, rebuilt=True), content_hash


def transpile_all_effects(
    effects: List[EffectSpec],
    faust_exe: Path,
    input_dir: Path,
    vst_include_dir: Path,
    gen_dir: Path,
    extra_include_dirs: List[Path] | None = None,
    jobs: int = 4,
) -> List[TranspileResult]:
    """Transpile all discovered `.dsp` files to C++ in parallel with hash caching."""
    gen_dir.mkdir(parents=True, exist_ok=True)
    hash_file = gen_dir / ".dsp_hashes.json"
    cached_hashes: Dict[str, str] = {}
    if hash_file.is_file():
        try:
            cached_hashes = json.loads(hash_file.read_text(encoding="utf-8"))
        except Exception:
            cached_hashes = {}

    extra_incs = list(extra_include_dirs or [])
    shared_hash = _shared_lib_hash([vst_include_dir, input_dir, *extra_incs])
    results: List[TranspileResult] = []
    new_hashes: Dict[str, str] = {}

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        future_map = {
            pool.submit(
                _transpile_one,
                eff,
                faust_exe,
                input_dir,
                extra_incs,
                vst_include_dir,
                gen_dir,
                shared_hash,
                cached_hashes,
            ): eff
            for eff in effects
        }
        for fut in concurrent.futures.as_completed(future_map):
            res, digest = fut.result()
            results.append(res)
            new_hashes[res.effect.slug] = digest

    # Preserve deterministic order matching `effects`
    order = {e.slug: i for i, e in enumerate(effects)}
    results.sort(key=lambda r: order[r.effect.slug])

    hash_file.write_text(json.dumps(new_hashes, indent=2, sort_keys=True), encoding="utf-8")
    return results


def _format_param_cpp(p: ParamSpec) -> str:
    vals_cpp = ", ".join(_cpp_escape(v) for v in p.values)
    ts_has = "true" if p.time_sync else "false"
    ts_min = p.time_sync.min_ms if p.time_sync else 0
    ts_max = p.time_sync.max_ms if p.time_sync else 0
    ts_notes = ", ".join(_cpp_escape(n) for n in (p.time_sync.notes if p.time_sync else []))

    ls_has = "true" if p.lfo_sync else "false"
    ls_min = p.lfo_sync.min_dhz if p.lfo_sync else 0
    ls_max = p.lfo_sync.max_dhz if p.lfo_sync else 0
    ls_step = p.lfo_sync.step_dhz if p.lfo_sync else 1
    ls_notes = ", ".join(_cpp_escape(n) for n in (p.lfo_sync.notes if p.lfo_sync else []))

    return (
        "        ParamMeta{\n"
        f"            {_cpp_escape(p.label)},\n"
        f"            {_cpp_escape(p.unit)},\n"
        f"            {_cpp_escape(p.tooltip)},\n"
        f"            {p.init!r}f, {p.min_val!r}f, {p.max_val!r}f, {p.step!r}f,\n"
        f"            {'true' if p.is_stock_vol else 'false'},\n"
        f"            {{{vals_cpp}}},\n"
        f"            TimeSyncMeta{{{ts_has}, {ts_min}, {ts_max}, {{{ts_notes}}}}},\n"
        f"            LfoSyncMeta{{{ls_has}, {ls_min}, {ls_max}, {ls_step}, {{{ls_notes}}}}}\n"
        "        }"
    )


def generate_registry_and_cmake(
    effects: List[EffectSpec],
    transpile_results: List[TranspileResult],
    gen_dir: Path,
    plugin_name: str,
) -> int:
    """Write `EffectRegistryGen.cpp` and `EffectsSources.cmake`. Returns max param slot count."""
    max_params = max(8, max((len(e.params) for e in effects), default=8))

    decls = "\n".join(
        f"std::unique_ptr<::dsp> create_{e.cpp_class}();" for e in effects
    )

    entries: List[str] = []
    for e in effects:
        params_cpp = ",\n".join(_format_param_cpp(p) for p in e.params)
        entries.append(
            "    EffectDescriptor{\n"
            f"        {_cpp_escape(e.slug)},\n"
            f"        {_cpp_escape(e.name)},\n"
            f"        {_cpp_escape(e.zd2_display)},\n"
            f"        {_cpp_escape(e.zd2_filename)},\n"
            f"        {_cpp_escape(e.zd2_badge)},\n"
            f"        {_cpp_escape(e.zd2_dspload)},\n"
            f"        {_cpp_escape(e.zd2_id)},\n"
            f"        {e.category_id},\n"
            f"        {_cpp_escape(e.category)},\n"
            f"        {'true' if e.zd2_footswitch else 'false'},\n"
            f"        {'true' if e.footswitch_default_unlatch else 'false'},\n"
            f"        {_cpp_escape(e.description)},\n"
            f"        {_cpp_escape(e.credits)},\n"
            f"        {_cpp_escape(e.author)},\n"
            f"        {_cpp_escape(e.version)},\n"
            f"        &create_{e.cpp_class},\n"
            f"        {{\n{params_cpp}\n        }}\n"
            "    }"
        )

    registry_cpp = (
        "// Auto-generated by faust2vst3 — do not edit manually.\n"
        '#include "EffectRegistry.h"\n\n'
        "namespace faust2vst3 {\n\n"
        f"{decls}\n\n"
        f"int getMaxParamSlots() {{ return {max_params}; }}\n\n"
        f"const char* getPluginDisplayName() {{ return {_cpp_escape(plugin_name)}; }}\n\n"
        "const std::vector<EffectDescriptor>& getEffectRegistry() {\n"
        "    static const std::vector<EffectDescriptor> registry = {\n"
        + ",\n".join(entries)
        + "\n    };\n"
        "    return registry;\n"
        "}\n\n"
        "} // namespace faust2vst3\n"
    )
    _write_if_changed(gen_dir / "EffectRegistryGen.cpp", registry_cpp)

    # CMake source list
    src_lines = [
        "# Auto-generated by faust2vst3",
        f"set(FAUST2VST3_MAX_PARAMS {max_params})",
        "set(FAUST2VST3_GENERATED_SOURCES",
        f'    "{(gen_dir / "EffectRegistryGen.cpp").as_posix()}"',
    ]
    for r in transpile_results:
        src_lines.append(f'    "{r.cpp_path.as_posix()}"')
    src_lines.append(")")
    for r in transpile_results:
        if any(r.effect.dsp_path.parent.glob("*.h")):
            src_lines.append(
                f'set_source_files_properties("{r.cpp_path.as_posix()}" '
                f'PROPERTIES INCLUDE_DIRECTORIES "{r.effect.dsp_path.parent.as_posix()}")'
            )
    _write_if_changed(gen_dir / "EffectsSources.cmake", "\n".join(src_lines) + "\n")

    return max_params
