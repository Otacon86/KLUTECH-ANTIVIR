@echo off
setlocal
set "RESULT=1"
set "KAVEXT_STATUS=NOT CREATED"
set "KAVDOS_STATUS=NOT CREATED"
set "TESTDOS_STATUS=NOT CREATED"
set "KAVWMINI_STATUS=NOT CREATED"
set "KAVDOS_BYTES=0"
set "TESTDOS_BYTES=0"
set "KAVWMINI_BYTES=0"
set "CLAMAV_HOME="
set "SRC_DIR="

cd /d "%~dp0"
if errorlevel 1 goto failed

if not "%~1"=="" (
    if not exist "%~1\*" goto invalid_argument
    set "SRC_DIR=%~f1"
)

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

if not "%SRC_DIR%"=="" goto copy_from_param
if exist "CLAMAV\*.cvd" goto check_python
if exist "CLAMAV\*.cld" goto check_python
if exist "D:\clamav\*.cvd" goto copy_from_d_clamav
if exist "D:\clamav\*.cld" goto copy_from_d_clamav
if exist "D:\clamav\database\*.cvd" goto copy_from_d_clamav_db
if exist "D:\clamav\database\*.cld" goto copy_from_d_clamav_db

echo Keine .cvd- oder .cld-Datei in CLAMAV\, D:\clamav\ oder D:\clamav\database\ gefunden.
echo Kopieren Sie main.cvd/main.cld und/oder daily.cvd/daily.cld nach CLAMAV\ oder uebergeben Sie einen Ordnerpfad.
goto failed

:copy_from_param
set "COPIED_ANY=0"
if exist "%SRC_DIR%\*.cvd" (
    echo Kopiere .cvd-Dateien aus "%SRC_DIR%" nach CLAMAV\...
    copy /Y "%SRC_DIR%\*.cvd" "CLAMAV\" >nul
    if errorlevel 1 goto failed
    set "COPIED_ANY=1"
)
if exist "%SRC_DIR%\*.cld" (
    echo Kopiere .cld-Dateien aus "%SRC_DIR%" nach CLAMAV\...
    copy /Y "%SRC_DIR%\*.cld" "CLAMAV\" >nul
    if errorlevel 1 goto failed
    set "COPIED_ANY=1"
)
if "%COPIED_ANY%"=="0" (
    echo Keine .cvd- oder .cld-Dateien in "%SRC_DIR%" gefunden.
    goto failed
)
goto check_python

:copy_from_d_clamav
echo Kopiere Datenbank-Dateien aus D:\clamav\ nach CLAMAV\...
if exist "D:\clamav\*.cvd" (
    copy /Y "D:\clamav\*.cvd" "CLAMAV\" >nul
    if errorlevel 1 goto failed
)
if exist "D:\clamav\*.cld" (
    copy /Y "D:\clamav\*.cld" "CLAMAV\" >nul
    if errorlevel 1 goto failed
)
goto check_python

:copy_from_d_clamav_db
echo Kopiere Datenbank-Dateien aus D:\clamav\database\ nach CLAMAV\...
if exist "D:\clamav\database\*.cvd" (
    copy /Y "D:\clamav\database\*.cvd" "CLAMAV\" >nul
    if errorlevel 1 goto failed
)
if exist "D:\clamav\database\*.cld" (
    copy /Y "D:\clamav\database\*.cld" "CLAMAV\" >nul
    if errorlevel 1 goto failed
)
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
python "scripts\update_db.py"
if errorlevel 1 goto generator_failed
goto verify_generated

:use_py
py -3 "scripts\update_db.py"
if errorlevel 1 goto generator_failed

:verify_generated
if not exist "VIRENDB\KAVEXT.HDB" if not exist "VIRENDB\KAVEXT.NDB" goto missing_kavext
set "KAVEXT_STATUS=CREATED/UPDATED"
if not exist "VIRENDB\KAVDOS.DAT" goto missing_kavdos
for %%A in ("VIRENDB\KAVDOS.DAT") do set "KAVDOS_BYTES=%%~zA"
if %KAVDOS_BYTES% GTR 262144 goto oversized_kavdos
set "KAVDOS_STATUS=CREATED/UPDATED"
if not exist "VIRENDB\TESTDOS.DAT" goto missing_testdos
for %%A in ("VIRENDB\TESTDOS.DAT") do set "TESTDOS_BYTES=%%~zA"
if %TESTDOS_BYTES% GTR 1363148 goto oversized_testdos
set "TESTDOS_STATUS=CREATED/UPDATED"
if not exist "VIRENDB\KAVWMINI.DAT" goto missing_kavwmini
for %%A in ("VIRENDB\KAVWMINI.DAT") do set "KAVWMINI_BYTES=%%~zA"
if %KAVWMINI_BYTES% GTR 1228800 goto oversized_kavwmini
set "KAVWMINI_STATUS=CREATED/UPDATED"

set "RESULT=0"
goto finish

:generator_failed
set "KAVEXT_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
set "KAVDOS_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
set "TESTDOS_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
set "KAVWMINI_STATUS=NOT CONFIRMED (GENERATOR FAILED)"
goto failed

:invalid_argument
echo Ungueltiger Ordner oder Parameter: %~1
echo Aufruf: update_db.bat [Quellordner]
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

:missing_testdos
echo VIRENDB\TESTDOS.DAT wurde nicht erzeugt.
goto failed

:oversized_testdos
echo VIRENDB\TESTDOS.DAT ist %TESTDOS_BYTES% Bytes gross; Maximum: 1363148 Bytes.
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
echo   VIRENDB\TESTDOS.*:  %TESTDOS_STATUS%
echo   VIRENDB\KAVWMINI.*: %KAVWMINI_STATUS%
if "%KAVDOS_STATUS%"=="CREATED/UPDATED" echo   KAVDOS-Groesse:   %KAVDOS_BYTES% / 262144 Bytes
if "%TESTDOS_STATUS%"=="CREATED/UPDATED" echo   TESTDOS-Groesse:  %TESTDOS_BYTES% / 1363148 Bytes
if "%KAVWMINI_STATUS%"=="CREATED/UPDATED" echo   KAVWMINI-Groesse: %KAVWMINI_BYTES% / 1228800 Bytes
if "%RESULT%"=="0" goto print_ok
echo Datenbank-Aktualisierung fehlgeschlagen.
echo.
exit /b %RESULT%

:print_ok
echo Datenbanken erfolgreich aktualisiert.
echo.
exit /b %RESULT%