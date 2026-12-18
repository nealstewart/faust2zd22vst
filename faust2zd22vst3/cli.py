"""CLI entry point for faust2vst3."""

from __future__ import annotations

import argparse
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import List, Optional

from .codegen import generate_registry_and_cmake, transpile_all_effects
from .parser import discover_effects
from .toolchain import REPO_ROOT, detect_toolchain


def _slugify(name: str) -> str:
    s = re.sub(r"[^A-Za-z0-9]+", "-", name).strip("-").lower()
    return s or "faust-multifx"


def _plugin_code_from_name(name: str) -> str:
    """Derive a deterministic 4-char VST3 plugin code (first char uppercase)."""
    digest = hashlib.sha256(name.encode("utf-8")).hexdigest()
    chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    c0 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"[int(digest[0:2], 16) % 26]
    c1 = chars[int(digest[2:4], 16) % len(chars)]
    c2 = chars[int(digest[4:6], 16) % len(chars)]
    c3 = chars[int(digest[6:8], 16) % len(chars)]
    return f"{c0}{c1}{c2}{c3}"


def _dir_is_writable(path: Path) -> bool:
    if not path.is_dir():
        return False
    probe = path / ".faust2vst3_write_test"
    try:
        probe.write_bytes(b"")
        probe.unlink(missing_ok=True)
        return True
    except OSError:
        return False


def _default_system_vst3_dir() -> Path:
    sys_name = platform.system()
    if sys_name == "Windows":
        sys_dir = Path(r"C:\Program Files\Common Files\VST3")
        if _dir_is_writable(sys_dir):
            return sys_dir
        local_app = os.environ.get("LOCALAPPDATA")
        if local_app:
            return Path(local_app) / "Programs" / "Common" / "VST3"
        return sys_dir
    if sys_name == "Darwin":
        return Path.home() / "Library" / "Audio" / "Plug-Ins" / "VST3"
    return Path.home() / ".vst3"


def _copy_vst3_bundle(src_bundle: Path, dest_dir: Path) -> Path:
    dest_dir.mkdir(parents=True, exist_ok=True)
    dst = dest_dir / src_bundle.name
    if dst.exists():
        if dst.is_dir():
            shutil.rmtree(dst)
        else:
            dst.unlink()
    if src_bundle.is_dir():
        shutil.copytree(src_bundle, dst)
    else:
        shutil.copy2(src_bundle, dst)
    return dst


def _find_built_vst3(build_dir: Path, product_name: str) -> Path:
    # Search JUCE's standard VST3 output path under build_dir.
    # On Windows/macOS/Linux, modern VST3 plugins are `.vst3` bundle directories
    # containing `Contents/.../<name>.vst3` — always prefer the outer bundle dir.
    candidates = sorted(
        build_dir.glob("**/*.vst3"),
        key=lambda p: (p.is_dir() and (p / "Contents").is_dir(), p.stat().st_mtime),
        reverse=True,
    )
    target_lower = f"{product_name}.vst3".lower()
    for c in candidates:
        if c.is_dir() and (c / "Contents").is_dir() and c.name.lower() == target_lower:
            return c
    for c in candidates:
        if c.is_dir() and (c / "Contents").is_dir() and "artefacts" in str(c).lower():
            return c
    for c in candidates:
        if "artefacts" in str(c).lower():
            return c
    if candidates:
        return candidates[0]
    raise FileNotFoundError(f"Could not locate compiled .vst3 bundle under {build_dir}")


def build_arg_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="faust2zd22vst3",
        description=(
            "Compile a directory of faust2zd2-formatted Faust effects "
            "(<input_dir>/<name>/<name>.dsp) into a single native multi-effect VST3 plugin."
        ),
    )
    p.add_argument(
        "input_dir",
        type=Path,
        help="Directory containing <name>/<name>.dsp subdirectories and shared .lib files.",
    )
    p.add_argument(
        "output_dir",
        type=Path,
        help="Directory where the compiled .vst3 bundle will be written.",
    )
    p.add_argument(
        "--name",
        default="Faust MultiFX",
        help='Plugin display & bundle name (default: "Faust MultiFX").',
    )
    p.add_argument(
        "--manufacturer",
        default="Faust2ZD2",
        help='Plugin manufacturer name (default: "Faust2ZD2").',
    )
    p.add_argument(
        "--version",
        default="1.0.0",
        help='Plugin semantic version (default: "1.0.0").',
    )
    p.add_argument(
        "--plugin-code",
        default=None,
        help="Optional 4-character VST3 plugin code (auto-derived from --name if omitted).",
    )
    p.add_argument(
        "--install",
        action="store_true",
        help="Also copy the compiled .vst3 bundle into the system/user VST3 directory.",
    )
    p.add_argument(
        "--install-dir",
        type=Path,
        default=None,
        help="Custom VST3 install directory (implies --install).",
    )
    p.add_argument(
        "--cache-dir",
        type=Path,
        default=None,
        help="Persistent build cache directory (default: <repo>/.build-cache).",
    )
    p.add_argument(
        "-I",
        "--include-dir",
        action="append",
        type=Path,
        default=[],
        help="Additional Faust library search directory (repeatable, e.g. path to faust2zd2 pedal.lib). Also honors FAUST_LIB_PATH.",
    )
    p.add_argument(
        "--faust",
        default=None,
        help="Explicit path to the `faust` compiler executable.",
    )
    p.add_argument(
        "-j",
        "--jobs",
        type=int,
        default=os.cpu_count() or 4,
        help="Number of parallel compilation jobs (default: CPU count).",
    )
    p.add_argument(
        "--only",
        nargs="+",
        default=None,
        help="Optional list of effect slugs to include (for quick testing).",
    )
    p.add_argument(
        "--exclude",
        nargs="+",
        default=None,
        help="Optional list of effect slugs to exclude.",
    )
    p.add_argument(
        "--clean",
        action="store_true",
        help="Wipe cached generated DSPs and build objects for this plugin before building.",
    )
    p.add_argument(
        "--osx-arch",
        default=None,
        help='macOS CMake architectures (e.g. "arm64;x86_64" for Universal binary).',
    )
    p.add_argument(
        "--osx-deployment-target",
        default="11.0",
        help='macOS minimum deployment target (default: "11.0").',
    )
    return p


def main(argv: Optional[List[str]] = None) -> int:
    t0 = time.monotonic()
    args = build_arg_parser().parse_args(argv)

    input_dir = args.input_dir.resolve()
    output_dir = args.output_dir.resolve()
    plugin_name: str = args.name.strip()
    plugin_slug = _slugify(plugin_name)
    plugin_code = args.plugin_code or _plugin_code_from_name(plugin_name)

    cache_root = (args.cache_dir or (REPO_ROOT / ".build-cache")).resolve()
    juce_cache_dir = cache_root / "juce-src"
    build_root = cache_root / plugin_slug
    gen_dir = build_root / "gen"
    cmake_build_dir = build_root / "build"

    if args.clean and build_root.is_dir():
        print(f"[faust2zd22vst3] Cleaning build cache: {build_root}", flush=True)
        shutil.rmtree(build_root)

    # 1. Discover effects
    print(f"[faust2zd22vst3] Scanning {input_dir} for <name>/<name>.dsp effects...", flush=True)
    effects = discover_effects(input_dir)
    if args.only:
        want = {s.lower() for s in args.only}
        effects = [e for e in effects if e.slug.lower() in want]
    if args.exclude:
        skip = {s.lower() for s in args.exclude}
        effects = [e for e in effects if e.slug.lower() not in skip]

    if not effects:
        print("[faust2zd22vst3] ERROR: No matching <name>/<name>.dsp files found.", file=sys.stderr)
        return 1

    print(
        f"[faust2zd22vst3] Discovered {len(effects)} effect(s) "
        f"(max params: {max(len(e.params) for e in effects)}).",
        flush=True,
    )

    # 2. Detect toolchain
    tc = detect_toolchain(args.faust)
    print(f"[faust2zd22vst3] Faust: {tc.faust}", flush=True)
    print(f"[faust2zd22vst3] CMake: {tc.cmake} (generator: {tc.cmake_generator or 'default'})", flush=True)

    # 3. Transpile Faust DSPs -> C++ with include shadowing and caching
    vst_include_dir = REPO_ROOT / "include"
    extra_include_dirs: List[Path] = []
    env_lib_path = os.environ.get("FAUST_LIB_PATH", "")
    for entry in env_lib_path.split(os.pathsep):
        if entry.strip():
            p = Path(entry.strip()).resolve()
            if p.is_dir() and p not in extra_include_dirs:
                extra_include_dirs.append(p)
    for d in args.include_dir:
        p = d.resolve()
        if not p.is_dir():
            raise FileNotFoundError(f"Include directory does not exist: {p}")
        if p not in extra_include_dirs:
            extra_include_dirs.append(p)

    t_faust = time.monotonic()
    transpile_results = transpile_all_effects(
        effects=effects,
        faust_exe=tc.faust,
        input_dir=input_dir,
        vst_include_dir=vst_include_dir,
        gen_dir=gen_dir,
        extra_include_dirs=extra_include_dirs,
        jobs=args.jobs,
    )
    rebuilt_count = sum(1 for r in transpile_results if r.rebuilt)
    cached_count = len(transpile_results) - rebuilt_count
    print(
        f"[faust2zd22vst3] Faust transpilation complete in {time.monotonic() - t_faust:.1f}s "
        f"({rebuilt_count} compiled, {cached_count} cached).",
        flush=True,
    )

    # 4. Generate EffectRegistryGen.cpp & EffectsSources.cmake
    max_params = generate_registry_and_cmake(
        effects=effects,
        transpile_results=transpile_results,
        gen_dir=gen_dir,
        plugin_name=plugin_name,
    )
    print(
        f"[faust2zd22vst3] Generated EffectRegistry for {len(effects)} effects "
        f"({max_params} host-automatable Param slots).",
        flush=True,
    )

    # 5. Configure CMake (with shared JUCE cache so JUCE is fetched once)
    template_dir = REPO_ROOT / "template"
    cmake_build_dir.mkdir(parents=True, exist_ok=True)
    juce_cache_dir.mkdir(parents=True, exist_ok=True)

    cfg_cmd = [
        str(tc.cmake),
        "-S",
        str(template_dir),
        "-B",
        str(cmake_build_dir),
    ]
    if tc.cmake_generator:
        cfg_cmd.extend(["-G", tc.cmake_generator])
    cfg_cmd.extend(tc.cmake_extra_args)
    cfg_cmd.extend([
        f"-DFAUST2VST3_GEN_DIR={gen_dir.as_posix()}",
        f"-DFAUST2VST3_PLUGIN_NAME={plugin_name}",
        f"-DFAUST2VST3_MANUFACTURER={args.manufacturer}",
        f"-DFAUST2VST3_PLUGIN_VERSION={args.version}",
        f"-DFAUST2VST3_PLUGIN_CODE={plugin_code}",
        f"-DFETCHCONTENT_BASE_DIR={juce_cache_dir.as_posix()}",
    ])

    if platform.system() == "Darwin":
        if args.osx_arch:
            cfg_cmd.append(f"-DCMAKE_OSX_ARCHITECTURES={args.osx_arch}")
        if args.osx_deployment_target:
            cfg_cmd.append(f"-DCMAKE_OSX_DEPLOYMENT_TARGET={args.osx_deployment_target}")

    print("[faust2zd22vst3] Configuring CMake + JUCE...", flush=True)
    subprocess.run(cfg_cmd, env=tc.env, check=True)

    # 6. Build VST3 target in parallel
    build_cmd = [
        str(tc.cmake),
        "--build",
        str(cmake_build_dir),
        "--config",
        "Release",
        "--target",
        "FaustMultiFX_VST3",
        "--parallel",
        str(max(1, args.jobs)),
    ]
    print(f"[faust2zd22vst3] Compiling native VST3 ({args.jobs} parallel jobs)...", flush=True)
    t_build = time.monotonic()
    subprocess.run(build_cmd, env=tc.env, check=True)
    print(f"[faust2zd22vst3] Native build finished in {time.monotonic() - t_build:.1f}s.", flush=True)

    # 7. Copy .vst3 bundle to output_dir (and optionally install)
    built_vst3 = _find_built_vst3(cmake_build_dir, plugin_name)
    out_vst3 = _copy_vst3_bundle(built_vst3, output_dir)
    print(f"[faust2zd22vst3] Wrote VST3 bundle: {out_vst3}", flush=True)

    if args.install or args.install_dir:
        install_dir = (args.install_dir or _default_system_vst3_dir()).resolve()
        installed = _copy_vst3_bundle(built_vst3, install_dir)
        print(f"[faust2zd22vst3] Installed VST3 bundle: {installed}", flush=True)

    print(f"[faust2zd22vst3] Done in {time.monotonic() - t0:.1f}s.", flush=True)
    return 0
