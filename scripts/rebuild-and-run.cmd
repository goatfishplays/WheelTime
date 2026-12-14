@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0rebuild-and-run.ps1" %*
exit /b %ERRORLEVEL%
