# Run as a standard user on Windows 11 x64 with OBS closed. Never installs outside the temp tree.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Setup,
    [Parameter(Mandatory = $true)] [string] $ObsRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$setupExe = (Get-Item -LiteralPath $Setup).FullName
$source = (Get-Item -LiteralPath $ObsRoot).FullName
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
try {
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this portable-only acceptance test without administrator privileges.'
    }
} finally {
    $identity.Dispose()
}

$temp = Join-Path "$PSScriptRoot\..\build" ('Fluidly installer test ' + [guid]::NewGuid().ToString('N'))
$root = Join-Path $temp 'OBS portable'
$binary = 'obs-plugins\64bit\fluidly-obs.dll'
$dataDir = 'data\obs-plugins\fluidly-obs'
$marker = 'portable_mode.txt'
$obsFiles = @('bin\64bit\obs64.exe', 'obs-plugins\64bit\obs-browser.dll', 'obs-plugins\64bit\obs-text.dll')
$installed = @($binary, "$dataDir\Fluidly-OBS.html", "$dataDir\LICENSE", "$dataDir\NOTICE.md")
$unrelated = @('config\obs-studio\global.ini', 'config\obs-studio\basic\scenes\Keep.json',
    'obs-plugins\64bit\other-plugin.dll', 'data\obs-plugins\other-plugin\keep.txt')

function Invoke-Setup {
    param([string] $Root, [int] $Expected, [string] $Case, [switch] $Remove)
    $arguments = '--silent --portable "' + $Root + '"'
    if ($Remove) { $arguments += ' --uninstall' }
    $child = Start-Process -FilePath $setupExe -ArgumentList $arguments -WorkingDirectory $temp -PassThru
    try {
        if (-not $child.WaitForExit(30000)) {
            $child.Kill()
            $child.WaitForExit()
            throw "$Case timed out."
        }
        if ($child.ExitCode -ne $Expected) {
            throw "$Case returned $($child.ExitCode); expected $Expected."
        }
    } finally {
        $child.Dispose()
    }
}

function Assert-Absent([string[]] $RelativePaths) {
    foreach ($rel in $RelativePaths) {
        if (Test-Path -LiteralPath (Join-Path $root $rel)) { throw "Unexpected file: $rel" }
    }
}

function Get-Hashes([string[]] $RelativePaths) {
    $result = @{}
    foreach ($rel in $RelativePaths) {
        $path = Join-Path $root $rel
        $result[$rel] = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
    }
    return $result
}

function Assert-Unchanged([hashtable] $Expected) {
    foreach ($rel in $Expected.Keys) {
        $actual = (Get-FileHash -LiteralPath (Join-Path $root $rel) -Algorithm SHA256).Hash
        if ($actual -ne $Expected[$rel]) { throw "Unexpected content change: $rel" }
    }
}

function Assert-NoTransactionFiles {
    foreach ($dir in @('obs-plugins\64bit', $dataDir)) {
        $entries = @(Get-ChildItem -LiteralPath (Join-Path $root $dir) -Force | Where-Object Name -Match '^\.fluidly-obs-.+\.(tmp|bak)$')
        if ($entries.Count -ne 0) { throw "Unexpected transaction files in $dir" }
    }
}

[IO.Directory]::CreateDirectory($temp) | Out-Null
try {
    foreach ($rel in $obsFiles) {
        $destination = Join-Path $root $rel
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination)) | Out-Null
        [IO.File]::Copy((Join-Path $source $rel), $destination)
    }

    Invoke-Setup -Root (Join-Path $temp 'not OBS') -Expected 3 -Case 'Missing root'
    Invoke-Setup -Root $root -Expected 3 -Case 'Missing portable marker'
    Assert-Absent $installed
    [IO.File]::WriteAllText((Join-Path $root $marker), '')
    $textPlugin = Join-Path $root 'obs-plugins\64bit\obs-text.dll'
    $movedModule = Join-Path $temp 'obs-text.dll'
    [IO.File]::Move($textPlugin, $movedModule)
    try {
        Invoke-Setup -Root $root -Expected 3 -Case 'Missing OBS Text module'
        Assert-Absent $installed
    } finally {
        [IO.File]::Move($movedModule, $textPlugin)
    }

    foreach ($rel in $unrelated) {
        $path = Join-Path $root $rel
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path)) | Out-Null
        [IO.File]::WriteAllText($path, "keep: $rel")
    }
    $baseline = Get-Hashes ($obsFiles + $unrelated + $marker)
    $dllPath = Join-Path $root $binary

    [IO.File]::WriteAllText($dllPath, 'unrelated file at the plugin binary path')
    $foreign = Get-Hashes @($binary)
    Invoke-Setup -Root $root -Expected 5 -Case 'Foreign binary on install'
    Invoke-Setup -Root $root -Expected 5 -Case 'Foreign binary on removal' -Remove
    Assert-Unchanged $foreign
    Assert-Absent ($installed | Select-Object -Skip 1)
    [IO.File]::Delete($dllPath)

    Invoke-Setup -Root $root -Expected 0 -Case 'Install'
    $payload = Get-Hashes $installed
    Assert-Unchanged $baseline
    Assert-NoTransactionFiles
    $userFile = "$dataDir\user-file.txt"
    [IO.File]::WriteAllText((Join-Path $root $userFile), 'unmanaged file in the installed plugin directory')
    $baseline += Get-Hashes @($userFile)

    $lock = [IO.File]::Open($dllPath, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
    try {
        Invoke-Setup -Root $root -Expected 4 -Case 'Locked reinstallation'
        Invoke-Setup -Root $root -Expected 4 -Case 'Locked removal' -Remove
    } finally {
        $lock.Dispose()
    }
    Assert-Unchanged $payload
    Assert-Unchanged $baseline
    Assert-NoTransactionFiles

    Invoke-Setup -Root $root -Expected 0 -Case 'Reinstall'
    Assert-Unchanged $payload
    Assert-Unchanged $baseline
    Assert-NoTransactionFiles

    $license = Join-Path $root "$dataDir\LICENSE"
    $originalLicense = [IO.File]::ReadAllBytes($license)
    try {
        [IO.File]::AppendAllText($license, 'local edit')
        $modified = Get-Hashes $installed
        Invoke-Setup -Root $root -Expected 5 -Case 'Modified installation on reinstall'
        Invoke-Setup -Root $root -Expected 5 -Case 'Modified installation on removal' -Remove
        Assert-Unchanged $modified
    } finally {
        [IO.File]::WriteAllBytes($license, $originalLicense)
    }

    Invoke-Setup -Root $root -Expected 0 -Case 'Remove' -Remove
    Assert-Absent ($installed + "$dataDir\.fluidly-obs-install")
    Assert-Unchanged $baseline
    Assert-NoTransactionFiles
    Invoke-Setup -Root $root -Expected 0 -Case 'Remove absent installation' -Remove
    Assert-Unchanged $baseline

    # Both the junction and its target are contained in this test's temp directory.
    $target = Join-Path $temp 'junction target'
    [IO.Directory]::CreateDirectory($target) | Out-Null
    $link = Join-Path $root $dataDir
    [IO.Directory]::Move($link, (Join-Path $temp 'original plugin data'))
    New-Item -ItemType Junction -Path $link -Target $target | Out-Null
    try {
        Invoke-Setup -Root $root -Expected 5 -Case 'Junction in destination'
        if (@(Get-ChildItem -LiteralPath $target -Force).Count -ne 0) { throw 'Wrote through destination junction.' }
        Assert-Absent @($binary)
    } finally {
        [IO.Directory]::Delete($link)
        [IO.Directory]::Move((Join-Path $temp 'original plugin data'), $link)
    }
    Assert-Unchanged $baseline
    Write-Output 'Portable installer acceptance checks passed.'
} finally {
    Remove-Item -LiteralPath $temp -Force -Recurse
}
