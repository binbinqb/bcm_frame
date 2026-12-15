@echo off
cd /d "%~dp0"
python -B matrix.py %*
if errorlevel 1 pause
