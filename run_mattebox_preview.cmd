@echo off
setlocal
set "ROOT=%~dp0"
set "BUILD=%ROOT%build\sdk"

if not exist "%BUILD%\MatteBox.exe" (
  echo MatteBox.exe is missing. Build it with dev\tools\build_windows.cmd --sdk-qt --target MatteBox --target FrameLauncher
  pause
  exit /b 1
)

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

if exist "%ROOT%build\python310\python.exe" set "MATTEBOX_PYTHON_EXE=%ROOT%build\python310\python.exe"
set "PYTHONUTF8=1"
for /f "delims=" %%P in ('where python.exe 2^>nul') do if not defined MATTEBOX_PYTHON_EXE set "MATTEBOX_PYTHON_EXE=%%P"
if not defined MATTEBOX_PYTHON_EXE (
  echo Python 3 was not found on PATH.
  pause
  exit /b 1
)

set "PATH=%BUILD%;%PATH%"
for /d %%D in ("%ROOT%..\*") do if exist "%%~fD\ffmpeg\bin\ffmpeg.exe" set "PATH=%%~fD\ffmpeg\bin;%PATH%"
set "QT_PLUGIN_PATH=%BUILD%"
set "QT_QPA_PLATFORM_PLUGIN_PATH=%BUILD%\platforms"
tasklist /FI "IMAGENAME eq MatteBox.exe" | find /I "MatteBox.exe" >nul
if not errorlevel 1 exit /b 0
start "MatteBox Preview" "%BUILD%\MatteBox.exe"
endlocal
