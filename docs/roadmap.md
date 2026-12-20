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
- [x] ~~Read the debug log once on a stock Graphics Rules.sgr~~: no longer
      needed, since the plugin sets every value itself and never reads the file

## Phase 1: Graphics options

### Settings without the .sgr files

- [x] Find what `0x7D13C0` does when Graphics Rules.sgr fails to load: three
      bare fallback rules and no option groups, so the game runs but no level
      sets anything
- [x] Find how the menu applies a level: `ApplyVideoPreferences` asks the rules
      object for each group's level, which copies that level's properties into
      the render properties
- [x] Hold the option groups in the plugin, with the stock Low, Medium and High
      values, and set the render properties from them, so neither `.sgr` file
      is needed (2026-11-22: four slots of the rules object replaced, verified
      in game, every property as the edited file had it but `useVertexBuffers`,
      now at the game's default)
- [x] Modern defaults for a first start: High everywhere, Borderless at the
      desktop's resolution, 32-bit, `useSecondStage true`, `texBindMaxFree 8`,
      `dirtyRectMergeFrames 2`, `soundDetail 2` (2026-11-26, verified in game on
      a fresh `SimCity 4.cfg` with scvk. The game itself saves the size it ran
      at, 1024x768, so the plugin sets the desktop's: at once up to 2048, else
      once the renderer is known, switching live with scvk)
- [x] A stock or hand-edited Graphics Rules.sgr no longer changes anything the
      plugin sets

### New Graphic Options menu

- [x] Find the Graphic Options window: its UI resource, its WinProc and how the
      toolbar button opens it (script `0x8A7E052F`, WinProc slot 5 `0x791490`
      builds it for both openers)
- [x] Open the plugin's own window in its place by replacing that one slot, with
      its script carried in the DLL (2026-11-22: a placeholder window with a Close
      button, verified in the region view)
- [x] Try the window from the city view's toolbar too (2026-11-26, verified in
      game)
- [x] Sliders for Visual Effects, # of Cars/Sims, Shadows, Building Draw Speed,
      Texture Quality and City Detail, in ten steps from Low to High. Low sits
      at step 0, Medium at 5 and High at 10, each with its exact values from
      Graphics Rules.sgr, and the steps in between share out the difference
      evenly on each side of Medium. Cars/Sims' `maxVehiclePct` goes 0.0, 0.1,
      ... 1.0; Shadows' `shadowModelThreshold` goes 40 to 22 in steps of 3.6,
      then 22 to 12 in steps of 2 (2026-11-24, verified in game. Building Draw
      Speed and Texture Quality got three steps instead: their only property
      takes 0, 1 or 2, so ten would mostly repeat. The thumbs slide from step to
      step in 80 ms rather than stopping between them, verified in game the same
      day)
- [x] Save each slider's step without confusing the game or other plugins:
      `SimCity 4.cfg` keeps the nearest stock level, `SC4OptionsAPI
      Preferences.ini` beside it the step, and a level changed by anything else
      wins over the step
- [x] Settle how the in-between steps treat the awkward properties: whole
      numbers (`shadowQuality` 0, 3, 5, `minVehicleZoom`) round, and on and off
      ones (`useScreenShake`) switch halfway between the stock levels, and
      `lightingUpdateDelta` (0.2, 0.05, 1e-4) goes in even ratios (2026-11-26:
      `shadowQuality` 1 and 2 look alike, with blocky tree shadows that 0 has
      none of, and 3 to 5 improve a little each, verified in game; kept as it is)
- [x] Keep the Clouds/Fog, Waves, UI Translucency, Color Cursor and Variable
      Speed Automata checkboxes
- [x] No Color Quality row; keep every renderer at 32-bit, as scvk's
      `ColourDepth.cpp` does for itself. Only `-r` asking for 16 keeps 16 bits,
      for that start (2026-11-26: the saved depth is 32 otherwise, and DirectX
      7's fullscreen, which was always 16-bit, is patched to 32, verified in game
      without banding. A 16-bit fullscreen start needs a 16-bit mode Windows
      lists; without one the log warns)
- [x] Resolution dropdown listing every mode Windows reports for the display.
      A dropdown here because the list is long and differs on every PC
      (2026-11-24: every 32-bit size from 800x600, 21 on the development PC,
      which the list shows without scrolling; saved in `SimCity 4.cfg` for the
      next start)
- [x] Window mode choice: Fullscreen, Borderless, Windowed. Radio buttons like
      the stock rows are fine; it does not have to be a dropdown. The choice is
      in the window and saved (Borderless as fullscreen at the desktop's size in
      `SimCity 4.cfg`, and by name in the plugin's file). Renderers read it
      through `include/OptionsAPIScreen.h`, which scvk does (2026-11-26: a saved
      Borderless and a saved 1920x1080 window both come back at the next start
      with scvk, verified in game with sc4-graphics-options disabled, since it
      rewrites the screen after this plugin loads)
- [x] Borderless with the game's own renderers too: Legacy Hardware and Software
      start in a window covering the main monitor, made a popup as the renderer
      creates it and held in place, where they used to take an exclusive
      fullscreen at the desktop's size (2026-11-27, verified in game with both on
      a 1920x1080 desktop. A `-d` launch still starts them fullscreen)
- [x] Apply the screen size and window mode without a restart, with a renderer
      that offers `cIOptionsAPIScreenDriver` (2026-11-25: scvk, city and region
      views at every size and mode down to 800x600, verified in game). Other
      renderers keep the next start; scd3d11 could take up the same contract
- [x] The game's DirectX 7 closes at a screen wider or taller than 2048 unless a
      DirectX wrapper (a `ddraw.dll` beside the game) stands in. With it drawing
      and no wrapper, larger sizes stay listed but greyed out, picking one
      shows a notice naming dgVoodoo 2 and DxWrapper, Borderless is greyed out
      on a larger desktop, Default Settings picks fullscreen at the largest
      size that fits, and a saved Borderless past the limit becomes
      Fullscreen at that size
      (2026-11-26, verified in game at 1920x1080 fullscreen and windowed, and
      with dgVoodoo 2, which started DirectX 7 at 2560x1440 with every size
      offered. The game's Software renderer started at 2560x1440 and has no
      such limit)
- [x] Renderer choice, in this order: Vulkan, DirectX 11, Software, Legacy
      Hardware (the game's own DirectX 7). Radio buttons are fine here too. A
      renderer whose DLL is missing stays listed but greyed out, with the mod
      named in its label: "Vulkan (SCVK Not Installed)", "DirectX 11 (SCD3D11
      Not Installed)". Vulkan starts the game's OpenGL slot and DirectX 11 its
      DirectX slot. scvk takes the DirectX slot too, so that a player who
      installs nothing else gets Vulkan, so for Legacy Hardware the plugin
      claims that slot itself above every renderer, with the game's own driver.
      Renderers read the choice through `include/OptionsAPIRenderer.h`, which
      scvk does. The 2048 limit follows the chosen renderer, not only the one
      drawing (2026-11-26: built; with scvk and scd3d11 0.5.0 installed,
      Vulkan as the default, DirectX 11 and Legacy Hardware at 1920x1080 each
      drew as chosen, verified in game. With scd3d11 installed, a chosen
      Software drew with scd3d11 instead, which scd3d11 itself switches back
      to (2026-11-27); with scvk alone, Software drew and scvk stood by in
      both slots, verified in game the same day)
- [x] Default Settings applies the plugin's modern defaults (the stock window's
      already does, through `GetAutoVideoPreferences`, with 1024x768 for the
      size). Done for the sliders, the checkboxes, the screen size (the
      desktop's), the window mode (Borderless) and the renderer (the first of
      Vulkan, DirectX 11 and Legacy Hardware that can start) (2026-11-27: from
      Legacy Hardware at 1920x1080 fullscreen it chose Vulkan and Borderless at
      2560x1440, verified in game)
- [x] Changes that only take effect on the next start say so in the menu: the
      renderer and UI translucency, and the screen size and window mode when
      the renderer cannot change them live (2026-11-26, verified in game)
- [x] With neither scvk nor scd3d11 installed, a notice recommending scvk,
      shown once when the first region opens (2026-11-27, verified in game with
      Legacy Hardware drawing)
- [x] The screen size dropdown's list, at 800x600 where it scrolls, drew its
      scrollbar's background in magenta, with every renderer, and did not take
      the mouse wheel (2026-11-26: both fixed for every dropdown's list, one row
      per notch, verified in game)

### Compatibility

- [x] Launch options `-r`, `-w`, `-f` and `-d` win over the saved settings for
      that launch, and never replace them. The game wrote them into the
      preferences (`0x44EED0`) and saved the whole block (`0x44BDB0`); the
      plugin now saves the file's own screen and renderer in their place, and
      `-f` or `-r` gives an exclusive fullscreen over a saved Borderless
      (2026-11-26: `-r1280x720`, `-d:Software`, `-r -f` and `-r -w` each
      started as asked and left Borderless 2560x1440 saved, verified in game)
- [x] scvk's and scd3d11's own launch options keep winning for their launch
      once the renderer choice is in: any `-d` leaves the renderer to the game
      and the renderers for its launch, makes no Legacy Hardware claim on the
      DirectX slot, and leaves the saved screen alone (2026-11-27: with Legacy
      Hardware saved, `-d:Vulkan` drew with scvk and `-d:DirectX` with scd3d11,
      and Legacy Hardware stayed saved, as did Borderless 2560x1440 under
      `-d:DirectX`, verified in game)
- [x] Borderless with scd3d11: its window is made a popup covering the main
      monitor through a hook in `SCD3D11.dll`'s own import of `CreateWindowExA`,
      as sc4-graphics-options 1.4.1 does, where it used to take an exclusive
      fullscreen that goes black on alt-tab (2026-11-28, verified in game with
      scd3d11 0.5.0 at 2560x1440, alt-tab included)
- [ ] scd3d11 reads the window mode (`include/OptionsAPIScreen.h`) and the
      renderer (`include/OptionsAPIRenderer.h`): today it shows a dialog that it
      could not start when another renderer was chosen, and takes a chosen
      Software for a failed start, asking for its DirectX slot again. Its own
      borderless mode would then replace the plugin's hook, and its screen
      changes could take effect at once. A change for scd3d11 itself
      (2026-11-30: both written as two pull requests for scd3d11, verified in
      game with test builds: Software, DirectX 11 and Vulkan each drew as
      chosen without a problem dialog, and every size and mode change took
      effect at once. The hook now lets the popup scd3d11 makes itself pass
      unheld (4b5c48d). Checked once scd3d11 releases them)
- [x] Options saved with `-UserDir` survive a restart (2026-11-24: the game read
      `SimCity 4.cfg` before it knew the folder; the plugin reads it again while
      it loads and puts the launch options back on top, verified in game)
- [x] sc4-graphics-options, last before the release: with this plugin installed,
      none of its settings may take effect. It writes the video preferences and
      inserts `-Intro:off` in `PreFrameWorkInit`, hooks window creation for
      borderless, patches the DirectX 7 colour depth (0x887738), sets pausing
      on focus loss, and sets render properties in `PostAppInit` for
      ForceDrawOnScroll. All of it runs from its one framework hook, which the
      plugin takes out before the game runs the hooks, whether it loads before
      or after this plugin (2026-11-27: with its ini at Borderless 2560x1440,
      both orders logged it left out, `-w -r1600x900x32` started a 1600x900
      window, and `SimCity 4.cfg` stayed as saved, verified in game)
- [x] Decide whether the packages should also mark the two plugins incompatible:
      no (2026-11-27, see Decided)
- [x] Release 0.1.0 with a README for players, and a `conflicts` line on the
      sc4pac package recommending that sc4-graphics-options be uninstalled
      (2026-11-28: 0.1.0 and 0.1.1 on GitHub, 0.1.1 on the STEX as file 37751,
      and the sc4pac package `aspct:sc4-options-api` starts at 0.1.1)
- [x] The sc4pac release workflow: scvk's `.github/workflows/sc4pac.yml` with
      this package's asset id, and a `sc4pac` environment holding its own
      `SC4PAC_FORK_TOKEN` (2026-11-30: added, run by hand from the tag after the
      STEX upload. Its `last-modified: stex` stops at Simtropolis' bot check, so
      0.1.2 went in by hand through the same script with a saved STEX page,
      sebamarynissen/simtropolis-channel#593, merged 2026-11-30;
      caspervg/sc4pac-release-action#2 asks for a way past it)
- [x] Attested release builds through memo33/sc4-dll-actions, as scvk does
      (2026-11-30: `.github/workflows/attested-build.yml` added, and 0.1.2's
      draft release passes `gh attestation verify`, its zip and the DLL inside)

## Phase 2: Play options

- [x] Find the Play Options window and the preferences behind its five
      checkboxes (2026-12-04, from the binary: script `0x0A7DF315`, WinProc
      virtual table `0xAB4B64`, four bytes of `gameOptionPreferences` and one of
      `appPreferences`, in [play-options.md](play-options.md))
- [x] Decide which new play settings belong there (2026-12-04: the three
      launch options below. CPU cores and priority wait for Mod Options)
- [x] Settings for the game's own launch options, so they need no launch options
      either: skip the intro (`-Intro:off`), pause when the game loses focus
      (`-gp`) and turn off the game's own exception handling
      (`-ExceptionHandling:off`). The first two replace sc4-graphics-options'
      intro and pause settings (2026-12-04: saved in `SC4OptionsAPI
      Preferences.ini`, verified in game: the intro skipped through the command
      line, the pause at once, the crash handler off by default and read back
      from its own flag. Launch options still count for their launch)
- [x] Rebuild the menu with the same parts as Graphic Options (2026-12-04,
      verified in game, also at 800x600 windowed: the checkboxes, Accept, Cancel,
      Reset Tutorials and its warning, Credits on top of the window)

## Phase 3: Mod options and API

The design is in [mod-options.md](mod-options.md), its research in
`external-files/phase3-research/`.

- [x] Research the toolbar, the UI toolkit, existing mods' settings, the sc4pac
      channels and other games' mod menus, and settle the design with the user
      (2026-12-16)
- [ ] A Mod Options button on the options toolbar in the region and city views,
      and the cheat code `ModOptions`, both opening its window (2026-12-16: the
      button, added beside Play Options as each view builds its toolbar, and the
      cheat both open the window, verified in game in both views. An icon of its
      own follows)
- [ ] The window, as the user's sketch has it: every DLL in both Plugins
      folders listed on the left with an on/off checkbox (the game's own
      `[Admin] Enabled`, for the next start), the chosen mod's settings on the
      right, and "Options API" first with the plugin's own settings (2026-12-16:
      generated at start with both pools of rows and every kind of control, filled
      with made-up mods, verified in game: scrolling, the wheel, fields, Escape,
      shortened names and the colours. It builds in about 16 ms. 2026-12-19: the
      list shows every real DLL with its checkbox, marks and colours, mods without
      known settings below a separator, and a notice before switching off a DLL
      other mods need, verified in game. 2026-12-20: each mod's page shows its
      settings of every kind with Accept, Cancel and Default Settings, verified in
      game)
- [ ] A public GZCOM interface, `include/OptionsAPIMods.h`, through which a mod
      declares its settings and hears accepted changes, so it can apply them
      without a restart: checkboxes, radio buttons and dropdowns, sliders and
      number fields, text, flags, headings and notes
- [ ] A declaration file beside a mod's DLL, `<DLL name>.OptionsAPI.ini`, so a
      mod offers its settings without code (2026-12-17: the parser, the value
      rules, the ini line editor and the queue of changes held until shutdown are
      written and tested under both compilers, with the helper's own ini reader
      proven to read every file as the plugin does. 2026-12-20: read beside each
      DLL, ahead of a built-in entry, verified in game with test declarations)
- [ ] Values stay in each mod's own ini, edited in place. Nothing is created,
      renamed or switched back on in a Plugins folder while the game runs,
      since the game watches both folders and loads new DLLs at once (2026-12-16:
      the watcher checked in game with probe DLLs, in-place edits load nothing, a
      new file loads a switched-on DLL mid-session, a file made at shutdown loads
      nothing; under Program Files writes go to the VirtualStore unseen by it.
      2026-12-19: switches are written at Accept for running DLLs and saved when
      the game closes for the others, with backups, a write journal and recovery
      at the next start after a crash, verified in game with a write cut off
      halfway. 2026-12-20: settings are written the same way, a missing ini is
      created at the close from sc4pac's copy, verified in game on SC4AutoSave)
- [x] Built-in entries for Department of Efficiency (whose own button in the
      stock Play Options window 0.2.0 hides), SC4AutoSave, SCD3D11,
      SC4RenderServices and SC4QueryUIHooks (2026-12-20: all five written from
      each mod's source, checked against each released build, and verified in
      game with each mod reading what was written at its next start)
- [ ] A header-only helper and an example mod for mod authors
- [ ] scvk offers its VSync, LiveShadows and MaxFPS through the API (scvk's own
      work, briefed 2026-12-15)
- [ ] The headers in `include/` move to MIT; the plugin stays
      LGPL-2.1-or-later

## Decided

- Color Quality goes (2026-11-22): the new menu has no 16-bit choice and the
  game always runs at 32-bit. Every modern renderer does, scvk already forces
  it, and 16-bit only remains as a fallback when a fullscreen size is not
  listed.
- sc4-graphics-options is not marked incompatible (2026-11-27): the plugin
  leaves it out whichever loads first, nothing in the channel depends on it,
  and its package is someone else's. SC4 Options API's own package says in its
  `conflicts` line that it replaces sc4-graphics-options, which can be
  uninstalled, with `-Intro:off` and `-gp` for its intro and pause settings.
  Uninstalling is still worth it while scvk and scd3d11 read
  `SC4GraphicsOptions.ini` on their own.
- Mod Options (2026-12-15 and 16): mods keep their values in their own ini,
  not in a file of the plugin's, so a mod reads the same values with or
  without it. Every DLL gets an on/off checkbox. The plugin offers no frame
  rate or CPU settings of its own: sc4-disable-fps-limits gets a pull request
  instead, and SC4CPUOptions 1.1.0 has no ini to edit. NAM is not offered.
