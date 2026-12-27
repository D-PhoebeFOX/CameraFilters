"""Small, declarative RenoDX callback translations. Never execute C++ input."""
import re


def strip(text):
    return re.sub(r"//[^\n]*|/\*.*?\*/","",text,flags=re.S)


def frame_bindings(clean,settings):
    fields=re.findall(r"\brandom::binds\.push_back\s*\(\s*&shader_injection\.(\w+)\s*\)\s*;",clean)
    used={d.get("param_slot") for d in settings}
    if (not 2<=len(fields)<=3 or len(fields)!=len(set(fields)) or
        len(re.findall(r"\brandom::binds\b",clean))!=len(fields) or
        len(re.findall(r"\brandom::Use\s*\(",clean))!=1 or
        not re.search(r"\brandom::Use\s*\(\s*fdw_reason\s*\)\s*;",clean) or
        any(s.get("binding") in fields for s in settings) or
        any(i in used for i in range(40,40+len(fields)))):
        return {}
    if any(re.search(r"\bshader_injection\."+re.escape(k)+r"\s*=(?!=)",clean) for k in fields):
        return {}
    return {name:40+i for i,name in enumerate(fields)}


def marker_bindings(source,settings):
    clean=strip(source)
    slots={d.get("param_slot") for d in settings}
    bound={d.get("binding") for d in settings}
    found={}
    for m in re.finditer(r"\bbool\s+(\w+)\s*\(\s*reshade::api::command_list\s*\*\s*\w*\s*\)\s*\{\s*"
                         r"shader_injection\.(\w+)\s*=\s*(?:1\.f|true)\s*;\s*return\s+true\s*;\s*\}",clean):
        fn,field=m.groups()
        if field in bound:
            continue
        hashes=re.findall(r"\bCustomShaderEntryCallback\(\s*0x([a-fA-F0-9]{8})\s*,\s*"+fn+r"\s*\)",clean)
        hashes+=re.findall(r"\{\s*0x([a-fA-F0-9]{8})\s*,\s*\{\s*\.crc32\s*=\s*0x\1\s*,\s*\.on_draw\s*=\s*"+fn+r"\s*\}\s*\}",clean)
        if len(hashes)!=1:
            continue
        writes=re.findall(r"\bshader_injection\."+field+r"\s*=(?!=)\s*([^;]+);",clean)
        if field in ("hasLoadedTitleMenu","has_loaded_title_menu") and len(writes)==1:
            slot,kind=38,"title"
        elif (field in ("fxVideoActive","custom_video_has_drawn") and len(writes)==2 and
              re.search(r"\bregister_event\s*<reshade::addon_event::present>\s*\(\s*OnPresent\s*\)",clean) and
              re.search(r"void\s+OnPresent\s*\([^)]*\)\s*\{[^{}]*?shader_injection\."+field+r"\s*=\s*0\.f\s*;",clean)):
            slot,kind=37,"video"
        else:
            continue
        if slot not in slots:
            found[field]=dict(slot=slot,capability="dx11_"+kind+"_hash",hash="crc32:"+hashes[0].lower())
            slots.add(slot)
    return found


def settings_with_events(profile):
    fields=profile["params"].get("frame_bindings",{})
    return profile["settings"]+[dict(binding=k,param_slot=v) for k,v in fields.items()]
