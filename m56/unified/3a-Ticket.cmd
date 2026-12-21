@echo off
setlocal DisableDelayedExpansion
"%~dp0exchange\Exchange.exe" ticket --unified Host
set "rc=%errorlevel%"
pause
exit /b %rc%
