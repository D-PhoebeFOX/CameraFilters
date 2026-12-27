"""Match supported RenoDX event idioms. Never execute source callbacks."""
import re


def detect(text, profile):
    text=re.sub(r"/\*.*?\*/|//[^\n]*","",text,flags=re.S)
    used={s.get("param_slot") for s in profile["settings"]}
    if used.intersection(range(40,44)):
        return {}
    fields={}
    binds=[]
    if re.search(r"random::Use\s*\(\s*fdw_reason\s*\)",text):
        binds.extend(re.findall(r"random::binds\.push_back\s*\(\s*&shader_injection\.(\w+)\s*\)",text))
    for group in re.findall(r"random::Use\s*\(\s*fdw_reason\s*,\s*\{([^{}]*)\}\s*\)",text):
        binds.extend(re.findall(r"&shader_injection\.(\w+)",group))
    if re.search(r"register_event<reshade::addon_event::present>\(OnPresent\)",text):
        binds.extend(re.findall(r"shader_injection\.(\w+)\s*=\s*static_cast<float>\(random_generator\(\)\s*\+\s*std::mt19937::min\(\)\)\s*/\s*random_range\s*;",text))
    for name in dict.fromkeys(binds):
        if len(fields)<3 and name!=profile["params"].get("present_random"):
            fields[name]=40+len(fields)
    color=re.findall(r"shader_injection\.swap_chain_encoding_color_space\s*=\s*([^;]+);",text)
    if color and all(re.sub(r"[\s()]","",v)=="is_hdr10?1.f:0.f" for v in color):
        fields["swap_chain_encoding_color_space"]=43
    known={s.get("binding") for s in profile["settings"] if "param_slot" in s}
    return {k:v for k,v in fields.items() if k not in known}

def review(source,dest):
    """Index remaining callback assignments for manual review, without enabling them."""
    import json
    from collections import defaultdict
    pending=defaultdict(set)
    for row in json.loads((dest/"audit.json").read_bytes()):
        if row.get("unresolved"):
            pending[row["game"]].update(row["unresolved"])
    result={}
    for game,fields in sorted(pending.items()):
        if not re.fullmatch(r"[\w-]+",game):
            raise ValueError("invalid game")
        path=source/"src/games"/game/"addon.cpp"
        text=path.read_text(encoding="utf-8-sig",errors="replace") if path.exists() else ""
        text=re.sub(r"/\*.*?\*/|//[^\n]*",lambda m:"\n"*m[0].count("\n"),text,flags=re.S)
        callbacks=re.findall(r"\bregister_event\s*<[^>]*::(\w+)>\s*\(\s*&?([\w:]+)\s*\)",text)
        writes={k:[] for k in sorted(fields)}
        for m in re.finditer(r"\b(?:shader_injection|injectedData)\s*(?:\.|->)\s*(\w+)\s*=(?!=)\s*([^;]+);",text):
            if m[1] in writes:
                writes[m[1]].append(dict(line=text.count("\n",0,m.start())+1,expression=m[2].strip()[:200]))
        result[game]=dict(callbacks=callbacks,assignments=writes,verified=False)
    (dest/"callbacks46.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding="utf8")
    print("review",len(result),"games",sum(len(v["callbacks"]) for v in result.values()),"callbacks")


if __name__=="__main__":
    from pathlib import Path
    import sys
    review(*map(Path,sys.argv[1:]))
