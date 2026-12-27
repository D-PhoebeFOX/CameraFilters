from tempfile import TemporaryDirectory
from pathlib import Path
from reno_settings45 import enrich, parse_formula, transform


def test():
    assert parse_formula(".parse=[](float value){return value/100.f;}")==(.01,"linear")
    assert parse_formula(".parse=[](float value){return value/0.f;}") is None
    assert parse_formula(".parse=[](float value){return callback(value);}") is None
    assert parse_formula(".parse=[](float value){return value==0?0.f:std::exp2(-(1.f-(value*0.01f)));}")== (1,"rcas")
    with TemporaryDirectory() as td:
        root=Path(td)
        (root/"defs.h").write_text("#define BLOOM shader_injection.custom_bloom\n")
        (root/"addon.cpp").write_text("""
        Setting{.key="Bloom", .binding=&BLOOM, .default_value=50.f, .max=100.f,
                .parse=[](float value){return value*0.02f;},};
        Setting{.key="Bad",.binding=&shader_injection->unknown,.default_value=ReadConfig(),};
        """)
        p=dict(settings=[dict(key="Existing",param_slot=0,binding="existing")],params={})
        result=enrich(p,root)
        assert len(result)==1 and result[0]["param_slot"]==1 and result[0]["parse_scale"]==.02
        assert enrich(p,root)==[]
        assert "exp2" in transform("cfxParams[5].y",[dict(formula="rcas",param_slot=1)])
    print("settings45 PASS")


if __name__=="__main__":
    test()
