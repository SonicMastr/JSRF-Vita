param(
    [Parameter(Mandatory=$true)][uint32]$ProcessId,
    [Parameter(Mandatory=$true)][string]$RazorSelf,
    [string]$OutputDirectory,
    [Parameter(Mandatory=$true)][string]$Phase,
    [ValidateRange(1,30)][int]$Seconds=5,
    [ValidateSet('pc-sample','pft')][string]$Mode='pc-sample',
    [ValidateRange(1,30000)][int]$Milliseconds,
    [ValidateSet('min','normal','max')][string]$BufferSize,
    [string]$RazorDirectory="${env:ProgramFiles(x86)}/SCE/PSP2/Tools/Razor/bin",
    [string]$TargetManagerDirectory="${env:ProgramFiles(x86)}/SCE/PSP2/Tools/Target Manager Server/bin",
    [string]$Demangler=''
)
# Run with Windows PowerShell 5 for the TMServer COM interop assembly.
# Capture/export CLI: Razor User's Guide v3.600, Appendix C. No persistent
# Razor settings, serving-root, process suspension or device reboot changes.
$ErrorActionPreference='Stop'
$Mode=$Mode.ToLowerInvariant()
if($BufferSize){$BufferSize=$BufferSize.ToLowerInvariant()}
# User steering2026-10-14: use the maximum supported CPU capture buffer.
# Keep transfer/stall and dropped-graph diagnostics in each package. The
# installed Occam3.60 CPU CLI has no configurable sampling-rate option.
if($PSBoundParameters.ContainsKey('Milliseconds') -and $PSBoundParameters.ContainsKey('Seconds')){
    throw 'Use either -Seconds or -Milliseconds, not both'
}
$lengthMs=$Seconds*1000
if($PSBoundParameters.ContainsKey('Milliseconds')){$lengthMs=$Milliseconds}
elseif($Mode -eq 'pft' -and !$PSBoundParameters.ContainsKey('Seconds')){$lengthMs=50}
if(!$BufferSize){$BufferSize='max'}
$self=(Resolve-Path -LiteralPath $RazorSelf).Path
if(!$OutputDirectory){
    $captureRoot=Join-Path ([Environment]::GetFolderPath('Desktop')) 'jsrf-razor'
    $captureName='CPU-'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[Guid]::NewGuid().ToString('N')
    $OutputDirectory=Join-Path $captureRoot $captureName
}
$output=[IO.Path]::GetFullPath($OutputDirectory)
$repo=Split-Path -Parent $PSScriptRoot
$repoPrefix=[IO.Path]::GetFullPath($repo).TrimEnd([char[]]@('\','/'))+[IO.Path]::DirectorySeparatorChar
if($output.StartsWith($repoPrefix,[StringComparison]::OrdinalIgnoreCase) -or $output -eq $repo){
    throw 'Captures and reports must be outside the repository (AGENTS rule 3)'
}
if(Test-Path -LiteralPath $output){throw 'Output directory already exists; preserve previous captures'}
$occam=Join-Path $RazorDirectory 'PSP2Occam.exe'
$interop=Join-Path $TargetManagerDirectory 'Interop.PSP2TMAPILib.dll'
if(!(Test-Path -LiteralPath $occam) -or !(Test-Path -LiteralPath $interop)){
    throw 'Installed Razor and TMServer are required; supply their directories'
}
Add-Type -Path $interop
Add-Type -ReferencedAssemblies $interop -TypeDefinition @'
using System;
using System.Collections.Generic;
using PSP2TMAPILib;
public class RazorSegment {
    public uint @base {get;set;}
    public uint size {get;set;}
    public uint attributes {get;set;}
}
public class RazorModule {
    public string name {get;set;}
    public uint fingerprint {get;set;}
    public List<RazorSegment> segments {get;set;}
}
public class RazorRuntimeIdentity {
    public RazorModule runtime_module {get;set;}
    public List<RazorModule> runtime_modules {get;set;}
}
public static class RazorProcessIdentity {
    public static string PathOf(uint pid) {
        PSP2TMAPI tm=new PSP2TMAPI();
        try {
            tm.CheckCompatibility((uint)eCompatibleVersion.BuildVersion);
            foreach(IProcessInfo process in tm.Targets.DefaultTarget.ProcessInfoSnapshot)
                if(process.Id==pid) return process.Path;
            throw new Exception("Capture process no longer exists");
        } finally {tm.Dispose();}
    }
    public static bool SameLoadedProcess(uint pid, string loadedPath,
                                         uint actualPid, string actualPath) {
        return pid==actualPid && !String.IsNullOrEmpty(loadedPath)
            && String.Equals(loadedPath,actualPath,StringComparison.OrdinalIgnoreCase);
    }
    // Keep COM objects and paths out of metadata. Preserve enumeration order;
    // ambiguous executable identity must fail rather than choose a module.
    public static RazorRuntimeIdentity SelectModules(IEnumerable<RazorModule> modules) {
        var result=new RazorRuntimeIdentity {runtime_modules=new List<RazorModule>()};
        if(modules!=null) {
            foreach(RazorModule module in modules) {
                if(module==null)throw new Exception("Invalid runtime module record");
                if(module.name=="jsrf-native") {
                    if(result.runtime_module!=null)
                        throw new Exception("Duplicate JSRF profiling modules");
                    result.runtime_module=module;
                }
                result.runtime_modules.Add(module);
            }
        }
        if(result.runtime_module==null)
            throw new Exception("JSRF profiling module no longer exists");
        return result;
    }
    public static RazorRuntimeIdentity RuntimeOf(uint pid, string loadedPath) {
        PSP2TMAPI tm=new PSP2TMAPI();
        try {
            tm.CheckCompatibility((uint)eCompatibleVersion.BuildVersion);
            foreach(IProcessInfo process in tm.Targets.DefaultTarget.ProcessInfoSnapshot) {
                if(process.Id!=pid)continue;
                // Recheck the path already admitted by the SELF hash gate.
                if(!SameLoadedProcess(pid,loadedPath,process.Id,process.Path))
                    throw new Exception("Capture process executable changed");
                var modules=new List<RazorModule>();
                foreach(IModule module in process.ProcessInterface.Modules) {
                    var record=new RazorModule {name=module.Name, fingerprint=module.Fingerprint,
                                                segments=new List<RazorSegment>()};
                    foreach(ISegmentInfo segment in module.ModuleSegments)
                        record.segments.Add(new RazorSegment { @base=segment.BaseAddress,
                            size=segment.Size,attributes=segment.Attributes});
                    modules.Add(record);
                }
                return SelectModules(modules);
            }
            throw new Exception("JSRF profiling module no longer exists");
        } finally {tm.Dispose();}
    }
}
'@
$loaded=[RazorProcessIdentity]::PathOf($ProcessId)
if(!$loaded.StartsWith('host0:',[StringComparison]::OrdinalIgnoreCase)){
    throw 'Launch the profiling executable through host0 before capturing'
}
$loadedFile=$loaded.Substring(6)
$selfHash=(Get-FileHash -LiteralPath $self -Algorithm SHA256).Hash
if((Get-FileHash -LiteralPath $loadedFile -Algorithm SHA256).Hash -ne $selfHash){
    throw 'Razor SELF differs from the executable loaded by the selected PID'
}
$runtime=[RazorProcessIdentity]::RuntimeOf($ProcessId,$loaded)
New-Item -ItemType Directory -Path $output | Out-Null
$capture=Join-Path $output 'cpu.rzr'
$database=Join-Path $output 'cpu.db'
$metadata=[ordered]@{
    process_id=$ProcessId; loaded_path=$loaded; self_sha256=$selfHash;
    self_path=$self; phase=$Phase; requested_seconds=$lengthMs/1000.0;
    requested_milliseconds=$lengthMs; mode=$Mode; buffer_size=$BufferSize;
    screenshots=$false; wrap_buffer=$false;
    capture_started_utc=[DateTime]::UtcNow.ToString('o');
    runtime_module=$runtime.runtime_module;
    note='Capture overhead is excluded from production FPS.'
}
# Optional additive metadata; existing runtime_module remains the executable identity.
if($null -ne $runtime.runtime_modules){$metadata['runtime_modules']=$runtime.runtime_modules}
$metadata | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $output 'capture.json') -Encoding UTF8
$tmCtrl=Join-Path $TargetManagerDirectory 'psp2ctrl.exe'
$memoryMode=& $tmCtrl get-setting bootparam:/memory_size_switch
if($LASTEXITCODE){throw 'Cannot read device memory mode for capture metadata'}
$metadata['memory_mode']=($memoryMode -join "`n").Trim()
$metadata | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $output 'capture.json') -Encoding UTF8
$captureArgs=@('cpu-trace',$capture,"--pid=$ProcessId","--elf=$self","--mode=$Mode",
    "--length=$lengthMs",'--frames=0','--listen=none',"--buffer-size=$BufferSize",
    '--take-screenshots=no','--wrap-buffer=no','--no-interactive',
    "--log=$(Join-Path $output 'capture-tool.log')")
try {
    # PowerShell 5 represents *ordinary* native stderr progress as error
    # records. Judge Occam by its exit code, preserving stderr in the log.
    $ErrorActionPreference='Continue'
    & $occam @captureArgs *> (Join-Path $output 'capture-console.log')
} finally {$ErrorActionPreference='Stop'}
if($LASTEXITCODE){throw "Razor capture failed ($LASTEXITCODE); see capture logs"}
$exportArgs=@('export',$capture,$database,'--format=sqlite','--no-interactive',
    "--log=$(Join-Path $output 'export-tool.log')")
try {
    $ErrorActionPreference='Continue'
    & $occam @exportArgs *> (Join-Path $output 'export-console.log')
} finally {$ErrorActionPreference='Stop'}
if($LASTEXITCODE){throw "Razor export failed ($LASTEXITCODE); raw capture preserved"}
$metadata['capture_finished_utc']=[DateTime]::UtcNow.ToString('o')
$metadata['capture_sha256']=(Get-FileHash -LiteralPath $capture -Algorithm SHA256).Hash
$metadata['export_sha256']=(Get-FileHash -LiteralPath $database -Algorithm SHA256).Hash
$metadata | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $output 'capture.json') -Encoding UTF8
if($Mode -eq 'pft'){
    # Validate Razor's own timed records. PC HitCount rows cannot establish
    # entry/exit tracing or supply inclusive/exclusive call durations.
    $analysisArgs=@((Join-Path $repo 'tools/razor/analyze_pft.py'),$database,
        '--output',(Join-Path $output 'report'),'--capture-metadata',(Join-Path $output 'capture.json'),
        '--native-log',(Join-Path $output 'export-tool.log'))
}else{
    $analysisArgs=@((Join-Path $repo 'tools/razor/analyze_cpu.py'),$database,'--output',(Join-Path $output 'report'),
        '--self',$self,'--capture-metadata',(Join-Path $output 'capture.json'))
    if($Demangler){$analysisArgs+=@('--demangler',$Demangler)}
}
& python @analysisArgs
if($LASTEXITCODE){throw 'CPU analysis failed; capture/export preserved'}
Write-Output "CPU capture and analysis: $output"
