@echo off
setlocal DisableDelayedExpansion
set "NODE_OPTIONS="
set "NODE_PATH="
"%~dp0runtime\node.exe" "%~dp0Host-DSH.mjs" --status
set "rc=%errorlevel%"
pause
exit /b %rc%
