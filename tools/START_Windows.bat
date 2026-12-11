@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo === OpenToniesReborn: App + Bilder auf den Flipper ===
echo Bitte qFlipper und Flipper Lab schliessen, Flipper per USB anstecken.
echo Please close qFlipper / Flipper Lab and plug in the Flipper via USB.
echo.
python --version >nul 2>&1 || (echo FEHLER / ERROR: Python fehlt / missing: https://www.python.org/downloads/ & pause & exit /b 1)
echo [1/3] Python-Pakete / packages...
python -m pip install -q pillow rapidfuzz pyserial
echo [2/3] App auf den Flipper / app to Flipper...
python flipper_installieren.py || (pause & exit /b 1)
echo [3/3] Bilder / pictures...
python tonie_bilder.py
echo.
echo FERTIG / DONE. App neu starten / restart the app.
pause
