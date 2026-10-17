# Copies a prepared shader-cache seed (tools/shaderseed/shaderseed.py prepare) to the devkit's program cache, or fetches
# the device's cache records back to the PC to compare them with the seed. README "Preparing the Vita's shader cache
# offline" describes the whole procedure.
#
#   ./scripts/vita_shader_seed.ps1 -Seed <seed folder> [-Directory ux0:data/jsrf/shaders-fvl] [-Replace]
#     (-Directory: the build's JSRF_VITA_SHADER_CACHE_DIR; a seed prepared with --tag goes to that build's folder)
#   ./scripts/vita_shader_seed.ps1 -Fetch <empty PC folder> -Keys <key>[,<key>...] [-Directory ux0:data/jsrf/shaders-fvl]
#
# Staging copies each <key>.bin of the seed into -Directory through TMServer's psp2ctrl, reads it back and compares
# SHA-256. A record already on the device is kept unless -Replace is given: a record the device wrote itself for the
# same key holds the same driver and identity, so it is never worse than the seed's. Run it with the game not running
# (the cache is only read at program creation, and the warm-up plans are scanned at startup). Fetching copies the named
# records from the device, so `shaderseed.py compare` can check them against the seed. The records hold programs made
# from the game's shaders: keep both folders outside the repository.
param(
    [string]$Seed,
    [string]$Fetch,
    [string[]]$Keys,
    [string]$Directory = "ux0:data/jsrf/shaders-fvl",
    [switch]$Replace,
    [string]$Psp2ctrl = "C:\Program Files (x86)\SCE\PSP2\Tools\Target Manager Server\bin\psp2ctrl.exe"
)
$ErrorActionPreference = "Stop"

if (-not (Test-Path $Psp2ctrl)) { throw "psp2ctrl not found: $Psp2ctrl (pass -Psp2ctrl)" }
if ($Directory -notmatch '^ux0:data/jsrf/[A-Za-z0-9][A-Za-z0-9_.-]*$') {
    throw "-Directory must be ux0:data/jsrf/<name>, as JSRF_VITA_SHADER_CACHE_DIR"
}
if ([bool]$Seed -eq [bool]$Fetch) { throw "give -Seed <folder> to stage, or -Fetch <folder> -Keys <keys> to fetch" }

# psp2ctrl writes UTF-16 or UTF-8 depending on the command; a failed copy prints no "Success".
function Invoke-Psp2ctrl([string[]]$Arguments) {
    # Windows PowerShell 5.1 turns a native command's redirected stderr into a terminating error under "Stop";
    # the exit code decides here, so this scope continues.
    $ErrorActionPreference = "Continue"
    $output = (& $Psp2ctrl @Arguments 2>&1 | Out-String) -replace "`0", ""
    if ($LASTEXITCODE -ne 0) { throw "psp2ctrl $($Arguments -join ' ') failed ($LASTEXITCODE): $output" }
    return $output
}

function Get-DeviceRecords {
    $listing = Invoke-Psp2ctrl @("ls", $Directory)
    $names = @{}
    foreach ($match in [regex]::Matches($listing, '(?<![0-9A-Za-z])([0-9a-f]{16})\.bin(?![0-9A-Za-z])')) {
        $names[$match.Groups[1].Value] = $true
    }
    return $names
}

if ($Fetch) {
    if (-not $Keys) { throw "-Fetch needs -Keys" }
    New-Item -ItemType Directory -Force $Fetch | Out-Null
    foreach ($key in ($Keys -split ',')) {
        if ($key -notmatch '^[0-9a-f]{16}$') { throw "not a cache key: $key" }
        $target = Join-Path $Fetch "$key.bin"
        if (Test-Path $target) { throw "$target exists; fetch into an empty folder" }
        Invoke-Psp2ctrl @("cp", "$Directory/$key.bin", $target) | Out-Null
        "fetched $key.bin ($((Get-FileHash -Algorithm SHA256 $target).Hash.ToLower()))"
    }
    return
}

$records = Get-ChildItem -Path $Seed -Filter "*.bin" | Where-Object { $_.BaseName -match '^[0-9a-f]{16}$' } | Sort-Object Name
if (-not $records) { throw "no <key>.bin records in $Seed" }
# A tagged namespace has its own folder (JSRF_VITA_SHADER_CACHE_DIR), which the game creates only when it first
# writes a record. mkdir fails harmlessly when the folder exists; the listing below fails when it still does not.
& { $ErrorActionPreference = "Continue"; & $Psp2ctrl mkdir $Directory 2>&1 | Out-Null }
$present = Get-DeviceRecords
$readback = Join-Path ([System.IO.Path]::GetTempPath()) ("jsrf-seed-readback-" + [guid]::NewGuid())
New-Item -ItemType Directory $readback | Out-Null
$copied = 0; $kept = 0
try {
    foreach ($record in $records) {
        if ($present.ContainsKey($record.BaseName) -and -not $Replace) { $kept++; continue }
        $target = "$Directory/$($record.Name)"
        Invoke-Psp2ctrl @("cp", $record.FullName, $target) | Out-Null
        $back = Join-Path $readback $record.Name
        Invoke-Psp2ctrl @("cp", $target, $back) | Out-Null
        $expected = (Get-FileHash -Algorithm SHA256 $record.FullName).Hash
        if ((Get-FileHash -Algorithm SHA256 $back).Hash -ne $expected) { throw "readback of $target differs from the seed" }
        $copied++
    }
} finally {
    Remove-Item -Recurse -Force $readback
}
"vita_shader_seed: $copied records copied to $Directory and read back exactly; $kept already on the device kept"
