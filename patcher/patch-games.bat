@echo off
rem Windows: double click. Needs Python 3 (free, from the Microsoft Store or python.org).
cd /d "%~dp0"
rem (one or the other, never both: the tool answers 1 when a game was left as it was, which is not a failure to start)
where py >nul 2>nul
if errorlevel 1 (python patch.py) else (py -3 patch.py)
if errorlevel 9009 (echo Python 3 was not found. Install it from the Microsoft Store or python.org and try again. & pause)
