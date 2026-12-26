@echo off
setlocal DisableDelayedExpansion
set "NODE_OPTIONS="
set "NODE_PATH="
"%~dp0runtime\node.exe" "%~dp0Host-Control.mjs" --interactive
set "rc=%errorlevel%"
pause
exit /b %rc%
