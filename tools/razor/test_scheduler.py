from contextlib import closing
from pathlib import Path
import sqlite3
import tempfile
import unittest

from analyze_cpu import analyze, markdown
from test_analyze import database


class SchedulerTests(unittest.TestCase):
    def report(self, mutation=''):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            with closing(sqlite3.connect(path)) as db:
                if mutation:
                    db.executescript(mutation)
                db.commit()
            return analyze(path)

    def test_clips_unions_per_core_and_separates_game_from_nonidle_processes(self):
        report = self.report()
        scheduler = report['scheduler']
        self.assertTrue(scheduler['available'])
        self.assertEqual([c['game_occupancy_percent'] for c in scheduler['cores']], [40, 10, 0, 0])
        self.assertEqual([c['recorded_nonidle_occupancy_percent'] for c in scheduler['cores']], [100, 10, 0, 0])
        thread = scheduler['threads'][0]
        self.assertEqual(thread['core_ms'], {'0': 40, '1': 10, '2': 0, '3': 0})
        self.assertEqual(thread['scheduled_ms'], 50)
        self.assertIn('Application core', markdown(report))
        self.assertIn('render (99)', markdown(report))

    def test_duplicate_intervals_and_idle_threads_do_not_inflate_occupancy_and_core_3_is_reported(self):
        report = self.report('''
            INSERT INTO Thread VALUES(3, 8, 89, 'idle', 1);
            INSERT INTO ThreadBar VALUES(1, 0, 0, 40), (1, 3, 0, 100), (3, 2, 0, 100);
        ''')
        scheduler = report['scheduler']
        # the port runs its sound mixer on core 3 (CapUnlocker): its bars are a fourth core's, not left out
        self.assertEqual([c['core'] for c in scheduler['cores']], [0, 1, 2, 3])
        self.assertEqual([c['game_occupancy_percent'] for c in scheduler['cores']], [40, 10, 0, 100])
        self.assertEqual([c['recorded_nonidle_occupancy_percent'] for c in scheduler['cores']], [100, 10, 0, 100])
        self.assertEqual(scheduler['threads'][0]['core_ms'], {'0': 40, '1': 10, '2': 0, '3': 100})
        self.assertEqual(scheduler['threads'][0]['scheduled_ms'], 150)
        self.assertIn('Core 3 ms', markdown(self.report(
            'INSERT INTO ThreadBar VALUES(1, 3, 0, 100)')))

    def test_missing_or_empty_bars_are_unknown_rather_than_zero_utilization(self):
        for mutation in ('DELETE FROM ThreadBar', 'DROP TABLE ThreadBar'):
            with self.subTest(mutation=mutation):
                report = self.report(mutation)
                self.assertFalse(report['scheduler']['available'])
                self.assertEqual(report['scheduler']['cores'], [])
                self.assertIn('unavailable', markdown(report))

    def test_idle_coverage_distinguishes_recorded_spare_time_from_missing_events(self):
        report = self.report('''
            INSERT INTO Thread VALUES(3,8,89,'idle',1);
            INSERT INTO ThreadBar VALUES(3,1,-10,50),(3,1,10,60),
                (3,2,-10,110);
        ''')
        cores = report['scheduler']['cores']
        self.assertEqual([c['recorded_idle_occupancy_percent'] for c in cores], [0,60,100,0])
        self.assertEqual([c['recorded_coverage_percent'] for c in cores], [100,70,100,0])
        self.assertEqual([c['unrecorded_percent'] for c in cores], [0,30,0,100])
        self.assertEqual([c['idle_nonidle_overlap_percent'] for c in cores], [0,0,0,0])
        self.assertIn('Recorded idle', markdown(report))

    def test_conflicting_idle_and_active_bars_are_reported_without_inflating_coverage(self):
        report = self.report('''
            INSERT INTO Thread VALUES(3,8,89,'idle',1);
            INSERT INTO ThreadBar VALUES(3,0,10,30),(3,0,10,30);
        ''')
        core = report['scheduler']['cores'][0]
        self.assertEqual(core['recorded_coverage_percent'],100)
        self.assertEqual(core['recorded_idle_occupancy_percent'],20)
        self.assertEqual(core['idle_nonidle_overlap_percent'],20)
        self.assertEqual(core['unrecorded_percent'],0)

    def test_rejects_malformed_scheduler_fields_and_orphan_intervals(self):
        for mutation in ('UPDATE ThreadBar SET Stop=Start-1',
                         'UPDATE ThreadBar SET CpuCoreId=0.5',
                         'UPDATE Thread SET IsKernelIdle=2',
                         'INSERT INTO ThreadBar VALUES(99,0,0,100)'):
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.report(mutation)


if __name__ == '__main__':
    unittest.main()
