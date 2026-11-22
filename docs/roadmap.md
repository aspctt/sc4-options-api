# Roadmap

SC4 Options API replaces SimCity 4's hardware detection and its options menus.
Graphics come first, then Play Options, then a menu and an API for other DLL
mods' settings. Each phase ends with a release.

What the game does today, and the addresses behind it, is in
[graphics-options.md](graphics-options.md).

## Phase 0: Foundation

- [x] Repository, Visual Studio project, vendored GZCOM headers, LGPL notices
- [x] Plugin loads, detects the game version and writes `SC4OptionsAPI.log`
- [x] Log the video preferences and every render property after the rules ran
- [x] Verify in game (2026-11-22, 641, edited Graphics Rules.sgr): loads,
      levels are saved as 1 Low, 2 Medium, 3 High
- [ ] Read the debug log once on a stock Graphics Rules.sgr, to see the values
      a fresh install starts with

## Phase 1: Graphics options

### Settings without the .sgr files

- [ ] Find what `0x7D13C0` does when Graphics Rules.sgr fails to load, and
      whether the game runs with the file missing
- [ ] Find how the menu's Accept applies a level: through the config rule
      manager's option groups, or straight to the render properties
- [ ] Hold the option groups in the plugin, with the stock Low, Medium and High
      values, and set the render properties from them, so neither `.sgr` file
      is needed
- [ ] Modern defaults for a first start: High everywhere, the desktop's
      resolution, 32-bit, `useSecondStage true`, `texBindMaxFree 8`,
      `dirtyRectMergeFrames 2`, `soundDetail 2`
- [ ] A stock or hand-edited Graphics Rules.sgr no longer changes anything the
      plugin sets

### New Graphic Options menu

- [ ] Find the Graphic Options window: its UI resource, its WinProc and how the
      toolbar button opens it
- [ ] Sliders for Visual Effects, # of Cars/Sims, Shadows, Building Draw Speed,
      Texture Quality and City Detail, in ten steps from Low to High. Low sits
      at step 0, Medium at 5 and High at 10, each with its exact values from
      Graphics Rules.sgr, and the steps in between share out the difference
      evenly on each side of Medium. Cars/Sims' `maxVehiclePct` goes 0.0, 0.1,
      ... 1.0; Shadows' `shadowModelThreshold` goes 40 to 22 in steps of 3.6,
      then 22 to 12 in steps of 2
- [ ] Settle how the in-between steps treat the awkward properties: whole
      numbers (`shadowQuality` 0, 3, 5, `minVehicleZoom`) round, and on and off
      ones (`useScreenShake`) switch halfway between the stock levels. Check in
      game which in-between values the game accepts. `lightingUpdateDelta` (0.2,
      0.05, 1e-4) likely needs even steps on a log scale
- [ ] Keep the Clouds/Fog, Waves, UI Translucency, Color Cursor and Variable
      Speed Automata checkboxes
- [ ] Resolution dropdown listing every mode Windows reports for the display.
      A dropdown here because the list is long and differs on every PC
- [ ] Window mode choice: Fullscreen, Borderless, Windowed. Radio buttons like
      the stock rows are fine; it does not have to be a dropdown
- [ ] Renderer choice, in this order: Vulkan, DirectX 11, Software, Legacy
      Hardware (the game's own DirectX 7). Radio buttons are fine here too. A
      renderer whose DLL is missing stays listed but greyed out, with the mod
      named in its label: "Vulkan (SCVK Not Installed)", "DirectX 11 (SCD3D11
      Not Installed)"
- [ ] Default Settings applies the plugin's modern defaults
- [ ] Changes that only take effect on the next start (renderer, likely the
      resolution) say so in the menu

### Compatibility

- [ ] sc4-graphics-options: with this plugin installed, none of its settings
      may take effect. It writes the video preferences and inserts `-Intro:off`
      in `PreFrameWorkInit`, hooks window creation for borderless, patches the
      DirectX 7 colour depth (0x887738), sets pausing on focus loss, and sets
      render properties in `PostAppInit` for ForceDrawOnScroll. Find a way to
      keep all of that from happening (stop its director from hooking the
      framework, or undo each change after it), then decide whether the
      packages should also be marked incompatible
- [ ] Launch options `-r`, `-w`, `-f`, `-d` and scvk's and scd3d11's own keep
      working for a single launch
- [ ] Release 0.1.0 with a README for players

## Phase 2: Play options

- [ ] Find the Play Options window and the preferences behind its five
      checkboxes
- [ ] Decide which new play settings belong there
- [ ] Rebuild the menu with the same parts as Graphic Options

## Phase 3: Mod options and API

- [ ] A Mod Options button on the options toolbar and its window
- [ ] A public GZCOM interface other DLLs query to register settings (on and
      off, sliders, dropdowns), grouped under each mod's name
- [ ] Values saved in the user's `Documents\SimCity 4` folder, since the game's
      Plugins folder is often under Program Files where nothing can be written
- [ ] A callback when a value changes, so a mod can apply it without a restart
- [ ] A small example plugin and header for mod authors

## Open questions

- Should Color Quality go? Every modern renderer runs at 32-bit, and scvk
  already forces it, but the option itself is still to be decided.
