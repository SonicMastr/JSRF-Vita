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
            threads=[]
            # Union duplicate/overlapping bars per thread/core; sum across cores
            # is CPU time and can exceed elapsed wall time for multiple threads.
            for thread in db.execute('SELECT * FROM Thread WHERE ProcessId=?',(pid,)):
                by_core=defaultdict(list)
                for row in db.execute('SELECT * FROM ThreadBar WHERE ProcessThreadId=?',
                                      (thread['ProcessThreadId'],)):
                    start,stop=integer(row['Start']),integer(row['Stop'])
                    if stop<start:
                        raise ValueError('reversed scheduler interval')
                    clipped=(max(0,start),min(duration,stop))
                    if clipped[1]>clipped[0]:
                        by_core[integer(row['CpuCoreId'])].append(clipped)
                ticks=sum(union_ticks(bars) for bars in by_core.values())
                threads.append({'name':thread['ThreadName'],'thread_id':thread['ThreadId'],
                                'scheduled_ms':1000*ticks/rate,
                                'wall_percent':100*ticks/duration})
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
            'threads':sorted(threads,key=lambda row:-row['scheduled_ms']),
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
    lines+=['']+report['limits']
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
