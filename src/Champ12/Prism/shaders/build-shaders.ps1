[CmdletBinding()]
param(
    [string]$Dxc = "",
    [switch]$BaselineOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (-not $Dxc) {
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $compiler = Get-ChildItem -Path "$kits\*\x64\dxc.exe" -ErrorAction SilentlyContinue |
        Sort-Object -Property @{ Expression = { [version]$_.Directory.Parent.Name } } -Descending |
        Select-Object -First 1
    if ($compiler) {
        $Dxc = $compiler.FullName
    } else {
        $Dxc = (Get-Command dxc.exe -CommandType Application -ErrorAction Stop).Source
    }
}
$src = Join-Path $PSScriptRoot 'Defile.hlsl'
$out = Join-Path (Split-Path -Parent $PSScriptRoot) 'bin\shaders'
New-Item -ItemType Directory -Path $out -Force | Out-Null
Write-Host "DXC $Dxc"
function Build-ChampShader {
    param([string]$Entry, [string]$Macro, [string]$Stage = "cs", [string]$Prefix = "")
    $name = "$Prefix$Entry.cso"
    $opts = @('-nologo', '-T', "${Stage}_6_0", '-E', $Entry, '-D', "$Macro=1",
              '-HV', '2021', '-O3', '-WX', '-Fo', (Join-Path $out $name))
    if ($Prefix) { $opts += @('-D', "CHAMP_$($Prefix.ToUpperInvariant())=1") }
    & $Dxc @opts $src
    if ($LASTEXITCODE -ne 0) { throw "DXC failed for $name (exit $LASTEXITCODE)." }
    Write-Host "  $name"
}
Build-ChampShader Integrer COMPRESS
Build-ChampShader Afficher AFFICHER
Build-ChampShader Ombre SHADOW vs
Build-ChampShader Direct DIRECT
Build-ChampShader Silhouette MANNEQUIN vs
Build-ChampShader Porcelaine MANNEQUIN ps
Build-ChampShader Rendre RENDRE
if (-not $BaselineOnly) {
    Build-ChampShader Integrer COMPRESS cs Fast
    Build-ChampShader Direct DIRECT cs Fast
    Build-ChampShader Afficher AFFICHER cs Fast
    Build-ChampShader Rendre RENDRE cs Fast
    Build-ChampShader Rendre RENDRE cs Lean
}
