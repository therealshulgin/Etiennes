param([string]$Output = "Defile.exe")
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    & g++ -std=c++17 -O2 -Wall -Wextra -static -municode -finput-charset=UTF-8 Defile.cpp -o $Output -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -lwindowscodecs -lole32 -luuid -luser32 -lwinmm
    if ($LASTEXITCODE -ne 0) { throw "Echec de la compilation ($LASTEXITCODE)." }
}
finally {
    Pop-Location
}
