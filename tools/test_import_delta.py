"""Regression checks for isolated imports, shared changes and preserved user values."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
import renodx_importer as importer


class Delta(unittest.TestCase):
    def test_delta(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            source = base / "repo"
            source.mkdir()

            def git(*args):
                return subprocess.check_output(["git", "-C", str(source), *args], text=True).strip()

            def commit():
                git("add", "src")
                git("-c", "user.email=test@example.invalid", "-c", "user.name=test", "commit", "-qm", "fixture")
                return git("rev-parse", "HEAD")

            def stage(parent, folder):
                path = base / folder
                self.assertEqual(importer.main(["--upstream", str(source), "--since", parent,
                                                "--out", str(path)]), 0)
                return json.loads((path / "delta.json").read_text())

            git("init", "-q")
            for game in ("absolum", "tempopo"):
                file = source / "src/games" / game / "addon.cpp"
                file.parent.mkdir(parents=True)
                file.write_text("// initial")
            first = commit()
            file.write_text("// modified")
            second = commit()
            self.assertEqual(stage(first, "single")["games"], ["tempopo"])
            self.assertFalse(stage(second, "none")["games"])
            (source / "src/common.h").write_text("// shared")
            third = commit()
            self.assertEqual(stage(second, "shared")["games"], ["absolum", "tempopo"])
            file.unlink()
            commit()
            self.assertEqual(stage(third, "delete")["removed_or_manual_review"], ["tempopo"])
            file.write_text("// restored")
            settings = base / "single/Profiles/tempopo/settings.json"
            settings.write_text('{"custom":42}')
            importer.main(["--upstream", str(source), "--out", str(base / "single"), "--games", "tempopo"])
            self.assertEqual(json.loads(settings.read_text()), {"custom": 42})
            copies = list((base/"single/rollback").glob("*/tempopo/settings.json"))
            self.assertEqual(len(copies),1)
            self.assertEqual(copies[0].read_bytes(),settings.read_bytes())


if __name__ == "__main__":
    unittest.main()
