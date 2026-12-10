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
```[cite: 12]

---

### Geänderte `build_w9x.bat`

```bat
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
```[cite: 13]

<Steps>
  <Step title="Dateien speichern und alte VIRENDB-Unterordner in BIN aufräumen">
    Speichere beide Batch-Dateien und lösche falls vorhanden `BIN\W2K\VIRENDB` sowie `BIN\WIN9X\VIRENDB` (in PowerShell z. B. mit `Remove-Item -Recurse -Force BIN\W2K\VIRENDB,BIN\WIN9X\VIRENDB -ErrorAction SilentlyContinue`)[cite: 12, 13].
    *Verification:* Unter `BIN\W2K` und `BIN\WIN9X` liegt kein `VIRENDB`-Ordner mehr[cite: 12, 13].
  </Step>
  <Step title="Builds kurz testen">
    Starte `build_w9x.bat` und `build_w2k.bat` und prüfe, ob beide Skripte durchlaufen, ohne einen `VIRENDB`-Ordner in `BIN` anzulegen[cite: 12, 13].
    *Verification:* Die EXEs werden in `BIN\WIN9X` bzw. `BIN\W2K` erzeugt und `BIN\WIN9X\VIRENDB` / `BIN\W2K\VIRENDB` tauchen nicht mehr auf[cite: 12, 13].
  </Step>
</Steps>

Soll ich dieselbe Bereinigung auch für das DOS-Build-Skript prüfen, falls dort ebenfalls ein `VIRENDB`-Kopierschritt drin ist?