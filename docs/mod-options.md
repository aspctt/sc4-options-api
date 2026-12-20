# Mod Options, its API and the compatibility layer

The design for Phase 3 of SC4 Options API: a Mod Options window reached from a new button on the
options toolbar in the region and city views, a public GZCOM API that DLL mods use to declare
settings and hear changes, and a compatibility layer for mods that know nothing of it. Written
2026-12-16 against the 0.2.0 source; addresses refer to `SimCity 4.exe` 641. The research in
`external-files/phase3-research/` is cited by file and section (`controls.md` 1.3), mod sources by
file and line. *Unverified* marks what was read in code and never run. Three alternative drafts
and a review of the merged one are in `external-files/phase3-research/design/`; G1 to G28 cite that
review's gaps (`critique.md`).

## 0. The design in brief

- **One model of a setting, written as text.** A mod's settings are a *declaration* in an ini-like
  format: shipped as `<DLL name>.OptionsAPI.ini` by a mod without code, handed to `RegisterMod` by
  a mod with code, compiled into our DLL for the compatibility set. One parser, one validator. The
  binary interface is three methods and a callback; growth goes into the text.
- **The mod's own ini is the only store** (decision 1), written in place on Accept; the mod hears
  its changes at most once each time the window closes, and only once the values are on disk. A
  header-only helper binds its variables.
- **Nothing is created, renamed or deleted in a Plugins folder while the game runs**, and the ini
  the game's loader reads for a DLL it has not loaded is not written then either. Both wait until
  PostAppShutdown, after the game stopped its folder watchers (`existing-mods-check.md`, "The
  important miss").
- **Version 1 is what the first set needs:** Heading, Note, Checkbox, Choice, Number, Text and
  Flags. Buttons, run-time states, `NextCity`, key bindings and other file places come later
  without a break (2.2).

## 1. Choices made

Three drafts were weighed: one written for mod authors, one for a long-lived ABI and one for
players and safe files. The mod-author draft is the base. Where they, or the review, disagreed:

| Question | Taken | Why |
|---|---|---|
| Code API shape | Declaration text through `RegisterMod`, not a struct per setting; no `GetValue` | One parser for code, file and built-in entries; a new field never touches the ABI; `BuildDeclaration()` gives a mod its file for free; the mod's own reader stays the truth |
| Run-time states | Not in version 1; `SetSettingState` waits for `cIOptionsAPIMods2` (`0xB2798B87`) | No first-set mod needs one: scvk's override is a `LaunchSwitch`, and its rows are `NextStart` when it does not draw (10). A second interface later costs nothing now (3.2 rule 3) |
| Radio or dropdown | One `Choice` kind with a `Style` hint | Value, check, default and event are identical; the window must be free to fall back when radio buttons do not fit |
| Buttons | Later. `Kind=Button` is an unknown kind to a level-1 plugin, shown read-only; code buttons come with `cIOptionsAPIMods2` | No first-set consumer; close-as-Cancel, greying and an event type are not worth version 1. `menu-precedents.md` 17 rule 8 (no mod code while the window is open) still binds them |
| Flags; numbers with names | Both in version 1 | DoE's own window offered `AbandonedZones` and `AbandonedReasons` as nine checkboxes (decision 2, G2); scvk's and SCD3D11's `MaxFPS` need `screen` and `off` beside any number |
| `NextCity` | Enum value 2 reserved, read as `NextStart` | No known mod reads at city load (`menu-precedents.md` 20) |
| Resource carrier `RCDATA OPTIONSAPI` | Open question 1 | The drafts disagreed, and decision 8 names a file |
| Where an ini may be | Beside the DLL in version 1; `Folder=UserData` later, with `MinimumLevel=2` | Decision 1 says "by default"; every mod studied keeps its ini there (`existing-mods.md` 5) |
| File creation while running | Never; held to PostAppShutdown, no check-then-create | Decision 8, and any gap between our copy of the game's `Enabled` rule and the game's loads a DLL mid-session |
| Writing the loader's ini of a DLL not loaded | Held to PostAppShutdown; a loaded DLL's ini is written at Accept | The loader reruns on the watcher thread at any name change (DoE creates `told.txt` during play), skips loaded DLLs and reads the others' `[Admin] Enabled`, so it could read half a line (G7) |
| Switching a mod back on | A held `Enabled=true` in the file, never a deletion; no `Created.ini` | A file we made may hold settings since (G9); a mod that cannot run on a bare `[Admin]` file says `FileRequired` |
| Torn writes; crash recovery; AbortiveQuit | A journal before each in-place write, restored from `.previous` at the next OnStart; queued items applied at the next OnStart except any `Enabled=true` the loader may have passed; AbortiveQuit writes nothing, not even a flush | The loader may have passed that DLL, and once the watchers run any name change loads it; nothing shows the watchers are stopped on the AbortiveQuit path |
| A key someone else changed while the window was open | Left as written, reported | Silently overwriting a mod's own write is worse |
| Byte order mark; stray lines | The mark kept, never added or removed; stray lines reported, writes go on | Removing the mark can make the game honour an old `Enabled=false` it ignored; the edit does not make stray lines worse |
| Encoding | UTF-8 only; non-ASCII Text refused in a file that does not already hold UTF-8; no `Encoding` field | Every first-set ini is ASCII; code-page conversion has no user yet |
| Unknown mod version | Values read-only with a note | Reading never hurts, and "no settings" hides what the mod runs with |
| List marks | Words, plus three pooled name labels per row (normal, grey for a mod off or not running, red for one whose page has a problem), coloured in the script; the selected mod gets the list's highlight bar, not a colour | Script `forecolor` is what 0.2.0's own windows use; run-time colour (`cIGZWinText` slot `0x20`) stays *unverified* (G21). Grey reads as inactive as the game greys out what is off; red is kept for what needs attention (proposed to the user 2026-12-16) |
| Keyboard | Mouse and wheel only in version 1; Enter and Space answered by the root; only fields, arrows, sliders and dropdowns take the focus | List keys need focus handling that the invisible buttons fight (G20); a stray Enter must never end the loop (G19) |
| LogLevel | At once between levels that log; from `off` at the next start | Opening the log from `off` creates `SC4OptionsAPI.log` in a Plugins folder (`Logger.cpp`, `LogOpen`) |
| scvk's keys; SCD3D11 `MaxFPS` | `VSync=true`, `LiveShadows=false`; `MaxFPS` not greyed while VSync is on | `scvk-brief.md` part 1, which the scvk session follows; a number applies either way (`scd3d11/Settings.h:35`), only `screen` gives no limit with VSync |
| Department of Efficiency | Every setting its own window offered, plus the three `Mode` keys and the master keys; matched by file name and a list of known builds' SHA-256; keys added where missing, as its window does | Decision 2 (G1 to G3); no version resource, and its strict parsers make an unknown build's meanings the risk (G4) |
| Launch switches in the helper | The game's own split arguments (`cIGZCmdLine::argc`, `argv`); only the switch match copied, then tested | Identical splitting by construction; `argc` and `argv` sit before the class's overloaded names, so MinGW lays them out as MSVC does (G16) |
| A second way in | The cheat code `ModOptions`, beside the toolbar button | A UI mod can hide or replace the options toolbar, and a city tutorial filters its clicks (user, 2026-12-16) |
| A file that cannot be written | Advise moving the mod or fixing the folder's permissions, never running as administrator | An elevated run writes the real file and ignores the VirtualStore twin (`channel-sweep.md` 7) |
| Review: `[LotDemolition]` re-read "on every SimNewDay" | Partly wrong: every tenth game day | `Plugin.cpp:1333` calls `LotWatchTick` only when `simDays_ % 10 == 0`; the monthly pass (`:1429`) and PostCityInit (`:418`) read it too. The note says "within ten game days" |
| Review G8: "every DLL before ours has already read its ini" | Only those that read in their constructor or `OnStart` | SC4AutoSave reads in PostAppInit (`existing-mods.md` 7), so a recovered SC4AutoSave.ini counts at once |
| Review G1: `BlockedByKey` the other way round | Per-family rows that show `ReservePercent` through `WhenMissingKey` instead | Shows each family's reserve as DoE computes it (`CivicPolicy.h:492-493`), whichever keys the file holds |
| Review G9's fix: a hash in `Created.ini` | Not taken | The held `Enabled=true` removes the deletion and the record |
| Review G15's second option: re-centre the spinner | Not taken; a cap in validation | One rule, tested in `tests/`, nothing to find out in game |

## 2. The model of a setting

### 2.1 Mods and pages

A **mod** is one DLL at the top of a Plugins folder, by full path. Its page comes from the first
that exists, never merged: a **code registration** from that DLL (3), a **declaration file**
beside it (4), a **built-in entry** whose `Dll` matches its `OriginalFilename`, else its file name
(6.4); so a code mod's own file gives its page while the DLL is off. Director IDs are never used:
asking a director crashed the game once (`existing-mods.md` 6, `gzcom-services.md` 3.3).

### 2.2 Kinds in version 1

| Kind | Stores | Drawn as |
|---|---|---|
| `Heading`, `Note` | nothing | a title line; wrapped explanatory text |
| `Checkbox` | on or off, in the mod's two words | a checkbox |
| `Choice` | one value from a list | radio buttons or a dropdown |
| `Number` | a whole or decimal number in a range, optionally named words (`screen`) | slider, field and arrows, or field and arrows; with names, a dropdown of them and "Number" |
| `Text` | one line of text | a single-line edit |
| `Flags` | a set of names in one key (DoE's `AbandonedZones`) | a checkbox per name |

`Automatic` draws radio buttons for 2 to 4 options whose labels fit, else a dropdown;
`RadioButtons` and `Dropdown` are wishes the window may overrule. **Later, without a break**,
since an older plugin shows an unknown kind read-only (4.6) and a new field that changes what is
written comes with `MinimumLevel`:

| Later | How |
|---|---|
| Button | `Kind=Button`. In code: a `ButtonClicked` event through `cIOptionsAPIMods2`, run after the window closed as Cancel would close it, greyed while edits are pending. In a file: `Message=0x...`, posted through the message server after the close, heard without our header |
| Run-time states | `SetSettingState` on `cIOptionsAPIMods2`: a row greyed with a reason ("Open a city first"), or overridden with the value this start runs with |
| `NextCity` | The notice "Takes effect when a city next loads", the running value snapshotted at each PostCityInit (`menu-precedents.md` 17 rule 5) |
| Key binding | `Kind=Key`, value such as `Ctrl+Shift+F5`: an `editable=no` edit armed by a click, the key taken from the pre-key message `0x1A`, the focus back to the root after (`controls.md` 1.3, `controls-check.md`, "Missed") |
| Cross-key rules | A field naming the other key (DoE's `MinFundingPercent` not above `MaxFundingPercent`), with `MinimumLevel=2` so an older plugin shows the row read-only rather than write a pair the mod rejects |
| An ini elsewhere | `Folder=UserData`: `File` inside the game's user folder (`-UserDir`, normally `Documents\SimCity 4`), never in a Plugins folder; with `MinimumLevel=2` |
| Text in the system code page | `Encoding=ANSI` with `MinimumLevel=2`, converting for the window and back |
| Keys in the mod list | Up, Down, Page Up, Page Down, Home and End while the root has the focus; no format change |

### 2.3 Where a value lives and how it is spelled

Each storing row names `File` (a plain name in the DLL's folder, where every mod studied keeps its
ini, `existing-mods.md` 5), `Section` and `Key`, with defaults given once. Values cross as the ini
spells them, in the spellings every reader accepts (`existing-mods.md` 5, "Safe for every reader"):

| Kind | Written as | Read as |
|---|---|---|
| Checkbox | exactly `On` or `Off` (default `true`, `false`) | those, or a word in `ReadOn`, `ReadOff` |
| Choice | the value as declared | a declared value |
| Number | `-`, digits, `.` and exactly `Decimals` digits, no `+`, spaces or grouping, from a 64-bit integer scaled by 10^`Decimals` | the trimmed value as a decimal, or a named value |
| Text | the text, trimmed | the trimmed value |
| Flags | the ticked names in declaration order, joined by `Separator` without spaces; none ticked writes an empty value, which DoE reads as none (`LotWatch.h:215`) | split at `Separator`, each trimmed, empty items skipped; a set, so order and repeats do not matter |

Comparisons ignore ASCII case unless `MatchCase=yes`. `Default` is what Default Settings puts
back, and what a `Required` or `Hidden` key gets when a written file lacks it (6.2 rule 8); a
file created from the declaration holds each shown row's key at the value the page showed for
it, mostly `WhenMissing`, the player's edits in place (6.3). `WhenMissing` is what the mod uses
without the key, and what the row then shows: DoE's `Mode` keys mean `Off` when missing while its
file ships `Auto` (`CivicPolicy.h:488`). `WhenMissingKey` names another key of the same section
whose value the mod uses instead, as DoE's education and health reserves fall back to
`ReservePercent` (`CivicPolicy.h:492-493`); the row shows that key's value, read by its own rules,
and `WhenMissing` when both are missing.

### 2.4 When a change takes effect

| `Effect` | The mod | The window says |
|---|---|---|
| `NextStart` (0) | reads its file at the next start; is not told | "Takes effect at the next start" |
| `Now` (1) | applies it from its change function, or re-reads its file itself | nothing, or the `EffectNote` |
| `NextCity` (2) | reserved for a later level (2.2); a level-1 plugin reads it as `NextStart` | as `NextStart` |

`EffectNote` replaces the standard text of a `NextStart` row, and is all a `Now` row of a running
mod says (DoE's three sections each have one, 6.4). A row whose change waits for the next start
shows `*` only while the chosen value differs from the **running value**: the first read this
session (PreFrameWorkInit, or registration for code), moved on after an Accept that saved a `Now`
row of a running mod into its file; for a mod added since the start, the value the window opened
with. A `Now` row counts as `NextStart` when its mod does not run this session, and says "Takes
effect at the next start." rather than its `EffectNote`, which tells how a running mod takes the
change. Any row whose value can only be saved when the game closes (6.3) says "Takes effect at
the next start: X.ini is written when the game closes.", or "is created when the game closes."
for a file the close makes, in place of either text; a `Now` one then counts as `NextStart` too,
and its mod is not told (decision 1).

Our own `LogLevel` row's running value is the level the log runs at, not what
`SC4OptionsAPI.ini` holds by PreFrameWorkInit. A mod that read its file before our OnStart (in
its constructor or `OnStart`) runs this session on its old values after a start that applied
the queue (6.3, "After a crash"), yet its rows show the recovered values as running, without
`*`; the Options API page's sentence on the recovered changes is all that says so (a known
limit).

### 2.5 Launch overrides and relations

A row may name a **launch switch** (`LaunchSwitch=VSync`, decision 9), read once at
PreFrameWorkInit from the game's own split arguments (`cIGZCmdLine::argc` and `argv`) with the
helper's copy of the game's match, read in plan step 4 (`work/is-switch-present.md`): a switch
starts with `-`, `/` or `\`, its name is whole and ignores ASCII case, a value follows a `:`
right after the name (`IsSwitchPresent` with a value, `0x9143CB`), one pair of outer `"` or `'`
is cut from it, and a bare `-Name` is an exact match (`GetIndexOfSwitch`, `0x914001`), which the
value overload misses (`scd3d11/Settings.cpp:63-67`). A value form anywhere wins over a bare one;
the first of each wins. `-Name:` is neither. The plugin does not call the game's overloads for
declared switches: with a lone quote (`-VSync:"`) they throw a C++ exception, and the overload
without a value is also true for a value form. The value is read
by the row's kind (a Checkbox takes nothing for on, or
on, true, enabled, 1 and off, false, disabled, 0, scvk's `FLAG_ON_WORDS`). A value the row cannot
read is no override, as scvk and SCD3D11 ignore it too (`scd3d11/Settings.cpp`, `Resolve`). An
overridden row stays editable, says "This start uses -VSync:off. Your choice is saved for later
starts.", and its change is not reported.

Two relations cover DoE's dependent rows (`OptionsModel.h`, `OptionSpec.parent`).
`EnabledBy=<ID>` (that Checkbox on), `!<ID>` (off) or `<ID>:<v1>,<v2>` (that Choice holds one of
them) greys the row, keeping and saving its value; a row is also greyed while the row it names is
greyed, so chains work as DoE's `enabled()` walk does (`OptionsModel.h:169-176`).
`BlockedByKey=<key>` (repeatable, any one present) makes the row read-only while that key exists
in its section ("The file sets PowerReserve for this, so Mod Options leaves it alone."), as DoE
rejects the factor and percent spellings together (`UtilityConfig.h:263-265`).

## 3. The public API

### 3.1 `include/OptionsAPIMods.h`

```cpp
/*
 * SC4 Options API - how a DLL mod offers its settings in the Mod Options window
 *
 * Copyright (C) 2026 aspctt
 * SPDX-License-Identifier: MIT
 * (The MIT License's permission notice and warranty disclaimer follow here, in full.)
 */

#pragma once

//// Dependencies

#include "cIGZUnknown.h"
#include <stdint.h>

/**
 * How a DLL mod offers its settings in the Mod Options window. Copy this file unchanged; MIT lets
 * any mod, closed source included. Nothing here links to the plugin, so the mod runs the same
 * without it. Settings are a declaration in the text format of docs/mod-options.md (the same a
 * mod without code ships as <DLL name>.OptionsAPI.ini), each naming its place in the mod's own
 * ini. On Accept the plugin writes there in place, then calls the change function. Call the
 * plugin on the game's main thread, from PreFrameWorkInit on: earlier it may be installed and
 * still not found. Strings are UTF-8, copied during the call; a value this file does not name
 * counts as the careful default. Level 1.
 */

//// Types

/** What a call did. A mod compares with Done; an unknown value counts as Refused. */
enum class OptionsAPIResult : uint32_t
{
	Done = 0,				// done in full
	DoneWithProblems = 1,	// RegisterMod: taken, but rows were left out; the problems text says why
	Refused = 2,			// RegisterMod: unusable as a whole, so the mod runs on its ini alone
	WrongThread = 3,		// not the game's main thread; nothing changed
	Busy = 4,				// RegisterMod or UnregisterMod inside a change function; nothing changed
	InvalidArgument = 5,	// a null or too small struct, no text, or an address in no DLL or in ours
	NotFound = 6,			// UnregisterMod: nothing registered for that DLL
	Closed = 7,				// the plugin's PreAppShutdown has run; nothing changed
};

/** When a changed value takes effect, as a row's Effect says. Zero is the careful answer. */
enum class OptionsAPIEffect : uint32_t
{
	NextStart = 0,	// the mod reads its ini as the game starts, and is not told
	Now = 1,		// the mod applies the value from its change function
	NextCity = 2,	// reserved for a later level; level 1 treats it as NextStart
};

/** Why the change function is called. It ignores an event it does not know. */
enum class OptionsAPIEvent : uint32_t
{
	SettingsAccepted = 0,	// settings holds every accepted change to a Now row that is on disk and no launch switch fixes
};

/** One changed row, as a change function receives it. Valid during the call only. */
struct OptionsAPIChangedSetting
{
	char const* id;				// the row's ID in the declaration
	char const* value;			// what the ini now holds, exactly as written
	char const* previousValue;	// what it held when the window opened; null when it was missing
	OptionsAPIEffect effect;	// as declared; Now at this level
};

/** What a change function receives. Valid during the call only. */
struct OptionsAPIChanges
{
	uint32_t size;			// sizeof(OptionsAPIChanges) as the plugin built it, at least 20
	OptionsAPIEvent event;
	uint32_t count;			// at least 1

	// The first row; step by settingSize, never by sizeof, as a later plugin may add fields
	OptionsAPIChangedSetting const* settings;
	uint32_t settingSize;
};

// Hears accepted changes, at most once per mod each time the window closes, on the main thread,
// after the values are on disk and the window is gone, before the game unpauses. A row whose
// file is written only when the game closes is not reported. It must not throw. RegisterMod and
// UnregisterMod answer Busy while it runs.
typedef void (__cdecl* OptionsAPIChangeFunction)(void* context, OptionsAPIChanges const* changes);

/** What a mod hands RegisterMod. Zero it, set size, then fill in what applies. */
struct OptionsAPIRegistration
{
	uint32_t size;								// as the mod built it, at least 28; a larger one is read as far as known
	void const* moduleAddress;					// any address inside the mod's DLL, such as a static variable
	char const* declaration;					// UTF-8, NUL-terminated, copied and checked during the call
	OptionsAPIChangeFunction changeFunction;	// null when no row is Now
	void* context;								// passed back untouched; valid until UnregisterMod

	char* problems;								// optional: what was left out, a line each, NUL-terminated
	uint32_t problemsCapacity;
};

// Every field is 4 bytes in the 32-bit game, so no compiler pads these. Where pointers are wider
// the check is skipped, so 64-bit tools and tests can still include this file.
static_assert(sizeof(void*) != 4 || (sizeof(OptionsAPIChangedSetting) == 16 && sizeof(OptionsAPIChanges) == 20), "4-byte fields only");
static_assert(sizeof(void*) != 4 || sizeof(OptionsAPIRegistration) == 28, "4-byte fields only");

//// Constants

// The class SC4 Options API registers with the game's COM, and its interface. Frozen: a later
// level answers a new interface ID beside this one, never in its place.
static const uint32_t GZCLSID_cOptionsAPIMods = 0x6B557608;
static const uint32_t GZIID_cIOptionsAPIMods = 0xE90328E4;

// The level of this file: the interface below and the declaration features it documents
static const uint32_t OPTIONS_API_MODS_VERSION = 1;

//// Interfaces

// What SC4 Options API offers a mod, from PreFrameWorkInit on: RZGetFrameWork()->GetCOMObject()->
// GetClassObject(GZCLSID_cOptionsAPIMods, GZIID_cIOptionsAPIMods, &mods), released once done.
// False from PreFrameWorkInit on means the plugin is not running this session.
class cIOptionsAPIMods : public cIGZUnknown
{
public:
	/** The plugin's level, at least 1. A higher one still answers everything of level 1. */
	virtual uint32_t GetVersion(void) = 0;

	/** Gives the mod's DLL a page, replacing its earlier one and any file or built-in entry. Counts from the window's next opening. */
	virtual OptionsAPIResult RegisterMod(OptionsAPIRegistration const* registration) = 0;

	/** Takes the page away. The change function is never called after this returns. */
	virtual OptionsAPIResult UnregisterMod(void const* moduleAddress) = 0;
};
```

The two existing headers in `include/` move to MIT in the same release (decision 4); the plugin
stays LGPL-2.1-or-later. `cIGZUnknown.h` comes from gzcom-dll, which every mod has.

### 3.2 ABI rules, for this level and every later one

Measured with MSVC and GCC in all four pairings (`gzcom-services.md` 3.2 to 3.5):

1. Interfaces derive from `cIGZUnknown`: pure virtuals only, no virtual destructor, no data, no
   method name used twice, ever (MSVC orders overloads in reverse); `GetVersion` first.
2. Results are `uint32_t` or `enum class : uint32_t`; no struct returned by value. Structs cross
   by pointer, lead with `uint32_t size`, hold 4-byte fields only; new fields go at the end, zero
   meaning the old behaviour; arrays carry their stride. Strings are UTF-8, copied during the
   call; no `std` types; no memory freed by the other side.
3. A released interface is frozen. New methods (`SetSettingState`, buttons) go in
   `cIOptionsAPIMods2 : cIOptionsAPIMods`, interface ID `0xB2798B87` reserved now, answered by the
   same object beside the old one.
4. Callbacks are `__cdecl` with a `void*` context. The plugin never calls `QueryInterface` on
   anything a mod hands it, nor on any director (`gzcom-services.md` 3.3). Its object is static:
   `AddRef` and `Release` count but never delete.

### 3.3 Plugin absent, older or newer

| Situation | What happens |
|---|---|
| Not installed, switched off, or added while the game runs | `GetClassObject` is false (6.3, "Loaded while the game runs"); the helper has already read the ini |
| Loads after the mod | The class exists from PreFrameWorkInit on, whatever the order (`gzcom-services.md` 1.1, 2.5). Earlier calls are outside the contract: in `OnStart` the class is there only when ours loaded first, and the helper never asks there |
| Older than the header | It reads `min(size, its own)` of each struct. A row of an unknown kind or with `MinimumLevel` above its level shows its label alone, read-only: "Needs a newer SC4 Options API." A header `MinimumLevel` above it lists the mod among those with settings, its page saying only "These settings need a newer SC4 Options API." (4.6) |
| Newer | It answers `GZIID_cIOptionsAPIMods` forever, takes zero for what a smaller struct lacks, never moves an old field; a mod wanting `cIOptionsAPIMods2` falls back to level 1 when `QueryInterface` fails |
| Two copies of the plugin; game other than 641 | Both load, as the loader skips only a path it has already (seen in game, 2026-12-19, with a probe in both folders). The first claim at equal version wins (`gzcom-services.md` 1.1); only the first copy to start runs Mod Options (a named object per process), and each lists the other without a switch: "Another copy of SC4 Options API is installed here. Keep one: two copies change the same settings." Without 641 registrations are kept and no window shows |

### 3.4 Threads, timing and lifetime

- **Main thread only:** our `OnStart` runs inside the game's loader at state 1 on the main thread
  (`gzcom-services.md` 2.1) and records it; calls from any other thread get `WrongThread`, such as
  those of a DLL the watcher loads mid-session, whose `OnStart` runs on the watcher's thread
  (`existing-mods-check.md`). The registry loads on first use, as another mod's PreFrameWorkInit
  can run before ours. While the window is open (its modal loop runs other mods' handlers), calls
  count from the next opening.
- **Change functions** are called from a copy of the list, each with its registration's
  generation, skipped if replaced or removed since; `RegisterMod` and `UnregisterMod` answer `Busy`
  meanwhile. From our PreAppShutdown on nothing is called and every method answers `Closed`.
- **A crash in a change function** is not caught: carrying on after an access violation in another
  mod would hide a corrupted state. "Telling <mod> about 2 changes." is logged before each call.
  With "Use OS' Crash Handler" on (0.2.0's default), Windows Error Reporting shows its own crash
  box, and Event Viewer's Application log records it as Application Error, event 1000, naming the
  faulting module.

### 3.5 What a mod does at each hook

| Hook | With the helper | With the raw header |
|---|---|---|
| Constructor | Declare each setting, bound to a variable | Build the declaration text |
| `OnStart`, or wherever it reads today | `settings.Load()`, with or without the plugin | Read its ini as always |
| `PreFrameWorkInit` or later | `settings.Register()` | `GetClassObject`, `GetVersion`, `RegisterMod`, `Release` |
| Change function | The helper parses each value into its variable, then calls the row's and the mod's functions | Parse `value`, apply it |

A mod that patches code from a setting in `OnStart` declares that row `NextStart` (NeoForge's
lesson, `menu-precedents.md` 7).

### 3.6 How and when the mod hears a change

1. Accept moves the focus to the root, which commits a field through its synchronous focus-lost
   message (`controls-check.md`, "Missed"), writes every changed file that may be written now
   (6.2) and queues the rest (6.3). Once all was saved (7.5 for a failure) the window closes and
   `DoModalWin` returns.
2. Before the game is unpaused, each mod with a saved `Now` change that no switch fixes gets
   **one** call with all of them, in list order. Only values on disk are reported (decision 1): a
   row saved when the game closes is not, and says so (2.4).
3. Cancel and Escape call nobody. **Reset needs no API**: Default Settings puts the shown page's
   defaults into the controls and Accept writes them (`menu-precedents.md` 17 rule 7).

## 4. The declaration format

### 4.1 Name, place, when it is read

The DLL's name with `.dll` replaced by `.OptionsAPI.ini`, beside the DLL; the game only looks for
`<DLL name>.ini` (`existing-mods.md` 4). sc4pac moves only DLLs and `isIni` files to the root, the
latter as `X_sc4pacnew.ini` (`channel-sweep.md` 3), so `<DLL name>.OptionsAPI_sc4pacnew.ini` is
read too, never renamed; with both, the higher `Revision` wins, the unsuffixed one on a tie. Read at
PreFrameWorkInit (for the running values) and whenever the window opens; never written or renamed.

### 4.2 Syntax

An ini as modders know it, read only by the plugin: UTF-8 with or without a byte order mark, LF or
CRLF, at most 256 KiB, lines at most 4 KiB. A line is blank, a comment (`;` or `#` first after
spaces), a header `[Name]`, or `Field=Value` split at the **first** `=`, trimmed around field and
value. The value runs to the line's end: `;`, `#` and quotes in it are text, so nothing needs
escaping. Field names ignore case. Fields marked R may repeat and keep their order; any other field
given twice makes its section invalid. The first section is `[OptionsAPI]`; each further one is a
row, in display order, named by its **ID**: 1 to 64 of `A-Z a-z 0-9 . _ -`, unique ignoring case;
`OptionsAPI` is not an ID.

### 4.3 The header section `[OptionsAPI]`

| Field | Value | Meaning |
|---|---|---|
| `Format` | `1`, required | Breaking generation; a reader that does not know it skips the declaration. Raised only if old readers would misread a file, which 4.6 prevents |
| `Name` | text, at most 64 bytes | Shown in the list and on the page, and used in the page's sentences; default the DLL's name |
| `Description` | text, R, at most 600 bytes in all | Shown with no row under the pointer; a paragraph per line |
| `Dll` | file name; required in built-in entries | Matched against `OriginalFilename`, else the file name, ignoring case. A mismatch in a file beside a DLL skips the declaration |
| `MinimumVersion`, `MaximumVersion` | `a.b.c.d`; missing parts 0 in the minimum, 65535 in the maximum | Compared with the numeric `FILEVERSION`. With either given, a DLL outside the range or without a version resource gets its page read-only with a note (6.4) |
| `DllSha256` | 64 hexadecimal digits, R | The builds the declaration was checked against, for DLLs without a version resource. With it given, any other build gets its page read-only with the same note. Hashed with Windows' CNG (`BCryptCreateHash`) only for entries that ask |
| `Revision` | whole number, default 1 | Picks between two declarations of one rank |
| `MinimumLevel` | whole number, default 1 | An older plugin lists the mod among those with settings, its page showing only that it needs a newer SC4 Options API (4.6) |
| `File`, `Section`, `Effect`, `EffectNote`, `MatchCase`, `AddKey`, `Required`, `CommentsAfterValues` | as in 4.4 | Defaults for every row. `File` defaults to `<DLL name>.ini`, so a mod that hard-codes its ini's name gives it here, or a renamed DLL would send its edits to a file the mod never reads |
| `FileRequired` | `yes`, `no` (default) | The mod does not run without its file, the one its first storing row names: missing and possible to make, it adds a host row "Create <file> with the settings below" (6.3) |
| `CreateFile` | `Declaration` (default), `PacnewOnly`, `Never` | How a missing file may be made at shutdown: from `_sc4pacnew` else the declaration; only from `_sc4pacnew`; never (rows read-only) |
| `NeededBy` | text | Shown in the warning before the DLL is switched off (6.5) |

### 4.4 Row sections

| Field | Kinds | Value |
|---|---|---|
| `Kind` | all, required | `Heading`, `Note`, `Checkbox`, `Choice`, `Number`, `Text`, `Flags` |
| `Label` | all, required | at most 200 bytes; a Note's text (R, a paragraph per line) |
| `Description` | all but Note | R, at most 600 bytes in all |
| `File`, `Section`, `Key` | storing | `Key` defaults to the ID; `File` a plain name, no `\`, `/`, `:` or `..` |
| `Default` | storing, required | as the ini spells it, valid for the kind; for Flags a list of declared names, possibly empty |
| `WhenMissing` | storing | what the mod uses without the key; default `Default` |
| `WhenMissingKey` | storing | 2.3; a key of the same section |
| `Effect`, `EffectNote` | storing | `NextStart` (default), `Now`; `NextCity` and an unknown word are `NextStart` |
| `EnabledBy` | all | one condition, 2.5 |
| `BlockedByKey` | storing, R | 2.5 |
| `Indent` | all | 0 (default) to 2 steps of 12 pixels, for sub-options |
| `LaunchSwitch` | storing but Flags, R | a switch name without its dash; aliases, the first present wins |
| `Hidden` | storing | `yes`: never shown; added with its default whenever the file is written and lacks it, as `Required` |
| `Required` | storing | `yes`: added with its default whenever the file is written and lacks it (6.2 rule 8) |
| `AddKey` | storing | `no`: never added to a file, `Required` and `Hidden` keys included, nor written into one created from the declaration; a missing key makes the row read-only |
| `MatchCase` | storing | `yes`: key names, values and Flags names compare with case |
| `CommentsAfterValues` | storing | `Drop` (default), `Keep`: `Keep` when the mod's reader cuts `; note` after a value, as scvk, SCD3D11 and DoE's `[LotDemolition]` do (6.2 rule 7) |
| `MinimumLevel` | all | an older plugin shows the row's label alone, read-only (4.6) |
| `On`, `Off`; `ReadOn`, `ReadOff` | Checkbox | the words written, default `true`, `false`; comma lists of further words read. A word in both, or `On` read as off, makes the row invalid |
| `Choice` | Choice (R, 2 to 64), Number (R, 0 to 16 named values) | `<value>` or `<value>\|<label>`, split at the first `\|`; the value printable ASCII without `\|` or `,`, at most 64 bytes |
| `Flag` | Flags (R, 1 to 32) | `<name>` or `<name>\|<label>`; the name printable ASCII without spaces, `\|` or the separator, at most 64 bytes; an empty label (`KickOut\|`) keeps the name when the file holds it but shows no checkbox |
| `Separator` | Flags | one printable ASCII character other than space, `;`, `#`, `=` and `\|`; default `,` |
| `Style` | Choice, Number | `Automatic`, `RadioButtons`, `Dropdown`; `Automatic`, `Slider`, `Field` |
| `Minimum`, `Maximum` | Number, required | -2000000000 to 2000000000, as the ini spells them |
| `Step`, `Decimals` | Number | default one unit of the last decimal, drives slider and arrows, and (`Maximum` - `Minimum`) / `Step` is at most 2147483647, since the arrows hold the step index as an `int` (G15); 0 to 4, default the most digits after the point among `Minimum`, `Maximum`, `Step`, `Default` |
| `Unit` | Number | at most 24 bytes, shown after the label in brackets |
| `MaximumLength` | Text | bytes, 1 to 1024, default 260 |

### 4.5 Values the row did not expect

| The file holds | The row shows | Written |
|---|---|---|
| No key | `WhenMissing` or the `WhenMissingKey` value, what the mod runs on | Only if changed, or `Required`/`Hidden` while the file is written anyway |
| A readable value | That value | Only if changed; numbers compare by value, so `1.0` stays when `1.00` is chosen; Flags compare as sets |
| A Number outside the range | The value, "Beyond what this menu offers (1 to 120). It stays until you change it." | Only if changed, then clamped |
| A Number with more decimals than `Decimals` (`7.5` for a whole number) | The value as written, "More precise than this menu offers. It stays until you change it." | Only if changed |
| A Choice value not listed | An extra entry "Other: dracula", selected | Only if another is picked |
| A Flags name not declared | The names, read-only: "The file lists 'Parks', which this menu does not know, so Mod Options leaves it alone." | Never |
| Anything else (`60 ; note`, `True` under `MatchCase`) | `WhenMissing`, "The file holds '60 ; note', which <mod> does not read. Choose a value to fix it." | Only if changed. Picking `WhenMissing` itself is no change, as the row shows it already, so only another value fixes the line (a known limit) |

A note on the file's value shows in the description until the row is changed, and not at all
while the queue holds a value for the key, which the row then shows (6.3).

### 4.6 Errors and forward compatibility

| Problem | Result |
|---|---|
| No `[OptionsAPI]` first, `Format` missing or unknown, a header field given twice, a header line over 4 KiB, not UTF-8, over 256 KiB or 400 rows, `Dll` mismatch; a file that cannot be read | Not used; the next source down is tried, and its settings shown; a Note names the file and the first problem's line and field: "X.OptionsAPI.ini was not used: line 3, ... See SC4OptionsAPI.log.", or "X.OptionsAPI.ini could not be read (the file is in use, error 32), so it was not used." |
| Header `MinimumLevel` above the plugin's | Listed among the mods with settings, its page holding no rows, only the note "These settings need a newer SC4 Options API." |
| A row invalid: a required field missing, a field twice, a line over 4 KiB, a bad `Default`, `Minimum` above `Maximum`, too many steps, a word in both `ReadOn` and `ReadOff`, an ID or key already used (the later row goes, the first stays), a second `[OptionsAPI]`, `EnabledBy` naming a later or unknown row | That row is left out; one Note: "2 settings in X.OptionsAPI.ini were left out; see SC4OptionsAPI.log." The log, and a code mod's problems text, name line and field |
| Unknown `Kind` (`Button`, `Key`), a row's `MinimumLevel` above the plugin's; unknown field, `Style` or `Effect` word | Its `Label` alone, whatever its kind, with no control, read-only: "Needs a newer SC4 Options API." A row whose `EnabledBy` names such a row is shown so too; ignored (debug line), `Automatic`, `NextStart` |

This keeps `Format=1` for good: a later level adds fields, kinds and words, never changing the
meaning of an existing one, and a new field that changes **what is written or how it is read**
comes with `MinimumLevel`, so an older plugin shows the row read-only rather than write it
wrongly. Fields that only change the look need not. The helper adds `MinimumLevel` by itself.

### 4.7 Example: SC4AutoSave, as built into the plugin

```ini
; SC4 Options API's built-in entry for SC4AutoSave 1.2 (keys read in Settings.cpp, Load)
[OptionsAPI]
Format=1
Name=SC4AutoSave
Dll=SC4AutoSave.dll
MinimumVersion=1.2
MaximumVersion=1.2
File=SC4AutoSave.ini
Section=AutoSave
MatchCase=yes
Required=yes
FileRequired=yes
Description=Saves the city you are playing every few minutes. It reads these settings at start.

[IntervalInMinutes]
Kind=Number
Label=Save every
Unit=minutes
Minimum=1
Maximum=120
Default=15
Style=Slider

[FastSave]
Kind=Checkbox
Label=Fast save
ReadOn=1
ReadOff=0
Default=true
Description=Saves without updating the region view's picture of the city, which is quicker.

; [IgnoreTimePaused] as [FastSave], labelled "Leave out paused time";
; [LogSaveEvents] as [FastSave] with Hidden=yes
```

No `Effect` means `NextStart`, which is right: SC4AutoSave reads its file in PostAppInit with
boost, names with case, `true`, `false`, `1`, `0` only, every key required (`existing-mods.md` 5,
7). `File` is given because the mod hard-codes the name (`cGZAutoSaveDllDirector.cpp:51`). Its
author could ship this as `SC4AutoSave.OptionsAPI.ini` (without `Dll` and the range).

## 5. The helper: `include/OptionsAPIModSettings.h`

Header-only, MIT, C++17 and `<windows.h>`, compiled into the mod, so `std::string`, `std::function`
and overloads are fine: none of it crosses a DLL boundary. About 500 lines; it replaces a mod's
own settings class rather than adding to it.

### 5.1 Its public part

```cpp
namespace OptionsAPI
{
	/** One entry of a Choice, one named value of a Number or one name of Flags: as the ini spells it, and its label. */
	struct ChoiceItem
	{
		char const* value;
		char const* label;
	};

	/** One declared row. Each call returns it, so a declaration stays one statement. */
	class Setting
	{
	public:
		Setting& Description(char const* text);
		Setting& Effect(OptionsAPIEffect effect);
		Setting& EffectNote(char const* text);
		Setting& RadioButtons(void);
		Setting& Dropdown(void);
		Setting& Slider(void);
		Setting& Field(void);
		Setting& EnabledBy(char const* condition);
		Setting& LaunchSwitch(char const* name);
		Setting& Spelling(char const* onWord, char const* offWord);
		Setting& Location(char const* iniFile, char const* iniSection, char const* iniKey);
		Setting& Unit(char const* unit);
		Setting& Step(double step);
		Setting& Set(char const* field, char const* value);			// any other field of 4.4, such as Set("Required", "yes")
		Setting& OnChange(std::function<void(void)> function);		// after the variable took an accepted value
	};

	/** A mod's settings, bound to its own variables. Keep it alive as long as the DLL. */
	class ModSettings
	{
	public:
		// iniFile is beside the mod's DLL; null means <DLL name>.ini, so a mod that hard-codes its name passes it
		ModSettings(char const* name, char const* iniFile, char const* iniSection);
		ModSettings& Description(char const* text);
		ModSettings& Set(char const* field, char const* value);	// any header field of 4.3, such as NeededBy
		ModSettings& OnApplied(std::function<void(void)> function);	// once after all changes of an Accept

		void Heading(char const* label);
		void Note(char const* text);
		Setting& Checkbox(char const* key, char const* label, bool& variable, bool defaultValue);
		Setting& Choice(char const* key, char const* label, std::string& variable, char const* defaultValue, std::initializer_list<ChoiceItem> choices);
		Setting& WholeNumber(char const* key, char const* label, int32_t& variable, int32_t defaultValue, int32_t minimum, int32_t maximum);
		Setting& DecimalNumber(char const* key, char const* label, double& variable, double defaultValue, double minimum, double maximum, uint32_t decimals);
		Setting& NamedNumber(char const* key, char const* label, std::string& variable, char const* defaultValue, int32_t minimum, int32_t maximum, std::initializer_list<ChoiceItem> names);
		Setting& Text(char const* key, char const* label, std::string& variable, char const* defaultValue);
		// variable holds the ticked names in declaration order; defaultValue is a comma list of them
		Setting& Flags(char const* key, char const* label, std::vector<std::string>& variable, char const* defaultValue, std::initializer_list<ChoiceItem> names);

		/** Reads the ini and launch switches into the variables. False when the file is missing or unreadable, which leaves WhenMissing values. */
		bool Load(void);
		/** Offers the settings in Mod Options. False, changing nothing, without the plugin. */
		bool Register(void);
		/** The declaration text, to log or to ship as <DLL name>.OptionsAPI.ini for when the DLL is off. */
		std::string BuildDeclaration(void) const;
		/** What the plugin left out at the last Register, one problem per line. */
		std::string const& GetProblems(void) const;
	};
}
```

Typed methods cover what most rows need; `Set` covers every other field, so the helper never lags the format.

### 5.2 Inside, kept boring

- **The mod's DLL** comes from `GetModuleHandleExW(FROM_ADDRESS | UNCHANGED_REFCOUNT)` on an address
  in the helper, compiled into the mod; that address is also `moduleAddress`. Rows sit in a
  `std::deque` owning their strings, so a returned `Setting&` stays valid; a key with characters
  outside the ID set (`R$IncomeFactor`) gets `_` in its ID.
- **Its reader has exactly the plugin's rules** (6.2 rules 1 to 5), not `GetPrivateProfileStringW`,
  which strips quotes, loses a first-line section after a byte order mark and reads UTF-8 without
  one as ANSI (`existing-mods.md` 5), so the mod runs with the value the page shows. `tests/` runs
  both readers over the same files and fails on any difference (9, step 4).
- **Launch switches** come from the game's own split arguments: `RZGetFrameWork()->CommandLine()`,
  then `argc()` and `argv(i)` (`cIGZCmdLine` slots `0x0C` and `0x10`). The command line exists
  before any DLL loads (`gzcom-services.md` 2.1, `0x45265A`), and both slots sit before the class's
  overloaded names, so MSVC and MinGW lay them out alike (3.2 rule 1); the overloaded
  `IsSwitchPresent` is what the helper must not call from MinGW. Only the match is copied from the
  game's `IsSwitchPresent(cIGZString const&, cIGZString&, bool)` and `GetIndexOfSwitch`, read in
  step 4 (2.5); `tests/HelperSwitchTests.cpp` pins it on 42 cases, and step 9 compares the
  two readings in game.
- **The change function** is a static `__cdecl` member with the `ModSettings` as context. It steps
  through `settings` by `settingSize`, parses each value by its row's rule, stores it when it
  parses and differs, calls the row's `OnChange`, then `OnApplied` once. No exception may cross
  into the plugin's runtime (MSVC or MinGW):

```cpp
	// Called by the plugin, so nothing may leave it. The context is the ModSettings that
	// registered, passed as void* because the ABI carries no types.
	void __cdecl ModSettings::OnChanges(void* context, OptionsAPIChanges const* changes)
	{
		try
		{
			static_cast<ModSettings*>(context)->Apply(*changes);
		}
		catch (...)
		{
			// Swallowed on purpose: the next start reads the file again
		}
	}
```

- **`BuildDeclaration`** writes only what a declaration file may carry, so its text can be shipped
  as it is; when a later level adds kinds only code can use, it leaves them out (G18).

**Cost of one setting:** one statement plus the variable, against 17 lines in 3 files in
caspervg's template and 10 in 4 with null45's `IniReader`, for a value read once and invisible to
the player (`gzcom-services.md` 4.1). A declaration file costs 4 to 8 lines and no code.

### 5.3 Example mod, complete

`SC4ExampleMod.dll` with `SC4ExampleMod.ini` beside it, built with gzcom-dll and the two MIT
headers, in `examples/ExampleMod/` with an MSVC project and a MinGW build line, so CI proves the
headers compile with both.

```cpp
//// Dependencies

#include "OptionsAPIModSettings.h"
#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cRZCOMDllDirector.h>
#include <string>

namespace
{
	//// Constants

	// Drawn at random: every director ID must be unique across the installed DLLs
	constexpr uint32_t DIRECTOR_ID = 0xD8D06D71;

	//// References and state

	// What the mod runs with, kept current by the helper from SC4ExampleMod.ini and Mod Options
	bool isQuerySoundOn = true;
	std::string theme = "dark";
	int32_t intervalInMinutes = 15;

	OptionsAPI::ModSettings settings("Example Mod", "SC4ExampleMod.ini", "ExampleMod");

	//// Private functions

	// Runs after Accept on the game's thread; a mod that patched code at start would redo it here
	void ApplyQuerySound(void)
	{
	}

	//// Types

	class cExampleModDirector final : public cRZCOMDllDirector
	{
	public:
		cExampleModDirector(void)
		{
			settings.Description("Shows how a mod adds its settings to Mod Options.");
			settings.Heading("Sounds and looks");
			settings.Checkbox("QuerySound", "Play query sounds", isQuerySoundOn, true).Effect(OptionsAPIEffect::Now).OnChange(&ApplyQuerySound);
			settings.Choice("Theme", "Theme", theme, "dark", { { "dark", "Dark" }, { "light", "Light" } }).RadioButtons();
			settings.WholeNumber("IntervalInMinutes", "Run every", intervalInMinutes, 15, 1, 120).Unit("minutes").Slider();
		}

		uint32_t GetDirectorID(void) const override
		{
			return DIRECTOR_ID;
		}

		bool OnStart(cIGZCOM* com) override
		{
			// Read here with or without SC4 Options API, by the rules the window uses
			settings.Load();
			com->FrameWork()->AddHook(this);
			return true;
		}

		bool PreFrameWorkInit(void) override
		{
			// Every DLL is loaded by now; without the plugin this returns false and changes nothing
			settings.Register();
			return true;
		}
	};
}

//// Exports

cRZCOMDllDirector* RZGetCOMDllDirector(void)
{
	static cExampleModDirector director;
	return &director;
}
```

**Without the plugin:** `Load` fills the three variables from the ini (or their defaults) and
`Register` returns false. **With it:** a heading, a checkbox, two radio buttons and a slider with
field and arrows. Changing the sound and accepting calls `ApplyQuerySound` once; theme and interval
say "Takes effect at the next start". `BuildDeclaration()` gives the text to ship as
`SC4ExampleMod.OptionsAPI.ini`, so the page shows while the DLL is switched off.

## 6. The host side

### 6.1 Modules

| File | Owns |
|---|---|
| `src/ModsService.cpp/.h` | The static class object: thread check, argument checks, `Busy`, generations, copies |
| `src/ModRegistry.cpp/.h` | One page per DLL path: precedence, declarations, whether the build is known, the files a page reads, running values, the rows' own rule for the queue's merging; launch switches and calling change functions later |
| `src/Declarations.cpp/.h`, `SettingKinds.h`, `SettingValues.cpp/.h`, `IniDocument.cpp/.h` | Parser and validator of section 4 and the kinds it knows; the value rules of 2.3 and 4.5; the line editor of 6.2 on bytes in memory, with the game's own `[Admin] Enabled` reading. All pure |
| `src/SettingsPage.cpp/.h`, `SettingsSave.cpp/.h` | A page's rows and host notes from its declaration and its files' bytes, greying, Default Settings, changed and waiting rows (4.5, 7.4, 7.5); what Accept writes or queues for one file, the switch folded in (6.2, 6.3, 6.5). Both pure |
| `src/FileHash.cpp/.h` | SHA-256 through CNG, for `DllSha256` |
| `src/BuiltInDeclarations.cpp/.h` | The compatibility set and our own entry as text (6.4); the needed-by table (6.5) |
| `src/WindowsText.cpp/.h` | UTF-8 to and from UTF-16 and ANSI, the game's UTF-8 path texts, path names compared as NTFS does, Windows errors in words |
| `src/IniFiles.cpp/.h`, `WriteJournal.cpp/.h` | Reading whole files, in-place writing with backups, the journal and read back, creating, VirtualStore, the plugin's own files replaced whole; the journal's record and the torn-write decision (pure) (6.2, 6.3) |
| `src/PendingWrites.cpp/.h`, `QueueStore.cpp/.h` | The queue and its merging (pure); Pending.ini, applying it at the start and the close, recovery, LastClose.ini (6.3) |
| `src/ModSwitches.cpp/.h` | What switching a DLL writes and when, its state at the next start, the start's split (pure, 6.5) |
| `src/PluginDlls.cpp/.h`, `PluginNames.cpp/.h`, `LaunchSwitches.cpp/.h` | Both folders and the plugin's own folder from the game; both folders' DLLs, the COM library list, version resources, `[Admin] Enabled` (6.5); their names, order and facts line (pure); declared switches |
| `src/ModOptionsSession.cpp/.h` | What the director's hooks and the window share for the session: the folders, the writer and queue, what the start recovered, the DLLs the session started with |
| `src/ModOptionsScript.cpp/.h`, `ModOptionsPage.cpp/.h` | The window's UI script, generated at start from IDs and coordinates only; a page as display lines (pure) |
| `src/ModOptionsWindow.cpp/.h`, `ModOptionsButton.cpp/.h` | The window procedure; the toolbar button |
| `tests/` | The pure modules' cases, the helper's reader against the plugin's and its switch match against the game's, built with MSVC (`tools/run-tests.ps1`) and MinGW (`tools/test-mingw.sh`); `--corpus <folder>` also runs both readers over every ini in a folder |

Changed: `OptionsAPIDirector.cpp` (`AddCls` and an `EnumClassObjects` claim at version 0;
`EnumClassObjects` and OnStart both stay inert when loaded late (6.3), else OnStart records the
main thread and runs the journal and crash recovery; PreFrameWorkInit scans DLLs and declarations;
PostAppInit listens for the view messages and registers the `ModOptions` cheat code (7.1);
PreAppShutdown stops change functions; a new PostAppShutdown flushes the queue); `UIScripts`
(`MAXIMUM_SCRIPTS` 8 to 12, a parent parameter on `CreateWindowFromUIScript`, `toolbar.md` 3 step
3); `DropdownLists`, `SliderSteps` (the pool's IDs); `Logger` (`LogSetLevel`, `IsLogOpen`,
`GetLogLevel`, `GetLogLevelName`). The window script,
about 255 controls against the largest stock script's 234 (no limit was found, `controls.md` 7),
is generated into a string that lives for the process: the hook keeps scripts by address, and a
concatenated MSVC literal stops at 65535 bytes (`controls.md` 3).

**The registry** is keyed by the DLL's full path without case, found for `RegisterMod` with
`GetModuleHandleExW(FROM_ADDRESS | UNCHANGED_REFCOUNT)` and `GetModuleFileNameW`; an address in our
DLL is `InvalidArgument`; a DLL outside both Plugins folders is listed without a checkbox. Per row:
declaration, running value and, while the window is open, the pending value, never a saved one.
Our own page is a built-in entry whose change goes to `LogSetLevel`.

### 6.2 The ini line editor

Each rule is a case in `tests/`, on the research's eighteen made-up files and ten real inis
(`existing-mods.md` 5), read back by boost, mINI, IniReader, GetPrivateProfile and the game's rules.

1. **Read whole, as bytes.** Over 1 MiB, UTF-16 (`FF FE`, `FE FF` or any NUL), a read-only
   attribute, access denied or a lock make the rows read-only, each with the reason ("X.ini is
   read-only."), and the page's note says what that stops: "X.ini cannot be read (the file is in
   use, error 32), so its settings cannot be changed here." When the file is the DLL's loader
   ini, whose switch is saved in it too, one note says both, "SC4AutoSave.ini is read-only, so its
   settings cannot be changed and the mod cannot be switched here. Clear its read-only attribute
   in its Properties to change them.", and the switch's own note for it is left out (7.4); our own
   page has no switch, so its note for `SC4OptionsAPI.ini` names the settings alone. Access
   denied is known only from a refused read: no file is opened for writing to ask, as that can
   wake a mod's file watcher.
2. **A UTF-8 byte order mark is kept, never added or removed.** With a section on line 1 behind it
   the page warns "X.ini starts with a byte order mark, which some mods cannot read."
3. **Each line keeps its own ending.** A new line takes the file's first ending, LF in a file
   without one; a missing final newline stays missing unless a line is appended.
4. **Encoding.** Bytes in, UTF-8 to the window (the UI is UTF-8, `controls.md` 3). In a file that
   is not valid UTF-8 other bytes show as `?`, and a Text row holding them is read-only ("X.ini
   holds text here that is not UTF-8, so Mod Options leaves it alone."). A non-ASCII Text value
   is written only into a file that already holds UTF-8 (a byte order mark, or a valid multi-byte
   sequence); elsewhere it is refused on its row: "X.ini does not hold UTF-8 text, so only plain
   ASCII can be saved here." A file the close creates holds UTF-8 only when it is copied from an
   `_sc4pacnew` that does, so its rows say "X.ini is created from X_sc4pacnew.ini, which holds no
   UTF-8, so only plain ASCII can be saved here." or, made from the declaration, "X.ini is
   created as plain ASCII, so only plain ASCII can be saved here." The field and Accept use the
   same sentence. No code-page conversion (2.2, later).
5. **Lines** are blank, comment (`;` or `#` first after spaces), section (trimmed line `[Name]`,
   untrimmed inside the brackets), key (text before the first `=`, trimmed), or stray. Section
   and key names ignore ASCII case unless `MatchCase`, which covers section names too, as boost
   compares them with case. DoE finds its sections without case (6.4, a known limit there). The
   first exact section's first matching key is the value. A
   header matching only after trimming inside (`[ AutoSave ]`), or with text after its `]`
   (`[AutoFinance] ; note`), makes its rows read-only ("The [AutoSave] line in X.ini has spaces
   inside its brackets or text after them, so <mod> may not see that section. Mod Options leaves
   it alone."): the game ignores such text (`existing-mods.md` 4), but DoE's `HeaderName` needs
   the trimmed line to end in `]` and would not see the section at all (`IniSections.h`).
6. **The target section twice, or the target key twice in it,** makes that row read-only: readers
   disagree on which counts ("X.ini has [AutoSave] more than once, and mods disagree on which
   counts, so Mod Options leaves it alone.", or "has IntervalInMinutes more than once in
   [AutoSave]"). Other duplicates, stray lines and a byte order mark are reported on the page and
   do not stop a write: "X.ini has a line that is not a setting (line 3). It stays as it is.",
   "X.ini has lines that are not settings (line 4, line 9). They stay as they are." (five numbers
   at most, then "and 2 more"), "X.ini has a section more than once (line 12). Mod Options leaves
   the settings in it alone.", or for several sections "has sections more than once (...). Mod
   Options leaves the settings in them alone." While a file is missing its rows read sc4pac's
   copy when one loads, and the reasons of rules 5 and 6 then name the copy.
7. **Change a value in place:** the bytes from the first non-space after `=` to the line's end
   change; indentation, the key's spelling and the spaces around `=` stay. Under
   `CommentsAfterValues=Keep` a comment after the value (from its first `;` or `#`) is kept, one
   space before it, none before it for an empty value, so emptying and filling a value never
   grows the line. Under `Drop` it is dropped: that row's reader does not cut comments, so it
   already read the comment as part of the value (`existing-mods.md` 3), and dropping it repairs
   the line.
8. **A missing key** (unless `AddKey=no`) goes right after a commented-out line for it in its
   section (`;MaxFPS=0`, `; MaxFPS = 0`), else after the section's last non-blank line, where a
   block of comments right above the next header with a blank line above it belongs to that next
   section (`[A] x=1 (blank) ; about B [B]` puts the key after `x=1`); a missing section is
   appended after a blank line, never a second one of the same name. **Required and Hidden keys**
   a file lacks are added with their defaults whenever it is written for something else (unless
   `AddKey=no`), now or at the close alike, which repairs partial SC4AutoSave and Query UI Hooks
   files; a key the file holds keeps its value. **Unchanged values are never written**, by the
   row's rules (a file's `1` is a checkbox's `true`), so a mod watching its file time (DoE)
   sleeps on.
9. **Re-read just before writing.** A key that differs from what the window loaded (whether it is
   there, and its text after the row's comment rule) was changed meanwhile (Radio Station,
   TimeControl, Notepad, `channel-sweep.md` 8): it is left as written and reported,
   "<Name>: IntervalInMinutes in SC4AutoSave.ini was changed by another program while Mod Options
   was open, so it was left as that program wrote it."; every other edit applies to the file as it
   is now. A `Required` or `Hidden` key that program removed is put back at its default by rule 8
   when the file is written, and the notice says so instead: "<Name>: IntervalInMinutes in
   SC4AutoSave.ini was removed by another program while Mod Options was open, so its default, 15,
   was put back." This check runs at Accept only: a queued edit is written at the close even if
   another program changed its key since (a known limit). Then **check the new text** by parsing
   it again: every edited key reads back as intended by its row's rules (kind, range, names), the
   switch by the game's rule, and no other line differs, or nothing is written (AMF's rule,
   `menu-precedents.md` 13): "The change did not read back as intended, so X.ini was left as it
   was." ("is not created with it" for a file the close would create). A file that appeared or
   went since the window opened is refused whole, as the page showed another: "X.ini was removed
   while Mod Options was open. Open Mod Options again to see it as it is now." ("appeared").
10. **Backups** in `<user folder>\SC4OptionsAPI\Backups\<Game|User>\`, which no watcher sees:
    `X.original.ini` before the first edit ever, `X.previous.ini` before every write, each through
    a temporary file and a rename in that folder. **No backup, no write** (G13): when the backup
    cannot be made (access denied, a full disk), the file is not touched and the row says "Not
    saved: the backup could not be made (<reason>)."
11. **Write in place:** record the write in the journal (6.3), then `CreateFileW(OPEN_EXISTING,
    GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ)`, write from offset 0, `SetEndOfFile`,
    `FlushFileBuffers`, `GetFinalPathNameByHandleW` (6.3), close; never a temporary file and a
    rename, which the watcher hears. Then read back; on a mismatch the old bytes go back the same
    way and the file is "not saved"; on a match the journal entry goes.
12. **Who else reads.** All writes run on the main thread from the Accept click, where DoE's own
    re-reads also run, so no main-thread reader sees half a file. The game's loader on the watcher
    thread reads only the loader ini of DLLs it has not loaded, and those are never written while
    the game runs (6.3).

### 6.3 Missing files, the watcher, the queue and recovery

The game reruns its DLL loader on any file name change at the top of either Plugins folder, on the
watcher's thread: it skips DLLs already loaded, reads `[Admin] Enabled` again for the others and
loads every one it now allows. In-place writes do not wake it (`existing-mods-check.md`: watchers
started in PreAppInit `0x453240`, stopped in the app's PreAppShutdown `0x4498C0`, loader
`0x451260`). Seen in game on 2026-12-16 with the probe DLLs in `tools/watcher-probe/`: an
`Enabled=true` written in place, a file grown in place and one shrunk in place loaded nothing; a
new file created 6 seconds later loaded the switched-on probe within 6 ms, on another thread, at
framework state 7; and a file created in PostAppShutdown, with a second probe switched on in
place, loaded nothing in the 3 seconds after. Other mods change names there during play (DoE creates
`DepartmentEfficiency.told.txt` beside its DLL, `Plugin.cpp:251`), so the loader may run at any
moment. Hence two holds: nothing is created, renamed or deleted in a Plugins folder while the game
runs, and the **loader ini** (`<path without its last extension>.ini`) of a DLL the game has not
loaded, which the loader could read half-written and load that DLL from (G7), is not written then
either. Both go to the queue.

| A missing `X.ini` with | The page | At PostAppShutdown |
|---|---|---|
| A usable `X_sc4pacnew.ini` (one the editor loads, without a byte order mark hiding a loader ini's `[Admin]`), `CreateFile` not `Never` | "X.ini is missing, so X runs without its settings. sc4pac installed X_sc4pacnew.ini; your changes create X.ini from it when the game closes." Values from it, editable | Copied from the current `_sc4pacnew`, never renamed, so sc4pac's uninstall and repair keep working (`channel-sweep.md` 3); edits and required keys applied; `CREATE_NEW`. A copy gone by then: made from the declaration's keys under `CreateFile=Declaration`, else from the mod's switch alone when the item holds one, its settings changes dropped (6.5), else the item is dropped. A copy there that cannot give the file (over 1 MiB, UTF-16 or NUL bytes, and for an item with the mod's switch anything of 6.5) goes the same way, but an item with neither the switch nor the declaration's keys waits for it. A row with `AddKey=no`, editable while the copy holds its key, is left out of a file made from the declaration's keys and said: "The change to Fixed in [Main] of X.ini was dropped: X_sc4pacnew.ini, which it was to be created from, was gone, so X.ini is created without Fixed, and X does not want it added." |
| No usable copy, `CreateFile=Declaration` | "X.ini does not exist yet. Your changes create it when the game closes." Values at `WhenMissing`, or a copy's that loads but cannot be used; a row with `AddKey=no` read-only, as the declaration's keys leave it out whatever such a copy holds: "X.ini is created without Fixed, and X does not want it added, so Mod Options leaves it alone." Nor do such a copy's own lines (a section twice, an unusual header, a key a row gives way to) make a row read-only, as the file is not made from them | `; Created by SC4 Options API`, then each section with the key of every row that is not `Hidden` and may add its key, at the value the page showed, the player's edits in place, then the `Required` and `Hidden` keys still missing at their defaults, so the file changes nothing but the player's edits |
| `PacnewOnly` without a usable copy, or `Never` | "X.ini is missing, and X needs the one it ships with. Reinstall X to get it back." Rows read-only: "X.ini is missing." | Nothing, but a switch (6.5) |

A file is created only when the player changed a row, ticked the host row "Create X.ini with
the settings below" of a `FileRequired` page, which repairs a never-renamed sc4pac install
(SC4AutoSave shows an error box at every start without its file, `channel-sweep.md` 4), or
switched the mod off (6.5). The host row comes first on such a page while the file is missing and
can be made, described "X does not run without X.ini. Ticked, Accept creates it when the game
closes, from sc4pac's copy when there is one."; it is read-only without a session, for a build
the declaration does not know, and while the queue cannot be saved. Ticking it and unticking it
are both changes: unticked, it takes back a creation an earlier Accept asked for. A mod that is
not loaded and shows rows kept in its loader ini gets a host Note: "X is not running, so changes
to it are saved when the game closes."; its other files are written at Accept as any mod's.
**Rows saved at shutdown** show `*` while they differ from the running value, and "Takes effect at
the next start: X.ini is written when the game closes." ("is created" for a file the close
makes); their mods are not told (2.4, decision 1).

**The queue** is `<user folder>\SC4OptionsAPI\Pending.ini`, outside both Plugins folders, rewritten
at each Accept through a temporary file and `MoveFileExW(MOVEFILE_REPLACE_EXISTING |
MOVEFILE_WRITE_THROUGH)`; no watcher sees that folder. It is the one place chosen values wait
outside a mod's own ini (decision 1), and it holds values, not copies of files: one item per target
file, with the DLL it belongs to, its source when the file is to be created (`_sc4pacnew`, the
declaration, or a switch's edit alone, 6.5), its edits as section, key and value with the row's
`MatchCase` and comment rule, the declaration's keys for a creation, and its Required and Hidden
keys, added only where the file lacks them. A file that does not exist yet holds, for merging,
what the page shows for it: the `_sc4pacnew` value when the copy loads, else `WhenMissing`.

- **Merging** (G10, pure, tested): a new edit replaces an earlier one of the same key; an edit back
  to what the file holds removes it, at Accept by the rules of the row that made it (a file's `1`
  holds a checkbox's `true`) and the switch by the game's rule; an item left without edits goes,
  and so does a creation whose only edit was `Enabled=false` once that mod is switched back on.
  Off then on, on then off, and a later opening undoing an earlier Accept all end where the player
  left them. The page shows every file as it will be after the queue.
- **Each opening** puts an item an earlier session left, its edits, created keys and required
  keys alike, under the rules of the rows it names (their spelling of section and key,
  `MatchCase`, comment rule and spelling of the value), as the declaration may have changed since,
  so the page shows what the close writes and the close writes each key where the mod reads it;
  the next Accept that saves the queue saves the item so.
- **PostAppShutdown** applies it: the app's own PreAppShutdown, which runs after every
  PreAppShutdown hook, has stopped both watchers (`gzcom-services.md` 2.1). Each item is checked
  first, in this order (G11): its DLL gone drops it with a log line; a target file that exists
  now (the player renamed `X_sc4pacnew.ini`, as sc4pac's notes ask) is edited in place, whatever
  the creation source was; one to be edited in place that is gone since Accept (the loader ini
  of a DLL that does not run) is made again from the mod's switch alone when the item holds it,
  any settings changes beside it dropped (6.5), else dropped with a log line; a creation whose
  source is gone, or whose `_sc4pacnew` copy cannot give the file (for an item with the mod's
  switch anything of 6.5, for any other a copy no try can read as it is: over 1 MiB, UTF-16 or
  NUL bytes), is built from the declaration's keys when the item kept them
  (`CreateFile=Declaration`), else from its switch alone when it holds one, any settings changes
  beside it dropped (6.5), else dropped with a log line, or for a copy that is there, kept
  queued for it; a creation from the edits writes the switch alone, never a partial settings
  file, and one without a switch is dropped; any other creation is built from its source as it
  is now. Settings changes a file of the switch alone leaves out leave Pending.ini first: it is
  saved without them before the file is created, so neither a crash nor a Pending.ini that
  cannot be saved afterwards brings them back to be written into the bare file at the next
  start. When that save fails, nothing is created this time and the item stays queued whole:
  "X.ini was not created this time, as Pending.ini could not be saved first: <reason>." An item
  that kept the declaration's keys (`CreateFile=Declaration`) never has a key added that the mod
  does not want added: those keys and its `Required` and `Hidden` keys name every key it may add,
  so an edit of any other key (a row with `AddKey=no`, saved from a copy that held it) is left
  out of a file made from the declaration's keys, and dropped from one that lacks the key, each
  with a sentence ("The change to Fixed in [Main] of X.ini was dropped: X.ini has no Fixed, and X
  does not want it added."), so a Pending.ini that lags behind such a file never adds it later
  either. Writes follow 6.2, but a key someone changed since Accept is not checked for (6.2 rule
  9). A failed item stays queued and is reported at the next start.
- **AbortiveQuit** writes nothing: nothing shows the watchers are stopped on that path.
- **What the close found** that the player must hear (a dropped item, a write that went to the
  VirtualStore, a problem) is kept in `<user folder>\SC4OptionsAPI\LastClose.ini` for the next
  start's Options API page, which reads and deletes it.
- **A Pending.ini that cannot be read now** (in use, access denied) stays where it is and the
  session keeps the queue read-only: nothing is switched or queued until the next start reads
  it, as a change waiting in it could undo the player's. Every checkbox is greyed, and every row
  whose save waits for the close (a missing file, or the loader ini of a DLL that does not run)
  is read-only: "Pending.ini could not be read at this start, so changes that wait for the game
  to close cannot be kept until the next start. The Options API page says why." Files written at
  Accept are not held back. One that is not a queue this plugin wrote is set aside as
  `Pending.unreadable.ini`.
- **Whatever remains queued after a session** is tried at the next start, after a crash as
  after a close whose writes failed, under the start's rule below.

**Torn writes** (G6). Before every in-place write and every creation,
`<user folder>\SC4OptionsAPI\Writing.ini` records the target and the length and SHA-256 of the
bytes meant for it, written through a temporary file as above; the record goes once the read-back
matched, and a queued item leaves the queue only then. A record found at the next OnStart means
the process died mid-write: a target holding the intended bytes is kept; an edited file is put
back from its `.previous` backup, in place, and the Options API page says "X.ini was being saved
when the game stopped. SC4 Options API put back the version from before."; a creation is written
again in place from its item, still queued, under the same record. Both recovery writes first copy
what the file holds to `Backups\<Game|User>\X.torn.ini`. A creation's file that is not the start
of the bytes built again from its item, or is longer than the record says, was put there since
(the player renamed `X_sc4pacnew.ini` over it, say): it is kept, the record goes, and the queued
change is made in it in place, the item whole, as the file there takes its settings changes as
any file does. Other bytes count as its start too, whatever became of the copy since: those the
close builds for the whole item; for an item with the mod's switch, the file of its switch
alone; for one that was to be made from the copy and kept the declaration's keys, the file those
make; and NUL bytes alone, no longer than the record, which a power cut leaves and the editor
refuses. A copy back by now then makes it whole from the copy, rather than leaving a bare or
partial start for the item's changes to be written into. A creation still made from the switch
alone is made whole as the close made it, without an `Enabled=true` the start holds back (below),
once Pending.ini holds its item reduced to the switch, as at the close. A Pending.ini that cannot
be saved then keeps the record for the next start, as does a target that cannot be read now (in
use, access denied). One limit is known: a crash right after Pending.ini is saved with an item
reduced to its switch, before the report naming the settings changes it dropped is kept
(`LastClose.ini`) or shown (the page at the start), loses that sentence, and the next start makes
the file of the switch alone without saying so, though nothing dropped comes back. Three more
are known, each needing a crash or a file changed during play, and none bringing back a dropped
change: a torn creation whose first bytes landed and whose tail is NUL counts as another file,
so its switch is retried in place at every start and close, which the editor refuses; a key the
mod does not want added (`AddKey=no`) is guarded at the close only for items that kept the
declaration's keys, not for an in-place item whose file lost the key since Accept, nor after a
switch saved outside its settings (an unknown build) emptied a queued creation's keys; and a
Pending.ini that cannot be saved after such a key was left out says the drop twice, at the close
and at the next start. While
`Writing.ini` holds a record,
nothing else is written, neither at Accept nor at the close ("an earlier save is not finished"),
so a kept record is never replaced by another write's; the Options API page then says the
waiting changes are tried again at the next start.

**Seen in game on 2026-12-19** (plan step 5, Debug build with the launch switch
`-OptionsAPITearWrite`, which ends the process halfway through the next ini write): the probe's
loader ini was left half new, half old, with the record and its `.previous` backup; the next
start copied it to `.torn.ini`, put the backup back before the loader read it, removed the record
and loaded the probe. A launch switch rather than an environment variable, as `run-sc4.ps1`
starts the game through `steam://run`, which passes no environment.

**After a crash** with items still queued, our next OnStart applies them: it runs inside the
loader at state 1, before PreAppInit starts the watchers. Not applied there is any `Enabled=true`
in the loader ini of a DLL that is not in the COM library list: the loader may have passed that
DLL, which would stay unloaded but enabled until the first name change loads it mid-session. Those
wait for this session's PostAppShutdown, the list showing "(on at next start)". A mod that read
its file before our OnStart (in its constructor or `OnStart`, as Query UI Hooks does) runs this
session on the old values and gets the recovered file at the next start, though its page shows
the recovered values as the running ones (2.4); one that reads later
(SC4AutoSave, in PostAppInit) gets it now (G8). The Options API page says "3 changes from the last
session were saved at this start. Mods that started before SC4 Options API use them from the next
start." Seen in game on 2026-12-19: after a kill, the start created a probe's loader ini before
the loader reached the user folder, so that probe stayed out of the session, and held another
probe's `Enabled=true`, as our OnStart runs before the COM lists the user folder's DLLs; the
close wrote it.

**Loaded while the game runs** (G14). A player who drops our DLL into Plugins during play makes
the watcher load it, on the watcher's thread. The game asks `EnumClassObjects` before `OnStart`
(`gzcom-services.md` 1.1), and 0.2.0's director claims its classes there, the DirectX slot
included (`OptionsAPIDirector.cpp:107-116`), so both check `cIGZFrameWork::GetState()` first
(Query UI Hooks claims nothing in `EnumClassObjects` on another game version the same way,
`QueryUIHooksDllDirector.cpp:177-190`, but checks no state): above `kStatePreFrameWorkInit` (1)
`EnumClassObjects` claims nothing and `OnStart` stays inert for the session, with no hooks, no
recovery and no file touched. That includes the log: opening it empties `SC4OptionsAPI.log`, or
creates it in a Plugins folder (`Logger.cpp:101`), so a late load writes nothing at all.

**VirtualStore.** The 641 exe has no manifest, so writes under Program Files can land in
`%LOCALAPPDATA%\VirtualStore` (`channel-sweep.md` 7). Seen on 2026-12-16 with
`tools/watcher-probe/VirtualStoreTest.cpp`, a 32-bit program without a manifest: virtualization
was on, an in-place write of an existing file under Program Files (x86) went to a copy in the
VirtualStore, as did a new file, `GetFinalPathNameByHandleW` named the copy, and a watch on the
real folder fired for neither, so under Program Files these writes do not wake the game's
watcher at all. A twin there with
`TokenVirtualizationEnabled` set, or a `\VirtualStore\` final path after a write, is kept, as the
game and every mod read it: "Saved for the game only. Windows keeps this change in <twin path>;
Notepad and sc4pac see the old file." **Access denied** makes the rows read-only: "X.ini cannot be
written: access denied. Move the mod to Documents\SimCity 4\Plugins, or fix the folder's
permissions."

### 6.4 The compatibility table

Each entry is declaration text in `BuiltInDeclarations.cpp`, using only key names, ranges and
spellings read in each mod's source, no code (DoE is GPL-3.0-only). A version outside an entry's
range, or a build not in its `DllSha256` list, shows its values read-only: "This version of X
(1.3.0.0) is not one SC4 Options API knows, so its settings are shown but cannot be changed
here.", or for a DLL without a version resource "This build of X is not one SC4 Options API
knows, so ..." (`existing-mods.md` 8). Each row's reason is "This version of X is not one SC4
Options API knows." ("This build of X" without a version resource), and the mod's switch then
writes `[Admin] Enabled` alone
(6.5), so nothing of the declaration reaches that build's file. A DLL that cannot be hashed counts
as unknown. A mod's own file replaces its entry.

| Mod | Entry |
|---|---|
| SC4AutoSave 1.2.x | 4.7 |
| SC4QueryUIHooks 2.7.x | `[QueryUIHooks]`, `File=SC4QueryUIHooks.ini` (hard-coded, `FileSystem.cpp:29`), IniReader, read in `OnStart` (`QueryUIHooksDllDirector.cpp:246-252`), `NextStart`: `EnableOccupantQuerySounds` Checkbox "Play query sounds", described "Plays an item's sound when you click it to open its query window or copy its lot." (the mod's README), default `true`, `ReadOn=on,enabled,1`, `ReadOff=off,disabled,0`, `Required=yes`; `LogBuildingPluginPath` hidden, `false`. The reader stops at the first missing key and logs one error (`existing-mods-check.md`), so both are added at their defaults whenever the file is written, which repairs a partial file; the sound key is read first and applies without the other. Known limit, for hand-edited files only: its IniReader (sc4-dll-utilities `fc08a6d`, `IniReader.h:66-141`) fails the whole file on a line without `=` that does not start with `;` or `[` in its first column (a line of spaces, an indented comment, a `#` comment, a byte order mark before line 1), and the mod then runs on its built-in values while the page shows the file's. Mod Options never writes such a line |
| SCD3D11 0.5.x | `[SCD3D11]`, the file named after the DLL (`FileSystem::GetDllIniFilePath`), read in `OnStart` through IniReader, which ignores case in names, and `Settings.cpp` (`FromIni`, 73-87), which lower-cases a value and cuts it at `;` and `#`: `On=on`, `Off=off`, `ReadOn=true,enabled,1`, `ReadOff=false,disabled,0`, `CommentsAfterValues=Keep`, all `NextStart`, each with the switch of its name, which wins when SCD3D11 reads its value. A Note: "VSync and the frame rate limit apply when DirectX 11 (SCD3D11) draws. Graphic Options chooses the renderer." `LiveShadows` Checkbox, default `off`, described "With this on, SCD3D11 takes over the game's shadows at every start, even when another renderer draws, and the game's own shadows then go missing. Turn it on only with DirectX 11 chosen in Graphic Options.": with it on, 0.5.0's `OnStart` installs its shadow hooks without asking which driver draws (`cGDriversCOMDirector.cpp:124-129`, `LiveShadowHooks.cpp:589-666`), and they move the game's shadows into a shadow map only its own driver draws, so under scvk no shadow shows (seen in game, 2026-12-20); with it off nothing is hooked; `VSync` Checkbox, default `on`; `MaxFPS` Number field "Frame rate limit", 10 to 1000, names `screen` "Twice the display's refresh rate (VSync off only)" and `off` "No limit", default `screen`. Known limits, for hand-edited files only: `MaxFPS` takes one to nine plain digits (`Settings.cpp:150-160`), so `60.0` or `60.` shows here as a number while SCD3D11 runs on `screen`; and its IniReader (sc4-dll-utilities `111d5e06`, newer than Query UI Hooks' and trimming each line first) fails the whole file on a line that, after trimming, has no `=` and does not start with `;` or `[` (a `#` comment without `=`, stray text), on `[` without `]`, and on a byte order mark before a first line without `=`, while a commented-out `#VSync=off` is only an unknown key it logs. Its log is `Logs\SCD3D11.log` beside the Plugins folder it loads from |
| SC4RenderServices 0.9.1 to 0.9.x | `[SC4RenderServices]`, `File=SC4RenderServices.ini` (hard-coded, `RenderServicesDirector.cpp:26`, in the DLL's folder), mINI, read once by `Settings::Load` (`Settings.cpp`) from `OnStart` (`RenderServicesDirector.cpp:121`), `NextStart`, `NeededBy=Plop and Paint and Terrain Extensions use its services.` (the two the sc4pac channel lists; Zoning Extensions, outside the channel, called its service at the commit Phase 3 read, but no release of it was checked, so it is left out until one is): `UIScale` slider "Panel scale" 0.50 to 3.00 step 0.05, default `1.00`, described "Scales the panels and their text. The font size below is multiplied by it." (the ini's documented range; the code clamps to 0.25 to 4.0, and the built-in font is loaded at FontSize times UIScale); `FontSize` slider "Font size", px, 8.0 to 32.0 step 0.5, default `13.0`; `Theme` dropdown of the 14 themes 0.9.1 and 0.9.2 accept without case (`ImGuiThemes.cpp:506-520`): `dark`, `light`, `classic`, `forestgreen` "Forest green", `amethyst`, `sapphire`, `amberyellow` "Amber yellow", `dracula`, `catppuccinmocha` "Catppuccin Mocha", `gruvboxhard` "Gruvbox hard", `crimsonvesuvius` "Crimson Vesuvius", `rosequartz` "Rose quartz", `cyberpunk`, `paperandink` "Paper and ink", default `dark`, any other shown as "Other: <value>". 0.9.0 took only the first three, so `MinimumVersion=0.9.1` gives it the read-only page rather than offer it themes it rejects. Its log is `%USERPROFILE%\Documents\SimCity 4\SC4RenderServices.log`, whatever the user folder and wherever Windows keeps the Documents folder; a value it cannot read logs "Invalid <key> value ..." (`Settings.cpp:195`, `:241`, `:262`), a clamped one a warning (`:197`, `:200`, `:264`, `:267`). Without a client it draws nothing unless `ShowDemoPanel=true`, not a row here |

**Department of Efficiency** covers everything DoE's own window offered (decision 2, `OptionsModel.h`
65-84), since that window no longer opens. Header: `Dll=DepartmentEfficiency.dll`, two
`DllSha256` lines, `File=DepartmentEfficiency.ini`, `FileRequired=yes`, `CreateFile=PacnewOnly`,
`Effect=Now`. The first hash,
`aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693`, is the release DLL in the
author's repository at 1.0.3 (`release/`, which the sc4pac channel's pin matches). The second,
`1b7a1b86c648f5b85e4ab7074af44435c8605e46f58743a9ac25aa6af06ce25d`, is the attested rebuild that
replaced GitHub's primary 1.0.3 zip on 2026-11-29 (`BUILD_PROVENANCE.md`): the repository's
workflow built it from commit `fad1435` after checking that the sources, `.dat` and ini there equal
tag `v1.0.3`'s, and `gh attestation verify` passes for the DLL and its zip (step 7, 2026-12-20). The
two DLLs differ (another MSVC toolset, and the build id in one log line), the `.dat` is the same,
and the rebuild's ini differs only in its CRLF line endings, which DoE strips. DoE re-reads its file
whenever the write time changed, each section on its own schedule, so `Now` needs no code, and each
section's `EffectNote` says when:

| Section | Read again (`Plugin.cpp`) | `EffectNote` |
|---|---|---|
| `[AutoFinance]` | each SimNewMonth (`:1436`, `AutoFinance.cpp:201`), PostCityInit (`:401`) | "Department of Efficiency reads this at the start of the next game month, and when a city loads." |
| `[UtilityResearch]` | each SimNewDay while `Enabled=true` (`:1334-1335`), each SimNewMonth (`:1399`), PostCityInit (`:402`) | "Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads." |
| `[LotDemolition]` | every tenth SimNewDay (`:1333`, then `LotWatch.cpp:377`), each SimNewMonth (`:1429`), PostCityInit (`:418`) | "Department of Efficiency reads this within ten game days, and when a city loads." |

Every section is also read once at game start (PostAppInit, `Plugin.cpp:250`, `:271`, `:275`),
so each start logs what it read: `[LotDemolition]` and `[AutoFinance]` in a "config loaded" line
each, `[UtilityResearch]` in the summary line (`Plugin.cpp:300`). A later read acts only when the file's write time changed
(`AutoFinance.cpp:88-89`, `LotWatch.cpp:158-159`), `[LotDemolition]` logs only when its own text
changed (`LotWatch.cpp:168`), and the tenth-day count starts again at each city load
(`Plugin.cpp:434`).

Its parsers turn a whole section `Off` on an unknown key, a duplicate, a bad value or a line without
`=` (`CivicPolicy.h:500`, `:512`, `UtilityConfig.h:153`, `:204`, `LotWatch.h:248`, `:274`). Known
limit, for hand-edited files only: the page then still shows that section's values while DoE runs
it `Off`; a line without `=` gets only 6.2 rule 6's "It stays as it is." note, and an unknown key
none. Mod Options never writes such lines. `[AutoFinance]` and
`[UtilityResearch]` compare keys and words with case and do not cut comments (`MatchCase=yes`,
`CommentsAfterValues=Drop`: a comment there already turned the section off, and dropping it
repairs the line). `[LotDemolition]` lower-cases keys and words and cuts at `;` and `#`
(`LotWatch.h:264-265`), and DoE's own writer keeps those comments (`OptionsModel.h:268`):
`MatchCase=no`, `CommentsAfterValues=Keep`. DoE finds the section headers themselves without case
(`IniSections.h:31-50`), where `MatchCase=yes` covers them here, so a hand-edited `[autofinance]` is
read by DoE but not seen by Mod Options, whose rows then show their `WhenMissing` values and whose
edit would add a second `[AutoFinance]` that DoE never reads: a known limit, for files DoE's own
writer never makes. Missing keys are added after the section's last line,
as DoE's own window does (`OptionsModel.h:297-301`); every key below is one 1.0.3's parsers accept.
`D` is the shipped value (DoE's default where the shipped file lacks the key), `M` the parser's own
for a missing key where it differs:

| ID | Section, key | Kind | Range or values | D | M | EnabledBy; BlockedByKey |
|---|---|---|---|---|---|---|
| Heading "Education and health" | | | | | | |
| FinanceMode | AutoFinance, `Mode` | Choice, radio | `Off`, `Shadow\|Log only`, `Auto\|On` | Auto | Off | |
| Education, Health | AutoFinance, `Education`, `Health` | Checkbox each | | true | | FinanceMode:Shadow,Auto |
| EducationReserve | AutoFinance, `EducationReservePercent` | Number, % | 0 to 50 | 5 | `ReservePercent`, else 5 | Education |
| HealthReserve | AutoFinance, `HealthReservePercent` | Number, % | 0 to 50 | 5 | `ReservePercent`, else 5 | Health |
| Heading "Power, water and sanitation" | | | | | | |
| UtilityWatch | UtilityResearch, `Enabled` | Checkbox | | true | | |
| UtilityMode | UtilityResearch, `Mode` | Choice, radio | as FinanceMode | Auto | Off | UtilityWatch |
| UnifiedAuto | UtilityResearch, `EnableUnifiedAuto` | Checkbox | | true | false | UtilityMode:Auto |
| PlanPower, PlanWater | UtilityResearch, `Power`, `Water` | Checkbox each | | true | | UtilityMode:Shadow,Auto |
| AutoPower | UtilityResearch, `AutoPower` | Checkbox | | true | false | UtilityMode:Shadow,Auto |
| PowerReserve | UtilityResearch, `PowerReservePercent` | Number, % | 10 to 50 | 20 | | AutoPower; `PowerReserve` |
| PowerAging | UtilityResearch, `ConsiderPowerAging` | Checkbox | | false | | AutoPower |
| AutoWater | UtilityResearch, `AutoWater` | Checkbox | | true | false | UtilityMode:Shadow,Auto |
| WaterReserve | UtilityResearch, `WaterReservePercent` | Number, % | 10 to 50 | 10 | | AutoWater; `WaterReserve` |
| WaterPipes | UtilityResearch, `ProtectWaterPipes` | Checkbox | | true | | AutoWater |
| AutoGarbage | UtilityResearch, `AutoGarbage` | Checkbox | | true | false | UtilityMode:Shadow,Auto |
| GarbageReserve | UtilityResearch, `GarbageReservePercent` | Number, % | 2 to 20 | 2 | | AutoGarbage; `GarbageReserve` |
| LandfillAdvice | UtilityResearch, `WarnLandfillSizeSavings` | Checkbox | | false | | AutoGarbage |
| LandfillThreshold | UtilityResearch, `LandfillSavingsAlertThreshold` | Number, % | 20 to 50 | 25 | | LandfillAdvice |
| AutoDeals | UtilityResearch, `AutoDeals` | Checkbox | | true | false | UtilityMode:Shadow,Auto |
| Arbitrage | UtilityResearch, `AllowUtilityArbitrage` | Checkbox | | false | | AutoDeals |
| TradePower, TradeWater, TradeGarbage | UtilityResearch, `AutoTradePower`, `AutoTradeWater`, `AutoTradeGarbage` | Checkbox each | | true | | AutoDeals |
| Heading "Lot demolition" | | | | | | |
| DemolitionMode | LotDemolition, `Mode` | Choice, radio | as FinanceMode | Off | | |
| DemolishDestroyed | LotDemolition, `DemolishDestroyed` | Checkbox | | false | true | DemolitionMode:Shadow,Auto |
| DestroyedDays | LotDemolition, `DestroyedAfterDays` | Number, field, days | 1 to 3650 | 30 | | DemolishDestroyed |
| Ruins | LotDemolition, `DemolishMunicipalAndHistoricRuins` | Checkbox | | false | | DemolishDestroyed |
| DemolishAbandoned | LotDemolition, `DemolishAbandoned` | Checkbox | | false | true | DemolitionMode:Shadow,Auto |
| AbandonedDays | LotDemolition, `AbandonedAfterDays` | Number, field, days | 1 to 7300 | 365 | | DemolishAbandoned |
| AbandonedZones | LotDemolition, `AbandonedZones` | Flags | `Residential`, `Commercial`, `Industrial`, `Agriculture\|Farm fields` | Residential,Commercial,Industrial | | DemolishAbandoned |
| AbandonedReasons | LotDemolition, `AbandonedReasons` | Flags | `LowDesirability\|Low desirability`, `CommuteTime\|Long commutes`, `LowDemand\|Low demand`, `NoPower\|No power`, `NoWater\|No water`; `Unknown\|` and `KickOut\|` kept, not shown | LowDesirability,CommuteTime,LowDemand | | DemolishAbandoned |
| BudgetLimit | LotDemolition, `LimitMonthlyBudget` | Checkbox | | false | | |
| Budget | LotDemolition, `MonthlyBudget` | Number, field, § a month | 0 to 2000000000, step 1000 | 1000 | | BudgetLimit |

Each row's label is the one DoE 1.0.3's own window gave it, read from the English texts of its
`release/DepartmentEfficiency.dat` (`OptionsModel.h` names the options), spelling included
("Consider power plant aging", "Manage neighbor deals", "Manage Electricity Deals", "Monthly
budget"), so a player who knows that window or DoE's README finds each setting under the same
words. Two adjustments: that window labelled both reserves "Safety margin", each under its
family, so here they are "Education safety margin" and "Health safety margin", which read apart
wherever labels are listed and leave the unit's brackets the only ones on the row; and DestroyedDays and AbandonedDays keep its "Wait" with
`Unit=days`, as their keys count days where its window counted months (`OptionsModel.h:157-159`).
Labels of the rows DoE's own window did not name: FinanceMode, UtilityMode and DemolitionMode
"Mode" (its Department active switch stood for them), UtilityWatch "Watch power, water and
sanitation", UnifiedAuto "Allow automatic management", PlanPower "Plan power" and PlanWater "Plan
water" (DoE's planning scope, which `powerAgingActive()` and `waterPipeProtectionActive()` need,
`UtilityConfig.h:107-108`), AbandonedZones "Zones", AbandonedReasons "Abandoned because of". The
flag labels in the table are this entry's too: DoE's window gave each zone and reason a checkbox
row of its own. The Flags names are DoE's own
(`LotWatch.h:216-223`, any case, `ParseNameList`); `Unknown` and `KickOut` always count
(`kAlwaysReasons`), so they are kept when present but get no checkbox, as in DoE's window.

35 settings in the parsers' own ranges. Left out: `ReservePercent` (each family's row shows it
while that family has no key of its own, and DoE's window never wrote it), `MinFundingPercent` and
`MaxFundingPercent` (rejected when crossed, a cross-key rule, 2.2), `MaxPerRun`, `MinFunds`,
research and diagnostic keys. A file with a reserve in the factor spelling (`PowerReserve=1.20`)
shows that reserve read-only, where DoE's window rewrote the factor (`OptionsModel.h:388-391`): an
accepted loss for files older than the percent keys. NAM is not offered (decision 2). Notes open
the page: "Department of Efficiency's own options window no longer opens from Play Options, which
SC4 Options API replaced in 0.2.0, so its settings are here. Repealing its ordinance still switches
the whole Department off." and "Automatic power, water and sanitation need Watch power, water and
sanitation, Mode On and Allow automatic management, which its own Department active switch set
together."

**When DoE changes (G4).** DoE has no version resource, so the entry lists the builds it was read
against. Any other build, an update or a rebuild, gets the page read-only with the "This build
of ..." note, and its switch is written alone, so a key whose meaning or range changed is never
written, and DoE's strict parser is never handed a value it now rejects. An updated entry can
ship as `DepartmentEfficiency.OptionsAPI.ini` beside the DLL, which outranks the built-in one
(2.1), so a DoE release need not wait for ours. Within a
known build every write is read back by the row's rules, which are DoE's (6.2 rule 9). A version
resource from the author (open question 3) would replace the hash list.

**Options API** (ours, first, `SC4OptionsAPI.ini`): `[Logging] LogLevel` dropdown "Log", `debug`
"Everything (for bug reports)", `info` "Normal", `warn` "Warnings and errors", `error` "Errors
only", `off` "Off" (`Logger.cpp`), default `info`, described "How much SC4 Options API writes to
SC4OptionsAPI.log next to its DLL. Everything helps with a bug report."; `Now` when the log was
opened at this start, applied once the window closes, else `NextStart`, as opening it then would
empty it or create it in a Plugins folder. Its running value is the level the log runs at (2.4).
Notes: our version, both Plugins folders, changes waiting for the game to close, recovered or put
back after a crash, then what its settings page says of `SC4OptionsAPI.ini`. No frame rate or CPU
settings (decision 5).

### 6.5 The on/off list

**Finding DLLs.** Every `*.dll` at the top of `cISC4App::GetPluginDirectory` (slot `0xDC`) and
`GetUserPluginDirectory` (`0xEC`), as the loader lists them (`gzcom-services.md` 2.2), by full path,
rescanned at each opening (" (new)" for one added since the start, its page saying so in full),
ours left out by file identity (volume and file index), not by path text: the game keeps
`-UserDir` as typed. The game hands out these paths in UTF-8 (its own code page 8: `0x5F9D70`
stores the user folder so, the listing and the COM loader convert to and from it), and the
folder getters' `bool` is whatever the string's `FromChar` leaves, which they tail-call, so only
the texts are read. When both resolve to
one folder (compared through `GetFinalPathNameByHandleW` on each, which also sees through links),
it is read once (G12). For each DLL: its version resource (`OriginalFilename`, numeric
`FILEVERSION`; none for NAM, SC4SIM, `memo.*` and DoE, `channel-sweep.md` 8), and whether its path
is in the game COM's library list (`cIGZCOM::EnumerateLibraries`, the array version at slot `0x34`,
as `GraphicsOptionsGuard.cpp` reads it), which the loader checks before loading a path again
(`0x87C081`). Seen in game on 2026-12-19 with probe DLLs: the list keeps every DLL the loader
tried, a failed load included, and only a GZCOM plugin it started has a module. A DLL whose
`DllMain` refuses is freed, and shows "(did not load)"; a DLL without a director stays in the
process and runs from its `DllMain` (SC4Fix does), so a listed DLL the process still holds counts
as running. Whether `discord_game_sdk.dll`, which sc4pac puts in Plugins, behaves so is
*unverified* (`channel-sweep.md` 2b).

**Reading `Enabled` the game's way** (`existing-mods.md` 4): `<path without its last
extension>.ini`; the first `[Admin]`, without case, untrimmed inside; the first `Enabled`, trimmed;
`;` comment lines only; off only for `false` in any case or exactly `0`; a byte order mark before
`[Admin]` on line 1 hides it. So the box shows what the game will do; `Enabled=false ; old note`
counts as on, and the page says "Switching the mod off here writes a clean line."

| Change | When it is written (`false` or `true`, the whole value, by the editor of 6.2) |
|---|---|
| Off, DLL loaded, ini exists | At Accept, in place: the loader skips a loaded DLL's ini |
| Off, no ini | Queued creation: from a usable `_sc4pacnew` if there is one, whatever `CreateFile` says (a bare `[Admin]` file breaks SC4AutoSave once on again, `channel-sweep.md` 5); else, for a switch folded into its settings (below), from the declaration's keys whenever `CreateFile=Declaration`, `FileRequired` or not; else `[Admin]` and `Enabled=false` alone, so `PacnewOnly` and `Never` are kept (DoE then runs with every section missing, which its parsers read as off) |
| On, DLL loaded (switched off and on again in one session) | At Accept, in place |
| On or off, DLL not loaded | Queued, written in place at PostAppShutdown (6.3) |

Switching a mod back on never deletes a file, even one SC4 Options API made: `Enabled=true` is
written into it (G9), so settings made in it since stay. A creation still waiting in the queue is
simply not made (6.3, merging). A missing `[Admin]` is appended at the end, never the top. A byte
order mark right before `[Admin]` on line 1 is refused: "X.ini starts with a byte order mark right
before [Admin], so the game cannot see that section. Save it without the mark to switch the mod
here." The same name in both folders lists both, "(game folder)" and "(your folder)", each page
saying "The same DLL is in both Plugins folders. Keep one.", with a warn in the log; both load
(seen in game on 2026-12-19). A switch whose `_sc4pacnew` copy cannot be used by the close
(unreadable, a byte order mark hiding its `[Admin]`, or one the switch cannot be written into,
such as `[Admin]` twice) or is gone by then creates the file from the declaration's keys when a
folded switch kept them (below), else the bare `[Admin]` file, so the player's switch is never
lost. An item that carries settings too is made the same way, the settings changes beside the
switch dropped from a file of the switch alone, the next start's Options API page saying "X.ini
was created with the switch alone, as X_sc4pacnew.ini, which it was to be created from, was
gone. The settings changes waiting for it were dropped. Make them again in Mod Options." ("...,
could not be used. ..." for a copy that is there). They leave Pending.ini before the file is made
(6.3), so a Pending.ini that lags behind or a crash never brings them back into the bare file; a
creation that fails after that keeps the switch queued alone, the page saying "The settings
changes waiting for X.ini were dropped, as X_sc4pacnew.ini, which it was to be created from, was
gone. Make them again in Mod Options." A creation the player asked for on the host row that ends
up holding the switch alone is said too: "X.ini was created with the switch alone, as
X_sc4pacnew.ini, which it was to be created from, was gone, so it holds none of X's settings.",
the mod named by its DLL, as the queue keeps no declaration. A file made from the edits never
holds settings: a queued creation from the edits that holds some (a switch saved alone, once the
mod's build or declaration changed, over a settings creation an earlier Accept queued) writes the
switch alone and drops them the same way ("..., as SC4 Options API may only create it to switch
the mod. ..."), and one left without a switch is dropped: "X.ini is missing, and SC4 Options API
may only create it to switch the mod, so the settings changes waiting for it were dropped." A
switch off queued in place for the loader ini of a DLL that does not run is not lost to an ini
removed before the close either: the file is made again from sc4pac's copy when there is one,
the settings changes beside the switch applied too, else from the switch alone, those changes
dropped the same way ("..., as the file there before was removed. ..."). A switch on needs no
file, as a DLL without a loader ini loads, so its item goes with the ini. A
loader ini that cannot be read, or is read-only, greys the box: "X.ini cannot be read (the file is in use, error 32), so the mod
cannot be switched here." or "X.ini is read-only, so the mod cannot be switched here. Clear its
read-only attribute to switch it."

**A switch and settings in one file.** When a mod's rows keep values in its loader ini (every mod
of 6.4 does: each entry's file is named after its DLL), its switch is folded into that file's
settings save at Accept: one write now, or one queued item, so neither undoes the other. It is
checked first with the refusals above, on the file as read then, or on sc4pac's copy when a
creation from the copy carries settings, a request from the host row or other queued edits
besides; refused, the switch fails with its sentence, naming the copy when the refusal is the
copy's, and the rows are saved without it. Only a build the declaration knows folds, and only
with a row this plugin reads in full in that ini: the fold adds the declaration's Required and
Hidden keys and may create the file from the declaration, which a build it was not checked
against must never get (6.4), so any other switch writes `[Admin] Enabled` alone. Where no
settings file may be made now (`PacnewOnly` without a usable copy, `Never`), a folded switch is
still queued, from a usable copy under `Never`, else alone, keeping a creation the queue already
holds for the file, and the file's changed rows are refused: "X.ini is missing, and X needs the
one it ships with." For such a mod, a loader ini that cannot be read or written is said once, by
the settings page's note, which names the switch too (6.2 rule 1, 7.4).

**Mods others need.** Unticking one opens the notice box, "<Name> is needed by other mods: <reason>.
They may stop working while it is off.", with "Turn Off" and "Keep On". The reason is `NeededBy`,
else (names from the sc4pac channels, dependents from `channel-sweep.md` 2): `NAM.dll` (the Network
Addon Mod's networks), `memo.submenus.dll` and `SC4ResourceLoadingHooks.dll` (20 packages each),
`memo.transparent-texture-fix.dll` (11), `SC4CustomOrdinanceHost.dll` and
`SC4MoreBuildingStyles.dll` (7 each), `SC4QueryUIHooks.dll` (3), `SC4RenderServices.dll` (Plop
and Paint and Terrain Extensions), `SC4LuaExtensions.dll`,
`CustomBudgetDepartments.dll`, `SC4SIM.dll`, `memo.lua-sandbox.dll` and
`SC4LegalizeGamblingUpgrade.dll` (CAM), `scvk.dll` and `SCD3D11.dll` (Graphic Options then counts
that renderer as missing). What a saved city loses is *unverified*, hence "may".

## 7. The window

### 7.1 The toolbar button

As `toolbar.md` 3 recommends, with `toolbar-check.md`'s focus fix. On PostRegionInit `0xCBB5BB45`
and PostCityInit `0x26D31EC1`, heard through the message server as `RendererNotice.cpp` does (both
fire at every load, and the bars are rebuilt), find Play Options (`0x0A5510A9` region,
`0xCA58EBB7` city) and take its parent; stop with a log line once per view when either is missing
(a UI mod) or our container is there already. Make room from the real children: city, all eight
buttons 44 pixels left and ours at x 415 (`toolbar.md` 1); region, six cells at a 38-pixel pitch,
x 0 to 190, the last ending at the parent's 230 (`toolbar-check.md` 2); then
`InvalidateSelfAndParents`. Build script `0x3460F41F` into the bar: container `0x862ACADD`
(`GZWinGen fill=no paint=yes winflag_mousetrans=yes winflag_acceptfocus=no`) holding button
`0xD4A37C7A` (`GZWinBtn style=standard winflag_pbuff=yes winflag_alphablend=yes
winflag_acceptfocus=no image={46a006b0,e77e2d47} tips=yes tiptext="Mod Options|Change your DLL
mods' settings and switch them on or off." tipflag=0x01000000`, the neighbours' click sound), and
`SetWinProc` on the container. Left out, the focus flag defaults to on, and a focused button
clicks itself on Enter and Space (`toolbar-check.md`, "Missed"). Nothing provides the image key,
so `GetBuffer` is null and the plugin sets a built-in 160 by 36 RGBA strip (disabled, normal,
pressed, hovered) with `cIGZWinBtn::SetBuffer`, plus a magenta-keyed copy when UI translucency is
off (`toolbar.md` 4); a skin can replace it. A click (`0x287259F6`, our ID) opens the window,
except during a city tutorial, whose filter the stock buttons pass and ours would not (open
question 5), and while the window is open or change functions run.

**The cheat code `ModOptions`** is a second way in, for when a UI mod hides or replaces the
options toolbar (user, 2026-12-16). It is registered with the game's cheat code manager
(`cIGZCheatCodeManager`), as scvk registers `LiveShadows` (`scvk/src/LiveShadowCheat.cpp`), and
opens the same window, under the same conditions as the button.

### 7.2 Layout, 760 by 556

A backdrop the size of the screen holds the panel, centred: 20 pixels at the sides and 22 above
and below at 800x600 (`controls.md` 6, adapted to the sketch `context-files/mod-options-mnu.png`:
the mod list left with its own scrollbar, "Options API" first, the selected mod's settings right).
Coordinates are within their parent.

```
panel (0,0,760,556)             GZWinGen, image {46a006b0,144161ee}
 title (12,7,748,33)            "Mod Options", GenHeader
 left box (12,38,232,510)       GZWinBMP 220x472, notify=yes
   background (6,6,214,466)     GZWinFlatRect, fill (237,243,240), edge (63,73,103)
   selection (8,y,194,y+22)     GZWinFlatRect, pale fill (200,215,235), moved to the row
   separator (12,y+11,190,y+12) GZWinFlatRect in the text colour, moved to its row (7.3)
   20 rows, y = 10 + 22 i       i = 0..19, the last ends at 450
     checkbox (10,y+3,26,y+19)  GZWinBtn radiocheck, {46a006b0,14416244}
     name (30,y+2,192,y+20)     GZWinText GenBodyMedium, forecolor=(63,73,103), ignores the mouse
     grey name (30,y+2,...)     the same area, forecolor=(130,130,130): off, or not running
     red name (30,y+2,...)      the same area, forecolor=(170,40,40): a page with a problem
     hit zone (28,y,194,y+22)   GZWinBtn style=label, no caption: selects
   scrollbar (196,8,212,464)    GZWinScrollbar {46a006b0,46a006a6}, pbuff, pbufftrans
 right box (238,38,748,510)     GZWinBMP 510x472, notify=yes
   mod name (10,6,330,26)       GZWinText GenSubHeader
   facts (334,8,500,24)         GZWinText GenBodyLight, right: "1.2.0.0, your Plugins folder"
   page notice (10,28,500,46)   GZWinText, the most serious page-wide state
   13 lines, T = 50 + 24 i      i = 0..12, the last ends at 362 (7.4)
   scrollbar (484,50,500,362)   as on the left, hidden when every line fits
   rule (10,368,500,369)        GZWinFlatRect
   description (10,374,500,466) GZWinText wrapped=yes GenBodyMedium, about six lines
 Accept (12,516,252,546)        {46a006b0,144161eb}, 30 high as in every stock use
 Cancel (260,516,500,546)
 Default Settings (508,516,748,546)
 notice box (180,188,580,368)   hidden: text (20,16,380,120), buttons (20,136,190,166), (210,136,380,166)
```

Every button (checkboxes, radio buttons, hover zones, hit zones, Accept, Cancel, Default Settings)
has `winflag_acceptfocus=no` (G20), since a focused `GZWinBtn` clicks itself on Enter and Space.
Fields and arrows keep the focus they need, and sliders and dropdowns keep it as 0.2.0's own
sliders and dropdowns do (`GraphicOptionsWindow.cpp:365-375`): a `GZWinCombo` that cannot take the
focus is untried, and what Enter or Space does to a focused slider or dropdown is *unverified*
(step 2). All text goes in through `SetCaption`, `SetText` and `InsertString`, never into the script,
which has no escape for `"` (`controls.md` 3). Hidden ruler labels measure text with
`FitWindowToText` to shorten names with "..." and wrap Notes (`controls.md` 4). The last line's
dropdown opens near screen y 420 at 800x600, leaving eight rows before its list scrolls.

### 7.3 The mod list

- **Pooled rows, not a `GZWinListBox`** (`controls.md` 0): list rows are text only, and decision 3
  puts a checkbox on each. Fallback: `GZWinGrid` with checkbox cells, as Audio Options' playlist.
- **Entries:** "Options API" first, without a checkbox, selected at a session's first opening
  (later openings return to the last mod shown); then the DLLs SC4 Options API knows settings
  for (a declaration file or a built-in entry, even one whose page only says it needs a newer SC4
  Options API), by the name shown ignoring case, a declaration's `Name` in place of the DLL's; a
  separator line; then every other DLL of 6.5 the same way (user, 2026-12-19). The separator
  takes a row of its own and shows only when both sides have an entry. The checkbox shows what
  the next start does; a click flips it (with the notice for needed mods), a click on the name
  selects. Mouse and wheel only in version 1 (2.2).
- **Marks, in words** after the name: "(off)" (not running, off at the next start), "(off at next
  start)", "(on at next start)", "(did not load)", "(new)" (added since the start), " *" unsaved
  edits, " !" a failed save. A switched-off mod stays listed, marked, until the next start
  (decision 3). A mod not running now, or off at the next start, shows its **grey** label; a mod
  whose page has a problem (a switch that cannot be saved, a settings file that cannot be read or
  written, a missing file it needs that cannot be made, a version or build SC4 Options API does
  not know, rows left out, a declaration that needs a newer SC4 Options API, a declaration file
  not used), a failed save, or a needed mod switched off shows its **red** one, which wins over
  grey; the selected mod gets the highlight bar. All three colours are in the script, so no
  run-time colour call is needed (G21).
- **Without settings** a page shows the facts and "SC4 Options API knows no settings for this mod.
  Its checkbox still switches it on or off at the next start.", with a note for each declaration
  file beside it that was not used (4.6), or for a code mod that is off: "X adds its settings
  when it runs. Switch it on and start the game again to change them."

### 7.4 The page

A page is a list of **display lines** shown through 13 pooled rows (`controls.md` 2.2): host Notes
first, then the rows. A DLL's notes are, in order: its settings' files (a missing one, made from
`_sc4pacnew`, from the declaration or not at all; the mod not running while rows live in its
loader ini; a file that cannot be read or written; a byte order mark; stray lines and other
repeated sections), its declaration (rows left out, a newer level needed, a build not known, a
declaration file not used), then its switch and this start (no settings, no session, the same DLL
in both folders, why it cannot be switched, the clean line, did not load or added since, a needed
mod off, where the last Accept's switch or VirtualStore write went, why it failed). The Options
API page starts with its version, its folders, the changes waiting for the close and what the
start did with the last session's (crashed-session changes), then its settings file's notes and
where the last Accept's write went. A row's own reasons (an unusual header, a duplicate, a key it
may not add, a flag it does not know) stay with the row, in its description. A problem of the
loader ini that holds a mod's settings is said once, by the settings note, which names the switch
too (6.2 rule 1).

W is the number field's width: 8 pixels per character of the longer of `Minimum` and `Maximum` as
written with `Decimals`, plus 8, at least 48 (DoE's `MonthlyBudget`, ten digits: 88), so no
7-plus digit value is cut (G23).

| Kind | Lines | Parts used (x within the right box) |
|---|---|---|
| Heading | 1, a blank line before unless first | heading (12,T+4,478,T+22) GenSubHeader |
| Note | as many as it wraps to | label widened to (12,T+3,478,T+21), GenBodyMedium like the ruler that wraps it, so the measured width holds |
| Checkbox | 1 | label, checkbox (242,T+4,258,T+20) `{46a006b0,14416245}` |
| Choice, radio | 1 per option | label on the first; radio (242,T+4,258,T+20) `{46a006b0,14416246}` and side text (262,T+3,478,T+21) per option |
| Choice, dropdown | 1 | label, dropdown (242,T+2,478,T+22) |
| Flags | 1 per shown name | label on the first; checkbox (242,T+4,258,T+20) and side text (262,T+3,478,T+21) per name |
| Number, slider | 1 | label, slider (242,T+3,430-W,T+21) `{46a006b0,46a006a7}`, field (436-W,T+2,436,T+21), arrows (439,T+3,454,T+21) `{46a006b0,82b99d9d}`; a slider under 80 pixels becomes a field row |
| Number, field | 1 | label, field (242,T+2,242+W,T+21), arrows 3 pixels right of it |
| Number with names | 1 | label, a dropdown (242,T+2,430-W,T+22) of the names and "Number", field and arrows as in a slider row, enabled while "Number" is picked |
| Text | 1 | label, field widened to (242,T+2,478,T+21) |
| Any kind needing a newer SC4 Options API (4.6) | 1, no blank line or wrapping | label alone, no control: its kind's fields were never read |

Each row also has a **marker** (2,T+3,10,T+21), `*` when the value waits for the next start, `!`
when overridden, read-only or not saved, and a **hover zone** (0,T,238,T+24), an invisible
`style=label` button whose hover message `0x287259F9` fills the description (`controls.md` 4). The
label sits at x 12 plus 12 per `Indent` step, with `Unit` in brackets. Eleven parts a row, in ID
order: marker, label, heading, side text, hover zone, checkbox, radio, dropdown, slider, field,
arrows.

**Pointing at a control** (G24) fills the description too: checkboxes and radio buttons are
`GZWinBtn`s and send the same hover message whatever their style (`controls.md` 4); slider,
dropdown, field and arrows are caught by the message filter below on the mouse-move message,
type 13, which all four pass to their filters, with 7 (button down) and 10 (button up) (seen in
game on 2026-12-16, step 2).

**Refill** on scroll or page change: focus the root first, which commits a field through its
synchronous focus-lost message before the row means another setting; then, under an "is filling"
flag that swallows the messages the setters send (`controls.md` 1.5), hide every part, set
captions, values and areas, show the parts the line uses. **Scrollbars** follow the stock grid:
`SetMinMax(0, N - V)`, `SetLineAndPageCount(N - V, ftol(N / V + 1))` with N the line count
(`controls-check.md` 9 corrects the page count), then `SetValue(first)`; hidden when N is at most
V, as a zero range divides by zero.

**The wheel:** both boxes are `GZWinBMP` with `notify=yes`, passing type 14 to the panel, a
`GZWinGen` where filters work; labels ignore the mouse (`controls-check.md` 12, "Missed"). One
`cIGZWinMessageFilter` on the panel, on every pooled control, hover zones included, and on both
scrollbars, which ignore the wheel themselves (`controls.md` 1.7), scrolls the box under the
pointer a line per notch, notes the row under the pointer on a mouse move without taking the
message, and returns false for every type but the wheel (`0x16` before a paint would otherwise
stop it, `controls.md` 2.4). Disabled controls pass the wheel to the panel.

- **Every click** on the page or the list moves the focus to the root before anything else, which
  commits a field, then acts (G20). **Checkbox and radio** do not toggle themselves, as in Play
  Options; a click changes the pending value and the line is shown again. **Dropdown:**
  `RemoveAllStrings`, `InsertString(..., -2)`, `SetSelection(index, false)`; a value starting with
  `#` is doubled (`controls.md` 1.6).
- **Slider:** its range is the step count, set before the value, never zero (`controls.md` 1.5),
  above 2000 steps a field instead. After a range change it gets `SetValue` of another value, then
  of the wanted one, both under the filling flag: `SetValue` does nothing when the new range already
  reads the wanted value and leaves the thumb off (G24). Dragging updates the field, letting go
  (`0x887113A4`) counts.
- **Field and arrows:** a single-line `GZWinTextEdit` with edit flags `0x400` (Enter) and `0x8000`
  (focus lost, `controls-check.md` 4, read at `0x9BC7A8`) set through `cIGZWinTextEdit::SetFlag`
  (slot `0x130`), accept-focus left on. On Enter or focus lost the text is parsed, clamped and
  rounded to `Decimals` (not to `Step`, so a budget of 1500 stays), then written back with
  `SetText(text, false)`; text that does not parse is put back, and the description says "Enter a
  whole number from 1 to 120." ("a number" with decimals). Text left as the row put it is no
  change, so a value shown as the file holds it, beyond the range or more precise (4.5), is not
  clamped or rounded by a focus passing through; its slider and arrows stand where the value,
  rounded to `Decimals` and clamped to the range, falls. The arrows are a `GZWinSpinner`
  `digits=no` holding the step index (4.4 caps the count at 2147483647), its own message type
  `0x682876C9` carrying the new index (`controls.md` 0). They keep accept-focus, so an arrow click
  commits typed text first (`controls-check.md`, "Missed"); the handler then gives the focus back
  to the root.
- **Text:** the field takes at most `MaximumLength` bytes, and a longer value from the file is
  shown whole, so it can be shortened but not lengthened. Outer spaces are trimmed; control
  characters, outer quotes (GetPrivateProfile strips them), or `;` and `#` under
  `CommentsAfterValues=Keep` are refused: "Leave out control characters, spaces or quotes at
  either end, and ';' and '#'." (the last part under `Keep` only). A text past the limit gets
  "Enter at most 260 characters." when it is plain ASCII, else "This text is too long. Letters
  outside English take more room."; non-ASCII text for a file without UTF-8, the sentence of 6.2
  rule 4. A refusal puts the row's value back and shows the sentence in the description until the
  pointer moves on. **Read-only and greyed rows:** their controls disabled (`SetFlag(2, false)`),
  the value shown, the reason in the description; every change, Default Settings included, goes
  only to a row that is neither.

### 7.5 Descriptions, notices, Accept, Cancel, Default Settings

The description box shows, for the row under the pointer: the full label when the row's is
shortened; the status lines (the effect of 2.4, "Takes effect at the next start.", the
`EffectNote` or the close's write; an override; a greyed reason ("Needs Manage education on.",
"Needs Mode set to Log only or On."); a read-only reason; the note on the file's value of 4.5
until the row is changed; why the last Accept did not save it); the row's description; and where
the value lives ("Saved in SC4AutoSave.ini, [AutoSave], IntervalInMinutes."). Over no row: the
mod's description (a DLL's path when its declaration gives none) and what waits ("* Takes effect
at the next start: Save every, Fast save."). The text is measured with the wrapped ruler; when it
would pass the box's six lines, the description alone is cut at a word with "...", so the status
lines and the file line always show (G22). It needs no Expanded Tooltips. The page notice holds
the most serious page-wide note, error ("SC4Foo.ini cannot be read (the file is in use, error
32), so its settings cannot be changed here.") before warning before information. It takes as
many of that note's whole sentences as fit its one line, and the note below keeps only the rest,
so no sentence shows twice (seen doubled in game, 2026-12-20). A first sentence too long for the
line is cut at the last word that fits: the notice ends in "..." and the note below goes on from
there after "...", so the two read as one text. Shortening that sentence in the notice and keeping
the note whole below still showed most of it twice (the read-only note, seen in game the same day).
Only a first word too wide for the line leaves the note whole below. Every other note stays on the
page in full.

- **Edits stay in the window** for the whole opening, across pages; opening reads every shown file
  afresh (`menu-precedents.md` 3, GMCM issue 89) and lays the queue over it (6.3).
- **Accept** commits the focused field; a commit it refuses stops there, the window open with
  nothing saved and the refusal in the description. Then it writes every changed file and switch
  that may be written now (6.2, 6.5), each file read again just before, queues the rest and saves
  the queue once. If anything failed, the window stays open: failed rows get "!" and "Not saved:
  <reason>" and keep their pending values, their mods " !", written pages lose " *", and the
  notice box lists the failures, then what the rest did. A file refused whole gives each of its
  rows the file's sentence, which the notice says once, unless a row was refused for its own
  reason first: it keeps that, and the notice names it ("<Name>, <label>: Not saved: <reason>").
  A failed row that its file's problem made read-only is read again at the next Accept: saved
  once the problem is gone, failed again with its reason while it is not. If something was
  queued, changed or removed by another program meanwhile, or went to the VirtualStore, the
  notice box gives one sentence per item with OK ("SC4AutoSave: SC4AutoSave.ini is created when
  the game closes.", and the lines of 6.2 rule 9), then the window closes, then the change
  functions run (3.6), then our own log level. Before the notice shows, every changed mod's page
  is built again from its files and the saved queue.
- **Cancel** and Escape: nothing more is written or called; what an earlier Accept of this opening
  saved stays saved, and those mods are told at the close.
- **Default Settings**, the shown page only: every storing row takes its `Default`, overridden and
  `EnabledBy`-greyed rows included (their parent may come back on); hidden and read-only rows, the
  host "Create X.ini" row and the list's checkboxes stay. Nothing is saved before Accept, so
  nothing asks. Greyed while no row of the page takes a change: no settings, a build the
  declaration does not know, no session, or every row read-only or greyed.

**Keyboard and focus** (G19, G20). Modal as Play Options: paused, focus to the window, the
previous focus back after (`PlayOptionsWindow.cpp`, `Run`); the toolbar button cannot take the
focus, so the view keeps it. No button can hold the focus, and the arrows give it back at once, so
no hidden button clicks itself on Enter or Space (`toolbar-check.md`, "Missed"); fields, sliders
and dropdowns hold it as in 0.2.0's windows.
The root has `defaultkeys=yes`, so Escape at the root ends the dialog with `0x42B7C353`, counted as
Cancel. The root's procedure answers Enter (type 5, `0x0D`) and Space (`0x20`) itself and does
nothing with them, so a stray Enter never ends the loop. In a field, Enter commits it
(`0x9B1552D5`), and Escape (type 5, `0x1B`, answered by us) puts the text back and focuses the root
(`controls.md` 1.3). If the loop ends any other way while edits are pending, nothing is saved and
the log says "Mod Options closed without Accept; 3 changes were dropped." No Tab between fields
(the edit ignores it, `controls.md` 7) and no list keys in version 1.

## 8. Failure modes

| Failure | The player sees | Log |
|---|---|---|
| Game not 641, or Play Options not found (a UI mod) | No button; mods register as usual | warn once per view, with the ID |
| Plugin added while the game runs | Nothing until the next start | nothing (opening the log would empty or create it) |
| Icon buffer cannot be made; window script fails to build | The button without an icon; a game dialog "Mod Options could not open; see SC4OptionsAPI.log." | warn; error |
| Declaration file unusable or unreadable; declaration newer; rows left out | The next source's settings (the other declaration file, else the built-in entry), or none, with a Note naming file, line and field; the mod among those with settings, its page holding only "These settings need a newer SC4 Options API."; "2 settings in X.OptionsAPI.ini were left out; see SC4OptionsAPI.log." | warn once a session per source and problem (file, line, field), written once the log's level lets it through, so a problem added to a file later, or held back by a quieter level, is written at a later opening; debug for what was only ignored or put right |
| Registration refused, off the main thread or `Busy`; version outside a range or a build not in `DllSha256` (a DoE update) | Page from a file or built-in entry, or none; values read-only with the note of 6.4, the switch written alone | warn with the result; info; warn once a session for a DLL that cannot be hashed |
| Ini missing, with or without `_sc4pacnew`; mod not loaded | The notes of 6.3; changes queued or rows read-only | info at Accept and at the flush |
| A settings file over 1 MiB, access denied or locked; its read-only attribute | Its rows read-only with the reason; a page error note (6.2 rule 1) | warn once a session per file and reason, with the Windows error where there is one |
| UTF-16, duplicate target, unusual header | Those rows read-only with the reason | nothing when found; warn if Accept refuses a save for it |
| Byte order mark, stray lines, other duplicates; VirtualStore | A page note, writes go on; the twin's path and a summary item | nothing; info |
| Non-ASCII text for a file without UTF-8; other text the field refuses; a Flags name the row does not know | Refused in the field, the sentence in the description, and an Accept that committed it stays open with nothing saved; the row read-only naming it | info that Accept did not go on, warn if Accept refuses the row; nothing |
| A key changed by someone else meanwhile | Left as they wrote it; a summary item. A `Required` or `Hidden` key they removed is put back at its default when the file is written, the summary item saying so (6.2 rule 9) | warn: old, new and wanted values |
| A file that appeared or went while the window was open; a change that would not read back by its row's rules | "Not saved: X.ini was removed while Mod Options was open. Open Mod Options again to see it as it is now." / "Not saved: The change did not read back as intended, so X.ini was left as it was.", " !", window stays open, nothing written | warn |
| A changed row read-only at Accept (its file's problem, found after a failed Accept, not fixed) | "Not saved: <reason>", " !", window stays open | warn |
| Backup cannot be made | "Not saved: the backup could not be made (<reason>)", " !", window stays open, file untouched | error |
| Write failed or read back differs | "Not saved: <reason>", " !", window stays open, old bytes back | error, the key and both values |
| Process died mid-write | Next start: the file put back from `.previous`, a note on the Options API page | warn: file, intended and found lengths |
| An unreadable value in a file | `WhenMissing` and the row's note (4.5) | nothing |
| A change function crashes | The game crashes; Windows Error Reporting's box; Event Viewer's Application log, Application Error 1000, names the module | "Telling <mod> about N changes." just before |
| Loop ended without Accept while edits were pending | Nothing saved | warn: "Mod Options closed without Accept; 3 changes were dropped." |
| Queue cannot be saved | Changes needing it are refused: "This change cannot be kept: <reason>." | error |
| Queued item fails at shutdown; stale (its DLL, `_sc4pacnew` or loader ini gone); game crashed with a queue | Next start, Options API page: "1 change could not be saved; it is tried again when the game closes." / "The changes for X.dll were dropped: X.dll is no longer installed." or "X.ini is missing, and X_sc4pacnew.ini, which it was to be created from, is gone too, so the changes waiting for it were dropped.", for an item with the mod's switch "X.ini was created with the switch alone, as X_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options." ("could not be used" for a copy there that cannot give the file; "the file there before was removed" for a loader ini gone since Accept, with a switch off and no copy; "..., so it holds none of X's settings." for a creation asked for on the host row), or, for a creation that then failed, "The settings changes waiting for X.ini were dropped, as ..."; "X.ini was not created this time, as Pending.ini could not be saved first: <reason>."; a key the mod does not want added left out of a file made from the declaration's keys, or missing from the file written, "The change to Fixed in [Main] of X.ini was dropped: X_sc4pacnew.ini, which it was to be created from, was gone, so X.ini is created without Fixed, and X does not want it added." / "... dropped: X.ini has no Fixed, and X does not want it added." / "3 changes from the last session were saved at this start." | warn, kept queued; info for a DLL gone, warn for a copy gone or a change dropped; info |
| Switching off a needed DLL; same DLL in both folders | The notice box; a page note | info with the choice; warn |
| A second copy of SC4 Options API | The other copy listed without a switch, its page saying to keep one; only the first copy runs Mod Options | warn naming its path |
| An earlier write's record still waits (its target could not be read, or putting it back failed) | Nothing is written until the next start repairs it; the Options API page names the file and its backup, and says the waiting changes are tried at the next start | warn, error |
| Pending.ini cannot be read now | Every switch refused this session: "Pending.ini could not be read at this start, so no mod can be switched here until the next start: a change waiting in it could undo the switch. The Options API page says why."; every row whose save waits for the close read-only: "Pending.ini could not be read at this start, so changes that wait for the game to close cannot be kept until the next start. The Options API page says why." | warn |
| Something at the close the player must hear | Kept in LastClose.ini; the next start's Options API page says it | info |

## 9. Implementation plan

Riskiest unknowns first. Each step builds clean with MSVC and the MinGW check build, is committed,
and ends with a check; the user clicks through the in-game ones.

**Where in-game steps run** (G26). Every one starts the game through `tools/run-sc4.ps1`, so with
`-UserDir:S:\SimCity4Data\_ModdingData\`, and puts its probe DLLs, test inis and test mods in that
folder's `Plugins`. Each lists what it adds or changes there, copies those files to
`logs/<step>/` first, and **restores** them after: added files removed, changed ones copied back,
`SC4OptionsAPI\Pending.ini` and `Writing.ini` cleared. The game's own Plugins folder holds the
user's DLL mods beside SC4OptionsAPI.dll (approved there 2026-11-22): SC4AutoSave with its ini,
SC4CPUOptions, SC4GraphicsOptions, SC4DisableFpsLimits, scvk and others, but no SCD3D11. A test
mod that already sits there is never copied into the test `Plugins` as well, which would make the
both-folders case of step 5 by accident; such a mod is tested where it is. Any step that changes
a file in the game's own Plugins folder (SC4AutoSave.ini in steps 6 and 7, scvk.ini in step 9, the
game-folder cases of steps 5 and 8) asks the user first and puts the files back after.

1. **Toolbar button and an empty modal panel.** *In game*, both views: pitch, repaint, keys still
   reach the view after closing, reopened cities, a live resolution change, UI Translucency off.
   Touches nothing but our DLL.
2. **The generated window with dummy content**, all eleven parts in 13 rows, all three list labels.
   *In game* at 800x600 windowed and 2560x1440, with scvk and DirectX 7: build time, fit, no
   magenta, scrollbar steps, the three label colours; the wheel over labels, gaps, hover zones,
   scrollbars and every control; which mouse-move type reaches the filters of slider, dropdown,
   field and arrows; typing, Enter, Escape and focus lost with flags `0x400 | 0x8000`; a refill
   while a field has the focus; arrow clicks committing typed text and giving the focus back;
   Enter and Space at the root never ending the loop; no other control taking the focus; the
   slider's second `SetValue`; a ten-digit field; the last row's dropdown; Enter and Space on a
   focused slider and dropdown; the `ModOptions` cheat. Touches nothing.
3. **The watcher, with a probe DLL** logging its `OnStart`, `Enabled=false`, in the test
   `Plugins`. *In game*: writing `true` in place, growing and shrinking a file in place load
   nothing; creating any file there then loads it on the watcher's thread (proves the hold); a
   file created in our PostAppShutdown loads nothing. Restore: the probe and its ini removed.
   Outside the game: a manifest-less 32-bit program writing under Program Files (x86) sees
   `\VirtualStore\` from `GetFinalPathNameByHandleW`, and whether its first write, which creates
   the twin, fires a change notification on the real folder (`check/watch.py`, G28). Done on
   2026-12-16, every expectation met (6.3); the timeline is kept in `logs/`.
4. **`IniDocument`, `Declarations`, `PendingWrites` and the helper in `tests/`**, both compilers:
   every rule of 6.2, 4.5 and 4.6, the merging of 6.3, Flags, `WhenMissingKey`, the `DllSha256`
   check on a dummy file; the helper's reader and the plugin's give the same values on every case
   (G25). Read the game's `IsSwitchPresent(cIGZString const&, cIGZString&, bool)` (`cIGZCmdLine`
   slot `0x20`, `LaunchOptions.cpp:68-72`) and pin its match rule in the helper's tests (G16).
   Done on 2026-12-17: about 4,500 cases and 2.5 million checks pass under both compilers, 28
   findings of two reviews fixed; the helper and the plugin agree on every generated and
   real ini; the switch rule is in 2.5 (`work/is-switch-present.md`); the five entries of 4.7 and
   6.4 parse without a problem, kept as test constants for step 6. Decided on the way: `MatchCase`
   covers section names; a missing key's place (6.2 rule 8); a number with more places than
   `Decimals` is never the same as one the row stores, so `15` rewrites a file's `15.0`.
5. **The on/off list, the queue, the journal and crash recovery.** *In game*, with step 3's probe
   in the test `Plugins`: off, then on (no `OnStart` line until the next start); a DLL without an
   ini gets one at exit, and switched on again gets `Enabled=true` in it, never a deletion; off and
   on in one session leaves no queued item; kill the game after Accept with a queued creation and
   `Enabled=true`: the next log shows the creation applied and `Enabled=true` queued again; a
   Debug build's launch switch `-OptionsAPITearWrite` ends the process halfway through a write:
   the next start puts `.previous` back; failed loads in the COM list. With the user's approval
   for the game's own Plugins: the same DLL in both folders. Restore as above.
   Done on 2026-12-19: the I/O behind the pure parts (`IniFiles`, `WriteJournal`, `QueueStore`,
   `ModSwitches`, `PluginDlls`, `ModOptionsSession`) and the real mod list, reviewed by five
   reviewers with adversarial verification (34 findings, all fixed, then checked one by one),
   about 5,200 cases under both compilers. In game, six runs with probe DLLs in the test Plugins
   (`tools/watcher-probe/Step5-Plugins.ps1` stages and restores them; the checklist is
   `work/step5-ingame-checklist.md`), every expectation met: switches written at Accept for
   loaded DLLs and queued for the others, merges that leave nothing, creations and in-place
   writes at the close, the start's split after a kill, the torn write put back, the needed-mod
   notice, both copies of one DLL listed and loaded. Found on the way and fixed: a DLL without a
   director (SC4Fix) showed "(did not load)" though it runs (6.5); Escape on the notice kept the
   mod on but left its box drawn unticked. Added at the user's request: the separator between
   mods with settings and without (7.3). The game's path texts turned out to be UTF-8, which also
   fixed 0.2.0's preferences for a user folder with letters outside English.
6. **Registry, built-in entries, Checkbox, Number, Choice, Flags**, Accept, Cancel, Default
   Settings. *In game*, with the user's approval, on the SC4AutoSave in the game's own Plugins
   (its ini copied first): the interval changes one line (against `.previous`); with its ini moved
   aside and only an `SC4AutoSave_sc4pacnew.ini` there, the file is created at exit with all four
   keys, and at the next start the error box is gone. Restore its files.
   Done on 2026-12-20: the registry (declaration files beside a DLL, else the built-in entry),
   the five entries and our own, settings pages of every kind, Accept writing a file in place or
   queuing it for the close with the DLL's switch folded into its loader ini's save, Cancel and
   Default Settings. Written from a contract of headers by five agents, reviewed by five reviewers
   with adversarial verification (31 findings, 29 upheld and fixed), then three rounds of fixes
   and checks on the close's queue (copies gone or unusable, crashes mid-creation, a Pending.ini
   that cannot be saved), about 5,800 cases under both compilers. In game, three runs with probe
   declarations in the test Plugins (`tools/watcher-probe/step6/`, staged by
   `Step5-Plugins.ps1 -WithDeclarations`; the checklist is `work/step6-ingame-checklist.md`) and
   SC4AutoSave 1.2.0.0 in the game's folder: every kind shown and saved, the values 4.5 does not
   expect left alone, greying chains, a not-running mod's change written at the close, the log
   level changed at once both ways, SC4AutoSave's interval changing one line, its ini created at
   exit from sc4pac's copy (the error box gone at the next start), and its switch written into
   that ini and back. Found on the way and fixed: the page notice said its note twice (7.5).
7. **The remaining entries, and each mod reading what was written at its next start** (G27).
   *In game*, SCD3D11, Query UI Hooks and Render Services where they are installed (the test
   `Plugins` for those not in the game's folder), their inis copied first: SCD3D11 logs `[SC4D3D11][init]
   setting VSync = off (SCD3D11.ini)` (`Settings.cpp:126`) in `Logs\SCD3D11.log` beside the Plugins
   folder; SC4AutoSave shows no error box and saves at the new interval; Query UI Hooks with query
   sounds off plays none on a query; Render Services, with `ShowDemoPanel=true` set by hand so it
   draws a panel, draws it at the new scale and logs no "Invalid" line (`Settings.cpp:195`, `:241`,
   `:262`). DoE, with the
   downloaded release's hash compared with the entry first, in a running city: `[LotDemolition]`
   `Mode` and both lists changed, and within ten game days DoE logs `[LotDemolish] config loaded`
   with the new zones and reasons (`LotWatch.cpp:181-185`); `EducationReservePercent` added, and
   at the next month `[AutoFinance] config loaded` shows it; no "invalid" line from any section. A
   Notepad edit during the window is reported and kept; a read-only file refused. Restore every
   ini; DoE removed.
   Done on 2026-12-20: each entry checked against the released mod by five agents, each answer
   checked again by a second (`work/step7-check.json`), then four runs with the released mods in
   the test `Plugins` (`tools/stage-step7.ps1` stages them, keeps each run's logs and puts back the
   folders, the city and the renderer choice; the checklist is `work/step7-ingame-checklist.md`) and
   SC4AutoSave 1.2.0.0 in the game's folder, every mod reading at its next start what Mod Options
   wrote: SCD3D11 logged `setting VSync = off` and `setting MaxFPS = 20`, then `VSync off, frame
   limit: MaxFPS`; Render Services `FontSize=16, Theme=dracula, UIScale=1.5` with its panel redrawn;
   Query UI Hooks played no query sound; SC4AutoSave, with no error box, saved a minute apart; DoE's
   attested rebuild logged `[LotDemolish] config loaded` with the new zones and reasons at the city
   load and within a game day of a change, and `EducationReserve=12%`, at a later start too (run 3;
   run 2's start lines were lost when DoE trimmed its log at 5 MB), with no invalid line. A Notepad edit during the window was kept and reported, and a read-only file was
   refused at the opening and at Accept. Found and fixed on the way: GitHub's DoE download is now an
   attested rebuild, whose hash was added after `gh attestation verify` and a comparison of its
   sources with tag `v1.0.3`; SCD3D11's `LiveShadows` took every shadow away while scvk drew (seen in
   game), so its row warns; Render Services 0.9.1 and later accept 14 themes, all offered now, with
   0.9.0 read-only; Query UI Hooks joined the needed-by list; a note whose first sentence did not fit
   the notice showed twice (7.5). The known limits of hand-edited files are in 6.4.
8. **The API, the helper, the example mod**, with the ABI harness of `gzcom-services.md` 3.2 on
   the real header in all four pairings. *In game*, in the test `Plugins`: the example registers
   from PreFrameWorkInit (in the game folder too, with the user's approval; *unverified* so far);
   one call per Accept with only the `Now` row; without our DLL it runs on its ini; switched off,
   its own file gives the page; our DLL dropped in during play stays inert. Restore.
9. **Launch switches, then scvk** (10, its own session). *In game*: `-VSync:off` with SCD3D11 and
   scvk shows the row's `!`, saves the choice, reports no change; the helper's reading and the
   plugin's `IsSwitchPresent` agree, both logged, on `-VSync:off`, `-vsync:OFF`, `-VSync`,
   `-VSync:"off"` and `-VSync:` (G16).
10. **Docs and release**: `docs/mod-options.md`, an authors' guide (format, header, helper, sc4pac
    packaging), README status, `CHANGELOG.md` Unreleased, `docs/roadmap.md` (its "values saved in
    Documents" and "CPU cores and priority" lines give way to decisions 1 and 5), the MIT notice
    for `include/`, `examples/`, release 0.3.0.

## 10. What scvk needs

**Done in scvk** (part 1 of `scvk-brief.md`, committed there as `9f4dfa1` on 2026-12-16, tested in
game through temporary cheats; its report is
`scvk/external-files/context-files/mod-options-part1-report.txt`):

- `[scvk]` in `scvk.ini` holds `VSync` (default `true`), `LiveShadows` (default `false`) and
  `MaxFPS` (`off`, `0` as off, `screen`, or 1 to 255, higher clamped; missing means `screen`).
  scvk writes lower-case `true` and `false`, reads `on`, `off`, `true`, `false`, `enabled`,
  `disabled`, `1` and `0` in any case, cuts a trailing `;` or `#` comment, and takes a bare
  `-VSync` as on.
- Each records whether a launch switch decided it: `GetSettings().isVSyncSetByLaunchOption`,
  `areLiveShadowsSetByLaunchOption`, `IsMaxFpsSetByLaunchOption()`.
- Three functions for the change function, on the game's thread between frames, none writing
  `scvk.ini`, each refusing while its switch fixes it:
  - `SetVSyncEnabled(bool)`: at once, the swapchain made again after the next present.
  - `SetMaxFps(char const*)`, the ini's spellings: at once, the caps scvk owns rewritten on every
    call and an open city's current cap written into the simulator (`+0x84`). Caps
    sc4-disable-fps-limits changed stay as it set them, and only the present limit follows. When
    scvk does not draw this session, only the choice is kept.
  - `LiveShadowHooks::SetLiveShadowsEnabled(bool)`: the hooks can only go in at start. Started on,
    off and on again are at once (the LiveShadows cheat's pause, one shared state); started off,
    on waits for the next start; kept out by another plugin, it stays off.
    `LiveShadowHooks::Enabled()` says which.

**Left for part 2,** once `OptionsAPIMods.h` exists (plan step 8):

1. Copy `OptionsAPIMods.h` and the MIT `OptionsAPIScreen.h` and `OptionsAPIRenderer.h`; no helper,
   since scvk keeps its own reader. In PreFrameWorkInit, **whether or not scvk draws this start**
   (so the choice can be made before switching to Vulkan), and after the live shadow hooks went in
   or not, `RegisterMod` with a static's address, a declaration built once in a new
   `OptionsApiMods.cpp` from fixed text plus each row's `Effect` line (item 3), and a change
   function; log the result.
2. **The declaration:** `Name=scvk (Vulkan renderer)`, `File=scvk.ini` (scvk hard-codes it),
   `Section=scvk`, `CommentsAfterValues=Keep`, the Description "These apply when Vulkan draws.
   Graphic Options chooses the renderer.", and three rows: `VSync`, Checkbox, `Default=true`,
   `ReadOn=on,enabled,1`, `ReadOff=off,disabled,0`, `LaunchSwitch=VSync`; `LiveShadows`, the same
   with `Default=false` and its own switch; `MaxFPS`, Number field, `Minimum=0`, `Maximum=255`,
   `Choice=screen|Your monitor's refresh rate`, `Choice=off|The game's own limits`,
   `Default=screen`, `WhenMissing=screen`, `LaunchSwitch=MaxFPS`, described "0 also keeps the
   game's limits. A higher limit can slow a heavy city on Rhino and Cheetah." A missing
   `scvk.ini` is made from `scvk_sc4pacnew.ini` when sc4pac left one (6.3).
3. **Effects:** `VSync` and `MaxFPS` `Now` while scvk draws, `NextStart` when it does not;
   `LiveShadows` `Now` when `LiveShadowHooks::Enabled()`, else `NextStart`, with the
   `EffectNote` "Turning live shadows on takes effect at the next start, since their hooks only
   go in as the game starts." The change function calls the three set functions and skips the
   live work when scvk does not draw.
4. **The cheat:** the LiveShadows cheat changes the running state only, so the page, which shows
   the saved value, can differ from what this session runs with. Version 1 accepts that; a
   run-time state through `cIOptionsAPIMods2` (2.2, "Run-time states") would let scvk show "This
   session runs with live shadows off." Writing `scvk.ini` from the cheat is scvk's own choice.
5. **Switches:** scvk reads them from `GetCommandLineA` itself (`FindSwitch`), while the page asks
   the game's `cIGZCmdLine`; step 9 checks they agree, and scvk follows the game's rule where
   they do not.
6. **Check:** with SC4 Options API, three rows and `-VSync:off` shown as the override, each
   change applied at once where item 3 says so; without it, scvk reads the three keys.

## 11. Open questions

1. **A resource carrier**: the same text as `OPTIONSAPI RCDATA` in a mod's `.rc` travels with the
   DLL wherever sc4pac puts it. Proposed: read through a loaded DLL's module with `FindResource`,
   ranked between code and file; for a DLL that is off, from the file as data, the way
   `GetFileVersionInfoW` reads version resources, or by parsing its resource directory. Decision 8
   names only a file.
2. **sc4pac packaging:** a declaration file reaches the root only marked `isIni`, as `_sc4pacnew`,
   with a rename prompt; worth raising with memo33.
3. **Department of Efficiency's author:** offer the API (live changes; once buttons exist, one for
   its window), say our Play Options hides its button (`channel-sweep.md` 6), and ask for a version
   resource, which would replace the `DllSha256` list and its read-only pages after each update.
4. **In-game facts still open:** whether GOG's exe asks for elevation, which turns virtualization
   off; how the watcher behaves under Wine or Proton (harmless given the hold, G28); RGBA icon
   blending on the city bar; sc4pac symbolic links; what a city loses without each needed mod.
   (Failed loads in the COM library list: answered in 6.5, 2026-12-19.)
5. **Tutorials:** ignore the button and the `ModOptions` cheat during a city tutorial (proposed),
   or open the window?
6. **Version ranges:** SC4AutoSave before 1.2 and Query UI Hooks before 2.7, read at the tags
   before entries widen; each DoE release's hash, added as the entry is checked against it.
   (Render Services' 14 themes came in 0.9.1: answered in 6.4, 2026-12-20.)
7. **Smaller choices:** template pull requests for the helper; the MIT copyright line and a second
   LGPL licence for the existing two headers; the needed-by names checked, NAM warning harder.
8. **List colours:** the red entry in the sketch was an accident. Proposed to the user on
   2026-12-16: grey for a mod off or not running, red for one whose page has a problem, the
   highlight bar for the selected mod (7.3). Waiting for the user's word.

## Appendix: IDs

Drawn at random on 2026-12-16 and checked against this repository, scvk, gzcom-dll, the stock UI
scripts in `external-files/ui/` and every cloned mod source (no hit).

| What | ID |
|---|---|
| `GZCLSID_cOptionsAPIMods`, `GZIID_cIOptionsAPIMods`; reserved for `cIOptionsAPIMods2` (run-time states, buttons) | `0x6B557608`, `0xE90328E4`; `0xB2798B87` |
| Mod Options window script | `0x57FC6264` |
| Root, panel, title, boxes and the other fixed controls | `0x04120000` to `0x0412002F` |
| List row r, part p (checkbox 0, name 1, grey name 2, red name 3, hit zone 4) | `0x04121000 + 0x10 r + p` |
| Page row r, part p (the eleven parts of 7.4 in order) | `0x04122000 + 0x20 r + p` |
| Toolbar script, container, button; icon image key | `0x3460F41F`, `0x862ACADD`, `0xD4A37C7A`; `{46a006b0,e77e2d47}` |
| Example mod's director | `0xD8D06D71` |
