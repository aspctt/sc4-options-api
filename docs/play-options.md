# How SimCity 4 handles its Play Options

What is known so far about the stock Play Options window, the preferences behind it
and the launch options the plugin's own Play Options will replace. Addresses refer
to `SimCity 4.exe` version 641. Anything marked *unverified* comes from reading the
binary only and still needs a run in game.

## The window

**Script** `0x0A7DF315` (type `0x00000000`, group `0x96A006B0`, in
`SimCity_1.dat`). Its root `0x2A57DB82` is a backdrop sized to the main window,
holding the panel `0x2A57DB84` (403 by 286) and the hidden Reset Tutorials warning
`0x2A57DC83` ("This will reinstate the tutorial cities in Maxisland and delete any
cities in those locations.", with its own Accept and Cancel). Each row is a
checkbox (`GZWinBtn style=radiocheck`) under an On heading, beside its text:

| Row | Control ID | Preference | In `SC4Preferences` |
|---|---|---|---|
| Auto Go To Disaster | `0x4A7F19F2` | `gameOptionPreferences` byte 0 | `+0xF08` |
| Edge Scrolling | `0x4A7F19F3` | `gameOptionPreferences` byte 1 | `+0xF09` |
| Auto Edge Reconciliation | `0x4A7F19F4` | `appPreferences` byte `0x48` | `+0x4EC` |
| Urgent Advice Dialogs | `0x4A7F19F5` | `gameOptionPreferences` byte 3 | `+0xF0B` |
| Expanded Tooltips | `0x4A7F19F6` | `gameOptionPreferences` byte 2 | `+0xF0A` |

The other controls: Reset Tutorials `0xEA5E99D9`, Credits `0x0A57DA65`, Accept
`0xEA57DA59`, Cancel `0x6A57DA48`, and the warning's Accept `0xEA57DB7F` and
Cancel `0xEA57DB7E`. The window reads the preferences through the global
`0xB43CD8`, the same `SC4Preferences` (`cISC4App::GetPreferences`) that holds the
video preferences at `+0xF0C`, so all five are saved in `SimCity 4.cfg`. gzcom-dll
names none of the five fields yet.

**WinProc** (virtual table `0xAB4B64`, 0x10 bytes, constructor `0x76AB30`), laid
out like the Graphic Options one. Slot 3 (`0x76B540`) is DoWinProcMessage, which
hands a click from any of the IDs above to `0x76B110`. Slot 5 (`0x76AC30`, which
Ghidra misses and starts at `0x76AC60` instead) builds the window: it looks its
argument up in a one-entry table at `0xAB4B54` (0 to script `0x0A7DF315`, root
`0x2A57DB82`), creates it, sizes it to its parent, hides the warning, shows the
panel and ticks each checkbox from its byte. The WinProc keeps the window at +4.

**Opening it.** The same two command handlers that open Graphic Options make the
WinProc, call slot 5 with 0, run it with `0x76AB50` and release it: `0x7AFCB9` and
`0x7F2C39`. Unlike Graphic Options' `0x7913A0`, `0x76AB50` reads the window at +4
without checking it first, so replacing slot 5 alone would crash the game. The
plugin has to replace `0x76AB50` too, with a jump, or the two calls to it.

**Accept** writes each checkbox's state to its byte, then posts `0x231BBF91`
through the message server (`0xB43CCC`), as Graphic Options does, calls
`cISC4App::SavePreferences` (slot `0x44` of the app at `0xB43C94`) and closes the
window (`0x76AAB0`). Nothing else is applied by the window itself; whatever reads
the five bytes reads them live or on that message (*unverified* which).

**Reset Tutorials** shows the warning in the panel's place; its Accept posts
command `0xAC3B3FA6` through `0x5F98F0` and closes the window. The button's
tooltip says it only works in the region view, and the build checks `0xB43CEC`
before setting it up (*unverified*: presumably the open city, null in the region
view). **Credits** runs `0x76A060`, `0x76A2C0` and `0x769F70` (*unverified* what
each does).

## Launch options

The plugin's Play Options replace three launch options, so that like the graphics
they need no launch options either.

**`-Intro:off`.** When the region screen is built (`0x4E1060`, in the virtual
table at `0xA92F38`), the game asks the command line for `intro`. With the value
`off` it builds `0x7BE4E0` straight away (`0x4E0CB0`); otherwise it builds the
intro video screen first (`0x79CED0`, through `0x4E0C20`). This happens long
after the plugins load, so the plugin can add `-Intro:off` to the command line
through `cIGZCmdLine::InsertArgument` when the player chose to skip it.

**`-gp`.** There is no `gp` anywhere in the exe: the command line parser
(`0x44EED0`) takes the one-letter switch `g` and checks that its value starts
with `p` or `P` (`0x44F3DC`). It then sets
`appPreferences.enableFullGamePauseOnAppFocusLoss` (`SC4Preferences +0x4A4`) to 1.
Every time the preferences are
applied (`0x44CE40`, at startup and on `0x231BBF91`), the app passes that byte to
`cISC4App::EnableFullGamePauseOnAppFocusLoss`, whose implementation (`0x449320`)
writes it back to the preferences and to the app's own flag (`+0x5C4`). The
plugin can call that public method itself, and the change applies at once. The
preferences' constructor (`0x449070`) starts it at 0; *unverified* whether
`SimCity 4.cfg` keeps it, which would make one start with `-gp` stick.

**`-ExceptionHandling:off`.** The same parser (`0x44EF7C`) reads
`ExceptionHandling`: `off` or `disabled` calls `0x91DF5C(false)` on the app's
`+0x1E8`, `on` or `enabled` calls it with true, and `verbose` turns it on with
more. `0x91DF5C` installs the game's own unhandled exception filter (`0x91DF10`)
through `SetUnhandledExceptionFilter`, keeping the previous one at `+0x128`, or
puts the previous one back. The app's constructor (`0x44ACD0`) already turns it
on (`0x44B356`), before any plugin loads, and the parser only calls it when the
switch is given. So the plugin can turn the handler off with the same call at any
point, whether `0x44EED0` runs before or after it, and leaves it alone when the
player gave the switch. `0x44EED0` is slot 7 of the table the app keeps at `+0`
(`0xA86C2C`); the app's `cIGZApp` is at `+0x2C` (`0xA86A68`), whose
PreFrameWorkInit (`0x452360`) loads the plugins (`0x452CFC`). *Unverified* which
interface the one at `+0` is, and so when the parser runs.

**What the game's crash handler does** (`0x920415`, read from the code, *unverified*
in game). It puts the previous filter back, writes a "SimCity Exception Report" with
the exception's code, address, registers and time, and a "SimCity Exception Minidump"
through DbgHelp's `MiniDumpWriteDump`, presumably into the `Exception Reports` folder
it lists beside `Plugins` and `Regions`. With a debugger attached (`IsDebuggerPresent`)
it hands the crash on; otherwise it ends the game with `TerminateProcess`, so the window
just disappears. The exe also names EA's "Exception Report Uploader.exe". With the
handler off, Windows takes the crash: Event Viewer logs it with the faulting module,
and Windows Error Reporting can keep a dump.

## The plugin's Play Options window

The plugin's window (script `0x5C2B7700`, `PlayOptionsWindow.cpp`) is laid out like
its Graphic Options window: the stock five checkboxes, a rule, Skip Intro Videos, Pause
When Unfocused and Use OS' Crash Handler, another rule, then Reset Tutorials, Credits,
Accept and Cancel. Before anything is saved, the intro videos are skipped, the pause is
off and Use OS' Crash Handler is ticked, which turns the game's own handler off, since
Windows names the DLL a crash happened in. It replaces slot 5 of the stock WinProc and
jumps over `0x76AB50`,
so both openers run it. Accept writes the stock five to their bytes, saves the other
three under `[Play]` in `SC4OptionsAPI Preferences.ini`, applies the pause and the
crash handler, saves the preferences and posts `0x231BBF91`. Reset Tutorials is greyed
out while a city is open, and its warning's Accept posts `0xAC3B3FA6` and closes
without saving, as the stock window does. Credits builds and runs the game's own
credits WinProc on top of the window.

At startup (`PlayOptions.cpp`, in OnStart) the plugin adds `-Intro:off` to the command
line through `cIGZCmdLine::InsertArgument`, which the game then reads as it builds the
region screen (verified 2026-12-04). The pause goes through
`cISC4App::EnableFullGamePauseOnAppFocusLoss`, which takes effect at once. The crash
handler is found 0x1E8 bytes into the app, 0xC before the `cISC4App` interface, once the
app's two virtual tables match 641's, and switched with `0x91DF5C`; its flag at `+0x120`
says whether it took (off, verified 2026-12-04). The choice is saved as
`UseOSCrashHandler`, the checkbox's way round. A launch with
`-Intro`, `-gp` or `-ExceptionHandling` keeps that one for its launch.
