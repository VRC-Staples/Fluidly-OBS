# Exercise each extracted ZIP against the matching libobs, without touching a user profile.
param([string]$Setup, [string]$ObsRoot, [string]$Version, [switch]$Live,
      [ValidateSet('auto','spotify','spotifast')][string]$Player = 'auto')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression.FileSystem
$dist = Split-Path $Setup
$major = (Get-Item -LiteralPath "$ObsRoot/bin/64bit/obs64.exe").VersionInfo.FileMajorPart
$assembly = [Reflection.Assembly]::Load([IO.File]::ReadAllBytes($Setup))
$contract = (Resolve-Path Contract.exe).Path
$scene = Get-Content -LiteralPath "$dist/Fluidly-Starter-Scene.json" -Raw | ConvertFrom-Json
$items = @($scene.sources | Where-Object id -eq 'scene').settings.items
if ($items.Count -ne 2) { throw 'Expected two starter layers' }
$types = 'fluidly_visualizer','fluidly_now_playing'
for ($i = 0; $i -lt 2; $i++) {
    $layer = @($scene.sources | Where-Object uuid -eq $items[$i].source_uuid)
    if ($layer.Count -ne 1 -or $layer[0].id -ne $types[$i] -or !$items[$i].visible) {
        throw "Missing, hidden or misplaced layer: $($types[$i])"
    }
    if ($layer[0].settings.PSObject.Properties['showMeter'] -and $layer[0].settings.showMeter) {
        throw "Starter meters must be off: $($types[$i])"
    }
}

function Test-Archive($Name, $Binary, $Data) {
    $root = Join-Path $PWD ('Extract ' + [guid]::NewGuid().ToString('N'))
    $archive = "$dist/Fluidly-OBS-$Version-$Name.zip"
    $savedPath = $env:Path
    try {
        [IO.Compression.ZipFile]::ExtractToDirectory($archive, $root)
        $files = @(Get-ChildItem -LiteralPath $root -File -Force -Recurse)
        if ($files.Count -ne 4) { throw "Unexpected content in $archive" }
        foreach ($rel in $Binary,"$Data/Fluidly-OBS.html","$Data/LICENSE","$Data/NOTICE.md") {
            $stream = $assembly.GetManifestResourceStream((Split-Path $rel -Leaf))
            try { $expected = (Get-FileHash -InputStream $stream).Hash } finally { $stream.Dispose() }
            if ((Get-FileHash -LiteralPath "$root/$rel").Hash -ne $expected) { throw "Setup and ZIP differ: $rel" }
        }
        $env:Path = "$ObsRoot\bin\64bit;$savedPath"
        $params = @("$root/$Binary".Replace('\','/'), "$root/$Data".Replace('\','/'))
        if ($Live -and $Name -ne 'OBS32-portable') { $params += '--live', $Player.ToLowerInvariant() }
        & $contract @params
        if ($LASTEXITCODE) { throw "$Name failed on OBS $major ($LASTEXITCODE)" }
        Write-Host "PASS: $Name archive, setup payload and starter layers"
    } finally {
        $env:Path = $savedPath
        if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Force -Recurse }
    }
}
if ($major -eq 32) {
    Test-Archive OBS32 'fluidly-obs/bin/64bit/fluidly-obs.dll' 'fluidly-obs/data'
    Test-Archive OBS32-portable 'obs-plugins/64bit/fluidly-obs.dll' 'data/obs-plugins/fluidly-obs'
} elseif ($major -eq 33) {
    Test-Archive OBS33 'fluidly-obs/fluidly-obs.dll' 'fluidly-obs/data'
} else { throw "Unexpected OBS version $major" }
