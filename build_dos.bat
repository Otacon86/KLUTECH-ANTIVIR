@echo off
setlocal

REM ==============================================================================
REM build_dos.bat - DOS (16-Bit Real Mode) Build fuer KAVDOS.EXE
REM ==============================================================================

cd /d "%~dp0"
if errorlevel 1 exit /b 1

if not defined WATCOM set "WATCOM=D:\WATCOM"

echo.
echo ------------------------------------------------------------------------------
echo Starte DOS Build Prozess fuer KAVDOS.EXE
echo ------------------------------------------------------------------------------

REM 1. Pruefe auf Watcom-Werkzeuge
if not exist "%WATCOM%\BINNT\wcc.exe" (
    echo.
    echo ==================================================================
    echo FEHLER: wcc.exe nicht gefunden unter "%WATCOM%\BINNT\wcc.exe"
    echo Bitte WATCOM setzen oder Open Watcom installieren.
    echo ==================================================================
    exit /b 1
)
if not exist "%WATCOM%\BINNT\wlink.exe" (
    echo.
    echo ==================================================================
    echo FEHLER: wlink.exe nicht gefunden unter "%WATCOM%\BINNT\wlink.exe"
    echo Bitte WATCOM setzen oder Open Watcom installieren.
    echo ==================================================================
    exit /b 1
)

REM 2. Ziel- und Objektordner vorbereiten
if exist "BIN\DOS" rmdir /s /q "BIN\DOS"
if not exist "BIN\DOS" mkdir "BIN\DOS"
if errorlevel 1 exit /b 1

if not exist "OBJ\DOS" mkdir "OBJ\DOS"
if errorlevel 1 exit /b 1

REM 3. Umgebungsvariablen fuer Open Watcom 16-Bit DOS setzen
set "PATH=%WATCOM%\BINNT;%WATCOM%\BINNT64;%WATCOM%\BINW;%PATH%"
set "INCLUDE=%WATCOM%\H;%INCLUDE%"
set "LIB=%WATCOM%\LIB286\DOS;%LIB%"
set "CCOPTS=-q -w4 -bt=dos -ml -os -s -I=..\..\SRC\COMMON -I=..\..\SRC\DOS"

echo.
echo ===============================================================
echo Baue KAVDOS.EXE (DOS 16-Bit Real Mode) fuer den Ordner BIN\DOS
echo ===============================================================

REM 4. In OBJ\DOS kompilieren und linken, danach zurueck ins Hauptverzeichnis
pushd "OBJ\DOS"
if errorlevel 1 goto build_failed

wcc %CCOPTS% ..\..\SRC\DOS\KAVDOS.C
if errorlevel 1 goto build_failed_pop

wcc %CCOPTS% ..\..\SRC\DOS\KAVDOS_UI.C
if errorlevel 1 goto build_failed_pop

wcc %CCOPTS% ..\..\SRC\COMMON\KAVSIG.C
if errorlevel 1 goto build_failed_pop

wlink system dos option quiet name ..\..\BIN\DOS\KAVDOS.EXE file KAVDOS.OBJ,KAVDOS_UI.OBJ,KAVSIG.OBJ
if errorlevel 1 goto build_failed_pop

popd
goto build_ok

:build_failed_pop
popd

:build_failed
echo.
echo ======================================
echo FEHLER BEIM BUILD! Bitte die Fehlermeldungen oben pruefen.
echo Exit-Code: %errorlevel%
echo ======================================
exit /b %errorlevel%

:build_ok
echo.
echo ======================================
echo DOS-Build erfolgreich abgeschlossen!
echo Ausgabe-Datei: BIN\DOS\KAVDOS.EXE
echo ======================================
exit /b 0