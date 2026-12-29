@echo off
REM ============================================================================
REM  Publish the newest installer to GitHub Releases.
REM    release.bat           test build (pre-release; the main download link doesn't move)
REM    release.bat stable    stable release (becomes "latest", the link on Medium)
REM  Release notes: the "Unreleased" part of CHANGELOG.md (moved under the new version's
REM  heading when you publish). release_notes.md, if present, is used instead; the commit
REM  list only when neither has anything.
REM ============================================================================
setlocal EnableExtensions EnableDelayedExpansion
set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "REPO=Meltonian/meltonian-viewer"
set "OUT=%ROOT%\phoenix-firestorm\build-vc180-64\newview\Release"
cd /d "%ROOT%"
where gh >nul 2>&1 || (echo Run publish_setup.bat first. & goto stop)

set "EXE="
for /f "delims=" %%F in ('dir /b /o-d "%OUT%\*_Setup.exe" 2^>nul') do if not defined EXE set "EXE=%%F"
if not defined EXE (echo No installer found in %OUT% - run build.bat first. & goto stop)

REM Firestorm version from the file name, e.g. ..._7-4-0-83359_Setup.exe -> 7.4.0.83359
set "FSVER="
for /f "delims=" %%V in ('powershell -NoProfile -Command "if('%EXE%' -match '(\d+-\d+-\d+-\d+)_Setup'){$matches[1] -replace '-','.'}"') do set "FSVER=%%V"
for /f %%I in ('powershell -NoProfile -Command "Get-Date -Format yyyy.MM.dd"') do set "DAY=%%I"
for /f %%I in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmm"') do set "STAMP=%%I"
for /f "delims=" %%I in ('powershell -NoProfile -Command "(Get-Item '%OUT%\%EXE%').LastWriteTime.ToString('yyyy-MM-dd HH:mm')"') do set "BUILT=%%I"
for /f "delims=" %%I in ('powershell -NoProfile -Command "(Get-Date).ToString('MMMM d, yyyy', [Globalization.CultureInfo]::InvariantCulture)"') do set "DATELONG=%%I"

if /i "%~1"=="stable" (
  set "TAG=v%DAY%"
  set "TITLE=Meltonian Viewer %DAY%"
  set "KIND=--latest"
) else (
  set "TAG=test-%STAMP%"
  set "TITLE=Test build %STAMP% (Firestorm %FSVER%)"
  set "KIND=--prerelease"
)
gh release view %TAG% -R %REPO% >nul 2>&1 && (
  if /i "%~1"=="stable" set "TAG=v%DAY%-%STAMP:~9%"
)

if not exist "%ROOT%\release" mkdir "%ROOT%\release"
set "ASSET=MeltonianViewer-%FSVER%-%STAMP%-Setup.exe"
copy /y "%OUT%\%EXE%" "%ROOT%\release\%ASSET%" >nul || goto stop
for /f "delims=" %%H in ('powershell -NoProfile -Command "(Get-FileHash '%ROOT%\release\%ASSET%' -Algorithm SHA256).Hash"') do set "SHA=%%H"
for /f "delims=" %%S in ('powershell -NoProfile -Command "'{0:N0} MB' -f ((Get-Item '%ROOT%\release\%ASSET%').Length/1MB)"') do set "SIZE=%%S"

REM notes: release_notes.md if present, else the changelog's Unreleased part, else commits since the last release
set "NOTES=%ROOT%\release\notes.md"
set "PY=%ROOT%\venv\Scripts\python.exe"
set "HASCL="
set "PROMOTE="
if exist "%PY%" "%PY%" "%ROOT%\meltonian\changelog.py" notes "%ROOT%\release\changelog-notes.md" && set "HASCL=1"
REM a stable release with nothing new since the last test build: that test build becomes the main download
if /i "%~1"=="stable" if not defined HASCL if exist "%PY%" (
  for /f "delims=" %%T in ('call "%PY%" "%ROOT%\meltonian\changelog.py" latest "%ROOT%\release\changelog-notes.md"') do set "PROMOTE=%%T"
)
if exist "%ROOT%\release_notes.md" (
  copy /y "%ROOT%\release_notes.md" "%NOTES%" >nul
) else if defined HASCL (
  copy /y "%ROOT%\release\changelog-notes.md" "%NOTES%" >nul
) else if defined PROMOTE (
  > "%NOTES%" echo The test build %PROMOTE% is now the main download.
  >> "%NOTES%" echo.
  type "%ROOT%\release\changelog-notes.md" >> "%NOTES%"
) else (
  > "%NOTES%" echo ## Changes
  set "LAST="
  for /f "delims=" %%T in ('git describe --tags --abbrev^=0 2^>nul') do set "LAST=%%T"
  if defined LAST (git log --no-merges --format="- %%s" !LAST!..HEAD >> "%NOTES%") else (git log --no-merges -15 --format="- %%s" >> "%NOTES%")
)
>> "%NOTES%" echo.
>> "%NOTES%" echo ---
>> "%NOTES%" echo Built %BUILT% from Firestorm %FSVER%. Full history: [CHANGELOG.md](https://github.com/%REPO%/blob/main/CHANGELOG.md^)
>> "%NOTES%" echo `%ASSET%` (%SIZE%^) SHA-256: `%SHA%`
>> "%NOTES%" echo.
>> "%NOTES%" echo Windows may say *"Windows protected your PC"* because the installer isn't code-signed yet: click **More info, Run anyway**.

echo.
echo   Release : %TITLE%
echo   Tag     : %TAG%  (%KIND:--=%)
echo   File    : %ASSET%  %SIZE%
echo   Built   : %BUILT%
echo   Notes   : %NOTES%
echo.
echo This is published publicly on github.com/%REPO%.
choice /M "Publish it"
if errorlevel 2 goto stop

REM the changelog's Unreleased part becomes this version's section
if defined HASCL (
  if /i "%~1"=="stable" ("%PY%" "%ROOT%\meltonian\changelog.py" stamp %TAG% "(%DATELONG%)") else ("%PY%" "%ROOT%\meltonian\changelog.py" stamp %TAG% "(test, %DATELONG%)")
  git add CHANGELOG.md && git commit -q -m "Changelog for %TAG%"
) else if defined PROMOTE (
  "%PY%" "%ROOT%\meltonian\changelog.py" promote %TAG% "(%DATELONG%)" %PROMOTE%
  git add CHANGELOG.md && git commit -q -m "Changelog for %TAG%"
)
git push -q github main || (echo Couldn't push the source to GitHub. & goto stop)
gh release create %TAG% "%ROOT%\release\%ASSET%" -R %REPO% --target main --title "%TITLE%" --notes-file "%NOTES%" %KIND% || goto stop
git fetch -q github --tags
echo.
echo Published: https://github.com/%REPO%/releases/tag/%TAG%
if /i "%~1"=="stable" echo Download link for Medium: https://github.com/%REPO%/releases/latest
del "%ROOT%\release\%ASSET%" 2>nul
REM used notes are kept as release\notes-<tag>.md so the next release starts fresh
if exist "%ROOT%\release_notes.md" move /y "%ROOT%\release_notes.md" "%ROOT%\release\notes-%TAG%.md" >nul
pause
exit /b 0
:stop
echo Not published.
pause
exit /b 1
