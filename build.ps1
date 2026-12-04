# Builds BD Neon from source into out\BDNeon-Setup.exe
# Needs: Python 3 with Pillow, MinGW-w64 g++ (64-bit) with windres.
# Usage:  powershell -ExecutionPolicy Bypass -File build.ps1
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$app = "$root\app"

# compiler: PATH first, then the usual MinGW-w64 folders
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    foreach ($d in 'C:\mingw64\bin', 'C:\mingw64_root\mingw64\bin', 'C:\msys64\mingw64\bin') {
        if (Test-Path "$d\g++.exe") { $env:Path = "$d;$env:Path"; break }
    }
}
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) { throw 'g++ (MinGW-w64) not found' }

function Step($name, [scriptblock]$cmd) {
    Write-Host "== $name" -ForegroundColor Cyan
    & $cmd
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) { throw "$name failed" }
}

Set-Location $root
Step 'themes (wallpaper, cursors, .theme, Lively)' { python build_theme.py }
Step 'folder icons' { python folder_icons.py }
Step 'special folder, drive and file icons' { $env:SYS_ONLY = '0'; $env:FILES_ONLY = '0'; python more_icons.py }
Step 'system icons' { $env:SYS_ONLY = '1'; python more_icons.py; $env:SYS_ONLY = '0' }
Step 'folder preview plates' { python thumb_parts.py }

$ver = (Select-String -Path "$app\neonshared.h" -Pattern 'neonhook_v\d+\.dll').Matches[0].Value
Set-Location $app
Step 'resources' {
    windres app.rc -O coff -o app.res
    windres neonhook.rc -O coff -o neonhook.res
}
$flags = '-std=c++17', '-O2', '-s', '-static', '-municode', '-Wall', '-Wno-cast-function-type', '-Wno-unused-variable'
Step 'BDNeon.exe' { g++ @flags -mwindows bdneon.cpp app.res -o BDNeon.exe -lgdiplus -ldwmapi -lwinhttp -lshlwapi -lshell32 -lole32 -loleaut32 -luuid -ladvapi32 }
Step $ver { g++ @flags -shared neonhook.cpp neonhook.res -o $ver -luxtheme -lcomctl32 -lgdi32 -lpsapi }
Step 'inject.exe (dev tool)' { g++ @flags inject.cpp -o inject.exe }
Step '32-bit hook + BDNeon32.exe (MSVC x86)' { & "$app\build32.ps1" }
$ver32 = (Select-String -Path "$app\neonshared.h" -Pattern 'neonhook32_v\d+\.dll').Matches[0].Value
Set-Location $root
Step 'payload' { python pack_payload.py $ver $ver32 }
Set-Location $app
Step 'setup' {
    windres setup.rc -O coff -o setup.res
    g++ @flags -mwindows setup.cpp setup.res -o BDNeon-Setup.exe -lole32 -luuid -lshell32 -ladvapi32
}
New-Item -ItemType Directory -Force "$root\out" | Out-Null
Copy-Item "$app\BDNeon-Setup.exe" "$root\out\" -Force
Write-Host "done: out\BDNeon-Setup.exe" -ForegroundColor Green
