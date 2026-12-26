#Requires -Version 7.3
[CmdletBinding()]
param(
    [ValidateSet('Package','Check','Clean','Live','Compare','Snapshot','Version','Update')]
    [string]$Task='Package',
    [string]$Version, [string]$Game, [string]$BuildId, [string]$Exe,
    [string]$NodeRoot=$env:STELLARIS_AI_NODE_ROOT,
    [string]$Previous, [string[]]$UpgradeFrom, [string]$LauncherDir,
    [switch]$Isolated, [switch]$KeepBuild, [switch]$VerifySource,
    [string]$SessionTrace, [string]$LiveSession,
    [switch]$Artifacts, [switch]$Preview
)
$ErrorActionPreference='Stop'
$oldPython=$env:PYTHONUTF8
$oldCmake=$env:CMAKE_EXE
$env:PYTHONUTF8='1'
function Invoke-PlayerPython {
    & python -B @args
    if ($LASTEXITCODE) { throw "Maintenance failed ($LASTEXITCODE) $args" }
}
function Get-PlayerRuntime {
    if($NodeRoot){return (Resolve-Path -LiteralPath $NodeRoot).Path}
    # Use a separately redistributable Node binary with its original license.
    $name='node-v22.22.0-win-x64'
    $dir=Join-Path $PSScriptRoot 'build/tooling'
    $root=Join-Path $dir $name
    if(!(Test-Path "$root/node.exe") -or !(Test-Path "$root/LICENSE")){
        New-Item -Type Directory -Force $dir|Out-Null
        $zip=Join-Path $dir "$name.zip"
        if(!(Test-Path -LiteralPath $zip)){
            Invoke-WebRequest "https://nodejs.org/dist/v22.22.0/$name.zip" -OutFile "$zip.partial" -MaximumRetryCount 2
            [IO.File]::Move("$zip.partial",$zip)
        }
        $archive=[IO.Compression.ZipFile]::OpenRead($zip)
        try{
            New-Item -Type Directory -Force $root|Out-Null
            foreach($file in 'LICENSE','node.exe'){
                [IO.Compression.ZipFileExtensions]::ExtractToFile($archive.GetEntry("$name/$file"),"$root/$file",$true)
            }
        }finally{$archive.Dispose()}
    }
    return $root
}
Push-Location $PSScriptRoot
try {
    if($Task -eq 'Update'){
        $remote = git remote get-url origin
        if($LASTEXITCODE -or $remote -notmatch '^(https://github.com/|git@github.com:)WDRSJ/stellaris-ai-player(\.git)?$'){
            throw 'Check origin before updating'
        }
        $opts=@()
        if($remote.StartsWith('https:') -and !$env:HTTPS_PROXY){
            $uri=[uri]$remote
            $proxy=[Net.Http.HttpClient]::DefaultProxy.GetProxy($uri)
            if($proxy -and $proxy -ne $uri -and $proxy.IsLoopback){$opts=@('-c',"http.proxy=$proxy")}
        }
        & git @opts fetch origin main
        if($LASTEXITCODE){throw 'Could not fetch main'}
        $branch=git branch --show-current
        $dirty=git --no-optional-locks status --porcelain
        if($LASTEXITCODE -or $dirty -or $branch -ne 'main'){
            Write-Host 'Fetched only. Finish local work before fast-forwarding main.'
            return
        }
        git merge --ff-only origin/main
        if($LASTEXITCODE){throw 'No fast-forward. Resolve branch divergence in GitHub Desktop.'}
        return
    }
    if($Task -eq 'Clean'){
        $opts=@('--deps')
        if($Artifacts){$opts+='--artifacts'}
        if($Preview){$opts+='--preview'}
        Invoke-PlayerPython maintenance/clean.py @opts
        return
    }
    if($Task -eq 'Live'){Invoke-PlayerPython maintenance/live.py;return}
    $v=Get-Content version.json -Raw | ConvertFrom-Json
    if($Task -in 'Compare','Snapshot'){
        $opts=@($(if($Task -eq 'Snapshot'){'--snapshot'}else{'--before'}),$(if($Game){$Game}else{$v.game}))
        if($Exe){$opts+=@('--exe',$Exe)}
        Invoke-PlayerPython maintenance/compat.py @opts
        return
    }
    if($Task -eq 'Version'){
        if(!$Version){throw 'Provide -Version x.y.z'}
        $opts=@('set','--version',$Version)
        if($BuildId){$opts+=@('--build',$BuildId)}
        if($Game){$opts+=@('--game',$Game)}
        Invoke-PlayerPython maintenance/version.py @opts
        return
    }
    Invoke-PlayerPython maintenance/version.py check
    Invoke-PlayerPython maintenance/compat.py
    $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if(!$vs){throw 'Visual Studio 2022 with desktop C++ and CMake required'}
    $env:CMAKE_EXE=Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $opts=@('ci','--prefix','mcp-server','--include=dev','--ignore-scripts','--no-audit','--no-fund')
    if(!$env:HTTPS_PROXY -and !$env:npm_config_https_proxy){
        $uri=[uri]'https://registry.npmjs.org'
        $proxy=[Net.Http.HttpClient]::DefaultProxy.GetProxy($uri)
        if($proxy -and $proxy -ne $uri -and $proxy.IsLoopback){$opts+="--https-proxy=$proxy"}
    }
    & npm.cmd @opts
    if($LASTEXITCODE){throw 'npm ci failed'}
    & ./m56/build.ps1
    Invoke-PlayerPython maintenance/regression.py
    if($Task -eq 'Package'){
        $opts=@('--node-root',(Get-PlayerRuntime))
        if($Previous){$opts+=@('--previous',$Previous)}
        foreach($path in $UpgradeFrom){$opts+=@('--upgrade-from',$path)}
        if($LauncherDir){$opts+=@('--launcher-dir',$LauncherDir)}
        if($Isolated){$opts+='--isolated'}
        if($VerifySource){$opts+='--verify-source'}
        if($SessionTrace -or $LiveSession){
            if(!$SessionTrace -or !$LiveSession){throw 'Supply both -SessionTrace and -LiveSession'}
            $opts+=@('--session-trace',(Resolve-Path -LiteralPath $SessionTrace).Path,'--live-session',$LiveSession)
        }
        Invoke-PlayerPython maintenance/release.py @opts
    }
    if(!$KeepBuild){Invoke-PlayerPython maintenance/clean.py --deps}
} finally {
    $env:PYTHONUTF8=$oldPython
    $env:CMAKE_EXE=$oldCmake
    Pop-Location
}
