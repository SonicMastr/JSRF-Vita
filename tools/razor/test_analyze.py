import sqlite3
import tempfile
from pathlib import Path
import unittest
import hashlib
from contextlib import closing

from analyze_cpu import analyze
from test_self import fixture
from razor_self import make_razor_self


def database(path):
    with closing(sqlite3.connect(path,isolation_level=None)) as db:
        db.executescript('''
        CREATE TABLE CpuCapture(ExportSchemaVersion,ClockRate,CaptureLength,GameProcessId);
        INSERT INTO CpuCapture VALUES(5,1000,100,7);
        CREATE TABLE Module(ModuleId,ModuleName,ModulePath);
        INSERT INTO Module VALUES(1,'game','host0:game.self');
        CREATE TABLE Function(FunctionAddress,ModuleId,FunctionName,FunctionSize);
        INSERT INTO Function VALUES(4097,1,'outer',32);
        INSERT INTO Function VALUES(4112,1,'inner',8);
        CREATE TABLE HitCount(Address,HitCount);
        INSERT INTO HitCount VALUES(4100,6),(4114,3),(4128,1);
        CREATE TABLE Thread(ProcessThreadId,ProcessId,ThreadId,ThreadName,IsKernelIdle);
        INSERT INTO Thread VALUES(1,7,99,'render',0),(2,8,88,'system',0);
        CREATE TABLE ThreadBar(ProcessThreadId,CpuCoreId,Start,Stop);
        INSERT INTO ThreadBar VALUES(1,0,-10,30),(1,0,20,40),(1,1,90,110),(2,0,0,100);
        CREATE TABLE Frame(FrameId,FrameTypeId,Start,Stop);
        INSERT INTO Frame VALUES(1,0,10,50),(2,0,50,90);
        ''')


class AnalysisTests(unittest.TestCase):
    def test_native_razor_names_are_not_duplicated_by_runtime_fallback(self):
        elf, stock = fixture()
        profiling, _ = make_razor_self(elf, stock)
        metadata={'process_id':7,'self_sha256':hashlib.sha256(profiling).hexdigest(),
                  'runtime_module':{'name':'game','fingerprint':0,
                  'segments':[{'base':4096,'size':64,'attributes':5}]}}
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'capture.db'
            database(path)
            with closing(sqlite3.connect(path,isolation_level=None)) as db:
                db.execute('DELETE FROM Function')
                db.execute("INSERT INTO Function VALUES(4100,1,'fn()',8)")
            result=analyze(path,profiling,metadata)
            self.assertEqual(result['functions'][0]['name'],'fn()')
            self.assertEqual(result['functions'][0]['samples'],6)
            self.assertEqual(result['ambiguous_samples'],0)

    def test_verified_runtime_functions_override_module_attribution(self):
        elf,stock=fixture()
        profiling,_=make_razor_self(elf,stock)
        metadata={'process_id':7,'self_sha256':hashlib.sha256(profiling).hexdigest(),
                  'phase':'synthetic','runtime_module':{'name':'game','fingerprint':0,
                  'segments':[{'base':4096,'size':64,'attributes':5}]}}
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'capture.db'
            database(path)
            with closing(sqlite3.connect(path,isolation_level=None)) as db:
                db.execute('DELETE FROM Function')
                db.execute("INSERT INTO Function VALUES(4096,1,'<game>',64)")
            result=analyze(path,profiling,metadata)
            self.assertEqual(result['functions'][0]['name'],'fn')
            self.assertEqual(result['functions'][0]['samples'],6)
            self.assertEqual(result['module_only_samples'],4)
            self.assertEqual(result['symbol_resolution']['self_sha256'],metadata['self_sha256'])
            self.assertEqual(result['symbol_resolution']['runtime_module'],metadata['runtime_module'])
            metadata['process_id']=8
            with self.assertRaisesRegex(ValueError,'process'):
                analyze(path,profiling,metadata)
            metadata['process_id']=7
            metadata['export_sha256']='0'*64
            with self.assertRaisesRegex(ValueError,'export digest'):
                analyze(path,profiling,metadata)

    def test_account_samples_and_do_not_guess_overlapping_symbols(self):
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'capture.db'
            database(path)
            result=analyze(path)
            self.assertEqual(result['total_samples'],10)
            self.assertEqual(result['unresolved_samples'],1)
            self.assertEqual(result['ambiguous_samples'],3)
            self.assertEqual(result['functions'][0]['name'],'outer')
            self.assertEqual(result['functions'][0]['samples'],6)
            self.assertEqual(result['functions'][0]['sample_percent'],60)
            self.assertEqual(result['threads'][0]['scheduled_ms'],50)
            self.assertEqual(result['capture_ms'],100)
            self.assertEqual(result['frames'][0]['complete_count'],2)
            self.assertEqual(result['frames'][0]['mean_ms'],40)

    def test_fail_empty_bad_schema_or_negative_hits(self):
        for mutation in ('DELETE FROM HitCount',
                         'UPDATE CpuCapture SET ExportSchemaVersion=3',
                         'UPDATE HitCount SET HitCount=-1',
                         'UPDATE ThreadBar SET Stop=Start-1'):
            with self.subTest(mutation=mutation),tempfile.TemporaryDirectory() as folder:
                path=Path(folder)/'capture.db'
                database(path)
                with closing(sqlite3.connect(path,isolation_level=None)) as db:
                    db.execute(mutation)
                with self.assertRaises(ValueError):
                    analyze(path)


if __name__=='__main__':
    unittest.main()
