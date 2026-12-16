# Vendored third-party sources

Every file in this directory is a copy from an upstream project, with its
original copyright and license notice intact and unmodified. All are
**LGPL-2.1-or-later**, matching SC4 Options API's own license.

Nothing here is SC4 Options API's own work. Do not edit these files in place.
See [Updating](#updating) below.

## Why these files exist

SimCity 4 loads DLL plugins through its GZCOM plugin system. The interfaces the
game hands a plugin (its framework, its application object, its preferences and
its render properties) are an ABI contract with the game's binary: the vtable
order and the structure layouts are fixed by `SimCity 4.exe`, not by us. These
headers are the reverse-engineered description of that contract.

The compiled code here is deliberately tiny: three `.cpp` files that do COM
registration, string handling and a base window procedure. Everything else is
interface declaration.

## Provenance

### gzcom-dll (54 files)

<https://github.com/SC4SDK/gzcom-dll> (formerly `nsgomez/gzcom-dll`) · Copyright (C) 2016 Nelson Gomez,
(C) 2024 memo, (C) 2024-2026 Nicholas Hayes, and contributors ·
LGPL-2.1-or-later · copied at `74a527c` (2026-11-14). The first 29 files came
at `4116330` by way of scvk's vendored copy and were re-copied at `634ca71`
when the window headers were added. At `74a527c` every file was checked
against upstream again, and only `cRZBaseWinProc` had changed: it now takes
its reference count from `cRZUnknown`, which was added with it.
`cIGZCOMLibrary.h` came at `74a527c` too, later, to find another plugin
among the libraries the game has loaded.
The text, text edit, spinner, scrollbar, message filter and cheat code
manager headers came at `74a527c` as well, for the Mod Options window, each
checked slot by slot against the 641 game first.

| Path | Role |
|---|---|
| `include/cIGZUnknown.h` | COM base interface |
| `include/cIGZCOM.h`, `include/cIGZCOMDirector.h`, `include/cIGZCOMLibrary.h` | COM registration, and the libraries the game has loaded |
| `include/cRZCOMDllDirector.h`, `src/cRZCOMDllDirector.cpp` | DLL entry point and class-object registration |
| `include/cIGZFrameWork.h`, `include/cIGZFrameWorkHooks.h` | Game lifecycle hooks |
| `include/cIGZApp.h`, `include/cISC4App.h` | The game's application object, which owns the preferences and the render properties |
| `include/cIGZCmdLine.h` | The game's launch options |
| `include/SC4Preferences.h`, the twelve `include/SC4*Preferences*.h` it includes, and `include/SC4Point.h` | The game's saved preferences, among them the video preferences the options menu edits |
| `include/cISC4RenderProperties.h` | The property store Graphics Rules.sgr fills |
| `include/cIGZString.h`, `include/cRZBaseString.h`, `src/cRZBaseString.cpp` | Game-compatible string type |
| `include/cRZAutoRefCount.h` | Scoped refcount helper |
| `include/GZCLSIDDefs.h` | Well-known class IDs |
| `include/cIGZWin.h`, `include/cIGZWinGen.h`, `include/cIGZWinMgr.h`, `include/cIGZWinProc.h`, `include/cGZMessage.h` | The game's windows, their manager and the messages they send |
| `include/cIGZWinBtn.h`, `include/cIGZWinSlider.h`, `include/cIGZWinCombo.h` | Buttons, checkboxes, sliders and dropdowns |
| `include/cIGZWinText.h`, `include/cIGZWinTextEdit.h`, `include/cIGZWinSpinner.h`, `include/cIGZWinScrollbar.h` | Labels, text fields, number arrows and scrollbars |
| `include/cIGZWinMessageFilter.h` | A filter a window asks first, which catches the mouse wheel |
| `include/cIGZCheatCodeManager.h` | The game's cheat codes |
| `include/cIGZMessage2.h`, `include/cIGZMessage2Standard.h`, `include/cIGZMessageServer2.h`, `include/cIGZMessageTarget2.h` | The game's message server, which hears that the preferences changed, and the targets it tells when a region opens |
| `include/cRZBaseWinProc.h`, `src/cRZBaseWinProc.cpp` | Base window procedure |
| `include/cRZUnknown.h` | Reference count that deletes its object when the last reference goes, which the base window procedure uses |
| `include/cIGZUIScriptService.h`, `include/cGZPersistResourceKey.h` | Building windows from the game's UI scripts |

## Build integration

Add `vendor/include` to the compiler's include path and compile the three
files in `vendor/src`. They include their headers through `../include/`, so the
layout has to stay as it is.

## Updating

Re-copy from upstream rather than patching in place, and re-check two things:

1. Every file still carries an intact LGPL notice **including** the "or (at your
   option) any later version" clause. A file that is 2.1-only would pin SC4
   Options API's relicensing options. sc4-graphics-options, for one, is
   2.1-only, so none of its code is taken here.
2. The interfaces still match what SC4 expects. A change in method order
   upstream is a silent ABI break: the game will call the wrong function rather
   than fail to load.

If a vendored file ever *does* need modifying, LGPL §2(a) requires the changed
file carry prominent notice of the change and its date. Prefer adding a wrapper
in SC4 Options API's own sources instead.
