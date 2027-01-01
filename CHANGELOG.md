# Changelog

## 0.5.0 (unreleased)

- Choose a music player, Chrome, an application, an output device or an OBS audio source.
- Now Playing can follow a visualizer or use a separate player, browser, Windows session, manual entry or text file.
- Choose what appears when track details are missing: nothing, the title alone or custom text.
- Browser titles require an explicit choice. Chrome audio can include more than one tab.
- The changes below from the private 0.4.1 build are also included.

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
