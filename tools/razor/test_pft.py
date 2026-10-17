from contextlib import closing
import hashlib
from pathlib import Path
import sqlite3
import tempfile
import unittest

from analyze_pft import analyze, markdown


def database(path):
    with closing(sqlite3.connect(path)) as db:
        db.executescript('''
        CREATE TABLE CpuCapture(ExportSchemaVersion, ClockRate, CaptureLength, GameProcessId);
        INSERT INTO CpuCapture VALUES(8, 333000000, 66600000, 7);
        CREATE TABLE ObjectType(ObjectTypeId, ObjectTypeName);
        INSERT INTO ObjectType VALUES(3, 'Thread'), (6, 'Function');
        CREATE TABLE Thread(ProcessThreadId, ProcessId, ThreadId, ThreadName, IsKernelIdle);
        INSERT INTO Thread VALUES(1, 7, 99, 'game', 0), (2, 8, 88, 'system', 0);
        CREATE TABLE Function(FunctionAddress, FunctionName);
        INSERT INTO Function VALUES(4096, 'outer()'), (4112, 'inner()');
        CREATE TABLE FunctionRecord(FunctionRecordId, ParentFunctionRecordId, ObjectName,
            ObjectTypeId, ObjectId, ScheduledObjectTypeId, ScheduledObjectId,
            InclusiveTime, ExclusiveTime, InclusiveCallCount, ExclusiveCallCount);
        INSERT INTO FunctionRecord VALUES
            (1, 0, 'outer()', 6, 4096, 3, 1, 33300000, 16650000, 4, 1),
            (2, 1, 'inner()', 6, 4112, 3, 1, 16650000, 16650000, 3, 3),
            (3, 0, 'inner()', 6, 4112, 3, 1, 3330000, 3330000, 1, 1),
            (4, 0, 'outer()', 6, 4096, 3, 2, 33300000, 33300000, 1, 1);
        CREATE TABLE Warning(WarningId, WarningTypeId, Description, Suggestion);
        ''')


class PftTests(unittest.TestCase):
    def test_native_callgraph_loss_is_attached_to_its_thread_without_duplicate_log_totals(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            log = Path(folder) / 'export.log'
            log.write_text(
                '1 0.1 INFO Hierarchical Function view [tid=0x00000063]: '
                'Dropped callgraph fragments=17 (Incl 242.607880ms, Excl 104.104709ms)\n'
                '2 0.2 ERROR Hierarchical Function view [tid=0x00000063]: '
                'Dropped callgraph fragments=17 (Incl 242.607880ms, Excl 104.104709ms)\n'
                '3 0.3 ERROR Hierarchical Function view [tid=0x00000058]: '
                'Dropped callgraph fragments=9 (Incl 9.0ms, Excl 1.0ms)\n')
            result = analyze(path, native_log=log)
            thread = result['thread_functions'][0]
            self.assertEqual(thread['native_callgraph_drops'], [dict(
                fragments=17, inclusive_ms=242.607880, exclusive_ms=104.104709)])
            self.assertIn('17 fragments', markdown(result))
            self.assertEqual(len(result['native_model_errors']), 2)

    def test_same_name_game_threads_keep_separate_native_ids_and_function_times(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            with closing(sqlite3.connect(path)) as db:
                db.execute("UPDATE Thread SET ThreadName='xbox thread' WHERE ProcessThreadId=1")
                db.execute("INSERT INTO Thread VALUES(3,7,100,'xbox thread',0)")
                db.execute("INSERT INTO FunctionRecord VALUES(5,0,'inner()',6,4112,3,3,3330000,3330000,2,2)")
                db.commit()
            result = analyze(path)
            first, second = result['thread_functions']
            self.assertEqual((first['thread_id'],first['process_thread_id']), (99,1))
            self.assertEqual((second['thread_id'],second['process_thread_id']), (100,3))
            self.assertEqual(first['name'],second['name'])
            self.assertEqual(first['timed_function_records'],3)
            self.assertEqual(second['timed_function_records'],1)
            self.assertAlmostEqual(first['functions'][0]['exclusive_ms'],60)
            self.assertAlmostEqual(second['functions'][0]['exclusive_ms'],10)
            self.assertEqual(second['functions'][0]['calls'],2)
            self.assertNotIn(88,[row['thread_id'] for row in result['thread_functions']])
            self.assertIn('xbox thread (99)',markdown(result))
            self.assertIn('xbox thread (100)',markdown(result))

    def test_thread_totals_preserve_unknown_records_without_assigning_them_to_named_functions(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            with closing(sqlite3.connect(path)) as db:
                db.execute("UPDATE FunctionRecord SET ObjectId=8192,ObjectName='game!Unknown' WHERE FunctionRecordId=3")
                db.commit()
            thread = analyze(path)['thread_functions'][0]
            self.assertEqual(thread['timed_function_records'],3)
            self.assertEqual(thread['named_timed_function_records'],2)
            self.assertEqual(thread['unresolved_timed_function_records'],1)
            self.assertEqual(thread['exclusive_calls'],5)
            self.assertEqual(sum(row['calls'] for row in thread['functions']),4)

    def test_native_export_errors_are_preserved_when_sqlite_warnings_are_empty(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            log = Path(folder) / 'export.log'
            database(path)
            log.write_text('  123  0.100 INFO  Loading capture\n'
                           '  123  0.200 ERROR  Dropped callgraph fragments=2\n', encoding='utf-8')
            result = analyze(path, native_log=log)
            self.assertFalse(result['warning_free'])
            self.assertEqual(result['native_model_errors'], ['Dropped callgraph fragments=2'])
            self.assertEqual(result['native_log_sha256'], hashlib.sha256(log.read_bytes()).hexdigest())
            self.assertIn('Dropped callgraph fragments=2', markdown(result))

    def test_native_game_function_times_use_clock_ticks_and_exclude_other_processes(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            result = analyze(path)
            self.assertAlmostEqual(result['capture_ms'], 200)
            self.assertEqual(result['timed_function_records'], 3)
            self.assertEqual(result['distinct_timed_function_names'], 2)
            self.assertEqual(result['exclusive_calls'], 5)
            inner, outer = result['functions']
            self.assertEqual(inner['name'], 'inner()')
            self.assertAlmostEqual(inner['exclusive_ms'], 60)
            self.assertEqual(inner['calls'], 4)
            self.assertAlmostEqual(outer['inclusive_ms'], 100)
            self.assertAlmostEqual(outer['exclusive_ms'], 50)
            self.assertTrue(result['warning_free'])

    def test_frequency_warning_is_preserved_and_disqualifies_warning_free_capture(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            with closing(sqlite3.connect(path)) as db:
                db.execute("INSERT INTO Warning VALUES(1,6,'CPU frequency change','May lose data')")
                db.commit()
            result = analyze(path)
            self.assertFalse(result['warning_free'])
            self.assertEqual(result['warnings'][0]['Description'], 'CPU frequency change')

    def test_unknown_addresses_are_reported_without_inventing_function_names(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            with closing(sqlite3.connect(path)) as db:
                db.execute("UPDATE FunctionRecord SET ObjectId=8192, ObjectName='game!Unknown' "
                           'WHERE FunctionRecordId=3')
                db.commit()
            result = analyze(path)
            self.assertEqual(result['timed_function_records'], 3)
            self.assertEqual(result['named_timed_function_records'], 2)
            self.assertEqual(result['unresolved_timed_function_records'], 1)
            self.assertEqual(result['exclusive_calls'], 5)
            self.assertEqual(result['named_exclusive_calls'], 4)

    def test_metadata_checks_mode_process_and_export_identity(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'capture.db'
            database(path)
            metadata = {'mode': 'pft', 'process_id': 7,
                        'export_sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
            self.assertEqual(analyze(path, metadata)['game_process_id'], 7)
            for key, value in (('mode', 'pc-sample'), ('process_id', 8), ('export_sha256', '0'*64)):
                with self.subTest(key=key), self.assertRaises(ValueError):
                    analyze(path, {**metadata, key: value})

    def test_empty_thread_only_unresolved_and_invalid_exports_are_rejected(self):
        for mutation in ('DELETE FROM FunctionRecord',
                         'UPDATE FunctionRecord SET ObjectTypeId=3',
                         'DELETE FROM Function',
                         'UPDATE FunctionRecord SET ObjectName=\'<unknown>\'',
                         'UPDATE FunctionRecord SET ExclusiveTime=InclusiveTime+1',
                         'UPDATE FunctionRecord SET InclusiveTime=-1',
                         'UPDATE FunctionRecord SET ExclusiveCallCount=-1',
                         'UPDATE CpuCapture SET ClockRate=0',
                         'UPDATE CpuCapture SET ExportSchemaVersion=3'):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / 'capture.db'
                database(path)
                with closing(sqlite3.connect(path)) as db:
                    db.execute(mutation)
                    db.commit()
                with self.assertRaises(ValueError):
                    analyze(path)


if __name__ == '__main__':
    unittest.main()
