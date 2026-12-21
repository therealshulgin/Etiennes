$ErrorActionPreference='Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path 'demo','obj' | Out-Null
    $where=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs=& $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vc=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $cmd='call "'+$vc+'" >nul && cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /permissive- /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /LD champ.cpp ..\renderer.cpp /Fo:obj\ /Fe:demo\champ.dll /link d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib /IMPLIB:demo\champ.lib && cl /nologo /TC /std:c17 /MT /O2 /W4 example.c /Fo:obj\example.obj /Fe:demo\example.exe /link demo\champ.lib'
    & $env:ComSpec /d /c $cmd
    if($LASTEXITCODE){throw 'SDK build failed'}
    Copy-Item -Path '..\bin\*.bin','..\bin\placement.txt' -Destination 'demo'
    New-Item -ItemType Directory -Force -Path 'demo\shaders' | Out-Null
    Copy-Item -Path '..\bin\shaders\*.cso' -Destination 'demo\shaders'
}finally{Pop-Location}
