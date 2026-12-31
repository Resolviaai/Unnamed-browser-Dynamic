@echo off
setlocal
cd /d "%~dp0"
if not exist "build\Search.exe" (
  echo Build Search.exe first using build.ps1
  pause
  exit /b 1
)
start "" "build\Search.exe" %*
