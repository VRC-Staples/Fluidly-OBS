# Stage the exact CI downloads for release. Never create a tag or publish a release.
#Requires -Version 5.1
param([Parameter(Mandatory)][long]$RunId, [switch]$Live)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repo = 'VRC-Staples/Fluidly-OBS'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $version = (Get-Content VERSION -Raw).Trim()
    $head = git rev-parse --verify HEAD
    if ($LASTEXITCODE -or !$head) { throw 'Open the release checkout.' }
    $dirty = git status --porcelain=v1 --untracked-files=all
    if ($LASTEXITCODE -or $dirty) { throw 'Use a clean checkout.' }
    $run = gh api "repos/$repo/actions/runs/$RunId" | ConvertFrom-Json
    if ($LASTEXITCODE -or $run.head_repository.full_name -ne $repo -or $run.head_sha -ne $head -or
        $run.path -ne '.github/workflows/windows.yml' -or $run.conclusion -ne 'success' -or
        $run.event -ne 'push' -or $run.head_branch -notin 'main',"v$version") {
        throw 'Select a successful Windows packages push for this commit on main or its version tag.'
    }
    New-Item -ItemType Directory -Force build,dist | Out-Null
    $target = Join-Path $PWD "dist/$version-ci-$RunId"
    if (Test-Path -LiteralPath $target) { throw "Candidate already exists: $target" }
    $stage = Join-Path $PWD ('build/candidate-' + [guid]::NewGuid().ToString('N'))
    try {
        gh run download $RunId --repo $repo --name Fluidly-OBS-windows-x64 --dir $stage
        if ($LASTEXITCODE) { throw 'Could not download the tested packages.' }
        $installer = "Fluidly-OBS-$version-windows-x64.exe"
        $source = "Fluidly-OBS-$version-source.zip"
        $files = @($installer, $source, 'Fluidly-Starter-Scene.json') + @('OBS32','OBS32-portable','OBS33' | ForEach-Object { "Fluidly-OBS-$version-$_.zip" })
        $actual = @(Get-ChildItem -LiteralPath $stage -Force | ForEach-Object Name)
        if (Compare-Object ($files + 'SHA256SUMS.txt') $actual -CaseSensitive) { throw 'Unexpected CI contents.' }
        $expected = foreach ($name in $files) {
            $hash = (Get-FileHash -LiteralPath "$stage/$name" -Algorithm SHA256).Hash.ToLowerInvariant()
            "$hash  $name"
        }
        if (Compare-Object $expected (Get-Content -LiteralPath "$stage/SHA256SUMS.txt") -CaseSensitive) {
            throw 'CI checksum mismatch.'
        }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead("$stage/$source")
        try {
            $paths = @(git ls-files)
            if ($LASTEXITCODE -or !$paths.Count) { throw 'Cannot list release sources.' }
            $prefix = "Fluidly-OBS-$version/"
            $members = @($zip.Entries | Where-Object Name | ForEach-Object FullName)
            if (Compare-Object @($paths | ForEach-Object { "$prefix$_" }) $members -CaseSensitive) { throw 'Source file list differs.' }
            foreach ($path in $paths) {
                $stream = $zip.GetEntry("$prefix$path").Open()
                try { $hash = (Get-FileHash -InputStream $stream).Hash } finally { $stream.Dispose() }
                if ($hash -ne (Get-FileHash -LiteralPath $path).Hash) { throw "Source mismatch: $path" }
            }
        } finally { $zip.Dispose() }
        & "$PSScriptRoot/Build.ps1" -VerifyDir $stage -Live:$Live
        [IO.Directory]::Move($stage, $target)
        Write-Host "Verified $head from CI run $RunId. Candidate: $target"
    } finally {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
    }
} finally { Pop-Location }
