[CmdletBinding()]
param([switch]$Tests,[switch]$CompileTestsOnly,[switch]$P0)
$ErrorActionPreference = 'Stop'
$dir = Join-Path $PSScriptRoot '..\..\build\m56-exchange'
if($P0){
  $manifest=Get-Content (Join-Path $PSScriptRoot '..\..\plugin\stl-plugin.template.json') -Raw | ConvertFrom-Json
  if($manifest.name -notmatch ' M5\.6-(p0-\d{8}\.\d+)$'){throw 'Invalid build identifier'}
  $dir=Join-Path $PSScriptRoot "..\..\build\$($Matches[1])\exchange"
}
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$compiler = Join-Path $env:windir 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
Push-Location $PSScriptRoot
try {
  $opts = @('/nologo','/platform:x64','/optimize+','/checked+', '/codepage:65001','/warnaserror+', '/r:System.Web.Extensions.dll','/r:System.Security.dll')
  & $compiler @opts "/out:$dir\Exchange.exe" Exchange.cs
  if ($LASTEXITCODE) { throw 'Exchange build failed' }
  if ($Tests -or $CompileTestsOnly) {
    & $compiler @opts "/out:$dir\TestExchange.exe" /main:TestExchange Exchange.cs TestExchange.cs
    if ($LASTEXITCODE) { throw 'Exchange tests build failed' }
    if ($CompileTestsOnly) { return }
    & "$dir\TestExchange.exe"
    if ($LASTEXITCODE) { throw 'Exchange regression failed' }
  }
} finally {Pop-Location}
