"""Local regression cases for untrusted feedback-v1 input."""
from pathlib import Path
import tempfile, unittest
from analyze_feedback50 import analyze, resolve_game


class Feedback(unittest.TestCase):
    def test_calls(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            game = root/'endfield'
            game.mkdir()
            (game/'sample_0x12345678.ps.hlsl').touch()
            report = ('exe=Endfield.exe\nnative_candidate=endfield runtime_capture=1\n'
                      'presents=5 unknown=1 dropped=0 rows=2\n'
                      'b000 draw 12345678 2 4 4 37\nb000 indexed 99887766 2 4 4 63\n')
            result = analyze(report, resolve_game(report, root))
            self.assertEqual(result['recorded_crc_match_fraction'], 0.37)
            self.assertEqual(result['capture']['warnings'], ['Incomplete shader coverage'])
            self.assertEqual(result['top_unknown'], [('99887766',63)])

    def test_created_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder=Path(tmp)
            (folder/'sample_0x12345678.ps.hlsl').touch()
            result=analyze('created_ps 12345678 1\nrows=1\n',folder)
            self.assertIsNone(result['recorded_crc_match_fraction'])
            self.assertEqual(result['created_only'],['12345678'])
            self.assertIn('Truncated or malformed report',result['capture']['warnings'])

    def test_unsafe(self):
        for report in ['exe=../endfield','exe=Endfield.exe\nnative_candidate=../evil',
                       'exe=Client-Win64-Shipping.exe\nnative_candidate=none']:
            with self.assertRaises(ValueError):
                resolve_game(report,Path('.'))

if __name__=='__main__':
    unittest.main()
