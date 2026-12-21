# Build one public sample without compiling the benchmark suite.
[CmdletBinding()]
param(
    [ValidateSet('Viewer', 'CExample')]
    [string]$Target = 'Viewer',
    [switch]$Run
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dx12 = Join-Path $root 'src\Champ12'
$scene = Join-Path $root 'src\Champ\Defile'
$viewer = $Target -eq 'Viewer'
$project = if ($viewer) { Join-Path $dx12 'Prism' } else { $dx12 }
$bin = Join-Path $project 'bin'

$finder = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $finder)) { throw 'Install Visual Studio or Build Tools with Desktop development with C++.' }
$vs = & $finder -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio x64 C++ tools were not found.' }

# Use the same compiler for the base and detailed Prism kernels.
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$dxc = Join-Path $kits '10.0.26100.0\x64\dxc.exe'
if (!(Test-Path -LiteralPath $dxc)) {
    $compiler = Get-ChildItem -Path "$kits\10.*\x64\dxc.exe" -ErrorAction SilentlyContinue |
        Sort-Object -Property { [version]$_.Directory.Parent.Name } -Descending |
        Select-Object -First 1
    if (!$compiler) { $compiler = Get-Command dxc.exe -CommandType Application -ErrorAction SilentlyContinue }
    if (!$compiler) { throw 'Install the Windows SDK with DXC or put dxc.exe on PATH.' }
    $dxc = if ($compiler -is [IO.FileInfo]) { $compiler.FullName } else { $compiler.Source }
}

$assets = @('placement.txt','pose0.bin','pose1.bin','pose2.bin','pose3.bin',
            'ombre0.bin','ombre1.bin','ombre2.bin','ombre3.bin')
if ($viewer) { $assets += 'Defile.wav' }
New-Item -ItemType Directory -Force -Path $bin | Out-Null
foreach ($file in $assets) {
    Copy-Item -LiteralPath (Join-Path $scene $file) -Destination $bin
}

$previousPath = $env:PATH
try {
    $env:PATH = (Split-Path -Parent $dxc) + ';' + $previousPath
    & (Join-Path $project 'shaders\build-shaders.ps1') -Dxc $dxc
    if ($viewer) {
        & (Join-Path $project 'studio\build.ps1')
        $exe = Join-Path $project 'studio\bin\ChampStudio.exe'
    } else {
        & (Join-Path $project 'sdk\build.ps1')
        $exe = Join-Path $project 'sdk\demo\example.exe'
    }
} finally {
    $env:PATH = $previousPath
}
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing build output $exe" }
Write-Output "Built $exe"
if (!$Run) { return }

if ($viewer) {
    & $exe --live --cinema --width 1920 --height 1080
    if ($LASTEXITCODE) { throw "Viewer exited with code $LASTEXITCODE." }
} else {
    $png = Join-Path (Split-Path -Parent $exe) ('gallery-' + [guid]::NewGuid().ToString('N') + '.png')
    & $exe $png
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $png -PathType Leaf)) { throw 'The C example could not save the frame.' }
    Write-Output "Saved $png"
}
