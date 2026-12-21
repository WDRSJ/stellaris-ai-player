@echo off
setlocal DisableDelayedExpansion
set "STL_AI_FOLDER=%~dp0"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$ErrorActionPreference = 'Stop'; $dir = $env:STL_AI_FOLDER; $run = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $dir 'm56-run.json') | ConvertFrom-Json; if ($run.role -cnotin 'Host','Peer') { throw 'Pair this session first' }; & (Join-Path $dir 'exchange\Exchange.exe') run --unified $run.role; exit $LASTEXITCODE"
set "rc=%errorlevel%"
pause
exit /b %rc%
