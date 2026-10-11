param(
    [Parameter(Mandatory=$true)][string]$Self,
    [Parameter(Mandatory=$true)][string]$Snapshot,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [Parameter(Mandatory=$true)][ValidatePattern('^[a-z0-9-]+$')][string]$Name,
    [ValidateSet(40,50,60)][int]$RunSeconds=40,
    [string]$Elf='',
    [string]$SymbolsDirectory='',
    [switch]$GpuVertices,
    [ValidateRange(120,7200)][int]$TimeoutSeconds=1800,
    [string]$TargetManagerDirectory="${env:ProgramFiles(x86)}/SCE/PSP2/Tools/Target Manager Server/bin"
)
# Exploratory production timings, M16-D1. Run with Windows PowerShell 5.
# Device game data, symbols and new_game.txt must already be staged as in M15.
# Each trial starts from a fresh warm snapshot. Full hash/image acceptance is separate.
$ErrorActionPreference='Stop'
$staging=[Diagnostics.Stopwatch]::StartNew()
$source=(Resolve-Path -LiteralPath $Self).Path
$appMetadata=Join-Path (Split-Path -Parent $source) 'sce_sys'
if(!(Test-Path -LiteralPath (Join-Path $appMetadata 'param.sfo'))){
    throw 'SELF is missing adjacent sce_sys/param.sfo; rebuild with JSRF_VITA_BUILD_TARGET=native-self'
}
if(!$SymbolsDirectory){$SymbolsDirectory=Join-Path (Split-Path -Parent $source) 'symbols'}
$symbols=(Resolve-Path -LiteralPath $SymbolsDirectory).Path
foreach($table in @('functions.csv','xdk.csv')){
    if(!(Test-Path -LiteralPath (Join-Path $symbols $table))){throw "Symbols are missing $table"}
}
$snapshotRoot=(Resolve-Path -LiteralPath $Snapshot).Path
$output=[IO.Path]::GetFullPath($OutputDirectory)
$repo=[IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
$repoPrefix=$repo.TrimEnd([char[]]@('\','/'))+[IO.Path]::DirectorySeparatorChar
if($output -eq $repo -or $output.StartsWith($repoPrefix,[StringComparison]::OrdinalIgnoreCase)){
    throw 'Trial artifacts must be outside the repository (AGENTS rule 3)'
}
if(Test-Path -LiteralPath $output){throw 'Output directory already exists; preserve earlier trials'}
foreach($item in @('cache','hdd','partition0.bin')){
    if(!(Test-Path -LiteralPath (Join-Path $snapshotRoot $item))){throw "Snapshot is missing $item"}
}
$ctrl=Join-Path $TargetManagerDirectory 'psp2ctrl.exe'
$runner=Join-Path $TargetManagerDirectory 'psp2run.exe'
$interop=Join-Path $TargetManagerDirectory 'Interop.PSP2TMAPILib.dll'
foreach($tool in @($ctrl,$runner,$interop)){
    if(!(Test-Path -LiteralPath $tool)){throw "Missing Target Manager tool: $tool"}
}
Add-Type -Path $interop
Add-Type -ReferencedAssemblies $interop -TypeDefinition @'
using System;
using PSP2TMAPILib;
public static class VitaTrialGuard {
    public static void Check() {
        PSP2TMAPI tm=new PSP2TMAPI();
        try {
            tm.CheckCompatibility((uint)eCompatibleVersion.BuildVersion);
            foreach(IProcessInfo p in tm.Targets.DefaultTarget.ProcessInfoSnapshot)
                if(!String.Equals(p.Path,"vs0:vsh/shell/shell.self",StringComparison.OrdinalIgnoreCase))
                    throw new Exception("Application active: "+p.Path);
        } finally {tm.Dispose();}
    }
}
'@
[VitaTrialGuard]::Check()
[IO.Directory]::CreateDirectory($output) | Out-Null
& $ctrl get-setting bootparam:/memory_size_switch > (Join-Path $output 'memory-setting.log') 2>&1
if($LASTEXITCODE){throw 'Device memory setting could not be recorded'}
$frozenSelf=Join-Path $output 'eboot.bin'
Copy-Item -LiteralPath $source -Destination $frozenSelf
Copy-Item -LiteralPath $symbols -Destination (Join-Path $output 'symbols') -Recurse
Copy-Item -LiteralPath $appMetadata -Destination (Join-Path $output 'sce_sys') -Recurse
if($Elf){Copy-Item -LiteralPath (Resolve-Path -LiteralPath $Elf).Path -Destination (Join-Path $output 'jsrf-native.elf')}
# Record the exact local snapshot without copying its game data into source control.
$snapshotPrefix=$snapshotRoot.TrimEnd([char[]]@('\','/'))+[IO.Path]::DirectorySeparatorChar
$manifest=@(Get-ChildItem -LiteralPath $snapshotRoot -File -Recurse | Sort-Object FullName | ForEach-Object {
    [ordered]@{Path=$_.FullName.Substring($snapshotPrefix.Length);Bytes=$_.Length;
        Sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}
})
$manifest | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $output 'snapshot.json') -Encoding UTF8
# A unique directory prevents one run from inheriting saves or cache writes from another.
$runName="native-$Name-$([Guid]::NewGuid().ToString('N').Substring(0,8))"
$userdata="ux0:data/jsrf/verify-$runName"
& $ctrl mkdir $userdata > (Join-Path $output 'mkdir.log') 2>&1
if($LASTEXITCODE){throw 'Userdata staging failed'}
foreach($item in @('cache','hdd')){
    & $ctrl cp -R (Join-Path $snapshotRoot $item) $userdata > (Join-Path $output "copy-$item.log") 2>&1
    if($LASTEXITCODE){throw "Snapshot directory copy failed: $item"}
}
& $ctrl cp (Join-Path $snapshotRoot 'partition0.bin') "$userdata/partition0.bin" > (Join-Path $output 'copy-partition.log') 2>&1
if($LASTEXITCODE){throw 'Snapshot partition copy failed'}
$options=@"
--renderer gles2
--deterministic
--unpaced
--run-for $RunSeconds
--userdata $userdata
--input-script ux0:data/jsrf/new_game.txt
--log ux0:data/jsrf/$runName.log
"@
$config=Join-Path $output 'jsrf.cfg'
if($GpuVertices){$options += [Environment]::NewLine + '--gpu-vertices'}
[IO.File]::WriteAllText($config,$options)
& $ctrl cp $config ux0:data/jsrf/jsrf.cfg > (Join-Path $output 'copy-config.log') 2>&1
if($LASTEXITCODE){throw 'Options copy failed'}
[VitaTrialGuard]::Check()
$metadata=[ordered]@{Name=$runName;RunSeconds=$RunSeconds;GpuVertices=[bool]$GpuVertices;SelfSha256=(Get-FileHash -LiteralPath $frozenSelf).Hash;
    ParamSfoSha256=(Get-FileHash -LiteralPath (Join-Path $output 'sce_sys/param.sfo')).Hash;
    SnapshotManifestSha256=(Get-FileHash -LiteralPath (Join-Path $output 'snapshot.json')).Hash;
    DeviceLog="ux0:data/jsrf/$runName.log";StagingMs=$staging.ElapsedMilliseconds}
if($Elf){$metadata.ElfSha256=(Get-FileHash -LiteralPath (Join-Path $output 'jsrf-native.elf')).Hash}
$metadata | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'trial.json') -Encoding UTF8
$staging.Stop()
$execution=[Diagnostics.Stopwatch]::StartNew()
# Do not reboot, suspend or kill applications. A failed/timed-out launch needs an ownership check.
$ErrorActionPreference='Continue'
& $runner /device:host0 /console:all /ttyFormat:text "/timeout:$TimeoutSeconds" /elf $frozenSelf > (Join-Path $output 'console.log') 2>&1
$runExit=$LASTEXITCODE
$execution.Stop()
$metadata.ExecutionMs=$execution.ElapsedMilliseconds
$metadata.LaunchExitCode=$runExit
& $ctrl cp $metadata.DeviceLog (Join-Path $output 'game.log') > (Join-Path $output 'fetch-log.log') 2>&1
$metadata.LogFetchExitCode=$LASTEXITCODE
$metadata | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'trial.json') -Encoding UTF8
Write-Output "Trial $runName`: staging $($metadata.StagingMs) ms, execution $($metadata.ExecutionMs) ms, launch exit $runExit"
exit $runExit
