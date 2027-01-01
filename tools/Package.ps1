param([string]$Dist, [string]$Version)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

# Store only the runtime files. Each ZIP opens at the user's extraction destination.
function New-PluginArchive($Name, $Binary, $Data) {
    $file = "Fluidly-OBS-$Version-$Name.zip"
    $path = Join-Path $Dist $file
    $zip = [IO.Compression.ZipFile]::Open("$path.tmp", 'Create')
    try {
        foreach ($source in 'fluidly-obs.dll','Fluidly-OBS.html','../LICENSE','../NOTICE.md') {
            $dest = if ($source -eq 'fluidly-obs.dll') { $Binary } else { $Data }
            $entry = "$dest/$(Split-Path $source -Leaf)"
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Resolve-Path $source).Path, $entry) | Out-Null
        }
    } finally { $zip.Dispose() }
    Move-Item -LiteralPath "$path.tmp" -Destination $path -Force
    $file
}

New-PluginArchive 'OBS33' 'fluidly-obs' 'fluidly-obs/data'
New-PluginArchive 'OBS32' 'fluidly-obs/bin/64bit' 'fluidly-obs/data'
New-PluginArchive 'OBS32-portable' 'obs-plugins/64bit' 'data/obs-plugins/fluidly-obs'
$scene = 'Fluidly-Starter-Scene.json'
Copy-Item -LiteralPath "$PSScriptRoot/../scenes/$scene" -Destination $Dist -Force
$scene
