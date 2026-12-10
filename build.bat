@echo off
setlocal
cd /d "%~dp0"

if not exist "D:\WATCOM" goto no_watcom

set "WATCOM=D:\WATCOM"
set "PATH=%WATCOM%\BINNT;%WATCOM%\BINW;%PATH%"
set "INCLUDE=%WATCOM%\H;%WATCOM%\H\NT;%INCLUDE%"
if exist "%WATCOM%\EDDAT" goto set_eddat
if exist "%WATCOM%\ED" goto set_ed
goto check_wmake

:set_eddat
set "EDPATH=%WATCOM%\EDDAT;%EDPATH%"
goto check_wmake

:set_ed
set "EDPATH=%WATCOM%\ED;%EDPATH%"
goto check_wmake

:check_wmake
wmake /? >nul 2>&1
if errorlevel 1 goto no_wmake

wmake all
if errorlevel 1 exit /b %errorlevel%
exit /b 0

:no_watcom
echo Fehler: D:\WATCOM wurde nicht gefunden.
echo Bitte Open Watcom unter D:\WATCOM installieren oder WATCOM manuell setzen.
exit /b 1

:no_wmake
echo Watcom Open Watcom nicht im PATH gefunden, obwohl D:\WATCOM existiert.
echo Bitte pruefen, ob D:\WATCOM\BINNT und D:\WATCOM\BINW enthalten sind.
exit /b 1