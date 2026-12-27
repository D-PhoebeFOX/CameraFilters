"""Recover explicit per-frame RNG writes for offline compilation only."""
import re
from reno_behavior61 import strip
from reno_convert import SLOTS


def recover_random(text,p):
    code=re.sub(r"\s+","",strip(text))
    if p["params"].get("present_random") or p["params"].get("frame_bindings"):
        return None
    names=re.findall(r"random::Use\(fdw_reason,\{&shader_injection\.(\w+)\}\);",code)
    if names:
        if code.count("random::Use(")!=1 or "random::binds" in code:
            return None
    elif "register_event<reshade::addon_event::present>(OnPresent);" in code:
        prefix=("staticstd::mt19937random_generator(std::chrono::system_clock::now().time_since_epoch().count());"
                "staticautorandom_range=static_cast<float>(std::mt19937::max()-std::mt19937::min());")
        names=re.findall(r"voidOnPresent\([^)]*\)\{"+re.escape(prefix)+
                         r"shader_injection\.(\w+)=static_cast<float>\(random_generator\(\)\+std::mt19937::min\(\)\)/random_range;",code)
    if len(names)!=1 or names[0] in SLOTS or any(s.get("binding")==names[0] for s in p["settings"]):
        return None
    if len(re.findall(r"shader_injection\."+names[0]+r"=(?!=)",code))>int("random::Use(" not in code):
        return None
    return names[0]
