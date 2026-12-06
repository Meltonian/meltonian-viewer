@echo off
set LOG=%~dp0check_tools.log
> "%LOG%" echo === Firestorm toolchain check %DATE% %TIME% ===
for %%T in (git cmake python pip patch bash autobuild makensis) do (
  >> "%LOG%" echo.
  >> "%LOG%" echo --- %%T ---
  where %%T >> "%LOG%" 2>&1
)
>> "%LOG%" echo.
>> "%LOG%" echo --- versions ---
git --version >> "%LOG%" 2>&1
cmake --version >> "%LOG%" 2>&1
python --version >> "%LOG%" 2>&1
pip --version >> "%LOG%" 2>&1
patch --version >> "%LOG%" 2>&1
autobuild --version >> "%LOG%" 2>&1
>> "%LOG%" echo.
>> "%LOG%" echo --- git core.autocrlf ---
git config --global --get core.autocrlf >> "%LOG%" 2>&1
git config --system --get core.autocrlf >> "%LOG%" 2>&1
>> "%LOG%" echo.
>> "%LOG%" echo --- Visual Studio ---
set VSW="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist %VSW% (
  %VSW% -all -products * -format text -property displayName >> "%LOG%" 2>&1
  %VSW% -all -products * -format text -property installationVersion >> "%LOG%" 2>&1
  %VSW% -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format text -property installationPath >> "%LOG%" 2>&1
) else (
  >> "%LOG%" echo vswhere not found - Visual Studio installer missing
)
>> "%LOG%" echo.
>> "%LOG%" echo --- AUTOBUILD_VSVER=%AUTOBUILD_VSVER% ---
>> "%LOG%" echo.
>> "%LOG%" echo --- PATH ---
>> "%LOG%" echo %PATH%
>> "%LOG%" echo.
>> "%LOG%" echo --- direct checks ---
if exist C:\cygwin64\bin\bash.exe (>> "%LOG%" echo Cygwin found at C:\cygwin64) else (>> "%LOG%" echo Cygwin NOT at C:\cygwin64)
if exist C:\cygwin\bin\bash.exe >> "%LOG%" echo Cygwin found at C:\cygwin
if exist C:\cygwin64\bin\patch.exe (>> "%LOG%" echo patch.exe present in C:\cygwin64\bin) else (>> "%LOG%" echo patch.exe MISSING from C:\cygwin64\bin - re-run Cygwin setup, add Devel/patch)
if exist C:\Python3\python.exe (>> "%LOG%" echo C:\Python3\python.exe present) else (>> "%LOG%" echo C:\Python3 not installed yet)
>> "%LOG%" echo === done ===
