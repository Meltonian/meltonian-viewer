@echo off
REM ============================================================================
REM  Meltonian viewer project: sync D:\FirestormBuild with the NAS (both ways).
REM
REM  Keeps our own files (meltonian\, fs-mcp\, rpassist\, the .bat scripts) in a
REM  git repository on the NAS. Run it on either PC after changes; it commits
REM  local changes, merges the other PC's changes, and pushes. build.bat runs it
REM  first, so a build always starts from the latest code.
REM
REM  Not synced (rebuilt or re-downloaded on each PC): phoenix-firestorm\ (the
REM  Firestorm source; the exact upstream commit IS synced, in
REM  meltonian\UPSTREAM.txt), venv\, logs\, build output.
REM  The newest installer is also copied to the NAS, so a PC can install
REM  without building.
REM
REM  "sync.bat nopause" runs without waiting for a key (used by build.bat).
REM ============================================================================
setlocal EnableExtensions

REM ---- where the backup lives on the NAS (change this one line if needed) ----
set "NAS_BASE=\\TRUENAS\storage-share\FirestormBuild-sync"

set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "NAS_REPO=%NAS_BASE%\project.git"
set "NAS_REPO_FWD=%NAS_REPO:\=/%"
set "LOG=%ROOT%\logs\sync.log"
if not exist "%ROOT%\logs" mkdir "%ROOT%\logs"
cd /d "%ROOT%"

echo === sync %DATE% %TIME% on %COMPUTERNAME% === >> "%LOG%"
echo Syncing with %NAS_BASE% ...

where git >nul 2>&1 || (echo Git for Windows is not installed. & goto fail)
if not exist "%NAS_BASE%\" (
  mkdir "%NAS_BASE%" 2>nul
  if not exist "%NAS_BASE%\" (echo Can't reach %NAS_BASE% - is the NAS on? & goto fail)
)

REM git refuses repositories on network shares it considers "not yours" unless trusted
git config --global --get-all safe.directory 2>nul | findstr /i /x /c:"%NAS_REPO_FWD%" >nul || git config --global --add safe.directory "%NAS_REPO_FWD%"

REM ---- the NAS repository (created the first time) ----
if not exist "%NAS_REPO%\HEAD" (
  echo Creating the NAS repository...
  git init --bare -b main "%NAS_REPO%" >> "%LOG%" 2>&1 || goto fail
)

REM ---- this PC's repository ----
if not exist "%ROOT%\.git" (
  echo Setting up git in %ROOT% ...
  git init -b main >> "%LOG%" 2>&1 || goto fail
  git remote add nas "%NAS_REPO%" >> "%LOG%" 2>&1
)
git remote get-url nas >nul 2>&1 || git remote add nas "%NAS_REPO%"
git config core.autocrlf false
git config user.name >nul 2>&1 || git config user.name "Meltonian"
git config user.email >nul 2>&1 || git config user.email "meltonian@localhost"

git fetch nas >> "%LOG%" 2>&1 || (echo Fetch from the NAS failed - see logs\sync.log & goto fail)

REM first sync on a PC whose files came from a copy: adopt the NAS history, keep the files
git rev-parse --verify -q HEAD >nul 2>&1 || (
  git rev-parse --verify -q nas/main >nul 2>&1 && git reset -q --mixed nas/main
)

REM ---- record which upstream Firestorm commit this code is built on ----
if exist "%ROOT%\phoenix-firestorm\.git" (
  git -C "%ROOT%\phoenix-firestorm" rev-parse HEAD > "%ROOT%\meltonian\UPSTREAM.new" 2>nul
  if exist "%ROOT%\meltonian\UPSTREAM.txt" (
    fc /b "%ROOT%\meltonian\UPSTREAM.new" "%ROOT%\meltonian\UPSTREAM.txt" >nul 2>&1 && del "%ROOT%\meltonian\UPSTREAM.new"
  )
  if exist "%ROOT%\meltonian\UPSTREAM.new" move /y "%ROOT%\meltonian\UPSTREAM.new" "%ROOT%\meltonian\UPSTREAM.txt" >nul
)

REM ---- commit local changes ----
git add -A >> "%LOG%" 2>&1
git diff --cached --quiet || git commit -q -m "Sync from %COMPUTERNAME% %DATE% %TIME%" >> "%LOG%" 2>&1

REM ---- merge the other PC's changes, then push ----
git rev-parse --verify -q nas/main >nul 2>&1 && (
  git merge --no-edit nas/main >> "%LOG%" 2>&1 || goto conflict
)
git push -q nas main >> "%LOG%" 2>&1 || (echo Push to the NAS failed - see logs\sync.log & goto fail)

REM ---- this PC builds on the same upstream commit as the other ----
if exist "%ROOT%\meltonian\UPSTREAM.txt" (
  set /p UPSTREAM=<"%ROOT%\meltonian\UPSTREAM.txt"
  call :upstream
)

REM ---- newest installer to the NAS ----
for /f "delims=" %%F in ('dir /b /o-d "%ROOT%\phoenix-firestorm\build-vc180-64\newview\Release\*_Setup.exe" 2^>nul') do (
  if not exist "%NAS_BASE%\installers" mkdir "%NAS_BASE%\installers"
  robocopy "%ROOT%\phoenix-firestorm\build-vc180-64\newview\Release" "%NAS_BASE%\installers" "%%F" /XO /NJH /NJS /NP >> "%LOG%" 2>&1
  goto installer_done
)
:installer_done

for /f "delims=" %%C in ('git log -1 --oneline') do echo Up to date: %%C
echo ok >> "%LOG%"
if /i not "%~1"=="nopause" pause
exit /b 0

:upstream
if not defined UPSTREAM exit /b 0
if not exist "%ROOT%\phoenix-firestorm\.git" (
  echo Downloading the Firestorm source - this takes a while the first time...
  git clone -q https://github.com/FirestormViewer/phoenix-firestorm.git "%ROOT%\phoenix-firestorm" >> "%LOG%" 2>&1 || exit /b 0
)
for /f %%H in ('git -C "%ROOT%\phoenix-firestorm" rev-parse HEAD') do set "HAVE=%%H"
if /i "%HAVE%"=="%UPSTREAM%" exit /b 0
echo Moving the Firestorm source to %UPSTREAM:~0,10% to match the other PC...
git -C "%ROOT%\phoenix-firestorm" fetch -q origin >> "%LOG%" 2>&1
REM -f drops our hook edits; build.bat puts them back before building
git -C "%ROOT%\phoenix-firestorm" checkout -q -f %UPSTREAM% >> "%LOG%" 2>&1 || echo Couldn't switch the Firestorm source - see logs\sync.log
exit /b 0

:conflict
echo.
echo Both PCs changed the same file and git couldn't combine them.
echo Nothing was lost: ask Claude to resolve it, or run "git merge --abort" here
echo to go back to this PC's version. Details: logs\sync.log
git merge --abort >nul 2>&1
echo CONFLICT >> "%LOG%"
if /i not "%~1"=="nopause" pause
exit /b 2

:fail
echo SYNC FAILED >> "%LOG%"
if /i not "%~1"=="nopause" pause
exit /b 1
