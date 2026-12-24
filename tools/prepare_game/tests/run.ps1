# Builds the test program with the compiler that is part of Windows and runs it. Exit code 0: every test passed.
#   run.ps1 [-Only <part of a test's name>]
param([string]$Only = "")
$ErrorActionPreference = "Stop"

$tool = Split-Path -Parent $PSScriptRoot
$repo = Split-Path -Parent (Split-Path -Parent $tool)
$out = Join-Path $repo "build\prepare_game\tests"
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out "PrepareGameTests.exe"

$csc = Join-Path $env:WINDIR "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$sources = @(Get-ChildItem (Join-Path $tool "src\*.cs")) + @(Get-ChildItem (Join-Path $PSScriptRoot "*.cs"))
& $csc /nologo /warnaserror+ /warn:4 /target:exe /main:PrepareGame.Tests.TestMain "/out:$exe" `
    /r:System.Windows.Forms.dll /r:System.Drawing.dll ($sources | ForEach-Object { $_.FullName })
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $exe (Join-Path $out "work") $Only
exit $LASTEXITCODE
