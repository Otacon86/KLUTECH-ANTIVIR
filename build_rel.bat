@echo off
setlocal

REM ==============================================================================
REM build_rel.bat - Erstellt ein Release-ZIP fuer KLUTECH-ANTIVIR
REM ==============================================================================

cd /d "%~dp0"
if errorlevel 1 exit /b 1

echo.
echo ==============================================================================
echo Starte Release-Erstellung mit scripts\make_release.py
echo ==============================================================================
echo.

python scripts\make_release.py %*
if errorlevel 1 (
    echo.
    echo ==============================================================================
    echo FEHLER: make_release.py ist mit Exit-Code %errorlevel% abgebrochen.
    echo ==============================================================================
    exit /b %errorlevel%
)

echo.
echo ==============================================================================
echo Release-Erstellung erfolgreich abgeschlossen.
echo ==============================================================================
exit /b 0