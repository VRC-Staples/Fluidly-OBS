# Fluidly for OBS

Add an audio-reactive WebGL background and a separate song title and artist overlay to an OBS scene. Use either source alone or put the text over the fluid. Both run locally. No Spotify login, browser URL, Lua setup or companion server is needed.

**Windows 11 x64 · OBS Studio 32.x x64 · Browser Source and Text (GDI+) enabled**

## Install

1. Close OBS. Download the `Fluidly-OBS-<version>-windows-x64.exe` installer from [Releases](../../releases). The source ZIP is for developers.
2. Run the installer. A standard installation uses the [OBS plugins folder](https://obsproject.com/kb/plugins-guide) under ProgramData, not your scene collection. Windows may request administrator permission to write there.
3. Open OBS and select your scene. In **Sources → +**, add **Fluidly Visualizer** first, then **Fluidly Now Playing** above it. For other canvas sizes use **Transform → Fit to Screen**. Both sources are 1920 × 1080.

The installer is unsigned. Verify the SHA-256 against the accompanying `.sha256` file using `Get-FileHash` in PowerShell. If Windows or your organization blocks the installer, don't disable protection. Review the source or use a trusted build.

## Tune the scene

Double-click either source to open its **Properties**. Changes are saved by OBS with that source. Use **Add Existing** to share settings across scenes, or **Create New** for a separate look.

- **Fluidly Visualizer** — Choose a complete look or mix a palette, physics and lighting. A complete look resets the three layers. For a strong beat try **Energetic** and **Bursts**. For sustained motion try **Balanced** and **Flow**. Turn on the bass/mid/treble meters to check the input, then turn them off: they appear on the output. Input gain changes the animation, not playback volume. Random bursts when quiet are optional. Local images are loaded on this PC; bring the image along when moving a collection.
- **Fluidly Now Playing** — Select the title and artist fonts, styles and sizes independently. **Overlay size** scales both from 25% to 200%. Long lines shrink to fit. Text clears when playback stops unless **Preview layout when Spotify is idle** is checked.

## Playback and privacy

Play locally using Spotify for Windows or Spotifast. The plugin checks Windows media sessions and analyzes only the matching player's process tree when the visualizer is showing. It does not capture the desktop mix. The overlay alone needs only metadata. Private child sources keep track names out of the saved scene configuration. OBS recordings, screenshots and streams can still show visible titles and artists.

Neither source outputs music. OBS Desktop Audio and other capture sources are independent: check your mixer before sharing. No Spotify Web API or SDK is used. The plugin does not grant music, synchronization or broadcast rights. [Spotify's terms](https://www.spotify.com/legal/end-user-agreement/) limit access to personal, non-commercial use; its [developer policy](https://developer.spotify.com/policy) separately restricts synchronization for platform integrations. Do not assume authorization for a stream, recording or public performance.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Sources missing | Restart OBS normally, not in Safe Mode. Check **Tools → Plugin Manager**, then **Help → Log Files → View Current Log** for `fluidly-obs`. Confirm x64 OBS 32.x with Browser Source and Text (GDI+). |
| Black or slow fluid | Confirm OBS Browser hardware acceleration is available, update graphics drivers and try a lower Performance profile. With no input, fluid can fade out. |
| No track | Verify the desktop player is playing on this PC and exposing a Windows media session. Browser playback and Spotify Connect playback on another device are not supported inputs. If two players are active, pause one. |
| Track but no motion | Check Audio reactive, gain and the three meters. Some playback is protected or routed through a different process. Silence is not replaced with desktop audio. Look for `[Fluidly]` in the OBS log. |
| Moving a scene | Install the plugin on the destination first. Re-select local images and install any fonts that are missing there. |

## Update or remove

Close OBS. Run a newer installer to update. Run the installer again and choose removal to uninstall. Setup does not edit scenes or profiles. If you keep source references, OBS may report a missing plugin until reinstalled. To retire the sources permanently, remove the corresponding scene items yourself first.

For a custom OBS folder or portable installation, use the executable from PowerShell, substituting the downloaded version and the OBS root (the directory containing `bin`, `data` and `obs-plugins`):

```powershell
.\Fluidly-OBS-0.1.0-windows-x64.exe --obs-root 'D:\Apps\obs-studio'
.\Fluidly-OBS-0.1.0-windows-x64.exe --portable 'D:\Portable OBS'
.\Fluidly-OBS-0.1.0-windows-x64.exe --portable 'D:\Portable OBS' --uninstall
```

Portable mode requires `portable_mode.txt` at the OBS root. `--obs-root` identifies a custom standard installation; it does not redirect the shared ProgramData plugin directory. Use `--silent` for unattended setup only where write access already exists.

## Build and test

On Windows 11 x64 install Visual Studio 2022 Build Tools with Desktop development with C++, a Windows 11 SDK, Node.js 22 and PowerShell. Setup uses the Windows .NET Framework 4.x compiler. Run from the repository root:

```powershell
.\Build.ps1          # produce installer and SHA-256 under dist
.\Build.ps1 -Test    # installer lifecycle and real libobs property checks
.\Build.ps1 -Live    # also require active local playback and changing spectrum frames
.\Build.ps1 -ModuleOnly  # CI: load the packaged plugin without running setup
```

Close OBS and use a non-elevated terminal for `-Test` or `-Live`. The first build fetches pinned, SHA-256-checked OBS 32.0.0 headers and OBS 32.2.2 x64 binaries. The isolated OBS test tree under `build` is disposable; do not use it for your own scenes. The installer does not include OBS. The build generates controls and a self-contained local page from the vendored Fluidly 0.8.0 file. The plugin resolves that page from its own data directory and uses private OBS Browser and Text sources, not scene names or fixed IDs.

For a release, update `VERSION`, run the checks and try both sources in a clean portable OBS copy. Check a track change, pause, resume, quit/relaunch, preset edits, fonts and reopening the collection. Tag the reviewed commit `v<version>`. The Windows workflow also supports manual dispatch. It builds installer, checksum and corresponding source ZIP as a repository artifact; it does not publish a release. Attach all three to the release for that same commit. Never distribute a build directory, local profiles or development credentials.

## License

GPL-2.0-or-later for the plugin and setup. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md) for Fluidly, the upstream MIT license and CC0 texture credits. Independent project; not affiliated with OBS or Spotify.
