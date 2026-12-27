from share_feedback51 import share,sanitize
from pathlib import Path
import tempfile,zipfile,unittest
class Share(unittest.TestCase):
    report='CameraFilters 5.1.0-dev feedback-v1\nexe=Endfield.exe\nnative_candidate=endfield runtime_capture=1\ngpu=Alice vendor=4098 driver_raw=52008\nUID=123456 name=Alice\npresents=42 unknown=0 rows=1\nb000 draw 12345678 2 4 4 37\n'
    def test_export(self):
        with tempfile.TemporaryDirectory() as tmp:
            src=Path(tmp)/'Alice-765.txt'
            dst=Path(tmp)/'out.zip'
            src.write_text(self.report)
            share(src,dst)
            with zipfile.ZipFile(dst) as z:
                self.assertEqual(z.namelist(),['feedback.txt'])
                s=z.read('feedback.txt').decode()
                self.assertNotIn('Alice',s)
                self.assertNotIn('UID',s)
                self.assertIn('vendor=4098',s)
                self.assertIn('b000 draw 12345678 2 4 4 37',s)
            with self.assertRaises(FileExistsError):share(src,dst)
    def test_reject(self):
        for bad in ['log.txt',self.report+'exe=Other.exe',self.report.replace('=endfield','=other')]:
            with self.assertRaises(ValueError):sanitize(bad)
if __name__=='__main__':unittest.main()
