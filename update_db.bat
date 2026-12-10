@echo off
setlocal
set "RESULT=1"
set "KAVEXT_STATUS=NOT CREATED"
set "KAVDOS_STATUS=NOT CREATED"
set "KAVWMINI_STATUS=NOT CREATED"
set "KAVDOS_BYTES=0"
set "KAVWMINI_BYTES=0"
set "CLAMAV_HOME="

if not "%~1"=="" goto invalid_argument
cd /d "%~dp0"
if errorlevel 1 goto failed

if exist "D:\clamav\sigtool.exe" goto set_clamav_root
if exist "D:\clamav\bin\sigtool.exe" goto set_clamav_bin
goto check_cvd_dir

:set_clamav_root
set "CLAMAV_HOME=D:\clamav"
set "PATH=D:\clamav;%PATH%"
goto check_cvd_dir

:set_clamav_bin
set "CLAMAV_HOME=D:\clamav\bin"
set "PATH=D:\clamav\bin;%PATH%"
goto check_cvd_dir

:check_cvd_dir
if not exist "CLAMAV" mkdir "CLAMAV"
if errorlevel 1 goto failed

if exist "CLAMAV\*.cvd" goto check_python
if exist "D:\clamav\*.cvd" goto copy_from_d_clamav
if exist "D:\clamav\database\*.cvd" goto copy_from_d_clamav_db

echo Keine .cvd-Datei in CLAMAV\ oder D:\clamav\ gefunden.
echo Kopieren Sie main.cvd und/oder daily.cvd in den Ordner CLAMAV\ oder nach D:\clamav\.
goto failed

:copy_from_d_clamav
echo Kopiere .cvd-Dateien aus D:\clamav\ nach CLAMAV\...
copy /Y "D:\clamav\*.cvd" "CLAMAV\" >nul
if errorlevel 1 goto failed
goto check_python

:copy_from_d_clamav_db
echo Kopiere .cvd-Dateien aus D:\clamav\database\ nach CLAMAV\...
copy /Y "D:\clamav\database\*.cvd" "CLAMAV\" >nul
if errorlevel 1 goto failed
goto check_python

:check_python
echo Erzeuge Datenbanken direkt in VIRENDB\...
python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul
if not errorlevel 1 goto use_python

py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul
if not errorlevel 1 goto use_py

echo Python 3.8 oder neuer wurde nicht gefunden.
goto failed

:use_python
python "tools\update_db.py"
if errorlevel 1 goto generator_failed
goto verify_generated

:use_py
py -3 "tools\update_db.py"
if errorlevel 1 goto generator_failed

:verify_generated
if not exist "VIRENDB\KAVEXT.HDB" if not exist "VIRENDB\KAVEXT.NDB" goto missing_kavext
set "KAVEXT_STATUS=CREATED/UPDATED"
if not exist "VIRENDB\KAVDOS.DAT" goto missing_kavdos
for %%A in ("VIRENDB\KAVDOS.DAT") do set "KAVDOS_BYTES=%%~zA"
if %KAVDOS_BYTES% GTR 262144 goto oversized_kavdos
set "KAVDOS_STATUS=CREATED/UPDATED"
if not exist "VIRENDB\KAVWMINI.DAT" goto missing_kavwmini
for %%A in ("VIRENDB\KAVWMINI.DAT") do set "KAVWMINI_BYTES=%%~zA"
if %KAVWMINI_BYTES% GTR 1228800 goto oversized_kavwmini
set "KAVWMINI_STATUS=CREATED/UPDATED"

set "RESULT=0"
goto finish

:generator_failed
set "KAVEXT_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
set "KAVDOS_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
set "KAVWMINI_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
goto failed

:invalid_argument
echo Unbekannter Parameter: %~1
echo Aufruf: update_db.bat
goto failed

:missing_kavext
echo VIRENDB\KAVEXT.HDB oder VIRENDB\KAVEXT.NDB wurde nicht erzeugt.
goto failed

:missing_kavdos
echo VIRENDB\KAVDOS.DAT wurde nicht erzeugt.
goto failed

:oversized_kavdos
echo VIRENDB\KAVDOS.DAT ist %KAVDOS_BYTES% Bytes gross; Maximum: 262144 Bytes.
goto failed

:missing_kavwmini
echo VIRENDB\KAVWMINI.DAT wurde nicht erzeugt.
goto failed

:oversized_kavwmini
echo VIRENDB\KAVWMINI.DAT ist %KAVWMINI_BYTES% Bytes gross; Maximum: 1228800 Bytes.
goto failed

:failed
set "RESULT=1"

:finish
echo.
echo Datenbank-Status:
echo   VIRENDB\KAVEXT.*:   %KAVEXT_STATUS%
echo   VIRENDB\KAVDOS.*:   %KAVDOS_STATUS%
echo   VIRENDB\KAVWMINI.*: %KAVWMINI_STATUS%
if "%KAVDOS_STATUS%"=="CREATED/UPDATED" echo   KAVDOS-Groesse: %KAVDOS_BYTES% / 262144 Bytes
if "%KAVWMINI_STATUS%"=="CREATED/UPDATED" echo   KAVWMINI-Groesse: %KAVWMINI_BYTES% / 1228800 Bytes
if "%RESULT%"=="0" goto print_ok
echo Datenbank-Aktualisierung fehlgeschlagen.
echo.
exit /b %RESULT%

:print_ok
echo Datenbanken erfolgreich aktualisiert.
echo.
exit /b %RESULT%