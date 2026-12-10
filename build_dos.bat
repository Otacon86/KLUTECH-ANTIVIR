@echo off
REM ==============================================================================
REM build_dos.bat - DOS (16-Bit Real Mode) Build fuer KAVDOS.EXE
REM ==============================================================================

REM Stelle sicher, dass wir im richtigen Verzeichnis sind
setlocal
cd /d "%~dp0"

REM Definiere WATCOM, falls nicht gesetzt (Standard: D:\WATCOM)
if not defined WATCOM set "WATCOM=D:\WATCOM"

echo.
echo ------------------------------------------------------------------------------
echo Starte DOS Build Prozess für KAVDOS.EXE
echo ------------------------------------------------------------------------------

REM 1. Prüfe auf Watcom-Umgebung
if not exist "%WATCOM%\BINNT\wmake.exe" (
    echo.
    echo ==================================================================
    echo FEHLER: wmake.exe nicht gefunden unter "%WATCOM%\BINNT\wmake.exe"
    echo Bitte stellen Sie sicher, dass die WATCOM-Umgebungsvariable gesetzt ist und Open Watcom installiert ist.
    echo ==================================================================
    exit /b 1
)

REM 2. Bereinigen des Zielordner 'BIN'
if exist BIN (
    echo.
    echo -> Reinige alten Bin-Ordner 'BIN'...
    rmdir /s /q BIN
)
mkdir BIN\DOS

REM 3. Setze Umgebungsvariablen für den Build
set "PATH=%WATCOM%\BINNT;%WATCOM%\BINNT64;%WATCOM%\BINW;%PATH%"
set "INCLUDE=%WATCOM%\H;%INCLUDE%"
set "LIB=%WATCOM%\LIB286\DOS;%LIB%"

echo.
echo ===============================================================
echo Baue KAVDOS.EXE (DOS 16-Bit Real Mode) fuer den Ordner BIN\DOS
echo ===============================================================

REM 4. Führe wmake aus
wmake

REM 5. Prüfe den Exit-Code
if errorlevel 1 (
    echo.
    echo ======================================
    echo FEHLER BEIM BUILD! Bitte die Fehlermeldungen oben prüfen.
    echo Exit-Code: %errorlevel%
    echo ======================================
    exit /b %errorlevel%
)

echo.
echo ======================================
echo DOS-Build erfolgreich abgeschlossen!
echo Ausgabe-Datei: BIN\DOS\KAVDOS.EXE
echo ======================================
exit /b 0
