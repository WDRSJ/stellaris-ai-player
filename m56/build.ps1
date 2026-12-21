#Requires -Version 7.3
$savedCompileOptions=$env:CL
Push-Location (Split-Path $PSScriptRoot)
try {
$ErrorActionPreference='Stop'
$manifest=Get-Content plugin/stl-plugin.template.json -Raw | ConvertFrom-Json
if($manifest.name -notmatch ' M5\.6-(p0-\d{8}\.\d+)$'){throw "Invalid build identifier"}
$buildFolder=Join-Path build $Matches[1]
New-Item -Path $buildFolder -ItemType Directory -Force | Out-Null
$env:CL=if ($env:STL_AI_COMPILE_JOBS -match '^[1-6]$') { '/MP'+$env:STL_AI_COMPILE_JOBS } else { '/MP2' }
$vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(-not $vs){throw 'Visual Studio 2022 x64 C++ tools required'}
$cmake=Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if(-not (Test-Path -LiteralPath $cmake -PathType Leaf)){throw 'Visual Studio CMake component required'}
$toolRoot='mcp-server/node_modules'
if(-not (Test-Path -LiteralPath "$toolRoot/typescript/bin/tsc" -PathType Leaf)){
    # Allow the existing development checkout to retain its shared tools.
    $toolRoot='agent-driver/node_modules'
}
if(-not (Test-Path -LiteralPath "$toolRoot/typescript/bin/tsc" -PathType Leaf) -or
   -not (Test-Path -LiteralPath "$toolRoot/@types/node/package.json" -PathType Leaf)){
    throw 'Run npm ci --include=dev --ignore-scripts in mcp-server first'
}
node "$toolRoot/typescript/bin/tsc" -p mcp-server --typeRoots "$toolRoot/@types" --listEmittedFiles *> "$buildFolder/ts.log"
$code=$LASTEXITCODE
Get-Content "$buildFolder/ts.log" -Tail 3
if($code){throw "TypeScript failed"}
& $cmake -S . -B "$buildFolder/x64" -G 'Visual Studio 17 2022' -A x64 *> "$buildFolder/configure.log"
if($LASTEXITCODE){Get-Content "$buildFolder/configure.log";throw "generate failed"}
& $cmake --build "$buildFolder/x64" --config Release --target stellaris_ai_player --parallel 1 -- /nr:false *> "$buildFolder/msvc.log"
$code=$LASTEXITCODE
Get-Content "$buildFolder/msvc.log" -Tail 10
if($code){throw "MSVC failed"}
& (Join-Path $PSScriptRoot 'exchange/build.ps1') -P0
} finally {
    $env:CL=$savedCompileOptions
    Pop-Location
}
