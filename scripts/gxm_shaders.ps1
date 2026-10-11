# Compile synthetic native-GXM bring-up shaders offline with an installed SDK.
# Generated GXP/SDB and the identity manifest stay in ignored build storage.
param(
    [Parameter(Mandatory = $true)][string]$Compiler,
    [Parameter(Mandatory = $true)][string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$compilerPath = (Resolve-Path -LiteralPath $Compiler).Path
$outputPath = [System.IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
$sources = Join-Path $repo 'libs/rhi/src/gxm/shaders'
$version = (& $compilerPath -version 2>&1 | Out-String).Trim()
if ($LASTEXITCODE) { throw 'GXM compiler version query failed' }
$records = @()
foreach ($shader in @('diagnostic.vert', 'diagnostic.frag', 'present.vert', 'present.frag', 'texture.vert', 'texture.frag', 'texture_linear.frag', 'combiner.vert', 'combiner.frag', 'diagnostic_point.vert', 'texture_point.vert', 'combiner_point.vert', 'fixed_function.vert')) {
    # M16-D8: only the measured full fragment changes optimization level.
    # Keep all precision guards, and retain O1 for the other qualified programs.
    $optimization = if ($shader -eq 'combiner.frag') { '-O2' } else { '-O1' }
    $arguments = @($optimization, '-nofastmath', '-bestprecision', '-nofastint', '-Werror')
    $stage = $shader.Split('.')[1]
    $source = Join-Path $sources "$shader.cg"
    $binary = Join-Path $outputPath "$shader.gxp"
    $symbols = Join-Path $outputPath "$shader.sdb"
    $profile = if ($stage -eq 'vert') { 'sce_vp_psp2' } else { 'sce_fp_psp2' }
    & $compilerPath @arguments -profile $profile -sdb $symbols -o $binary $source
    if ($LASTEXITCODE) { throw "GXM $stage compilation failed" }
    $records += [ordered]@{
        shader = $shader; stage = $stage; profile = $profile; arguments = $arguments
        source_sha256 = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
        gxp_sha256 = (Get-FileHash -LiteralPath $binary -Algorithm SHA256).Hash
        sdb_sha256 = (Get-FileHash -LiteralPath $symbols -Algorithm SHA256).Hash
    }
}
$manifest = [ordered]@{
    schema = 1; compiler_version = $version
    compiler_sha256 = (Get-FileHash -LiteralPath $compilerPath -Algorithm SHA256).Hash
    shaders = $records
    sampling_sha256 = (Get-FileHash -LiteralPath (Join-Path $sources 'sampling.cginc') -Algorithm SHA256).Hash
}
$json = $manifest | ConvertTo-Json -Depth 5
[System.IO.File]::WriteAllText((Join-Path $outputPath 'identity.json'), $json + "`n", [System.Text.UTF8Encoding]::new($false))
Write-Output "Offline GXM shaders and Razor SDBs: $outputPath"
