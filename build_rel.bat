@echo off
setlocal EnableDelayedExpansion

cd /d "%~dp0"

echo ============================================
echo  KLUTECH-DiskPack Release Builder
echo ============================================

set "BUILD_ARG=dos"
if /I "%~1"=="win" set "BUILD_ARG=win"
if /I "%~1"=="all" set "BUILD_ARG="

if exist "build.bat" (
    if defined BUILD_ARG (
        call build.bat %BUILD_ARG%
    ) else (
        call build.bat
    )
    if errorlevel 1 (
        echo FEHLER: build.bat ist fehlgeschlagen. Release abgebrochen.
        exit /b 1
    )
)

where python >nul 2>&1
if not errorlevel 1 (
    python "scripts\release.py" %*
) else (
    where py >nul 2>&1
    if errorlevel 1 (
        echo FEHLER: Python wurde nicht gefunden.
        exit /b 1
    )
    py -3 "scripts\release.py" %*
)

if errorlevel 1 (
    echo FEHLER: Release-Skript fehlgeschlagen.
    exit /b 1
)

echo ============================================
echo  Release erfolgreich erstellt.
echo ============================================
exit /b 0