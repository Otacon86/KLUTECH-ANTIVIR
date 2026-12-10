@echo off
setlocal

REM ==============================================================================
REM build_w9x.bat - Win9x (Windows 95/98/ME) Build fuer KAVWIN.EXE und KAVAUTO.EXE
REM Nur Win32-APIs ab Windows 95, keine Win2K+-only APIs, keine Unicode-only APIs
REM Verwendet Open Watcom 2.0 mit wcl386 -bt=nt
REM ==============================================================================

if not defined WATCOM set "WATCOM=D:\watcom"
set "WATCOM_ROOT=%WATCOM%"

set "PATH=%WATCOM_ROOT%\binnt;%WATCOM_ROOT%\binw;%PATH%"
set "INCLUDE=%WATCOM_ROOT%\h;%WATCOM_ROOT%\h\nt;%INCLUDE%"
set "LIB=%WATCOM_ROOT%\lib386\nt;%WATCOM_ROOT%\lib386\win;%LIB%"

set "WIN_CC=%WATCOM_ROOT%\binnt\wcl386.exe"
set "WIN_RC=%WATCOM_ROOT%\binnt\wrc.exe"

if not exist "%WIN_CC%" (
    echo Fehler: wcl386.exe nicht gefunden unter %WIN_CC%
    echo Bitte WATCOM-Umgebungsvariable setzen oder Open Watcom installieren.
    exit /b 1
)
if not exist "%WIN_RC%" (
    echo Fehler: wrc.exe nicht gefunden unter %WIN_RC%
    exit /b 1
)

set "CFLAGS=-q -w4 -bt=nt -bw -mf -4 -os -s -I=SRC\COMMON"

if not exist OBJ\WIN9X mkdir OBJ\WIN9X
if not exist BIN\WIN9X mkdir BIN\WIN9X

%WIN_RC% -q -r -bt=nt -fo=OBJ\WIN9X\KAVWIN.RES RES\KAVWIN.RC
if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVWIN.RC!
    exit /b 1
)
%WIN_RC% -q -r -bt=nt -fo=OBJ\WIN9X\KAVAUTO.RES RES\KAVAUTO.RC
if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVAUTO.RC!
    exit /b 1
)

%WIN_CC% %CFLAGS% -fo=OBJ\WIN9X\ SRC\WIN9X\KAVWIN.C SRC\WIN9X\MAINWIN.C SRC\COMMON\ENGINE.C SRC\COMMON\crash.c SRC\COMMON\KAVSIG.C SRC\COMMON\MD5.C SRC\COMMON\CLAMDB.C ^
    -fe=BIN\WIN9X\KAVWIN.EXE ^
    -l=nt_win ^
    -"option resource=OBJ\WIN9X\KAVWIN.RES" ^
    comctl32.lib shell32.lib ole32.lib

if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVWIN.EXE!
    exit /b 1
)

%WIN_CC% %CFLAGS% -fo=OBJ\WIN9X\ SRC\WIN9X\KAVAUTO.C SRC\COMMON\ENGINE.C SRC\COMMON\crash.c SRC\COMMON\KAVSIG.C SRC\COMMON\MD5.C SRC\COMMON\CLAMDB.C ^
    -fe=BIN\WIN9X\KAVAUTO.EXE ^
    -l=nt_win ^
    -"option resource=OBJ\WIN9X\KAVAUTO.RES" ^
    shell32.lib

if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVAUTO.EXE!
    exit /b 1
)

echo.
echo =============================================================================
echo Win9x-Build erfolgreich abgeschlossen!
echo Ausgabe-Dateien: BIN\WIN9X\KAVWIN.EXE, BIN\WIN9X\KAVAUTO.EXE
echo =============================================================================
echo.

pause
```[cite: 12]

<Steps>
  <Step title="build_w9x.bat speichern und BIN\WIN9X\VIRENDB entfernen">
    Speichere die Batch-Datei ab und lösche den bestehenden `VIRENDB`-Unterordner unter `BIN\WIN9X` falls vorhanden[cite: 12].
    *Verification:* `BIN\WIN9X\VIRENDB` existiert nicht mehr, während `VIRENDB\` im Projektstamm unverändert bleibt[cite: 12].
  </Step>
  <Step title="Win9x-Build kurz durchlaufen lassen">
    Starte `build_w9x.bat` und prüfe, ob `BIN\WIN9X\KAVWIN.EXE` und `BIN\WIN9X\KAVAUTO.EXE` sauber gebaut werden[cite: 12].
    *Verification:* Am Ende erscheint `Win9x-Build erfolgreich abgeschlossen!` und `BIN\WIN9X\VIRENDB` wird nicht neu angelegt[cite: 12].
  </Step>
</Steps>

Läuft `build_w9x.bat` damit sauber durch oder kommt noch eine Compiler-/Linker-Meldung?