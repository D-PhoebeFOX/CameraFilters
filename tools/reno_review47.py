"""Reviewed source-specific rules. Changed source requires a new review."""
import hashlib


def apply(game, profile):
    def digest(name):
        path=game/name
        if not path.is_file():
            return ""
        return hashlib.sha256(path.read_bytes().replace(b"\r\n",b"\n")).hexdigest()
    settings=profile["settings"]
    used={s.get("param_slot") for s in settings}
    if game.name=="projectidiva_megamix" and 38 not in used and digest("addon.cpp")=="270eae4674cdf0b327545384db37220e54c9e5e5f63cb627223137cad97c7896":
        import re
        addon=(game/"addon.cpp").read_text(encoding="utf-8-sig")
        matches=re.findall(r"CustomShaderEntryCallback\(0x([0-9A-F]{8}),[^\n]*?OnToneMapDraw\(cmd_list, (\d+)\.f\)",addon)
        if [int(value) for _,value in matches]==list(range(10)):
            settings.append(dict(binding="callback_tonemap_isdrawn",param_slot=38))
            return dict(dx11_variant_hashes=["crc32:"+key.lower() for key,_ in matches])
    if game.name=="nfs16" and 38 not in used and digest("addon.cpp")=="7dfb903365afc7afddaef12c239578049c554ca9b0d52f2625ec5cd56488ed0f":
        settings.append(dict(binding="has_loaded_title_menu",param_slot=38))
        return dict(dx11_title_hash="crc32:314165b5")
    if game.name=="masseffectle" and 33 not in used and digest("addon.cpp")=="076308a274a140fff56d1aae9f2a6000357ff3168b6c3a0a22cc886e811023f0":
        # FxVignette template from b3ed369424f7.
        d=dict(key="FxVignette",binding="custom_vignette",default=50,min=0,max=100,
               type="float",parse_scale=.02,param_slot=33)
        settings.append(d)
        return dict(settings=[d])
    if game.name=="watchdogs" and not used.intersection({38,39}) and (
        digest("addon.cpp")=="d60b19dcd527c374ccb3ceefeed38584953c842e7cc2eee4aef9e7653a7c6d3a" and
        digest("shared.h")=="280f96975ba6de1961ce66471b89369bc75f957d784e67318d655aec02dc16c1"):
        settings.extend([dict(binding="has_loaded_title_menu",param_slot=38),
                         dict(binding="is_not_camera",param_slot=39)])
        return dict(dx11_title_hash="crc32:caaa3088",dx11_camera_hash="crc32:9fa5703c")
    if game.name=="atelierryzadx" and not used.intersection(range(33,38)) and (
        digest("addon.cpp")=="70ad4455dc6327dec8b79ced380ebd394d13a4db13a7b497ae5416acce2a46cb" and
        digest("shared.h")=="2badf7bd61ea7d8e123b65a3830506853735f8c0ffec2fc0fb9a6dd0293b4e5c"):
        # Template values checked at b3ed369424f7. The last two floats are
        # zero-initialized static members without a binding in this addon.
        rules=[]
        for i,(key,field,value,maximum,scale) in enumerate([
            ("ToneMapHueShift","tone_map_hue_shift",75,100,.01),
            ("ToneMapScaling","tone_map_per_channel",0,1,1),
            ("ColorGradeHighlightSaturation","tone_map_highlight_saturation",50,100,.02),
            ("","tone_map_working_color_space",0,0,1),
            ("","tone_map_hue_processor",0,0,1)]):
            old=next((s for s in settings if key and s["key"].lower()==key.lower()),None)
            d=dict(key=old["key"] if old else key,binding=field,default=value,min=0,max=maximum,
                   type="int" if maximum==1 else "float",parse_scale=scale,param_slot=33+i)
            if old is None:
                settings.append(d)
            else:
                old.update(d)
            rules.append(d)
        return dict(settings=rules[:3],static_zero_slots=[36,37])
    return {}
