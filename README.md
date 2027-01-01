# Fluidly for OBS

[Download for OBS 33](https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.3.0/Fluidly-OBS-0.3.0-OBS33.zip) · [Download for OBS 32](https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.3.0/Fluidly-OBS-0.3.0-OBS32.zip) · [All downloads](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.3.0)

Show a fluid background that reacts to music, with the current title and artist. Use either source or both.

Windows 11 x64 · OBS Studio 32 or 33 x64 · Browser Source and Text (GDI+) enabled

## Install

Use the version in the OBS title bar. For portable OBS, use the [portable instructions](#portable-obs) instead.

1. Close OBS.
2. Open the ZIP for your OBS version.
3. Copy the `fluidly-obs` folder into `%ProgramData%\obs-studio\plugins\`. Create `plugins` if needed.
4. Start OBS.

Windows may ask for permission to copy the folder. The plugin and installer are unsigned. If Windows blocks either file, do not disable protection.

## Start playing

Play music on this PC in Spotify for Windows or Spotifast. No extra login, script or audio routing is needed.

- New scene collection: Download the [starter scene](https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.3.0/Fluidly-Starter-Scene.json). In OBS, choose **Scene Collection → Import**. Add the JSON file and select **Import**. Switch to **Scene Collection → Fluidly Starter**.
- Existing scene: In **Sources → +**, add **Fluidly Visualizer**. Add **Fluidly Now Playing** above it.

The starter uses a separate collection. Switch back to your previous collection at any time. For a different canvas size, select both sources and choose **Transform → Fit to Screen**.

## Adjust the look

Double-click a source to open its properties.

| Source | Controls |
| --- | --- |
| Fluidly Visualizer | Choose **Complete look** first. Then adjust the palette, physics or lighting. **Visualizer gain** changes motion, not volume. |
| Fluidly Now Playing | Choose a font and color for each line. **Overlay size** scales both. **Preview when paused** shows sample text. |

Meters are off by default. In **Fluidly Now Playing**, select **Show audio meters** to choose colors for Bass, Mid, Treble and Labels. This works without the visualizer. If both sources show meters, Now Playing takes priority.

## Other ways to install

Close OBS first. Use one installation method at a time.

### Portable OBS

| Version | Copy from the ZIP | Destination |
| --- | --- | --- |
| OBS 33 | `fluidly-obs` from the OBS 33 ZIP | `plugins` inside your portable OBS folder |
| OBS 32 | `data` and `obs-plugins` from the [portable ZIP](https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.3.0/Fluidly-OBS-0.3.0-OBS32-portable.zip) | Merge into the portable OBS folder beside `bin` |

### Optional installer

Run [Windows setup](https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.3.0/Fluidly-OBS-0.3.0-windows-x64.exe) and select **Install**. For a custom OBS location, use `--obs-root "D:\Apps\obs-studio"`. For portable OBS, use `--portable "D:\Portable OBS"` without administrator rights. The portable folder must contain `portable_mode.txt`.

## Update or remove

Close OBS. Before switching methods or OBS major versions, remove the old plugin with its original method. Keep your scenes and profiles.

| Method | Update | Remove |
| --- | --- | --- |
| ZIP | Replace the `fluidly-obs` folder with the new one. | Remove only the `fluidly-obs` folder. |
| OBS 32 portable ZIP | Copy the new files over the old ones. | Remove only `obs-plugins\64bit\fluidly-obs.dll` and `data\obs-plugins\fluidly-obs`. |
| Installer | Run the new installer and select **Update**. | Run setup again and select **Remove**. |

## Troubleshooting

| Problem | What to do |
| --- | --- |
| Missing sources | Restart OBS outside Safe Mode. Open **Tools → Plugin Manager**. Make sure `fluidly-obs` is enabled and the folder is not nested twice. |
| No title | Resume local playback. Pause other players. Browser playback and Spotify Connect on another device are not supported. |
| No motion | Enable **Audio reactive** in the visualizer. Use **Show audio meters** in Now Playing to test the signal. Protected audio can leave the meters empty. |
| Black or slow preview | Enable browser hardware acceleration in OBS. Try a lower performance profile. The fluid can fade during silence. |

## Privacy and audio

Fluidly reads Windows media details and analyzes the active player's audio locally. Visible titles appear in recordings and streams. Neither source sends music to the mixer. Review Desktop Audio before sharing.

Fluidly grants no music or broadcast rights. See [Spotify terms](https://www.spotify.com/legal/end-user-agreement/) and [developer policy](https://developer.spotify.com/policy). This project is independent of Spotify and OBS.

<details>
<summary>Checksums and developer builds</summary>

Compare `Get-FileHash .\filename.zip` in PowerShell with `SHA256SUMS.txt` from the same release. The source ZIP is for developers, not installation.

On Windows 11 x64, install Visual Studio 2022 C++ Build Tools, a Windows 11 SDK and Node.js 22. From the source folder, run `.\Build.ps1` in PowerShell. Packages go to `dist\<version>`. The build downloads pinned OBS headers and binaries.

Close OBS before local tests. Use a standard account. Test copies under `build` are disposable.

| Flag | Purpose |
| --- | --- |
| `-Test` | Test portable setup and ZIPs with OBS 32.2.2 and 33.1.0. |
| `-Live` | Also test track details and spectrum changes during local playback. |
| `-ModuleOnly` | Test the packages without running setup. |
| `-Release` | Include the source from the current Git commit. Use a clean release checkout. |

For a release, update `VERSION`, download links and the changelog. Test scene import, playback, pause, font changes and restart on both versions. A matching `v<version>` tag builds the release files in GitHub Actions without publishing them.

</details>

[Changelog](CHANGELOG.md) · [GPL-2.0-or-later](LICENSE) · [Third-party notices](NOTICE.md)
