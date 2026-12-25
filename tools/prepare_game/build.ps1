# Builds PrepareGame.exe with the C# compiler that is part of Windows; nothing needs to be installed.
#   build.ps1 [-OutDir <folder>]      default: build\prepare_game in the repository
param([string]$OutDir = "")
$ErrorActionPreference = "Stop"

$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $OutDir) {
    $OutDir = Join-Path $repo "build\prepare_game"
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$exe = Join-Path ((Resolve-Path $OutDir).Path) "PrepareGame.exe"

$csc = Join-Path $env:WINDIR "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (-not (Test-Path $csc)) { $csc = Join-Path $env:WINDIR "Microsoft.NET\Framework\v4.0.30319\csc.exe" }
# the pictures of the buttons, each a resource by its file name
$pictures = Get-ChildItem (Join-Path $repo "buttons\*.png") | ForEach-Object { "/resource:$($_.FullName),$($_.Name)" }
$sources = Get-ChildItem (Join-Path $PSScriptRoot "src\*.cs") | ForEach-Object { $_.FullName }
& $csc /nologo /warnaserror+ /warn:4 /optimize+ /target:winexe /main:PrepareGame.Program "/out:$exe" `
    "/win32manifest:$(Join-Path $PSScriptRoot 'app.manifest')" `
    /r:System.Windows.Forms.dll /r:System.Drawing.dll $pictures $sources
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Output "Built $exe"
