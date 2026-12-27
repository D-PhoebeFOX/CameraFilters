import json,unittest
from reno_admit71 import ROOT,select,digest
from reno_output71 import extend
from reno_convert import translate


class Admission(unittest.TestCase):
    def setUp(self):
        self.asi=ROOT/"CameraFilters.asi"
        self.folder=ROOT/"profiles/Pilots/dmc5"
        self.policy=json.loads((ROOT/"tools/pilot71.json").read_bytes())
        rule=json.loads((self.folder/"profile.json").read_bytes())["shaders"][0]
        self.row=dict(game="dmc5",shader=rule["id"],level=3,verified=False,
                      pending_fields=[],sha256=rule["tested_sha256"])
        self.report=dict(asi_sha256=digest(self.asi.read_bytes()),programs=[self.row])

    def run_gate(self):
        return select(self.report,self.asi,[self.folder],self.policy)[0]

    def test_pilot(self):
        self.assertEqual(self.run_gate(),[self.folder])
        self.policy["dmc5"]="wrong"
        self.assertFalse(self.run_gate())
        self.policy.clear()
        self.assertFalse(self.run_gate())

    def test_evidence(self):
        for change in (dict(verified=True),dict(level=1),dict(sha256="bad"),dict(pending_fields=["seed"])):
            self.report["programs"]=[dict(self.row,**change)]
            self.assertFalse(self.run_gate())
        self.report["programs"]=[self.row,self.row]
        with self.assertRaises(ValueError):
            self.run_gate()
        self.report.update(programs=[self.row],asi_sha256="old")
        with self.assertRaises(ValueError):
            self.run_gate()

    def test_encoding(self):
        src=("bool is_hdr10=current==4;shader_injection.swap_chain_encoding_color_space=is_hdr10?1.f:0.f;"
             "bool is_hdr10=setting->GetValue()==4;")
        p=dict(settings=[dict(binding="swap_chain_encoding",param_slot=2,key="Encoding")],params={},capabilities={})
        self.assertFalse(extend(src.replace("==4","==5"),p))
        self.assertFalse(extend(src.replace("1.f:0.f","0.f:1.f"),p))
        self.assertIn("encoding_from_setting",extend(src,p))
        code="cbuffer C:register(b13){ShaderInjectData shader_injection;};float a=shader_injection.swap_chain_encoding_color_space;"
        with self.assertRaises(ValueError):
            translate(code,p["settings"])
        self.assertIn("cfxParams[5].z == 4.f",translate(code,p["settings"],encoding_from_setting=True)[0])

    def test_frame_conflict(self):
        code="random::binds.push_back(&shader_injection.swap_chain_output_dither_seed);random::Use(DLL_PROCESS_ATTACH);"
        p=dict(settings=[dict(key="x",param_slot=40)],params={},capabilities={})
        self.assertFalse(extend(code,p))
        p["settings"].clear()
        self.assertFalse(extend(code+"shader_injection.swap_chain_output_dither_seed=1;",p))
        self.assertEqual(extend(code,p),["dither_seed"])


if __name__=="__main__":
    unittest.main()
