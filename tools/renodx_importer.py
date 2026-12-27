#!/usr/bin/env python3
"""CameraFilters RenoDX Importer (v5.0.0).

Development/build-time tool that converts RenoDX upstream game adapters
(https://github.com/clshortfuse/renodx, MIT) into CameraFilters Game HDR
profile packages:

    Profiles/<id>/profile.json   metadata, detection, settings, shader rules,
                                 resource upgrade rules
    Profiles/<id>/settings.json  default profile values
    Profiles/<id>/shaders/       converted replacement shaders (when available)

The importer never touches the network unless --check-upstream is given.
Conversion status is reported per game (settings / resource rules / shaders)
and written to report.json + report.md. Upstream commit, authorship and MIT
provenance are recorded in every profile and in THIRD_PARTY/RenoDX.
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

# Curated executable candidates for selected games. The importer also derives
# generic candidates from the title; extra names are harmless because detection
# only needs one match in the game process directory.
EXE_CANDIDATES = {
    "endfield": ["Endfield.exe"],
    "1000xresist": ["1000xRESIST.exe", "1000xResist.exe"],
    "absolum": ["Absolum.exe", "Absolum-Win64-Shipping.exe"],
    "tempopo": ["Tempopo.exe", "Tempopo-Win64-Shipping.exe"],
    "seaofthieves": ["SoTGame.exe", "Sea of Thieves.exe"],
    "unchartedlotc": ["UnchartedLegacyOfThieves.exe", "u4.exe", "Uncharted.exe"],
    "dmc5": ["DevilMayCry5.exe", "DMC5.exe"],
}

# Fallback defaults for renodx::templates::settings entries if the upstream
# templates header is unavailable. Values mirror src/templates/settings.hpp.
TEMPLATE_FALLBACK = {
    "tonemaptype": {"key": "ToneMapType", "type": "int", "default": 1.0, "min": 0.0, "max": 4.0,
                    "labels": ["Vanilla", "RenoDRT"], "parse": 3.0, "label": "Tone Mapper", "section": "Tone Mapping"},
    "tonemappeaknits": {"key": "ToneMapPeakNits", "type": "float", "default": 1000.0, "min": 48.0, "max": 4000.0,
                        "label": "Peak Brightness", "section": "Tone Mapping"},
    "tonemapgamenits": {"key": "ToneMapGameNits", "type": "float", "default": 203.0, "min": 48.0, "max": 500.0,
                        "label": "Game Brightness", "section": "Tone Mapping"},
    "tonemapuinits": {"key": "ToneMapUINits", "type": "float", "default": 203.0, "min": 48.0, "max": 500.0,
                      "label": "UI Brightness", "section": "Tone Mapping"},
    "tonemapgammacorrection": {"key": "ToneMapGammaCorrection", "type": "int", "default": 1.0, "min": 0.0, "max": 2.0,
                               "labels": ["Off", "2.2", "BT.1886"], "label": "Gamma Correction", "section": "Tone Mapping"},
    "scenegradestrength": {"key": "SceneGradeStrength", "type": "float", "default": 100.0, "min": 0.0, "max": 100.0,
                           "parse": 0.01, "label": "Scene Grade Strength", "section": "Color Grading"},
    "colorgradeexposure": {"key": "ColorGradeExposure", "type": "float", "default": 1.0, "min": 0.0, "max": 10.0,
                           "label": "Exposure", "section": "Color Grading"},
    "colorgradehighlights": {"key": "ColorGradeHighlights", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                             "parse": 0.02, "label": "Highlights", "section": "Color Grading"},
    "colorgradeshadow": {"key": "ColorGradeShadows", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                         "parse": 0.02, "label": "Shadows", "section": "Color Grading"},
    "colorgradeshade": {"key": "ColorGradeShadows", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                        "parse": 0.02, "label": "Shadows", "section": "Color Grading"},
    "colorgradecontrast": {"key": "ColorGradeContrast", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                           "parse": 0.02, "label": "Contrast", "section": "Color Grading"},
    "colorgradesaturation": {"key": "ColorGradeSaturation", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                             "parse": 0.02, "label": "Saturation", "section": "Color Grading"},
    "colorgradehighlightsaturation": {"key": "ColorGradeHighlightSaturation", "type": "float", "default": 50.0,
                                      "min": 0.0, "max": 100.0, "parse": 0.02,
                                      "label": "Highlight Saturation", "section": "Color Grading"},
    "colorgradeblowout": {"key": "ColorGradeBlowout", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                          "parse": 0.01, "label": "Blowout", "section": "Color Grading"},
    "colorgradeflare": {"key": "ColorGradeFlare", "type": "float", "default": 50.0, "min": 0.0, "max": 100.0,
                        "parse": 0.01, "label": "Flare", "section": "Color Grading"},
    "fxbloom": {"key": "FxBloom", "type": "float", "default": 0.0, "min": 0.0, "max": 100.0, "parse": 0.01,
                "label": "Bloom", "section": "Effects"},
}

RESHADE_FORMAT_MAP = {
    "r8g8b8a8_typeless": "R8G8B8A8_TYPELESS",
    "r8g8b8a8_unorm": "R8G8B8A8_UNORM",
    "r8g8b8a8_unorm_srgb": "R8G8B8A8_UNORM_SRGB",
    "b8g8r8a8_typeless": "B8G8R8A8_TYPELESS",
    "b8g8r8a8_unorm": "B8G8R8A8_UNORM",
    "b8g8r8a8_unorm_srgb": "B8G8R8A8_UNORM_SRGB",
    "r16g16b16a16_typeless": "R16G16B16A16_TYPELESS",
    "r16g16b16a16_float": "R16G16B16A16_FLOAT",
    "r16g16b16a16_unorm": "R16G16B16A16_UNORM",
    "r11g11b10_float": "R11G11B10_FLOAT",
    "r10g10b10a2_typeless": "R10G10B10A2_TYPELESS",
    "r10g10b10a2_unorm": "R10G10B10A2_UNORM",
    "r32g32b32a32_typeless": "R32G32B32A32_TYPELESS",
    "r32g32b32a32_float": "R32G32B32A32_FLOAT",
    "r32g32b32a32_uint": "R32G32B32A32_FLOAT",
    "r16g16_float": "R16G16_FLOAT",
    "r32_float": "R32_FLOAT",
}
VALID_FORMATS = set(RESHADE_FORMAT_MAP.values()) | {"DXGI_FORMAT_R8G8B8A8_TYPELESS", "R8G8B8A8_SNORM", "R16_FLOAT"}

# Canonical setting keys understood by the CameraFilters Game HDR runtime/UI.
CANONICAL_KEYS = {
    "tonemaptype": "toneMapType",
    "tonemappeaknits": "toneMapPeakNits",
    "tonemapgamenits": "toneMapGameNits",
    "tonemapuinits": "toneMapUINits",
    "tonemaphuecorrection": "toneMapHueCorrection",
    "tonemapgammacorrection": "toneMapGammaCorrection",
    "colorgradeexposure": "colorGradeExposure",
    "colorgradehighlights": "colorGradeHighlights",
    "colorgradeshadow": "colorGradeShadows",
    "colorgradshade": "colorGradeShadows",
    "colorgradecontrast": "colorGradeContrast",
    "colorgradesaturation": "colorGradeSaturation",
    "colorgradehighlightsaturation": "colorGradeHighlightSaturation",
    "colorgradeblowout": "colorGradeBlowout",
    "colorgradeflare": "colorGradeFlare",
    "colorgradelutstrength": "colorGradeLUTStrength",
    "fxbloom": "fxBloom",
}


def canonical_key(key: str) -> str:
    return CANONICAL_KEYS.get(key.lower(), key)


def read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def find_matching_brace(text: str, open_pos: int) -> int:
    depth = 0
    i = open_pos
    in_str = None
    in_char = False
    while i < len(text):
        c = text[i]
        if in_str:
            if c == "\\":
                i += 2
                continue
            if c == in_str:
                in_str = None
        elif c in ('"', "'"):
            in_str = c
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def num(text: str, name: str, default=None):
    m = re.search(r"\." + re.escape(name) + r"\s*=\s*([-+]?[0-9]*\.?[0-9]+)(?:e[-+]?[0-9]+)?f?", text)
    if not m:
        return default
    try:
        return float(m.group(1))
    except ValueError:
        return default


def parse_labels(text: str):
    m = re.search(r"\.labels\s*=\s*\{([^{}]*)\}", text, re.S)
    if not m:
        return []
    return re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))


def parse_parse_scale(text: str) -> float:
    m = re.search(r"\.parse\s*=\s*\[\]\s*\([^)]*\)\s*\{\s*return\s+value\s*\*\s*([0-9]*\.?[0-9]+)f?\s*;", text, re.S)
    if m:
        try:
            return float(m.group(1))
        except ValueError:
            pass
    m = re.search(r"\.parse\s*=\s*\[\]\s*\([^)]*\)\s*\{\s*return\s+value\s*/\s*([0-9]*\.?[0-9]+)f?\s*;", text, re.S)
    if m:
        try:
            return 1.0 / float(m.group(1))
        except ValueError:
            pass
    return 1.0


def parse_templates(upstream: Path):
    """Parse src/templates/settings.hpp SettingConfig presets."""
    out = {}
    p = upstream / "src" / "templates" / "settings.hpp"
    if not p.exists():
        return out
    s = read_text(p)
    for m in re.finditer(r"static\s+const\s+SettingConfig(?:T<[^>]+>)?\s+(\w+)\s*=\s*\{", s):
        start = s.find("{", m.start())
        end = find_matching_brace(s, start)
        if end < 0:
            continue
        block = s[start + 1:end]
        km = re.search(r'\.key\s*=\s*"([^"]*)"', block)
        if not km:
            continue
        key = km.group(1)
        labels = parse_labels(block)
        out[key.lower()] = {
            "key": key,
            "label": (re.search(r'\.label\s*=\s*"([^"]*)"', block) or [None, key])[1],
            "section": (re.search(r'\.section\s*=\s*"([^"]*)"', block) or [None, "Game HDR"])[1],
            "tooltip": (re.search(r'\.tooltip\s*=\s*"([^"]*)"', block) or [None, ""])[1],
            "type": "int" if "INTEGER" in block else "float",
            "default": num(block, "default_value", 0.0),
            "min": num(block, "min", 0.0),
            "max": num(block, "max", 100.0),
            "step": 1.0 if "INTEGER" in block else 0.01,
            "parse": parse_parse_scale(block),
            "labels": labels,
        }
    return out


def parse_explicit_settings(addon_text: str):
    """Parse renodx::utils::settings::Setting{ ... } blocks."""
    settings = []
    seen = set()
    constants = dict(re.findall(r"\bconstexpr\s+float\s+(\w+)\s*=\s*([-+]?\d+(?:\.\d*)?)f?\s*;",addon_text))
    pat = re.compile(r"new\s+renodx::utils::settings::Setting\s*\{")
    for m in pat.finditer(addon_text):
        start = addon_text.find("{", m.start())
        end = find_matching_brace(addon_text, start)
        if end < 0:
            continue
        block = addon_text[start + 1:end]
        if re.search(r"SettingValueType::(TEXT|BUTTON)\b", block):
            continue
        km = re.search(r'\.key\s*=\s*"([^"]*)"', block)
        if not km:
            continue
        key = km.group(1)
        if not key.strip() or key in seen:
            continue
        seen.add(key)
        binding = re.search(r"\.binding\s*=\s*&\w+\.(\w+)", block)
        block = re.sub(r"(\.default_value\s*=\s*)(\w+)(?=\s*,)",
                       lambda m:m[1]+constants.get(m[2],m[2]),block)
        is_int = "SettingValueType::INTEGER" in block
        d = {
            "key": key,
            "label": (re.search(r'\.label\s*=\s*"([^"]*)"', block) or [None, key])[1],
            "section": (re.search(r'\.section\s*=\s*"([^"]*)"', block) or [None, "Game HDR"])[1],
            "tooltip": (re.search(r'\.tooltip\s*=\s*"([^"]*)"', block) or [None, ""])[1],
            "type": "int" if is_int else "float",
            "default": num(block, "default_value", 0.0),
            "min": num(block, "min", 0.0),
            "max": num(block, "max", 100.0),
            "step": 1.0 if is_int else 0.01,
            "parse": parse_parse_scale(block),
            "labels": parse_labels(block),
            "binding": binding.group(1) if binding else "",
            "upstream_key": binding.group(1) if binding else key,
        }
        if d["labels"] and d["max"] >= 50.0 and d["min"] == 0.0:
            d["max"] = float(len(d["labels"]) - 1)
        if d["max"] <= d["min"]:
            d["max"] = d["min"] + 100.0
        settings.append(d)
    return settings


def parse_template_settings(addon_text: str, templates):
    """Parse CreateDefaultSettings({ {"ToneMapType", ...}, ... })."""
    out = []
    i = addon_text.find("CreateDefaultSettings")
    if i < 0:
        return out
    brace = addon_text.find("{", i)
    if brace < 0:
        return out
    end = find_matching_brace(addon_text, brace)
    if end < 0:
        return out
    block = addon_text[brace + 1:end]
    for m in re.finditer(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*&?\w*(?:\.\w+)?', block):
        name = m.group(1)
        cfg = templates.get(name.lower()) or TEMPLATE_FALLBACK.get(name.lower())
        if not cfg:
            continue
        d = dict(cfg)
        binding = re.search(r"shader_injection\.(\w+)", m.group())
        if binding:
            d["binding"] = binding[1]
        d["upstream_key"] = name
        out.append(d)
    return out


def parse_expected_cb(addon_text: str):
    reg = re.search(r"expected_constant_buffer_index\s*=\s*(\d+)", addon_text)
    space = re.search(r"expected_constant_buffer_space\s*=\s*(\d+)", addon_text)
    return (int(reg.group(1)) if reg else 13), (int(space.group(1)) if space else 50)


def parse_shared_params(shared_text: str):
    reg, space = 13, 50
    m = re.search(r"cbuffer\s+\w+\s*:\s*register\s*\(\s*b(\d+)(?:\s*,\s*space\s*(\d+))?\s*\)", shared_text)
    if m:
        reg = int(m.group(1))
        if m.group(2) is not None:
            space = int(m.group(2))
    return reg, space


def resource_plan(addon):
    rule_source = re.sub(r"//[^\n]*|/\*.*?\*/","",addon,flags=re.S)
    resource_rules = parse_resource_rules(rule_source)
    global_clone=clone_required(rule_source,"use_resource_cloning")
    if global_clone or any(r["view_clone_requested"] for r in resource_rules):
        for rule in resource_rules:
            if not global_clone and not rule["view_clone_requested"]:
                continue
            # An explicit extent plus ignore_size is ambiguous. Never widen it
            # to every allocation of that format.
            if rule["ignore_size"] and (rule["width"] or rule["height"]):
                rule.update(unresolved=True,review_reason="extent_with_ignore_size")
            if (rule["old_format"] in ("R8G8B8A8_UNORM","B8G8R8A8_UNORM","R10G10B10A2_UNORM","R16G16B16A16_UNORM")
                    and rule["new_format"]=="R16G16B16A16_FLOAT" and rule["dimension"]=="2d"
                    and not rule["unresolved"] and (rule["render_target"] or rule["any_usage"])
                    and (rule["size_mode"]!="fixed" or (not rule["ignore_size"] and rule["width"]>0
                         and rule["height"]>0 and rule["width"]*rule["height"]<=16777216))):
                rule.update(clone_2d=True,render_target=True,any_usage=False,usage="render_target")
            elif rule["view_clone_requested"]:
                rule.update(unresolved=True,review_reason="unsupported_view_clone")

    return resource_rules


def parse_resource_rules(addon_text: str):
    rules = []
    pat = re.compile(r"swap_chain_upgrade_targets\.push_back\s*\(\s*(\w+)?\s*\{")
    for m in pat.finditer(addon_text):
        start = addon_text.find("{", m.start())
        end = find_matching_brace(addon_text, start)
        if end < 0:
            continue
        # skip pos to end of statement (handles nested fields already inside brace)
        block = addon_text[start + 1:end]
        of = re.search(r"\.old_format\s*=\s*(?:reshade::api::format::)?([a-z0-9_]+)", block)
        nf = re.search(r"\.new_format\s*=\s*(?:reshade::api::format::)?([a-z0-9_]+)", block)
        if not of or not nf:
            continue
        old_name = RESHADE_FORMAT_MAP.get(of.group(1).lower())
        new_name = RESHADE_FORMAT_MAP.get(nf.group(1).lower())
        if not old_name or not new_name:
            continue
        width = re.search(r"\.dimensions\s*=\s*\{[^}]*\.width\s*=\s*(\d+)", block)
        height = re.search(r"\.dimensions\s*=\s*\{[^}]*\.height\s*=\s*(\d+)", block)
        w = int(width.group(1)) if width else 0
        h = int(height.group(1)) if height else 0
        usage = "any"
        um = re.search(r"\.usage_include\s*=\s*([^,\n]+)", block)
        if um:
            u = um.group(1)
            if "render_target" in u:
                usage = "render_target"
            elif "unordered_access" in u:
                usage = "unordered_access"
            elif "shader_resource" in u:
                usage = "shader_resource"
        def field(name):
            found=re.search(r"\."+name+r"\s*=\s*([^,}\n]+)",block)
            return found[1].strip() if found else ""
        depth=field("depth")
        aspect=field("aspect_ratio")
        cast=re.fullmatch(r"static_cast\s*<\s*float\s*>\s*\(\s*((?:\w+::)*SwapChainUpgradeTarget::BACK_BUFFER)\s*\)",aspect)
        if cast:
            aspect=cast[1]
        index=field("index")
        mode="fixed"
        if field("width").endswith("::BACK_BUFFER") and field("height").endswith("::BACK_BUFFER"):
            mode="backbuffer"
        elif aspect.endswith("::BACK_BUFFER") and not (w or h):
            mode="aspect"
        elif re.fullmatch(r"16(?:\.0*)?f?\s*/\s*9(?:\.0*)?f?",aspect) and not (w or h):
            mode="16:9"
        unknown=set(re.findall(r"\.(\w+)\s*=",block))-{
            "old_format","new_format","aspect_ratio","index","dimensions","width","height","depth","usage_include","ignore_size"}
        view_clone=field("use_resource_view_cloning")
        if view_clone in ("true","false"):
            unknown.discard("use_resource_view_cloning")
        review=bool(unknown or (index and not index.isdigit()) or
            (aspect and mode=="fixed") or field("ignore_size") not in ("","true","false") or
            (field("dimensions") and mode!="backbuffer" and not (field("width").isdigit() and field("height").isdigit())))
        rules.append({
            "view_clone_requested":view_clone=="true",
            "dimension":"3d" if depth else "2d",
            "depth":int(depth) if depth.isdigit() else 0,
            "size_mode":mode, "creation_index":int(index) if index.isdigit() else -1,
            "unresolved":review,
            "old_format": old_name,
            "new_format": new_name,
            "width": w,
            "height": h,
            "usage": usage,
            "any_usage": usage == "any",
            "render_target": "render_target" in (um.group(1) if um else ""),
            "shader_resource": "shader_resource" in (um.group(1) if um else ""),
            "unordered_access": "unordered_access" in (um.group(1) if um else ""),
            "ignore_size": bool(re.search(r"\.ignore_size\s*=\s*true\b", block)) or (w == 0 and h == 0),
        })
    return rules


def parse_converted_params(text: str, default_reg: int, default_space: int):
    """Read the GameHdrParams root-CBV binding the converted shader declares."""
    m = re.search(r"cbuffer\s+GameHdrParams\s*:\s*register\s*\(\s*b(\d+)(?:\s*,\s*space\s*(\d+))?\s*\)", text)
    if not m:
        return default_reg, default_space
    return int(m.group(1)), int(m.group(2) or 0)


def parse_shader_files(game_dir: Path, converted_root: Path, game_id: str, default_reg: int = 13,
                       default_space: int = 50):
    rules = []
    converted_dir = converted_root / game_id
    for f in sorted(game_dir.rglob("*.hlsl")):
        if not f.is_file():
            continue
        m = re.match(r"^(?:(.*)_)?0x([0-9A-Fa-f]{8})\.(ps|vs|cs)_(\d_[0-9x])\.hlsl$", f.name)
        if not m:
            continue
        stem, hexhash, stage, profile = m.groups()
        rel = f.relative_to(game_dir)
        stem = stem or stage
        rule_stem = f"{stem}_0x{hexhash.upper()}"
        converted = converted_dir / rel.parent / f"{rule_stem}.hlsl"
        if rel.parent.parts:
            import hashlib
            rule_stem = stage + "_" + hexhash.upper() + "_" + hashlib.sha256(rel.as_posix().encode()).hexdigest()[:12]
        has_converted = converted.exists()
        rule_reg, rule_space = default_reg, default_space
        if has_converted:
            rule_reg, rule_space = parse_converted_params(read_text(converted), default_reg, default_space)
        rules.append({
            "id": rule_stem,
            "stage": stage,
            "hash": "crc32:" + hexhash.lower(),
            "file": f"shaders/{rule_stem}.hlsl" if has_converted else "",
            "entry": "main",
            "params_register": rule_reg,
            "params_space": rule_space,
            "upstream_file": rel.as_posix(),
            "upstream_hash": "0x" + hexhash.upper(),
            "upstream_sm": profile,
            "status": "converted" if has_converted else "needs-conversion",
            "enabled": bool(has_converted),
            "_converted_src": str(converted) if has_converted else "",
        })
    return rules


def derive_exe_names(game_id: str, title: str):
    names = list(EXE_CANDIDATES.get(game_id.lower(), []))
    clean = re.sub(r"[^A-Za-z0-9]+", "", title)
    if clean:
        for cand in (clean + ".exe", clean + "-Win64-Shipping.exe"):
            if cand not in names:
                names.append(cand)
    return names


def import_game(upstream: Path, game_dir: Path, converted_root: Path, upstream_commit: str):
    game_id = game_dir.name
    meta = {}
    mf = game_dir / "metadata.json"
    if mf.exists():
        try:
            meta = json.loads(read_text(mf))
        except Exception:
            meta = {}
    from reno_convert import engine_hint
    title = meta.get("title") or game_id
    maintainers = meta.get("maintainers") or []
    steam_appid = str((meta.get("deploy") or {}).get("steam_appid", "") or "")
    addon = read_text(game_dir / "addon.cpp")
    templates = parse_templates(upstream)

    explicit = parse_explicit_settings(addon)
    templ = parse_template_settings(addon, templates)
    settings = []
    seen = set()
    for d in templ + explicit:
        raw_key = d["key"]
        d["key"] = canonical_key(raw_key)
        if d["key"] in seen:
            continue
        # normalize keys used by the UI/runtime
        d.setdefault("upstream_key", raw_key)
        d.setdefault("type", "float")
        d.setdefault("min", 0.0)
        d.setdefault("max", 100.0)
        d.setdefault("step", 1.0 if d.get("type") == "int" else 0.01)
        d.setdefault("parse", 1.0)
        d.setdefault("labels", [])
        d.setdefault("tooltip", "")
        settings.append(d)
        seen.add(d["key"])

    # Baseline Game HDR parameters every profile exposes, so converted shaders
    # can always read peak/game/UI/highlight values from GameHdrParams even when
    # the upstream addon had no interactive settings block.
    baseline = [
        ("toneMapPeakNits", "Peak Brightness", 1000.0, 48.0, 4000.0, "float", 1.0, []),
        ("toneMapGameNits", "Game Brightness", 203.0, 48.0, 500.0, "float", 1.0, []),
        ("toneMapUINits", "UI Brightness", 203.0, 48.0, 500.0, "float", 1.0, []),
        ("toneMapHueCorrection", "Hue Correction", 100.0, 0.0, 100.0, "float", 0.01, []),
    ]
    for key, label, default, lo, hi, typ, parse, labels in baseline:
        if key in seen:
            continue
        settings.append({
            "key": key, "label": label, "section": "Tone Mapping", "tooltip": "",
            "type": typ, "default": default, "min": lo, "max": hi,
            "step": 0.01 if typ == "float" else 1.0, "parse": parse, "labels": labels,
            "upstream_key": key,
        })
        seen.add(key)

    for setting in settings:
        setting["parse_scale"] = setting.get("parse", 1.0)
    reg, space = parse_expected_cb(addon)
    shared = read_text(game_dir / "shared.h")
    if shared:
        r2, s2 = parse_shared_params(shared)
        reg, space = r2, s2
    shaders = parse_shader_files(game_dir, converted_root, game_id, reg, space)
    resource_rules = resource_plan(addon)
    requires_callbacks = bool(re.search(r"register_event\s*<|register_overlay|register_event\s*\(", addon))
    uses_swapchain = "swapchain::" in addon or bool(resource_rules)
    uses_ui = any(k.lower() in ("tonemapuinits", "tonemap_ui_nits") for k in seen) or "toneMapUINits" in addon
    uses_lut = "lut" in addon.lower()
    uses_cutscene = "cutscene" in addon.lower() or "movie" in addon.lower()
    tier = "B" if requires_callbacks else ("A" if (resource_rules or uses_swapchain) else "S")
    if len(settings) > 60:
        tier = "C" if tier == "B" else tier
    has_any_converted = any(s["status"] == "converted" for s in shaders)
    api = "d3d12" if any(s.get("upstream_sm", "").startswith("6") for s in shaders) else (
        "d3d12" if resource_rules and any(r["new_format"].endswith("FLOAT") for r in resource_rules) else "any")

    profile = {
        "schema": 1,
        "id": game_id,
        "title": title,
        "version": "1.0.0",
        "status": "imported",
        "verified": False,
        "tier": tier,
        "api": api,
        "engine": {"unrealengine":"Unreal Engine","wutheringwaves":"Unreal Engine","endfield":"Unity"}.get(
            game_id, str(meta.get("engine") or engine_hint(game_dir, addon, shared))),
        "exe_names": derive_exe_names(game_id, title),
        "modules": [],
        "steam_appid": steam_appid,
        "upstream": {
            "repo": "https://github.com/clshortfuse/renodx",
            "commit": upstream_commit,
            "path": f"src/games/{game_id}",
            "authors": maintainers,
            "license": "MIT",
        },
        "capabilities": {
            "game_hdr": True,
            "handles_tonemap": True,
            "ui_brightness": uses_ui,
            "cutscene_brightness": uses_cutscene,
            "native_lut": uses_lut,
            "highlight_recovery": True,
            "shader_replacements": bool(shaders),
            "texture_upgrades": bool(resource_rules),
            "swapchain_upgrade": uses_swapchain,
            "requires_pq_output": False,
            "force_pipeline_cloning": clone_required(addon,"force_pipeline_cloning"),
            "use_resource_cloning": clone_required(addon,"use_resource_cloning"),
            "requires_reshade_callbacks": requires_callbacks,
        },
        "params": {"register": reg, "space": space},
        "settings": settings,
        "defaults": {d["key"]: d.get("default", 0.0) for d in settings},
        "shaders": [{k: v for k, v in s.items() if not k.startswith("_")} for s in shaders],
        "resource_rules": resource_rules,
        "notes": f"Imported from RenoDX upstream {upstream_commit[:12]} by CameraFilters RenoDX Importer. "
                 f"Shader conversion: {'partial' if has_any_converted else 'pending'}; in-game validation pending.",
    }
    return profile, shaders


def validate_profile(p) -> list:
    errs = []
    if not p["id"]:
        errs.append("missing id")
    if not p["exe_names"] and not p["modules"]:
        errs.append("no exe_names/modules")
    keys = set()
    for s in p["settings"]:
        if not s["key"]:
            errs.append("empty setting key")
        if s["key"] in keys:
            errs.append(f"duplicate setting {s['key']}")
        keys.add(s["key"])
        if s["min"] > s["max"]:
            errs.append(f"bad range {s['key']}")
        if not (s["min"] <= s["default"] <= s["max"]):
            errs.append(f"default out of range {s['key']}")
    for r in p["shaders"]:
        if r["status"] == "converted" and not r["file"]:
            errs.append(f"converted shader without file {r['id']}")
        if not re.match(r"^(crc32|fnv1a64):[0-9a-f]+$", r["hash"]):
            errs.append(f"bad hash {r['id']}: {r['hash']}")
    for r in p["resource_rules"]:
        if r["old_format"] not in VALID_FORMATS or r["new_format"] not in VALID_FORMATS:
            errs.append(f"unknown format {r['old_format']}->{r['new_format']}")
    return errs


def shader_jobs(fn, rules):
    # Each worker owns one source and output. Preserve deterministic report order.
    from concurrent.futures import ThreadPoolExecutor
    import os
    workers = min(6, max(1, (os.cpu_count() or 2)//2))
    if len({r["id"].casefold() for r in rules}) != len(rules):
        workers = 1
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(fn, rules))


def clone_required(source, field):
    # Unknown expressions and conditional assignments require manual review.
    clean = re.sub(r"//[^\n]*|/\*.*?\*/", "", source, flags=re.S)
    remainder = re.sub(r"\b"+field+r"\s*=\s*false\s*;", "", clean)
    return field in remainder


def callback_keys(clean):
    # CreateDefaultSettings injects SettingsMode before its requested keys.
    if "CreateDefaultSettings" not in clean:
        return re.findall(r'\.key\s*=\s*"([^"]*)"', clean)
    prefix = re.search(r"\bsettings\s*=\s*(?:(?:[\w:]+::)?JoinSettings\s*\(\s*\{\s*)?"
                       r"(?:[\w:]+::)?CreateDefaultSettings\s*\(\s*\{",clean)
    if not prefix:
        return []
    rest=clean[prefix.end():]
    keys=["SettingsMode"]
    for expected in ("ToneMapType","ToneMapPeakNits","ToneMapGameNits"):
        item=re.match(r'\s*\{\s*"'+expected+r'"\s*,\s*&shader_injection\.\w+\s*\}\s*,?',rest)
        if not item:
            break
        keys.append(expected)
        rest=rest[item.end():]
    return keys


def display_callback(code, keys):
    start="if(fired_on_init_swapchain)return;"
    fired="fired_on_init_swapchain=true;"
    read="autopeak=renodx::utils::swapchain::GetPeakNits(swapchain);"
    for i,key in enumerate(keys):
        if key.lower()!="tonemappeaknits":
            continue
        peak=f"settings[{i}]->default_value"
        reset=f"settings[{i}]->can_reset=true;"
        basic=read+"if(peak.has_value()){"+peak+"=peak.value();"+reset+"}"
        if code in (start+fired+basic,basic):
            return ["display_peak_default"]
        value="if(peak.has_value()){"+peak+"=roundf(peak.value());}else{"+peak+"=1000.f;}"
        white=(f"settings[{i+1}]->default_value=fmin(renodx::utils::swapchain::"
               f"ComputeReferenceWhite({peak}),203.f);")
        for body in (reset+value,value+reset):
            flags=["display_peak_default","rounded_peak"]
            if code==start+read+body+fired:
                return flags
            if (i+1<len(keys) and keys[i+1].lower()=="tonemapgamenits"
                    and code==start+read+body+white+fired):
                return flags+["reference_white_203"]
    return []


def requires_review(profile):
    cap=profile["capabilities"]
    return cap.get("requires_reshade_callbacks") or cap.get("use_resource_cloning") or bool(profile["resource_rules"])


def main(argv=None):
    here = Path(__file__).resolve().parent
    repo_root = here.parent
    ap = argparse.ArgumentParser(description="CameraFilters RenoDX Importer")
    ap.add_argument("--upstream", help="Path to a RenoDX checkout (clshortfuse/renodx)")
    ap.add_argument("--out", default=str(repo_root / "profiles"), help="Output cameras profiles root")
    ap.add_argument("--games", default="", help="Comma-separated game ids (default: built-in batch)")
    ap.add_argument("--all", action="store_true", help="Convert every game directory found")
    ap.add_argument("--converted-dir", default=str(repo_root / "shaders" / "game_hdr" / "converted"),
                    help="Directory with converted replacement shaders (<game>/<id>.hlsl)")
    ap.add_argument("--report", default="", help="Report markdown path (default <out>/report.md)")
    ap.add_argument("--check-upstream", action="store_true", help="Compare pinned upstream commit with git HEAD")
    ap.add_argument("--dxc",type=Path,help="Compile available converted PS/CS replacements into a fresh staging directory")
    ap.add_argument("--since", help="Import changed games since a local commit into a new staging directory")
    ap.add_argument("--auto", action="store_true", help="Preprocess and translate upstream SM6 PS (requires --dxc)")
    args = ap.parse_args(argv)
    if args.auto and not args.dxc:
        ap.error("--auto requires --dxc")

    out_root = Path(args.out)
    upstream_json = out_root / "upstream.json"
    if args.check_upstream:
        pinned = ""
        if upstream_json.exists():
            try:
                pinned = json.loads(read_text(upstream_json)).get("commit", "")
            except Exception:
                pinned = ""
        remote = ""
        try:
            remote = subprocess.check_output(
                ["git", "ls-remote", "https://github.com/clshortfuse/renodx.git", "HEAD"],
                text=True, timeout=25).split()[0]
        except Exception as e:
            print(f"upstream check failed: {e}")
            return 2
        print(f"pinned={pinned or 'unknown'} remote={remote}")
        print("UP TO DATE" if pinned == remote else "UPDATE AVAILABLE: run the importer with a fresh upstream checkout")
        return 0 if pinned == remote else 3

    if not args.upstream:
        ap.error("--upstream is required for import")
    upstream = Path(args.upstream).resolve()
    games_root = upstream / "src" / "games"
    if not games_root.is_dir():
        print(f"error: {games_root} not found", file=sys.stderr)
        return 2
    commit = ""
    try:
        commit = subprocess.check_output(["git", "-C", str(upstream), "rev-parse", "HEAD"], text=True).strip()
    except Exception:
        commit = "unknown"

    if args.games:
        game_ids = [g.strip() for g in args.games.split(",") if g.strip()]
    elif args.all:
        game_ids = sorted(d.name for d in games_root.iterdir() if d.is_dir() and (d / "addon.cpp").exists())
    else:
        game_ids = ["unchartedlotc", "seaofthieves", "1000xresist", "absolum", "tempopo"]

    if args.dxc and (not args.dxc.is_file() or out_root.exists()):
        ap.error("--dxc requires an existing compiler and a new --out")
    if args.since:
        if args.games or args.all or out_root.exists() or args.report:
            ap.error("--since requires a new --out and no explicit game list or report")
        if not re.fullmatch("[0-9a-fA-F]{7,40}", args.since):
            ap.error("--since requires a commit hash")
        def git(*params):
            return subprocess.check_output(["git", "-C", str(upstream), *params], text=True).strip()
        if Path(git("rev-parse", "--show-toplevel")).resolve() != upstream or git("status", "--porcelain", "--", "src"):
            ap.error("Expected a clean RenoDX source checkout")
        paths = git("diff", "--name-only", "--no-renames", args.since, "HEAD", "--", "src").splitlines()
        changed = {name.split("/")[2] for name in paths if name.startswith("src/games/") and name.count("/") >= 3}
        shared = any(not name.startswith("src/games/") or name.count("/") < 3 for name in paths)
        available = {d.name for d in games_root.iterdir() if (d / "addon.cpp").is_file()}
        # Also invalidate games that include another adapter's source files.
        pending = set(changed)
        while pending and not shared:
            derived = set()
            for name in available - changed:
                for f in (games_root/name).rglob("*"):
                    if f.suffix.lower() not in (".h", ".hlsl", ".hpp", ".cpp", ".hlsli"):
                        continue
                    includes = re.findall(r'^\s*#\s*include\s*["<]([^">]+)', read_text(f), re.M)
                    if any(pending.intersection(Path(inc).parts) for inc in includes):
                        derived.add(name)
                        break
            changed.update(derived)
            pending = derived
        game_ids = sorted(available if shared else changed & available)
        previous = {name.split("/")[2] for name in git("ls-tree","-r","--name-only",args.since,"--","src/games").splitlines()
                    if name.count("/") == 3 and name.endswith("/addon.cpp")}
        out_root.mkdir(parents=True)
        delta = {"base": args.since, "head": commit, "rebuild_all": shared, "games": game_ids,
                 "added": sorted(available - previous), "removed": sorted(previous - available),
                 "removed_or_manual_review": sorted(changed - available), "paths": paths}
        (out_root / "delta.json").write_text(json.dumps(delta, indent=2), encoding="utf8")
        if not game_ids:
            print("No importable game changes. See delta.json")
            return 0

    converted_root = Path(args.converted_dir)
    profiles_root = out_root / "Profiles"
    profiles_root.mkdir(parents=True, exist_ok=True)

    report_rows = []
    report_json = []
    any_fail = False
    for gid in game_ids:
        if not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]*", gid) or gid.endswith("."):
            ap.error(f"Invalid profile directory name: {gid!r}")
        gdir = games_root / gid
        if not gdir.is_dir():
            print(f"[SKIP] {gid}: directory not found")
            continue
        profile, shader_sources = import_game(upstream, gdir, converted_root, commit)
        errs = validate_profile(profile)
        pdir = (out_root / "quarantine" if args.dxc and errs else profiles_root) / profile["id"]
        shaders_dir = pdir / "shaders"
        # Keep unrelated hand-built assets and preserve the previous package for rollback.
        if (pdir / "profile.json").is_file():
            import tempfile
            rollback = out_root / "rollback"
            rollback.mkdir(exist_ok=True)
            snapshot = Path(tempfile.mkdtemp(prefix=gid + "-", dir=rollback))
            shutil.copytree(pdir, snapshot / gid)
            print(f"[BACKUP] {snapshot / gid}")
        pdir.mkdir(parents=True, exist_ok=True)
        for s in shader_sources:
            src = s.get("_converted_src")
            if src:
                shaders_dir.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, shaders_dir / (s["id"] + ".hlsl"))
        blockers = []
        if args.auto:
            from reno_convert import convert, SLOTS
            addon = read_text(gdir/"addon.cpp")
            clean = re.sub(r"//[^\n]*|/\*.*?\*/", "", addon, flags=re.S)
            events = re.findall(r"\bregister_event\s*<[^>]*::(\w+)\s*>\s*\(\s*(\w+)\s*\)", clean)
            clock_field, random_field = None, None
            mapped, pending = [], []
            keys = callback_keys(clean)
            shared = read_text(gdir/"shared.h")
            for event, fn in events:
                signature = re.search(r"\bvoid\s+"+re.escape(fn)+r"\s*\([^)]*\)\s*\{",clean)
                if not signature:
                    pending.append(event)
                    continue
                end = find_matching_brace(clean,signature.end()-1)
                code = re.sub(r"\s+","",clean[signature.end():end]) if end>=0 else ""
                if event == "init_swapchain":
                    flags=display_callback(code,keys)
                    if flags:
                        mapped.extend(flags)
                        profile["capabilities"].update(dict.fromkeys(flags,True))
                        continue
                if event=="present" and end>=0 and not code:
                    mapped.append("empty_present")
                    continue
                if event == "present":
                    m = re.fullmatch(r"autoend=std::chrono::steady_clock::now\(\);shader_injection\.(\w+)=std::chrono::duration_cast<std::chrono::milliseconds>\(end-start\).count\(\);",code)
                    if m and "autostart=std::chrono::steady_clock::now();" in re.sub(r"\s+","",clean):
                        clock_field = m[1]
                        mapped.append("elapsed_ms")
                        continue
                    rng = ("staticstd::mt19937random_generator(std::chrono::system_clock::now().time_since_epoch().count());"
                           "staticautorandom_range=static_cast<float>(std::mt19937::max()-std::mt19937::min());"
                           "CUSTOM_RANDOM=static_cast<float>(random_generator()+std::mt19937::min())/random_range;")
                    fields = re.findall(r"(?m)^\s*#define\s+CUSTOM_RANDOM\s+shader_injection\.(\w+)\s*$",shared)
                    direct=re.fullmatch(re.escape(rng).replace("CUSTOM_RANDOM",r"shader_injection\.(\w+)"),code)
                    if (code==rng and len(fields)==1) or direct:
                        random_field = direct[1] if direct else fields[0]
                        mapped.append("frame_random")
                        profile["capabilities"]["present_random"] = True
                        continue
                pending.append(event)
            from reno_behavior61 import frame_bindings,settings_with_events
            # A single RNG uses the legacy sample; multi-bind callbacks need separate slots.
            binds = re.findall(r"random::binds\.push_back\s*\(\s*&shader_injection\.(\w+)\s*\)",clean)
            if binds:
                if len(binds)==1 and not random_field and re.search(r"random::Use\s*\(\s*fdw_reason\s*\)",clean):
                    random_field = binds[0]
                    profile["capabilities"]["present_random"] = True
                    mapped.append("frame_random")
                else:
                    pending.append("random_bindings")
            unknown = len(re.findall(r"\bregister_event\b",clean))!=len(events) or "register_overlay" in clean
            if unknown:
                pending.append("unknown")
            profile["params"].update(present_elapsed_ms=clock_field or "",present_random=random_field or "",
                                     events=sorted(set(e for e,_ in events)),mapped_events=mapped,pending_events=pending)
            if profile["capabilities"]["use_resource_cloning"]:
                blockers.append("需资源克隆及视图生命周期管理")
            if profile["resource_rules"]:
                blockers.append("需验证资源升级规则及视图格式")
            assigned = {}
            for setting in profile["settings"]:
                field = setting.get("binding")
                if not field or field in SLOTS:
                    continue
                if field in assigned:
                    blockers.append("重复参数绑定 " + field)
                elif len(assigned) < 44:
                    setting["param_slot"] = assigned[field] = len(assigned)
            dynamic=frame_bindings(clean,profile["settings"])
            if dynamic and not random_field and "random_bindings" in pending and not set(dynamic).intersection(SLOTS):
                pending.remove("random_bindings")
                profile["params"]["frame_bindings"]=dynamic
                profile["capabilities"]["frame_samples"]=len(dynamic)
                mapped.append("independent_frame_samples")
            profile["params"]["layout"] = "GameHdrParams/1"
            profile["params"]["extra"] = assigned
            profile["capabilities"]["requires_reshade_callbacks"]=bool(pending)
            if pending:
                blockers.append("需回调适配 " + ", ".join(pending))
            conversion_settings=settings_with_events(profile)
            known = {r["upstream_file"] for r in profile["shaders"]}
            for src in gdir.rglob("*.hlsl"):
                rel = src.relative_to(gdir).as_posix()
                if rel not in known and re.search(r"0x[\da-fA-F]{8}", src.name):
                    blockers.append("未识别的着色器 " + rel)
            seen_hashes = set()
            for rule in profile["shaders"]:
                key = rule["stage"], rule["hash"]
                if key in seen_hashes:
                    blockers.append("重复哈希 " + rule["hash"])
                seen_hashes.add(key)
                if rule["stage"] not in ("ps","cs"):
                    blockers.append("运行时不支持 " + rule["stage"])
            def translate_one(rule):
                if rule["status"] == "converted":
                    return
                try:
                    convert(args.dxc.resolve(), gdir/rule["upstream_file"], shaders_dir/(rule["id"]+".hlsl"), rule, conversion_settings, clock_field, random_field)
                except (ValueError, OSError, subprocess.SubprocessError) as exc:
                    return rule["upstream_file"]+" · "+str(exc)
            blockers.extend(reason for reason in shader_jobs(translate_one,profile["shaders"]) if reason)
            addon = read_text(gdir/"addon.cpp")
            if addon.count("swap_chain_upgrade_targets") > len(profile["resource_rules"]):
                blockers.append("存在未覆盖的资源升级逻辑")
            if profile["capabilities"]["force_pipeline_cloning"]:
                # The runtime already creates a distinct PSO and restores the game PSO.
                # Only translate simple full tables without additional shader callbacks.
                compact = re.sub(r"\s+", "", clean)
                layout = re.findall(r"on_init_pipeline_layout\s*=\s*\[[^]]*\][^{]*\{([^{}]*)\}",clean)
                direct = (not layout or (len(layout)==1 and re.fullmatch(
                    r"return\w+->get_api\(\)==reshade::api::device_api::d3d12;",re.sub(r"\s+","",layout[0]))))
                dynamic = [r for r in profile["shaders"] if r["params_register"]>=0]
                use = ("shader::Use(fdw_reason,custom_shaders,&shader_injection);" if dynamic
                       else "shader::Use(fdw_reason,custom_shaders);")
                if (direct and compact.count("on_init_pipeline_layout")==len(layout)
                        and "custom_shaders={__ALL_CUSTOM_SHADERS}" in compact
                        and use in compact and compact.count("shader::Use(")==1
                        and "callback" not in clean.lower() and not pending
                        and not profile["capabilities"]["swapchain_upgrade"]
                        and all(r["stage"]=="ps" and r["status"]=="converted"
                                and r["params_space"]>=0 for r in dynamic)):
                    if dynamic:
                        profile["capabilities"]["graphics_cbv_required"]=True
                    profile["capabilities"]["force_pipeline_cloning"] = False
                    profile["capabilities"]["dx12_pso_clone"] = True
                else:
                    blockers.append("需管线克隆")
        compiled = 0
        if args.dxc:
            from validate_ue_replay import check_shader
            def compile_one(rule):
                target = pdir / rule["file"]
                dest = target.with_suffix(".cso")
                stage = rule["stage"]
                try:
                    if stage not in ("ps","cs"): raise ValueError("unsupported stage")
                    subprocess.run([str(args.dxc.resolve()),"-T",rule.get("auto_model",stage+"_6_0"),"-E","main","-HV","2018",
                                    *(["-enable-16bit-types"] if rule.get("auto_model","")[3:] >= "6_2" else []),
                                    "-O3","-Fo",str(dest),str(target)],check=True,timeout=60,capture_output=True)
                    check_shader(pdir.resolve(),dest.relative_to(pdir),stage)
                    rule["file"] = dest.relative_to(pdir).as_posix()
                    return None
                except (ValueError, OSError, subprocess.SubprocessError) as exc:
                    rule.update(enabled=False,status="compile-failed")
                    diagnostic = (getattr(exc,"stderr",None) or b"").decode(errors="replace")
                    detail = (" / ".join(line for line in diagnostic.splitlines() if "error:" in line) or diagnostic)[:650]
                    return rule["id"]+": "+(detail or str(exc))
            results = shader_jobs(compile_one,[r for r in profile["shaders"] if r["status"]=="converted"])
            compiled = results.count(None)
            errs.extend(reason for reason in results if reason)
        if args.auto:
            profile["api"] = "d3d12"
            blockers = list(dict.fromkeys(blockers))
            profile["notes"] = f"RenoDX {commit} · compiled {compiled}/{len(profile['shaders'])} · pending QA"
        if errs:
            profile["status"]="error"
            for rule in profile["shaders"]: rule["enabled"]=False
            if args.dxc and pdir.parent==profiles_root:
                quarantine=out_root/"quarantine"
                quarantine.mkdir(exist_ok=True)
                pdir=pdir.rename(quarantine/gid)
        (pdir / "profile.json").write_text(json.dumps(profile, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        if not (pdir / "settings.json").exists():
            (pdir / "settings.json").write_text(
                json.dumps({"schema": 1, "profile": profile["id"], "values": profile["defaults"]}, indent=2) + "\n",
                encoding="utf-8")
        total_rules = len(profile["shaders"])
        converted_rules = sum(1 for r in profile["shaders"] if r["status"] == "converted")
        shader_status = "PASS" if total_rules and converted_rules == total_rules else (
            "PARTIAL" if converted_rules else ("PENDING" if total_rules else "N/A"))
        settings_status = "PASS" if not errs else "FAIL"
        resource_status = "PASS" if all(r["old_format"] in VALID_FORMATS and r["new_format"] in VALID_FORMATS
                                        for r in profile["resource_rules"]) else "FAIL"
        callbacks_status = "REVIEW" if profile["capabilities"]["requires_reshade_callbacks"] else "N/A"
        any_fail = any_fail or bool(errs)
        row = {
            "mapped_events":profile["params"].get("mapped_events",[]), "blockers":blockers, "manual_review":bool(blockers or requires_review(profile)), "engine":profile["engine"], "compiled":compiled,
            "game": profile["title"], "id": profile["id"], "tier": profile["tier"],
            "shaders": total_rules, "converted": converted_rules, "settings": len(profile["settings"]),
            "shader_models":sorted(set(r.get("upstream_sm","") for r in profile["shaders"])),
            "proxy_shaders":bool(re.search(r"swap_chain_proxy_(?:vertex|pixel)_shader\s*=",clean if args.auto else read_text(gdir/"addon.cpp"))),
            "clone_candidates":sum(bool(r.get("clone_2d")) for r in profile["resource_rules"]),
            "resource_rules": len(profile["resource_rules"]),
            "settings_conversion": settings_status, "shader_conversion": shader_status,
            "resource_compatibility": resource_status, "custom_callbacks": callbacks_status,
            "status": "Pending QA (in-game validation)" if not errs else "ERROR: " + "; ".join(errs),
            "errors": errs,
        }
        if args.dxc and not blockers and not errs and compiled and compiled==total_rules and not requires_review(profile):
            import zipfile
            packages=out_root/"packages"
            packages.mkdir(exist_ok=True)
            with zipfile.ZipFile(packages/(gid+"-test.zip"),"w",zipfile.ZIP_DEFLATED) as z:
                for name in ["profile.json",*(s["file"] for s in profile["shaders"])]:
                    z.write(pdir/name,f"CameraFilters/Profiles/{gid}/{name}")
                z.write(upstream/"LICENSE" if (upstream/"LICENSE").is_file() else repo_root/"THIRD_PARTY/RenoDX/LICENSE",f"CameraFilters/Profiles/{gid}/LICENSE")
        report_rows.append(row)
        report_json.append(row)
        print(f"[{'OK' if not errs else 'ERR'}] {profile['id']:14s} tier={profile['tier']} "
              f"settings={len(profile['settings']):2d} shaders={total_rules:2d} (converted {converted_rules}) "
              f"resources={len(profile['resource_rules'])} callbacks={callbacks_status}")

    lines = ["# RenoDX Import Report", "", f"Upstream commit: `{commit}`", "",
             f"Generated: {datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%d %H:%M UTC')}", "",
             "| Game | id | Tier | Shaders | Settings | Resource upgrades | Shader conversion | Settings conversion | Resource compatibility | Custom callbacks | Status |",
             "|---|---|---|---:|---:|---:|---|---|---|---|---|"]
    for r in report_rows:
        lines.append(f"| {r['game']} | {r['id']} | {r['tier']} | {r['shaders']} ({r['converted']} converted) | "
                     f"{r['settings']} | {r['resource_rules']} | {r['shader_conversion']} | "
                     f"{r['settings_conversion']} | {r['resource_compatibility']} | {r['custom_callbacks']} | {r['status']} |")
    lines += ["", "Notes:",
              "- `shader_conversion` is PASS only when every upstream shader has a converted replacement HLSL under",
              "  `shaders/game_hdr/converted/<game>/`. Other games still work in **settings-only Game HDR** mode",
              "  (their RenoDX settings are mapped onto CameraFilters' present pass) until converted and verified.",
              "- `verified` is false for imported profiles: shader injection and resource upgrades stay disabled until",
              "  a profile is validated in the real game and `verified` is set to true.",
              "- Resource rules are converted from `swap_chain_upgrade_targets`; only valid DXGI format pairs are emitted."]
    report_md = args.report or str(out_root / "report.md")
    Path(report_md).write_text("\n".join(lines) + "\n", encoding="utf-8")
    (out_root / "report.json").write_text(json.dumps({"commit": commit, "games": report_json}, indent=2) + "\n",
                                          encoding="utf-8")
    (out_root / "upstream.json").write_text(json.dumps({
        "repo": "https://github.com/clshortfuse/renodx",
        "commit": commit,
        "license": "MIT",
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "games": [r["id"] for r in report_rows],
    }, indent=2) + "\n", encoding="utf-8")
    zh = ["# RenoDX 兼容性检查", "", f"上游提交 {commit}","",
          "转换和编译通过不代表已在游戏中生效。未知引擎、回调及资源克隆需人工检查。","",
          "|游戏包|引擎|着色器总数|已转换|已编译|参数|资源规则|需检查回调|结论|",
          "|---|---|---:|---:|---:|---:|---:|---|---|"]
    for r in report_rows:
        result = "错误" if r["errors"] else "待实测" if r["compiled"] and r["compiled"]==r["shaders"] and not r["manual_review"] else "待适配"
        zh.append("|"+"|".join(map(str,[r["id"],r["engine"] or "未知",r["shaders"],r["converted"],r["compiled"],r["settings"],r["resource_rules"],"是" if r["custom_callbacks"]=="REVIEW" else "否",result]))+"|")
    zh.extend(["","## 已转换的回调",""])
    labels = {"independent_frame_samples":"Independent frame samples","rounded_peak":"峰值取整","reference_white_203":"HLG 参考白","empty_present":"空帧回调","display_peak_default":"显示器峰值默认值","elapsed_ms":"逐帧计时","frame_random":"逐帧随机数"}
    for r in report_rows:
        if r["mapped_events"]:
            zh.append("- "+r["id"]+" · "+"、".join(labels[e] for e in r["mapped_events"]))
    zh.extend(["","## 需要人工处理",""])
    for r in report_rows:
        for reason in r["blockers"][:6]:
            zh.append("- "+r["id"]+" · "+reason.replace("\n"," "))
        if r["errors"]: zh.append("- "+r["id"]+" · "+" / ".join(r["errors"]))
    if args.dxc:
        zh.append("")
        zh.append("仅 packages 中的压缩包通过预编译筛选，仍需实机验证。不要将整个导入目录覆盖到游戏。")
    (out_root/"report.zh.md").write_text("\n".join(zh)+"\n",encoding="utf8")
    return 1 if any_fail else 0


if __name__ == "__main__":
    sys.exit(main())
