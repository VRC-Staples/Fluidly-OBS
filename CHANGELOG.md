# Changelog

## 0.6.0 (private beta)

**Windows 11 x64 · OBS Studio 32 or 33 x64**

- [Try Hybrid motion](README.md#try-hybrid-motion) with Fluidly 0.9.0. Choose Undertow, Orrery, Northern sky, Silk threads or Spring tide.
- Set the tempo, map sound to motion or color, and add tracers, echo or swirl. Use **Reduce motion** for a quieter scene.
- Keep your existing scenes. New sources still use Original, Energetic and 30 FPS. Meters stay off by default.

**Install:** Close OBS. Choose one ZIP from the [0.6.0 release](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.6.0). Follow the [install guide](README.md#install).

| OBS | File |
| --- | --- |
| 33, standard or portable | `Fluidly-OBS-0.6.0-OBS33.zip` |
| 32, standard | `Fluidly-OBS-0.6.0-OBS32.zip` |
| 32, portable | `Fluidly-OBS-0.6.0-OBS32-portable.zip` |

Prefer setup? Run `Fluidly-OBS-0.6.0-windows-x64.exe` **instead** of copying the ZIP. The builds are unsigned. Check `SHA256SUMS.txt` before installing.

**First run:** Import `Fluidly-Starter-Scene.json`, then select **Scene Collection → Fluidly Starter**. [Test audio and text](README.md#choose-an-input).

**Before streaming:** Chrome can mix tabs. System audio includes notifications. Browser titles are opt-in. Check the OBS mixer separately and use only audio you have permission to broadcast.

## 0.5.0 (private build)

Choose audio and track details separately. Use a player, Chrome, an app, a Windows output or an OBS audio source. Now Playing can also read a Windows media session, manual text or a local text file. Missing artist? Show the title alone or a custom message.

Includes the fixes from 0.4.1 below.

## 0.4.1 (private build)

- Slow track requests no longer hold up the visualizer. Fluidly stops audio analysis when no visible source needs it.
- Spotify and Spotifast keep a stable selection through silence.
- Studio Mode previews no longer hide meters in the live scene.
- A missing or invalid background clears the previous image.
- Setup can recover interrupted changes and remove the plugin after you remove OBS. It refuses to replace a newer version.

## [0.4.0](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.4.0)

- Now Playing uses smaller text at the bottom left: 44 for the title and 25 for the artist. Saved font sizes still apply.
- When Spotify and Spotifast mirror the same track, Fluidly follows the app producing audio.
- The guide shows the Original preset in motion and how to match its rounded Nunito lettering.

## [0.3.0](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.3.0)

- Choose separate title and artist colors in Fluidly Now Playing.
- Turn on **Show audio meters** to customize the three bars and their labels, even without a visualizer.
- Meters stay off by default. When both sources request meters, Now Playing takes priority.

## [0.2.0](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.2.0)

- Install from a ZIP for OBS 32 or 33. OBS 32 portable has a separate ZIP.
- Import the optional Fluidly Starter collection to use both sources together.
- Use Windows setup on either OBS version if you prefer automatic installation and removal.
- Adjust visualizer gain and preview the overlay with shorter control labels.
- Compare downloads with `SHA256SUMS.txt`.

## [0.1.0](https://github.com/VRC-Staples/Fluidly-OBS/releases/tag/v0.1.0)

- Added Fluidly Visualizer with audio-reactive presets for local Spotify and Spotifast playback.
- Added Fluidly Now Playing with separate title and artist fonts and an overlay size control.
- Added setup, updates and removal for OBS 32 on Windows 11 x64.
