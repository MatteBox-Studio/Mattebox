@echo off
setlocal
set "DEV_CACHE_SCRIPT=%~dp0clean_dev_cache.py"
powershell -NoProfile -WindowStyle Hidden -Command "& python $env:DEV_CACHE_SCRIPT --gui --all"
endlocal
