"""Parse faust2zd2-formatted Faust `.dsp` files for metadata and UI parameters."""

from __future__ import annotations

import ast
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional


DEFAULT_LFO_SYNC_NOTES: List[str] = [
    "1/32", "1/16", "1/8T", "1/16.", "1/8",
    "1/4T", "1/8.", "1/4", "1/4.", "1/2",
]

# Official Zoom MS-70CDR+ / MS-50G+ top-byte category IDs from `zd2_id`
ZOOM_CATEGORY_MAP: Dict[int, str] = {
    1: "DYNAMICS",
    2: "FILTER",
    3: "DRIVE",
    4: "PREAMP",
    5: "CAB",
    6: "MODULATION",
    7: "SFX",
    8: "DELAY",
    9: "REVERB",
}


def _category_from_zd2_id(zd2_id: str, explicit_cat: str = "") -> tuple[int, str]:
    if explicit_cat:
        cat_upper = explicit_cat.strip().upper()
        for cid, cname in ZOOM_CATEGORY_MAP.items():
            if cname == cat_upper:
                return cid, cname
        return 99, cat_upper
    hex_str = zd2_id.strip().lower().removeprefix("0x")
    if len(hex_str) >= 2:
        try:
            top = int(hex_str[:2], 16)
            if top in ZOOM_CATEGORY_MAP:
                return top, ZOOM_CATEGORY_MAP[top]
        except ValueError:
            pass
    return 99, "OTHER"


@dataclass
class TimeSyncSpec:
    min_ms: int
    max_ms: int
    notes: List[str]


@dataclass
class LfoSyncSpec:
    min_dhz: int
    max_dhz: int
    step_dhz: int
    notes: List[str]


@dataclass
class ParamSpec:
    label: str
    init: float
    min_val: float
    max_val: float
    step: float
    unit: str = ""
    tooltip: str = ""
    values: List[str] = field(default_factory=list)
    curve: str = ""
    scale: str = "linear"
    order: int = 999
    source_index: int = 0
    time_sync: Optional[TimeSyncSpec] = None
    lfo_sync: Optional[LfoSyncSpec] = None

    @property
    def is_stock_vol(self) -> bool:
        if self.curve == "stock_vol":
            return True
        if self.curve == "linear":
            return False
        return (
            self.label.strip().lower() in ("level", "vol", "volume", "out", "output")
            and self.min_val == 0.0
            and self.max_val == 100.0
            and self.init == 80.0
        )


@dataclass
class EffectSpec:
    slug: str
    dsp_path: Path
    cpp_class: str
    name: str
    zd2_display: str
    zd2_filename: str
    zd2_badge: str
    zd2_dspload: str
    zd2_id: str = ""
    category_id: int = 99
    category: str = "OTHER"
    zd2_footswitch: bool = False
    footswitch_default_unlatch: bool = False
    description: str = ""
    credits: str = ""
    author: str = ""
    version: str = "1.00"
    params: List[ParamSpec] = field(default_factory=list)


_COMMENT_OR_STRING_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|/\*.*?\*/|//[^\n]*',
    flags=re.DOTALL,
)


def strip_comments(code: str) -> str:
    """Remove // and /* ... */ comments while preserving string literals."""

    def _repl(m: re.Match[str]) -> str:
        text = m.group(0)
        if text.startswith('"'):
            return text
        return ""

    return _COMMENT_OR_STRING_RE.sub(_repl, code)


def _safe_eval_float(expr: str) -> float:
    """Safely evaluate a numeric Faust literal expression."""
    node = ast.parse(expr.strip(), mode="eval").body

    def _eval(n: ast.AST) -> float:
        if isinstance(n, ast.Constant) and isinstance(n.value, (int, float)):
            return float(n.value)
        if isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.USub):
            return -_eval(n.operand)
        if isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.UAdd):
            return +_eval(n.operand)
        if isinstance(n, ast.BinOp):
            left = _eval(n.left)
            right = _eval(n.right)
            if isinstance(n.op, ast.Add):
                return left + right
            if isinstance(n.op, ast.Sub):
                return left - right
            if isinstance(n.op, ast.Mult):
                return left * right
            if isinstance(n.op, ast.Div):
                return left / right
        raise ValueError(f"Unsupported numeric expression in Faust UI control: {expr!r}")

    return _eval(node)


def _sanitize_cpp_ident(slug: str) -> str:
    ident = re.sub(r"[^A-Za-z0-9_]", "_", slug)
    if not ident or ident[0].isdigit():
        ident = "fx_" + ident
    return ident


_DECLARE_RE = re.compile(r'\bdeclare\s+([A-Za-z0-9_]+)\s+"((?:\\.|[^"\\])*)"\s*;')
_UI_RE = re.compile(
    r'\b(?:(?P<sl>hslider|vslider|nentry)\s*\(\s*"(?P<slabel>(?:\\.|[^"\\])*)"\s*,'
    r'\s*(?P<init>[^,]+)\s*,\s*(?P<min>[^,]+)\s*,\s*(?P<max>[^,]+)\s*,\s*(?P<step>[^)]+)\)'
    r'|(?P<cb>checkbox|button)\s*\(\s*"(?P<clabel>(?:\\.|[^"\\])*)"\s*\))'
)


def parse_dsp_file(dsp_path: Path, slug: Optional[str] = None) -> EffectSpec:
    """Parse a faust2zd2-formatted `.dsp` file into an `EffectSpec`."""
    dsp_path = dsp_path.resolve()
    eff_slug = slug or dsp_path.stem
    raw_text = dsp_path.read_text(encoding="utf-8", errors="replace")
    clean = strip_comments(raw_text)

    decl: Dict[str, str] = {}
    for m in _DECLARE_RE.finditer(clean):
        key = m.group(1).lower()
        val = m.group(2).replace('\\"', '"')
        decl[key] = val

    name = decl.get("name") or decl.get("zd2_name") or eff_slug
    zd2_display = decl.get("zd2_display") or name.upper()[:10]
    zd2_filename = decl.get("zd2_filename") or re.sub(r"[^A-Za-z0-9]", "", eff_slug).upper()[:8]
    zd2_badge = decl.get("zd2_badge") or re.sub(r"[^A-Za-z0-9]", "", zd2_display).upper()[:2] or "FX"
    zd2_dspload = decl.get("zd2_dspload", "")
    zd2_id = decl.get("zd2_id", "").strip().lower().removeprefix("0x")
    explicit_cat = decl.get("zd2_category") or decl.get("category") or ""
    category_id, category = _category_from_zd2_id(zd2_id, explicit_cat)
    description = decl.get("description") or decl.get("zd2_description") or ""
    credits = decl.get("credits") or decl.get("zd2_credits") or ""
    author = decl.get("author") or decl.get("zd2_author") or ""
    version = decl.get("version") or decl.get("zd2_version") or "1.00"

    fsw_raw = decl.get("zd2_footswitch", "").strip().lower()
    zd2_footswitch = fsw_raw not in ("", "false", "0", "no", "off")
    footswitch_default_unlatch = fsw_raw == "unlatch"

    params: List[ParamSpec] = []
    seen_labels: set[str] = set()

    for idx, m in enumerate(_UI_RE.finditer(clean)):
        if m.group("sl"):
            raw_label = m.group("slabel").replace('\\"', '"')
            init_v = _safe_eval_float(m.group("init"))
            min_v = _safe_eval_float(m.group("min"))
            max_v = _safe_eval_float(m.group("max"))
            step_v = _safe_eval_float(m.group("step"))
            values: List[str] = []
        else:
            raw_label = m.group("clabel").replace('\\"', '"')
            init_v, min_v, max_v, step_v = 0.0, 0.0, 1.0, 1.0
            values = ["OFF", "ON"] if m.group("cb") == "checkbox" else ["OFF", "TRIG"]

        order = 1000 + idx
        unit = ""
        tooltip = ""
        curve = ""
        scale = "linear"
        time_sync: Optional[TimeSyncSpec] = None
        lfo_sync: Optional[LfoSyncSpec] = None

        for tag_m in re.finditer(r"\[([^\]]+)\]", raw_label):
            t = tag_m.group(1).strip()
            if t.isdigit():
                order = int(t)
            elif ":" in t:
                tk, tv = [x.strip() for x in t.split(":", 1)]
                tkl = tk.lower()
                if tkl == "values":
                    values = [x.strip() for x in tv.split("|") if x.strip()]
                elif tkl == "unit":
                    unit = tv
                elif tkl in ("tooltip", "explanation", "desc"):
                    tooltip = tv
                elif tkl == "curve":
                    curve = tv.lower()
                elif tkl == "scale":
                    scale = tv.lower()
                elif tkl == "time_sync":
                    rng_part = tv
                    include_32 = False
                    include_whole = False
                    if ":" in tv:
                        rng_part, extra = tv.split(":", 1)
                        include_32 = "1/32" in extra
                        include_whole = "1/1" in extra
                    parts = rng_part.split("..")
                    if len(parts) == 2:
                        notes = (
                            ["1/32", "1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4."]
                            if include_32
                            else ["1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4."]
                        )
                        if include_whole:
                            notes = notes + ["1/2", "1/2.", "1/1"]
                        time_sync = TimeSyncSpec(
                            min_ms=int(float(parts[0])),
                            max_ms=int(float(parts[1])),
                            notes=notes,
                        )
                elif tkl == "lfo_sync" or (tkl == "zoom" and tv.lower() == "lfo_sync"):
                    if tkl == "zoom":
                        min_dhz = max(0, int(round(min_v * 10.0)))
                        max_dhz = min(999, int(round(max_v * 10.0)))
                        step_dhz = max(1, int(round(step_v * 10.0))) if step_v > 0 else 1
                    else:
                        step_part = None
                        rng_part = tv
                        if ":" in tv:
                            rng_part, step_part = tv.split(":", 1)
                        parts = rng_part.split("..")
                        if len(parts) == 2:
                            min_dhz = max(0, int(round(float(parts[0]) * 10.0)))
                            max_dhz = min(999, int(round(float(parts[1]) * 10.0)))
                        else:
                            min_dhz = max(0, int(round(min_v * 10.0)))
                            max_dhz = min(999, int(round(max_v * 10.0)))
                        step_dhz = (
                            max(1, int(round(float(step_part) * 10.0)))
                            if step_part is not None
                            else max(1, int(round(step_v * 10.0))) if step_v > 0 else 1
                        )
                    if max_dhz >= min_dhz and (max_dhz - min_dhz) % step_dhz != 0:
                        max_dhz = min_dhz + ((max_dhz - min_dhz) // step_dhz) * step_dhz
                    lfo_sync = LfoSyncSpec(
                        min_dhz=min_dhz,
                        max_dhz=max_dhz,
                        step_dhz=step_dhz,
                        notes=list(DEFAULT_LFO_SYNC_NOTES),
                    )
            elif t.lower() == "lfo_sync":
                min_dhz = max(0, int(round(min_v * 10.0)))
                max_dhz = min(999, int(round(max_v * 10.0)))
                step_dhz = max(1, int(round(step_v * 10.0))) if step_v > 0 else 1
                if max_dhz >= min_dhz and (max_dhz - min_dhz) % step_dhz != 0:
                    max_dhz = min_dhz + ((max_dhz - min_dhz) // step_dhz) * step_dhz
                lfo_sync = LfoSyncSpec(
                    min_dhz=min_dhz,
                    max_dhz=max_dhz,
                    step_dhz=step_dhz,
                    notes=list(DEFAULT_LFO_SYNC_NOTES),
                )

        clean_label = re.sub(r"\[[^\]]*\]", "", raw_label).strip()
        if not clean_label or clean_label in seen_labels:
            continue
        seen_labels.add(clean_label)

        params.append(
            ParamSpec(
                label=clean_label,
                init=init_v,
                min_val=min_v,
                max_val=max_v,
                step=step_v,
                unit=unit,
                tooltip=tooltip,
                values=values,
                curve=curve,
                scale=scale,
                order=order,
                source_index=idx,
                time_sync=time_sync,
                lfo_sync=lfo_sync,
            )
        )

    params.sort(key=lambda p: (p.order, p.source_index))

    return EffectSpec(
        slug=eff_slug,
        dsp_path=dsp_path,
        cpp_class=f"Faust_{_sanitize_cpp_ident(eff_slug)}",
        name=name,
        zd2_display=zd2_display,
        zd2_filename=zd2_filename,
        zd2_badge=zd2_badge,
        zd2_dspload=zd2_dspload,
        zd2_id=zd2_id,
        category_id=category_id,
        category=category,
        zd2_footswitch=zd2_footswitch,
        footswitch_default_unlatch=footswitch_default_unlatch,
        description=description,
        credits=credits,
        author=author,
        version=version,
        params=params,
    )


def discover_effects(input_dir: Path) -> List[EffectSpec]:
    """Glob `<input_dir>/*/*.dsp` where subdirectory name matches `.dsp` stem."""
    input_dir = input_dir.resolve()
    if not input_dir.is_dir():
        raise FileNotFoundError(f"Input directory does not exist: {input_dir}")

    effects: List[EffectSpec] = []
    for dsp_path in sorted(input_dir.glob("*/*.dsp")):
        if dsp_path.parent.name.lower() != dsp_path.stem.lower():
            continue
        effects.append(parse_dsp_file(dsp_path, slug=dsp_path.stem))

    effects.sort(key=lambda e: (e.category_id, e.zd2_display.lower(), e.slug.lower()))
    return effects
