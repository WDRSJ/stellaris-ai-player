@echo off
setlocal DisableDelayedExpansion
set "NODE_OPTIONS="
set "NODE_PATH="
set "STL_AI_FOLDER=%~dp0"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$ErrorActionPreference = 'Stop'; $folder = $env:STL_PLUGINS_DIR; if (-not $folder) { $folder = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Paradox Interactive\Stellaris\plugins' } elseif ($folder -notmatch '^[A-Za-z]:[\\/]' -or [IO.Path]::GetFullPath($folder).TrimEnd('\').Length -le 3) { throw 'Check STL_PLUGINS_DIR.' }; $installed = Join-Path ([IO.Path]::GetFullPath($folder)) 'stellaris-ai-player'; if ([IO.Path]::GetFullPath($env:STL_AI_FOLDER).TrimEnd('\') -ne $installed) { throw 'Use Host-DSH.cmd from the installed launcher plugin folder.' }"
if errorlevel 1 (
    pause
    exit /b 1
)
"%~dp0runtime\node.exe" "%~dp0Host-DSH.mjs"
set "rc=%errorlevel%"
pause
exit /b %rc%
