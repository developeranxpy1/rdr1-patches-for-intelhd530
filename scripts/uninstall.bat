@echo off
setlocal EnableExtensions

rem Removes the app-local d3d12.dll installed by install.bat.
rem Usage: uninstall.bat "D:\Games\Red Dead Redemption"
rem        or drop it into the game folder and double-click.

set "GAME=%~1"
if "%GAME%"=="" set "GAME=%~dp0"
if "%GAME:~-1%"=="\" set "GAME=%GAME:~0,-1%"

set "DST=%GAME%\d3d12.dll"
if not exist "%DST%" (
    echo [i] No d3d12.dll in "%GAME%" - nothing to remove.
    exit /b 0
)

del /f /q "%DST%"
if errorlevel 1 (
    echo [X] Could not delete "%DST%".
    echo     Close the game and try again.
    exit /b 1
)

echo [OK] Removed "%DST%"
echo      RDR.exe will use the system D3D12 runtime again.
echo      Backups (d3d12.dll.bak-*) were left untouched.
exit /b 0
