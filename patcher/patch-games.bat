@echo off
rem Windows: double click. Needs Python 3 (free, from the Microsoft Store or python.org).
cd /d "%~dp0"
where py >nul 2>nul && (py -3 patch.py) || (python patch.py)
if errorlevel 9009 (echo Python 3 was not found. Install it from the Microsoft Store or python.org and try again. & pause)
