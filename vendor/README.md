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

The compiled code here is deliberately tiny: two `.cpp` files that do COM
registration and string handling. Everything else is interface declaration.

## Provenance

### gzcom-dll (29 files)

<https://github.com/nsgomez/gzcom-dll> · Copyright (C) 2016 Nelson Gomez,
(C) 2024 memo, and contributors · LGPL-2.1-or-later · copied at `4116330`
(2026-10-05), by way of scvk's vendored copy, which is byte-identical to
upstream for every file listed here

| Path | Role |
|---|---|
| `include/cIGZUnknown.h` | COM base interface |
| `include/cIGZCOM.h`, `include/cIGZCOMDirector.h` | COM registration |
| `include/cRZCOMDllDirector.h`, `src/cRZCOMDllDirector.cpp` | DLL entry point and class-object registration |
| `include/cIGZFrameWork.h`, `include/cIGZFrameWorkHooks.h` | Game lifecycle hooks |
| `include/cIGZApp.h`, `include/cISC4App.h` | The game's application object, which owns the preferences and the render properties |
| `include/cIGZCmdLine.h` | The game's launch options |
| `include/SC4Preferences.h` and the twelve `include/SC4*Preferences*.h` it includes | The game's saved preferences, among them the video preferences the options menu edits |
| `include/cISC4RenderProperties.h` | The property store Graphics Rules.sgr fills |
| `include/cIGZString.h`, `include/cRZBaseString.h`, `src/cRZBaseString.cpp` | Game-compatible string type |
| `include/cRZAutoRefCount.h` | Scoped refcount helper |
| `include/GZCLSIDDefs.h` | Well-known class IDs |

## Build integration

Add `vendor/include` to the compiler's include path and compile the two files
in `vendor/src`. They include their headers through `../include/`, so the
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
