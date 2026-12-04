# Developer helper: rebuild BDNeon.exe + hook dll and swap them into the running install.
# (Full release build with themes/icons/setup: ..\build.ps1)
# Usage: app\deploy.ps1 -Old <hook version that is running now>
param([Parameter(Mandatory)][int]$Old)
$ErrorActionPreference = 'Stop'
$app = $PSScriptRoot
$dst = "$env:LOCALAPPDATA\Microsoft\Windows\Themes\NeonBlack"
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    foreach ($d in 'C:\mingw64\bin', 'C:\mingw64_root\mingw64\bin', 'C:\msys64\mingw64\bin') { if (Test-Path "$d\g++.exe") { $env:Path = "$d;$env:Path"; break } }
}
$dll = (Select-String -Path "$app\neonshared.h" -Pattern 'neonhook_v\d+\.dll').Matches[0].Value
Set-Location $app
windres app.rc -O coff -o app.res
windres neonhook.rc -O coff -o neonhook.res
$flags = '-std=c++17', '-O2', '-s', '-static', '-municode', '-Wall', '-Wno-cast-function-type', '-Wno-unused-variable'
Remove-Item $dll -ErrorAction SilentlyContinue
g++ @flags -shared neonhook.cpp neonhook.res -o $dll -luxtheme -lcomctl32 -lgdi32 -lpsapi
g++ @flags -mwindows bdneon.cpp app.res -o BDNeon.exe -lgdiplus -ldwmapi -lwinhttp -lshlwapi -lshell32 -lole32 -loleaut32 -luuid -ladvapi32
g++ @flags inject.cpp -o inject.exe
if (-not (Test-Path $dll)) { throw 'build failed, nothing deployed' }
& "$app\build32.ps1"
$dll32 = (Select-String -Path "$app\neonshared.h" -Pattern 'neonhook32_v\d+\.dll').Matches[0].Value
Set-Location $app
& .\inject.exe --quit "Local\NeonBlackHookShared_v$Old" | Out-Null
& "$dst\BDNeon.exe" --exit; Start-Sleep 4
Get-Process BDNeon32 -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Copy-Item BDNeon.exe, BDNeon32.exe $dst -Force
# a hook dll of the same version is already loaded in apps (locked) and identical: only copy new versions
foreach ($d in $dll, $dll32) { if (-not (Test-Path "$dst\$d")) { Copy-Item $d $dst } }
Start-Process "$dst\BDNeon.exe" -ArgumentList '--background'; Start-Sleep 3
schtasks /run /tn 'BD Neon Admin Helper' | Out-Null; Start-Sleep 6
"deployed $dll - BDNeon processes: " + @(Get-Process BDNeon).Count + ", in explorer: " + [bool]((Get-Process explorer).Modules | Where-Object ModuleName -eq $dll)
