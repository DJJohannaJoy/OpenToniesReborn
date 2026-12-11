@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo === OpenToniesReborn: App + Bilder auf den Flipper ===
echo Bitte qFlipper und Flipper Lab schliessen, Flipper per USB anstecken.
echo Please close qFlipper / Flipper Lab and plug in the Flipper via USB.
echo.
set PY=
python --version >nul 2>&1 && set PY=python
if not defined PY py -3 --version >nul 2>&1 && set PY=py -3
if not defined PY (echo FEHLER / ERROR: Python fehlt / missing: https://www.python.org/downloads/ & pause & exit /b 1)
echo [1/3] Python-Pakete / packages...
%PY% -m pip install -q pillow rapidfuzz pyserial
echo [2/3] App auf den Flipper / app to Flipper...
%PY% flipper_installieren.py || (pause & exit /b 1)
echo [3/3] Bilder / pictures...
%PY% tonie_bilder.py
echo.
echo FERTIG / DONE. App neu starten / restart the app.
pause
