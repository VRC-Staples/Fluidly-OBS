# Fluidly for OBS

Show the current track, add a background that reacts to Spotify or Spotifast, or use both.

[Download for OBS 33][obs33] · [Download for OBS 32][obs32] · [Starter scene][starter] · [All downloads][release]

Downloads: 0.4.0. The [0.4.1 changes](CHANGELOG.md) are not yet released.

![Original in OBS with a white track title and lavender artist name at the bottom left](docs/images/original.gif)

[Install](#install) · [Set up a scene](#set-up-a-scene) · [Recreate this look](#recreate-this-look) · [Troubleshooting](#troubleshooting)

## Install

Windows 11 x64 · OBS Studio 32 or 33 x64 · Browser Source and Text (GDI+) enabled

Choose one method. For portable OBS or the installer, skip to the matching instructions below.

### Standard OBS

1. Find your version in the OBS title bar. Download the [OBS 33 ZIP][obs33] or [OBS 32 ZIP][obs32].
2. Close OBS. Right-click the ZIP and select **Extract All**.
3. In a second File Explorer window, enter `%ProgramData%\obs-studio\plugins` in the address bar. Create any missing folders.
4. From the extracted ZIP, copy `fluidly-obs` into `plugins`. Windows may ask for administrator permission.

   ![File Explorer with the fluidly-obs folder selected](docs/images/folder.png)

Open `fluidly-obs`. Look for `data` directly inside it, not another `fluidly-obs` folder.

<details>
<summary>Portable OBS: where to extract each ZIP</summary>

Close OBS. Open the portable folder that contains `bin` and `data`.

- OBS 33: Extract the [OBS 33 ZIP][obs33]. Copy `fluidly-obs` into `plugins` in the portable folder. Create `plugins` if needed.
- OBS 32: Extract the [OBS 32 portable ZIP][portable32]. Merge `data` and `obs-plugins` into the portable folder beside `bin`. Keep all unrelated files.

</details>

<details>
<summary>Windows installer: install without copying folders</summary>

Close OBS. Run [Windows setup][setup]. Make sure that the OBS version and destination match your installation. Select **Install**.

For a custom location, open PowerShell in the download folder. Use the command for your setup and replace the example path:

```powershell
.\Fluidly-OBS-0.4.0-windows-x64.exe --obs-root "D:\Apps\obs-studio"
```

For portable OBS, use a standard account. The target folder must contain `portable_mode.txt`.

```powershell
.\Fluidly-OBS-0.4.0-windows-x64.exe --portable "D:\Portable OBS"
```

</details>

The plugin and installer are unsigned. If Windows blocks a file, keep protection on. [Compare its checksum](#verify-a-download) before you proceed.

### Confirm the installation

Start OBS. Open **Tools → Plugin Manager → Installed**. Make sure that **Fluidly for OBS** is enabled. OBS 32 shows a checkbox instead of a switch.

![Fluidly for OBS enabled in the Installed tab of OBS 33 Plugin Manager](docs/images/plugin-manager.png)

## Set up a scene

Play a track in Spotify for Windows or Spotifast **on this PC**. Fluidly uses the active player without a separate login. It does not add music to the OBS mixer.

### Start with a new collection

The starter adds both sources to a separate 1920 × 1080 collection. It does not replace your scenes.

1. Download [Fluidly-Starter-Scene.json][starter]. The scene file does not install the plugin.
2. In OBS, choose **Scene Collection → Import**. Select **Browse** and open the JSON file.
3. Make sure that **Fluidly Starter** is checked. Select **Import**.

   ![Checked Fluidly Starter row in Import Scene Collection](docs/images/import.png)

4. Choose **Scene Collection → Fluidly Starter**. Importing the file does not switch collections.

The title and artist appear at the lower left. The background moves with the music. To go back, choose your previous collection from **Scene Collection**.

<details>
<summary>Use an existing scene instead</summary>

1. Open the scene. Under **Sources**, select **+**.
2. Choose **Fluidly Visualizer**. Select **Add a new Fluidly Visualizer**, then **OK**.
3. Repeat for **Fluidly Now Playing**. Keep it above the visualizer so the text stays visible.

![Add Source with Fluidly Visualizer selected and the Add a new Fluidly Visualizer button](docs/images/add-source.png)

For text only, add **Fluidly Now Playing**. For a background only, add **Fluidly Visualizer**.

</details>

![Sources in order: Fluidly Now Playing above Fluidly Visualizer](docs/images/sources.png)

If the canvas size differs, select both sources. Right-click the selection and choose **Transform → Fit to Screen**.

## Recreate this look

Double-click **Fluidly Visualizer** in Sources. Under **Presets**, choose **Original** for **Complete look**. Leave **Palette**, **Physics** and **Lighting** on **Follow look**. Select **OK**.

![Visualizer presets with Original selected and all three overrides set to Follow look](docs/images/presets.png)

Double-click **Fluidly Now Playing**. Under **Track**, use **Select font** and **Select color** for each line:

| Line | Font | Size | Color |
| --- | --- | ---: | --- |
| Title | Nunito ExtraBold | 44 | `#FFFFFF` |
| Artist | Nunito Bold | 25 | `#EDC9FF` |

![Now Playing properties with Nunito ExtraBold for the white title and Nunito Bold for the lavender artist](docs/images/track.png)

New sources use Segoe UI Bold (44) and Segoe UI Semibold (25) at the bottom left. To match the preview, install [Nunito](https://fonts.google.com/specimen/Nunito) Bold and ExtraBold before opening OBS. Choose each weight in the font picker and select **OK**. Nunito is optional.

**Overlay size (%)** scales both lines together. Use **Preview when paused** to position the text without playback.

<details>
<summary>Try a darker background: Blue Torch</summary>

Change **Complete look** to **Blue Torch**. The text settings stay the same.

![Blue Torch with pale blue wisps on black and the same Nunito overlay](docs/images/blue-torch.png)

</details>

### Show the audio meters

In **Fluidly Now Playing**, turn on **Show audio meters**. Choose a color for each bar and one for all labels. Select **OK**.

![Show audio meters enabled above the Bass, Mid, Treble and Labels color controls](docs/images/meters.png)

Meters are off by default. They work without the visualizer. To show one panel, enable meters on just one source.

In 0.4.1, each source draws its own meters. With matching transforms, the top layer covers the lower panel. A Studio Mode preview cannot hide the program meters.

![Bass, Mid and Treble bars during local playback](docs/images/levels.png)

## Troubleshooting

| Problem | What to do |
| --- | --- |
| No Fluidly sources | Restart OBS outside Safe Mode. Check the ZIP version, folder path and [Plugin Manager](#confirm-the-installation). |
| No title | Resume playback on this PC. Pause other players. Browser playback and Spotify Connect on another device do not work. |
| Hidden text | Drag **Fluidly Now Playing** above **Fluidly Visualizer** in Sources. |
| No motion | [Show the meters](#show-the-audio-meters). If they move, enable **Audio reactive** and raise **Visualizer gain (%)**. Gain changes motion, not volume. |
| Empty meters | Confirm local playback. Protected audio can prevent analysis. |
| Missing background | Choose a local PNG, JPEG or WebP file. If the file moved, clear the old path and select it again. |
| Black or slow preview | Enable browser hardware acceleration in OBS. Try a lower **Fluid quality** under **Performance**. The fluid can fade during silence. |

## Update or remove

Close OBS first. Keep your scenes and profiles. Before you switch install methods or move between OBS 32 and 33, remove the old plugin with its original method.

<details>
<summary>ZIP and installer instructions</summary>

| Method | Update | Remove |
| --- | --- | --- |
| Standard ZIP or OBS 33 portable | Copy the new `fluidly-obs` folder over the old one. | Remove the files listed in your ZIP from `fluidly-obs`. |
| OBS 32 portable ZIP | Merge the new files into the portable folder. | Remove only the files listed in the portable ZIP. |
| Windows installer | Run the new installer and select **Update**. | Run setup again and select **Remove**. |

If you used `--obs-root` or `--portable`, use the same option and path again. After switching OBS versions, run setup again and select **Install**.

With Setup 0.4.1 or later, repeat the same action after an interruption. If you already removed standard OBS, run `.\Fluidly-OBS-0.4.1-windows-x64.exe --uninstall` from PowerShell. For portable OBS, add `--portable "D:\Portable OBS"` and keep `portable_mode.txt`.

Use Setup from the same or a newer release. Setup cannot replace a ZIP install or files you changed.

</details>

## Verify a download

In the download folder, open PowerShell. Replace the example filename with your download:

```powershell
Get-FileHash .\Fluidly-OBS-0.4.0-OBS33.zip -Algorithm SHA256
```

Compare the hash with the entry for that file in [SHA256SUMS.txt][checksums]. If they differ, do not use the file.

## Privacy and audio

Fluidly uses Windows media sessions and local app audio. It does not send audio to the OBS mixer. In 0.4.1, hide **Now Playing** to stop title requests. Turn off **Audio reactive** and all meters to stop audio analysis. Check every visible source, including Studio Mode previews.

Titles and backgrounds can appear on stream. Scene exports can include local file paths. Review **Desktop Audio** and other audio sources before sharing.

Fluidly grants no rights to record, synchronize or broadcast music. See the [Spotify user guidelines](https://www.spotify.com/legal/user-guidelines/) and [developer policy](https://developer.spotify.com/policy). This project is independent of Spotify and OBS.

<details>
<summary>Build and test from source</summary>

The source ZIP is for developers. On Windows 11 x64, install Visual Studio 2022 C++ Build Tools, a Windows 11 SDK and Node.js 22. From the repository root, run this command in PowerShell:

```powershell
.\tools\Build.ps1
```

The build downloads pinned OBS headers and binaries. It uses `build` for temporary files and writes packages to `dist\<version>`.

Close OBS before local tests. Use a standard account. The portable copies under `build` are disposable.

| Flag | Purpose |
| --- | --- |
| `-Test` | Test portable setup and ZIPs with OBS 32.2.2 and 33.1.0. |
| `-Live` | Also test track details and spectrum changes during local playback. |
| `-ModuleOnly` | Test packages without running setup. |
| `-Release` | Require a clean checkout, test packages and include the committed source. |

For a candidate, update `VERSION` and the changelog. Push to `main` or a matching `v<version>` tag. GitHub Actions tests both OBS versions without publishing a release. Pull requests run the same checks.

With OBS closed, sign in to GitHub CLI and use the successful push run ID:

```powershell
.\tools\Promote.ps1 -RunId <run-id>
```

This tests the CI downloads on Windows 11 and stages them in `dist\<version>-ci-<run-id>`. Add `-Live` during local playback. For the standard installation test, run `.\tests\Standard.ps1 -Setup <installer-path>` in PowerShell 7.4 with Windows Sandbox enabled.

Test scene import, Studio Mode, playback, pause, font changes and restart on both OBS versions. For an approved release, upload the staged files without rebuilding. Update the download links after publication.

</details>

[Changelog](CHANGELOG.md) · [GPL-2.0-or-later](LICENSE) · [Third-party notices](NOTICE.md)

[obs33]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/Fluidly-OBS-0.4.0-OBS33.zip
[obs32]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/Fluidly-OBS-0.4.0-OBS32.zip
[portable32]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/Fluidly-OBS-0.4.0-OBS32-portable.zip
[starter]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/Fluidly-Starter-Scene.json
[setup]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/Fluidly-OBS-0.4.0-windows-x64.exe
[checksums]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.4.0/SHA256SUMS.txt
[release]: https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.4.0
