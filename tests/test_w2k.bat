REM Test-Build f?r Win2K um Fehler zu identifizieren
@echo off
setlocal

if not defined WATCOM set "WATCOM=D:\watcom"
set "WATCOM_ROOT=%WATCOM%"
set "PATH=%WATCOM_ROOT%\binnt;%WATCOM_ROOT%\binw;%PATH%"
set "INCLUDE=%WATCOM_ROOT%\h;%WATCOM_ROOT%\h\nt;%INCLUDE%"
set "LIB=%WATCOM_ROOT%\lib386\nt;%WATCOM_ROOT%\lib386\win;%LIB%"

set "WIN_CC=%WATCOM_ROOT%\binnt\wcl386.exe"
set "WIN_RC=%WATCOM_ROOT%\binnt\wrc.exe"

set "CFLAGS=-q -w4 -bt=nt -bw -mf -4 -os -s -dW2K -I=SRC\COMMON\"

if not exist OBJ\W2K mkdir OBJ\W2K
if not exist BIN\W2K mkdir BIN\W2K

REM Ressource mit -dW2K
%WIN_RC% -q -r -bt=nt -dW2K -fo=OBJ\W2K\KAVW2K.RES KAVWIN.RC

REM Kompilieren (ohne CLAMDB.C wegen KAV.H-Konflikten)
%WIN_CC% %CFLAGS% SRC\W2K\KAVW2K.C SRC\COMMON\ENGINE.C SRC\COMMON\crash.c SRC\COMMON\KAVSIG.C SRC\COMMON\MD5.C SRC\WIN9X\MAINWIN.C SRC\COMMON\CLAMDB_STUB.C ^
    -fe=BIN\W2K\KAVW2K.EXE ^
    -l=nt_win ^
    -"option resource=OBJ\W2K\KAVW2K.RES" ^
    comctl32.lib shell32.lib ole32.lib
