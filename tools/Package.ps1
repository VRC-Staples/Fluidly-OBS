param([string]$Dist, [string]$Version, [string]$Setup)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

"[assembly: System.Reflection.AssemblyVersion(`"$Version.0`")]`n[assembly: System.Reflection.AssemblyTitle(`"Fluidly for OBS`" )]" | Set-Content AssemblyInfo.cs -Encoding ascii
& "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 "/out:$Setup" /resource:fluidly-obs.dll,fluidly-obs.dll /resource:Fluidly-OBS.html,Fluidly-OBS.html /resource:..\LICENSE,LICENSE /resource:..\NOTICE.md,NOTICE.md AssemblyInfo.cs ..\installer\Setup.cs | Out-Host
if ($LASTEXITCODE) { throw 'Installer compilation failed' }

# Reject absolute build paths in shipping files, including compiler diagnostics.
$root = Split-Path -Parent $PSScriptRoot
foreach ($file in 'fluidly-obs.dll','Fluidly-OBS.html',$Setup) {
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
