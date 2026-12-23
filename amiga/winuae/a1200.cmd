@powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run.ps1" a1200 %*
@if errorlevel 1 pause
