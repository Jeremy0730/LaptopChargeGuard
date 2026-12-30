# Build LaptopChargeGuard with native Microsoft Visual C++ (MSVC, x64).
# Run from a "x64 Native Tools" / Visual Studio Developer PowerShell:
#   powershell -ExecutionPolicy Bypass -File scripts\build-msvc.ps1
# -Stage App / Setup builds one half, so that CI can sign the program before it is embedded in the installer.
param([ValidateSet('All', 'App', 'Setup')][string]$Stage = 'All')
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..')

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    throw 'cl.exe not found. Open an x64 Visual Studio Developer PowerShell (or run ilammy/msvc-dev-cmd) first.'
}

$versionHeader = Get-Content -Raw src/version.h
$versionStr = [regex]::Match($versionHeader, 'LCG_VERSION_STR "([\d.]+)"').Groups[1].Value
$versionNum = [regex]::Match($versionHeader, 'LCG_VERSION_NUM ([\d,]+)').Groups[1].Value
if (-not $versionStr -or $versionNum -ne (($versionStr -replace '\.', ',') + ',0')) {
    throw "src/version.h is inconsistent: '$versionStr' / '$versionNum'"
}

if ($Stage -ne 'Setup') { Remove-Item -Recurse -Force obj -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force -Path bin, obj | Out-Null

$cflags = @('/nologo', '/std:c++17', '/O2', '/MT', '/EHsc', '/utf-8', '/W3',
            '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', '/DWINVER=0x0A00', '/D_WIN32_WINNT=0x0A00', '/DNDEBUG')

$appSrcs = @(
    'src/common.cpp', 'src/config.cpp', 'src/l10n.cpp', 'src/battery.cpp', 'src/sensors.cpp',
    'src/wmi_helper.cpp', 'src/backends.cpp', 'src/privilege.cpp', 'src/updater.cpp',
    'src/tray_icon.cpp', 'src/popup_window.cpp', 'src/fullscreen.cpp', 'src/main.cpp'
)
$appLibs = @('user32.lib', 'gdi32.lib', 'shell32.lib', 'comctl32.lib', 'advapi32.lib', 'setupapi.lib',
             'ole32.lib', 'oleaut32.lib', 'wbemuuid.lib', 'winhttp.lib', 'bcrypt.lib', 'wintrust.lib', 'crypt32.lib', 'uuid.lib')
$setupLibs = @('user32.lib', 'gdi32.lib', 'shell32.lib', 'comctl32.lib', 'advapi32.lib', 'ole32.lib',
               'bcrypt.lib', 'uuid.lib')

if ($Stage -ne 'Setup') {
Write-Host '== Compiling LaptopChargeGuard =='
& cl.exe @cflags /c @appSrcs /Foobj\
if ($LASTEXITCODE -ne 0) { throw "cl.exe failed ($LASTEXITCODE)" }

Push-Location res
& rc.exe /nologo /fo ..\obj\app.res app.rc
$rcExit = $LASTEXITCODE
Pop-Location
if ($rcExit -ne 0) { throw "rc.exe failed ($rcExit)" }

$appObjs = $appSrcs | ForEach-Object { 'obj\' + [IO.Path]::GetFileNameWithoutExtension($_) + '.obj' }
& link.exe /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /OUT:bin\LaptopChargeGuard.exe @appObjs obj\app.res @appLibs
if ($LASTEXITCODE -ne 0) { throw "link.exe failed ($LASTEXITCODE)" }

}
if ($Stage -eq 'App') { return }

Write-Host '== Compiling LaptopChargeGuard-Setup =='
& cl.exe @cflags /c installer\setup_main.cpp /Foobj\setup_main.obj
if ($LASTEXITCODE -ne 0) { throw "cl.exe failed ($LASTEXITCODE)" }

Push-Location res
& rc.exe /nologo /fo ..\obj\setup.res setup.rc
$rcExit = $LASTEXITCODE
Pop-Location
if ($rcExit -ne 0) { throw "rc.exe failed ($rcExit)" }

& link.exe /nologo /SUBSYSTEM:WINDOWS /MACHINE:X64 /OUT:bin\LaptopChargeGuard-Setup.exe obj\common.obj obj\l10n.obj obj\setup_main.obj obj\setup.res @setupLibs
if ($LASTEXITCODE -ne 0) { throw "link.exe failed ($LASTEXITCODE)" }

Get-ChildItem bin\*.exe | Select-Object Name, Length | Format-Table -AutoSize | Out-String | Write-Host
Get-FileHash bin\LaptopChargeGuard.exe, bin\LaptopChargeGuard-Setup.exe -Algorithm SHA256 |
    Select-Object Hash, @{n='File';e={Split-Path $_.Path -Leaf}} | Format-Table -AutoSize | Out-String | Write-Host
