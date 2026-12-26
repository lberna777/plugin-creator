@echo off
rem Copia l'app, crea la voce nel menu Start e installa lo script di FL Studio.
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installa.ps1"
if errorlevel 1 echo Installazione non riuscita: leggi l'errore qui sopra.
if not defined CI pause
