param(
    [ValidateRange(0,53)][int]$MetricsGroup=45,
    [ValidateSet('low','medium','high')][string]$Rate='high',
    [ValidateSet('low','medium','high')][string]$Size='high',
    [Parameter(Mandatory=$true)][ValidateRange(1,1000000)][int]$StopFrame,
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9_.-]*$')][string]$TraceName='jsrf-gpu-draws',
    [string]$OutputFile
)
# Razor User's Guide v3.600 pp.98-100,114-116. Group45 correlates fragment
# work to draws, group43 vertex work. Group0 is the overview group; actual
# trace176 passes the required Vertex/Fragment Processing Job Active check.
# A group number alone does not establish a usable capture: validate the
# resulting PMON (notes/2026-10-14-m16-gpu-activity-o3.md). Sampled hardware
# activity may overlap and does not establish complete per-draw timing.
$ErrorActionPreference='Stop'
$settings=@"
ENABLE = 1
HUD = 0
TTY = 0
CSVTTY = 0
XMLTTY = 0
LIVE = 0
CPU_HUD = 0
GPU_HUD = 1
TRACE_RATE = $($Rate.ToLowerInvariant())
TRACE_SIZE = $($Size.ToLowerInvariant())
TRACE_METRICS_GROUP = $MetricsGroup
TRACE_STOP = $StopFrame
TRACE_FILENAME = host0:$TraceName
TRACE_FILENAME_COUNT_LEN = 0
TRACE = 1
"@
if($OutputFile){
    $path=[IO.Path]::GetFullPath($OutputFile)
    if(Test-Path -LiteralPath $path){throw 'Preserve the existing HUD settings; choose a new output file'}
    [IO.File]::WriteAllText($path,$settings,(New-Object Text.UTF8Encoding $false))
}else{
    Write-Output $settings
}
