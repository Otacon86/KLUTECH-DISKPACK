@echo off
setlocal EnableDelayedExpansion

cd /d "%~dp0"

set "BIN_DIR=bin"
set "OBJ_WIN=obj\win"
set "OBJ_DOS=obj\dos"
set "TEST_DIR=test_data"
set "ERR_TARGET=%OBJ_DOS%"

if not exist "%BIN_DIR%" mkdir "%BIN_DIR%"
if not exist "%OBJ_WIN%" mkdir "%OBJ_WIN%"
if not exist "%OBJ_DOS%" mkdir "%OBJ_DOS%"
if not exist "%TEST_DIR%" mkdir "%TEST_DIR%"

if not defined WATCOM (
    if exist "C:\WATCOM\binnt\wcl.exe" set "WATCOM=C:\WATCOM"
    if exist "D:\watcom\binnt\wcl.exe" set "WATCOM=D:\watcom"
)

if defined WATCOM (
    set "PATH=%WATCOM%\binnt;%WATCOM%\binw;%PATH%"
    set "INCLUDE=%WATCOM%\h;%WATCOM%\h\nt;src\common;src\pack_win;src\unpack_dos;%INCLUDE%"
)

echo ============================================
echo  KLUTECH-DiskPack Build Script
echo ============================================

if /I "%~1"=="clean" goto :clean
if /I "%~1"=="dos_large_model" goto :build_dos_large_model
if /I "%~1"=="dos_large" goto :build_dos_large_model
if /I "%~1"=="dos" goto :build_dos
if /I "%~1"=="win" goto :build_win

:build_win
set "ERR_TARGET=%OBJ_WIN%"
echo.
echo [1/2] Baue Windows-Tool (%BIN_DIR%\KDPACKWIN.EXE)...

where gcc >nul 2>&1
if not errorlevel 1 goto :win_gcc

where cl >nul 2>&1
if not errorlevel 1 goto :win_cl

where wcl386 >nul 2>&1
if not errorlevel 1 goto :win_watcom

echo FEHLER: Weder gcc, cl noch wcl386 im PATH gefunden. Windows-Build fehlgeschlagen.
goto :fail

:win_gcc
set "WIN_RES="
if exist "src\pack_win\kdpackwin.rc" (
    windres -Isrc\pack_win src\pack_win\kdpackwin.rc -O coff -o "%OBJ_WIN%\kdpackwin.res"
    if errorlevel 1 goto :fail
    set "WIN_RES=%OBJ_WIN%\kdpackwin.res"
)
gcc -O2 -Wall -Wextra -c -Isrc\common -Isrc\pack_win src\common\crc32.c -o "%OBJ_WIN%\crc32.o"
if errorlevel 1 goto :fail
gcc -O2 -Wall -Wextra -c -Isrc\common -Isrc\pack_win src\common\kdp_comp.c -o "%OBJ_WIN%\kdp_comp.o"
if errorlevel 1 goto :fail
gcc -O2 -Wall -Wextra -c -Isrc\common -Isrc\pack_win src\pack_win\kdp_pack_core.c -o "%OBJ_WIN%\kdp_pack_core.o"
if errorlevel 1 goto :fail
gcc -O2 -Wall -Wextra -c -Isrc\common -Isrc\pack_win src\pack_win\kdp_pack_ui.c -o "%OBJ_WIN%\kdp_pack_ui.o"
if errorlevel 1 goto :fail
gcc -O2 "%OBJ_WIN%\crc32.o" "%OBJ_WIN%\kdp_comp.o" "%OBJ_WIN%\kdp_pack_core.o" "%OBJ_WIN%\kdp_pack_ui.o" %WIN_RES% -o "%BIN_DIR%\KDPACKWIN.EXE" -mwindows -lcomctl32 -lshell32 -luser32 -lgdi32
if errorlevel 1 goto :fail
call :collect_err "%OBJ_WIN%"
echo OK: %BIN_DIR%\KDPACKWIN.EXE erstellt.
goto :win_done

:win_cl
set "WIN_RES="
if exist "src\pack_win\kdpackwin.rc" (
    rc /nologo /i src\pack_win /fo"%OBJ_WIN%\kdpackwin.res" src\pack_win\kdpackwin.rc
    if errorlevel 1 goto :fail
    set "WIN_RES=%OBJ_WIN%\kdpackwin.res"
)
cl /nologo /O2 /W3 /c /Isrc\common /Isrc\pack_win /Fo"%OBJ_WIN%\\" src\common\crc32.c src\common\kdp_comp.c src\pack_win\kdp_pack_core.c src\pack_win\kdp_pack_ui.c
if errorlevel 1 goto :fail
link /nologo /SUBSYSTEM:WINDOWS /OUT:"%BIN_DIR%\KDPACKWIN.EXE" "%OBJ_WIN%\crc32.obj" "%OBJ_WIN%\kdp_comp.obj" "%OBJ_WIN%\kdp_pack_core.obj" "%OBJ_WIN%\kdp_pack_ui.obj" %WIN_RES% comctl32.lib shell32.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail
call :collect_err "%OBJ_WIN%"
echo OK: %BIN_DIR%\KDPACKWIN.EXE erstellt.
goto :win_done

:win_watcom
set "WIN_RES="
if exist "src\pack_win\kdpackwin.rc" (
    wrc -q -r -bt=nt -i=src\pack_win -fo="%OBJ_WIN%\kdpackwin.res" src\pack_win\kdpackwin.rc
    if errorlevel 1 goto :fail
    set "WIN_RES=%OBJ_WIN%\kdpackwin.res"
)
wcl386 -bt=nt -l=nt_win -c -Isrc\common -Isrc\pack_win src\common\crc32.c -fo="%OBJ_WIN%\crc32.obj"
if errorlevel 1 goto :fail
wcl386 -bt=nt -l=nt_win -c -Isrc\common -Isrc\pack_win src\common\kdp_comp.c -fo="%OBJ_WIN%\kdp_comp.obj"
if errorlevel 1 goto :fail
wcl386 -bt=nt -l=nt_win -c -Isrc\common -Isrc\pack_win src\pack_win\kdp_pack_core.c -fo="%OBJ_WIN%\kdp_pack_core.obj"
if errorlevel 1 goto :fail
wcl386 -bt=nt -l=nt_win -c -Isrc\common -Isrc\pack_win src\pack_win\kdp_pack_ui.c -fo="%OBJ_WIN%\kdp_pack_ui.obj"
if errorlevel 1 goto :fail
wcl386 -bt=nt -l=nt_win "%OBJ_WIN%\crc32.obj" "%OBJ_WIN%\kdp_comp.obj" "%OBJ_WIN%\kdp_pack_core.obj" "%OBJ_WIN%\kdp_pack_ui.obj" %WIN_RES% -fe="%BIN_DIR%\KDPACKWIN.EXE" comctl32.lib shell32.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail
call :collect_err "%OBJ_WIN%"
echo OK: %BIN_DIR%\KDPACKWIN.EXE erstellt.

:win_done
if /I "%~1"=="win" goto :done

:build_dos
set "ERR_TARGET=%OBJ_DOS%"
echo.
echo [2/2] Baue MS-DOS 6.00 Tool (%BIN_DIR%\KDPACK.EXE mit Open Watcom, ab i386, Compact Model)...

where wcl >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo FEHLER: Open Watcom wcl.exe nicht gefunden.
    echo Bitte WATCOM-Pfad pruefen oder Open Watcom Umgebung setzen.
    goto :fail
)

wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\crc32.c -fo="%OBJ_DOS%\crc32.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\kdp_comp.c -fo="%OBJ_DOS%\kdp_comp.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\unpack_dos\kdp_unpack.c -fo="%OBJ_DOS%\kdp_unpack.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx "%OBJ_DOS%\crc32.obj" "%OBJ_DOS%\kdp_comp.obj" "%OBJ_DOS%\kdp_unpack.obj" -fe="%BIN_DIR%\KDPACK.EXE"
if errorlevel 1 goto :fail
call :collect_err "%OBJ_DOS%"
echo OK: %BIN_DIR%\KDPACK.EXE erstellt. (Compact Model -mc)
goto :done

:build_dos_large_model
set "ERR_TARGET=%OBJ_DOS%"
echo.
echo [2/2] Baue MS-DOS 6.00 Tool mit Compact Model (-mc) (%BIN_DIR%\KDPACK.EXE)...
echo Hinweis: Large Model (-ml) wird nicht mehr unterstuetzt. Compact Model ist robuster.

where wcl >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo FEHLER: Open Watcom wcl.exe nicht gefunden.
    echo Bitte WATCOM-Pfad pruefen oder Open Watcom Umgebung setzen.
    goto :fail
)

wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\crc32.c -fo="%OBJ_DOS%\crc32.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\kdp_comp.c -fo="%OBJ_DOS%\kdp_comp.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\unpack_dos\kdp_unpack.c -fo="%OBJ_DOS%\kdp_unpack.obj"
if errorlevel 1 goto :fail
wcl -bt=dos -mc -3 -k16384 -wx "%OBJ_DOS%\crc32.obj" "%OBJ_DOS%\kdp_comp.obj" "%OBJ_DOS%\kdp_unpack.obj" -fe="%BIN_DIR%\KDPACK.EXE"
if errorlevel 1 goto :fail
call :collect_err "%OBJ_DOS%"
echo OK: %BIN_DIR%\KDPACK.EXE erstellt. (Compact Model -mc)
goto :done

:collect_err
if exist "*.err" move /y "*.err" "%~1\" >nul 2>&1
exit /b 0

:clean
echo Raeume Build-Artefakte auf...
if exist "build" rmdir /s /q "build"
if exist "obj" rmdir /s /q "obj"
if exist "bin" rmdir /s /q "bin"
if exist "*.err" del /q "*.err"
echo OK: Artefakte entfernt.
goto :end

:fail
call :collect_err "%ERR_TARGET%"
echo.
echo FEHLER beim Build-Vorgang!
exit /b 1

:done
echo.
echo ============================================
echo  Build abgeschlossen.
echo ============================================

:end
endlocal