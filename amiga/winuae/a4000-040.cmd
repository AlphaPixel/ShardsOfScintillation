@powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run.ps1" a4000-040 %*
@if errorlevel 1 pause
