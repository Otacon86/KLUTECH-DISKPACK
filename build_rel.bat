@echo off
setlocal EnableDelayedExpansion

cd /d "%~dp0"

echo ============================================
echo  KLUTECH-DiskPack Release Builder
echo ============================================

if exist "build.bat" (
    call build.bat
    if errorlevel 1 (
        echo FEHLER: build.bat ist fehlgeschlagen. Release abgebrochen.
        exit /b 1
    )
)

where python >nul 2>&1
if errorlevel 1 (
    where py >nul 2>&1
    if errorlevel 1 (
        echo FEHLER: Python wurde nicht gefunden.
        exit /b 1
    )
    py -3 "scripts\release.py" %*
) else (
    python "scripts\release.py" %*
)

if errorlevel 1 (
    echo FEHLER: Release-Skript fehlgeschlagen.
    exit /b 1
)

echo ============================================
echo  Release erfolgreich erstellt.
echo ============================================
exit /b 0