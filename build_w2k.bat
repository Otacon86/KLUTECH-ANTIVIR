@echo off
setlocal

REM ==============================================================================
REM build_w2k.bat - Win2K (Windows 2000+) Build fuer KAVW2K.EXE und KAVW2KAUTO.EXE
REM Verwendet Open Watcom 2.0 mit wcl386 -bt=nt -dW2K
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

set "CFLAGS=-q -w4 -bt=nt -bw -mf -4 -os -s -dW2K -I=SRC\COMMON"

if not exist OBJ\W2K mkdir OBJ\W2K
if not exist BIN\W2K mkdir BIN\W2K
if not exist BIN\W2K\VIRENDB mkdir BIN\W2K\VIRENDB

if exist virendb\KAVDOS.DAT copy /Y virendb\KAVDOS.DAT BIN\W2K\VIRENDB\ >nul
if exist virendb\Kavext.hdb copy /Y virendb\Kavext.hdb BIN\W2K\VIRENDB\ >nul
if exist virendb\Kavext.ndb copy /Y virendb\Kavext.ndb BIN\W2K\VIRENDB\ >nul
if exist virendb\Kavwmini.dat copy /Y virendb\Kavwmini.dat BIN\W2K\VIRENDB\ >nul

%WIN_RC% -q -r -bt=nt -dW2K -fo=OBJ\W2K\KAVW2K.RES RES\KAVWIN.RC
if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVWIN.RC!
    exit /b 1
)
%WIN_RC% -q -r -bt=nt -dW2K -fo=OBJ\W2K\KAVW2KAUTO.RES RES\KAVAUTO.RC
if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVAUTO.RC!
    exit /b 1
)

%WIN_CC% %CFLAGS% -fo=OBJ\W2K\ SRC\W2K\KAVW2K.C SRC\WIN9X\MAINWIN.C SRC\COMMON\ENGINE.C SRC\COMMON\crash.c SRC\COMMON\KAVSIG.C SRC\COMMON\MD5.C SRC\COMMON\CLAMDB.C ^
    -fe=BIN\W2K\KAVW2K.EXE ^
    -l=nt_win ^
    -"option resource=OBJ\W2K\KAVW2K.RES" ^
    comctl32.lib shell32.lib ole32.lib

if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVW2K.EXE!
    exit /b 1
)

%WIN_CC% %CFLAGS% -fo=OBJ\W2K\ SRC\W2K\KAVW2KA.C SRC\COMMON\ENGINE.C SRC\COMMON\crash.c SRC\COMMON\KAVSIG.C SRC\COMMON\MD5.C SRC\COMMON\CLAMDB.C ^
    -fe=BIN\W2K\KAVW2KAUTO.EXE ^
    -l=nt_win ^
    -"option resource=OBJ\W2K\KAVW2KAUTO.RES" ^
    shell32.lib

if errorlevel 1 (
    echo Fehler beim Kompilieren von KAVW2KAUTO.EXE!
    exit /b 1
)

echo.
echo =============================================================================
echo Win2K-Build erfolgreich abgeschlossen!
echo Ausgabe-Dateien: BIN\W2K\KAVW2K.EXE, BIN\W2K\KAVW2KAUTO.EXE
echo =============================================================================
echo.

pause