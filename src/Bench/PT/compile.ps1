$ErrorActionPreference='Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $kit=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe'
    foreach ($entry in @('Trace','Film')) {
        & $kit -T cs_6_5 -E $entry -Fo "$entry.cso" -O3 PT.hlsl
        if ($LASTEXITCODE) {throw "DXC error in $entry"}
    }
    $where=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs=& $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vc=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $cmd='call "'+$vc+'" >nul && cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN PT.cpp /Fo:PTNative.obj /Fe:PT.exe /link d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib'
    & $env:ComSpec /d /c $cmd
    if ($LASTEXITCODE) {throw 'MSVC error'}
} finally {
    Pop-Location
}
