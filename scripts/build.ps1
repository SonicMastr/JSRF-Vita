# Configures, builds and (unless -NoTest) tests one CMake preset inside the
# Visual Studio developer shell for the preset's architecture.
param(
    [string]$Preset = "win-x86-debug",
    [switch]$NoTest,
    [string]$Xbe = ""
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$arch = if ($Preset -like "*x64*") { "x64" } else { "x86" }

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw "Visual Studio with C++ tools not found (vswhere returned nothing)" }
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Import-Module (Join-Path $vs "Common7\Tools\Microsoft.VisualStudio.DevShell.dll")
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$arch -host_arch=x64" | Out-Null

if ($Xbe) { $env:JSRF_XBE = $Xbe }
Push-Location $repo
try {
    cmake --preset $Preset
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    cmake --build --preset $Preset
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    if (-not $NoTest) {
        ctest --preset $Preset
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
} finally {
    Pop-Location
}
