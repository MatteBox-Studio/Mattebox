@echo off
REM Local preview launcher. It always runs build\sdk\MatteBox.exe, the one dev build
REM that counts as "the latest". Nothing else in build\ is newer by definition.
REM
REM After every code change:
REM   1. dev\tools\build_windows.cmd --sdk-qt --target MatteBox --target FrameLauncher
REM   2. update LATEST_BUILD / LATEST_CHANGE at the top of dev\tools\preview_status.py
REM   3. double-click this file
REM
REM This file stays pure ASCII on purpose: cmd.exe misparses UTF-8 batch files, so all
REM Chinese output (program path, build time, what changed, stale-build warning) comes
REM from dev\tools\preview_status.py.
setlocal
set "ROOT=%~dp0"
REM %0 can arrive wrapped in quotes when the script is started through cmd /c "...";
REM strip them so ROOT is a plain directory path.
set ROOT=%ROOT:"=%
REM Windows argument parsing reads a trailing backslash as an escaped quote, so the
REM Python helper gets the directory without its trailing separator.
set "ROOTDIR=%ROOT:~0,-1%"
set "BUILD=%ROOT%build\sdk"
set "APP=%BUILD%\MatteBox.exe"

if exist "%ROOT%build\python310\python.exe" set "MATTEBOX_PYTHON_EXE=%ROOT%build\python310\python.exe"
set "PYTHONUTF8=1"
for /f "delims=" %%P in ('where python.exe 2^>nul') do if not defined MATTEBOX_PYTHON_EXE set "MATTEBOX_PYTHON_EXE=%%P"
if not defined MATTEBOX_PYTHON_EXE (
  echo Python 3 was not found: neither build\python310\python.exe nor python.exe on PATH.
  echo MatteBox needs it to run the bridge. Install Python 3.10/3.12 64-bit and retry.
  pause
  exit /b 1
)

set "STALE=0"
set "MISSING=0"
"%MATTEBOX_PYTHON_EXE%" "%ROOT%dev\tools\preview_status.py" "%ROOTDIR%"
if errorlevel 3 set "STALE=1"
if errorlevel 1 if not errorlevel 3 set "MISSING=1"
if "%MISSING%"=="1" (
  pause
  exit /b 1
)
if "%STALE%"=="1" pause >nul
echo.

for %%D in (bridge modules models) do (
  if not exist "%BUILD%\%%D" (
    mklink /J "%BUILD%\%%D" "%ROOT%%%D" >nul
    if errorlevel 1 (
      echo Could not prepare the local %%D folder.
      pause
      exit /b 1
    )
  )
)

set "PATH=%BUILD%;%PATH%"
for /d %%D in ("%ROOT%..\*") do if exist "%%~fD\ffmpeg\bin\ffmpeg.exe" set "PATH=%%~fD\ffmpeg\bin;%PATH%"
set "QT_PLUGIN_PATH=%BUILD%"
set "QT_QPA_PLATFORM_PLUGIN_PATH=%BUILD%\platforms"
tasklist /FI "IMAGENAME eq MatteBox.exe" | find /I "MatteBox.exe" >nul
if not errorlevel 1 exit /b 0
start "MatteBox Preview" "%APP%"
endlocal
