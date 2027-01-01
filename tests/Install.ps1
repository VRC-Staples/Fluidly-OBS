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
$obsExe = 'bin\64bit\obs64.exe'
$major = [Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $source $obsExe)).FileMajorPart
$legacyBinary = 'obs-plugins\64bit\fluidly-obs.dll'
$legacyData = 'data\obs-plugins\fluidly-obs'
$modernBinary = 'plugins\fluidly-obs\fluidly-obs.dll'
$modernData = 'plugins\fluidly-obs\data'
$unrelated = @('config\obs-studio\global.ini', 'config\obs-studio\basic\scenes\Keep.json')
switch ($major) {
    32 {
        $binary, $dataDir = $legacyBinary, $legacyData
        $alternateBinary, $alternateData = $modernBinary, $modernData
        $browserModule, $textModule = 'obs-plugins\64bit\obs-browser.dll', 'obs-plugins\64bit\obs-text.dll'
        $unrelated += @('obs-plugins\64bit\other-plugin.dll', 'data\obs-plugins\other-plugin\keep.txt')
    }
    33 {
        $binary, $dataDir = $modernBinary, $modernData
        $alternateBinary, $alternateData = $legacyBinary, $legacyData
        $browserModule, $textModule = 'core\obs-browser\obs-browser.dll', 'core\obs-text\obs-text.dll'
        $unrelated += @('plugins\other-plugin\other-plugin.dll', 'plugins\other-plugin\data\keep.txt')
    }
    default { throw "Expected OBS Studio 32 or 33, got $major." }
}
$marker = 'portable_mode.txt'
$obsFiles = @($obsExe, $browserModule, $textModule)
$dataFiles = @('Fluidly-OBS.html', 'LICENSE', 'NOTICE.md', '.fluidly-obs-install')
$installed = @($binary) + ($dataFiles | ForEach-Object { "$dataDir\$_" })
$inactive = @($alternateBinary) + ($dataFiles | ForEach-Object { "$alternateData\$_" })
$fixture = Join-Path $temp 'Packaged payload'
$pending = "$dataDir\.fluidly-obs-transaction"
$committed = "$dataDir\.fluidly-obs-committed"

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
    foreach ($dir in @([IO.Path]::GetDirectoryName($binary), $dataDir, [IO.Path]::GetDirectoryName($alternateBinary), $alternateData)) {
        $path = Join-Path $root $dir
        if (-not (Test-Path -LiteralPath $path)) { continue }
        $entries = @(Get-ChildItem -LiteralPath $path -Force |
            Where-Object Name -Match '^\.fluidly-obs-(transaction$|committed$|.+\.(tmp|bak)$)')
        if ($entries.Count -ne 0) { throw "Unexpected transaction files in $dir" }
    }
}

function Invoke-RecoveryCase([string] $Name, [scriptblock] $Run) {
    $root = Join-Path $temp $Name
    foreach ($rel in $obsFiles + $unrelated + $installed) {
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName((Join-Path $root $rel))) | Out-Null
    }
    foreach ($rel in $obsFiles) { [IO.File]::Copy((Join-Path $source $rel), (Join-Path $root $rel)) }
    foreach ($rel in $unrelated) { [IO.File]::WriteAllText((Join-Path $root $rel), "keep: $rel") }
    [IO.File]::WriteAllText((Join-Path $root $marker), '')
    $baseline = Get-Hashes ($obsFiles + $unrelated + $marker)
    & $Run
    Assert-NoTransactionFiles
    Assert-Unchanged $baseline
}

function Get-FixtureHashLine([switch] $Live) {
    $hashes = for ($i = 0; $i -lt $installed.Count; $i++) {
        $path = if ($Live) { Join-Path $root $installed[$i] } else { Join-Path $fixture "$i" }
        (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $hashes -join ' '
}

function Copy-Fixture([string] $Version, [switch] $DifferentLicense) {
    for ($i = 0; $i -lt $installed.Count; $i++) {
        [IO.File]::Copy((Join-Path $fixture "$i"), (Join-Path $root $installed[$i]))
    }
    $receiptPath = Join-Path $root $installed[-1]
    $lines = [IO.File]::ReadAllLines($receiptPath)
    if ($Version) { $lines[1] = $Version }
    if ($DifferentLicense) {
        $licensePath = Join-Path $root "$dataDir\LICENSE"
        [IO.File]::WriteAllText($licensePath, 'License bytes from the installed version.')
        $lines[4] = (Get-FileHash -LiteralPath $licensePath -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    [IO.File]::WriteAllText($receiptPath, ($lines -join "`n") + "`n", [Text.Encoding]::ASCII)
}

function Get-WorkFile([int] $Index, [string] $Id, [string] $Extension) {
    Join-Path ([IO.Path]::GetDirectoryName($installed[$Index])) ".fluidly-obs-$Id-$Index.$Extension"
}

function Write-Transaction([string] $Id, [string] $Before, [string] $After, [string] $Record = $pending) {
    # Build a durable checkpoint using only real payload/receipt bytes, without adding hooks to Setup.
    $body = "Fluidly-OBS transaction 1`n$Id`n$major`n$Before`n$After`n"
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $checksum = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::ASCII.GetBytes($body))).Replace('-', '').ToLowerInvariant()
    } finally {
        $sha.Dispose()
    }
    [IO.File]::WriteAllText((Join-Path $root $Record), "$body$checksum`n", [Text.Encoding]::ASCII)
}

function Copy-Stages([string] $Id) {
    for ($i = 0; $i -lt $installed.Count; $i++) {
        [IO.File]::Copy((Join-Path $fixture "$i"), (Join-Path $root (Get-WorkFile $i $Id 'tmp')))
    }
}

function Move-ToBackup([string] $Id, [int[]] $Indices) {
    foreach ($i in $Indices) {
        [IO.File]::Move((Join-Path $root $installed[$i]), (Join-Path $root (Get-WorkFile $i $Id 'bak')))
    }
}

function Publish-Stages([string] $Id, [int[]] $Indices) {
    foreach ($i in $Indices) {
        [IO.File]::Move((Join-Path $root (Get-WorkFile $i $Id 'tmp')), (Join-Path $root $installed[$i]))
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
    $textPlugin = Join-Path $root $textModule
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

    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dllPath)) | Out-Null
    [IO.File]::WriteAllText($dllPath, 'unrelated file at the plugin binary path')
    $foreign = Get-Hashes @($binary)
    Invoke-Setup -Root $root -Expected 5 -Case 'Foreign binary on install'
    Invoke-Setup -Root $root -Expected 5 -Case 'Foreign binary on removal' -Remove
    Assert-Unchanged $foreign
    Assert-Absent ($installed | Select-Object -Skip 1)
    [IO.File]::Delete($dllPath)

    $alternateDllPath = Join-Path $root $alternateBinary
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($alternateDllPath)) | Out-Null
    [IO.File]::WriteAllText($alternateDllPath, 'unmanaged binary in the other OBS layout')
    $foreign = Get-Hashes @($alternateBinary)
    Invoke-Setup -Root $root -Expected 5 -Case 'Foreign binary in the other OBS layout'
    Assert-Unchanged $foreign
    Assert-Absent $installed
    [IO.File]::Delete($alternateDllPath)

    Invoke-Setup -Root $root -Expected 0 -Case 'Install'
    Assert-Absent $inactive
    $payload = Get-Hashes $installed
    [IO.Directory]::CreateDirectory($fixture) | Out-Null
    for ($i = 0; $i -lt $installed.Count; $i++) {
        [IO.File]::Copy((Join-Path $root $installed[$i]), (Join-Path $fixture "$i"))
    }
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
    Assert-Absent $installed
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
    # Move only the managed payload and receipt to model an OBS major change in the same root.
    Invoke-Setup -Root $root -Expected 0 -Case 'Install before major change'
    for ($i = 0; $i -lt $installed.Count; $i++) {
        $destination = Join-Path $root $inactive[$i]
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination)) | Out-Null
        [IO.File]::Move((Join-Path $root $installed[$i]), $destination)
    }
    $oldDataFile = "$alternateData\user-file.txt"
    [IO.File]::WriteAllText((Join-Path $root $oldDataFile), 'unmanaged file in the previous layout')
    $baseline += Get-Hashes @($oldDataFile)
    $previous = Get-Hashes $inactive
    Invoke-Setup -Root $root -Expected 5 -Case 'Install with managed previous layout'
    Assert-Unchanged $previous
    Assert-Absent $installed
    Invoke-Setup -Root $root -Expected 0 -Case 'Remove managed previous layout' -Remove
    Assert-Absent ($installed + $inactive)
    Assert-Unchanged $baseline
    Invoke-Setup -Root $root -Expected 0 -Case 'Install after removing previous layout'
    Assert-Unchanged $payload
    Assert-Absent $inactive
    Invoke-Setup -Root $root -Expected 0 -Case 'Remove migrated installation' -Remove
    Assert-Absent ($installed + $inactive)
    Assert-Unchanged $baseline
    Assert-NoTransactionFiles
    Invoke-RecoveryCase 'Interrupted before journal publication' {
        $draft = Get-WorkFile 1 ([guid]::NewGuid().ToString('N')) 'tmp'
        [IO.File]::WriteAllText((Join-Path $root $draft), 'unverified bytes in an unpublished draft')
        $unverified = Get-Hashes @($draft)
        Invoke-Setup -Root $root -Expected 0 -Case 'Unpublished draft does not block installation'
        Assert-Unchanged $payload
        Assert-Unchanged $unverified
        [IO.File]::Delete((Join-Path $root $draft))
    }

    Invoke-RecoveryCase 'Interrupted first install' {
        $id = [guid]::NewGuid().ToString('N')
        Copy-Stages $id
        Write-Transaction $id '-' (Get-FixtureHashLine)
        Publish-Stages $id @(1, 2)
        $changed = Join-Path $root $installed[2]
        [IO.File]::AppendAllText($changed, 'changed since the interruption')
        $checkpoint = Get-Hashes @($pending, $installed[1], $installed[2], (Get-WorkFile 0 $id 'tmp'))
        Invoke-Setup -Root $root -Expected 5 -Case 'Recovery refuses changed published data'
        Assert-Unchanged $checkpoint
        [IO.File]::Copy((Join-Path $fixture '2'), $changed, $true)
        # With no old installation, rolling back and choosing Remove leaves nothing installed.
        Invoke-Setup -Root $root -Expected 0 -Case 'Roll back first install' -Remove
        Assert-Absent $installed
        Invoke-Setup -Root $root -Expected 0 -Case 'Install again after recovery'
        Assert-Unchanged $payload
    }

    Invoke-RecoveryCase 'Interrupted update' {
        Copy-Fixture -Version '0.0.1.0' -DifferentLicense
        $oldPayload = Get-Hashes $installed
        $before = Get-FixtureHashLine -Live
        $id = [guid]::NewGuid().ToString('N')
        Copy-Stages $id
        Write-Transaction $id $before (Get-FixtureHashLine)
        Move-ToBackup $id @(0, 1, 2, 3, 4)
        Publish-Stages $id @(1, 2, 3, 0, 4) # Even a published receipt is not a commit.
        $oldLicense = Join-Path $root (Get-WorkFile 2 $id 'bak')
        $oldBytes = [IO.File]::ReadAllBytes($oldLicense)
        [IO.File]::AppendAllText($oldLicense, 'changed backup')
        $checkpoint = Get-Hashes ($installed + @($pending, (Get-WorkFile 2 $id 'bak')))
        Invoke-Setup -Root $root -Expected 5 -Case 'Recovery refuses changed backup'
        Assert-Unchanged $checkpoint
        [IO.File]::WriteAllBytes($oldLicense, $oldBytes)

        # Block the requested install after recovery, so the restored revision is observable.
        $foreignPath = Join-Path $root $alternateBinary
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($foreignPath)) | Out-Null
        [IO.File]::WriteAllText($foreignPath, 'unmanaged other layout')
        $foreign = Get-Hashes @($alternateBinary)
        Invoke-Setup -Root $root -Expected 5 -Case 'Restore previous version, then refuse foreign alternate'
        Assert-Unchanged $oldPayload
        Assert-Unchanged $foreign
        Assert-NoTransactionFiles
        [IO.File]::Delete($foreignPath)
        Invoke-Setup -Root $root -Expected 0 -Case 'Update recovered version'
        Assert-Unchanged $payload
    }

    Invoke-RecoveryCase 'Interrupted removal' {
        Copy-Fixture
        $before = Get-FixtureHashLine -Live
        $id = [guid]::NewGuid().ToString('N')
        Write-Transaction $id $before '-'
        Move-ToBackup $id @(0, 1) # Crash between renames, before removal commits.
        $backup = Join-Path $root (Get-WorkFile 0 $id 'bak')
        $lock = [IO.File]::Open($backup, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
        try {
            Invoke-Setup -Root $root -Expected 4 -Case 'Recovery retries a locked backup without moving files' -Remove
            Assert-Absent @($binary, $installed[1])
            if (-not (Test-Path -LiteralPath (Join-Path $root $pending))) { throw 'Lost pending record on a locked backup.' }
        } finally {
            $lock.Dispose()
        }
        Invoke-Setup -Root $root -Expected 0 -Case 'Resume removal after releasing backup' -Remove
        Assert-Absent $installed
    }

    Invoke-RecoveryCase 'Interrupted committed removal' {
        Copy-Fixture
        $before = Get-FixtureHashLine -Live
        $id = [guid]::NewGuid().ToString('N')
        Move-ToBackup $id @(0, 1, 2, 3, 4)
        Write-Transaction $id $before '-' $committed
        [IO.File]::Delete((Join-Path $root (Get-WorkFile 4 $id 'bak'))) # Some cleanup had already run.
        foreach ($rel in $obsFiles) { [IO.File]::Delete((Join-Path $root $rel)); $baseline.Remove($rel) }
        Invoke-Setup -Root $root -Expected 0 -Case 'Finish committed removal without OBS' -Remove
        Assert-Absent ($installed + $obsFiles)
    }

    Invoke-RecoveryCase 'Interrupted committed update' {
        Copy-Fixture -Version '9999.0.0.0'
        $newer = Get-Hashes $installed
        $id = [guid]::NewGuid().ToString('N')
        Write-Transaction $id (Get-FixtureHashLine) (Get-FixtureHashLine -Live) $committed
        [IO.File]::Copy((Join-Path $fixture '4'), (Join-Path $root (Get-WorkFile 4 $id 'bak')))
        $receiptPath = Join-Path $root $installed[4]
        $receiptBytes = [IO.File]::ReadAllBytes($receiptPath)
        [IO.File]::AppendAllText($receiptPath, 'invalid receipt')
        $checkpoint = Get-Hashes ($installed + @($committed, (Get-WorkFile 4 $id 'bak')))
        Invoke-Setup -Root $root -Expected 5 -Case 'Do not clean committed backups while the live receipt is changed'
        Assert-Unchanged $checkpoint
        [IO.File]::WriteAllBytes($receiptPath, $receiptBytes)
        Invoke-Setup -Root $root -Expected 5 -Case 'Finish cleanup without downgrading the committed install'
        Assert-Unchanged $newer
        Assert-NoTransactionFiles
        Invoke-Setup -Root $root -Expected 5 -Case 'Reject ordinary downgrade'
        Assert-Unchanged $newer
        Invoke-Setup -Root $root -Expected 0 -Case 'Allow deliberate removal of a verified newer install' -Remove
        Assert-Absent $installed
    }

    Invoke-RecoveryCase 'Unverifiable journal' {
        Copy-Fixture
        [IO.File]::WriteAllText((Join-Path $root $pending), "Fluidly-OBS transaction 1`ntruncated")
        $unchanged = Get-Hashes ($installed + $pending)
        Invoke-Setup -Root $root -Expected 5 -Case 'Refuse truncated journal' -Remove
        Assert-Unchanged $unchanged
        [IO.File]::Delete((Join-Path $root $pending))
    }

    Invoke-RecoveryCase 'Missing OBS modules' {
        Copy-Fixture
        [IO.File]::Delete((Join-Path $root $textModule))
        $baseline.Remove($textModule)
        Invoke-Setup -Root $root -Expected 3 -Case 'Install still requires OBS Text'
        Assert-Unchanged $payload
        Invoke-Setup -Root $root -Expected 0 -Case 'Verified uninstall with missing OBS Text' -Remove
        Assert-Absent ($installed + $textModule)
    }

    Invoke-RecoveryCase 'Missing OBS executable and modules' {
        Copy-Fixture
        foreach ($rel in $obsFiles) { [IO.File]::Delete((Join-Path $root $rel)); $baseline.Remove($rel) }
        [IO.File]::Delete((Join-Path $root $marker))
        Invoke-Setup -Root $root -Expected 3 -Case 'Portable uninstall still requires its marker' -Remove
        Assert-Unchanged $payload
        [IO.File]::WriteAllText((Join-Path $root $marker), '')
        Invoke-Setup -Root $root -Expected 3 -Case 'Install still requires OBS executable'
        Assert-Unchanged $payload
        $receiptPath = Join-Path $root $installed[-1]
        [IO.File]::Delete($receiptPath)
        $unmanaged = Get-Hashes ($installed | Select-Object -SkipLast 1)
        Invoke-Setup -Root $root -Expected 5 -Case 'No receipt, no removal without OBS' -Remove
        Assert-Unchanged $unmanaged
        [IO.File]::Copy((Join-Path $fixture '4'), $receiptPath)
        Invoke-Setup -Root $root -Expected 0 -Case 'Verified removal without OBS executable or modules' -Remove
        Assert-Absent ($installed + $obsFiles)
    }

    Write-Output "OBS $major portable installer acceptance checks passed."
} finally {
    Remove-Item -LiteralPath $temp -Force -Recurse
}
