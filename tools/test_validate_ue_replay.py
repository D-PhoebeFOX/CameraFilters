import json
import shutil
import tempfile
import unittest
from pathlib import Path
from validate_ue_replay import validate


class Preflight(unittest.TestCase):
    def test_grid_capture_set(self):
        src = Path(__file__).resolve().parents[1] / "profiles/Profiles/ue_waves"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "profile"
            shutil.copytree(src, root)
            self.assertEqual(validate(root), 6)
            variant = root / "shaders/replay_3338FA89_ps.cso"
            variant.write_bytes((root / "shaders/replay_436CE001_cs.cso").read_bytes())
            with self.assertRaisesRegex(ValueError, "Wrong or missing ps"):
                validate(root)
            variant.unlink()
            with self.assertRaises(FileNotFoundError):
                validate(root)

    def test_variant_layout(self):
        src = Path(__file__).resolve().parents[1] / "profiles/Profiles/ue_nte"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "profile"
            shutil.copytree(src, root)
            self.assertEqual(validate(root), 94)
            variant = root / "shaders/replay_8C21FCA8_ps.cso"
            variant.write_bytes((root / "shaders/8C21FCA8.cso").read_bytes())
            with self.assertRaisesRegex(ValueError, "Different replay capture layout"):
                validate(root)

    def test_bad_packages(self):
        src = Path(__file__).resolve().parents[1] / "profiles/Profiles/silverpalace"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "profile"
            shutil.copytree(src, root)
            manifest = root / "profile.json"
            original = manifest.read_bytes()
            self.assertEqual(validate(root), 95)
            for field, value in (("replay_size", 48), ("ue_version", "5.5"), ("replay_crc32", "../wrong"),
                                 ("replay_crc32", "00000000")):
                with self.subTest(field=field, value=value):
                    p = json.loads(original)
                    p["capabilities"][field] = value
                    manifest.write_text(json.dumps(p))
                    with self.assertRaises(ValueError):
                        validate(root)
            manifest.write_bytes(original)
            ps = root / "shaders/replay_24132875_ps.cso"
            cs = root / "shaders/replay_24132875_cs.cso"
            for data in (ps.read_bytes(), cs.read_bytes()[:-1], b"DXBC"):
                cs.write_bytes(data)
                with self.assertRaises(ValueError):
                    validate(root)


if __name__ == "__main__":
    unittest.main()
