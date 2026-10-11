import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from frame_windows import compare, read_windows


class FrameWindowsTests(unittest.TestCase):
    def test_uses_elapsed_time_and_identical_frames_instead_of_mean_fps(self):
        report = compare({2251: 8000, 2281: 10000, 2311: 9000},
                         {2251: 4000, 2281: 5000, 2341: 1}, [('title', 2251, 2341)])
        self.assertEqual(report[0]['window_ends'], [2251, 2281])
        self.assertEqual(report[0]['frames'], 60)
        self.assertEqual(report[0]['baseline_ms'], 18000)
        self.assertEqual(report[0]['candidate_ms'], 9000)
        self.assertEqual(report[0]['fps_change_percent'], 100)
        self.assertAlmostEqual(report[0]['baseline_fps'], 60 / 18)

    def test_title_only_does_not_require_later_garage(self):
        self.assertEqual(len(compare({2251: 8000}, {2251: 7000},
                                     [('title', 2251, 2341)])), 1)
        with self.assertRaisesRegex(ValueError, 'garage'):
            compare({2251: 8000}, {2251: 7000}, [('garage', 2851, 2941)])

    def test_both_log_encodings_ignore_reported_fps_and_incomplete_windows(self):
        log = ('[1000][42] INFO: frame 2221: 999 fps\n'
               '[9000][42] INFO: frame 2251: 0 fps\n'
               '[19000][42] INFO: frame 2311: 999 fps\n'
               '[28000][42] INFO: frame 2341: 0 fps\n')
        with tempfile.TemporaryDirectory() as directory:
            for encoding in ('utf-8', 'utf-16'):
                path = Path(directory) / encoding
                path.write_text(log, encoding=encoding)
                self.assertEqual(read_windows(path), {2251: 8000, 2341: 9000})

    def test_rejects_clock_reset_and_repeated_run(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'bad.log'
            path.write_text('[9000][1] INFO: frame 2221: 4 fps\n'
                            '[1000][1] INFO: frame 2251: 4 fps\n')
            with self.assertRaisesRegex(ValueError, 'nonpositive'):
                read_windows(path)
            path.write_text('[1000][1] INFO: frame 2221: 4 fps\n'
                            '[9000][1] INFO: frame 2251: 4 fps\n' * 2)
            with self.assertRaisesRegex(ValueError, 'repeated'):
                read_windows(path)

    def test_cli_writes_report_only_after_all_phases_validate(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'log.txt'
            output = Path(directory) / 'report.json'
            path.write_text('[1000][42] INFO: frame 2221: 4 fps\n'
                            '[9000][42] INFO: frame 2251: 4 fps\n')
            command = [sys.executable, str(Path(__file__).with_name('frame_windows.py')),
                       str(path), str(path), '--output', str(output)]
            failed = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertFalse(output.exists())
            passed = subprocess.run(command + ['--phase', 'title:2251:2341'],
                                    capture_output=True, text=True)
            self.assertEqual(passed.returncode, 0, passed.stderr)
            self.assertEqual(json.loads(output.read_text())[0]['frames'], 30)


if __name__ == '__main__':
    unittest.main()
