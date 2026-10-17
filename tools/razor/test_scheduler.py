from contextlib import closing
from pathlib import Path
import sqlite3
import tempfile
import unittest

from analyze_cpu import analyze, markdown
from analyze_pft import analyze as analyze_pft, markdown as pft_markdown
from test_analyze import database
from test_pft import database as pft_database


class SchedulerTests(unittest.TestCase):
    def report(self, mutation='', pft=False):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            (pft_database if pft else database)(path)
            with closing(sqlite3.connect(path)) as db:
                if mutation:
                    db.executescript(mutation)
                db.commit()
            return (analyze_pft if pft else analyze)(path)

    def test_clips_unions_per_core_and_separates_game_from_nonidle_processes(self):
        report = self.report()
        scheduler = report['scheduler']
        self.assertTrue(scheduler['available'])
        self.assertEqual([c['game_occupancy_percent'] for c in scheduler['cores']], [40, 10, 0])
        self.assertEqual([c['recorded_nonidle_occupancy_percent'] for c in scheduler['cores']], [100, 10, 0])
        thread = scheduler['threads'][0]
        self.assertEqual(thread['core_ms'], {'0': 40, '1': 10, '2': 0})
        self.assertEqual(thread['scheduled_ms'], 50)
        self.assertIn('Application core', markdown(report))
        self.assertIn('render (99)', markdown(report))

    def test_duplicate_intervals_idle_threads_and_reserved_core_do_not_inflate_occupancy(self):
        report = self.report('''
            INSERT INTO Thread VALUES(3, 8, 89, 'idle', 1);
            INSERT INTO ThreadBar VALUES(1, 0, 0, 40), (1, 3, 0, 100), (3, 2, 0, 100);
        ''')
        scheduler = report['scheduler']
        self.assertEqual(scheduler['ignored_core_bars'], 1)
        self.assertEqual([c['game_occupancy_percent'] for c in scheduler['cores']], [40, 10, 0])
        self.assertEqual([c['recorded_nonidle_occupancy_percent'] for c in scheduler['cores']], [100, 10, 0])
        self.assertEqual(scheduler['threads'][0]['scheduled_ms'], 50)

    def test_missing_or_empty_bars_are_unknown_rather_than_zero_utilization(self):
        for mutation in ('DELETE FROM ThreadBar', 'DROP TABLE ThreadBar'):
            with self.subTest(mutation=mutation):
                report = self.report(mutation)
                self.assertFalse(report['scheduler']['available'])
                self.assertEqual(report['scheduler']['cores'], [])
                self.assertIn('unavailable', markdown(report))
        self.assertFalse(self.report(pft=True)['scheduler']['available'])

    def test_idle_coverage_distinguishes_recorded_spare_time_from_missing_events(self):
        report = self.report('''
            INSERT INTO Thread VALUES(3,8,89,'idle',1);
            INSERT INTO ThreadBar VALUES(3,1,-10,50),(3,1,10,60),
                (3,2,-10,110);
        ''')
        cores = report['scheduler']['cores']
        self.assertEqual([c['recorded_idle_occupancy_percent'] for c in cores], [0,60,100])
        self.assertEqual([c['recorded_coverage_percent'] for c in cores], [100,70,100])
        self.assertEqual([c['unrecorded_percent'] for c in cores], [0,30,0])
        self.assertEqual([c['idle_nonidle_overlap_percent'] for c in cores], [0,0,0])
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

    def test_pft_reports_scheduler_independently_from_nested_function_costs(self):
        report = self.report('''
            CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop,StartThreadIncidentPriority);
            INSERT INTO ThreadBar VALUES(1,0,-100,33300000,160),
                (1,0,16650000,49950000,160),(1,2,33300000,66600000,161),
                (2,1,0,66600000,64);
        ''', pft=True)
        scheduler = report['scheduler']
        self.assertEqual([c['game_occupancy_percent'] for c in scheduler['cores']], [75, 0, 50])
        self.assertEqual([c['recorded_nonidle_occupancy_percent'] for c in scheduler['cores']], [75, 100, 50])
        self.assertEqual(scheduler['threads'][0]['observed_priorities'], [160, 161])
        self.assertEqual(scheduler['threads'][0]['scheduled_ms'], 250)
        self.assertEqual(report['named_timed_function_records'], 3)
        self.assertIn('Application core', pft_markdown(report))


if __name__ == '__main__':
    unittest.main()
