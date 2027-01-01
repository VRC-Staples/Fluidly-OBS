# Pinned upstream inputs, not part of the shipping installer.
$ErrorActionPreference = 'Stop'
function Get-Archive($Uri, $Path, $Sha) {
    if (!(Test-Path -LiteralPath $Path)) {
        & curl.exe --fail --location --silent --show-error $Uri -o "$Path.part"
        if ($LASTEXITCODE) { throw "Download failed: $Uri" }
        Move-Item -LiteralPath "$Path.part" -Destination $Path
    }
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Sha) {
        throw "Unexpected SHA256 for $Path. Remove that archive before retrying."
    }
}
$rev = '671fb57daf4972fcd506689a48a474dd4eda9e66' # OBS 32.0.0
$sdk = "obs-studio-$rev"
Get-Archive "https://codeload.github.com/obsproject/obs-studio/zip/$rev" 'headers.zip' 'bcb9868bbc4f2e773f44f87ea253bc336a107f1a5edf96308bdf74b01981401b'
& tar.exe -xf headers.zip "$sdk/libobs" "$sdk/deps/w32-pthreads"
if ($LASTEXITCODE) { throw 'Failed to extract the OBS headers' }
@'
#pragma once
#define OBS_RELEASE_CANDIDATE 0
#define OBS_BETA 0
'@ | Set-Content obsconfig.h -Encoding ascii
Get-Archive 'https://github.com/obsproject/obs-studio/releases/download/32.2.2/OBS-Studio-32.2.2-Windows-x64.zip' 'obs.zip' '4d6e40e3ab155f56b30de517380566a206d74b63cdf5ad49aa596924768f97e1'
function Expand-PortableObs([int]$Major) {
    $archive = 'obs.zip'
    $release = '32.2.2'
    if ($Major -eq 33) {
        $archive = 'obs33.zip'
        $release = '33.1.0'
        Get-Archive "https://github.com/obsproject/obs-studio/releases/download/$release/OBS-Studio-$release-Windows-x64.zip" $archive '1b2d33a68e3177683ea16e317952d6174628b396e4470c2ecbec28ba7bd87824'
    }
    $root = Join-Path $PWD "Portable OBS $release"
    if (!(Test-Path -LiteralPath "$root/portable_mode.txt")) {
        New-Item -ItemType Directory -Path $root | Out-Null
        & tar.exe -xf $archive -C $root
        if ($LASTEXITCODE) { throw "Failed to extract OBS Studio $release" }
        New-Item -ItemType File "$root/portable_mode.txt" | Out-Null
    }
    return $root
}
# Use the exports from the pinned official binary, never a developer's installation.
& tar.exe -xf obs.zip bin/64bit/obs.dll
if ($LASTEXITCODE) { throw 'Failed to extract libobs' }
$symbols = & dumpbin.exe /nologo /exports bin/64bit/obs.dll | ForEach-Object {
    if ($_ -match '^\s*\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\w+)\s*$') { $Matches[1] }
}
if ($LASTEXITCODE -or $symbols -notcontains 'obs_source_create_private') { throw 'Invalid OBS export table' }
@('LIBRARY obs.dll','EXPORTS') + $symbols | Set-Content obs.def -Encoding ascii
& lib.exe /nologo /machine:x64 /def:obs.def /out:obs.lib
if ($LASTEXITCODE) { throw 'Failed to create OBS import library' }
