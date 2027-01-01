#Requires -Version 5.1
param([switch]$Test, [switch]$Live, [switch]$ModuleOnly, [switch]$Release, [string]$VerifyDir,
      [ValidateSet('auto','spotify','spotifast')][string]$Player = 'auto')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if ($Player -ne 'auto' -and !$Live) { throw 'Use -Live with -Player to test a specific player.' }
$originalPath = $env:Path
$root = Split-Path -Parent $PSScriptRoot
function Assert-ReleaseTree {
    $head = & git rev-parse --verify HEAD
    if ($LASTEXITCODE) { throw 'Release builds need a Git checkout.' }
    $dirty = & git status --porcelain=v1 --untracked-files=all
    if ($LASTEXITCODE -or $dirty) { throw 'Commit all source changes before building a release.' }
    return $head
}
Push-Location $root
try {
    if ($VerifyDir) {
        if ($Release -or $ModuleOnly) { throw 'Candidate verification requires the Windows 11 installer tests.' }
        $Test = $true
        $VerifyDir = (Resolve-Path -LiteralPath $VerifyDir).Path
    }
    if ($Release) {
        $revision = Assert-ReleaseTree
        if (!$Test -and !$Live) { $ModuleOnly = $true }
    }
    $version = (Get-Content VERSION -Raw).Trim()
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'VERSION must be major.minor.patch' }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install Visual Studio 2022 C++ Build Tools and a Windows 11 SDK.' }
    $node = (Get-Command node.exe).Source
    # Avoid cmd.exe's 8191-character limit in the Visual Studio environment scripts.
    $env:Path = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem;$env:SystemRoot\System32\WindowsPowerShell\v1.0"
    $devShell = Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
    Import-Module $devShell
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
    if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') { throw 'Could not initialize the x64 compiler' }
    $dist = if ($VerifyDir) { $VerifyDir } else { Join-Path $root "dist/$version" }
    New-Item -ItemType Directory -Force build | Out-Null
    & $node "$PSScriptRoot/BuildShader.mjs"
    if ($LASTEXITCODE) { throw 'Shader generation failed' }
    if ($Test -or $Live -or $ModuleOnly) {
        & $node tests/Background.mjs
        if ($LASTEXITCODE) { throw 'Background tests failed' }
    }
    Push-Location build
    try {
        . "$PSScriptRoot/PrepareObs.ps1"
        $compile = @('/nologo','/O2','/std:c++20','/EHsc','/MD','/utf-8','/permissive-','/Zc:__cplusplus','/I.',"/I$sdk/libobs","/I$sdk/deps/w32-pthreads")
        $installer = "Fluidly-OBS-$version-windows-x64.exe"
        $setup = Join-Path $dist $installer
        $mediaSources = @('../src/WindowsMedia.cpp','../src/Endpoint.cpp','../src/ObsInput.cpp','../src/TrackFile.cpp')
        $libs = @('obs.lib','windowsapp.lib','mmdevapi.lib','ole32.lib','uuid.lib','propsys.lib')
        if ($VerifyDir) {
            # Only the test harness is local. The module and installer come from CI.
            $media = $mediaSources
        } else {
            New-Item -ItemType Directory -Force $dist | Out-Null
            & cl.exe @compile /MP /LD ../src/Plugin.cpp ../src/Controls.cpp ../src/InputControls.cpp @mediaSources @libs /link /OUT:fluidly-obs.dll /IMPLIB:fluidly-obs.lib /Brepro
            if ($LASTEXITCODE) { throw 'Plugin compilation failed' }
            $media = $mediaSources | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension($_) + '.obj' }
            $assets = @($installer) + @( & "$PSScriptRoot/Package.ps1" -Dist $dist -Version $version -Setup $setup )
        }
        if ($Test -or $Live -or $ModuleOnly) {
            & cl.exe @compile /MP /I../src ../tests/Contract.cpp @media @libs /Fe:Contract.exe
            if ($LASTEXITCODE) { throw 'Contract test compilation failed' }
            foreach ($major in 32,33) {
                $portable = Expand-PortableObs $major
                Write-Host "Testing OBS $major"
                # CI runs on Windows Server. Only Windows 11 runs the installer.
                if (!$ModuleOnly) { & ../tests/Install.ps1 -Setup $setup -ObsRoot $portable }
                & ../tests/Packages.ps1 -Setup $setup -ObsRoot $portable -Version $version -Live:$Live -Player $Player
            }
        }
    } finally { Pop-Location }
    if ($VerifyDir) { return }
    $env:Path = $originalPath
    if ($Release) {
        $source = "Fluidly-OBS-$version-source.zip"
        if ((Assert-ReleaseTree) -ne $revision) { throw 'The checkout changed during the build.' }
        & git archive --format=zip --prefix="Fluidly-OBS-$version/" -o "$dist/$source" $revision
        if ($LASTEXITCODE) { throw 'Cannot package the committed release source' }
        $assets += $source
    }
    $assets | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath "$dist/$_" -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $_"
    } | Set-Content -LiteralPath "$dist/SHA256SUMS.txt" -Encoding ascii
    Write-Host "Built $($assets.Count) downloads and SHA256SUMS.txt in $dist"
} finally { $env:Path = $originalPath; Pop-Location }
