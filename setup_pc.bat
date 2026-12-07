@echo off
REM ============================================================================
REM  Meltonian Viewer: set up a PC to build the viewer. Run once; safe to re-run.
REM
REM   1. checks the build tools and offers to install any that are missing
REM      (Git, CMake, Python, NSIS, Cygwin with patch, Visual Studio 2026 C++)
REM   2. gets the project from the NAS (\\TRUENAS\...\FirestormBuild-sync)
REM   3. adds the latest changes Claude left in _incoming\
REM   4. makes the Python environment with autobuild
REM   5. gets Firestorm's build variables
REM   6. syncs with the NAS and downloads the Firestorm source at the same commit
REM  Then run build.bat.
REM ============================================================================
setlocal EnableExtensions EnableDelayedExpansion
title Meltonian Viewer - PC setup
set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "NAS_BASE=\\TRUENAS\storage-share\FirestormBuild-sync"
set "NAS_REPO=%NAS_BASE%\project.git"
set "NAS_REPO_FWD=%NAS_REPO:\=/%"
set "LOG=%ROOT%\setup_pc.log"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
cd /d "%ROOT%"
echo === setup %DATE% %TIME% on %COMPUTERNAME% === >> "%LOG%"

echo.
echo [1/6] Checking the build tools...
call :check
echo tools missing:!MISSING! >> "%LOG%"
if not defined MISSING goto tools_ok
echo.
echo Missing:!MISSING!
echo Visual Studio is a large download (about 10 GB) and takes a while.
choice /M "Install the missing tools now"
if errorlevel 2 goto stop
call :install
call :refreshpath
call :check
if defined MISSING (
  echo.
  echo Still missing:!MISSING!
  echo still missing after install:!MISSING! >> "%LOG%"
  echo If an installer just finished, close this window and run setup_pc.bat again.
  goto stop
)
:tools_ok
echo All build tools found.
echo tools OK, VS at !VSPATH! >> "%LOG%"
echo   Visual Studio: !VSPATH!

echo.
echo [2/6] Getting the project from the NAS...
if not exist "%NAS_REPO%\HEAD" (
  echo Can't reach %NAS_REPO% - is the NAS on and the share reachable from this PC?
  goto stop
)
git config --global --get-all safe.directory 2>nul | findstr /i /x /c:"%NAS_REPO_FWD%" >nul || git config --global --add safe.directory "%NAS_REPO_FWD%"
if not exist "%ROOT%\.git" (
  git init -b main >> "%LOG%" 2>&1
  git remote add nas "%NAS_REPO%" >> "%LOG%" 2>&1
)
git config core.autocrlf false
git config core.longpaths true
git fetch nas >> "%LOG%" 2>&1 || (echo Fetch from the NAS failed - see setup_pc.log & goto stop)
git rev-parse --verify -q HEAD >nul 2>&1 || git checkout -q -f -B main nas/main >> "%LOG%" 2>&1
git branch -q --set-upstream-to=nas/main main >nul 2>&1
for /f "delims=" %%C in ('git log -1 --format^="%%h %%cd %%s" --date^=short') do echo   NAS version: %%C

echo.
echo [3/6] Adding the latest changes...
if exist "%ROOT%\_incoming\meltonian-latest.tgz" (
  tar -xzf "%ROOT%\_incoming\meltonian-latest.tgz" -C "%ROOT%" >> "%LOG%" 2>&1 || (echo Couldn't unpack the latest changes - see setup_pc.log & goto stop)
  del "%ROOT%\_incoming\meltonian-latest.tgz"
  rmdir "%ROOT%\_incoming" 2>nul
  echo   Added. They go to the NAS in step 6.
) else (
  echo   Nothing new to add.
)

echo.
echo [4/6] Python environment with autobuild...
if not exist "%ROOT%\venv\Scripts\python.exe" (
  !PYEXE! -m venv "%ROOT%\venv" >> "%LOG%" 2>&1 || (echo Couldn't make the Python environment - see setup_pc.log & goto stop)
)
"%ROOT%\venv\Scripts\python.exe" -m pip install -q --upgrade pip >> "%LOG%" 2>&1
"%ROOT%\venv\Scripts\python.exe" -m pip install -q autobuild llsd >> "%LOG%" 2>&1 || (echo autobuild install failed - see setup_pc.log & goto stop)
for /f "delims=" %%V in ('"%ROOT%\venv\Scripts\autobuild.exe" --version 2^>^&1') do echo   %%V

echo.
echo [5/6] Firestorm build variables...
if not exist "%ROOT%\fs-build-variables\variables" (
  git clone -q https://github.com/FirestormViewer/fs-build-variables.git "%ROOT%\fs-build-variables" >> "%LOG%" 2>&1 || (echo Couldn't download fs-build-variables - see setup_pc.log & goto stop)
)
echo   OK

echo.
echo [6/6] Syncing with the NAS and getting the Firestorm source (the first time is a large download)...
if not exist "%ROOT%\sync.bat" (echo sync.bat is missing from the project & goto stop)
call "%ROOT%\sync.bat" nopause
if errorlevel 1 (echo Sync reported a problem - see logs\sync.log & goto stop)
if not exist "%ROOT%\phoenix-firestorm\indra\newview\CMakeLists.txt" (
  echo The Firestorm source didn't download - see logs\sync.log
  goto stop
)

echo.
echo ============================================================
echo  Setup finished. Next: run build.bat (the first build takes
echo  an hour or more while it downloads libraries).
echo ============================================================
echo done >> "%LOG%"
pause
exit /b 0

:stop
echo.
echo Setup stopped. Fix the item above and run setup_pc.bat again.
pause
exit /b 1

REM ---------------------------------------------------------------------------
:check
set "MISSING="
where git >nul 2>&1 || set "MISSING=!MISSING! git"
where cmake >nul 2>&1 || if exist "%ProgramFiles%\CMake\bin\cmake.exe" (set "PATH=%ProgramFiles%\CMake\bin;!PATH!") else (set "MISSING=!MISSING! cmake")
set "PYEXE="
py -3 -c "import sys; assert sys.version_info >= (3, 9)" >nul 2>&1 && set "PYEXE=py -3"
if not defined PYEXE python -c "import sys; assert sys.version_info >= (3, 9)" >nul 2>&1 && set "PYEXE=python"
if not defined PYEXE set "MISSING=!MISSING! python"
if not exist "%ProgramFiles(x86)%\NSIS\makensis.exe" if not exist "%ProgramFiles%\NSIS\makensis.exe" set "MISSING=!MISSING! nsis"
if not exist "C:\cygwin64\bin\patch.exe" set "MISSING=!MISSING! cygwin"
set "VSPATH="
set "VSANY="
if not exist "%VSWHERE%" goto check_vs_done
"%VSWHERE%" -version "[18.0,19.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TEMP%\mv_vs.txt" 2>nul
set /p VSPATH=<"%TEMP%\mv_vs.txt"
"%VSWHERE%" -version "[18.0,19.0)" -products * -property installationPath > "%TEMP%\mv_vs.txt" 2>nul
set /p VSANY=<"%TEMP%\mv_vs.txt"
del "%TEMP%\mv_vs.txt" 2>nul
:check_vs_done
if not defined VSPATH set "MISSING=!MISSING! vs2026-cpp"
exit /b 0

REM ---------------------------------------------------------------------------
:install
set "WG=winget install -e --accept-package-agreements --accept-source-agreements --id"
echo !MISSING! | findstr /i /c:" git" >nul && (echo Installing Git... & !WG! Git.Git)
echo !MISSING! | findstr /i /c:"cmake" >nul && (echo Installing CMake... & !WG! Kitware.CMake)
echo !MISSING! | findstr /i /c:"python" >nul && (echo Installing Python... & !WG! Python.Python.3.13)
echo !MISSING! | findstr /i /c:"nsis" >nul && (echo Installing NSIS... & !WG! NSIS.NSIS)
echo !MISSING! | findstr /i /c:"cygwin" >nul && call :install_cygwin
echo !MISSING! | findstr /i /c:"vs2026" >nul && call :install_vs
exit /b 0

:install_cygwin
echo Installing Cygwin with patch...
curl -sSL -o "%TEMP%\cygwin-setup.exe" https://cygwin.com/setup-x86_64.exe || (echo Couldn't download the Cygwin installer & exit /b 1)
"%TEMP%\cygwin-setup.exe" -q -n -N -d -R C:\cygwin64 -l "%TEMP%\cygwin-packages" -s https://mirrors.kernel.org/sourceware/cygwin/ -P patch,coreutils,bash >> "%LOG%" 2>&1
REM the Cygwin installer hands off to an elevated copy and returns at once, so wait for it
echo Waiting for the Cygwin installer to finish (up to 15 minutes)...
for /l %%N in (1,1,90) do (
  if exist "C:\cygwin64\bin\patch.exe" (
    tasklist /fi "imagename eq cygwin-setup.exe" 2>nul | findstr /i "cygwin-setup" >nul || exit /b 0
  )
  timeout /t 10 /nobreak >nul
)
echo Cygwin didn't finish in time.
exit /b 0

:install_vs
if defined VSANY (
  echo Adding C++ desktop development to the Visual Studio 2026 already installed...
  echo Accept the Windows admin prompt; the Visual Studio Installer window shows progress.
  set "MV_VS=!VSANY!"
  powershell -NoProfile -Command "$p = Start-Process -FilePath (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\setup.exe') -ArgumentList 'modify','--installPath',([char]34 + $env:MV_VS + [char]34),'--add','Microsoft.VisualStudio.Workload.NativeDesktop','--includeRecommended','--passive','--norestart' -Verb RunAs -Wait -PassThru; exit $p.ExitCode"
  echo Visual Studio Installer exit code !ERRORLEVEL! >> "%LOG%"
  exit /b 0
)
echo Installing Visual Studio 2026 Community with C++ desktop development...
curl -sSL -o "%TEMP%\vs_community.exe" https://aka.ms/vs/18/stable/vs_community.exe || (echo Couldn't download the Visual Studio installer & exit /b 1)
echo Accept the Windows admin prompt; the Visual Studio Installer window shows progress.
powershell -NoProfile -Command "$p = Start-Process -FilePath (Join-Path $env:TEMP 'vs_community.exe') -ArgumentList '--add','Microsoft.VisualStudio.Workload.NativeDesktop','--includeRecommended','--passive','--wait','--norestart' -Verb RunAs -Wait -PassThru; exit $p.ExitCode"
echo Visual Studio Installer exit code !ERRORLEVEL! >> "%LOG%"
exit /b 0

REM picks up PATH changes made by the installers without reopening the window
:refreshpath
for /f "usebackq delims=" %%P in (`powershell -NoProfile -Command "[Environment]::GetEnvironmentVariable('Path','Machine') + ';' + [Environment]::GetEnvironmentVariable('Path','User')"`) do set "PATH=%%P"
exit /b 0
