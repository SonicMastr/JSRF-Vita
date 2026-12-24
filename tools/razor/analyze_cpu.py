"""Analyze Razor SQLite CPU PC-sample exports, without third-party packages.

Schema/units: Razor User's Guide v3.600 Appendix B and exported field docs.
HitCount is the game process's PC samples; timestamps are CPU clock ticks.
"""
import argparse
from bisect import bisect_right
from collections import defaultdict
from contextlib import closing
import hashlib
import json
from pathlib import Path
import sqlite3
import subprocess
from razor_self import runtime_symbols

CORES = 4   # the Vita's four: the fourth is the application's with CapUnlocker


def integer(value):
    if type(value) is not int:
        raise ValueError('expected integer capture field')
    return value


def union_ticks(intervals):
    end=total=0
    for start,stop in sorted(intervals):
        total += max(0,stop-max(start,end))
        end=max(end,stop)
    return total


def merged_intervals(intervals):
    result=[]
    for start,stop in sorted(intervals):
        if result and start<=result[-1][1]:
            result[-1]=(result[-1][0],max(result[-1][1],stop))
        else:
            result.append((start,stop))
    return result


def marker_schedules(db, threads, pid, duration):
    """Recorded scheduler bars, in the marker clock domain (Razor Appendix B).

    Union duplicate/migrating intervals per owner before intersecting markers.
    Missing owner bars mean unknown coverage, not zero scheduled CPU time.
    """
    if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='ThreadBar'").fetchone():
        return {}
    schedules=defaultdict(list)
    for row in db.execute('SELECT ProcessThreadId,CpuCoreId,Start,Stop FROM ThreadBar'):
        key,core=integer(row['ProcessThreadId']),integer(row['CpuCoreId'])
        start,stop=integer(row['Start']),integer(row['Stop'])
        if key not in threads or core<0 or core>3 or stop<start:
            raise ValueError('invalid marker scheduler interval, core or thread reference')
        thread=threads[key]
        idle=integer(thread['IsKernelIdle'])
        if idle not in (0,1):
            raise ValueError('invalid marker scheduler idle flag')
        start,stop=max(0,start),min(duration,stop)
        if integer(thread['ProcessId'])==pid and not idle and stop>start:
            schedules[key].append((start,stop))
    return {key:merged_intervals(spans) for key,spans in schedules.items()}


def scheduled_marker_overlap(markers, scheduled, rate):
    if not scheduled:
        return {'available':False,'reason':'No recorded application-core intervals for this owner'}
    stops=[stop for _,stop in scheduled]
    def overlap(start,stop):
        ticks=0
        index=bisect_right(stops,start)
        while index<len(scheduled) and scheduled[index][0]<stop:
            first,last=scheduled[index]
            ticks+=max(0,min(stop,last)-max(start,first))
            index+=1
        return ticks
    # Sum preserves complete-call accounting; union avoids double counting
    # overlapping calls of the same label. Neither can be summed across scopes.
    total=sum(overlap(start,stop) for start,stop in markers)
    united=sum(overlap(start,stop) for start,stop in merged_intervals(markers))
    return {'available':True,'sum_call_ms':1000*total/rate,
            'union_ms':1000*united/rate,'mean_call_ms':1000*total/(rate*len(markers))}


def marker_report(db, pid, duration, rate):
    """Report complete owned-thread marker bars as inclusive wall intervals.

    Razor v3.600 Appendix B / FieldDocumentation: UserMarkerBar.Start/Stop
    are clock ticks. They are separate from PC hits and scheduled CPU time.
    Never subtract nested scopes or treat aggregate marker call counts as
    function invocations. Partial bars cannot establish a complete-call mean.
    """
    empty = {'available': False, 'scopes': [], 'partial_bars_excluded': 0,
             'unsupported_owner_bars': 0}
    tables = {row[0] for row in db.execute("SELECT name FROM sqlite_master WHERE type='table'")}
    if not {'UserMarkerBar', 'Thread', 'ObjectType'} <= tables:
        return {**empty, 'reason': 'Marker bars or owner metadata is absent'}
    bars = db.execute('SELECT * FROM UserMarkerBar').fetchall()
    if not bars:
        return {**empty, 'reason': 'Marker bars are empty'}
    kinds = db.execute("SELECT ObjectTypeId FROM ObjectType WHERE ObjectTypeName='Thread'").fetchall()
    if len(kinds) != 1:
        raise ValueError('expected one marker thread owner type')
    thread_kind = integer(kinds[0][0])
    threads = {}
    for row in db.execute('SELECT * FROM Thread'):
        key = integer(row['ProcessThreadId'])
        if key in threads:
            raise ValueError('duplicate marker thread identity')
        threads[key] = dict(row)
    groups = defaultdict(list)
    partial = unsupported = owned = 0
    for row in bars:
        start, stop = integer(row['Start']), integer(row['Stop'])
        kind, key = integer(row['ScheduledObjectTypeId']), integer(row['ScheduledObjectId'])
        label = row['UserMarkerName']
        if stop < start or not isinstance(label, str) or not label:
            raise ValueError('invalid marker interval or label')
        if kind != thread_kind:
            unsupported += 1
            continue
        if key not in threads:
            raise ValueError('orphan marker thread reference')
        if integer(threads[key]['ProcessId']) != pid or label == '<RazorDummyMarker>':
            continue
        owned += 1
        if start < 0 or stop > duration:
            partial += 1
            continue
        groups[(label, key)].append((start, stop))
    if not owned:
        return {**empty, 'unsupported_owner_bars': unsupported,
                'reason': 'No owned game-thread marker bars'}
    schedules=marker_schedules(db,threads,pid,duration)
    scopes = []
    for (label, key), intervals in groups.items():
        spans = [stop-start for start, stop in intervals]
        total = sum(spans)
        scopes.append({'name': label, 'thread': threads[key]['ThreadName'] or 'unnamed',
                       'thread_id': integer(threads[key]['ThreadId']), 'complete_calls': len(spans),
                       'sum_call_wall_ms': 1000*total/rate,
                       'union_wall_ms': 1000*union_ticks(intervals)/rate,
                       'mean_call_wall_ms': 1000*total/(rate*len(spans)),
                       'max_call_wall_ms': 1000*max(spans)/rate,
                       'recorded_scheduled_overlap':scheduled_marker_overlap(intervals,schedules.get(key,[]),rate)})
    return {'available': True, 'partial_bars_excluded': partial,
            'unsupported_owner_bars': unsupported,
            'scopes': sorted(scopes, key=lambda s: (-s['sum_call_wall_ms'], s['name'], s['thread_id'])),
            'limits': ['Markers measure inclusive wall intervals, including waits and preemption.',
                       'Nested or parallel scopes must not be summed into exclusive CPU costs.',
                       'These are timed user scopes, not timed PFT function records.',
                       'Recorded scheduled overlap uses exported user-core bars; missing events can undercount it. '
                       'It is not exclusive CPU cost or per-thread PC/function attribution.']}


def marker_markdown(markers):
    if not markers['available']:
        return ['', 'Timed user markers unavailable: ' + markers['reason'] + '.']
    lines = ['', '| Timed user scope | Thread | Complete calls | Mean wall ms | Max wall ms |',
             '|---|---|---:|---:|---:|']
    for scope in markers['scopes']:
        label = scope['name'].replace('|', '\\|').replace('\n', ' ')
        thread = scope['thread'].replace('|', '\\|').replace('\n', ' ')
        thread += f" ({scope['thread_id']})"
        lines.append(f"| {label} | {thread} | {scope['complete_calls']} | "
                     f"{scope['mean_call_wall_ms']:.3f} | {scope['max_call_wall_ms']:.3f} |")
    if not markers['scopes']:
        lines.append('No complete owned marker calls; complete-call durations are unknown.')
    overlaps=[scope for scope in markers['scopes'] if scope.get('recorded_scheduled_overlap',{}).get('available')]
    if overlaps:
        lines+=['','| Recorded scheduled overlap within complete scopes | Thread | Mean call ms | Union ms |',
                '|---|---|---:|---:|']
        for scope in overlaps:
            label=scope['name'].replace('|','\\|').replace('\n',' ')
            thread=scope['thread'].replace('|','\\|').replace('\n',' ')
            value=scope['recorded_scheduled_overlap']
            lines.append(f"| {label} | {thread} ({scope['thread_id']}) | "
                         f"{value['mean_call_ms']:.3f} | {value['union_ms']:.3f} |")
    lines.append(f"Partial marker bars excluded: {markers['partial_bars_excluded']}.")
    # Keep the key distinction adjacent to the table, including direct callers.
    return lines + markers['limits'][1:] + [markers['limits'][0]]


def scheduler_report(db, pid, duration, rate):
    """Union clipped ThreadBar intervals on Vita cores 0-3 (3 is open to the application with CapUnlocker;
    the port runs its sound mixer there).

    Razor v3.600 Appendix B: bars are scheduler intervals, separate from
    nested function timings. Missing bars cannot establish zero utilization.
    """
    empty = {'available': False, 'cores': [], 'threads': []}
    if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='ThreadBar'").fetchone():
        return {**empty, 'reason': 'ThreadBar data is absent'}
    bars = db.execute('SELECT * FROM ThreadBar').fetchall()
    if not bars:
        return {**empty, 'reason': 'ThreadBar data is empty'}
    threads = {}
    for row in db.execute('SELECT * FROM Thread'):
        key = integer(row['ProcessThreadId'])
        idle = integer(row['IsKernelIdle'])
        if key in threads or idle not in (0, 1):
            raise ValueError('invalid scheduler thread identity or idle flag')
        threads[key] = dict(row)
    game = defaultdict(list)
    nonidle = defaultdict(list)
    idle = defaultdict(list)
    recorded = defaultdict(list)
    per_thread = defaultdict(lambda: defaultdict(list))
    priorities = defaultdict(set)
    observed = 0
    for row in bars:
        key, core = integer(row['ProcessThreadId']), integer(row['CpuCoreId'])
        start, stop = integer(row['Start']), integer(row['Stop'])
        if key not in threads or core < 0 or core > 3 or stop < start:
            raise ValueError('invalid scheduler interval, core or thread reference')
        clipped = (max(0, start), min(duration, stop))
        if clipped[1] <= clipped[0]:
            continue
        observed += 1
        thread = threads[key]
        recorded[core].append(clipped)
        if thread['IsKernelIdle']:
            idle[core].append(clipped)
            continue
        nonidle[core].append(clipped)
        if integer(thread['ProcessId']) == pid:
            game[core].append(clipped)
            per_thread[key][core].append(clipped)
            if 'StartThreadIncidentPriority' in row.keys() and row['StartThreadIncidentPriority'] is not None:
                priorities[key].add(integer(row['StartThreadIncidentPriority']))
    if not observed:
        return {**empty, 'reason': 'No application-core intervals inside the capture'}
    scheduled = []
    for key, thread in threads.items():
        if integer(thread['ProcessId']) != pid or thread['IsKernelIdle']:
            continue
        ticks = {str(core): union_ticks(per_thread[key][core]) for core in range(CORES)}
        total = sum(ticks.values())
        scheduled.append({'name': thread['ThreadName'] or 'unnamed', 'thread_id': integer(thread['ThreadId']),
                          'core_ms': {core: 1000 * value / rate for core, value in ticks.items()},
                          'scheduled_ms': 1000 * total / rate, 'wall_percent': 100 * total / duration,
                          'observed_priorities': sorted(priorities[key])})
    cores = []
    for core in range(CORES):
        covered = union_ticks(recorded[core])
        idle_ticks = union_ticks(idle[core])
        busy_ticks = union_ticks(nonidle[core])
        # Missing scheduler records are unknown, not idle. A conflicting idle
        # and active interval is retained as a diagnostic, not counted twice.
        overlap = idle_ticks + busy_ticks - covered
        cores.append({'core': core, 'game_scheduled_ms': 1000 * union_ticks(game[core]) / rate,
                      'game_occupancy_percent': 100 * union_ticks(game[core]) / duration,
                      'recorded_nonidle_occupancy_percent': 100 * busy_ticks / duration,
                      'recorded_idle_occupancy_percent': 100 * idle_ticks / duration,
                      'recorded_coverage_percent': 100 * covered / duration,
                      'unrecorded_percent': 100 * (duration-covered) / duration,
                      'idle_nonidle_overlap_percent': 100 * overlap / duration})
    return {'available': True, 'observed_application_bars': observed,
            'cores': cores,
            'threads': sorted(scheduled, key=lambda row: (-row['scheduled_ms'], row['thread_id'])),
            'limits': ['Scheduler occupancy describes recorded intervals; missing events can undercount it.',
                       'Recorded idle is distinct from unrecorded time; idle/non-idle overlaps flag conflicting data.',
                       'Capture overhead affects scheduling; this is not production utilization.',
                       'Core residence does not establish affinity masks or explicit thread pinning.']}


def scheduler_markdown(scheduler):
    if not scheduler['available']:
        return ['', 'Application-core scheduler data unavailable: ' + scheduler['reason'] + '.']
    lines = ['', '| Application core | Game occupancy | Recorded non-idle, all processes | Recorded idle | Unrecorded | Idle/non-idle overlap |',
             '|---|---:|---:|---:|---:|---:|']
    for core in scheduler['cores']:
        lines.append(f"| {core['core']} | {core['game_occupancy_percent']:.2f}% | "
                     f"{core['recorded_nonidle_occupancy_percent']:.2f}% | "
                     f"{core['recorded_idle_occupancy_percent']:.2f}% | "
                     f"{core['unrecorded_percent']:.2f}% | "
                     f"{core['idle_nonidle_overlap_percent']:.2f}% |")
    lines += ['', '| Application thread (ID) | Core 0 ms | Core 1 ms | Core 2 ms | Core 3 ms | Observed priorities |',
              '|---|---:|---:|---:|---:|---|']
    for thread in scheduler['threads'][:15]:
        name = thread['name'].replace('|', '\\|').replace('\n', ' ')
        name += f" ({thread['thread_id']})"
        times = thread['core_ms']
        priorities = ', '.join(map(str, thread['observed_priorities'])) or 'unavailable'
        lines.append(f"| {name} | {times['0']:.3f} | {times['1']:.3f} | {times['2']:.3f} | {times['3']:.3f} | "
                     f"{priorities} |")
    return lines + [''] + scheduler['limits']


def analyze(path, self_data=None, metadata=None):
    path=Path(path).resolve()
    source_hash=hashlib.sha256(path.read_bytes()).hexdigest()
    resolution=None
    if metadata is not None:
        if not isinstance(metadata,dict):
            raise ValueError('invalid capture metadata')
        export_hash=metadata.get('export_sha256',source_hash)
        if not isinstance(export_hash,str) or export_hash.lower()!=source_hash:
            raise ValueError('capture metadata export digest mismatch')
        if self_data is None:
            raise ValueError('runtime metadata requires the matching SELF')
    with closing(sqlite3.connect(path.as_uri()+'?mode=ro',uri=True)) as db:
        db.row_factory=sqlite3.Row
        try:
            captures=db.execute('SELECT * FROM CpuCapture').fetchall()
            if len(captures)!=1:
                raise ValueError('expected exactly one CPU capture')
            meta=dict(captures[0])
            version=integer(meta['ExportSchemaVersion'])
            rate=integer(meta['ClockRate'])
            duration=integer(meta['CaptureLength'])
            pid=integer(meta['GameProcessId'])
            if version < 5 or rate<=0 or duration<=0:
                raise ValueError('unsupported schema or invalid capture clock/duration')
            symbols=[]
            for row in db.execute('SELECT f.*, m.ModuleName FROM Function f LEFT JOIN Module m USING(ModuleId)'):
                start=integer(row['FunctionAddress'])&~1  # Thumb entry bit is not part of a PC.
                size=integer(row['FunctionSize'])
                if start<0 or size<0:
                    raise ValueError('negative function range')
                if size:
                    kind='module' if row['FunctionName'].startswith('<') else 'function'
                    symbols.append((start,start+size,row['FunctionName'],row['ModuleName'],kind))
            if self_data is not None:
                if metadata is None or metadata.get('process_id')!=pid:
                    raise ValueError('capture process differs from runtime metadata')
                native_ranges={(s[0],s[1]) for s in symbols if s[4]=='function'}
                for start,size,name,module in runtime_symbols(self_data,metadata):
                    # Razor stores demangled names. A verified SELF fallback
                    # for that same range must not turn one named function
                    # into two ambiguous candidates merely due to spelling.
                    if (start,start+size) in native_ranges:
                        continue
                    symbols.append((start,start+size,name,module,'function'))
                resolution={'method':'SELF digest and runtime fingerprint/segments',
                            'self_sha256':hashlib.sha256(self_data).hexdigest(),
                            'runtime_module':metadata['runtime_module'],
                            'phase':metadata.get('phase'),
                            'memory_mode':metadata.get('memory_mode')}
            symbols.sort(key=lambda s:(s[0],s[1],s[2]))
            starts=[s[0] for s in symbols]
            prefix=[]
            for symbol in symbols:
                prefix.append(max(prefix[-1] if prefix else 0,symbol[1]))
            counts=defaultdict(int)
            unknown=[]
            ambiguous=[]
            total=0
            for row in db.execute('SELECT Address,HitCount FROM HitCount'):
                address=integer(row['Address'])&~1
                hits=integer(row['HitCount'])
                if address<0 or hits<0:
                    raise ValueError('negative PC/sample count')
                total+=hits
                i=bisect_right(starts,address)-1
                matches=[]
                while i>=0 and prefix[i]>address:
                    if symbols[i][1]>address:
                        matches.append(i)
                    i-=1
                # Identical alias ranges/names can be collapsed; overlapping
                # different functions remain ambiguous instead of guessed.
                matches=list({symbols[i] for i in matches})
                detailed=[s for s in matches if s[4]=='function']
                if detailed:
                    matches=detailed
                if len(matches)==1:
                    counts[matches[0]]+=hits
                elif matches:
                    ambiguous.append({'address':f'0x{address:08x}','samples':hits,
                                      'candidates':[s[2] for s in matches]})
                else:
                    unknown.append({'address':f'0x{address:08x}','samples':hits})
            if total<=0:
                raise ValueError('no PC samples; use --mode=pc-sample')
            functions=[{'address':f'0x{s[0]:08x}','size':s[1]-s[0],
                        'name':s[2],'module':s[3],'kind':s[4],'samples':count,
                        'sample_percent':100*count/total}
                       for s,count in sorted(counts.items(),key=lambda item:(-item[1],item[0][0]))]
            scheduler = scheduler_report(db, pid, duration, rate)
            markers = marker_report(db, pid, duration, rate)
            threads = scheduler['threads']
            frames=defaultdict(list)
            for frame in db.execute('SELECT * FROM Frame'):
                start,stop=integer(frame['Start']),integer(frame['Stop'])
                if stop<start:
                    raise ValueError('reversed frame interval')
                if 0<=start<stop<=duration:
                    frames[frame['FrameTypeId']].append(stop-start)
        except (sqlite3.Error,KeyError,IndexError) as error:
            raise ValueError(f'unsupported or malformed Razor export: {error}') from error
    return {'source_sha256':source_hash,'symbol_resolution':resolution,
            'schema_version':version,'game_process_id':pid,'clock_hz':rate,
            'capture_ms':1000*duration/rate,'total_samples':total,
            'unresolved_samples':sum(row['samples'] for row in unknown),
            'ambiguous_samples':sum(row['samples'] for row in ambiguous),
            'module_only_samples':sum(row['samples'] for row in functions if row['kind']=='module'),
            'functions':functions,'unresolved':unknown,'ambiguous':ambiguous,
            'threads':threads, 'scheduler':scheduler, 'markers':markers,
            'frames':[{'type_id':kind,'complete_count':len(ticks),
                       'mean_ms':1000*sum(ticks)/(rate*len(ticks))}
                      for kind,ticks in sorted(frames.items())],
            'limits':['PC shares are game-process sample statistics, not elapsed durations.',
                      'Scheduler bars are separate CPU time; capture overhead affects this run.',
                      'No call-stack, per-thread PC, or inclusive cost inferred from HitCount.']}


def markdown(report):
    lines=[f"CPU capture: {report['capture_ms']:.1f} ms at {report['clock_hz']} Hz.",
           f"{report['total_samples']} game-process samples; "
           f"{report['unresolved_samples']} unresolved; {report['ambiguous_samples']} ambiguous.",
           f"{report['module_only_samples']} samples have module attribution only.",
           '', '| Function or module | Module | Samples | Share |', '|---|---|---:|---:|']
    for function in report['functions'][:30]:
        label=function['name'].replace('|','\\|').replace('\n',' ')
        module=(function['module'] or 'unknown').replace('|','\\|')
        lines.append(f"| {label} | {module} | {function['samples']} | {function['sample_percent']:.2f}% |")
    lines+=['','| Thread | Scheduled CPU ms | % of wall interval |','|---|---:|---:|']
    for thread in report['threads']:
        label=thread['name'].replace('|','\\|')
        lines.append(f"| {label} | {thread['scheduled_ms']:.2f} | {thread['wall_percent']:.2f}% |")
    lines+=scheduler_markdown(report['scheduler'])+marker_markdown(report['markers'])+['']+report['limits']
    return '\n'.join(lines)+'\n'


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('database',type=Path)
    parser.add_argument('--output',type=Path,required=True,help='report base path; writes .json and .md')
    parser.add_argument('--demangler',type=Path,help='optional arm-vita-eabi-c++filt executable')
    parser.add_argument('--self',dest='self_path',type=Path,help='exact Razor SELF for explicit runtime resolution')
    parser.add_argument('--capture-metadata',type=Path,help='TMServer segment/fingerprint sidecar from capture script')
    args=parser.parse_args()
    try:
        if bool(args.self_path)!=bool(args.capture_metadata):
            raise ValueError('--self and --capture-metadata are required together')
        self_data=args.self_path.read_bytes() if args.self_path else None
        metadata=json.loads(args.capture_metadata.read_text(encoding='utf-8-sig')) if args.capture_metadata else None
        report=analyze(args.database,self_data,metadata)
        if args.demangler and report['functions']:
            functions=report['functions']
            completed=subprocess.run([str(args.demangler)],
                                     input='\n'.join(f['name'] for f in functions)+'\n',
                                     text=True,encoding='utf-8',capture_output=True,check=True)
            names=completed.stdout.splitlines()
            if len(names)!=len(functions):
                raise ValueError('demangler output count differs from function count')
            for function,name in zip(functions,names):
                function['symbol']=function['name']
                function['name']=name
    except (ValueError,OSError,subprocess.SubprocessError) as error:
        parser.exit(1,f'razor CPU: {error}\n')
    for suffix,content in (('.json',json.dumps(report,indent=2)+'\n'),('.md',markdown(report))):
        output=args.output.with_suffix(suffix)
        if output.resolve()==args.database.resolve():
            parser.error('report cannot overwrite database')
        output.write_text(content,encoding='utf-8')
    count=sum(row['kind']=='function' for row in report['functions'])
    print(f"razor CPU: {report['total_samples']} samples, {count} resolved functions, "
          f"{report['module_only_samples']} module-only samples")


if __name__=='__main__':
    main()
