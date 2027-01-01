@echo off
setlocal
cd /d "%~dp0"
if not exist "build\SAPPION.exe" (
  echo Build SAPPION.exe first using build.ps1
  pause
  exit /b 1
)
start "" "build\SAPPION.exe" %*
