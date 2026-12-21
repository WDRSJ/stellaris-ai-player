@echo off
setlocal DisableDelayedExpansion
echo Host creates the private invitation. Peer enters it.
choice /C HP /N /M "H = Host, P = Peer: "
if errorlevel 3 exit /b 1
if errorlevel 2 goto :peer
if errorlevel 1 goto :host
exit /b 1
:host
"%~dp0exchange\Exchange.exe" pair --unified Host
goto :finish
:peer
"%~dp0exchange\Exchange.exe" pair --unified Peer
:finish
set "rc=%errorlevel%"
pause
exit /b %rc%
