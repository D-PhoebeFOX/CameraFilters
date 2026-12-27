"""Conservative offline translations of explicit output and settings callbacks."""
import re
from reno_behavior61 import strip


def extend(text,p):
    code=re.sub(r"\s+","",strip(text))
    params,cap,settings=p["params"],p["capabilities"],p["settings"]
    used={s.get("param_slot") for s in settings}
    fields={s.get("binding") for s in settings}
    used.update(params.get("frame_bindings",{}).values())
    mapped=[]
    encoding="swap_chain_encoding_color_space"
    writes=re.findall(r"shader_injection\."+encoding+r"=(?!=)([^;]+);",code)
    options=[s for s in settings if s.get("binding")=="swap_chain_encoding"]
    if (len(options)==1 and "param_slot" in options[0] and options[0].get("parse_scale",1)==1
        and encoding not in fields and writes and all(x in ("(is_hdr10?1.f:0.f)","is_hdr10?1.f:0.f") for x in writes)
        and "boolis_hdr10=current==4;shader_injection."+encoding+"=" in code
        and re.findall(r"boolis_hdr10=([^;]+);",code)==["current==4","setting->GetValue()==4"]):
        params["encoding_from_setting"]=True
        mapped.append("encoding_from_setting")
    preset="swap_chain_output_preset"
    if (43 not in used and preset not in fields and
        re.findall(r"shader_injection\."+preset+r"=(?!=)([^;]+);",code)==["0.f","2.f","1.f"]
        and "if(output_mode==0.f){if(is_10bit)" in code
        and "color_space::hdr10_st2084;}shader_injection."+preset+"=1.f;" in code):
        cap["hdr_output_preset"]=True
        params.setdefault("frame_bindings",{})[preset]=43
        mapped.append("hdr_output_preset")
    seed="swap_chain_output_dither_seed"
    if (seed in code and seed not in fields and not params.get("present_random")
        and not cap.get("frame_samples") and 40 not in used
        and code.count("random::binds.push_back(&shader_injection."+seed+");")==1
        and code.count("random::Use(DLL_PROCESS_ATTACH);")==1
        and not re.search(r"shader_injection\."+seed+r"=(?!=)",code)):
        params.setdefault("frame_bindings",{})[seed]=40
        cap["frame_samples"]=1
        mapped.append("dither_seed")
    if (cap.get("hdr_output_preset") and "custom_random" not in fields
        and not params.get("present_random") and not cap.get("present_random")
        and code.count("random::binds.push_back(&shader_injection.custom_random);")==1
        and code.count("random::Use(DLL_PROCESS_ATTACH);")==1
        and not re.search(r"shader_injection\.custom_random=(?!=)",code)):
        params["present_random"]="custom_random"
        cap["present_random"]=True
        mapped.append("custom_random")
    field="tone_map_highlight_saturation"
    if (field not in fields and not any(s["key"].lower()=="colorgradehighlightsaturation" for s in settings)
        and 'CreateDefault50PercentSetting({.key="ColorGradeHighlightSaturation",.binding=&shader_injection.'+field+',.default_value=50.f,' in code
        and re.search(r"CreateDefault50PercentSetting\(const[^()]+\)\{.{0,300}?new_setting->parse=\[\]\(floatvalue\)\{returnvalue\*0\.02f;\};returnnew_setting;\}",code)):
        slot=next((v for v in range(37) if v not in used),None)
        if slot is not None:
            settings.append(dict(key="colorGradeHighlightSaturation",label="Highlight Saturation",type="float",
                binding=field,param_slot=slot,default=50,min=0,max=100,parse_scale=.02))
            mapped.append(field)
            used.add(slot)
            if ("new_setting->default_value=50.f;" in code and
                'CreateDefault50PercentSetting({.key="FxGrainStrength",.binding=&shader_injection.custom_grain_strength,.label=' in code and
                'CreateMultiLabelSetting({.key="FxGrainType",.binding=&shader_injection.custom_grain_type,.default_value=0.f,' in code and
                '.labels={"Vanilla(DitheringNoise)","Perceptual"}' in code and
                "new_setting->value_type=renodx::utils::settings::SettingValueType::INTEGER;returnnew_setting;" in code):
                for k,b,label in (("FxGrainType","custom_grain_type","Grain Type"),("FxGrainStrength","custom_grain_strength","Grain Strength")):
                    free=next((v for v in range(37) if v not in used),None)
                    if free is None or b in fields or any(x["key"].lower()==k.lower() for x in settings):
                        continue
                    binary=k=="FxGrainType"
                    settings.append(dict(key=k,label=label,type="int" if binary else "float",binding=b,
                        param_slot=free,default=0 if binary else 50,min=0,max=1 if binary else 100,
                        parse_scale=1 if binary else .02))
                    mapped.append(b)
                    used.add(free)
    params["callbacks71"]=mapped
    return mapped
