@echo off
setlocal EnableExtensions

rem One-click installer for the RDR1 D3D12 patch.
rem Copy this file, uninstall.bat and d3d12.dll anywhere, then run:
rem   install.bat "D:\Games\Red Dead Redemption"
rem or drop all three files into the game folder and double-click install.bat.

set "SRC=%~dp0d3d12.dll"
if not exist "%SRC%" (
    echo [X] d3d12.dll was not found next to this script.
    echo     Keep install.bat, uninstall.bat and d3d12.dll together.
    exit /b 1
)

set "GAME=%~1"
if "%GAME%"=="" set "GAME=%~dp0"
if "%GAME:~-1%"=="\" set "GAME=%GAME:~0,-1%"

if not exist "%GAME%\RDR.exe" (
    echo [X] RDR.exe was not found in "%GAME%".
    echo.
    echo     Usage: install.bat "D:\Games\Red Dead Redemption"
    echo     Or drop this script into the folder that contains RDR.exe.
    exit /b 1
)

set "DST=%GAME%\d3d12.dll"

if /i "%SRC%"=="%DST%" (
    echo [OK] d3d12.dll is already installed in "%GAME%".
    exit /b 0
)

if exist "%DST%" (
    call :BackupExisting
    if errorlevel 1 exit /b 1
)

copy /y "%SRC%" "%DST%" >nul
if errorlevel 1 (
    echo [X] Could not write "%DST%".
    echo     Close the game and try again. If the game folder is protected,
    echo     run this script as Administrator.
    exit /b 1
)

echo [OK] Installed "%DST%"
echo      Launch RDR.exe normally. Run uninstall.bat to revert.
exit /b 0

:BackupExisting
set "TS="
for /f "delims=" %%I in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmmss" 2^>nul') do set "TS=%%I"
if not defined TS set "TS=%RANDOM%"
copy /y "%DST%" "%DST%.bak-%TS%" >nul
if errorlevel 1 (
    echo [!] Could not back up the existing d3d12.dll; not overwriting it.
    exit /b 1
)
echo [i] Existing d3d12.dll backed up to d3d12.dll.bak-%TS%
exit /b 0
