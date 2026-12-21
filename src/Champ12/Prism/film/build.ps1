[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path 'obj','..\studio\bin' | Out-Null
    $where = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'MSVC x64 tools not found.' }
    $vc = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $cmd = 'call "'+$vc+'" >nul && cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /permissive- /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DCHAMP_STUDIO Film.cpp /Fo:obj\Film.obj /Fe:..\studio\bin\Film.exe /link d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib winmm.lib'
    & $env:ComSpec /d /c $cmd
    if ($LASTEXITCODE) { throw 'Film build failed.' }
} finally {
    Pop-Location
}
