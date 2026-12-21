[CmdletBinding()]
param([switch]$CppOnly, [switch]$Legacy)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path 'bin','obj' | Out-Null
    if(-not $CppOnly){& .\shaders\build-shaders.ps1}
    $source=if(Test-Path -LiteralPath 'assets'){'assets'}else{'../Champ/Defile'}
    foreach($name in @('placement.txt','pose0.bin','pose1.bin','pose2.bin','pose3.bin','ombre0.bin','ombre1.bin','ombre2.bin','ombre3.bin','Defile.wav')){
        Copy-Item -LiteralPath (Join-Path $source $name) -Destination bin
    }
    $where=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs=& $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vc=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $cmd='call "'+$vc+'" >nul && cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /permissive- /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN main.cpp renderer.cpp live.cpp /Fo:obj\ /Fe:bin\Champ12.exe /link d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib winmm.lib'
    & $env:ComSpec /d /c $cmd
    if($LASTEXITCODE){throw 'MSVC build failed'}
    if($Legacy){& .\legacy\build.ps1}
}finally{Pop-Location}
