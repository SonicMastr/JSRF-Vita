from contextlib import closing
import sqlite3
import unittest

from analyze_cpu import marker_report, marker_markdown


class MarkerTests(unittest.TestCase):
    def report(self, mutation=''):
        with closing(sqlite3.connect(':memory:')) as db:
            db.row_factory = sqlite3.Row
            db.executescript('''
                CREATE TABLE Thread(ProcessThreadId, ProcessId, ThreadId, ThreadName, IsKernelIdle);
                INSERT INTO Thread VALUES(1,7,11,'renderer',0),(2,8,12,'other process',0);
                CREATE TABLE ObjectType(ObjectTypeId,ObjectTypeName);
                INSERT INTO ObjectType VALUES(3,'Thread'),(4,'Fiber');
                CREATE TABLE UserMarkerBar(Start,Stop,UserMarkerName,ScheduledObjectTypeId,ScheduledObjectId);
                INSERT INTO UserMarkerBar VALUES(10,70,'frame execute',3,1),(40,90,'frame execute',3,1),
                    (0,100,'foreign marker',3,2),(0,100,'fiber marker',4,99),
                    (-10,10,'partial scope',3,1),(0,1,'<RazorDummyMarker>',3,1);
            ''')
            if mutation:
                db.executescript(mutation)
            return marker_report(db,7,100,1000)

    def test_reports_complete_call_wall_time_and_union_without_claiming_cpu_cost(self):
        report = self.report()
        self.assertTrue(report['available'])
        scope = report['scopes'][0]
        self.assertEqual(scope['name'],'frame execute')
        self.assertEqual(scope['thread'],'renderer')
        self.assertEqual(scope['complete_calls'],2)
        self.assertEqual(scope['sum_call_wall_ms'],110)
        self.assertEqual(scope['union_wall_ms'],80)
        self.assertEqual(scope['mean_call_wall_ms'],55)
        self.assertEqual(scope['max_call_wall_ms'],60)
        self.assertEqual(report['partial_bars_excluded'],1)
        self.assertEqual(report['unsupported_owner_bars'],1)
        self.assertIn('inclusive wall',marker_markdown(report)[-1])
        self.assertIn('frame execute','\n'.join(marker_markdown(report)))

    def test_missing_and_empty_markers_are_unavailable(self):
        for change in ['DROP TABLE UserMarkerBar','DELETE FROM UserMarkerBar',
                       'DROP TABLE ObjectType','DROP TABLE Thread']:
            with self.subTest(change=change):
                report=self.report(change)
                self.assertFalse(report['available'])
                self.assertEqual(report['scopes'],[])
                self.assertIn('unavailable','\n'.join(marker_markdown(report)))

    def test_partial_only_means_complete_call_duration_unknown(self):
        report=self.report("DELETE FROM UserMarkerBar WHERE UserMarkerName != 'partial scope'")
        self.assertTrue(report['available'])
        self.assertEqual(report['scopes'],[])
        self.assertEqual(report['partial_bars_excluded'],1)
        self.assertIn('No complete','\n'.join(marker_markdown(report)))

    def test_rejects_invalid_intervals_owners_and_units(self):
        for change in ['UPDATE UserMarkerBar SET Stop=Start-1',
                       'UPDATE UserMarkerBar SET Start=0.5',
                       'UPDATE UserMarkerBar SET ScheduledObjectId=99 WHERE ScheduledObjectTypeId=3',
                       'UPDATE UserMarkerBar SET UserMarkerName=NULL',
                       "INSERT INTO ObjectType VALUES(5,'Thread')"]:
            with self.subTest(change=change),self.assertRaises(ValueError):
                self.report(change)

    def test_keeps_parallel_thread_scopes_separate(self):
        report=self.report('''
            INSERT INTO Thread VALUES(3,7,13,'worker',0);
            INSERT INTO UserMarkerBar VALUES(10,70,'frame execute',3,3);
        ''')
        self.assertEqual(len(report['scopes']),2)
        self.assertEqual({s['thread']:s['union_wall_ms'] for s in report['scopes']},
                         {'renderer':80,'worker':60})

    def test_scheduled_overlap_unions_duplicates_and_migration_without_inflating_calls(self):
        report=self.report('''
            CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop);
            INSERT INTO ThreadBar VALUES(1,0,-10,20),(1,0,50,70),(1,0,50,70),
                (1,1,60,80),(1,3,0,100),(2,2,0,100);
        ''')
        scope=report['scopes'][0]
        overlap=scope['recorded_scheduled_overlap']
        self.assertTrue(overlap['available'])
        # the bar on core 3 counts: the union of the thread's bars covers both calls
        self.assertEqual(overlap['sum_call_ms'],110)
        self.assertEqual(overlap['union_ms'],80)
        self.assertEqual(overlap['mean_call_ms'],55)
        self.assertIn('recorded scheduled', '\n'.join(marker_markdown(report)).lower())

    def test_missing_owner_schedule_is_unknown_and_parallel_owners_are_separate(self):
        self.assertFalse(self.report()['scopes'][0]['recorded_scheduled_overlap']['available'])
        report=self.report('''
            INSERT INTO Thread VALUES(3,7,13,'worker',0);
            INSERT INTO UserMarkerBar VALUES(10,70,'frame execute',3,3);
            CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop);
            INSERT INTO ThreadBar VALUES(1,0,0,20),(3,2,20,50);
        ''')
        overlaps={s['thread']:s['recorded_scheduled_overlap'] for s in report['scopes']}
        self.assertEqual(overlaps['renderer']['union_ms'],10)
        self.assertEqual(overlaps['worker']['union_ms'],30)
        report=self.report('''
            CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop);
            INSERT INTO ThreadBar VALUES(2,2,0,100);
        ''')
        self.assertFalse(report['scopes'][0]['recorded_scheduled_overlap']['available'])

    def test_marker_schedule_rejects_malformed_data_instead_of_guessing_cost(self):
        for row in ['(99,0,0,100)','(1,4,0,100)','(1,0,50,20)','(1,0,0.5,100)']:
            with self.subTest(row=row), self.assertRaises(ValueError):
                self.report('CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop);'
                            'INSERT INTO ThreadBar VALUES'+row+';')


if __name__=='__main__':
    unittest.main()
