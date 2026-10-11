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
