from reno_events46 import detect

p=dict(settings=[],params={})
src="""
    // random::binds.push_back(&shader_injection.ignore);
    random::Use(fdw_reason, {&shader_injection.a,&shader_injection.b,&shader_injection.c});
    shader_injection.swap_chain_encoding_color_space = (is_hdr10 ? 1.f : 0.f);
"""
assert detect(src,p)==dict(a=40,b=41,c=42,swap_chain_encoding_color_space=43)
assert detect(src.replace("1.f : 0.f","0.f : 1.f"),p)==dict(a=40,b=41,c=42)
assert not detect(src,dict(settings=[dict(param_slot=41)],params={}))
assert not detect("shader_injection.has_loaded_title_menu = true;",p)
assert detect("random::binds.push_back(&shader_injection.seed); random::Use(fdw_reason);",p)==dict(seed=40)
print("events46 PASS")
