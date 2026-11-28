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
GZWin controls, and the game's own UI scripts (270 of them, type `0x00000000`,
group `0x96A006B0` in `SimCity_1.dat`) use them, so a new menu can be built from
the game's own parts:

| Control | Script class | Count in stock scripts | Example |
|---|---|---|---|
| Dropdown | `GZWinCombo` (`cIGZWinCombo`) | 4 | My Sim's star sign (`0x0A243D80`), with `listelement` entries and `initselection` |
| Slider | `GZWinSlider` (`cIGZWinSlider`) | 20 | Audio Options volume (`0xCA53F06E`): `minmaxvalue=(0,1024)`, `direction=horizontal`, thumb `{46a006b0,46a006a7}` |
| Grid | `GZWinGrid` | 23 | Audio Options playlist |
| Checkbox, radio button | `GZWinBtn style=radiocheck` | 251 | Every row of Graphic Options |

A slider with `minmaxvalue=(0,10)` gives the eleven steps the plan needs.
gzcom-dll's headers, vendored in `vendor/`, declare `cIGZWinCombo` (selection
changed is command `0xE8711255`), `cIGZWinSlider`, `cIGZWinProc`,
`cRZBaseWinProc` and `cIGZUIScriptService`.

What the controls tell their notification target, as command messages (type 3)
with the control's ID as the second value, logged in game 2026-11-24:

| Control | First value | Third value |
|---|---|---|
| Button, as the pointer enters and leaves | `0x287259F9` | 1, then 0 |
| Button, pressed and let go | `0x287259F8` | 1, then 0 |
| Button with a new state, also from `ToggleOn` and `ToggleOff` | `0x287259F7` | The state |
| Button clicked | `0x287259F6` | The state |
| Slider, while dragged | `0x887113A3` | 0 |
| Slider, let go | `0x887113A4` | 0 |

A slider's message does not carry its value: the Audio Options window asks the
slider (`GetValue`, `0x4F36C2`), and so does the plugin. The slider's art
(`{46a006b0,46a006a7}`, 72 by 18) is the track with the thumb beside it.

The thumb is a position along the track from 0 to 1 (a float at `+0xE8`), which a
click or a drag sets straight from the pointer through slot `0x270` of the
slider's virtual table (`0xAE04D8`, the function at `0x9C31E7`). Only `GetValue`
rounds it to the nearest value (`0x9C312D` adds 0.5 and truncates), so with a few
values the thumb stops between them. `SetValue` (`0x9C3153`) cannot put it back
from the window procedure: it does nothing when the value is unchanged, nor while
the slider is still sending its moved message (both use the flag at `+0x10C`). The
plugin replaces that slot and rounds the position for its own sliders
(`SliderSteps.cpp`). The game moves the thumb only when the position changes, so a
drag within one step neither redraws it nor sends a message.

The thumb then slides to its step in 80 ms, easing out, through the same function
from a Windows thread timer. The modal loop (`0x9DA84F`) dispatches every message
on the thread, so the timer fires while the window is open; Windows' own timer
tick of about 16 ms makes that five or so moves. Each move tells the window the
value it now reports, the last one the step's own. Values set through `SetValue`
(opening the window, Default Settings) still jump.

A dropdown (`cGZWinCombo`, virtual table `0xAE2970`, its `cIGZWinCombo` 0xD8
bytes in at `0xAE2BE8`) sends `0xE8711255` with its ID when the selection
changes (`0x9CF071`), again without the selection, which `GetSelection` gives.
`InsertString` puts a string in front of the one at the index and appends when
the index is the count; -1 fails (`0x9CF975`). `SetSelection` only sends the
message when its second argument says so (`0x9CF8C7`). The list opens as a child
of the dropdown's parent, below it (`0x9CF3C8`), so the plugin puts its dropdown
straight on the panel, where the list has the most room; 21 sizes showed without
scrolling.

## The Graphic Options window

**Script** `0x8A7E052F` (type `0x00000000`, group `0x96A006B0`, in
`SimCity_1.dat`). Its root `0x2A57CB82` is a backdrop sized to the main window,
holding the hidden notice `0x2A57CB83` ("Resolution, UI translucency, color
quality and rendering mode changes will not take effect until the next time you
start the game.", with its own Accept `0xEA57DA6F`) and the panel `0x2A57CB84`
(495 by 435). Every row is radio buttons (`GZWinBtn style=radiocheck`) beside
text:

| Row | Control IDs |
|---|---|
| Visual Effects, Low to High | `0x6A57DA49`, `0x6A57DA4A`, `0x6A57DA4B` |
| # of Cars/Sims | `0x6A57DA4C`, `0x6A57DA4D`, `0x6A57DA4E` |
| Shadows | `0x6A57DA4F`, `0x6A57DA50`, `0x6A57DA51` |
| Building Draw Speed | `0xAB81DED5`, `0xAB81DED6`, `0xAB81DED7` |
| Texture Quality | `0x0B85CF92`, `0x2B85CF9F`, `0x2B85CFAA` |
| City Detail | `0x2AB6C373`, `0x2AB6C374`, `0x2AB6C375` |
| Clouds/Fog, Waves, UI Translucency | `0x6A57DA54`, `0x6A57DA55`, `0x6A57DA56` |
| Color Cursor, Variable Speed Automata | `0x6A57DA60`, `0x0A8B7E00` |
| Color Quality 16-bit, 32-bit | `0x2AB6C376`, `0x2AB6C377` |
| Resolution 800x600 to 1600x1200 | `0x6A57DA5A` to `0x6A57DA5D` |
| Renderer Hardware, Software | `0x6A57DA57`, `0x6A57DA58` |
| Accept, Cancel, Default Settings | `0xEA57DA59`, `0x6A57DA48`, `0xEA5E99D9` |

**WinProc** (virtual table `0xAB55F8`, 0x20 bytes, constructor `0x791360`). Slot
3 (`0x792F50`) is DoWinProcMessage: for a command (type 3) of `0x287259F6` from
one of the IDs above it calls the click handler `0x791D70`. Slot 5 (`0x791490`)
builds the window: `CreateWindowFromScript` for the script above (root ID
`0x2A57CB82`), sizes it to its parent, sets itself as the WinProc
(`cIGZWinGen::SetWinProc`), fills the controls from the preferences
(`0x78FFC0`) and points every control's notifications at the root
(`cIGZWin::SetNotificationTarget`, slot 86). The WinProc keeps the window at +4.

**Opening it.** Two command handlers build the WinProc, call slot 5 with 0, run
it modal with `0x7913A0` and release it: `0x7AFBD5` (command `0x098F4F6C`) and
`0x7F2C7A` in `0x7F1C10`. One serves the region view, where the plugin's window
was tried; the other is presumably the city view's (*unverified* which is which,
and the city view is not tried yet). `0x7913A0` does nothing when +4 is empty, so
replacing slot 5 alone takes over both.

**Running it modal** (`0x7913A0`). The game pauses two services around the loop
through the cdecl helper `0x5F91C0(isPausing, a, b, c, d)` with 0, 0, 1, 1
(services `0x46956659` and `0x66`), saves the window manager's focus, restores
the window's dragged position through the app's location saver
(`cISLWinLocationSaver`, +0x28) and gives the window focus, then calls
`cIGZWinMgr::DoModalWin`. Closing (`0x78FF40`) posts `DialogEnd` (15) with the
window and result 1 when the window is modal, then `DestroyWindow`; the location
saver (+0x18) remembers the position. Alt+F4 also ends the loop cleanly.

**UI script service** (service `0x5A356E15`, interface `0xFA3562FA`, virtual
table `0xAD5158`). `CreateWindowFromScript` (`0x94B210`) first tries a variant of
the key for the current screen size (instance `0x%.4u%.4u` from the main
window's width and height), sets the parent on the service's second interface,
runs `ExecuteScriptResource` (slot 7) and finds the root by ID in the resulting
control set (its slot 5). `ExecuteScriptString` (slot 5, `0x94BA22`) is the same
function with the interpreter reading text instead of a resource, so the plugin
replaces slot 7 to run its own instances from text and builds its windows with
the service's own `CreateWindowFromScript`. Verified in game 2026-11-22: a
window from a script in the DLL, with LF line endings, draws with the game's art.

**Lessons from the first window.** A control sends its clicks to its
notification target, which is not the root by default; left alone, a button
tells its panel and the click is lost. A `GZWinBtn` placed straight on a
`GZWinGen` needs `winflag_pbuff=yes` and `winflag_alphablend=yes`, as 74 of the 81
stock buttons placed that way have; without them the image's magenta colour key
shows, with a black strip along the lower and right edges.

**The modal loop.** The window manager (virtual table `0xAE46E8`, service
`0xA417445E`, interface `0x5A4`) runs a modal window in DoModalWin (slot 41,
`0x9DBDA3`): it sets the window's modal flag (`0x1000`) and calls `0x9DA84F`, a
Windows message loop that ends only on WM_QUIT or on the DialogEnd message whose
first value is its own window. A DialogEnd for any other window is noted (slot
62, `0x9DC56D`) and the loop goes on. DestroyWindow (slot 23, `0x9DC4AC`) puts
the work off while the manager is busy. The plugin's first window destroyed
itself from inside its Accept click, as the stock window does; once, on
reopening, its loop ended by itself two seconds in and left the window on screen
with nothing behind its buttons, and Accept on it crashed the game. The window
now only posts DialogEnd from its buttons and is destroyed once the loop has
returned, as the stock run also closes once more after its loop (`0x791462`).
Thirteen opens and closes in a row went cleanly after that change; what ended
that loop was not found (*unverified*).

## The plugin's Graphic Options window

The plugin's window (script `0x7D3E5A00`, `GraphicOptionsWindow.cpp`) keeps the
stock panel's look: six slider rows under Low, Medium and High headings, a rule,
the five checkboxes with the screen size and window mode beside them, another
rule and the renderers, then Accept, Cancel and Default Settings. A hidden notice
names the changes that take effect at the next start, as the stock one did for
its own: the renderer and UI translucency always, and the screen size and window
mode when the renderer cannot change them while the game runs. The choices are a copy of the video preferences until
Accept, which saves them, applies them through `ApplyVideoPreferences` and posts
`0x231BBF91`, as the stock window does (`0x792CE8`); that message's listeners
refresh what the preferences change, the clouds among them (`0x7B0B6D`).

**Steps.** Four sliders have eleven steps, Building Draw Speed and Texture
Quality three. The first, middle and last steps are exactly Low, Medium and
High; the steps between share out the difference to the level on either side,
in even amounts, or in even ratios for `lightingUpdateDelta`. Whole numbers
round to the nearer one and switches turn on past halfway:

| Property | Steps 0 to 10 |
|---|---|
| particleDensity | 0.25 0.3 0.35 0.4 0.45 0.5 0.6 0.7 0.8 0.9 1 |
| maxParticlesTarget | 400 560 720 880 1040 1200 1960 2720 3480 4240 5000 |
| particleLODOffset | 2 2 1 1 0 0 0 0 0 0 0 |
| effectPriorityLevel | 1 1 2 2 3 3 3 4 4 5 5 |
| useScreenShake, useScreenFlash | off for 0 to 2, then on |
| demolishModelThreshold | 24 22.8 21.6 20.4 19.2 18 16.8 15.6 14.4 13.2 12 |
| maxVehiclePct, maxPedPct | 0 0.1 0.2 0.3 0.4 0.5 0.6 0.7 0.8 0.9 1 |
| minVehicleZoom | 5 5 5 4 4 4 4 4 3 3 3 |
| minPedZoom | 5 for 0 to 7, then 4 |
| shadowQuality | 0 1 1 2 2 3 3 4 4 5 5 |
| shadowModelThreshold | 40 36.4 32.8 29.2 25.6 22 20 18 16 14 12 |
| lightingUpdateDelta | 0.2 0.152 0.115 0.0871 0.066 0.05 0.0144 0.00416 0.0012 0.000347 0.0001 |
| renderModelThreshold | 12 10.8 9.6 8.4 7.2 6 5.2 4.4 3.6 2.8 2 |

particleScale stays 2 up to Medium, then falls by 0.2 a step to 1.

The game reads `shadowQuality` (int property 12, inline at `+0x1FC` of the int
table) only against 3, 4 and 5. Below 3, occupant shadows are not set up for
models (`0x49132C`, `0x61E340`), and the shadows draw through the plainer of two
paths: 3 and up with `useSecondStage` takes `0x736BF0`, anything else `0x737870`
(`0x739342`). 4 and up sets a flag in the occupant shadow setup (`0x4913FF`), and
5 picks another matrix there (`0x491941`) and draws one more pass (`0x73C179`).
scvk's live shadows draw the casters the game sets up, and its log calls below 3
Low and below 5 Medium. Seen in game on 2026-11-26 with scvk, each step after
leaving the city and coming back, since a building's shadow is made as it loads:
0 had no tree shadows, 1 and 2 looked alike with blocky tree shadows, and 3, 4
and 5 looked much alike, 5 the best.

**Screen.** Beside the checkboxes, a Screen Size dropdown lists every size the
main display offers at 32 bits from 800x600 up (`EnumDisplaySettings`), with the
saved size and the desktop's added when the display does not list them, and three
radio buttons choose Fullscreen, Borderless or Windowed. Borderless greys the
dropdown out and takes the desktop's size. Both take effect as the window
closes when the renderer can change the screen (see below), otherwise at the
next start, which the notice then says. Accept keeps the colour depth at 32
bits. With Legacy Hardware chosen and no DirectX wrapper, sizes wider or taller
than 2048 stay listed but greyed out, picking one brings up the notice saying a
wrapper is needed, and Borderless is greyed out on a desktop past 2048 (see
"DirectX 7's largest screen" below). Default Settings then picks fullscreen at
the largest size that fits instead of Borderless.

**Renderer.** Under a second rule, four radio buttons choose Vulkan, DirectX 11,
Software or Legacy Hardware for the next start (see "Choosing the renderer"
below). One that cannot start is greyed out, its label saying why: "Vulkan (SCVK
Not Installed)", "Vulkan (No Vulkan Driver)", "DirectX 11 (SCD3D11 Not
Installed)". A label's colour is only set in the script, so each row has a second,
grey label, and the window shows one of the two. Choosing Legacy Hardware while
the screen is past its limit moves it to fullscreen at the largest size that
fits and brings up the wrapper notice; the size the window opened with only stays
on offer while the renderer is the one it opened with. Default Settings picks the
plugin's default renderer before the screen.

**Dropdown lists.** A dropdown opens its choices as a list box of its own
(`cGZWinListBox`, window table `0xAE1780`, ID `0x53430D99`, made at `0x9CF3C8`). A
list too long for the room below the dropdown shrinks to fit and turns on its
scrollbar (`0x9C900F`, slot `+0x288` at `0x9C993A`), as the screen size list does
at 800x600. Two things were wrong there, with every renderer, the stock DirectX
one too:

- The scrollbar (`cGZWinScrollbar`, table `0xAE0810`) draws the stock image
  `0x46A006B0`/`0x46A006A6`, twelve 16 px cells whose track and corners are magenta,
  into the list's own buffer, and the game showed that buffer opaque. scvk counted
  3368 magenta pixels in it, exactly the image's. The plugin replaces slot `+0x288`
  for these lists: after the game's own call it sets `WinFlag_PrivateBufferTrans`
  (`0x20000`), and the game then shows the buffer with the magenta seen through.
- Neither the list box nor its scrollbar takes the mouse wheel: the window function
  for it (message 14, from `0x99CCF0`, slot `+0x22C`) is `0x938789`, which returns
  false, in both tables. The plugin replaces it in both, for these lists only, and
  moves the first row shown by one per notch (`0x9CDC23` reads it, `0x9C8DD1` keeps
  it in range, moves the thumb and redraws). The game sends 300 per notch, not
  Windows' 120; scaled to Windows' three lines a notch moved seven rows.

Seen in game on 2026-11-26: no magenta, and one row per notch over the rows and
over the scrollbar. Every other list box and scrollbar keeps its table untouched.

The list box has one set of text colours for all its lines (`SetFontColor`, the
Mac build's names), but a line that starts with `#RRGGBB` is drawn in that colour
and shown without the code (`0x9CA4AF`, read with `#%02x%02x%02x`); `##` stands
for a `#` of its own (`0x9CA46E`). That only holds while the list is enabled, and
a disabled one leaves the code out all the same (`0x9CA5A0`). The screen size
dropdown greys its sizes that way, in its own disabled colour (150,150,150).

**Saving.** `SimCity 4.cfg` keeps each row's nearest stock level (steps 0 to 2
Low, 3 to 7 Medium, 8 to 10 High), so the game, other plugins and a game without
this one read it as before. The step itself goes in `SC4OptionsAPI
Preferences.ini` in the game's user folder (`GetUserDataDirectory`), under
`[Graphics]`. A saved step only counts while the cfg still holds its level: when
anything else changed the level, the level's own step wins. Seen in game: after
the run that crashed, the cfg held High where the file held step 0, and High was
applied.

## The screen at startup

The game's PreFrameWorkInit (`0x452360`) runs, in this order:

| Address | Step |
|---|---|
| `0x452653` | Load the preferences (slot 6 of the app's virtual table `0xA86C2C`, `0x44BC50`) |
| `0x45265A` | Read the launch options (slot 7, `0x44EED0`), `-UserDir` among them |
| `0x452CFC` | Load the plugins (`0x451260` looks for `*.dll`), so their `OnStart` runs here |
| `0x45317D` | Ask the graphics system for the screen from the preferences (`0x44CE40`) |

Then the plugins' own PreFrameWorkInit runs, and the app's start (`0x44C320`) fills
in a first start's choices and applies the levels.

`0x44CE40` takes the saved width and height as they are; only `-r` snaps a size to
a stock one (`0x44CD70`, unless `-CustomResolution:enabled`). A window larger
than the screen, or a desktop that is neither 16 nor 32 bits, becomes fullscreen.
The colour depth asked for is the saved one when it is set and fullscreen, else
the desktop's. A fullscreen size the driver does not list falls back to 16-bit
and a smaller size (see scvk's notes).

**`-UserDir`.** The load at `0x452653` comes before the game knows `-UserDir`, so
it finds no `SimCity 4.cfg` there. The game then starts from the defaults
(`0x449070`, first-time flag set), fills them in as on a first start and saves
them over the cfg in the `-UserDir` folder, so every option was lost at each
start. Seen in game on 2026-11-24: Waves accepted off came back on, and the cfg
was rewritten as the game started. The plugin reads the cfg again in `OnStart`,
at every start, once the folder is known and before `0x44CE40`: `0x44BC50` reads
the file into a fresh default copy and only copies it over the preferences when
that worked, and `0x44EED0` is run again after it, since the load replaces what
`-r`, `-w` and `-f` set and the launch options only assign values.
`GetAppPreferencesFilePath` fills in the right path at that point but returns
false all the same.

**Launch options.** `0x44EED0` writes `-r` into the size and depth (`+0xF1C` to
`+0xF24`), `-f` and then `-w` into the fullscreen flag (`+0xF17`), so `-w` wins,
and `-d` into the driver the app asks for (app `+0x65C`). The value of `-d` is
lowercased and searched for `opengl`, `soft`, `dx` and `directx`, so
`-d:Software` works. The screen setup then writes the driver `-d` named into the
driver type (`0x44CE40`: 0 Software, 1 DirectX, `0xFF` any other class), which a
start without `-d` picks its driver from (`0x44D189`): 0 and 1 ask for their
slot, and any other value asks for nothing (see "Choosing the renderer"). Once a
driver other than Software has started, the game sets it to 1 (`0x44AC30`).
SavePreferences (`0x44BDB0`, slot 17 of the app's table `0xA86AF0`, at
`0xA86B34`; nothing calls it directly) writes the whole block at quit, on Accept
and at a first start (`0x44C52C`), so a launch's screen and renderer became the
saved ones. `-r` is also snapped to a stock size
unless `-CustomResolution:enabled` is given: `0x44BA80` takes only a stock height
(600, 768, 864, 1024, 1200, 1440, 1536) with at least its stock width, and
`0x44CD70` moves anything else to the stock size of about its pixel count, so
`-r1280x720` started at 1152x864.

The plugin keeps the file's own video preferences, read between the load and
`0x44EED0`, and replaces slot 17. While the player has not chosen another screen
in the window, each save writes the file's size, fullscreen flag and driver type
over the launch's for the switches given, and puts the launch's back after
(`LaunchOptions.cpp`). The window counts a choice only when the screen or window
mode differs from the one it opened with. A first start has no file to keep, so it
saves what the launch asked for. `-f`, or `-r` at another size than the desktop's,
starts exclusive fullscreen over a saved Borderless for that start; `-w` starts a
window. Seen in game on 2026-11-26, Borderless 2560x1440 saved: `-r1280x720`,
`-d:Software`, `-r1920x1080x32 -f` and `-r1920x1080x32 -w` each started as asked,
and the cfg still held 2560x1440 fullscreen with DirectX and the plugin's file
Borderless after each.

**Colour depth.** The plugin sets the saved depth to 32 in `OnStart`, after the
`-UserDir` reload, and again on Accept (`ColourDepth.cpp`). Only a launch with
`-r` asking for 16 (`-r1920x1080x16`) keeps 16 bits, for that start: the plugin
reads the switch as the game does (`0x44F1C6`, `IsSwitchPresent('r')` then
`%ux%ux%u`), so a value the game would not take whole asks for no depth. The game
saves that 16 in `SimCity 4.cfg`, and the next start without it goes back to 32.
What each renderer makes of the depth:

| Renderer | Depth |
|---|---|
| scvk, scd3d11 | Their own choice, 32 bits |
| Software | Lists only the modes at the desktop's depth (`0x8F4270`), so 32 matches them and 16 would match none and fall back. Fullscreen changes only the size (`0x8F3340`, `DM_PELSWIDTH \| DM_PELSHEIGHT`), and it draws into a 16-bit DIB of its own whatever the screen, so it never shows more than 16 bits |
| DirectX 7 | Fullscreen always set a 16-bit display mode: its context setup (`0x8876C0`) pushes 16 at `0x887737` whatever was asked, and the context hands it to `IDirectDraw7::SetDisplayMode` when fullscreen (`0x88BFC0`). The plugin changes that push to 32, except on a 16-bit start. A window takes the desktop's depth |

So neither the stock menu's 32-bit choice nor `-r` gave a 32-bit fullscreen with
DirectX 7. sc4-graphics-options patches the same push, but the plugin keeps it
from running at all (Leaving sc4-graphics-options out, below); a push something
else changed first is logged and left alone. Seen in game on 2026-11-26, DirectX 7 fullscreen
at 1920x1080: with the patch, no 16-bit banding.

A 16-bit fullscreen start needs Windows to list a 16-bit mode at that size: the
game's fullscreen wants the exact size and depth among its renderer's modes
(`0x98E1F0`), and otherwise steps the size down until the start fails (`0x98E290`).
The DirectX 7 driver lists what DirectDraw enumerates (`0x8882F0` keeps each
mode's `dwRGBBitCount`). The development PC's Windows lists 32 bits alone, and
`-r1920x1080x16 -f` with DirectX 7 closed the game during startup without a
message. The plugin then logs a warning naming the size.

**Window modes.** `SimCity 4.cfg` has a fullscreen flag and a size, nothing for a
borderless window. The plugin saves Borderless as fullscreen at the desktop's
size, which a game without it falls back to, and its name in `SC4OptionsAPI
Preferences.ini` (`[Graphics] WindowMode`), which only counts while the cfg
still says fullscreen. sc4-graphics-options saves its borderless mode as a window
at the desktop's size, which no frame fits around. With no mode saved, or
Borderless, and no `-r`, `-f` or `-w`, the plugin takes such a window for
Borderless as it starts (`AdoptDesktopWindowAsBorderless`), and the game's next
save writes fullscreen. Found on 2026-11-28: a play folder last saved by
sc4-graphics-options opened scvk in a framed window the size of the desktop,
with the taskbar over its bottom. scvk makes its own borderless window (scvk's
notes), and a renderer learns the player's choice from the plugin while it
creates the window (next section). scd3d11 has a borderless mode too, but only
from its own `SCD3D11.ini` or launch options, so the plugin makes its window
borderless as it does the game's own (below).

The game's own renderers only know fullscreen, which takes the display's mode, and
a window with a frame. DirectX 7 makes its window with the overlapped style
`0x10CF0000` at no size, then sizes it to the frame's outer size (`0x888F50`,
`0x889139`). Software works out the framed size too, and makes a popup
(`0x90000000`) at the plain size when that is larger than the screen (`0x8E17C7`),
so a window at the desktop's size is already borderless. In a window the graphic
system then centres it in the work area, off the taskbar (`0x98B8E0`, `MoveWindow`).
Whether to start in a window is one byte, `0xBABFB4`, set by
`PreInitSetWindowedMode` (`cIGZGraphicSystem` +0xDC, `0x989E60`) and read once as
the graphic system starts (`0x990880`), which starts fullscreen anyway when the
desktop is smaller than the resolution or at another colour depth. The game sets it
from its preferences in `0x44CE40`, before the plugins' PreFrameWorkInit.

So for Legacy Hardware, Software and DirectX 11 with Borderless, the plugin asks in
its PreFrameWorkInit for a window at the main monitor's size, leaving the
preferences at fullscreen, and puts a hook in the exe's import of `CreateWindowExA`
(`0xA804E8`). scvk and scd3d11 import `CreateWindowExA` into their own DLLs, so
their windows never pass that hook; with scd3d11 loaded, a second hook goes in
`SCD3D11.dll`'s own import (`0x100A22C4` at its preferred base in 0.5.0). Both
slots are found by name in the module's import directory. The drivers' windows
(classes `GDriverClass--DirectX`, `GDriverClass--Software` and
`GDriverClass--Direct3D11`) are made as popups covering the monitor, and held
there through `WM_WINDOWPOSCHANGING` while not minimised. scvk's window is left
alone. A `-d` launch asked for no renderer, so it starts fullscreen as before.
Seen in game on 2026-11-27 on a 1920x1080 desktop: Software and DirectX 7 each
covered the screen without a frame, and DirectX 7's resize to the framed size was
held off. Again on 2026-11-28 for DirectX 7, with the slot found by name.

scd3d11 picks its presentation from the mode the game asks for (`SetVideoMode`):
an exclusive fullscreen through DXGI for a fullscreen mode, unless its own
`Borderless` setting is on, and a framed window (`WS_OVERLAPPEDWINDOW`, at
`CW_USEDEFAULT`) for a windowed one. With the plugin's window it presents into the
popup as a window, switching no display mode. sc4-graphics-options 1.4.1 does the
same for its borderless mode, matching the `GDriverClass` and `GDriverWindow`
prefixes. Seen in game on 2026-11-28 with scd3d11 0.5.0 on a 2560x1440 desktop:
its window covered the screen without a frame (style `0x96000000`), scd3d11 logged
"windowed at 2560x1440, flip model swap chain", and alt-tab left and came back
seven times without a black screen.

**DirectX 7's largest screen.** The game's DirectX 7 closes without a message at
a screen wider or taller than 2048, fullscreen or windowed, unless a DirectX
wrapper (dgVoodoo 2, DxWrapper) stands in for DirectX. sc4-graphics-options' README
gives the same limit, and scvk's DirectX comparison runs had to stay at 1920x1080
for it. A wrapper is a `ddraw.dll` beside `SimCity 4.exe`, which Windows loads
before its own, since `ddraw.dll` is not one of its known DLLs. Seen in game on
2026-11-26: with dgVoodoo 2's `DDraw.dll` and `D3DImm.dll` in `Apps`, DirectX 7
started at 2560x1440 and the window offered every size and Borderless.

Which renderer draws is only known from the driver in use. The game picks it by
class ID from three slots, and plugins take them over: scvk the OpenGL one, and the
DirectX one too so that it draws without any other setup, giving that one back to
the game's DirectX 7 when Vulkan is missing (`CreateDirectXSlotDriver`); scd3d11
the DirectX one. The plugin asks the graphic system for its driver (`GetGDriver`,
the first function of `cIGZGraphicSystem2` after cIGZUnknown's) and compares the
object's virtual table with the game's DirectX 7 driver's, `0xAC4660`: its factory
(`0x886700`) hands out the object at +0xC, which is also what it gives for
cIGZGDriver (`0x882A47`), and its constructor (`0x885F90`) puts that table there.
The answer is kept from the first time the driver is there.

The window and the saved screen go by the renderer the next start asks for, not
only the one drawing: only Legacy Hardware is held to the limit, and only without
a wrapper. In `OnStart` a saved Legacy Hardware is already known (the plugin
claims its slot as it loads, below), so a saved screen past the limit moves to
the largest size the display offers that fits, of the desktop's shape where there
is one, before `0x44CE40` hands the screen to the graphic system. A saved
Borderless counts at the desktop's size and becomes Fullscreen. In `PostAppInit`
the same check runs for the renderer this start asked for, and the result is
saved at once; that covers a first start on a larger desktop with DirectX 7 as
the default (next paragraph). A `-d` launch asked for none, so there it goes by
the renderer drawing and leaves a saved Legacy Hardware's screen to its next
start's `OnStart`; checked against the saved choice, `-d:DirectX` with scd3d11
drawing had made a saved Borderless 2560x1440 Fullscreen 1920x1080.

**First start.** With no `SimCity 4.cfg` the game starts from its defaults
(`0x449070`: first-time flag set, fullscreen 1024x768) and, once the screen is up,
saves the size the graphic system runs at (`0x44C4C9`), so a stock first start
stays at 1024x768. The plugin gives a first start Borderless, saved in its file
in `OnStart`, unless a launch option asks for a window or an exclusive
fullscreen. The desktop's size goes into the preferences right away when it is
2048 or less, which every renderer starts at. A larger one waits for
`PostAppInit`: the renderer is then known, the desktop's size goes in when it
starts at it and is saved, and a renderer that changes the screen live (scvk)
switches to it at once. Renderers only make a borderless window at the desktop's
size, so until then the window has a frame. Seen in game on 2026-11-26 with scvk
on a 2560x1440 desktop: the game opened in a 1024x768 window, switched to
borderless 2560x1440 as it came up, and saved that. The game's SavePreferences
returns nothing of its own (`0x44BDB0` ends on a Release), so its result is not
read.

## Changing the screen while the game runs

The game sets its video mode once, at startup, and has nothing that changes it
later: its canvas can leave and re-enter its video mode (`0x98D9C0`), but every
window, camera and buffer keeps the size it was made at. The plugin changes the
screen live only with a renderer that offers it, through
`include/OptionsAPIScreen.h`, which renderers copy unchanged:

- `cIOptionsAPIScreen` (class `0x4EE6E4D8`, registered with the game's COM by the
  director) answers the window mode, for a renderer creating its window.
- `cIOptionsAPIScreenDriver` (`0x83CC0C15`) is asked of the renderer's driver,
  found through the graphic system (`0xC416025C`, `cIGZGraphicSystem2`
  `GetGDriver`). Its `ApplyScreen` resizes the window and the device's buffers in
  place. scvk has it; without it, the change waits for the next start.

Accept asks for the change before its modal loop ends (`0x9DA84F`), so it waits on
a 50 ms thread timer until no modal window is open, then runs these steps:

| Step | Why |
|---|---|
| The renderer's `ApplyScreen` | The window's `WM_SIZE` tells the canvas its new area (`0x98D37B`) |
| Game resolution (`0x98E1D0` read, `0x989E30` write) | The graphic system keeps the startup resolution apart, at `0xB17AE4` |
| Clear bit 0 of `0xBAC000` | The interface's full-screen projection is worked out once (`0x98EB5C`) |
| Root window `SetArea` | As the window manager does after a drag of the frame (`0x9DABAA`) |
| Windows inside | Full-size ones follow the screen; the rest keep to the edges decided the first time they move: middle when the gaps either side differ by 1% or less, else the nearer edge |
| Each renderer (the city view's, `0xFA47B3F9`; the region view's, its `+0x168`) | `SetViewportSize`; its 2D camera (`+0xD8`: `0x7FF150`, `0x7FF2E0`, the projection copied turned to `+0x98`); its draw context's copy of the size (`+0x11C`, at `+8`); the camera control (`0x7CB9B0`, `0x7CBE40`, `0x7CC290`) and the view state (`0x7F83F0`), as a zoom does; `ForceFullRedraw` |
| The region view | Its corner (`+0x178`) moves to keep the middle, its scroll limits are worked out again (`0x7AB7C0`), and its tile layer (`+0xE0`) puts its grid back (`0x7B4A60`) and draws every tile again (`0x7B29E0`) |

What each step fixed, seen in game with scvk: resizing only the root left the
bottom panels off the screen; the renderer's 2D camera, left at the old size,
turned each strip scrolling into view upside down against the old height, which
smeared the city as it scrolled; the region view would not scroll at the new
size. Making the region view anew (`0x4E0E70` then `0x4E0D40`, as the game does
when a city closes) fixed it too, but took over four seconds with the old picture
on the screen. Resized, the region's tile layer makes a new, empty tile for each
place in its grid (`0x7B6240`, `0x7B5EF0`) but leaves them marked as drawn, so
whole tiles showed the sky behind the region until a scroll wrapped them round.

The addresses are version 641's, so the change waits for the next start in any
other version.

## Choosing the renderer

**Slots.** The graphic system starts its drivers in `0x9904D0`. It reads the
`Graphics Drivers` section of `GZGraphic2.ini`, and without one takes three
entries: `SimGLRef.dll, C4554841` (OpenGL), `SimGLSoft.dll, 7ACA35C6` (Software)
and `SimGLDx7.dll, BADB6906` (DirectX). Each class is created from the game's COM
and set up, so every slot has a driver whether it draws or not. It then starts the
class asked for through `SetDefaultDriverClassID` (`cIGZGraphicSystem2` +0x20,
which stores it 0x64 into the interface, 0x84 into the object) by looking it up
with `GetGDriverByID`. Without a class asked for it reads `Current Graphics
Driver` from that file, else DirectX. A class it has no working driver for falls
back to Software, not to another slot.

The game asks from its preferences in `0x44CE40`: a `-d` class as it is, else
driver type 0 for Software and 1 for DirectX. Any other driver type asks for
nothing, so the game never starts OpenGL by itself. This runs at `0x45317D`,
after the plugins have loaded (`0x452CFC`), and the plugins' own PreFrameWorkInit
comes after it, before any service starts, the graphic system among them. That is
where the plugin asks for the chosen renderer's class and sets the driver type to
match (`RendererChoice.cpp`), so it wins over the preferences. A `-d` launch option
keeps its own choice for its launch, and the plugin asks for nothing then. The
window posts `0x231BBF91` on Accept, which makes the app call `0x44CE40` again,
but with 0 (`0x451ED0`), which skips the driver part, so a renderer chosen there
waits for the next start.

**Claims.** The game's COM keeps one library per class, the one that claimed it at
the highest version: a claim replaces another only when its version is higher,
compared unsigned (`0x87BD51`), so a tie keeps the first. A DLL's director lists
its classes in `EnumClassObjects`, which the game calls right after
`InitializeCOM` as it loads the DLL (`0x87BDDF`), before `OnStart`. The game's own
drivers claim at version 0, scvk claims OpenGL at 1000000 and DirectX at 999999,
and scd3d11 claims DirectX at 1000000, so with both installed scd3d11 has the
DirectX slot and scvk the OpenGL one. scvk's DirectX driver hands the slot to the
game's DirectX 7 when Vulkan is missing.

| Renderer | Slot asked for | Driver type | Needs |
|---|---|---|---|
| Vulkan | OpenGL | `0xFF` | `scvk.dll` loaded and a Vulkan loader in the system folder |
| DirectX 11 | DirectX | 1 | `SCD3D11.dll` loaded |
| Software | Software | 0 | Nothing |
| Legacy Hardware | DirectX, claimed by the plugin | 1 | Version 641, whose DirectX 7 factory the plugin calls |

No renderer leaves the DirectX slot to the game, so for Legacy Hardware the plugin
claims it itself at `0xFFFFFFFF`, with the game's own factory (`0x886700`, checked
for its `PUSH 0x2E0` first) behind it. It decides that in `EnumClassObjects`,
from the saved choice: plugins load inside the game's PreFrameWorkInit once
`-UserDir` is known, so the plugin's file can be read there. A `-d` launch makes
no claim, so `-d:DirectX` gets scd3d11 or scvk as it would without the plugin,
and the saved Legacy Hardware waits for the next start. The renderers' DLLs
are looked for by their release names once every plugin is loaded, which is also
when a saved choice is checked; one that cannot start falls back to the default
for that start and stays saved. A DLL the game does not load, such as one whose
ini says `[Admin] Enabled=false` (`0x451260` reads it), counts as missing.

The choice is saved as `[Graphics] Renderer` in `SC4OptionsAPI Preferences.ini`.
With none saved, the default is the first of Vulkan, DirectX 11 and Legacy
Hardware that can start, so installing scvk later makes Vulkan the default
without any setting. Renderers learn the choice from `include/OptionsAPIRenderer.h`:
scvk stands by in its other slot, keeps a chosen Software start instead of taking
it for a failed one, and reports no setup problem for a renderer the player chose.

Seen in game on 2026-11-26, with scvk and scd3d11 0.5.0 both installed: with
nothing saved, scvk drew from the OpenGL slot; DirectX 11 chosen, scd3d11 drew
and scvk stood by; Legacy Hardware chosen, the game's DirectX 7 drew from the
DirectX slot at 1920x1080. With Software chosen, scd3d11 drew instead; with
scd3d11 moved aside, Software drew and scvk stood by in both slots (2026-11-27).
scd3d11 knows nothing of the plugin yet. Its window for Borderless comes from the
plugin (Window modes, above). It shows its own dialog that it could not start when
another renderer draws, and takes a chosen Software for the game's failed-start
fallback. Its `LeaveSoftwareMode` runs at the end of its
driver's `Init`, while the game loads every driver and so after the plugin
asked; with driver type 0 and neither a `-d` switch nor SC4GraphicsOptions'
`Driver`, it asks for the DirectX slot and sets driver type 1. scvk's own undo
already keeps a Software start the plugin reports as chosen.

The preferences' driver type reads 1 by `PostAppInit` after the plugin set it to
`0xFF` for Vulkan: the game sets it from the driver that started. Once the
graphic system is up, `0x44AC30` (called at `0x44C440` with its
cIGZGraphicSystem2 and the video preferences) reads the running driver's mode
(`GetVideoModeInfo(sGDMode&)`, the driver's `+0x100`). With `isInitialized`
(`+0x30`) set, the driver type becomes 1, the game's "hardware", for scvk,
scd3d11 and DirectX 7 alike. Without it, a driver type other than 0 shows "Could
not initialize the hardware driver. Using the software driver instead.", and the
driver type becomes 0, which is saved: the failed-start fallback that scvk and
scd3d11 undo. The Software driver leaves `isInitialized` unset and its 0 alone.
Found with a hardware write watch on the byte (2026-11-27), which caught that
one write between the plugin's PreFrameWorkInit and `PostAppInit`. The driver
that starts is decided by the class, so the 1 changes nothing for the start.

**Without a modern renderer.** With neither scvk nor scd3d11 loaded, the plugin
shows a notice once, when the first region opens (`0xCBB5BB45`), in the game's
own notification dialog (`0x78DD80`, the one sc4-dll-utilities and scvk call),
recommending scvk. `[Graphics] ModernRendererNoticeShown` in the plugin's file
keeps it from showing again. Seen in game on 2026-11-27, with both moved aside
and Legacy Hardware drawing.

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

`cISC4App` also has `ApplyVideoPreferences` and `GetAutoVideoPreferences`, which
hand the levels to the rules object and read its picks back (see below).

### Graphics Rules.sgr

`0x7CFE10` loads the rules. It creates a file parser through the GZCOM (class
`0x5CF9459A`, interface `0x1CF94583`; `nSCRes::cFileParser` in gzcom-dll's class
list, which the game also creates at `0x594CD3` and registers with its factory,
`0x681CA0`, at `0x664ADA`), fills in the machine's details, then reads
`Graphics Rules.sgr` and after it an optional `Graphics Options.sgr`, which no
stock install ships. It sets `prefsFirstTime` from the preferences' first byte.
It is the only code that names either file. Its caller, the rules object's Init
(`0x7D1890`), runs `0x7D13C0` instead when it fails, which logs "Using fallback
rules." and builds three bare rules: "standard software" and "standard hardware",
which only switch `renderCloudsAndFog`, `renderShadows`, `renderDecals` and
`useSecondStage`, and "two stages". It defines no option groups, so without the
file every menu level sets nothing.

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
which is a good starting point for the plugin's defaults. It also sets
`useVertexBuffers false`, which no stock rule touches (the game's default is
true; scvk declines the vertex buffer extension, so it changes nothing there).
The plugin keeps the game's default, as a stock install has it.

It keeps every option group as stock and drops every card rule, so it no longer
includes Video Cards.sgr. The edits in its Video Cards.sgr (a dgVoodoo entry, a
GeForce GTX 1080 and an RTX 3070 under device `0x10de`, which is NVIDIA's vendor
ID rather than the card's `0x2484`) therefore never took effect. The stock files
on that machine are kept beside the edited ones as `Graphics Rules.sgr.default`
and `Video Cards.sgr.default`.

On a modern PC the stock rules would also apply card rules the plugin leaves
out, if the reported card name matches (*unverified* which name a modern driver
reports): "Poor color cursor" gives every `Intel*` card the black and white
cursor, and "SlowSubrectDepthCopy" (`*7?00*`, aimed at the Radeon 7000 to 9200)
would also catch a Radeon RX 7600 to 7900, setting
`noPartialBackingStoreCopies true`, `dirtyRectMergeFrames 8` and the black and
white cursor.

### The rules object

The app keeps the rules in one object, `cSC4ConfigRuleManager` (GZCOM class
`0x0A1D8285`, interface `0x0A1D8284`, factory `0x7D1030`, virtual table
`0xABB34C`), and nothing but the app touches it. Its slots after QueryInterface,
AddRef and Release, named after the Mac symbols:

| Slot | Address | Name | What it does |
|---|---|---|---|
| 3 | `0x7D1890` | Init | Keeps the render properties (+0x40), gathers the machine's details (`0x7CF780`), loads the file (`0x7CFE10`) or the fallback |
| 4 | `0x7D18E0` | SetOptionsFromConfiguration | Runs the rules (`0x7D10B0`): sets each matching rule's properties and notes the level it picks per group; `-writeLog` writes `-config-log.txt` |
| 5 | `0x7D0420` | LogConfigurationToFile | Never called |
| 6 | `0x7CE870` | ApplyOptionGroupSetting(group, level) | Copies that level's properties into the render properties (`0x7CE1F0`) |
| 7 | `0x7CE8D0` | GetOptionGroupAutoSetting(group) | The level the rules picked |

The option groups sit at +0x18 as 16-byte entries: the picked level, then a
vector of 36-byte property sets indexed by level number, each three vectors of
(ID, value) pairs for bool, int and float properties. A level past the end does
nothing.

The app's startup (`0x44C320`) creates the object (`0x44C48F`, kept at app
+0x624), calls Init with the render properties and SetOptionsFromConfiguration.
On a first start (first byte of the video preferences set) it fills the
preferences from `GetAutoVideoPreferences`, replaces the size and depth with the
ones the graphic system runs at (`0x44C4C9`), writes the DayNight pick into the
preferences' first byte (on 0, off 1) and saves. Then it calls
`ApplyVideoPreferences`.

`ApplyVideoPreferences` (`0x44A1C0`) calls ApplyOptionGroupSetting for groups 0
to 10 and 15 with the saved bytes, then broadcasts message `0xC9F775BB`.
`GetAutoVideoPreferences` (`0x44A330`) reads the picks of the same groups back,
sets fullscreen, and turns ScreenSize 0 to 3 into 800x600, 1024x768, 1280x1024 or
1600x1200 and ScreenDepth 0 and 1 into 16 and 32. BuildingVarietyGroup (14) is
never applied, and DayNight (13) only at a first start.

The Graphic Options window (handler `0x791D70`) saves and calls
ApplyVideoPreferences when it applies its choices (`0x792CAB`, `0x792E1D`), and
its Default Settings fills the preferences from GetAutoVideoPreferences
(`0x792EAE`) before refreshing its controls (`0x78FFC0`).

The render properties (`cSC4RenderProperties`, virtual table `0xABB6C0`) look
names up without regard to case and return -1 for an unknown one (`0x7DE1F0`).
Their setters do not check the ID (`0x7DDE60`).

SC4 Options API replaces slots 3, 4, 6 and 7 with its own (`GraphicsRules.cpp`),
so neither `.sgr` file is opened and the levels come from built-in tables of the
stock values (`OptionGroups.cpp`).

## Other plugins in the same place

- **sc4-graphics-options** (0xC0000054, LGPL-2.1 only) sets the driver, window
  mode, resolution and colour depth from its own ini in `PreFrameWorkInit`, and
  writes them into the preferences and saves them. Both plugins writing the video
  preferences would fight, so the plugin leaves it out (next section). Its code
  cannot be copied here: 2.1-only would pin this project's license.
- **scvk** and **scd3d11** claim the OpenGL and DirectX driver slots and read
  `-r`, `-w`, `-f`, `-d` and their own switches. scvk already defers to
  sc4-graphics-options' `Driver` and `WindowMode`.
- **SC4DisableFpsLimits**, **SC4CPUOptions**: frame pacing only, no overlap
  found yet.

### Leaving sc4-graphics-options out

Everything sc4-graphics-options changes, it changes from its framework hooks, from
1.3.0 to 1.4.1: in `PreFrameWorkInit` the video preferences (saved), the
resolution and window mode it asks the graphic system for, the default driver,
pausing on focus loss, a Detours hook on window creation for its borderless mode,
DirectX 7's 16-bit push (`0x887738`) and `-Intro:off`; in `PostAppInit` the
render properties for ForceDrawOnScroll. Its director's `OnStart` only adds the
hook, and its constructor only reads its ini and starts its log. With the hook
out of the framework, it stays loaded and changes nothing.

How the game loads plugins decides when the hook can be taken out:

- The framework's start (`0x87AF13`) calls the app's `PreFrameWorkInit`
  (`cSC4App`, `0x452360`), which loads the plugins folder by folder (`0x451260`),
  then at once the hooks' `PreFrameWorkInit` (`0x87A286`).
- Each plugin goes through cGZCOM's `AddLibrary` (slot `0xAC337C`, `0x87C081`):
  the DLL is loaded, its director's `InitializeCOM` and `EnumClassObjects` run,
  then its `OnStart`, before the next file. Within the game's Plugins folder they
  came in name order on 2026-11-27, so `SC4GraphicsOptions.dll` loaded before
  `SC4OptionsAPI.dll`, and after it when the plugin was named `SC4AOptionsAPI.dll`.
- The hooks run from a copy of the list (`0x87A178`), taken while a flag at
  framework `+0xD4` makes `AddHook` and `RemoveHook` refuse. A hook taken out
  from inside another hook's `PreFrameWorkInit` still runs.

So the plugin lists the libraries in its `OnStart` (cIGZCOM's
`EnumerateLibraries`, the array version at slot 0x34, `0x87B6C4`, which adds a
reference to each), and until its own `PreFrameWorkInit` it puts its function
in the `AddLibrary` slot to check each plugin loaded after it.
sc4-graphics-options is the library whose DLL's version resource gives
`SC4GraphicsOptions.dll` as its original file name. Its director's
`QueryInterface` for cIGZFrameWorkHooks (`0x03FA40BF`) gives the object it added
to the framework, and `RemoveHook` takes it out (`GraphicsOptionsGuard.cpp`).

The director ID would identify it too, but asking for it is not safe.
`GetDirectorID` is slot 13 of every one of the game's own directors, and
gzcom-dll put it there only in September 2026 (`bf7a0e5`). Plugins built before
have `AddDirector` in slot 13 and `GetDirectorID` after their destructor, at 17.
Calling slot 13 of SC4AutoSave's director closed the game as it loaded
(2026-11-27). `QueryInterface`, slot 0, is the same in every director.

Seen in game on 2026-11-27, with sc4-graphics-options 1.3.0 set to Borderless at
2560x1440 and no intro: loaded before the plugin and after it, it was logged as
left out each time. `-w -r1600x900x32 -CustomResolution:enabled` started a
1600x900 window, a start without them kept the saved Borderless, and `SimCity
4.cfg` was not written. Its log held only its header.
