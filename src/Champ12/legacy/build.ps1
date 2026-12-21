$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $bin = Join-Path $PSScriptRoot '..\bin'
    New-Item -ItemType Directory -Path $bin -Force | Out-Null
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$installation) { throw 'MSVC x64 tools not found' }
    $vcvars = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
    $obj = 'Champ11-' + [Guid]::NewGuid().ToString('N') + '.obj'
    try {
        $command = 'call "' + $vcvars + '" >nul && cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /W3 /Fo:' + $obj +
                   ' /Fe:..\bin\Champ11.exe bridge.cpp /link /INCREMENTAL:NO d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib windowscodecs.lib ole32.lib uuid.lib user32.lib winmm.lib'
        & $env:ComSpec /d /c $command
        if ($LASTEXITCODE) { throw 'Champ11 compilation failed' }
    } finally {
        if (Test-Path -LiteralPath $obj) { Remove-Item -LiteralPath $obj }
    }
    Copy-Item -LiteralPath '..\..\Champ\Defile\Defile.hlsl' -Destination $bin
} finally {
    Pop-Location
}
