# Fluidly for OBS — an audio-reactive visualizer for OBS Studio

Turn sound from an OBS source, an app or your speakers into a moving background. Add an optional track title and artist. Fluidly does not play music or add audio to the OBS mixer.

**0.6.0 beta:** [OBS 33 ZIP][obs33] · [OBS 32 ZIP][obs32] · [OBS 32 portable ZIP][portable32] · [Windows installer][setup] · [Starter scene][starter] · [All files][release]

[What’s new](CHANGELOG.md#060-beta) · [Try Hybrid motion](#try-hybrid-motion)

![Original in OBS with a white track title and lavender artist name at the bottom left](docs/images/original.gif)

[Install](#install) · [Set up a scene](#set-up-a-scene) · [Choose an input](#choose-an-input) · [Recreate this look](#recreate-this-look) · [Troubleshooting](#troubleshooting)

## Install

Windows 11 x64 · OBS Studio 32 or 33 x64 · Browser Source and Text (GDI+) enabled

Check the OBS title bar for **32** or **33** and **Portable Mode**. Close OBS before copying files. Choose one method.

### Standard OBS

1. Download the ZIP ending in `-OBS33.zip` or `-OBS32.zip`. Skip **Source code**.
2. Right-click the ZIP and select **Extract All**.
3. In a second File Explorer window, enter `%ProgramData%\obs-studio\plugins` in the address bar. Create any missing folders.
4. From the extracted ZIP, copy `fluidly-obs` into `plugins`. Windows may ask for administrator permission.

   ![File Explorer with the fluidly-obs folder selected](docs/images/folder.png)

Open `fluidly-obs`. Look for `data` directly inside it, not another `fluidly-obs` folder.

<details>
<summary>Portable OBS: try Fluidly without changing your usual scenes</summary>

Already use portable OBS? Start at step 3.

1. Extract the [OBS Studio Windows x64 ZIP](https://github.com/obsproject/obs-studio/releases) into a new, writable folder.
2. Before the first launch, create an empty `portable_mode.txt` beside `bin`. Show file extensions to avoid `.txt.txt`.
3. Extract the Fluidly ZIP for your version:
   - **OBS 33** (`-OBS33.zip`): Copy `fluidly-obs` into `plugins` beside `bin`. Create `plugins` if needed.
   - **OBS 32** (`-OBS32-portable.zip`): Merge `data` and `obs-plugins` into the folder containing `bin`. Keep unrelated files.
4. Run `bin\64bit\obs64.exe` from this copy. Check for **Portable Mode** in the title bar before importing anything.
5. For a quick test, select **Cancel** in the Auto-Configuration Wizard. You do not need a streaming account.

</details>

<details>
<summary>Windows installer: install without copying folders</summary>

Run [Windows setup for 0.6.0][setup]. Check the OBS version and destination. Select **Install**.

For a custom location, open PowerShell in the download folder. Replace the example filename and path with yours:

```powershell
.\Fluidly-OBS-0.6.0-windows-x64.exe --obs-root "D:\Apps\obs-studio"
```

For portable OBS, use a standard account. The target folder must contain `portable_mode.txt`.

```powershell
.\Fluidly-OBS-0.6.0-windows-x64.exe --portable "D:\Portable OBS"
```

</details>

The plugin and installer are unsigned. If Windows blocks a file, keep protection on. [Compare its checksum](#verify-a-download) before you proceed.

### Confirm the installation

Start OBS. Open **Tools → Plugin Manager → Installed**. Make sure that **Fluidly for OBS** is enabled. OBS 32 shows a checkbox instead of a switch.

![Fluidly for OBS enabled in the Installed tab of OBS 33 Plugin Manager](docs/images/plugin-manager.png)

## Set up a scene

Play audio on this PC. Fluidly reacts to sound but does not add it to the OBS mixer. No separate login is required.

### Start with a new collection

The starter adds both sources to a separate 1920 × 1080 collection. It does not replace your scenes.

1. Save `Fluidly-Starter-Scene.json` from the same release as the plugin. The JSON does not install Fluidly.
2. Choose **Scene Collection → Import**. If OBS offers to search for collections, choose **No**.
3. Select **Browse** and open the JSON file. Check **Fluidly Starter**, then select **Import**.

   ![Checked Fluidly Starter row in Import Scene Collection](docs/images/import.png)

4. Choose **Scene Collection → Fluidly Starter**. Importing the file does not switch collections.

Look for **Fluidly Now Playing** above **Fluidly Visualizer** in **Sources**. The title stays hidden until track details are available. To go back, choose your previous collection under **Scene Collection**.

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

## Choose an input

**Quick test with your own audio:**

1. Double-click **Fluidly Visualizer**. Set **Audio source → System audio** and **Output device → Windows default**. Select **OK**.
2. Play your own recording through the default speakers or headphones. Look for motion in the preview.
3. Double-click **Fluidly Now Playing**. Set **Track information → Manual**, enter a title and artist, then select **OK**.
4. Check the lower-left corner for both lines. To see levels, enable **Show audio meters** in **Fluidly Now Playing**.

![System audio with Windows default selected and the Original preset unchanged](docs/images/audio-input.png)

**Change the input:** Open **Fluidly Visualizer → Audio source**. Leave **Audio reactive** on.

| To react to | Choose |
| --- | --- |
| A microphone, capture card or media source in OBS | **OBS audio source**. Select the active, unmuted source. |
| One Windows app | **Application**. Pick the executable. This includes child processes, not just one window. |
| A speaker or headset mix | **System audio**. Choose **Windows default** or a specific device. |
| Browser audio | **Chrome**. All audible tabs can affect motion. |
| A supported music player | **Automatic** follows Windows media sessions, not the entire desktop. |

**Automatic** recognizes MusicBee, foobar2000, AIMP, Apple Music, TIDAL, Spotify and Spotifast. **Spotify** and **Spotifast** also have dedicated inputs. If Windows reports a different player ID, choose **Application**.

Reopen Properties to refresh the lists. A missing selection stays offline.

### Choose what the overlay shows

Double-click **Fluidly Now Playing**. Choose **Track information** independently of the audio.

![Track information and missing information choices in Now Playing](docs/images/track-input.png)

- **Follow visualizer** uses the selected music player. With no visible visualizer, it uses Automatic. If two visible visualizers use different inputs, select one by name. The meters follow that visualizer even when the text comes from another player.
- **Spotify** and **Spotifast** use the selected player’s Windows media details, regardless of the audio input.
- **Browser media** uses the playing Windows media session from the browser you select. If several sessions match, Fluidly hides the ambiguous title.
- **Active Windows session** follows the current Windows media controls. The title can change when another app takes over.
- **Manual** uses the title and artist you enter.
- **Text file** reads a local UTF-8 `.txt` file up to 4 KiB. Put the title on line 1 and the artist on line 2. Avoid links, network drives and cloud-only files.

**For a browser video:** Choose **Chrome** for audio and **Browser media → Chrome** for text. Play one tab at a time. A video title and channel may not match the song and artist. Fluidly cannot isolate a tab or identify songs by listening.

If Windows does not identify Chrome, check Windows media controls. Try **Active Windows session** only if they show the right video. Other apps can take over that title.

**For system audio, Chrome, OBS or Application:** Choose a separate text source. **Follow visualizer** has no track details for these inputs. By default, a missing title or artist hides both lines. Set **Missing information → Title only** to show an available title, or **Custom text** for a fallback.

## Try Hybrid motion

In 0.6.0, **Fluidly Visualizer** uses [Fluidly 0.9.0](https://github.com/VRC-Staples/Fluidly/releases/tag/v0.9.0).

1. Leave **Presets → Complete look** on **Original**. In **Audio**, set **Audio preset** to **Orrery**.
2. Play audio. **Hybrid** keeps the fluid moving between hits. Change **Choreography → Motion style** to try another path.
3. To return to the default response, select **Energetic** under **Audio preset**.

![OBS Audio settings with Audio reactive on, Orrery selected and Response set to Hybrid](docs/images/hybrid.png)

<details>
<summary>Tempo, routes and effects</summary>

- **Tempo and surface:** Turn on **Sync path to tempo** and enter the BPM. Tempo is manual.
- **Modulation routes:** Turn on **Use routes**, then enable a route. Try **Bass → Bend**. Pair **Accent** only with **Kick**, and vice versa.
- **Trails and swirl:** Start with a short echo. Echo and tracers require WebGL 2.
- **Performance → Reduce motion** turns off bursts, kicks, trails, idle animation and swirl. Use **Flow** for continuous movement.

OBS saves these settings with the source. Tap tempo, phrase recall and the browser diagnostics panel belong to the standalone page.

</details>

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

From 0.4.1, each source draws its own meters. With matching transforms, the top layer covers the lower panel. A Studio Mode preview cannot hide the program meters.

![Bass, Mid and Treble bars during local playback](docs/images/levels.png)

## Troubleshooting

| Problem | What to do |
| --- | --- |
| No Fluidly sources | Restart OBS outside Safe Mode. Check the ZIP version, folder path and [Plugin Manager](#confirm-the-installation). |
| No title | Resume playback on this PC or choose **Track information → Manual** and fill in both lines. Remote playback is not supported. |
| Hidden text | Drag **Fluidly Now Playing** above **Fluidly Visualizer** in Sources. |
| No motion | [Show the meters](#show-the-audio-meters). If they move, enable **Audio reactive** and raise **Visualizer gain (%)**. Gain changes motion, not volume. |
| Title but no levels | Two players can show the same title. Try **Automatic** or reopen the player that produces sound on this PC. Protected audio can prevent analysis. |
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

With Setup 0.4.1 or later, repeat the same action after an interruption. If you already removed standard OBS, run your installer with `--uninstall` from PowerShell. For portable OBS, add `--portable "D:\Portable OBS"` and keep `portable_mode.txt`.

Use Setup from the same or a newer release. Setup cannot replace a ZIP install or files you changed.

</details>

## Verify a download

In the download folder, open PowerShell. Replace the example filename with your download:

```powershell
Get-FileHash .\Fluidly-OBS-0.6.0-OBS33.zip -Algorithm SHA256
```

Compare the hash with `SHA256SUMS.txt` from the **same release** ([0.6.0 checksums][checksums]). If they differ, do not use the file.

## Privacy and audio

Fluidly analyzes sound locally. It does not record it, upload it or add it to the OBS mixer. Hide **Now Playing** to stop title requests. Turn off **Audio reactive** and all meters to stop audio analysis. Check every visible source, including Studio Mode previews.

**System audio** includes notifications and other sounds on that output. Browser titles require **Browser media** or **Active Windows session**. Review the preview before streaming. Scene exports can include manual text, selected apps, device identifiers and local paths. Check **Desktop Audio** and other OBS audio sources separately.

Use your own audio or material you have permission to visualize and broadcast. A subscription or input setting does not grant those rights. Check the terms of your audio source, including the [Spotify user guidelines](https://www.spotify.com/legal/user-guidelines/) and [YouTube terms](https://www.youtube.com/static?template=terms). Fluidly is independent of these services and OBS.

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
| `-Live -Player spotify` | Require audio and track details from Spotify itself. Use `spotifast` for the other player. |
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

## Credits

Fluidly for OBS uses the visualizer from [Fluidly](https://github.com/VRC-Staples/Fluidly). Fluidly is a fork of [Fluids v6 by rocksdanister](https://github.com/rocksdanister/WebGL-Fluid-Simulation/releases/tag/v6), based on [Pavel Dobryakov’s WebGL Fluid Simulation](https://github.com/PavelDoGreat/WebGL-Fluid-Simulation).

[Blue noise texture](https://momentsingraphics.de/BlueNoise.html) by Christoph Peters ([CC0](https://creativecommons.org/publicdomain/zero/1.0/)).

[Changelog](CHANGELOG.md) · [GPL-2.0-or-later](LICENSE) · [Third-party notices](NOTICE.md)

[obs33]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/Fluidly-OBS-0.6.0-OBS33.zip
[obs32]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/Fluidly-OBS-0.6.0-OBS32.zip
[portable32]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/Fluidly-OBS-0.6.0-OBS32-portable.zip
[starter]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/Fluidly-Starter-Scene.json
[setup]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/Fluidly-OBS-0.6.0-windows-x64.exe
[checksums]: https://github.com/VRC-Staples/Fluidly-OBS/releases/download/v0.6.0/SHA256SUMS.txt
[release]: https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.6.0
