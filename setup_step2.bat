@echo off
setlocal
set ROOT=%~dp0
set LOG=%ROOT%setup_step2.log
> "%LOG%" echo === Firestorm setup step 2 %DATE% %TIME% ===

>> "%LOG%" echo --- git line endings (global overrides system) ---
git config --global core.autocrlf false >> "%LOG%" 2>&1
git config --get core.autocrlf >> "%LOG%" 2>&1

>> "%LOG%" echo.
>> "%LOG%" echo --- pick a real (non-Store) Python ---
set PY=
if exist C:\Python3\python.exe set PY=C:\Python3\python.exe
if not defined PY if exist "%LOCALAPPDATA%\Python\bin\python.exe" set PY=%LOCALAPPDATA%\Python\bin\python.exe
if not defined PY (
  >> "%LOG%" echo ERROR: no python.org / install-manager Python found
  goto done
)
>> "%LOG%" echo Using %PY%
"%PY%" --version >> "%LOG%" 2>&1
"%PY%" -c "import sys; print(sys.executable)" >> "%LOG%" 2>&1

>> "%LOG%" echo.
>> "%LOG%" echo --- create venv at %ROOT%venv ---
if not exist "%ROOT%venv\Scripts\python.exe" "%PY%" -m venv "%ROOT%venv" >> "%LOG%" 2>&1
call "%ROOT%venv\Scripts\activate.bat"
python -m pip install --upgrade pip >> "%LOG%" 2>&1
python -m pip install -r "%ROOT%phoenix-firestorm\requirements.txt" >> "%LOG%" 2>&1

>> "%LOG%" echo.
>> "%LOG%" echo --- checks (inside venv) ---
where python >> "%LOG%" 2>&1
python --version >> "%LOG%" 2>&1
where autobuild >> "%LOG%" 2>&1
autobuild --version >> "%LOG%" 2>&1
where patch >> "%LOG%" 2>&1
patch --version >> "%LOG%" 2>&1
where bash >> "%LOG%" 2>&1
:done
>> "%LOG%" echo === done ===
