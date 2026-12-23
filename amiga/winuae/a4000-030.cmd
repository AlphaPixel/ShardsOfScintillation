@powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run.ps1" a4000-030 %*
@if errorlevel 1 pause
