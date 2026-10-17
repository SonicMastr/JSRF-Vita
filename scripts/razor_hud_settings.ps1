param([string]$OutputFile)

# Razor User's Guide v3.600 pp.92-96: visible GPU job timelines and buffer usage.
# HUD/TTY/TRACE/LIVE are exclusive modes; put the enabled HUD mode last.
$ErrorActionPreference = 'Stop'
$settings = @'
ENABLE = 1
TTY = 0
CSVTTY = 0
XMLTTY = 0
TRACE = 0
LIVE = 0
CPU_HUD = 0
GPU_HUD = 1
HUD_CORES = 4
HUD_FIRMWARE = 0
HUD_DISPLAY_FRAMES = 2
HUD_SCENE_COLOR_MODE = 0
HUD = 1
'@
# HUD_CORES describes the four GPU cores, not the application's CPU affinity.
if ($OutputFile) {
    $path = [IO.Path]::GetFullPath($OutputFile)
    if (Test-Path -LiteralPath $path) { throw 'Preserve existing HUD settings; choose a new output file' }
    [IO.File]::WriteAllText($path, $settings, [Text.UTF8Encoding]::new($false))
} else {
    Write-Output $settings
}
