[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $locator = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'MSVC x64 tools not found' }
    $vc = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $options = 'cl /c /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /permissive- /W4 /DNOMINMAX /DCHAMP_STUDIO /DWIN32_LEAN_AND_MEAN'
    New-Item -ItemType Directory -Force -Path obj | Out-Null
    $commands = @(
        ('call "' + $vc + '" >nul')
        ($options + ' /DEXACT_ORIGINAL engine.cpp /Fo:obj\original.obj')
        ($options + ' engine.cpp /Fo:obj\prism.obj')
        ($options + ' main.cpp /Fo:obj\main.obj')
        'link /nologo /INCREMENTAL:NO /OUT:MatrixCheck.exe obj\original.obj obj\prism.obj obj\main.obj d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib winmm.lib'
    )
    & $env:ComSpec /d /c ($commands -join ' && ')
    if ($LASTEXITCODE) { throw 'MatrixCheck build failed' }
    & .\MatrixCheck.exe --self-test
    if ($LASTEXITCODE) { throw 'RGB comparison self-test failed' }
} finally {
    Pop-Location
}
