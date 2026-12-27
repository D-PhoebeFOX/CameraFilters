"""Resolve explicit upstream Setting declarations, never execute C++ callbacks."""
import re
from collections import defaultdict
from renodx_importer import find_matching_brace
from reno_convert import parameter_slots

NUMBER=r"-?(?:\d+(?:\.\d*)?|\.\d+)[fF]?"
FIELD=r"(?:shader_injection|injectedData)\s*(?:\.|->)\s*(\w+)"


def parse_formula(block):
    if not re.search(r"\.parse\s*=",block):
        return 1.0,"linear"
    m=re.search(r"\.parse\s*=\s*\[\]\s*\(\s*float\s+value\s*\)\s*\{\s*return\s+([^;]+);\s*\}",block)
    if not m:
        return None
    expr=re.sub(r"\s+","",m[1])
    if expr=="value":
        return 1.0,"linear"
    if expr=="value==0?0.f:std::exp2(-(1.f-(value*0.01f)))":
        return 1.0,"rcas"
    part=re.fullmatch(r"value([*/])("+NUMBER+")",expr)
    if not part:
        return None
    v=float(part[2].rstrip("fF"))
    if part[1]=="/":
        return (1/v,"linear") if v else None
    return v,"linear"


def declarations(game):
    found=defaultdict(list)
    macros=defaultdict(set)
    sources=[]
    for path in sorted(game.rglob("*")):
        if path.suffix not in (".h",".hpp",".cpp",".inl"):
            continue
        text=path.read_text(encoding="utf-8-sig",errors="replace")
        text=re.sub(r"/\*.*?\*/|//[^\n]*","",text,flags=re.S)
        for alias,field in re.findall(r"(?m)^\s*#define\s+(\w+)\s+"+FIELD+r"[ \t]*$",text):
            macros[alias].add(field)
        sources.append((path,text))
    for path,text in sources:
        for start in re.finditer(r"\b(?:CreateSetting|Setting)\s*(?:\(\s*)?\{",text):
            end=find_matching_brace(text,start.end()-1)
            if end<0:
                continue
            block=text[start.end():end]
            binding=re.search(r"\.binding\s*=\s*&\s*([^,]+)",block)
            key=re.search(r'\.key\s*=\s*"([^"]+)"',block)
            if not binding or not key:
                continue
            name=binding[1].strip()
            direct=re.fullmatch(FIELD,name)
            fields={direct[1]} if direct else macros.get(name,set())
            if len(fields)!=1:
                continue
            field=next(iter(fields))
            formula=parse_formula(block)
            boolean="::BOOLEAN" in block
            values={}
            for k,default in (("min",0),("max",1 if boolean else 100),("default_value",None)):
                m=re.search(r"\."+k+r"\s*=\s*([^,]+)",block)
                if not m:
                    values[k]=default
                elif re.fullmatch(NUMBER,m[1].strip()):
                    values[k]=float(m[1].strip().rstrip("fF"))
                else:
                    values[k]=None
            if not formula or None in values.values() or not values["min"]<=values["default_value"]<=values["max"]:
                found[field].append(None)
                continue
            label=re.search(r'\.label\s*=\s*"([^"]+)"',block)
            found[field].append(dict(key=key[1],binding=field,default=values["default_value"],
                min=values["min"],max=values["max"],type="int" if boolean or "::INTEGER" in block else "float",
                label=label[1] if label else key[1],parse_scale=formula[0],formula=formula[1],
                origin=path.relative_to(game).as_posix()))
    return {k:v[0] for k,v in found.items() if len(v)==1 and v[0]}


def enrich(profile,game):
    settings=profile["settings"]
    existing=parameter_slots(settings)
    used={s.get("param_slot") for s in settings}
    dynamic=profile["params"].get("frame_bindings",{})
    used.update(dynamic.values())
    existing.update(dynamic)
    free=iter(sorted(set(range(44))-used))
    result=[]
    for field,d in sorted(declarations(game).items()):
        if field in existing or field in (profile["params"].get("present_random"),profile["params"].get("present_elapsed_ms")):
            continue
        old=[s for s in settings if s["key"].lower()==d["key"].lower()]
        if len(old)>1 or old and (old[0].get("binding") or "param_slot" in old[0]):
            continue
        slot=next(free,None)
        if slot is None:
            break
        d["param_slot"]=slot
        if old:
            d["key"]=old[0]["key"]
            old[0].update(d)
        else:
            settings.append(d)
        result.append(d)
    return result


def transform(text,settings):
    for d in settings:
        if d.get("formula")=="rcas":
            i=20+d["param_slot"]
            v=f"cfxParams[{i//4}].{'xyzw'[i%4]}"
            text=text.replace(v,f"(({v}) == 0.f ? 0.f : exp2(({v}) * 0.01f - 1.f))")
    return text
