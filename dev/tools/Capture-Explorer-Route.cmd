@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0explorer_route_capture.ps1" %*
set "capture_exit=%ERRORLEVEL%"
if "%~1"=="" pause
exit /b %capture_exit%
