# How SimCity 4 handles its graphics options

What is known so far about the stock options, where their values come from and
what the game's UI toolkit offers for replacing the menu. Addresses refer to
`SimCity 4.exe` version 641. Anything marked *unverified* comes from reading the
binary only and still needs a run in game.

## The menus as they are

The options toolbar sits under the `...` button at the top right of the region
and city views. Going by their icons, its last three buttons open Graphic Options
(monitor), Audio Options (speaker) and Play Options (gears).

**Graphic Options**

| Row | Control | Values |
|---|---|---|
| Visual Effects | Radio buttons | Low, Medium, High |
| # of Cars/Sims | Radio buttons | Low, Medium, High |
| Shadows | Radio buttons | Low, Medium, High |
| Building Draw Speed | Radio buttons | Low, Medium, High |
| Texture Quality | Radio buttons | Low, Medium, High |
| City Detail | Radio buttons | Low, Medium, High |
| Clouds/Fog, Waves, UI Translucency, Color Cursor, Variable Speed Automata | Checkboxes | On, Off |
| Color Quality | Radio buttons | 16-bit, 32-bit |
| Resolution | Radio buttons | 800x600, 1024x768, 1280x1024, 1600x1200 |
| Renderer | Radio buttons | Hardware, Software |

Buttons: Accept, Cancel, Default Settings.

**Play Options**: checkboxes for Auto Go To Disaster, Edge Scrolling, Auto Edge
Reconciliation, Urgent Advice Dialogs and Expanded Tooltips, then Reset
Tutorials and Credits, then Accept and Cancel.

**Audio Options**: Music and Sound checkboxes, each with a volume slider, a
playlist list box with a checkbox per track, Preview and Stop, Custom Tunes,
Accept and Cancel.

## Controls the UI toolkit has

The Mac build's debug symbols (sc4-ghidra-symbols, `SimCity4.gdt`) name these
GZWin controls, so a new menu can be built from the game's own parts:

| Control | Classes | Seen in game |
|---|---|---|
| Dropdown | `cIGZWinCombo`, `cGZWinCombo` (`InsertString`, `SetSelection`, `GetSelection`, `RemoveAllStrings`) | Not yet located in a stock menu |
| Slider | `cIGZWinSlider`, `cGZWinCtrlMgr::CreateSlider` | Audio Options volume |
| List box | `cIGZWinListBox`, `cGZWinListBox` | Audio Options playlist |

The same archive names `cSC4AudioPreferencesWinProc`, so each options window is
probably driven by a WinProc class. The graphics one has no symbol there yet.

## Where the values come from

### Saved preferences

The menu edits `SC4VideoPreferences`, which sits at `+0xF0C` in `SC4Preferences`
(`cISC4App::GetPreferences`) and is saved in `SimCity 4.cfg`:

| Offset | Field | Menu row |
|---|---|---|
| 0x0 | first-time flag, passed to the rules as `prefsFirstTime` (0x7CFFE2) | none |
| 0x1 | visualEffects | Visual Effects |
| 0x2 | carsAnsSims | # of Cars/Sims |
| 0x3 | shadows | Shadows |
| 0x4 | textureQuality | Texture Quality |
| 0x5 | bAtmosphericEffects | Clouds/Fog |
| 0x6 | bWaterEffects | Waves |
| 0x7 | driverType | Renderer (0 Software, 1 hardware) |
| 0x8 | cursorType | Color Cursor |
| 0x9 | bTranslucency | UI Translucency |
| 0xA | cityDetail | City Detail |
| 0xB | bFullScreen | none (`-f`, `-w`) |
| 0xC | variableSpeedAutomata | Variable Speed Automata |
| 0x10, 0x14, 0x18 | width, height, bitDepth | Resolution, Color Quality |
| 0x1C | buildingLoaderSpeedGroup | Building Draw Speed |

Measured in game (2026-11-22, edited rules set to High): the levels are saved
with the rules' own numbers, 1 Low, 2 Medium and 3 High, the switches as 0 and
1, and the cursor as 1 for colour (`CursorColor`). `driverType` was 1 with scvk
drawing.

`cISC4App` also has `ApplyVideoPreferences` and `GetAutoVideoPreferences`. The
second probably reruns the rules for Default Settings (*unverified*).

### Graphics Rules.sgr

`0x7CFE10` loads the rules. It creates the game's config rule manager through
the GZCOM (class `0x5CF9459A`, interface `0x1CF94583`; `cSC4ConfigRuleManager`
in the Mac symbols), fills in the machine's details, then reads
`Graphics Rules.sgr` and after it an optional `Graphics Options.sgr`, which no
stock install ships. It sets `prefsFirstTime` from the preferences' first byte.
Its caller (`0x7D1890`) runs `0x7D13C0` instead when it fails, which is probably
a built-in fallback (*unverified*).

`Video Cards.sgr` is never named in the executable. Only the last line of
Graphics Rules.sgr pulls it in (`sinclude`), to turn PCI IDs into card names for
the `cardIdentity` checks, and its newest entries are GeForce4 and Radeon 9700
era cards.

The file sets **render properties**, the store behind `cISC4RenderProperties`
(registered by `0x7E3210`, IDs are indexes into its bool, int and float tables).
The store held 38 bool, 24 int and 15 float properties in game, under the
names the rules use, lowercased (`usesecondstage`, `texbindmaxfree`). Its
`*PropertyIDFromName` lookups take those names. Each menu row is an
`optionGroup` in the file, whose levels set properties:

| Menu row | Group | Low | Medium | High |
|---|---|---|---|---|
| Visual Effects | VisualEffects (0) | particleDensity 0.25, particleScale 2.0, maxParticlesTarget 400, particleLODOffset 2, effectPriorityLevel 1, useScreenShake false, useScreenFlash false, demolishModelThreshold 24 | 0.5, 2.0, 1200, 0, 3, true, true, 18 | 1, 1, 5000, 0, 5, true, true, 12 |
| # of Cars/Sims | CarsSims (1) | maxVehiclePct 0.0, maxPedPct 0.0, minVehicleZoom 5, minPedZoom 5 | 0.5, 0.5, 4, 5 | 1, 1, 3, 4 |
| Shadows | Shadows (2) | shadowQuality 0, shadowModelThreshold 40, lightingUpdateDelta 0.2 | 3, 22, 0.05 | 5, 12, 1e-4 |
| Texture Quality | TextureQuality (3) | modelLODOffset 2 | 1 | 0 |
| City Detail | CityDetail (9) | renderModelThreshold 12 | 6 | 2 |
| Building Draw Speed | BuildingLoaderSpeedGroup (15) | buildingLoaderSpeed 0 | 1 | 2 |
| none | BuildingVarietyGroup (14) | buildingVariety 0 | 1 | 2 |

particleDamping is 0.0 at every level. Low on Cars/Sims and Shadows is really
off: Maxis commented out their Low level ("Sadly, we have no off").

The on and off groups:

| Menu row | Group | On | Off |
|---|---|---|---|
| Clouds/Fog | CloudsFog (4) | renderCloudsAndFog true | false |
| Waves | Waves (5) | renderWaterEffects true | false |
| UI Translucency | Translucency (8) | preferOpaque false | true |
| Color Cursor | Cursor (7) | cursorType 3 | cursorType 1 |

Driver (6), VariableSpeedAutomata (10), ScreenSize (11), ScreenDepth (12) and
DayNight (13) are set by rules but have no group of properties in the file.
Levels are numbered Off 0, On 1, Low 1, Medium 2, High 3.

Properties set by rules alone, never by the menu:

| Property | Stock "Standard hardware" | Fast modern card in practice |
|---|---|---|
| useSecondStage | false | true ("Two stages") |
| texBindMaxFree | 4 | 8 ("Lotsa vidmem") |
| dirtyRectMergeFrames | 6 | 2 ("Fast card") |
| TextureBits | 32 | 32 |
| soundDetail | 0 to 2 by CPU speed | 2 |
| noPartialBackingStoreCopies, NoAddSigned | Old Radeon and Rage only | off |
| forceSoftwareDriver | Kyro, 3D Labs, under 16 MB of video memory, no backing store | off |

Properties no rule sets keep the game's built-in defaults. In game these were
`rendermodelthresholdscroll` 40, `particlesizethreshold` 300,
`particleeffectslod` 5, `opaqueuialphavalue` 0.55, `splattexturescale` 50,
`stringtexturecachesize` 1024, `depthoffset` 2, `lodoffset` 0 and the four
`backingstoremaxzoom*` at 5, with every `render*` and `drawlot*` switch on and
every `force*` and debug switch off.

Because no modern card matches the "Fast card" list, a stock install starts on
Low or Medium with 800x600 or 1024x768 at 16-bit, and players fix it by
editing these files by hand. The edited copy on the development machine sets
High everywhere, `useSecondStage true`, `texBindMaxFree 8`,
`dirtyRectMergeFrames 2`, `soundDetail 2`, DayNight and BuildingVariety on High,
which is a good starting point for the plugin's defaults.

## Other plugins in the same place

- **sc4-graphics-options** (0xC0000054, LGPL-2.1 only) sets the driver, window
  mode, resolution and colour depth from its own ini in `PreFrameWorkInit`, and
  writes them into the preferences. Both plugins writing the video preferences
  would fight, so one has to defer to the other. Its code cannot be copied here:
  2.1-only would pin this project's license.
- **scvk** and **scd3d11** claim the OpenGL and DirectX driver slots and read
  `-r`, `-w`, `-f`, `-d` and their own switches. scvk already defers to
  sc4-graphics-options' `Driver` and `WindowMode`.
- **SC4DisableFpsLimits**, **SC4CPUOptions**: frame pacing only, no overlap
  found yet.
