"""Validate timed native functions in Razor's SQLite Program Flow Trace export.

Units and object relationships: Razor User's Guide v3.600 Appendix B,
CpuCapture, FunctionRecord, Function and Thread. Times are timestamp clock
ticks, converted with CpuCapture.ClockRate, rather than CPU nanoseconds.
"""
import argparse
from collections import defaultdict
from contextlib import closing
import hashlib
import json
import re
from pathlib import Path
import sqlite3

from analyze_cpu import integer, scheduler_report, scheduler_markdown


def analyze(path, metadata=None, native_log=None):
    path = Path(path).resolve()
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    with closing(sqlite3.connect(path.as_uri() + '?mode=ro', uri=True)) as db:
        db.row_factory = sqlite3.Row
        try:
            captures = db.execute('SELECT * FROM CpuCapture').fetchall()
            if len(captures) != 1:
                raise ValueError('expected exactly one CPU capture')
            capture = captures[0]
            version = integer(capture['ExportSchemaVersion'])
            rate = integer(capture['ClockRate'])
            duration = integer(capture['CaptureLength'])
            pid = integer(capture['GameProcessId'])
            if version < 5 or rate <= 0 or duration <= 0:
                raise ValueError('unsupported schema or invalid capture clock/duration')
            if metadata is not None:
                if (not isinstance(metadata, dict) or metadata.get('mode') != 'pft'
                        or metadata.get('process_id') != pid
                        or str(metadata.get('export_sha256', '')).lower() != digest):
                    raise ValueError('PFT metadata mode, process or export digest mismatch')
            # Match the model's native function/address table. Module-only and
            # unknown records must not be counted as resolved function names.
            rows = db.execute('''SELECT r.*, f.FunctionName AS NativeName,
                    t.ThreadId AS NativeThreadId, t.ThreadName AS NativeThreadName
                FROM FunctionRecord r
                JOIN ObjectType ot ON ot.ObjectTypeId=r.ObjectTypeId
                JOIN ObjectType st ON st.ObjectTypeId=r.ScheduledObjectTypeId
                JOIN Thread t ON t.ProcessThreadId=r.ScheduledObjectId
                LEFT JOIN Function f ON f.FunctionAddress=r.ObjectId
                WHERE ot.ObjectTypeName='Function' AND st.ObjectTypeName='Thread'
                    AND t.ProcessId=?''', (pid,)).fetchall()
            functions = defaultdict(lambda: {'records': 0, 'inclusive_ticks': 0,
                                             'exclusive_ticks': 0, 'calls': 0})
            threads = {}
            timed = resolved = unresolved = total_calls = 0
            for row in rows:
                inclusive = integer(row['InclusiveTime'])
                exclusive = integer(row['ExclusiveTime'])
                calls = integer(row['ExclusiveCallCount'])
                if min(inclusive, exclusive, calls) < 0 or exclusive > inclusive:
                    raise ValueError('invalid function duration or call count')
                if not inclusive:
                    continue
                key = integer(row['ScheduledObjectId'])
                thread = threads.setdefault(key, {
                    'thread_id': integer(row['NativeThreadId']), 'process_thread_id': key,
                    'name': row['NativeThreadName'] or 'unnamed',
                    'timed_function_records': 0, 'named_timed_function_records': 0,
                    'unresolved_timed_function_records': 0, 'exclusive_calls': 0,
                    'functions': defaultdict(lambda: {'records': 0, 'inclusive_ticks': 0,
                                                      'exclusive_ticks': 0, 'calls': 0})})
                thread['timed_function_records'] += 1
                thread['exclusive_calls'] += calls
                timed += 1
                total_calls += calls
                name = row['ObjectName']
                if (not row['NativeName'] or not isinstance(name, str) or not name
                        or name.startswith('<') or name.endswith('!Unknown')):
                    unresolved += 1
                    thread['unresolved_timed_function_records'] += 1
                    continue
                resolved += 1
                thread['named_timed_function_records'] += 1
                for function in (functions[name], thread['functions'][name]):
                    function['records'] += 1
                    function['inclusive_ticks'] += inclusive
                    function['exclusive_ticks'] += exclusive
                    function['calls'] += calls
            if not resolved:
                raise ValueError('no named timed game functions; use --mode=pft with matching symbols')
            warnings = [dict(row) for row in db.execute('SELECT * FROM Warning')]
            scheduler = scheduler_report(db, pid, duration, rate)
        except (sqlite3.Error, KeyError, IndexError) as error:
            raise ValueError(f'unsupported or malformed Razor PFT export: {error}') from error
    def function_costs(values):
        costs = [{'name': name, 'records': value['records'], 'calls': value['calls'],
                  'inclusive_ms': value['inclusive_ticks'] * 1000 / rate,
                  'exclusive_ms': value['exclusive_ticks'] * 1000 / rate}
                 for name, value in values.items()]
        return sorted(costs, key=lambda row: (-row['exclusive_ms'], row['name']))
    costs = function_costs(functions)
    for thread in threads.values():
        thread['functions'] = function_costs(thread['functions'])
    # Razor can report dropped callgraph fragments in its native loader log
    # while exporting a successful SQLite model with no corresponding Warning
    # row. Keep that evidence rather than declaring the retained records clean.
    native_errors = []
    native_log_digest = None
    dropped_graphs = defaultdict(list)
    if native_log is not None:
        log_bytes = Path(native_log).read_bytes()
        native_log_digest = hashlib.sha256(log_bytes).hexdigest()
        log_text = log_bytes.decode('utf-8-sig', errors='replace')
        native_errors = re.findall(r'(?m)^\s*\d+\s+\d+(?:\.\d+)?\s+ERROR\s+([^\r\n]+)',
                                   log_text)
        # The loader repeats INFO totals as ERROR lines. Keep each distinct
        # native total once, keyed by ThreadId, without adding nested durations.
        for tid, fragments, inclusive, exclusive in re.findall(
                r'Hierarchical Function view \[tid=0x([0-9a-fA-F]+)\]: '
                r'Dropped callgraph fragments=(\d+) '
                r'\(Incl (\d+(?:\.\d+)?)ms, Excl (\d+(?:\.\d+)?)ms\)', log_text):
            loss = {'fragments': int(fragments), 'inclusive_ms': float(inclusive),
                    'exclusive_ms': float(exclusive)}
            totals = dropped_graphs[int(tid, 16)]
            if loss not in totals:
                totals.append(loss)
    for thread in threads.values():
        thread['native_callgraph_drops'] = dropped_graphs[thread['thread_id']]
    return {'source_sha256': digest, 'mode': 'pft', 'schema_version': version,
            'game_process_id': pid, 'clock_hz': rate, 'capture_ms': duration * 1000 / rate,
            'timed_function_records': timed, 'named_timed_function_records': resolved,
            'unresolved_timed_function_records': unresolved,
            'distinct_timed_function_names': len(costs), 'exclusive_calls': total_calls,
            'named_exclusive_calls': sum(row['calls'] for row in costs),
            'functions': costs,
            'thread_functions': sorted(threads.values(), key=lambda row: row['process_thread_id']),
            'warnings': warnings, 'warning_free': not warnings and not native_errors,
            'native_model_errors': native_errors, 'native_log_sha256': native_log_digest,
            'native_log_checked': native_log is not None, 'scheduler': scheduler,
            'limits': ['Native game-process function records only; no symbol fallback is inferred.',
                       'Per-thread rows retain native IDs; repeated thread names do not identify the same thread.',
                       'Inclusive costs overlap nested calls and must not be added as CPU time.',
                       'Warnings can indicate lost data even when named timings are present.',
                       'Capture overhead and observed routes do not establish production FPS.']}


def markdown(report):
    lines = [f"PFT: {report['capture_ms']:.3f} ms at {report['clock_hz']} Hz.",
             f"{report['named_timed_function_records']} named timed records; "
             f"{report['distinct_timed_function_names']} names; "
             f"{report['unresolved_timed_function_records']} unresolved timed records.",
             '', '| Function | Calls | Inclusive ms | Exclusive ms |', '|---|---:|---:|---:|']
    for function in report['functions'][:30]:
        name = function['name'].replace('|', '\\|').replace('\n', ' ')
        lines.append(f"| {name} | {function['calls']} | {function['inclusive_ms']:.3f} | "
                     f"{function['exclusive_ms']:.3f} |")
    for thread in report['thread_functions']:
        label = thread['name'].replace('|', '\\|').replace('\n', ' ')
        lines += ['', f"Thread: {label} ({thread['thread_id']}), "
                  f"native record {thread['process_thread_id']}; "
                  f"{thread['unresolved_timed_function_records']} unresolved timed records.",
                  '', '| Function | Calls | Inclusive ms | Exclusive ms |', '|---|---:|---:|---:|']
        for function in thread['functions'][:15]:
            name = function['name'].replace('|', '\\|').replace('\n', ' ')
            lines.append(f"| {name} | {function['calls']} | {function['inclusive_ms']:.3f} | "
                         f"{function['exclusive_ms']:.3f} |")
        for loss in thread['native_callgraph_drops']:
            lines += ['', f"Native callgraph loss: {loss['fragments']} fragments; "
                      f"{loss['exclusive_ms']:.3f} ms exclusive, "
                      f"{loss['inclusive_ms']:.3f} ms inclusive (nested totals overlap). "
                      'Retained functions omit this data.']
    lines += ['', 'Capture warnings:']
    lines += [row['Description'].strip() for row in report['warnings']] or ['None in native model.']
    lines += ['', 'Native loader errors:']
    lines += report['native_model_errors'] or [
        'None in supplied log.' if report['native_log_checked'] else 'Not checked; no native log supplied.']
    return '\n'.join(lines + scheduler_markdown(report['scheduler']) + [''] + report['limits']) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('database', type=Path)
    parser.add_argument('--output', type=Path, required=True, help='report base path; writes .json and .md')
    parser.add_argument('--capture-metadata', type=Path)
    parser.add_argument('--native-log', type=Path, help='official export loader log, including dropped callgraphs')
    args = parser.parse_args()
    try:
        metadata = (json.loads(args.capture_metadata.read_text(encoding='utf-8-sig'))
                    if args.capture_metadata else None)
        report = analyze(args.database, metadata, args.native_log)
        outputs = [(args.output.with_suffix('.json'), json.dumps(report, indent=2) + '\n'),
                   (args.output.with_suffix('.md'), markdown(report))]
        for path, _ in outputs:
            if path.resolve() == args.database.resolve() or path.exists():
                raise ValueError('report would overwrite an existing file')
        for path, content in outputs:
            path.write_text(content, encoding='utf-8')
    except (OSError, ValueError) as error:
        parser.exit(1, f'razor PFT: {error}\n')
    print(f"razor PFT: {report['named_timed_function_records']} named timed records, "
          f"{report['distinct_timed_function_names']} names, {len(report['warnings'])} warnings, "
          f"{len(report['native_model_errors'])} native loader errors")


if __name__ == '__main__':
    main()
