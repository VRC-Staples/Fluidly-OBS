#Requires -Version 5.1
param([switch]$Test, [switch]$Live, [switch]$ModuleOnly)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$originalPath = $env:Path
Push-Location $PSScriptRoot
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
    New-Item -ItemType Directory -Force build,dist | Out-Null
    & $node tools/BuildShader.mjs
    if ($LASTEXITCODE) { throw 'Shader generation failed' }
    Push-Location build
    try {
        . ../tools/PrepareObs.ps1
        $compile = @('/nologo','/O2','/std:c++20','/EHsc','/MD','/utf-8','/permissive-','/Zc:__cplusplus','/I.',"/I$sdk/libobs","/I$sdk/deps/w32-pthreads")
        & cl.exe @compile /LD ../src/Plugin.cpp ../src/Controls.cpp ../src/Spotify.cpp obs.lib windowsapp.lib mmdevapi.lib /link /OUT:fluidly-obs.dll /IMPLIB:fluidly-obs.lib /Brepro
        if ($LASTEXITCODE) { throw 'Plugin compilation failed' }
        $installer = "Fluidly-OBS-$version-windows-x64.exe"
        "[assembly: System.Reflection.AssemblyVersion(`"$version.0`")]`n[assembly: System.Reflection.AssemblyTitle(`"Fluidly for OBS`" )]" | Set-Content AssemblyInfo.cs -Encoding ascii
        & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 "/out:..\dist\$installer" /resource:fluidly-obs.dll,fluidly-obs.dll /resource:Fluidly-OBS.html,Fluidly-OBS.html /resource:..\LICENSE,LICENSE /resource:..\NOTICE.md,NOTICE.md AssemblyInfo.cs ..\installer\Setup.cs
        if ($LASTEXITCODE) { throw 'Installer compilation failed' }
        # Reject absolute build paths in shipping files, including compiler diagnostics.
        foreach ($file in 'fluidly-obs.dll','Fluidly-OBS.html',"../dist/$installer") {
            $bytes = [IO.File]::ReadAllBytes((Resolve-Path $file).Path)
            foreach ($encoding in [Text.Encoding]::UTF8,[Text.Encoding]::Unicode) {
                $text = $encoding.GetString($bytes).Replace('\','/')
                foreach ($path in $PSScriptRoot,$env:USERPROFILE) {
                    if ($text.IndexOf($path.Replace('\','/'),[StringComparison]::OrdinalIgnoreCase) -ge 0) {
                        throw "Local path embedded in $file"
                    }
                }
            }
        }
        $hash = (Get-FileHash "../dist/$installer" -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $installer" | Set-Content "../dist/$installer.sha256" -Encoding ascii
        Write-Host "Built dist/$installer ($hash)"
        if ($Test -or $Live -or $ModuleOnly) {
            $setup = (Resolve-Path "../dist/$installer").Path
            if (!$ModuleOnly) { & ../tests/Install.ps1 -Setup $setup -ObsRoot $portable }
            & cl.exe @compile /I../src ../tests/Contract.cpp Spotify.obj obs.lib windowsapp.lib mmdevapi.lib /Fe:Contract.exe
            if ($LASTEXITCODE) { throw 'Contract test compilation failed' }
            function Invoke-PortableSetup([string]$action) {
                $proc = Start-Process -Wait -PassThru -FilePath $setup -ArgumentList "--portable `"$portable`" --silent $action"
                if ($proc.ExitCode) { throw "Portable setup $action failed: $($proc.ExitCode)" }
            }
            if ($ModuleOnly) {
                # Hosted CI is Windows Server, not the supported Windows 11 installer target.
                # Load the actual embedded DLL without invoking elevated setup or opening OBS.
                $testDll = Join-Path $portable 'obs-plugins/64bit/fluidly-obs.dll'
                $assembly = [Reflection.Assembly]::Load([IO.File]::ReadAllBytes($setup))
                $inputDll = $assembly.GetManifestResourceStream('fluidly-obs.dll')
                $outputDll = [IO.File]::Open($testDll,'CreateNew','Write')
                try { $inputDll.CopyTo($outputDll) } finally { $inputDll.Dispose(); $outputDll.Dispose() }
                if ((Get-FileHash $testDll).Hash -ne (Get-FileHash fluidly-obs.dll).Hash) { throw 'Installer payload mismatch' }
            } else {
                Invoke-PortableSetup ''
            }
            $bin = Join-Path $portable 'bin/64bit'
            $savedPath = $env:Path
            Push-Location $bin
            try {
                $env:Path = "$bin;$savedPath"
                $argsForTest = @()
                if ($Live) { $argsForTest += '--live' }
                & ../../../Contract.exe @argsForTest
                if ($LASTEXITCODE) { throw "OBS contract failed ($LASTEXITCODE)" }
            } finally {
                Pop-Location
                $env:Path = $savedPath
                if ($ModuleOnly) { Remove-Item -LiteralPath $testDll }
                else { Invoke-PortableSetup '--uninstall' }
            }
        }
    } finally { Pop-Location }
} finally { $env:Path = $originalPath; Pop-Location }
