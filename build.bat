@echo off
REM Meltonian custom Firestorm build: configure + compile + package
setlocal
set ROOT=%~dp0
REM refuse to build from a network share (mapped NAS drive or \\server path): it is slow and the build files break
if "%ROOT:~0,2%"=="\\" goto netdrive
set "NETROOT="
for /f "delims=" %%N in ('powershell -NoProfile -Command "(Get-PSDrive -Name '%ROOT:~0,1%' -ErrorAction SilentlyContinue).DisplayRoot"') do set "NETROOT=%%N"
if defined NETROOT goto netdrive
goto localdrive
:netdrive
echo This copy is on a network drive (%ROOT%).
echo Build from the project folder on this PC instead, e.g. D:\FirestormBuild.
echo (If this PC has none yet, put setup_pc.bat in a local folder and run it.)
pause
exit /b 1
:localdrive
set SRC=%ROOT%phoenix-firestorm
set AUTOBUILD_VARIABLES_FILE=%ROOT%fs-build-variables\variables
set AUTOBUILD_VSVER=180
set CONFIG=ReleaseFS_open
set CHAN=Meltonian
REM wmic is gone from Windows 11; ask PowerShell for the timestamp
for /f %%I in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmm"') do set STAMP=%%I
set LOG=%ROOT%logs\build-%STAMP%.log

REM pull the latest code from the NAS first (and push this PC's changes)
if exist "%ROOT%sync.bat" call "%ROOT%sync.bat" nopause
if errorlevel 2 (
  echo Sync found conflicting changes - fix that first.
  pause
  exit /b 1
)
REM tell (don't act) when Firestorm has newer code than the version this project builds on
set "FSNEW="
git -C "%SRC%" fetch -q origin master >nul 2>&1 && for /f %%N in ('git -C "%SRC%" rev-list --count HEAD..FETCH_HEAD') do set "FSNEW=%%N"
if defined FSNEW if not "%FSNEW%"=="0" (
  echo.
  echo Note: Firestorm has %FSNEW% newer change^(s^) not in this build. Run update_firestorm.bat to see them and build on them.
  echo.
)
call "%ROOT%venv\Scripts\activate.bat"
REM Cygwin tools (patch, bash) after the Windows ones
set "PATH=%PATH%;C:\cygwin64\bin"
echo Applying Meltonian changes...
copy /y "%ROOT%meltonian\src\*.cpp" "%SRC%\indra\newview\" >nul
copy /y "%ROOT%meltonian\src\*.h" "%SRC%\indra\newview\" >nul
copy /y "%ROOT%meltonian\src\*.xml" "%SRC%\indra\newview\skins\default\xui\en\" >nul
REM branding: theme, icons, installer icons (same layout as phoenix-firestorm)
robocopy "%ROOT%meltonian\branding\overlay" "%SRC%" /E /NJH /NJS /NP /NFL /NDL >nul
python "%ROOT%meltonian\apply_hooks.py" "%SRC%"
if errorlevel 1 (
  echo Meltonian hooks failed to apply - upstream code changed. Stopping.
  pause
  exit /b 1
)
cd /d "%SRC%"

echo === Firestorm build %STAMP% (%CONFIG%, channel %CHAN%) === > "%LOG%"
echo Logging to %LOG%
echo.
echo [1/2] Configuring (first run downloads third-party libraries - can take a while)...
call autobuild configure -A 64 -c %CONFIG% -- --package --chan %CHAN% -DLL_TESTS:BOOL=FALSE 2>&1 | C:\cygwin64\bin\tee.exe -a "%LOG%"
if not exist "%SRC%\build-vc180-64" (
  echo CONFIGURE FAILED - see log >> "%LOG%"
  echo CONFIGURE FAILED - see %LOG%
  goto end
)
echo.
echo [2/2] Building (this takes a long time)...
call autobuild build -A 64 -c %CONFIG% --no-configure 2>&1 | C:\cygwin64\bin\tee.exe -a "%LOG%"
echo === build script finished %DATE% %TIME% === >> "%LOG%"
REM copy the installer just built to the NAS (sync ran before the build, so its copy is the previous one)
for /f "delims=" %%F in ('dir /b /o-d "%SRC%\build-vc180-64\newview\Release\*_Setup.exe" 2^>nul') do (
  robocopy "%SRC%\build-vc180-64\newview\Release" "\\TRUENAS\storage-share\FirestormBuild-sync\installers" "%%F" /NJH /NJS /NP >nul 2>&1
  echo Installer: %SRC%\build-vc180-64\newview\Release\%%F
  goto copied
)
:copied
:end
echo.
echo Done. Log: %LOG%
pause
