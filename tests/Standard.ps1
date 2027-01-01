#Requires -Version 7.4
# Exercise the real ProgramData layout in a disposable Windows 11 guest only.
param([Parameter(Mandatory)][string]$Setup, [string]$PreviousSetup)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$guest = {
    $ErrorActionPreference = 'Stop'
    if (![Security.Principal.WindowsIdentity]::GetCurrent().IsSystem) { exit 90 }
    $plugins = "$env:ProgramData\obs-studio\plugins"
    if (Test-Path $plugins) { exit 91 }
    $target = "$plugins\fluidly-obs"
    $other = "$plugins\unrelated.txt"
    $receipt = "$target\data\.fluidly-obs-install"
    $bin32 = "$target\bin\64bit\fluidly-obs.dll"
    $bin33 = "$target\fluidly-obs.dll"
    function Invoke-Setup($major, $action, $expected, $step, $exe = 'setup.exe') {
        $argsLine = "--silent --$action"
        if ($major) { $argsLine += " --obs-root C:\OBS$major" }
        $proc = Start-Process "C:\Fixture\$exe" -ArgumentList $argsLine -PassThru -Wait
        if ($proc.ExitCode -ne $expected) { exit ($step * 10 + $proc.ExitCode) }
    }
    foreach ($major in 32,33) { Copy-Item "C:\Fixture\OBS$major" "C:\OBS$major" -Recurse }
    if (Test-Path 'C:\Fixture\previous.exe') { Invoke-Setup 32 install 0 1 previous.exe }
    Invoke-Setup 32 install 0 2
    if (!(Test-Path $bin32) -or !(Test-Path $receipt)) { exit 92 }
    $version = [Reflection.AssemblyName]::GetAssemblyName('C:\Fixture\setup.exe').Version
    if ((Get-Content $receipt)[1] -ne $version.ToString()) { exit 97 }
    Set-Content $other 'keep'
    Set-Content "$target\data\custom.txt" 'keep'
    Invoke-Setup 32 install 0 3
    Invoke-Setup 33 install 5 4
    Invoke-Setup 33 uninstall 0 5
    if ((Test-Path $bin32) -or (Test-Path $receipt)) { exit 93 }
    Invoke-Setup 33 install 0 6
    if (!(Test-Path $bin33) -or !(Test-Path $receipt)) { exit 94 }
    Rename-Item C:\OBS33 OBS-removed
    Invoke-Setup 33 uninstall 0 7
    if ((Test-Path $bin33) -or (Test-Path $receipt)) { exit 95 }
    Invoke-Setup 32 install 0 8
    Rename-Item C:\OBS32 OBS32-removed
    Invoke-Setup 0 uninstall 0 10
    if ((Test-Path $bin32) -or (Test-Path $receipt)) { exit 98 }
    if ((Get-Content $other) -ne 'keep' -or (Get-Content "$target\data\custom.txt") -ne 'keep') { exit 96 }
    exit 0
}
$fixture = New-Item -Type Directory -Path (Join-Path $env:TEMP ('fluidly-' + [guid]::NewGuid()))
$id = [guid]::NewGuid().ToString()
$started = $false
try {
    Copy-Item -LiteralPath $Setup -Destination "$fixture\setup.exe"
    if ($PreviousSetup) { Copy-Item -LiteralPath $PreviousSetup -Destination "$fixture\previous.exe" }
    foreach ($version in '32.2.2','33.1.0') {
        $major = $version.Split('.')[0]
        $files = @('bin\64bit\obs64.exe')
        foreach ($module in 'obs-browser','obs-text') {
            $files += if ($major -eq '32') { "obs-plugins\64bit\$module.dll" } else { "core\$module\$module.dll" }
        }
        foreach ($file in $files) {
            $dest = "$fixture\OBS$major\$file"
            New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
            Copy-Item -LiteralPath "$PSScriptRoot\..\build\Portable OBS $version\$file" -Destination $dest
        }
    }
    wsb.exe start --id $id --config '<Configuration><Networking>Disable</Networking><ClipboardRedirection>Disable</ClipboardRedirection></Configuration>'
    if ($LASTEXITCODE) { throw 'Windows Sandbox could not start.' }
    $started = $true
    wsb.exe share --id $id --host-path $fixture.FullName --sandbox-path C:\Fixture
    if ($LASTEXITCODE) { throw 'Could not share the read-only test input.' }
    # Pass the command block intact through both command-line parsers.
    $command = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($guest.ToString()))
    $result = wsb.exe exec --id $id --run-as System --raw --command "powershell.exe -NoProfile -NonInteractive -EncodedCommand $command" | ConvertFrom-Json
    # wsb itself returns success even when the guest process failed.
    if ($LASTEXITCODE -or $result.ExitCode -ne 0) { throw "Standard setup failed in Windows Sandbox: $($result.ExitCode)" }
    Write-Host 'PASS: elevated ProgramData install, update, migration, removal without OBS and unrelated file retention'
} finally {
    if ($started) { wsb.exe stop --id $id }
    [IO.Directory]::Delete($fixture.FullName, $true)
}
