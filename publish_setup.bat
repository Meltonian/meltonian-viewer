@echo off
REM ============================================================================
REM  One-time: put the Meltonian Viewer source on GitHub (Meltonian/meltonian-viewer)
REM  and get the GitHub command line ready for release.bat. Safe to re-run.
REM ============================================================================
setlocal EnableExtensions
set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "REPO=Meltonian/meltonian-viewer"
cd /d "%ROOT%"

where gh >nul 2>&1 || (
  echo Installing the GitHub command line...
  winget install -e --id GitHub.cli --accept-package-agreements --accept-source-agreements
  set "PATH=%PATH%;%ProgramFiles%\GitHub CLI"
)
where gh >nul 2>&1 || (echo GitHub CLI didn't install - close this window and run publish_setup.bat again. & goto stop)

gh auth status >nul 2>&1 || (
  echo.
  echo Sign in to GitHub as Meltonian. A browser window opens; enter the code shown here.
  gh auth login --hostname github.com --git-protocol https --web || goto stop
)
gh auth setup-git >nul 2>&1

gh repo view %REPO% >nul 2>&1 || (
  echo Creating the public repository %REPO% ...
  gh repo create %REPO% --public --description "Second Life viewer for roleplayers, built on Firestorm" --homepage "https://github.com/%REPO%/releases/latest" || goto stop
)

git remote get-url github >nul 2>&1 || git remote add github https://github.com/%REPO%.git
git add README.md LICENSE .gitignore release.bat publish_setup.bat >nul 2>&1
git diff --cached --quiet || git commit -q -m "Public README, licence and release scripts"
echo Pushing the source to GitHub...
git push -u github main || goto stop
REM keep the NAS in step too
if exist "%ROOT%\sync.bat" call "%ROOT%\sync.bat" nopause

echo.
echo Done: https://github.com/%REPO%
echo After each build, run release.bat to publish the installer as a test build.
pause
exit /b 0
:stop
echo Stopped - see the message above.
pause
exit /b 1
