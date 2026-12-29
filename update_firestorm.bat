@echo off
REM ============================================================================
REM  Meltonian viewer project: move the Firestorm source to Firestorm's newest code.
REM
REM  Shows what's new in Firestorm since the version this project builds on, asks,
REM  then switches phoenix-firestorm\ to it and checks that the Meltonian changes
REM  still apply. If they don't, it goes back to the old version and says so.
REM  If they do, it runs build.bat; its sync records the new version, so the
REM  other PC moves to it on its next build.
REM ============================================================================
setlocal EnableExtensions
set "ROOT=%~dp0"
set "SRC=%ROOT%phoenix-firestorm"
cd /d "%ROOT%"
if not exist "%SRC%\.git" (echo No Firestorm source here yet - run setup_pc.bat first. & pause & exit /b 1)

echo Checking Firestorm for new changes...
git -C "%SRC%" fetch -q origin master || (echo Couldn't reach GitHub. & pause & exit /b 1)
for /f %%N in ('git -C "%SRC%" rev-list --count HEAD..FETCH_HEAD') do set "NEW=%%N"
if "%NEW%"=="0" (
  echo This project already builds on Firestorm's newest code.
  pause
  exit /b 0
)
for /f %%H in ('git -C "%SRC%" rev-parse HEAD') do set "OLD=%%H"
for /f %%H in ('git -C "%SRC%" rev-parse FETCH_HEAD') do set "NEWHEAD=%%H"
echo.
echo Firestorm has %NEW% new change(s) since this project's version:
echo.
git --no-pager -C "%SRC%" log --format="  %%cd  %%s" --date=short HEAD..FETCH_HEAD
echo.
choice /c YN /m "Build on the new Firestorm code now"
if errorlevel 2 exit /b 0

call "%ROOT%venv\Scripts\activate.bat"
echo Switching the Firestorm source...
git -C "%SRC%" checkout -q -f %NEWHEAD% || (echo Couldn't switch - see the message above. & pause & exit /b 1)
robocopy "%ROOT%meltonian\branding\overlay" "%SRC%" /E /NJH /NJS /NP /NFL /NDL >nul
echo Checking that the Meltonian changes still fit...
python "%ROOT%meltonian\apply_hooks.py" "%SRC%" > "%ROOT%logs\update_firestorm.log" 2>&1
if errorlevel 1 (
  echo.
  echo Firestorm changed code that the Meltonian changes hook into, so they no longer apply:
  findstr /b "FAIL" "%ROOT%logs\update_firestorm.log"
  echo Going back to the previous Firestorm version...
  git -C "%SRC%" checkout -q -f %OLD%
  robocopy "%ROOT%meltonian\branding\overlay" "%SRC%" /E /NJH /NJS /NP /NFL /NDL >nul
  python "%ROOT%meltonian\apply_hooks.py" "%SRC%" >nul 2>&1
  echo Nothing changed. Ask Claude to update the hooks for the new Firestorm code; details in logs\update_firestorm.log
  pause
  exit /b 1
)
echo The Meltonian changes fit. Building on the new Firestorm code...
echo (The first build after an update recompiles most of the viewer and can take longer.)
call "%ROOT%build.bat"
