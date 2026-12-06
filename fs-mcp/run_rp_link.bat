@echo off
REM rp-link: RP Assist relay through the Meltonian viewer (replaces the relay HUD)
cd /d "%~dp0"
"%~dp0..\venv\Scripts\python.exe" "%~dp0rp_link.py"
pause
