# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed

- Graphic and play settings are saved again when the user folder's path holds letters outside English, such as `C:\Users\Jürgen`, and SimCity 4.cfg is read again from such a folder at the start
- Settings no longer fail to save on the few setups where a value the game hands back happened to read as a failure

## [0.2.0] - 2026-12-04

### Added

- A new Play Options window with the stock checkboxes, Reset Tutorials and Credits
- Skip Intro Videos, on by default, in place of `-Intro:off`
- Pause When Unfocused, off by default, in place of `-gp`, which takes effect at once
- Use OS' Crash Handler, on by default, in place of `-ExceptionHandling:off`, so a crash goes to Windows, whose Event Viewer names the DLL it happened in
- `-Intro`, `-gp` and `-ExceptionHandling` still count for the launch they are given with

## [0.1.2] - 2026-11-30

### Added

- The release zip is built by GitHub and carries a build attestation, which `gh attestation verify` checks

### Changed

- A borderless window scd3d11 makes itself is no longer held at the monitor's size, so a scd3d11 that changes the screen while the game runs can resize it

## [0.1.1] - 2026-11-28

### Fixed

- A window saved at the desktop's size, which is how sc4-graphics-options saves its Borderless, now starts Borderless instead of a framed window behind the taskbar

## [0.1.0] - 2026-11-28

### Added

- A DLL plugin that loads into SimCity 4 and writes `SC4OptionsAPI.log` beside itself
- Graphics settings built into the plugin: `Graphics Rules.sgr` and `Video Cards.sgr` are no longer read, so stock, edited or missing files make no difference
- Every Low, Medium and High level keeps the stock file's values, and a first start picks High and on everywhere
- A new Graphic Options window, with sliders for Visual Effects, # of Cars/Sims, Shadows, Building Draw Speed, Texture Quality and City Detail and the stock checkboxes
- Sliders have steps between Low, Medium and High, saved in `SC4OptionsAPI Preferences.ini` beside `SimCity 4.cfg`, which keeps the nearest stock level
- Slider thumbs slide quickly from step to step instead of stopping between them
- A screen size dropdown listing every size the display offers, and a Fullscreen, Borderless or Windowed choice
- Dropdown lists scroll with the mouse wheel, one row per notch, and a scrolling list's scrollbar no longer has a magenta background
- Screen size and window mode changes take effect at once with scvk, and at the next start with other renderers
- Borderless works with scd3d11, Legacy Hardware and Software too: the game runs in a window covering the screen instead of an exclusive fullscreen, so alt-tab no longer turns scd3d11's screen black
- With Legacy Hardware, the game's own DirectX 7 renderer, and no DirectX wrapper, screen sizes above 2048x2048 stay listed but greyed out, and picking one explains that a wrapper such as dgVoodoo 2 or DxWrapper is needed; Borderless is greyed out on a larger desktop, and Default Settings picks fullscreen at the largest size that fits
- A renderer choice: Vulkan (scvk), DirectX 11 (scd3d11), Software or Legacy Hardware, the game's own DirectX 7, which also works with scvk or scd3d11 installed; a renderer that is not installed is greyed out and says so, and the change takes effect at the next start
- With nothing chosen, the first of Vulkan, DirectX 11 and Legacy Hardware that is installed, which Default Settings picks too
- A one-time notice recommending scvk when neither scvk nor scd3d11 is installed
- sc4-graphics-options is left out when it is installed too, so none of its settings fight the Graphic Options window's; the log says so
- `include/OptionsAPIScreen.h`, for renderers to read the window mode and change the screen while the game runs
- `include/OptionsAPIRenderer.h`, for renderers to read which renderer the player chose
- The log lists the game's video preferences, and with `LogLevel=debug` every graphics setting and each level the game applies

### Changed

- The game always runs at 32-bit colour, over a 16-bit choice saved by the stock menu; only `-r` with a depth of 16, such as `-r1920x1080x16`, keeps 16-bit for that start, and the log warns when Windows has no 16-bit mode for it
- `-f`, or `-r` at a size other than the desktop's, starts exclusive fullscreen for that start even when Borderless is saved
- A first start opens Borderless at the desktop's size, as Default Settings sets it, instead of fullscreen at 1024x768; with DirectX 7 on a desktop past 2048 it takes fullscreen at the largest size that fits

### Fixed

- The game's DirectX 7 renderer ran fullscreen at 16-bit colour whatever was chosen; it now runs at 32-bit
- With `-UserDir`, the game read `SimCity 4.cfg` before it knew the folder, so every start reset the options to first-start defaults and saved them over the folder's own
- The launch options `-r`, `-f`, `-w` and `-d` only count for the start they are given with; the game no longer saves their screen size, window and renderer as the player's own

[Unreleased]: https://github.com/aspctt/sc4-options-api/compare/0.2.0...HEAD
[0.2.0]: https://github.com/aspctt/sc4-options-api/compare/0.1.2...0.2.0
[0.1.2]: https://github.com/aspctt/sc4-options-api/compare/0.1.1...0.1.2
[0.1.1]: https://github.com/aspctt/sc4-options-api/compare/0.1.0...0.1.1
[0.1.0]: https://github.com/aspctt/sc4-options-api/releases/tag/0.1.0
