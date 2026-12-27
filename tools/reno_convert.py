"""Translate the supported subset of RenoDX injection ABI to CameraFilters DX12."""
import re
import subprocess
import tempfile
from pathlib import Path

# Ordered exactly like GameHdrParams. Never assume upstream field offsets match.
FIELDS = (
    "tone_map_peak_nits peak_white_nits", "tone_map_game_nits diffuse_white_nits",
    "tone_map_ui_nits graphics_white_nits", "tone_map_hue_correction",
    "color_grade_contrast tone_map_contrast", "color_grade_saturation tone_map_saturation",
    "color_grade_exposure tone_map_exposure", "tone_map_type",
    "color_grade_highlights tone_map_highlights", "color_grade_shadows tone_map_shadows",
    "color_grade_blowout tone_map_blowout", "color_grade_flare tone_map_flare",
    "tone_map_gamma_correction gamma_correction", "paper_white_nits",
    "color_grade_lut_strength lut_strength",
)
SLOTS = {key: i for i, names in enumerate(FIELDS) for key in names.split()}
BUFFER = re.compile(
    r"\bcbuffer\s+\w+\s*:\s*register\s*\(\s*b(\d+)(?:\s*,\s*space\s*(\d+))?\s*\)"
    r"\s*\{\s*ShaderInjectData\s+shader_injection\s*(?::\s*packoffset\s*\(c0\))?\s*;\s*\}\s*;?")


def parameter_slots(settings):
    slots = dict(SLOTS)
    for d in settings:
        field = d.get("binding")
        if field and "param_slot" in d:
            slots[field] = 20 + d["param_slot"]
    return slots


def translate(text, settings=(), clock_field=None, random_field=None, encoding_from_setting=False):
    slots = parameter_slots(settings)
    if clock_field:
        slots[clock_field] = 18
    if random_field:
        slots[random_field] = 19
    text = re.sub(r"(?m)^\s*#(?:line\s+|\s*\d+).*?$", "", text)
    # A legacy FLT_MAX macro can expand after a qualified namespace prefix.
    text = text.replace("renodx::math::asfloat(0x7F7FFFFF)", "asfloat(0x7F7FFFFF)")
    if re.search(r"\bShaderInjectData\s+injectedData\b",text):
        if re.search(r"\bshader_injection\b",text):
            raise ValueError("存在冲突的注入变量")
        text = re.sub(r"\binjectedData\b","shader_injection",text)
    matches = list(BUFFER.finditer(text))
    if not matches and re.search(r"\bShaderInjectData\s+\w+\s*[:;]|\bConstantBuffer\s*<\s*ShaderInjectData",text):
        raise ValueError("不支持的上游参数布局")
    if not matches and not re.search(r"\bshader_injection\b", text):
        return text, -1, 0, []
    if len(matches) != 1:
        raise ValueError("无法识别注入缓冲区")
    m = matches[0]
    reg, space = int(m[1]), int(m[2] or 0)
    declaration = f"cbuffer GameHdrParams : register(b{reg}, space{space}) {{ float4 cfxParams[16]; }};"
    text = text[:m.start()] + declaration + "\n" + text[m.end():]
    ref = re.compile(r"\bshader_injection\s*\.\s*(\w+)")
    keys = sorted(set(ref.findall(text)))
    derived = "swap_chain_encoding_color_space"
    if encoding_from_setting and "swap_chain_encoding" in slots and derived not in slots:
        slots[derived]=slots["swap_chain_encoding"]
    else:
        encoding_from_setting=False
    missing = sorted(set(keys).difference(slots))
    if missing:
        raise ValueError("未映射参数 " + ", ".join(missing))
    def bind(match):
        slot = slots[match[1]]
        value=f"cfxParams[{slot//4}].{'xyzw'[slot%4]}"
        return f"({value} == 4.f ? 1.f : 0.f)" if encoding_from_setting and match[1]==derived else value
    text = ref.sub(bind, text)
    if re.search(r"\bshader_injection\b", text):
        raise ValueError("不支持整体结构体传递")
    return text, reg, space, keys


def convert(dxc, source, target, rule, settings, clock_field=None, random_field=None, encoding_from_setting=False):
    if rule["stage"] not in ("ps", "cs") or not re.fullmatch("[45]_[01]|6_[0-8]", rule["upstream_sm"]):
        raise ValueError("仅支持 SM4/5/6 像素和计算着色器")
    # Lift legacy HLSL source to DXIL for DX12, never relabel DXBC bytecode.
    model = rule["stage"] + "_" + max("6_0",rule["upstream_sm"])
    options = ["-enable-16bit-types"] if model[3:] >= "6_2" else []
    with tempfile.TemporaryDirectory() as tmp:
        pp = Path(tmp)/"source.i"
        run = subprocess.run([dxc, "-T", model, "-HV", "2018", *options, "-P", "-Fi", pp, source],
                             capture_output=True, timeout=60)
        if run.returncode:
            raise ValueError("预处理失败 " + run.stderr.decode(errors="replace")[-350:])
        data, reg, space, keys = translate(pp.read_text(encoding="utf-8-sig"), settings, clock_field, random_field, encoding_from_setting)
    target.parent.mkdir(exist_ok=True)
    target.write_text(data, encoding="utf8")
    rule.update(params_register=reg, params_space=space, status="converted", enabled=True,
                file="shaders/"+target.name, mapped_fields=keys, auto_model=model)


def engine_hint(game, addon, shared):
    text = (addon + "\n" + shared + "\n" + "\n".join(
        f.relative_to(game).as_posix() for f in game.rglob("*.hlsl"))).lower()
    for f in game.rglob("*.hlsl"):
        with f.open("rb") as stream:
            snippet = stream.read(16384).decode(errors="ignore").lower()
        if re.search(r"\bunity_(?:matrix|world|fog)|unityperdraw|unitypermaterial|unityengine",snippet):
            text += " unityplayer"
        if re.search(r"unrealengine/|view_preexposure|view_buffersizeandinvsize|view_worldtoclip|view_viewsizeandinvsize|unreal_engine|unreal engine|view_translatedworldtoclip|view_screenpositionscalebias|fviewuniformshaderparameters",snippet):
            text += " unrealengine"
    patterns = [
        ("Unreal Engine", r"unrealengine|unreal.engine|ue[45]game|win64-shipping|/ue[45]/|unreal_engine"),
        ("Unity", r"unityengine|unityplayer|unityperdraw|unitypermaterial|unity/|unity_"),
        ("RE Engine", r"re_engine|reengine/"),
        ("REDengine", r"redengine"),
    ]
    if "lutbuilder" in text and ("tonemap" in text or "composite_hdr" in text):
        text += " unrealengine"
    hits = [name for name, pattern in patterns if re.search(pattern, text)]
    return hits[0] if len(hits) == 1 else ""
