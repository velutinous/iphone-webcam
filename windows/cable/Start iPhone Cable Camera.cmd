@echo off
title iPhone Cable Camera
where node >nul 2>nul || (echo Install Node.js from https://nodejs.org first. & pause & exit /b 1)
echo Keep this window open while you use the camera. Close it to stop.
echo.
tasklist /fi "imagename eq iTunes.exe" | find /i "iTunes.exe" >nul || start "" "shell:AppsFolder\AppleInc.iTunes_nzyj5cx40ttqa!iTunes"
tasklist /fi "imagename eq IPhoneWebcam.exe" | find /i "IPhoneWebcam.exe" >nul || start "" "%ProgramFiles%\IPhoneWebcam\IPhoneWebcam.exe"
node "%~dp0usb-forward.js"
echo.
echo The cable connection stopped. If it says the address is in use, it is already running.
pause
