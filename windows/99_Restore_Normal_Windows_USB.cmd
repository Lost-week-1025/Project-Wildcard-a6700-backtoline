@echo off
title Project Wildcard a6700 -- Restore Normal Windows USB (SD Card Access)
rem 1-Click Restore Default Windows USB Mass Storage (USBSTOR) for Sony a6700
rem Removes custom WinUSB/libusb INF for 054C:0E76 so Windows Explorer mounts your SD card again.
cd /d "%~dp0"

net session >nul 2>&1
if %errorLevel% neq 0 (
  echo Requesting Administrator privileges to restore normal Windows USB Mass Storage...
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)

if exist ".venv\Scripts\python.exe" (
  set "PY=%~dp0.venv\Scripts\python.exe"
) else (
  where py >nul 2>&1 && (set "PY=py -3") || (set "PY=python")
)

set "RUNNER=%~dp0..\runner\a6700_ram_runner.py"

echo ============================================================
echo   Project Wildcard a6700 -- Restore Normal Windows USB
echo ============================================================
echo.
%PY% -I -B "%RUNNER%" --restore-driver
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
