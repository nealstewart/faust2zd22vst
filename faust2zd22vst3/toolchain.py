"""Toolchain discovery for Faust, CMake, Ninja, and native C++17 compilers."""

from __future__ import annotations

import os
import platform
import shutil
import subprocess
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional


REPO_ROOT = Path(__file__).resolve().parent.parent


@dataclass
class ToolchainInfo:
    faust: Path
    cmake: Path
    ninja: Optional[Path] = None
    cmake_generator: Optional[str] = None
    cmake_extra_args: List[str] = field(default_factory=list)
    env: Dict[str, str] = field(default_factory=dict)


def _pixi_bin_dirs() -> List[Path]:
    dirs: List[Path] = []
    pixi_env = REPO_ROOT / ".pixi" / "envs" / "default"
    if platform.system() == "Windows":
        for sub in (pixi_env / "Library" / "bin", pixi_env / "Scripts", pixi_env):
            if sub.is_dir():
                dirs.append(sub)
    else:
        b = pixi_env / "bin"
        if b.is_dir():
            dirs.append(b)
    return dirs


def _find_exe(name: str, extra_paths: Optional[List[Path]] = None) -> Optional[Path]:
    search_dirs = list(_pixi_bin_dirs()) + (extra_paths or [])
    exts = [".exe", ".cmd", ".bat", ""] if platform.system() == "Windows" else [""]
    for d in search_dirs:
        for ext in exts:
            cand = d / f"{name}{ext}"
            if cand.is_file():
                return cand
    found = shutil.which(name)
    return Path(found) if found else None


def find_faust(explicit: Optional[str] = None) -> Path:
    if explicit:
        p = Path(explicit)
        if p.is_file():
            return p.resolve()
        found = shutil.which(explicit)
        if found:
            return Path(found).resolve()
        raise FileNotFoundError(f"Faust executable not found: {explicit}")

    env_faust = os.environ.get("FAUST_BIN")
    if env_faust:
        p = Path(env_faust)
        if p.is_file():
            return p.resolve()

    extras: List[Path] = []
    if platform.system() == "Windows":
        extras.append(Path(r"C:\Program Files\Faust\bin"))
    elif platform.system() == "Darwin":
        extras.extend([Path("/opt/homebrew/bin"), Path("/usr/local/bin")])

    found = _find_exe("faust", extras)
    if not found:
        raise FileNotFoundError(
            "Faust compiler (`faust`) not found on PATH. Install Faust or pass --faust <path>."
        )
    return found.resolve()


def _detect_vs_installation() -> Optional[Path]:
    if platform.system() != "Windows":
        return None
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if not vswhere.is_file():
        return None
    try:
        out = subprocess.check_output(
            [
                str(vswhere),
                "-latest",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ],
            text=True,
            stderr=subprocess.DEVNULL,
        ).strip()
        if out and Path(out).is_dir():
            return Path(out)
    except Exception:
        pass
    return None


def _find_winsysroot() -> Optional[Path]:
    candidates: List[Path] = []
    if os.environ.get("FAUST2VST3_WINSYSROOT"):
        candidates.append(Path(os.environ["FAUST2VST3_WINSYSROOT"]))
    candidates.append(REPO_ROOT / ".xwin-cache" / "winsysroot")
    candidates.append(Path.home() / ".cache" / "faust2vst3" / "winsysroot")
    for c in candidates:
        if (c / "VC" / "Tools" / "MSVC").is_dir() and (c / "Windows Kits" / "10").is_dir():
            return c.resolve()
    return None


def detect_toolchain(faust_override: Optional[str] = None) -> ToolchainInfo:
    faust = find_faust(faust_override)

    cmake_extras = [Path(r"C:\Program Files\CMake\bin")] if platform.system() == "Windows" else []
    cmake = _find_exe("cmake", cmake_extras)
    if not cmake:
        raise FileNotFoundError(
            "CMake not found. Install CMake or run inside the pixi environment (`pixi run ...`)."
        )

    ninja = _find_exe("ninja")
    env = os.environ.copy()
    pixi_dirs = _pixi_bin_dirs()
    if pixi_dirs:
        env["PATH"] = os.pathsep.join([str(d) for d in pixi_dirs] + [env.get("PATH", "")])

    info = ToolchainInfo(faust=faust.resolve(), cmake=cmake.resolve(), ninja=ninja, env=env)

    if platform.system() == "Windows":
        vs_path = _detect_vs_installation()
        if vs_path is not None:
            # Visual Studio with MSVC C++ tools is installed; let CMake use VS generator or Ninja if cl is in PATH
            if shutil.which("cl", path=env.get("PATH")) and ninja:
                info.cmake_generator = "Ninja"
                info.cmake_extra_args.extend([
                    f"-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}",
                    "-DCMAKE_BUILD_TYPE=Release",
                ])
            else:
                info.cmake_extra_args.extend(["-A", "x64"])
            return info

        # No Visual Studio installed: use clang-cl + lld-link + llvm-rc + winsysroot (xwin)
        clang_cl = _find_exe("clang-cl")
        lld_link = _find_exe("lld-link")
        llvm_rc = _find_exe("llvm-rc")
        llvm_mt = _find_exe("llvm-mt")
        winsysroot = _find_winsysroot()

        if clang_cl and lld_link and winsysroot:
            if not ninja:
                raise FileNotFoundError("Ninja is required when building with clang-cl on Windows.")
            wsr = winsysroot.as_posix()
            # Resolve exact CRT & SDK include/lib paths inside winsysroot for llvm-rc & clang-cl
            msvc_vers = sorted((winsysroot / "VC" / "Tools" / "MSVC").iterdir())
            sdk_inc_vers = sorted((winsysroot / "Windows Kits" / "10" / "Include").iterdir())
            sdk_lib_vers = sorted((winsysroot / "Windows Kits" / "10" / "Lib").iterdir())
            if not msvc_vers or not sdk_inc_vers or not sdk_lib_vers:
                raise RuntimeError(f"Incomplete winsysroot layout at {winsysroot}")

            msvc_dir = msvc_vers[-1]
            sdk_inc = sdk_inc_vers[-1]
            sdk_lib = sdk_lib_vers[-1]

            inc_paths = [
                msvc_dir / "include",
                sdk_inc / "ucrt",
                sdk_inc / "shared",
                sdk_inc / "um",
                sdk_inc / "winrt",
                sdk_inc / "cppwinrt",
            ]
            lib_paths = [
                msvc_dir / "lib" / "x64",
                sdk_lib / "ucrt" / "x64",
                sdk_lib / "um" / "x64",
            ]
            env["INCLUDE"] = os.pathsep.join(str(p) for p in inc_paths if p.is_dir())
            env["LIB"] = os.pathsep.join(str(p) for p in lib_paths if p.is_dir())

            # clang-cl flags: /winsysroot + MSVC ABI (also set env vars for JUCE's juceaide sub-CMake)
            cl_flags = f'/winsysroot "{wsr}" -m64 /EHsc'
            link_flags = f'/winsysroot:"{wsr}" /MACHINE:X64'
            env["CFLAGS"] = cl_flags
            env["CXXFLAGS"] = cl_flags
            env["LDFLAGS"] = link_flags

            info.cmake_generator = "Ninja"
            info.cmake_extra_args.extend([
                f"-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}",
                "-DCMAKE_BUILD_TYPE=Release",
                "-DCMAKE_TRY_COMPILE_CONFIGURATION=Release",
                "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL",
                f"-DCMAKE_C_COMPILER={clang_cl.as_posix()}",
                f"-DCMAKE_CXX_COMPILER={clang_cl.as_posix()}",
                f"-DCMAKE_LINKER={lld_link.as_posix()}",
                f"-DCMAKE_C_FLAGS_INIT={cl_flags}",
                f"-DCMAKE_CXX_FLAGS_INIT={cl_flags}",
                f"-DCMAKE_EXE_LINKER_FLAGS_INIT={link_flags}",
                f"-DCMAKE_SHARED_LINKER_FLAGS_INIT={link_flags}",
                f"-DCMAKE_MODULE_LINKER_FLAGS_INIT={link_flags}",
            ])
            if llvm_rc:
                info.cmake_extra_args.append(f"-DCMAKE_RC_COMPILER={llvm_rc.as_posix()}")
            if llvm_mt:
                info.cmake_extra_args.append(f"-DCMAKE_MT={llvm_mt.as_posix()}")
            return info

        raise RuntimeError(
            "No MSVC Build Tools or clang-cl + winsysroot found on Windows.\n"
            "Install Visual Studio Build Tools (Desktop development with C++), or set up "
            "clang-cl + xwin winsysroot in `.xwin-cache/winsysroot`."
        )

    # macOS / Linux
    if ninja:
        info.cmake_generator = "Ninja"
        info.cmake_extra_args.extend([
            f"-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}",
            "-DCMAKE_BUILD_TYPE=Release",
        ])
    else:
        info.cmake_extra_args.append("-DCMAKE_BUILD_TYPE=Release")
    return info
