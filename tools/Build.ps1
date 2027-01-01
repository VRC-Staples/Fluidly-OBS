#Requires -Version 5.1
param([switch]$Test, [switch]$Live, [switch]$ModuleOnly, [switch]$Release)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$originalPath = $env:Path
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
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
    $dist = Join-Path $root "dist/$version"
    New-Item -ItemType Directory -Force build,$dist | Out-Null
    & $node "$PSScriptRoot/BuildShader.mjs"
    if ($LASTEXITCODE) { throw 'Shader generation failed' }
    Push-Location build
    try {
        . "$PSScriptRoot/PrepareObs.ps1"
        $compile = @('/nologo','/O2','/std:c++20','/EHsc','/MD','/utf-8','/permissive-','/Zc:__cplusplus','/I.',"/I$sdk/libobs","/I$sdk/deps/w32-pthreads")
        & cl.exe @compile /LD ../src/Plugin.cpp ../src/Controls.cpp ../src/Spotify.cpp obs.lib windowsapp.lib mmdevapi.lib /link /OUT:fluidly-obs.dll /IMPLIB:fluidly-obs.lib /Brepro
        if ($LASTEXITCODE) { throw 'Plugin compilation failed' }
        $installer = "Fluidly-OBS-$version-windows-x64.exe"
        "[assembly: System.Reflection.AssemblyVersion(`"$version.0`")]`n[assembly: System.Reflection.AssemblyTitle(`"Fluidly for OBS`" )]" | Set-Content AssemblyInfo.cs -Encoding ascii
        $setup = Join-Path $dist $installer
        & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 "/out:$setup" /resource:fluidly-obs.dll,fluidly-obs.dll /resource:Fluidly-OBS.html,Fluidly-OBS.html /resource:..\LICENSE,LICENSE /resource:..\NOTICE.md,NOTICE.md AssemblyInfo.cs ..\installer\Setup.cs
        if ($LASTEXITCODE) { throw 'Installer compilation failed' }
        # Reject absolute build paths in shipping files, including compiler diagnostics.
        foreach ($file in 'fluidly-obs.dll','Fluidly-OBS.html',$setup) {
            $bytes = [IO.File]::ReadAllBytes((Resolve-Path $file).Path)
            foreach ($encoding in [Text.Encoding]::UTF8,[Text.Encoding]::Unicode) {
                $text = $encoding.GetString($bytes).Replace('\','/')
                foreach ($path in $root,$env:USERPROFILE) {
                    if ($text.IndexOf($path.Replace('\','/'),[StringComparison]::OrdinalIgnoreCase) -ge 0) {
                        throw "Local path embedded in $file"
                    }
                }
            }
        }
        $assets = @($installer) + @( & "$PSScriptRoot/Package.ps1" -Dist $dist -Version $version )
        if ($Test -or $Live -or $ModuleOnly) {
            & cl.exe @compile /I../src ../tests/Contract.cpp Spotify.obj obs.lib windowsapp.lib mmdevapi.lib /Fe:Contract.exe
            if ($LASTEXITCODE) { throw 'Contract test compilation failed' }
            foreach ($major in 32,33) {
                $portable = Expand-PortableObs $major
                Write-Host "Testing OBS $major"
                # CI runs on Windows Server. Only Windows 11 runs the installer.
                if (!$ModuleOnly) { & ../tests/Install.ps1 -Setup $setup -ObsRoot $portable }
                & ../tests/Packages.ps1 -Setup $setup -ObsRoot $portable -Version $version -Live:$Live
            }
        }
    } finally { Pop-Location }
    $env:Path = $originalPath
    if ($Release) {
        $source = "Fluidly-OBS-$version-source.zip"
        & git archive --format=zip --prefix="Fluidly-OBS-$version/" -o "$dist/$source" HEAD
        if ($LASTEXITCODE) { throw 'Cannot package the committed release source' }
        $assets += $source
    }
    $assets | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath "$dist/$_" -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $_"
    } | Set-Content -LiteralPath "$dist/SHA256SUMS.txt" -Encoding ascii
    Write-Host "Built $($assets.Count) downloads and SHA256SUMS.txt in $dist"
} finally { $env:Path = $originalPath; Pop-Location }
