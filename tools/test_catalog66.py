import hashlib, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
from reno_catalog66 import checked, grade, index
from reno_recover66 import recover_random
from reno_settings45 import enrich


class Sweep(unittest.TestCase):
    def test_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            p=root/"probe.cso"
            h=hashlib.sha256(b"ok").hexdigest()
            with self.assertRaises(FileNotFoundError):
                checked(root,p,h)
            p.write_bytes(b"ok")
            self.assertEqual(checked(root,p,h),b"ok")
            with self.assertRaises(ValueError):
                checked(root/"elsewhere",p,h)
            p.write_bytes(b"bad")
            with self.assertRaises(ValueError):
                checked(root,p,h)

    def test_review(self):
        row=dict(game="abc",id="p",stage="ps",hash="crc32:12345678",ok=True)
        info=dict(errors=[],blockers=[],manual_review=False,custom_callbacks="N/A",resource_compatibility="PASS")
        good=grade(info,[row],True)
        for field,value in (("manual_review",True),("custom_callbacks","REVIEW"),("blockers",["proxy"]),("resource_compatibility","FAIL")):
            self.assertNotEqual(good,grade(dict(info,**{field:value}),[row],True))
        for group in ([],[row,row],[dict(row,ok=False)]):
            self.assertNotEqual(good,grade(info,group,True))
        self.assertNotEqual(good,grade(info,[row],False))
        with self.assertRaises(ValueError):
            index([row,row])

    def test_random(self):
        p=dict(params={},settings=[])
        code="random::Use(fdw_reason, {&shader_injection.custom_random});"
        self.assertEqual(recover_random(code,p),"custom_random")
        for src in (code*2,"//"+code,code+"shader_injection.custom_random=1;"):
            self.assertIsNone(recover_random(src,p))
        p["settings"]=[dict(binding="custom_random")]
        self.assertIsNone(recover_random(code,p))

    def test_slots(self):
        p=dict(params=dict(frame_bindings={"clock":0}),settings=[])
        with patch("reno_settings45.declarations",return_value={"clock":{"key":"clock"},"x":{"key":"x"}}):
            self.assertEqual(enrich(p,None),[{"key":"x","param_slot":1}])


if __name__=="__main__":
    unittest.main()
