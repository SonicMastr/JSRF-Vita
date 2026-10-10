# Configures, builds and (unless -NoTest) tests one CMake preset inside the
# Visual Studio developer shell for the preset's architecture.
param(
    [string]$Preset = "win-x86-debug",
    [switch]$NoTest,
    [string]$Xbe = "",
    [string[]]$Target = @(),
    [string]$TestRegex = "",
    [string]$NativeVertexSource = ""
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
# Presets whose name contains "x64" need the x64 compiler; everything else (win-x86-*) needs the x86 one.
# The host must be 32-bit (spec 6.1), so x86 is the default.
$arch = if ($Preset -like "*x64*") { "x64" } else { "x86" }

# vswhere.exe ships with the Visual Studio Installer at a fixed location; it finds the newest install
# (Build Tools included) without hard-coding a Visual Studio version or edition.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw "Visual Studio with C++ tools not found (vswhere returned nothing)" }
# VsDevCmd (run inside Enter-VsDevShell) calls vswhere.exe by bare name, so put it on PATH; otherwise every
# run prints "'vswhere.exe' is not recognized".
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
# Enter-VsDevShell sets up cl, link, ml and the INCLUDE/LIB paths for the requested target architecture.
# -arch is the target (x86 or x64); -host_arch=x64 runs the 64-bit compiler binaries on this machine. The
# target is chosen here, not by CMake. The environment accumulates inside one process, so run each preset
# in its own PowerShell process (AGENTS.md "Building and testing").
Import-Module (Join-Path $vs "Common7\Tools\Microsoft.VisualStudio.DevShell.dll")
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$arch -host_arch=x64" | Out-Null

# JSRF_XBE tells the tests where the real default.xbe is; tests that need it skip when it is unset.
if ($Xbe) { $env:JSRF_XBE = $Xbe }
Push-Location $repo
try {
    cmake --preset $Preset "-DJSRF_NATIVE_VERTEX_SOURCE=$NativeVertexSource"
    # Native commands do not throw on failure; propagate each step's exit code so the caller sees it.
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $buildArguments = @('--build', '--preset', $Preset)
    if ($Target.Count) { $buildArguments += @('--target') + $Target }
    & cmake @buildArguments
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    if (-not $NoTest) {
        $testArguments = @('--preset', $Preset)
        if ($TestRegex) { $testArguments += @('-R', $TestRegex) }
        & ctest @testArguments
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
} finally {
    Pop-Location
}
