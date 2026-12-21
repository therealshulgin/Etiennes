[CmdletBinding()]
param([switch]$Profile, [switch]$CppOnly, [switch]$ShadersOnly)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    New-Item -ItemType Directory -Force -Path 'studio\bin\shaders','studio\obj' | Out-Null
    if(-not $CppOnly){
        $dxc=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe'
        if (!(Test-Path -LiteralPath $dxc)) { $dxc=(Get-Command dxc.exe -CommandType Application).Source }
        if (!(Test-Path -LiteralPath 'bin\shaders\Integrer.cso')) {& .\shaders\build-shaders.ps1}
        Copy-Item -Path 'bin\shaders\*.cso' -Destination 'studio\bin\shaders'
        function Build-StudioKernel([string]$src,[string]$entry,[string]$target,[string]$name,[string[]]$defines){
            $opts=@('-nologo','-O3','-WX','-HV','2021','-T',$target,'-E',$entry,'-Fo',("studio\bin\shaders\"+$name+'.cso'))
            foreach ($def in $defines){$opts+=@('-D',($def+'=1'))}
            & $dxc @opts $src
            if ($LASTEXITCODE) {throw "DXC error in $entry"}
        }
        Build-StudioKernel 'shaders/CameraID.hlsl' CameraID ps_6_0 CameraID @()
        Build-StudioKernel 'shaders/Defile.hlsl' Direct cs_6_0 CompactDirect @('DIRECT','CHAMP_DETAIL','CHAMP_COMPACT','CHAMP_FAST')
        Build-StudioKernel 'studio/Shadow.hlsl' Project vs_6_0 Project @()
        Build-StudioKernel 'studio/Shadow.hlsl' Mask ps_6_0 Mask @()
        Build-StudioKernel 'shaders/Defile.hlsl' Ombre vs_6_0 DetailOmbre @('SHADOW','CHAMP_DETAIL')
        Build-StudioKernel 'shaders/Defile.hlsl' Direct cs_6_0 DetailDirect @('DIRECT','CHAMP_DETAIL')
        Build-StudioKernel 'shaders/Defile.hlsl' Rendre cs_6_0 DetailFilm @('RENDRE','CHAMP_DETAIL','CHAMP_FAST')
        Build-StudioKernel 'shaders/Defile.hlsl' Integrer cs_6_0 Cinema @('COMPRESS','CHAMP_CINEMA')
        Copy-Item -Path 'bin\*.bin','bin\Defile.wav','bin\placement.txt' -Destination 'studio\bin'
    }
    if(!$ShadersOnly) {
        $where=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        $vs=& $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        $vc=Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
        $cmd='call "'+$vc+'" >nul && cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /permissive- /W4 /DNOMINMAX /DCHAMP_STUDIO /DWIN32_LEAN_AND_MEAN main.cpp renderer.cpp live.cpp /Fo:studio\obj\ /Fe:studio\bin\ChampStudio.exe /link d3d12.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib winmm.lib'
        if($Profile){$cmd=$cmd.Replace('/DCHAMP_STUDIO','/DCHAMP_STUDIO /DCHAMP_PROFILE').Replace('ChampStudio.exe','Profile.exe')}
        & $env:ComSpec /d /c $cmd
        if($LASTEXITCODE){throw 'Studio MSVC build failed'}
    }
}finally{Pop-Location}
