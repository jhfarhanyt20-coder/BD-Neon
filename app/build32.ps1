# 32-bit parts (hook dll for 32-bit apps + BDNeon32.exe), built with MSVC x86.
$ErrorActionPreference = 'Stop'
$app = $PSScriptRoot
$vcvars = Get-ChildItem 'C:\Program Files*\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvarsall.bat' -ErrorAction SilentlyContinue |
          Select-Object -First 1 -ExpandProperty FullName
if (-not $vcvars) { throw 'Visual Studio C++ build tools (x86) not found' }
# load the x86 build environment into this PowerShell
cmd /c "`"$vcvars`" x86 >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
$dll32 = (Select-String -Path "$app\neonshared.h" -Pattern 'neonhook32_v\d+\.dll').Matches[0].Value
Push-Location $app
try {
    rc /nologo /fo neonhook32.res neonhook.rc
    if ($LASTEXITCODE) { throw 'rc failed' }
    cl /nologo /O2 /MT /EHsc /LD /DUNICODE /D_UNICODE neonhook.cpp neonhook32.res /Fe:$dll32 /Fo:neonhook32.obj /link /DLL | Where-Object { $_ -match 'error' }
    if (-not (Test-Path $dll32)) { throw "$dll32 build failed" }
    cl /nologo /O2 /MT /EHsc /DUNICODE /D_UNICODE hook32.cpp /Fe:BDNeon32.exe /Fo:hook32.obj /link /SUBSYSTEM:WINDOWS | Where-Object { $_ -match 'error' }
    if (-not (Test-Path BDNeon32.exe)) { throw 'BDNeon32.exe build failed' }
    "built $dll32 and BDNeon32.exe"
} finally { Pop-Location }
