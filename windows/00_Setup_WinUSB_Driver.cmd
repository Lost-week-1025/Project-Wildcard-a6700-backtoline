@echo off
title Project Wildcard a6700 -- 1-Click Windows WinUSB Driver Setup
rem 1-Click Windows WinUSB Driver Installer for Sony a6700 (054C:0E76 & 054C:0336)
rem Automatically requests Administrator privileges via UAC when double-clicked.
cd /d "%~dp0"

net session >nul 2>&1
if %errorLevel% neq 0 (
  echo Requesting Administrator privileges to install Microsoft WinUSB driver...
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)

if not exist ".venv\Scripts\python.exe" (
  echo First-time launch detected -- running offline Python setup first...
  echo.
  call "%~dp0setup.cmd" --no-pause
  if errorlevel 1 (
    echo.
    echo [ERROR] Python setup failed.
    pause
    exit /b 1
  )
  echo.
)

set "PY=%~dp0.venv\Scripts\python.exe"
set "RUNNER=%~dp0..\runner\a6700_ram_runner.py"

echo ============================================================
echo   Project Wildcard a6700 -- 1-Click Windows WinUSB Setup
echo   Connect your a6700 ON in Mass Storage (MSC) mode first.
echo ============================================================
echo.
"%PY%" -I -B "%RUNNER%" --setup-driver
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
