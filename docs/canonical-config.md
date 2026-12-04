# The canonical config format

A converted head-tracking mod keeps its settings in one INI dialect. This library has the one
reader, renderer and editor for it in each language. This page covers what the file looks like,
what a mod binds, what the config owner does at load, save and reload, the global defaults file
(Defaults.ini) that rows set to `default` read, what a player sees when an older file is
imported, the shared fixtures a port in another language runs, and the tooling that keeps the
fleet on the format.

The data behind the format is checked in, and code is generated from it. Nothing restates it by
hand:

| File | What it holds |
|------|---------------|
| `data/config-schema.json` | Every config concept: section, key, type, default, range, the comment written above it, and whether the canonical format writes it |
| `data/keys.json` | Every key name a hotkey value can use, with its Windows virtual-key code and its Unity `KeyCode` value |
| `data/config-format.json` | Which repos convert, which carry a legacy import, where each config file is committed and installed, and the approved normalisations and changes |
| `data/fixtures/canonical-ini/` | Byte fixtures that the C++ suite, the C# suite and any port run unchanged |

The C++ API is in `cpp/include/cameraunlock/config/` and `cpp/include/cameraunlock/input/`. The
C# API is in the `CameraUnlock.Core.Config` and `CameraUnlock.Core.Input` namespaces. Both
languages follow the same rules, use the same enum numbers and run the same fixtures.

## The file

### Where it lives

A converted mod keeps its settings in `CameraUnlock.ini`, in the folder its old config was in:
`BepInEx\config\CameraUnlock.ini` under BepInEx, `reframework\plugins\CameraUnlock.ini` under
REFramework. If the repo published a build before the canonical format, its old file (the legacy
file) stays where it is. The mod imports it once, while `CameraUnlock.ini` is absent, and never
writes, renames or deletes it, so an older build can still read it after a rollback. A new repo
puts `CameraUnlock.ini` in the folder its loader loads the mod from.

`data/config-format.json` records every config file of every converting repo:

- `committed`: the repo path of the rendered file.
- `installed`: each path the file takes relative to the game folder, one per store layout. Every
  one is named `CameraUnlock.ini`.
- `legacy_source`: the bare name of the legacy file in the folder of each installed path. It is
  set for exactly the repos in `legacy`.

A game with several config files gives each one its own entry and its own owner.

### What it looks like

This is the exact file the C++ and C# examples [below](#what-a-mod-binds) create at first launch.
A setting set to `default` takes its value from Defaults.ini, which every mod that keeps its
settings in `CameraUnlock.ini` reads for those rows (see
[The global defaults file](#the-global-defaults-file)):

<!-- file: data/fixtures/canonical-ini/example/CameraUnlock.ini -->
```ini
; Example Game head tracking settings.
; Comments start with ; and go on their own line. Text after a value is part of the value.
; Hotkeys are key names such as End, PageUp or Ctrl+Shift+Y. Separate several with commas; leave empty for none.
; A setting set to default takes its value from Defaults.ini, which every head tracking mod
; that keeps its settings in CameraUnlock.ini reads: %AppData%\CameraUnlock\Defaults.ini on
; Windows, $XDG_CONFIG_HOME/CameraUnlock/Defaults.ini (normally ~/.config/CameraUnlock) on
; Linux, under Wine and Proton too, and ~/Library/Application Support/CameraUnlock/Defaults.ini
; on macOS. The log names the file it read. Change a setting in Defaults.ini to change it in
; every game that has it set to default, or write a value here instead of default to change it
; for this game only.

[CameraUnlock]
; Written by the mod. Leave this section in place.
ConfigFormat=1

[Network]
; UDP port the mod receives tracker data on (OpenTrack protocol).
UdpPort=default

[General]
; true: head tracking is on when the game starts. ToggleKey turns it on and off.
EnableOnStartup=default
; true: yaw turns around the world's up axis. false: around the camera's own up axis.
WorldSpaceYaw=default
; true: turning your head turns the view.
; Tracking mode at startup, with PositionEnabled. The mode hotkey changes both.
RotationEnabled=default

[Position]
; true: moving your head moves the view.
; Tracking mode at startup, with RotationEnabled. The mode hotkey changes both.
PositionEnabled=default

[Hotkeys]
; Turns head tracking on and off.
ToggleKey=default
; Changes the tracking mode: rotation and position, rotation only, position only.
CycleTrackingModeKey=default
; Switches yaw between the world's up axis and the camera's own (WorldSpaceYaw).
YawModeKey=default

[Logging]
; true: write HeadTracking.log beside the game's executable.
WriteLog=false
```

### Layout

One renderer writes every file, so every file has the same shape:

1. A header of comment lines. `Render`, `RenderFresh` and the migration render all write it:
   - `; <display name> head tracking settings.`, with the game's name as `data/games.json`
     spells it.
   - A line saying comments go on their own line.
   - If the file has a hotkey row, a line on how hotkeys are written.
   - If the file has a global concept row not marked `PerGame`, the seven lines from the example
     above: what `default` means, where Defaults.ini is, and how to change a setting for every
     game or for this one.
2. `[CameraUnlock]`, a comment asking the player to leave it in place, and `ConfigFormat=1`.
3. The schema sections the mod has rows in, in the order of the schema's `sections` array
   (Network, General, Smoothing, Position, Hotkeys, Light), each with its concept rows in the order
   of the schema's `concepts` array and then the mod's own rows in that section, in table order.
4. The mod's own sections, in table order.

Each row is its comment lines (`; text`) and then `Key=value`. A blank line separates sections.
Lines end in CRLF, including the last, and everything the renderer writes is ASCII with no byte
order mark. A save may later write a string row's value as UTF-8 (see the editor's rules below).

A file holds only the rows the mod binds. A mod with no carried light has no `[Light]`, and one
whose mode control has two states has no `RotationEnabled`. Every bound row is written.

- A new file writes `default` on each global concept row not marked `PerGame`. The row then takes
  Defaults.ini's value, or its own default where Defaults.ini has none. A key the player deleted,
  or one a later version added, reads the same way.
- A migrated file writes `default` on such a row where the player never changed the setting from
  the legacy build's default, or where the imported value equals what `default` gives the row at
  that start. Otherwise it writes the value (see
  [What happens at the first launch](#what-happens-at-the-first-launch)).
- A `PerGame` row, a row of a concept that is not global (`CollisionMargin`, `CollisionChannel`)
  and a local row are never written as the token. They hold their value or, for an Engine row at
  its default, the comment described below.

An **Engine** row holds data about the game, such as an address, an offset, a vtable slot or a
collision channel, rather than a player preference. At its default it is written as a comment
showing the value, `; PovOffset=0x404`. The reader skips the comment, so the row reads its
default, and a later build that corrects the default reaches every player who never set it. Any
other value is written as an active line. Engine is a mark set on the row with the table's
`Engine()`. Whether a concept is global has nothing to do with it. `HeadTrackingConfigTable`
marks `CollisionChannel` Engine, so a game's file shows its channel at its default as
`; CollisionChannel=3`. `CollisionMargin`, which is not global either, is written as a value,
`CollisionMargin=10.0`. A fresh file (`RenderFresh`) writes a global concept row that a table
marks Engine and not `PerGame` as the active line `Key=default`, like every other such row. Both
forms read back as the row's default.

### Line grammar

The reader, the editor and core's scripts (`scripts/lib/canonical-ini.mjs`) share one grammar,
defined on bytes:

- **Unreadable files.** A file starting with a UTF-16 byte order mark (`FF FE` or `FE FF`), or
  holding a NUL byte anywhere, is unreadable, and nothing in it is read.
- **Encoding.** Nothing is decoded. A UTF-8 byte order mark at offset 0 is skipped. Bytes above
  0x7F and 0x1A are ordinary bytes in comments and string values.
- **Lines** end at CRLF, LF or a lone CR. Each line is trimmed of spaces and tabs, nothing else.
- **Comments.** A line whose first byte after trimming is `;` or `#`. There are no inline
  comments: `B=true ; note` has the value `true ; note`, which the bool codec then refuses.
- **Section headers.** A line starting `[` is a header named by the text up to its first `]`,
  trimmed. Text after the `]` is ignored with a diagnostic. A `[` line with no `]`, or with an
  empty name, opens no section: the keys below it, up to the next header, are reported and not
  read. A key above the first header is reported and not read.
- **Key lines** split at the first `=`. The key is the text before it, the value the text after
  it, both trimmed. A value may be empty. A line with no `=`, or an empty key, is reported and
  skipped. There are no quotes and no escapes.
- **Names** compare ASCII case-insensitively, sections and keys alike. Nothing else is folded.
- **Repeats.** Headers of one name are one section. A key set more than once in a section keeps
  its last occurrence, and one diagnostic names every line.

### Values

Every row has one codec, which both reads and writes its value. If the codec cannot read a value,
the row keeps its default and the reader reports a diagnostic naming the line, the value and what
was expected. Nothing is clamped: a number outside the row's range is invalid in the same way.
The reader never refuses a whole file over a value, so one bad value does not cost the player the
rest of the file.

A concept row also reads `default`, in any ASCII letter case. No codec sees it. It reads as the
row's default with no diagnostic, the same as a missing key. The row's default is its
[effective default](#the-effective-default) when the row follows Defaults.ini, and the table's
own default on a `PerGame` row and on a row of a concept that is not global. On a local row the
word is an ordinary value, which a string row stores and a bool row refuses. See
[The `default` token](#the-default-token).

| Codec | Written as | Read |
|-------|------------|------|
| bool | `true`, `false` | `true false 1 0 yes no on off`, ASCII case-insensitive |
| int | decimal, `-` only when negative, no leading zeros | `-?[0-9]+`, within the field's type and the row's range |
| hex32, hex64 | `0x` and upper-case digits, no padding: `0x404` | `0x` or `0X` and 1 to 8, or 1 to 16, digits of either case |
| float, double | the shortest `%.Ng` text in the C locale that reads back to the same bits, preferring one without an exponent, with `.0` added when it has no `.` or `e`: `1.0`, `10.0`, `0.15`, `1e-05` | `-?[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?`, correctly rounded; no `inf`, `nan`, leading `+`, leading or trailing `.`, comma or hex float; too large for the type, or not zero but rounding to zero, is invalid |
| string | as stored | the value's bytes, with no byte below 0x20 other than tab; C# also requires strict UTF-8 |
| enum | the row's PascalCase token: `UpdateCamera` | the row's tokens, ASCII case-insensitive; never a number |
| color | four floats `r, g, b, a`, each 0 to 1 | four comma-separated floats, each trimmed and 0 to 1 |
| list of hex32, hex64 or string | items joined by `, ` | split at `,`, each item trimmed and non-empty; an empty value is an empty list |
| hotkey | a key list, see [Hotkeys](#hotkeys) | see [Hotkeys](#hotkeys) |
| player list | numbers from 1 to 8 joined by `, `, in the order read: `2, 3`; empty for none | empty, or only spaces and tabs, is the empty list; otherwise split at `,`, each item trimmed of spaces and tabs and one or more ASCII digits for a number from 1 to 8 (`02` is 2); a number given twice is invalid |

`data/fixtures/canonical-ini/codecs/cases.tsv` tests every codec in both languages, except for
three values where .NET Framework does not follow the rules:

- Its float formatting is not always correctly rounded, so it can write a float's last digit
  differently from C++ and .NET 8: the float 1234.5677490234375 as `1234.5678` where the rule
  gives `1234.5677`, and 3451485.25 as `3451485.3` where the rule gives `3451485.2`. C++ reads
  either text as the same float.
- .NET Framework 3.5 reads the double `3e-324` as 0.

Its float parser is not correctly rounded either, so a hand-typed float with more digits than
core writes can read one step away from what C++ reads. Each language's own tests cover the
three values.

### Hotkeys

A hotkey value is a list of bindings separated by commas. Empty means unbound:
`ToggleKey=End, Ctrl+Shift+Y`. A binding is any of `Ctrl`, `Shift` and `Alt`, each at most once
and in any order, then one key, joined by `+`. Names are read ASCII case-insensitively, and the
same binding twice in one list is invalid.

The key is never a Ctrl, Shift or Alt key, however it is spelled: not `LeftShift`, `RightShift`,
`LeftControl`, `RightControl`, `LeftAlt` or `RightAlt`, and in a native mod not `0x10` to `0x12`
or `0xA0` to `0xA5`, with or without modifiers before it (`Ctrl+LeftControl`). Such a key goes
down before the key of any chord made with it, so a binding on it alone would fire on the way
into that chord, and then the chord's own binding would fire as well. C++
`input::FormatKeyBindings` and C# `KeyBindings.Format` throw for a binding whose key is a Ctrl,
Shift or Alt key, since no text they could write would read back.

The canonical text writes the modifiers as `Ctrl+Shift+Alt+` in that order, the key as
`data/keys.json` spells it, and `, ` between items, so `end,shift+ctrl+y` is written
`End, Ctrl+Shift+Y`.

The key names are Unity's `KeyCode` member names (`End`, `PageUp`, `F9`, `Alpha1`, `Keypad0`,
`UpArrow`), 334 of them in `data/keys.json`. A name has a Windows virtual-key code only where the
two mean the same key on every layout, so punctuation keys and mouse buttons have none. The two
dialects differ in one way:

- **Native mods** (C++ `input::ParseKeyBindings`) read the names that have a virtual-key code, and
  also `0x` with one or two hex digits from `0x01` to `0xFE`, for a key the table cannot name. A
  code with no name is written that way (`0xBA`).
- **Unity mods** (C# `KeyBindings.TryParse`) read the names that have a `KeyCode` value, and no
  numbers: a `KeyCode` value is not a virtual-key code (`End` is 279 to Unity and 0x23 to Windows),
  so a number would name another key than it does in a native mod.

A binding with modifiers fires when its key goes down while every modifier it names is held, on
either side. A binding without modifiers does not fire while Ctrl and Shift are both held.

Chords are ordinary items in the list, so a player can rebind or remove them like any other key.
There is no separate key for a chord: a canonical file has no key whose name starts with `Chord`,
and a mod's legacy import folds an old chord switch or chord letter row into its action's list.

C++ `input::RegisterKeyBindings` puts a list on a `HotkeyPoller` as one hotkey per distinct key,
so one press runs the action once however many items it matches. C#
`KeyBindingInput.IsTriggered` (`CameraUnlock.Core.Unity`) asks Unity's input the same question.

### A key the game takes

A default key list is the same in every game, so a player's Defaults.ini reaches all of them. A game
can still take one of those keys. It can act on a letter whatever else is held (Far Cry 6 opens its
Arsenal on `U` with Ctrl and Shift down), or give Ctrl or Shift a job of its own (Starfield's left
Ctrl toggles sneak). That hotkey row then becomes a `per_game` row with the game's own list, and
the keys in it follow these rules:

- **Measured in the game**, through isolated input (docs/isolated-input.md): hold and release each
  modifier on its own, then tap each chord with the pair held, with a capture after each. A
  modifier misbehaves when something is still changed after it is released. The game acts on a
  letter when anything at all happens.
- **The modifier pair is one for the whole mod.** `Ctrl+Shift`, or `Shift+Alt` where Ctrl
  misbehaves, or `Ctrl+Alt` where Shift does, or no chords where the replacement misbehaves too. An
  effect that ends when the key comes up is not misbehaviour.
- **The letter**, one action at a time in slot order (toggle, tracking mode, yaw mode, aim mode,
  fifth): the action keeps its own letter when the game does not act on it, and otherwise takes the
  first letter of `J, T, U, H, K, B, N` that the game does not act on and no action of the mod holds.
  With none left, the action's list is its nav-cluster key alone.
- **A nav-cluster key the game uses** is dropped from the list and not replaced.

The `per_game` entry's reason holds the measurement and the list the committed file has, and
`approved` is the date of the measurement. An entry that follows this rule needs no other approval.
Far Cry 6 is the worked example in `data/config-format.json`.

### The stamp and ConfigFormat

`[CameraUnlock]` is the stamp. A file is stamped when it has a line that opens a section named
`CameraUnlock` under the header rule above, so `[CameraUnlock] ; note` is stamped and
`; [CameraUnlock]` is not. The owner reads `CameraUnlock.ini` as canonical with or without the
stamp, and adds it at the next save that changes a row. Core's tooling uses the stamp to tell a
repo's committed canonical file from a legacy one. In a file that starts with a UTF-16 byte order
mark, the stamp is looked for in its UTF-16 text. That is the one place core decodes UTF-16.

`ConfigFormat` inside it is the dialect version, and 1 is the only version. It changes only when
the grammar or a codec changes in a way an older reader would misread. Adding concepts, rows, keys
or key names never changes it.

- Missing, not digits, or `0`: read as the current version with a diagnostic, and the next save
  writes `ConfigFormat=1`.
- Above the reader's version (a file written by a newer build, read after a rollback): read, with
  a diagnostic naming the value, and every save is refused, so an older build never rewrites a
  newer file.

The section's other keys are reserved for core: the reader draws no unknown-key diagnostic for
them, and a mod cannot put a row there.

### The canonical concept set

The concepts are the settings every mod spells the same way. 32 of them are global: a game's row
for one follows Defaults.ini unless the table marks it `PerGame()` (see
[Which rows follow it](#which-rows-follow-it)). `CollisionMargin` and `CollisionChannel` are not
global. Each holds a number in one engine's own units or channels, so the schema marks them
`"global": false` and every game keeps its own value. The schema sets `global`, true or false, on
every canonical concept, and the generator refuses a concept without it.

Below is core's table with all 34 concepts at their defaults. Both languages render it byte for
byte (`data/fixtures/canonical-ini/head-tracking/all-concepts.ini`). It is written with `Render`,
so every row shows its value, and `CollisionChannel`, the table's one Engine row, is a comment.
The same table's fresh render (`all-concepts-fresh.ini`, in the same folder) writes `default` on
every global row, `CollisionMargin` as its value and the same comment for `CollisionChannel`. The
comments are the schema's `file_comment`. A mod can replace one where its unit or behaviour
differs.

<!-- file: data/fixtures/canonical-ini/head-tracking/all-concepts.ini -->
```ini
; Fixture Game head tracking settings.
; Comments start with ; and go on their own line. Text after a value is part of the value.
; Hotkeys are key names such as End, PageUp or Ctrl+Shift+Y. Separate several with commas; leave empty for none.
; A setting set to default takes its value from Defaults.ini, which every head tracking mod
; that keeps its settings in CameraUnlock.ini reads: %AppData%\CameraUnlock\Defaults.ini on
; Windows, $XDG_CONFIG_HOME/CameraUnlock/Defaults.ini (normally ~/.config/CameraUnlock) on
; Linux, under Wine and Proton too, and ~/Library/Application Support/CameraUnlock/Defaults.ini
; on macOS. The log names the file it read. Change a setting in Defaults.ini to change it in
; every game that has it set to default, or write a value here instead of default to change it
; for this game only.

[CameraUnlock]
; Written by the mod. Leave this section in place.
ConfigFormat=1

[Network]
; UDP port the mod receives tracker data on (OpenTrack protocol).
UdpPort=4242

[General]
; true: head tracking is on when the game starts. ToggleKey turns it on and off.
EnableOnStartup=true
; true: yaw turns around the world's up axis. false: around the camera's own up axis.
WorldSpaceYaw=true
; true: turning your head turns the view.
; Tracking mode at startup, with PositionEnabled. The mode hotkey changes both.
RotationEnabled=true
; Milliseconds a tracker packet stays current. Once the tracker has sent nothing
; for this long, the mod stops following it until data arrives again.
DataFreshnessMs=500

[Smoothing]
; Smoothing when the tracker runs on this PC. 0 is the least, 1 the most.
LocalSmoothing=0.0
; Smoothing when the tracker is another device on the network, such as a phone.
; 0 is the least, 1 the most.
RemoteSmoothing=0.15
; How much the Accela filter smooths the trackers AccelaPlayers lists. 0 is the least, 1 the most.
Accela=0.75
; Players whose tracker is smoothed with Accela, such as 2, 3. Leave empty for none.
AccelaPlayers=

[Position]
; true: moving your head moves the view.
; Tracking mode at startup, with RotationEnabled. The mode hotkey changes both.
PositionEnabled=true
; false: while you aim down the sights, leaning keeps your eye on the sights.
; true: the weapon stays put and your head moves freely around it (true free look).
TrueFreeLook=false
; true, with TrueFreeLook=true: an aim marker shows where your shot will land while you aim down the sights.
; It does nothing while TrueFreeLook is false.
FreeLookMarker=false
; true: while you aim down the sights your head stops moving the view, apart from tilting it,
; so the sights sit in the centre as they do without head tracking. At the hip nothing changes.
StockSights=false
; How far, in metres, leaning left or right can move the view.
PositionLimitX=0.3
; How far, in metres, raising your head can move the view.
PositionLimitY=0.2
; How far, in metres, lowering your head can move the view.
PositionLimitYDown=0.2
; How far, in metres, leaning forward can move the view.
PositionLimitZ=0.4
; How far, in metres, leaning back can move the view.
PositionLimitZBack=0.1
; true: leaning stops at walls instead of moving the view through them.
; Only games whose mod sweeps the level for walls read this; the rest ignore it.
CollisionEnabled=true
; How far the view is held off a wall when you lean into it, in the game's own units.
CollisionMargin=0.1
; Which of the game's collision channels the wall check tests against.
; CollisionChannel=0
; How gently the view eases back out after a wall stopped a lean.
; 0 is the quickest, 1 the slowest.
CollisionReleaseSmoothing=0.9

[Hotkeys]
; Turns head tracking on and off.
ToggleKey=End, Ctrl+Shift+Y
; Changes the tracking mode: rotation and position, rotation only, position only.
CycleTrackingModeKey=PageUp, Ctrl+Shift+G
; Switches yaw between the world's up axis and the camera's own (WorldSpaceYaw).
YawModeKey=PageDown, Ctrl+Shift+H
; Cycles the aim mode: sights locked, free look with a marker, true free look, stock sights
; (TrueFreeLook, FreeLookMarker, StockSights).
TrueFreeLookKey=Insert, Ctrl+Shift+U
; Switches the view between first person and the game's own camera, where the game has first person.
FirstPersonKey=ScrollLock, Ctrl+Shift+B

[Light]
; How far the light turns for each degree your head turns.
; 1 matches the view, 0 keeps the light on your aim.
LightMultiplier=1.5

[View]
; The game's field of view in vertical degrees; 60 is about 91 horizontal at 16:9.
; 0 keeps the game's own. Scopes and zoom keep their share of it.
GameFov=0.0
; true (the default): lifts the game's own frame-rate limit where the mod can, at the game's normal speed.
; Set it false if another mod already unlocks this game's frame rate.
FrameRateUnlock=true
; true (the default): smooths the jagged edges of the game's 3D with FXAA where the mod can.
; It softens fine detail a little; set it false if the game already has anti-aliasing on.
Fxaa=true
; true: head tracking stays on in the game's cutscenes, where the mod can tell them apart.
; false holds the view at centre while one plays.
CutsceneTracking=false
; true (the default): the side mirrors show what is behind from where your head is, where the mod can draw them.
; Each mirror in view costs another pass over the scene; set it false to leave the mirrors as the game draws them. Read when the game starts.
MirrorsEnabled=true
; true (the default): a wide screen shows more of the scene at the sides, not black bars or a stretched picture, where the mod can; set it false to keep the game's own picture.
Widescreen=true
```

The ranges come from the schema's `range` field:

| Concept | Range |
|---------|-------|
| `UdpPort` | 1 to 65535 |
| `DataFreshnessMs` | 1 to 2147483647 |
| `LocalSmoothing`, `RemoteSmoothing`, `Accela`, `CollisionReleaseSmoothing` | 0 to 1 |
| The five position limits | 0 to 10 |
| `LightMultiplier` | 0 to 5 |
| `GameFov` | 0 to 140 |
| `CollisionMargin` | 0 with no upper bound (its unit is the engine's own) |
| `CollisionChannel` | none |

The five hotkey lists and `CollisionEnabled` start at the schema's `canonical_default`. The
`default` field and core's field initialisers, which the older flat readers use, are different:
`End` for `ToggleKey`, `PageDown` for `YawModeKey`, an empty `CycleTrackingModeKey` and
`CollisionEnabled` false. No flat reader reads `TrueFreeLookKey` or `FirstPersonKey`, so their
`default` and field initialisers are the same as their `canonical_default`.

`CollisionEnabled` starts on (collision rows ruling of 2026-09-26). It is global, so the value in
Defaults.ini reaches every game whose table binds the row. A game without a lean collision sweep
does not bind it. The margin and the channel a sweep uses stay each game's own. A table whose
`CollisionEnabled` row starts at `false` fails the fresh render's gate (`[Position]
CollisionEnabled defaults to false, and the schema to true`). The mod then either moves that
default to `true` or marks the row `PerGame()` under an owner-approved `per_game` entry.
`HeadTrackingConfigTable` starts the row at `true` whatever the config type's own initialiser
holds. A mod whose wall check has not been confirmed in game still runs it wherever the row
follows Defaults.ini ([The global defaults file](#the-global-defaults-file) describes the risk).

The tracking mode at startup is the pair `RotationEnabled` and `PositionEnabled`:

| `RotationEnabled`, `PositionEnabled` | Mode |
|------|------|
| `true, true` | rotation and position |
| `true, false` | rotation only |
| `false, true` | position only |
| `false, false` | no mode: the table reads both as their defaults and reports both lines |

A mode change always writes both. The mode is the only way to switch positional tracking off.
No setting keeps a game on rotation only whatever the pair says (owner ruling of 2026-09-26), and
a mod reads the mode's position channel wherever it would have read such a switch.

`TrueFreeLook` controls the lean while aiming down sights, in a shooter with an aim state and
positional tracking. `false` (sights locked) keeps the eye on the sight line. `true` (free look)
leaves the whole lean in place while the weapon stays put in the world. `TrueFreeLook`,
`FreeLookMarker` and `StockSights` together make the aim mode, the way the tracking mode is a
pair:

| `TrueFreeLook`, `FreeLookMarker`, `StockSights` | Aim mode |
|------|------|
| `false, false, false` | sights locked |
| `true, true, false` | free look with a marker: the mod draws an aim marker where the round will land while the sights are up |
| `true, false, false` | true free look |
| anything with `StockSights=true` | stock sights (the aim mode key writes it as `false, false, true`) |

`FreeLookMarker=true` with `TrueFreeLook=false` reads as sights locked with no marker, and the aim
mode key never writes that pair. A file with `TrueFreeLook=true` and no `FreeLookMarker` is true
free look. A file with no `StockSights` is in one of the first three modes.

Stock sights (owner ruling of 2026-10-04): while the sights are up, the head's yaw, pitch and
whole lean ease out and only roll stays, so the sight picture is the game's own. At the hip
nothing changes. The mod eases the pose on a second `AdsFade` fed
`StockSightsEngaged(mode, aiming)`. Its output multiplies yaw, pitch and the three lean axes
before anything else reads the pose. Roll is never scaled. For the lean hand-over, stock sights
counts as sights locked: `IsFreeLook` is true in the two free look modes only.

`ads/aim_mode.h` and `CameraUnlock.Core.Ads.AimModes` decode and encode the three values, step
the cycle (sights locked, free look with a marker, true free look, stock sights) and hold the four
labels.

`TrueFreeLook` is in `[Position]` because the lean is all it changes and it exists only where
positional tracking does. A key belongs in the section of its subject, as `CollisionEnabled`
does. `StockSights` also takes out yaw and pitch, but sits beside the other two so the three aim
mode lines are together in the file. A shooter binds the three and `TrueFreeLookKey` where the
mod can keep the sight line in sights locked, either from the game's aim state or by always
drawing the weapon from the leaned eye so it moves with the head (no-mans-sky). Where it can do
neither, it binds none of them. None has an alias. `true_free_look` is read only by a mod's legacy
import; in a canonical file it draws `MisplacedKey` and is not read. The older flat readers read
none of `TrueFreeLook`, `FreeLookMarker`, `StockSights` and `TrueFreeLookKey`.

`Accela` is how much the Accela filter smooths, 0 the least and 1 the most, default 0.75.
`AccelaPlayers` is the players whose tracker it smooths, a player list such as `2, 3`, empty for
none. Headstart writes both into a game's file. Both are global, so each follows Defaults.ini
unless the table marks it `PerGame()`. `AccelaPlayers` is the only concept that uses the player
list codec (`"codec": "player_list"` in the schema). Its field holds the list's canonical text, so
`3,02` in a file reads as `3, 2`. Core's `HeadTrackingConfigTable` binds them to
`HeadTrackingConfig::accela` and `accela_players`, and to `HeadTrackingConfigData.Accela` and
`AccelaPlayers`, but does not apply them: no core session runs the filter from these rows.
Neither has an alias, and the older flat readers read neither.

`FirstPersonKey` is the key list that switches the view between first person at the character's
eyes and the game's own camera, with an animated swoop, in a mod that has a first-person view.
It is one global setting, `ScrollLock, Ctrl+Shift+B` by default (B is from the fleet's spare
chord letters), so every such mod answers to the same key unless its table marks the row
`PerGame()`. Scroll Lock replaced Home, which opens Rockstar's Social Club overlay in GTA IV.
Core's `HeadTrackingConfigTable` binds it to `HeadTrackingConfig::first_person_key_name` and
`HeadTrackingConfigData.FirstPersonKeyName` but does not poll it: the mod that binds it acts on
it. Its aliases are `ToggleFirstPersonKey` and `FirstPersonToggleKey`. In a canonical file either
alias draws `MisplacedKey` and is not read. The older flat readers read none of the three
spellings.

The schema's other concepts stay in the schema so the older flat readers can still parse them.
The canonical format never writes them. Each has a `canonical_reason`, which the table's
`NonCanonicalConcept` diagnostic gives when a canonical file holds one:

| Concepts | Why the canonical format has no row for them |
|----------|----------------------------------------------|
| `YawSensitivity`, `PitchSensitivity`, `RollSensitivity`, `PositionSensitivityX/Y/Z` | The mod applies the head pose as the tracker sends it, with no sensitivity of its own |
| `InvertYaw`, `InvertPitch`, `InvertRoll`, `InvertPositionX/Y/Z` | The mod applies the head pose as the tracker sends it, with no axis inversion of its own |
| `ShowReticle`, `ReticleColor` | Whether a reticle is shown, and its colour, are not settings |
| `ReticleToggleKey` | The reticle has no toggle key |
| `PositionToggleKey` | `CycleTrackingModeKey` is the hotkey that switches positional tracking |
| `RecenterKey` | The mod keeps no centre of its own: the player centres the view in the tracker app |
| `AimDecoupling` | Aim is always decoupled: the aim stays with the mouse or controller while the head moves the view (owner ruling of 2026-09-26). No mod offers a way to couple it to the head |
| `PositionAllowed` | The tracking mode is the only way positional tracking is switched off: `PositionEnabled=false`, or the mode hotkey (owner ruling of 2026-09-26). The five games it was added for read the tracking mode's position channel instead |
| `TrackerPivotForward`, `TrackerPivotUp` | The neck pivot is not a setting: the tracker is authoritative (owner ruling of 2026-09-26). A game that shipped a pivot other than 0 (repo ships 0.08) keeps it in its own code through `PositionProcessor`'s pivot properties, as a shipped pose-shaping default that is not identity moves into the mod's code |

So the schema sections `[Sensitivity]`, `[Inversion]` and `[Reticle]` hold no canonical concept,
and no canonical file has them. Retired keys are not written either: `Smoothing` (and its alias
`SmoothingFactor`), and `LightFollowsHead` (with `FlashlightFollowsHead` and
`CompensateFlashlight`). Each still resolves, so a file that has one logs the schema's `advice`
for it and is otherwise ignored. A carried light now always follows the head, and
`LightMultiplier=0` pins the beam to the aim, which is all that turning the switch off ever did.

Deadzones, response curves, unit scales and axis signs a player can edit, and some sensitivity
spellings, were never schema concepts. The schema lists their spellings under
`non_canonical_keys` instead. They are not aliases: neither flat reader resolves them, and no
field is bound to them. A canonical file that holds one, in any section, draws the same
`NonCanonicalConcept` diagnostic with the group's `canonical_reason`. A group's sections hold
nothing else, so every key in one draws the group's reason however it is spelled, as well as the
section's own `UnknownSection`:

| `non_canonical_keys` | Sections | Spellings | Reason |
|----------------------|----------|-----------|--------|
| `Sensitivity` | `[Sensitivity]` | `RotScale`, `YawGain`, `PitchGain`, `RollGain`, `PositionSensitivity`, `Sensitivity`, `RotationSensitivity`, `RotationMultiplier`, `RotationGain`, `PositionMultiplier`, `PositionGain`, `LeanScale` | The mod applies the head pose as the tracker sends it, with no sensitivity of its own |
| `Inversion` | `[Inversion]` | `SignYaw`, `SignPitch`, `SignRoll`, `SignX`, `SignY`, `SignZ` | The mod applies the head pose as the tracker sends it, with no axis inversion of its own |
| `Deadzone` | `[Deadzone]` | `Deadzone`, `DeadzoneDeg`, `DeadzoneYaw`, `DeadzonePitch`, `DeadzoneRoll`, `YawDeadzone`, `PitchDeadzone`, `RollDeadzone`, `EnableDeadzone`, `DeadzoneMin`, `DeadzoneMax`, `Deadband`, `YawDeadband`, `PitchDeadband`, `RollDeadband` | The mod applies the head pose as the tracker sends it, with no deadzone of its own |
| `ResponseCurve` | | `ResponseCurve`, `YawCurve`, `PitchCurve`, `RollCurve`, `SensitivityCurve`, `CurveStrength` | The mod applies the head pose as the tracker sends it, with no response curve of its own |
| `PositionScale` | | `PositionScale`, `PositionScaleUU`, `PosScale`, `WorldScale`, `UnitsPerMeter`, `UnitsPerMetre`, `WorldUnitsPerMeter`, `WorldUnitsPerMetre` | The mod converts your head movement to the game's units itself, so the scale is not a setting |

Matching follows the schema: ASCII case, `_` and `-` are ignored, so `deadzone_yaw` is
`DeadzoneYaw` and `rot_scale` is `RotScale`. A section matches ASCII case-insensitively. The bare
`Yaw`, `Pitch` and `Roll` that mods wrote under `[Sensitivity]` and `[Deadzone]` are in no list,
because without a section they would belong to both. They draw the reason of the section they
are in.

The lists match these spellings and no others. A pose-shaping setting under a name no group lists
passes the table, apply and the lint as a game-local row. So a conversion that meets a new
spelling adds it to its group in core's schema, and never keeps a list of its own.

A bare noun cannot go into a group. metaphor-refantazio reads its unit scale as `[Position] Scale`,
and matching without sections would also catch spec-ops-the-line's `[FieldOfView] Scale` and
rv-there-yet's `[Reticle] Scale`, which are not pose shaping. The lint refuses a bare `Scale` in
any canonical file, but a table accepts it as a game-local row and apply reports a stray one as
`UnknownKey`. So that conversion folds the scale into code and drops the legacy value through
`LegacyPoseShaping` by hand, with no gate to check it.

Converting the tracker's metres to the game's units is the mod's boundary code, like its axis
signs. A scale the player can edit is a position sensitivity under another name. By the owner's
ruling of 2026-09-25, a conversion folds the shipped value into code as a constant and drops a
value the player changed, as it does for a sensitivity.

`LightMultiplier` is not pose shaping. It turns a carried light, not the view, and stays a
canonical concept.

### Game-local rows

Anything a mod reads that is not a concept is a local row: engine data, diagnostics, logging, a
feature of one game. When the row is added, the table refuses:

- a key name used anywhere else in the file, whatever the section, compared ASCII
  case-insensitively and counting `ConfigFormat`;
- a key that is any concept's key or alias under the schema's normalisation (case and `_` and `-`
  ignored), canonical, non-canonical or retired, or a spelling `non_canonical_keys` lists;
- a section or key that is not PascalCase ASCII letters and digits;
- a row in `[CameraUnlock]`, in `[Sensitivity]`, `[Inversion]`, `[Reticle]` or `[Deadzone]`, or in a section
  spelled like a schema section or an earlier local section with other letter case;
- a row with no comment, unless an earlier local row of its section is written above it and its
  comment covers both.

A local row goes in the schema section with the same subject when there is one (a position
feature under `[Position]`), and otherwise in a section of its own. The canonical config lint also
refuses a local key that is one of these bare nouns from the schema's `deliberately_unaliased`
list: `Enabled`, `Enable`, `Amount`, `Factor`, `Scale`, `Limit`, `Multiplier`, `Yaw`, `Pitch`,
`Roll` and `Position`. It also refuses any key whose name starts with `Chord` (see
[Hotkeys](#hotkeys)). It refuses no other spelling from that list.

## What a mod binds

### Config tables

A table lists the rows of one config file and binds each to a field of the mod's config type:
C++ `config::ConfigTable<Config>` (`config/config_table.h`), C# `ConfigTable<TConfig>`, where
`TConfig` is a class. A row's default is its field's value in the defaults instance the table is
built with, so the defaults stay in the config type.

- **Concept rows** name a concept and take its section, key, codec, range and comment from the
  schema. C++ checks the field's type at compile time (`FieldHoldsConcept`): `bool`, an integral
  type whose limits hold the concept's range (`std::uint16_t` holds `UdpPort`), `float` or
  `double`, or `std::string` for a key list. In C# the generated `ConfigConcepts` descriptor fixes
  the accessors' type.
- **Local rows** name their section, key, codec and comment.
- **Modifiers** apply to the last row added, or to the concept row `Select` names: `Comment`
  replaces a concept's comment, `Range` bounds an int, float or double local row, `Engine` makes
  the row an Engine row, `Writable` marks a row the owner's `Save` may change, and `PerGame` marks
  a global concept row whose default stays the game's own and never follows Defaults.ini.
  `PerGame` throws on a local row and on a concept that is not global, and each use needs an
  owner-approved `per_game` entry for the repo in `data/config-format.json`. `RotationEnabled` and
  `PositionEnabled` are one setting, so a table that binds both marks both `PerGame` or neither;
  apply and the fresh render throw on one alone.
- **Concepts that are not global.** A concept row for `CollisionMargin` or `CollisionChannel`
  defaults to the table's own value with no modifier. A margin in centimetres or one engine's trace
  channel number is the game's own value: Defaults.ini never reaches it, and the fresh render's
  gate does not apply to it. Whether such a row is an Engine row depends on the table's `Engine()`
  mark, as for any other row.

`ApplyCanonical(doc, table, config)` / `table.Apply(doc, config)` reads a parsed file into a
config. Every row starts from its default, and fields that no row binds are left alone. It
returns the table's diagnostics: an invalid value, an unknown section or key, a key in the wrong
section or spelled as an alias, a retired or non-canonical concept, a pair that names no tracking
mode. On a concept row, `default` in any ASCII letter case reads as the row's default with no
diagnostic. `default ; note` and `"default"` are ordinary values, and on a local row the word is
data.

`RenderCanonical(table, config, header)` / `table.Render(config, header)` writes a config as a
canonical file.

`RenderCanonicalFresh(table, header)` / `table.RenderFresh(header)` writes the defaults, with
every global concept row that is not `PerGame` as `Key=default`. It throws, naming the row, when:

- such a row defaults to anything but the schema's `default` (for a hotkey list, its
  `canonical_default`);
- the table binds `RotationEnabled` without `PositionEnabled`;
- the table marks one of that pair `PerGame` and not the other.

### HeadTrackingConfigTable

A mod that keeps its settings in core's config type does not write concept rows itself. C++
`config::HeadTrackingConfigTable<Config>({...})` (`config/head_tracking_config_table.h`) over
`HeadTrackingConfig`, and C# `HeadTrackingConfigTable.Create<TConfig>(...)` over
`HeadTrackingConfigData`, take the list of concepts the game implements and bind each to its
field in core's type. The mod then adds its local rows, on a config type derived from core's, and
its modifiers.

The list is explicit for two reasons. A file holds only what the mod binds. And a concept that
core adds later reaches a mod's file only when that mod names it, so it never breaks an existing
mod's committed file. An empty list or a concept named twice throws.

The defaults are the config type's own, except that the five hotkey lists and `CollisionEnabled`
start at their `canonical_default`. `CollisionChannel` is an Engine row, and `CollisionMargin` is
not. `LocalSmoothing` and `RemoteSmoothing` also set the copy the position settings hold.
`PositionLimitY` never sets `PositionLimitYDown`: no key takes its value from another. The
sensitivity and inversion fields of core's types have no row, so a canonical file never sets them
and they keep the defaults instance's values.

### Writable rows

The owner's `Save` changes only rows the table marks Writable. A change to any other row throws
and names the row. This is how a mod says which of its controls are saved:

- A tracking-mode control writes `RotationEnabled` and `PositionEnabled` together, so a table
  that has both must mark both Writable or neither; the owner refuses a table that marks one.
- The yaw-mode control writes `WorldSpaceYaw`, and the aim mode key (`TrueFreeLookKey`)
  writes `TrueFreeLook`, `FreeLookMarker` and `StockSights` together.
- A key list row is Writable where the mod lets the player choose its keys in the game, and the
  C interface's `cameraunlock_config_save_keys` and `_save_concept_keys` save it and put the new
  keys on the poller at once ([c-interface.md](c-interface.md)).
- The on/off toggle (End) is not saved: it changes only the session. `EnableOnStartup` is
  Writable only in a mod with a separate control that saves it, and the toggle still never calls
  `Save` for it.

### Options for a game's own options screen

Where a game has an options screen a mod can add a page to, the page is filled from the table.
So it cannot list a setting the file does not have, or leave out one that a later row adds. This
is C++ only so far (`config/config_table.h`), and available to any other host through the C
interface ([c-interface.md](c-interface.md#options)).

- `table.Options()` lists a `ConfigOption`, in table order, for each row that is Writable, is not
  an Engine row, and holds a bool, a whole number, a float or a word from a list (`BoolCodec`,
  `IntCodec`, `FloatingCodec`, `EnumCodec`). Marking a row Writable is what puts it on the page,
  since a page saves what it shows. A key list is never an option: one control cannot hold a list
  of keys and chords.
- `RotationEnabled` with `PositionEnabled` becomes the single option `TrackingMode`, and
  `TrueFreeLook`, `FreeLookMarker` and `StockSights` the single option `AimMode`, each a list of
  its modes. This happens where the table has every row of the mode and all of them are Writable.
  A mode's rows are never options on their own, so a page cannot write a pair that names no mode.
- A `ConfigOption` has the row's key as `id`, its `section`, a `label` made from the key
  ("Field of view" for `FieldOfView`, "Rewind 30s" for `Rewind30s`), the file's `comment` for a tooltip, a `kind`, `min` and
  `max`, a slider `step` (1 for a whole number, and for a float the power of ten nearest a
  fiftieth of its range) and an enum's `choices` as words.
- `table.OptionValue(config, option)` reads an option as one `double`: a bool as 0 or 1, a
  number, an enum as its word's place, a mode as its enumerator.
  `table.SetOption(config, option, value)` puts one in a config and throws
  `std::invalid_argument` for a value the option does not hold. A page saves with
  `owner.Save([&](Config& c) { table.SetOption(c, option, value); })`, after the mod has applied
  the value to the running game, as for any other control.

A save from the page works like a save from a hotkey: a row that held `default` is written as its
value and stops following Defaults.ini ([Saves and toggles](#saves-and-toggles)). The game's own
screen may keep a copy of what it shows in a file of its own. The mod never reads that copy, and
fills the screen from the owner's values each time it opens.

### The committed file

A converted repo commits its table's fresh render (`RenderCanonicalFresh(table, header)` /
`table.RenderFresh(header)`) at the `committed` path that `data/config-format.json` records,
marked `-text` in `.gitattributes`. The repo's render test compares the two byte for byte, so the
committed file cannot drift from the code. The owner creates the same bytes at first launch
wherever the runtime writes every value's text the way the test did. A C# mod on .NET Framework
can differ in the last digit of a float, as [Values](#values) describes. `pixi run render-config`
rewrites the file after a change to a row, a comment or a default (see [Tooling](#tooling)).

### C++ example

A native mod with core's config type and one local row. The code below is compiled and run by
`cpp/tests/canonical_config_example_tests.cpp`, with the config type in
`cpp/tests/canonical_config_example.h`. `pixi run check` fails when this page no longer matches
those files.

<!-- excerpt: cpp/tests/canonical_config_example.h -->
```cpp
struct ModConfig : cameraunlock::HeadTrackingConfig {
    bool write_log = false;
};
```

<!-- excerpt: cpp/tests/canonical_config_example_tests.cpp -->
```cpp
ConfigTable<ModConfig> ModConfigTable() {
    ConfigTable<ModConfig> table = HeadTrackingConfigTable<ModConfig>(
        {Concept::UdpPort, Concept::EnableOnStartup, Concept::WorldSpaceYaw, Concept::RotationEnabled,
         Concept::PositionEnabled, Concept::ToggleKey, Concept::CycleTrackingModeKey, Concept::YawModeKey});
    table.Select(Concept::WorldSpaceYaw).Writable()
        .Select(Concept::RotationEnabled).Writable()
        .Select(Concept::PositionEnabled).Writable();
    table.Local("Logging", "WriteLog", &ModConfig::write_log, BoolCodec(),
                "true: write HeadTracking.log beside the game's executable.");
    return table;
}
```

The owner is built once, before anything reads the file. It takes the file's full path (in the
test `dir` is a scratch folder; a mod uses the folder its loader loads it from) and where
Defaults.ini is (in the test a scratch file; a mod passes `DefaultsFile::PerUser()`). `Load` runs
on the mod's init thread, never in `DllMain`. `Save` runs where the hotkey fired, after the mod
has applied the new value to its running state:

<!-- excerpt: cpp/tests/canonical_config_example_tests.cpp -->
```cpp
ConfigOwnerOptions<ModConfig> options;
options.path = (dir / L"CameraUnlock.ini").wstring();
options.table = ModConfigTable();
options.header.display_name = "Example Game";
options.defaults = DefaultsFile::At((dir / L"global" / L"Defaults.ini").wstring());
ConfigOwner<ModConfig> owner(std::move(options));

ConfigLoadResult<ModConfig> loaded = owner.Load();
const ModConfig& config = loaded.config;
cameraunlock::input::KeyBindingsParseResult toggle = cameraunlock::input::ParseKeyBindings(config.toggle_key_name);

ConfigSaveResult saved = owner.Save([](ModConfig& c) { c.world_space_yaw = false; });
```

On the first launch `loaded.status` is `Created` and the folder holds the file shown
[above](#what-it-looks-like). The save changes the `WorldSpaceYaw` line and nothing else, and the
next launch loads `Canonical` with the saved value. A mod with a published pre-canonical build
also sets `options.import` and `options.legacy_path` (see [The legacy import](#the-legacy-import)).

### C# example

The same mod in C#. `csharp/src/CameraUnlock.Core.Tests/Config/CanonicalConfigExample.cs`
compiles and runs it under xunit on .NET 8, and `CameraUnlock.Core.FrameworkTests` runs it on
.NET Framework 3.5 and 4.7.2, so it is C# 7.3 that builds on net35:

<!-- excerpt: csharp/src/CameraUnlock.Core.Tests/Config/CanonicalConfigExample.cs -->
```csharp
public sealed class ModConfig : HeadTrackingConfigData
{
    public bool WriteLog { get; set; }
}

public static ConfigTable<ModConfig> ModConfigTable()
{
    return HeadTrackingConfigTable.Create<ModConfig>(ConfigConcepts.UdpPort, ConfigConcepts.EnableOnStartup,
            ConfigConcepts.WorldSpaceYaw, ConfigConcepts.RotationEnabled, ConfigConcepts.PositionEnabled,
            ConfigConcepts.ToggleKey, ConfigConcepts.CycleTrackingModeKey, ConfigConcepts.YawModeKey)
        .Select(ConfigConcepts.WorldSpaceYaw).Writable()
        .Select(ConfigConcepts.RotationEnabled).Writable()
        .Select(ConfigConcepts.PositionEnabled).Writable()
        .Local("Logging", "WriteLog", c => c.WriteLog, (c, v) => c.WriteLog = v, new BoolCodec(),
            "true: write HeadTracking.log beside the game's executable.");
}
```

<!-- excerpt: csharp/src/CameraUnlock.Core.Tests/Config/CanonicalConfigExample.cs -->
```csharp
var owner = new ConfigOwner<ModConfig>(new ConfigOwnerOptions<ModConfig>
{
    Path = Path.Combine(dir, "CameraUnlock.ini"),
    Table = ModConfigTable(),
    Header = new RenderHeader("Example Game"),
    Defaults = DefaultsFile.At(Path.Combine(Path.Combine(dir, "global"), "Defaults.ini")),
});

ConfigLoadResult<ModConfig> loaded = owner.Load();
ModConfig config = loaded.Config;
bool parsed = KeyBindings.TryParse(config.ToggleKeyName, out var toggle, out var error);

ConfigSaveResult saved = owner.Save(c => c.WorldSpaceYaw = false);
```

A mod passes `DefaultsFile.PerUser()` where the test passes a scratch file. A Unity mod calls
`Load`, `Save` and `Reload` on the main thread, where its hotkeys fire.

### REFramework mods

REFramework mods read their config through core's `PluginConfig`, so their table and their legacy
import are core's too. A mod converts by setting `PluginConfigSchema::canonicalConfig` and
`PluginModDescriptor::gameName`, which `PluginMod::Initialize` then requires. Fields are only ever
appended to `PluginConfigSchema`, because every mod initialises it positionally. `trueFreeLook`
and `leanCollision` come after `canonicalConfig`.

`PluginConfigTable(schema)` (`reframework/plugin_config_table.h`) binds:

- `UdpPort`, `EnableOnStartup`, `WorldSpaceYaw` (Writable), the smoothing pair, `PositionEnabled`
  (Writable), four position limits and the three hotkey lists;
- a local `DiagnosticMarkerKey` when the schema has a diagnostic marker key;
- the light rows when the schema has a flashlight;
- `TrueFreeLook`, `FreeLookMarker` and `StockSights` (all Writable) and `TrueFreeLookKey` when the
  schema sets `trueFreeLook`;
- `CollisionEnabled`, `CollisionMargin` and `CollisionReleaseSmoothing` when it sets
  `leanCollision`.

The tracking mode control has two states, so there is no `RotationEnabled`.

With `trueFreeLook`, the bootstrap registers the `TrueFreeLookKey` list on
`PluginMod::CycleAimMode`. That applies the next of the four aim modes, logs it, and saves
`TrueFreeLook`, `FreeLookMarker` and `StockSights` in one save. Where the pipeline has `isAiming`,
it eases yaw, pitch and the lean out in stock sights while the sights are up.

`PluginConfigLegacyImport(schema)` is the import. `PluginConfig::Read`, which it calls, is
frozen. Read replaces a hotkey code that `IsBindableVirtualKey` refuses (one outside 0x01-0xFE,
or a Ctrl, Shift or Alt key) with the row's default, so the import gives that default beside the
chord and applies neither N1 nor N3.

With the flag set, `PluginMod` keeps the settings in `reframework\plugins\CameraUnlock.ini`,
beside the plugin DLL. While `CameraUnlock.ini` is absent it imports
`PluginModDescriptor::configFileName` (`HeadTracking.ini` by default) from the same folder, and
never writes that file. The import compares every row the legacy file can hold, except
`DiagnosticMarkerKey`, with `PluginConfig::SetDefaults` through `LegacyFollowsDefaultsIni` (the
mode as `PositionEnabled`, a hotkey as its code). So a row the legacy file does not hold, or
holds at that value, migrates as `default`. No legacy file held `TrueFreeLook`,
`FreeLookMarker`, `StockSights`, `TrueFreeLookKey`, `CollisionEnabled` or
`CollisionReleaseSmoothing`, so the import leaves each of them to Defaults.ini. `CollisionMargin`
is not global and keeps the table's own default.

The one exception is Insert, which `TrueFreeLookKey` uses. Where the legacy file put the toggle,
the tracking mode key, the yaw mode key or (with `diagnosticMarkerKey`) the diagnostic marker key
on Insert, that action keeps Insert and `TrueFreeLookKey` is written as `Ctrl+Shift+U` alone, so
one press does not fire both.

With the flag unset, a mod reads, migrates and writes `configFileName` as it did before.

## The config owner

`ConfigOwner<Config>` (C++ `config/config_owner.h`) and `ConfigOwner<TConfig>` (C#) are the only
reader and writer of a config file. Each file has one owner, built before anything reads the file,
and nothing else reads or writes it.

- The owner writes only the config file and, where none exists yet, Defaults.ini. It never writes
  the legacy file.
- It writes only through the checked file writer, which never opens the live file for writing. It
  writes a temporary file beside it and swaps it in whole, or creates the file only where none
  exists.
- It reads and writes on Windows, including under Wine and Proton. Off Windows the C# owner reads
  the file, imports the legacy file in memory and reads Defaults.ini, but writes nothing: it loads
  `ReadOnly` (6) and refuses every save.

The reader, the table, the codecs and the renderer are pure and run anywhere.

The options are set by member (C++) or property (C#), never positionally, so adding an option
later changes no mod's code:

| C++ | C# | |
|-----|----|-|
| `path` | `Path` | The file's full path. Required. C++ takes it as a wide string, with no ANSI overload |
| `table` | `Table` | The mod's table. Required |
| `import` | `Import` | The frozen legacy import, empty (C++) or null (C#) for a mod that never published a pre-canonical build |
| `legacy_path` | `LegacySourcePath` | The legacy file the import reads, as a full path, normally in the folder of `path`: the file the game's last pre-canonical build read, which is the entry's `legacy_source` in `data/config-format.json`, for example `HeadTracking.ini` or a BepInEx plugin's `<GUID>.cfg`. Required with an import and refused without one |
| `header` | `Header` | What the renderer writes above the settings: the display name. Required |
| `status_sink` | `StatusSink` | Optional. Shows the player a one-line message, run after the owner releases its lock |
| `defaults` | `Defaults` | Where Defaults.ini is: `DefaultsFile::PerUser()` / `DefaultsFile.PerUser()` in a mod, `DefaultsFile::At(path)` / `DefaultsFile.At(path)` with a scratch path in every test. Required. A helper that builds the options for the mod and its tests takes it as a parameter |

The constructor throws for:

- a missing or relative path;
- missing `defaults`;
- a table that has both `RotationEnabled` and `PositionEnabled` and marks only one Writable;
- a table whose fresh render refuses it (a global concept row not marked `PerGame` whose default
  is not the schema's, or `RotationEnabled` without `PositionEnabled`);
- a header the renderer refuses;
- an import without a legacy path, or a legacy path without an import;
- a legacy path naming the config file itself (compared without case).

The C++ owner also throws for a table with no rows.

`DefaultsFile.PerUser()` / `DefaultsFile::PerUser()` finds the player's own Defaults.ini by the
rules of [Where it is](#where-it-is). `DefaultsFile.At(path)` / `DefaultsFile::At(path)` names one
file for a test. It takes a fully qualified path and uses it as it is, and throws for any other
path (C# `ArgumentException`, C++ `std::invalid_argument`). C# also throws `ArgumentNullException`
for null, and C++ throws for an empty path. A default-constructed C++ `DefaultsFile` names no
file, and an owner or a `PluginMod` given one throws. The owner reads the file wherever it runs,
and creates it only where it writes: on Windows, including under Wine. Off Windows the C# owner
is read only, so it creates neither Defaults.ini nor the config file, even at an `At` path.

### Load

`Load()` returns the status, the config the session runs on, the reader's and table's
diagnostics, the lines for the mod's log and, when the load was not usable, the message for the
player. The owner logs nothing itself. It returns the lines so a mod can load before its logger
is up and write them afterwards. The status numbers are the same in both languages.

| Status | When | The session runs on | Saves this session |
|--------|------|---------------------|--------------------|
| `Canonical` (0) | The config file exists and is readable, stamped or not (for an unstamped one the log says the next save stamps it) | the file | yes |
| `Migrated` (1) | There was no config file, and the legacy file was imported into a new one this launch | the imported settings | yes |
| `Created` (2) | There was no config file and no legacy file, and the rendered defaults were written, never over a file that appeared meanwhile | the defaults | yes |
| `Deferred` (3) | An import or creation could not finish, or the config file or the legacy file could not be opened | what the import gave, or the defaults | no |
| `LegacyRefused` (4) | The import refused the legacy file, as the published build did | what the import gave; the mod does what its published build did on that refusal | no |
| `Unreadable` (5) | The config file is saved as UTF-16 or holds a NUL byte | the defaults | no |
| `ReadOnly` (6) | C# only, off Windows: the config file was read, the legacy file imported in memory, or neither exists; nothing is written | the file, the import or the defaults | no |

`Load` finds Defaults.ini, creates it where it may, and reads it before it opens the config file.
"The defaults" in the table above are the effective defaults: Defaults.ini's values on the rows
that follow it, and the table's own on the rest. The load's log starts with the Defaults.ini line
and ends with lines naming where this game's rows came from and each refused value the game
would take (see [What the log and the player are told](#what-the-log-and-the-player-are-told)).
The status sink gets the config file's message for `Deferred`, `LegacyRefused`, `Unreadable` and
`ReadOnly`, and then at most one message about Defaults.ini, so it can be called twice in one
`Load`. Nothing about Defaults.ini changes the status.

`ReadOnly` replaces `Canonical`, `Migrated` and `Created` when the C# owner runs where
`Environment.OSVersion.Platform` is not `Win32NT`. The other statuses keep their numbers there.
Since nothing is created, a legacy file is imported and read back in memory at every start. The
log line and the message are both `Settings are read but not saved on this system: this version
saves settings only on Windows, including under Wine and Proton. Changes made in game last until
the game closes.`

While the config file exists, the import never runs and the legacy file is never opened. When a
legacy file is also present, the log says so:
`<path>: settings are read from this file. <legacy path> is left as it was and is not read.`
A config file the owner cannot open is deferred on the defaults, and nothing is imported.

### Save

`Save(change)` passes `change` the settings read from the file as it is now, and the change sets
the new values. The owner then:

1. checks that only Writable rows changed;
2. builds one edit: both mode rows when either changed, and each Writable aim mode row of
   TrueFreeLook, FreeLookMarker and StockSights when one of them changed;
3. runs the editor;
4. reads the edited bytes back through the table, where only the changed rows may differ;
5. writes exactly those bytes, and only if the file still holds the bytes it read.

The check in the last step and the replacement are two separate operations, not a
compare-and-swap, so a program that writes the file between them gets overwritten. A change that
leaves every row as it was writes nothing and reports `Saved`.

| Status | Meaning |
|--------|---------|
| `Saved` (0) | The file holds the new values |
| `NotSaved` (1) | Nothing was written, and the file is as it was. The result has the reason and the OS error |
| `Uncertain` (2) | Windows started replacing the file and did not finish, and the checked writer could not finish it either. The reason names the file and the kept temporary that holds the new contents |

It saves only a readable file whose `ConfigFormat` is not newer than the build's. An unstamped
file gets its `[CameraUnlock]` section in the same write. The legacy file is never edited. `Save`
does not create a missing file: the next `Load` creates it. After a `Deferred`, `LegacyRefused`
or `Unreadable` load, every save is `NotSaved` until a `Reload` applies a readable file. `Save`
never rolls back and never retries. The mod applies the new value first, and if the save fails
the session keeps running on the new value.

One step inside a save is retried. Windows can briefly refuse to replace the file and leave both
it and the save's temporary file as they were: with `ERROR_SHARING_VIOLATION` while another
program holds the file open without delete sharing, and with `ERROR_UNABLE_TO_REMOVE_REPLACED`
when the save can see no such program. On a loaded Windows 11 machine, 35 of 24000 replacements
failed with the second error; 34 succeeded on the next call and one on the call after. So after
either error the checked writer waits 20 ms, reads the file again, and replaces it only if it
still holds the bytes the save read. It makes ten attempts in all before the save is `NotSaved`
with that error. If an editor changed the file in the meantime, the save is `NotSaved`, as at any
other time.

If a save finds the file was written since the owner last read it (an editor saved it and the
mod's watch has not looked yet), it edits the file as it is now, so the editor's rows stay. It
leaves `FileChanged` true, so the next `Reload` reads those rows and is `Applied`.

The file is read over the session's Defaults.ini values, both for the starting point given to the
change and for the read-back. In the read-back, every row the save did not edit must read from
the same source as before, so a row holding `default` stays `default`. A row that held `default`,
or had no line, is written as its value. The result's log, which a mod writes for `Saved` too,
says `<path>: WorldSpaceYaw=false is now set for this game, and no longer follows Defaults.ini.`
Defaults.ini is never written, and an unreadable or missing Defaults.ini changes nothing about
saving. After a C# `ReadOnly` load every save is `NotSaved` with `Settings not saved: this version
saves settings only on Windows.` The change still runs first, so one that edits a row not marked
Writable throws there, as it does on Windows. See [Saves and toggles](#saves-and-toggles).

### Reload and FileChanged

For a mod that watches its file, `FileChanged()` compares the last write times of the file and of
Defaults.ini with the ones the owner recorded at its last load, reload or save. A save records
its write only when the file had not been written since the owner last read it. `Reload()` reads
Defaults.ini again where `Load` found it, then reads the config file over its values. It never
writes and never runs the import:

| Status | Meaning |
|--------|---------|
| `Unchanged` (0) | The file holds the bytes the owner last created or saved, and Defaults.ini gave no values an `Applied` reload has not yet read the file over |
| `Applied` (1) | The file was read as canonical, stamped or not, over Defaults.ini's current values, and the result holds its settings |
| `Unreadable` (3) | The file is missing, or it or its write time could not be read. The mod keeps the settings it has, whatever Defaults.ini did |

There is no status 2. `Reload` never reads the legacy file, so it has no status for one. The
number stays unused so the others keep the same numbers in both languages. What `Reload` does with a
Defaults.ini that changed, went missing or cannot be read is under
[Reload, FileChanged and Defaults.ini](#reload-filechanged-and-defaultsini).

### Threading

- One lock serialises `Load`, `Save`, `Reload` and `FileChanged`. It does not coordinate separate
  processes. The status sink runs after the lock is released.
- `Load` imports and creates files, so it must not run under the loader lock: call it from the mod's init
  thread, never from `DllMain`.
- `Save` is synchronous. Call it from the `HotkeyPoller` thread or another thread that is not
  drawing a frame, never from a per-frame path. A Unity mod calls it on the main thread, one write
  per key press.
- Where a mode change is applied on the render thread (through `input/deferred_actions.h`), the
  hotkey callback on the poller thread computes the next mode from the one the render thread last
  applied, stores it as the desired mode, requests the apply, and saves. Computing from the
  applied mode means two presses before one frame count as one step. Core's REFramework
  `PluginMod` does exactly this.

## The global defaults file

### What it is and who reads it

Defaults.ini is a file in the player's profile or config folder (see [Where it is](#where-it-is))
with a value for every global concept. A global concept row in a game's `CameraUnlock.ini` takes
its value from Defaults.ini when it holds `default`, has no line, or holds a value its codec
refuses. So a player sets a preference once for every game that reads the file. A value written
in a game's `CameraUnlock.ini` changes that game only.

Every head tracking mod that keeps its settings in `CameraUnlock.ini` through core's config owner
reads it: a C# or C++ `ConfigOwner`, or core's REFramework `PluginMod` with `canonicalConfig` set.
No other mod does. The six repos `data/config-format.json` lists as `exempt` (beamng-drive,
fusion-360, minecraft-java-edition, ni-no-kuni-wrath-of-the-white-witch, outer-wilds and
the-pathless) never read it. Neither does a repo that has not converted, or a build of a
converted repo from before its conversion. Every text a player is given says this as a
condition: the header of every rendered file, the README config block and the changelog
template.

### Which rows follow it

32 of the 34 concepts of [the canonical concept set](#the-canonical-concept-set) are global,
`CollisionEnabled` and `CollisionReleaseSmoothing` included (owner answers of 2026-09-25,
collision rows ruling of 2026-09-26). The schema sets `global`, true or false, on every canonical
concept, and `CollisionMargin` and `CollisionChannel` are false. A margin in the engine's own
units, or a channel number, means something different in every engine, so each game keeps its
own and Defaults.ini has no line for either.

The only other exception is a row the table marks `PerGame()`, which needs an owner-approved
entry for that repo in `data/config-format.json` `per_game`. Such a row's default is the table's
own, `default` on it reads that default, and Defaults.ini never reaches it. A concept that is not
global is never a `per_game` entry, and `PerGame()` throws on its row. A table that binds both
`RotationEnabled` and `PositionEnabled` marks both `PerGame()` or neither. A game's local rows
never take a value from Defaults.ini.

In the table, a row that follows Defaults.ini must default to the schema's value (its
`canonical_default` where it has one). That is what the game runs on whenever Defaults.ini gives
nothing, so a different number would give one value on every failure path and another whenever
the file is read. `RenderFresh` refuses such a table, and the owner's constructor renders the
fresh file, so it throws too (see [Config tables](#config-tables)).

### Where it is

| Where the mod runs | Where it looks, in order | Created when none exists |
|--------------------|--------------------------|--------------------------|
| Windows | `CameraUnlock\Defaults.ini` in the roaming AppData known folder, shown `%AppData%\CameraUnlock\Defaults.ini` | yes, except in a packaged app |
| Wine and Proton | the host's config folder, where Wine maps it to a drive letter; then the Wine prefix's own `%AppData%\CameraUnlock\Defaults.ini` | yes: at the host folder, else in the prefix |
| Linux and macOS without Wine (the C# owner only) | `$XDG_CONFIG_HOME/CameraUnlock/Defaults.ini` when `XDG_CONFIG_HOME` is an absolute path, else `~/.config/CameraUnlock/Defaults.ini`; then `~/Library/Application Support/CameraUnlock/Defaults.ini` | never |

The location is found once, at `Load`, and kept for the session. A C++ mod always runs as a Windows
program, so for C++ Linux means Wine or Proton.

- **Windows.** C++ calls `SHGetKnownFolderPath(FOLDERID_RoamingAppData)` and `CoTaskMemFree`,
  both found through `LoadLibraryW` and `GetProcAddress`, so no mod gains a static import of
  shell32 or ole32. C# calls `Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData)`.
  Neither reads the `APPDATA` variable. With no known folder there is no location.
- **Creating the folder.** Both languages call `CreateDirectoryW` on the `CameraUnlock` folder
  only, so its parent must already exist; a missing parent is a failure. `ERROR_ALREADY_EXISTS`
  counts as done. A file named `CameraUnlock` gives that error too, and creating Defaults.ini in
  it then fails.
- **Packaged apps.** On Windows, before creating anything, the owner calls
  `GetCurrentPackageFullName` with a zero length, found through `GetProcAddress`. 15700
  (`APPMODEL_ERROR_NO_PACKAGE`), or no such function, means the process is not packaged. Any other
  answer, including 122, means it is. A packaged game reads a Defaults.ini that exists and never
  creates the folder or the file.
- **Wine and Proton.** The owner looks up `wine_get_version` in ntdll through `GetProcAddress`. A
  Wine that hides it is treated as Windows. The packaged check is skipped. The host's folder comes
  from `wine_get_host_version`:
  - On `Darwin` it is the home folder's `Library\Application Support\CameraUnlock`.
  - On any other host it is `<xdg>/CameraUnlock`, where `<xdg>` is the first of
    `WINE_HOST_XDG_CONFIG_HOME` and `XDG_CONFIG_HOME` that starts with `/`. It is turned into
    bytes with `WideCharToMultiByte` in Wine's Unix code page (`CP_UNIXCP`, 65010) and into a
    Windows path by `wine_get_dos_file_name`. If neither starts with `/`, it is the home folder's
    `.config\CameraUnlock`.

  The home folder is `WINEHOMEDIR` without its leading `\??\`. The host folder counts only as a
  drive-letter path. There is no host candidate when there is no host system name, no
  `WINEHOMEDIR`, a home or converted path with no drive letter, or a failed conversion, and the
  log line says which. All the Wine exports are called through cdecl delegates or function
  pointers, never a `DllImport`, so on Windows a missing one is never a problem.
- **Which file under Wine.** The files that exist decide, so the choice changes from one start to
  the next only when a file appears or is removed:
  1. If the host file exists, it is read. A prefix file that also exists is not read, and the log
     and the player are told.
  2. Otherwise, if the prefix file exists, it is read and nothing is created.
  3. Otherwise the host file is created. If there is no host candidate or that fails, the prefix
     file is created. If both fail, the game runs on the built-in values.
- **Linux and macOS without Wine.** When `Environment.OSVersion.Platform` is not `Win32NT`, the C#
  owner reads `HOME` and `XDG_CONFIG_HOME` and calls no native code. A candidate that needs `HOME`
  is left out when `HOME` is unset or not absolute. When `XDG_CONFIG_HOME` is absolute, `~/.config`
  is not a candidate. The first file that exists is read, and a later one that also exists draws
  the two-files line and message. Nothing is created, not even a folder.
- **`DefaultsFile.At(path)`**, for tests: one candidate, the path as it is. On Windows and under
  Wine it is created by the same rules when absent; elsewhere it is only read. It takes a fully
  qualified path (a drive letter and a separator, or a UNC path; off Windows in C#, a leading `/`)
  and throws for any other.

The Defaults.ini lines show the profile or home folder in a short form instead of its full path,
so they carry no account name into a bug report:

- A path in the roaming known folder is shown as `%AppData%\...`, and in the Wine prefix with
  ` (this Wine prefix)` after it.
- A host or native path under the home folder is shown with the home as `~`
  (`~\.config\CameraUnlock\Defaults.ini` under Wine, `~/.config/CameraUnlock/Defaults.ini`
  natively).
- With no home known, a path from an XDG variable is shown with that folder as the variable
  (`$XDG_CONFIG_HOME/CameraUnlock/Defaults.ini`).
- An XDG folder outside a known home is shown as it is and can hold an account name. So is a path
  given to `At`.

`data/fixtures/canonical-ini/global/resolve.tsv` tests both languages on every candidate, shown
path, choice, line and message above.

### The `default` token

- **Spelling.** The value, after the reader trims spaces and tabs, equals `default` compared ASCII
  case-insensitively, so `default`, `Default` and `DEFAULT` are the token. Everything core writes
  spells it `default`.
- **Nothing else is the token.** There are no inline comments, so `default ; note` is a value, and
  so are `"default"` and `End, default`. Each goes to the row's codec, which refuses it, and the
  row then reads as it would for `default`, with an `InvalidValue` diagnostic.
- **Concept rows only.** A local row never takes the token. A local string row may hold the word
  as data (a Unity layer list can start with the layer `Default`), and a local bool row refuses it.
  No canonical concept holds a string other than the five hotkey lists and `AccelaPlayers`, so
  the token never clashes with a value a concept can hold.
- **What it means.** Leave this row at its default: the effective default (below) on a row that
  follows Defaults.ini, and the table's own default on a `PerGame()` row and on a row of a
  concept that is not global.

### The effective default

Before it applies the game's file, the owner takes a new defaults instance. For each row that
follows Defaults.ini, it applies Defaults.ini's accepted value through the row's own codec and
setter. The result is the row's effective default. The setter matters: `LocalSmoothing` and
`RemoteSmoothing` also set the copy the position settings hold. If Defaults.ini gives a row
nothing, because it has no line for the row, refuses its value, or could not be found, created or
read, the row keeps the table's default, which is the built-in value.

| The game's `CameraUnlock.ini` holds | The row reads |
|-------------------------------------|---------------|
| a value the codec reads | that value |
| `default` | the effective default |
| no line for the key | the effective default. A later build that binds a new concept reads an existing file this way |
| a value the codec refuses | the effective default, with the `InvalidValue` diagnostic it always drew |

The tracking-mode pair resolves each of its two rows this way. Then the table's rule for a pair
that names no mode (both false) puts both rows back to their effective defaults. The owner reads
Defaults.ini's rows with the pair already checked (below), so the effective pair is always a
mode.

### What a new Defaults.ini holds

The owner creates it from core's own table, `HeadTrackingConfigTable` naming every global
concept, at the built-in values, with the five hotkey lists and `CollisionEnabled` at their
`canonical_default`. Every row holds a value. The header is specific to this file: what the file
is, the comment and hotkey lines every canonical file has, and the 98 key names it accepts. Both
languages render it byte for byte:

<!-- file: data/fixtures/canonical-ini/global/Defaults.ini -->
```ini
; CameraUnlock head tracking defaults, read by every head tracking mod that keeps its
; settings in CameraUnlock.ini. A game uses the value here for each setting its
; CameraUnlock.ini sets to default. A value in a game's CameraUnlock.ini changes that game
; only. The mods never change this file.
; Comments start with ; and go on their own line. Text after a value is part of the value.
; Hotkeys are key names such as End, PageUp or Ctrl+Shift+Y. Separate several with commas; leave empty for none.
; Only these key names are read here: A to Z, Alpha0 to Alpha9, F1 to F24, Keypad0 to Keypad9,
; KeypadPeriod, KeypadDivide, KeypadMultiply, KeypadMinus, KeypadPlus, UpArrow, DownArrow,
; LeftArrow, RightArrow, Insert, Delete, Home, End, PageUp, PageDown, Backspace, Tab, Return,
; Space, Escape, Pause, Print, Menu, Numlock, CapsLock, ScrollLock, LeftWindows, RightWindows.
; A value holding any other key makes every game use its built-in keys for that action.

[CameraUnlock]
; Written by the mod. Leave this section in place.
ConfigFormat=1

[Network]
; UDP port the mod receives tracker data on (OpenTrack protocol).
UdpPort=4242

[General]
; true: head tracking is on when the game starts. ToggleKey turns it on and off.
EnableOnStartup=true
; true: yaw turns around the world's up axis. false: around the camera's own up axis.
WorldSpaceYaw=true
; true: turning your head turns the view.
; Tracking mode at startup, with PositionEnabled. The mode hotkey changes both.
RotationEnabled=true
; Milliseconds a tracker packet stays current. Once the tracker has sent nothing
; for this long, the mod stops following it until data arrives again.
DataFreshnessMs=500

[Smoothing]
; Smoothing when the tracker runs on this PC. 0 is the least, 1 the most.
LocalSmoothing=0.0
; Smoothing when the tracker is another device on the network, such as a phone.
; 0 is the least, 1 the most.
RemoteSmoothing=0.15
; How much the Accela filter smooths the trackers AccelaPlayers lists. 0 is the least, 1 the most.
Accela=0.75
; Players whose tracker is smoothed with Accela, such as 2, 3. Leave empty for none.
AccelaPlayers=

[Position]
; true: moving your head moves the view.
; Tracking mode at startup, with RotationEnabled. The mode hotkey changes both.
PositionEnabled=true
; false: while you aim down the sights, leaning keeps your eye on the sights.
; true: the weapon stays put and your head moves freely around it (true free look).
TrueFreeLook=false
; true, with TrueFreeLook=true: an aim marker shows where your shot will land while you aim down the sights.
; It does nothing while TrueFreeLook is false.
FreeLookMarker=false
; true: while you aim down the sights your head stops moving the view, apart from tilting it,
; so the sights sit in the centre as they do without head tracking. At the hip nothing changes.
StockSights=false
; How far, in metres, leaning left or right can move the view.
PositionLimitX=0.3
; How far, in metres, raising your head can move the view.
PositionLimitY=0.2
; How far, in metres, lowering your head can move the view.
PositionLimitYDown=0.2
; How far, in metres, leaning forward can move the view.
PositionLimitZ=0.4
; How far, in metres, leaning back can move the view.
PositionLimitZBack=0.1
; true: leaning stops at walls instead of moving the view through them.
; Only games whose mod sweeps the level for walls read this; the rest ignore it.
CollisionEnabled=true
; How gently the view eases back out after a wall stopped a lean.
; 0 is the quickest, 1 the slowest.
CollisionReleaseSmoothing=0.9

[Hotkeys]
; Turns head tracking on and off.
ToggleKey=End, Ctrl+Shift+Y
; Changes the tracking mode: rotation and position, rotation only, position only.
CycleTrackingModeKey=PageUp, Ctrl+Shift+G
; Switches yaw between the world's up axis and the camera's own (WorldSpaceYaw).
YawModeKey=PageDown, Ctrl+Shift+H
; Cycles the aim mode: sights locked, free look with a marker, true free look, stock sights
; (TrueFreeLook, FreeLookMarker, StockSights).
TrueFreeLookKey=Insert, Ctrl+Shift+U
; Switches the view between first person and the game's own camera, where the game has first person.
FirstPersonKey=ScrollLock, Ctrl+Shift+B

[Light]
; How far the light turns for each degree your head turns.
; 1 matches the view, 0 keeps the light on your aim.
LightMultiplier=1.5

[View]
; The game's field of view in vertical degrees; 60 is about 91 horizontal at 16:9.
; 0 keeps the game's own. Scopes and zoom keep their share of it.
GameFov=0.0
; true (the default): lifts the game's own frame-rate limit where the mod can, at the game's normal speed.
; Set it false if another mod already unlocks this game's frame rate.
FrameRateUnlock=true
; true (the default): smooths the jagged edges of the game's 3D with FXAA where the mod can.
; It softens fine detail a little; set it false if the game already has anti-aliasing on.
Fxaa=true
; true: head tracking stays on in the game's cutscenes, where the mod can tell them apart.
; false holds the view at centre while one plays.
CutsceneTracking=false
; true (the default): the side mirrors show what is behind from where your head is, where the mod can draw them.
; Each mirror in view costs another pass over the scene; set it false to leave the mirrors as the game draws them. Read when the game starts.
MirrorsEnabled=true
; true (the default): a wide screen shows more of the scene at the sides, not black bars or a stretched picture, where the mod can; set it false to keep the game's own picture.
Widescreen=true
```

`CollisionMargin` and `CollisionChannel` have no line. They are not global, so each game keeps its
own in its `CameraUnlock.ini`, and a line for either in Defaults.ini is not read.

`CollisionEnabled=false` here turns the wall check off in every game that binds the row and does
not set it in its own file, and `true` turns it on there, each game with its own margin and
channel. A new Defaults.ini holds `true`, so a mod whose wall check has not been confirmed in game
runs the sweep wherever its row follows Defaults.ini. A trace channel nobody verified blocks on
nothing or on everything, and in a game where it blocks on everything the check can stop leaning
altogether.

### Creating it

- **When.** At every `Load` on Windows (not in a packaged app) or under Wine, when no candidate's
  file exists. This happens whatever becomes of the game's own file, so a migrated game creates it
  too, and a player finds it after running any mod that reads it.
- **How.** The owner creates the folder by the one-level rule above, then uses the checked writer
  with no expected bytes: a temporary file beside the target, flushed and renamed into place only
  while no file is there. The owner reads back the bytes it wrote without opening the file again.
- **Two first launches at once** (two games, or two processes of one game): one creates the file.
  The other finds that a file appeared, reads it, and logs
  `(created by another program at the same time, and read)`.
- **A killed launch** leaves either no Defaults.ini or a complete one, and at worst a
  `Defaults.ini.<32 hex digits>.tmp` beside it, which nothing reads.
- **After that, no mod changes it.** No mod writes, renames, deletes or appends to Defaults.ini
  once it exists. The owner opens it only to read it, sharing read, write and delete, and closes it
  once it has the bytes. Core's install and uninstall bodies never name the folder.

### Reading it

Defaults.ini has the grammar, codecs and stamp of every canonical file. The differences:

- **One hotkey dialect for every mod.** A hotkey value is refused unless the key of every item is
  `Ctrl`, `Shift`, `Alt` or one of the 98 names in `data/keys.json` that have a Windows
  virtual-key code and are not a Ctrl, Shift or Alt key. That is the list the header prints. An
  alias does not count, and neither does a `0x` code, so `ToggleKey=Mouse4`, `ToggleKey=0x23` and
  `ToggleKey=LeftShift` are all refused, in a Unity mod and in a native one. So a global key works
  in every game or in none. A game's own `CameraUnlock.ini` keeps its mod's dialect.
- **The tracking-mode pair is one setting.** Each of `RotationEnabled` and `PositionEnabled` is
  its accepted value, or the built-in `true` when the key is absent. When either is refused, or
  both are false, both are refused together, with one log line. This check runs once, on
  Defaults.ini's own rows, so a mode control with two states (no `RotationEnabled`) and one with
  three get the same checked pair.
- **Everything else** uses the concept's codec and the schema's range. `default` is refused here,
  like any other value the codec does not read.
- **A float concept is read both as a float and as a double.** A native game binds the row to
  either, and the two differ at the edge of the range: `LocalSmoothing=1.00000001` reads as a float
  as `1.0`, inside 0 to 1, and as a double above 1. A value passes only when both read it (with the
  double codec's reason when only the float does), so either every game takes it or none does.
- **A refused value** leaves the row at its built-in value. It draws a log line and counts toward
  the in-game message, but only for a row the game takes from Defaults.ini: one its table binds,
  that is not `PerGame()`, and that its own file does not set.
- **Not read, and nothing logged**: a key in the wrong section, an alias, a key or section no
  canonical concept has, the key of a concept that is not global (`CollisionMargin`,
  `CollisionChannel`), and a concept the game's table does not bind. The file serves every game,
  and a Defaults.ini created by a newer core holds concepts an older mod does not know, so a line
  for them would appear at every start of every older mod. A misspelt key of a row the game uses
  shows up in the line naming the rows that took the built-in value.
- **The stamp.** The file is read with or without `[CameraUnlock]`. A `ConfigFormat` that is
  missing, zero or not a number draws nothing, since nobody saves this file. A newer
  `ConfigFormat` is read too, with one line.
- **Unreadable.** A file saved as UTF-16 or holding a NUL byte, one the owner cannot open, or a
  folder named `Defaults.ini`, gives the built-in values, one line and one in-game message.

Sections and keys match ASCII case-insensitively, and the last occurrence of a key wins.

### What the log and the player are told

The owner returns these lines with the rest of `Load`'s log, and the mod writes them once its
logger is up. C# and C++ write the same words. At every `Load`, in this order:

1. **Where Defaults.ini is and what happened to it**, one line:
   - `Defaults.ini: <path> (read)`, `(created with the built-in values)` or
     `(created by another program at the same time, and read)`.
   - Under Wine, `Defaults.ini: <path> (Wine <version> on <host>, the host's config folder, read)`,
     or for the prefix file `Defaults.ini: <path> (Wine <version> on <host>, this Wine prefix, read):
     the host's config folder <folder or none> could not be used: <why>.`, with the same three
     endings, and without ` on <host>` when Wine gives no host name. `<why>` is the reason there
     is no host candidate, `<parent> does not exist`,
     `it could not be created: <why>`, `Defaults.ini was not created there: <why>`, or, when the
     prefix file was simply found first, `it holds no Defaults.ini, and one there would be shared
     by every Wine prefix`.
   - Two files: `Defaults.ini: <path> is read, and <other path> is not.`
   - Packaged, with no file: `Defaults.ini: not created, because this game runs as a packaged app
     (GetCurrentPackageFullName returned <n>); %AppData%\CameraUnlock\Defaults.ini is created by
     the next game that is not packaged, or by Lopari.`
   - Natively, with no file: `Defaults.ini: no file at <path> or <path>; on this system the mod
     reads Defaults.ini but does not create it. Settings set to default use the built-in values.`
   - No location: `Defaults.ini: no location: Windows reported no roaming AppData folder.` or
     `Defaults.ini: no location: HOME is not set to an absolute path.`, then the built-in sentence.
     Under Wine the first is followed by ` The host's config folder <folder or none> could not be
     used: <why>.` before the built-in sentence, both when there is no candidate at all and when
     the host file could not be created and the prefix gave no roaming AppData folder.
   - A creation that failed: `Defaults.ini: <folder> was not created, because <parent> does not
     exist.`, `Defaults.ini: <folder> could not be created: <why>.` or `Defaults.ini: <path> was
     not created: <why>.`, then the built-in sentence. Under Wine the prefix's failure comes first,
     then ` The host's config folder <folder or none> could not be used: <why>.`
   - A file that cannot be read replaces the location line: `Defaults.ini: <path> cannot be read:
     <why>. Settings set to default use the built-in values.`, where `<why>` is
     `it is saved as UTF-16; save it as ANSI or UTF-8`, `line N holds a NUL byte`, or the owner's
     words for an I/O error (`the file is in use by another program`, `it could not be read (...)`).
     A file deleted between the check and the read gives `the file was deleted at the same time`,
     and no message.
   - A newer format adds `Defaults.ini: line N: ConfigFormat=V was written by a newer version of
     the mod. This version reads format 1.`
2. **The game file's own lines**, as [Load](#load) describes.
3. **Where this game's rows came from**, each line only when it names something. These lines are
   not written when the session runs on the values of a legacy import that stopped before its
   file read back the same: one the old reader refused, could not decode or could not find, a
   file that changed while it was read, a value the new format cannot hold, or a read-back that
   differs. An import whose file read back the same but could not then be created does write
   them:
   - `<game path>: from Defaults.ini: UdpPort=4242; ToggleKey=End, Ctrl+Shift+Y`
   - `<game path>: set in this file, so Defaults.ini does not change them: UdpPort, WorldSpaceYaw.`
   - `<game path>: built-in, not set in Defaults.ini: TrueFreeLookKey=Insert, Ctrl+Shift+U`

   Entries are separated by `; ` because a key list holds `, `.
4. **A line per refused value** the game would take:
   `Defaults.ini: line 12: [Hotkeys] ToggleKey=Mouse4 is not read (Mouse4 is not one of the key names this file takes), so the built-in End, Ctrl+Shift+Y is used.`
   A refused pair gives one line naming both rows:
   `Defaults.ini: lines 2 and 4: [General] RotationEnabled=false and [Position] PositionEnabled=false are not read (both false is not a tracking mode), so the built-in RotationEnabled=true and PositionEnabled=true are used.`
5. **Off Windows, in C#**, the read-only line of [Load](#load).

The built-in sentence is ` Settings set to default use the built-in values.` Paths are shown by
the rule under [Where it is](#where-it-is).

The status sink gets at most one Defaults.ini message per `Load` or `Reload`, after the game
file's own message. It is sent only where the player can fix the cause, and the first that
applies wins:

1. `Defaults.ini cannot be read: <why>. Settings that use it take the built-in values.`
2. `Defaults.ini: 2 settings cannot be used (ToggleKey=Mouse4; YawModeKey=0x22), so this game uses its built-in values for them. The log has the details.`
   (`1 setting cannot be used` for one; a refused pair is one entry,
   `RotationEnabled=false and PositionEnabled=false`).
3. `Two Defaults.ini files: this game reads <path> and ignores <other path>.`

At `Load`, a missing or uncreatable file, a packaged game and an unusual Wine setup go to the log
only.

### Reload, FileChanged and Defaults.ini

`Reload` reads Defaults.ini again at the location `Load` chose, then the game's file over it:

- The same bytes as last seen: the values stay.
- Different, readable bytes: they replace the values, with the line `Defaults.ini: <path> (read)`,
  and a refused value's message is sent again.
- Missing or unreadable: the values it gave stay, whatever they were, with a line and a message:
  `Defaults.ini is missing. Settings that use it keep the values they had until the game
  restarts.` or `Defaults.ini cannot be read: <why>. Settings that use it keep the values they had
  until the game restarts.` The log line names the file: `Defaults.ini: <path> is missing. ...` or
  `Defaults.ini: <path> cannot be read: <why>. ...`, with the same ending. A file that was absent
  at `Load` and is still absent draws nothing, and the same unreadable bytes draw the message
  only once.
- A Defaults.ini read while the game's file is missing or cannot be read (status `Unreadable`) is
  kept, and the next `Reload` that reads the game's file applies it, even over the bytes the owner
  last wrote.

`FileChanged` is true when the last write time of the game's file or of Defaults.ini differs from
the recorded one, so a mod that already watches its file picks up an edit to Defaults.ini with no
new code. A Defaults.ini whose write time cannot be read counts as one fixed time, so it never
throws and never flips back and forth. A game's file whose write time cannot be read, for a
reason other than its absence, makes `FileChanged` true. `Reload` then returns `Unreadable` with
the reason, which goes to the status sink once, until a reload reads the file or the reason
changes. A mod that does not watch its file reads Defaults.ini again at the next start.

C++'s `Watched()` returns what `FileChanged` compares: the file's path, Defaults.ini's path where
`Load` found it, and the write time recorded for each. A watcher that must not hold the owner's
lock while Windows answers reads the two times itself with `GetFileAttributesExW` (a missing file
as 0), and calls `FileChanged` and `Reload` only when one differs or the read fails for another
reason. The Java binding's `configReload` does this through `cameraunlock_config_watched`. An
editor that truncates the file and writes it in place can be caught halfway: the rows it has not
reached yet take the built-in value until its last write changes the write time again.

### Saves and toggles

- A toggle applies the new value to the running game and calls `Save` for its Writable row. If the
  row held `default` or had no line, the save writes the value, and from then on that game keeps
  it. The save's log has `<game path>: WorldSpaceYaw=false is now set for this game, and no longer
  follows Defaults.ini.` Pressing the key again writes the other value. Only the player editing
  the file turns a row back into `default`.
- A mode change writes both rows of the pair, so the pair stops following Defaults.ini together.
- End is never saved and never calls `Save`.
- `Save` reads the file over the session's Defaults.ini values for both its starting point and its
  read-back, and requires every row it did not edit to read from the same source as before. So
  `default` stays `default`, and an edit to Defaults.ini during the session cannot make an
  untouched row look changed. `Save` never touches Defaults.ini and does not depend on it.
- Off Windows, in C#, every save is `NotSaved` (see [Load](#load)).

### Forward compatibility

- **A newer core adds a concept.** A Defaults.ini created earlier has no line for it. A mod built
  on the newer core uses the built-in value and names the row in its built-in line. An older mod
  never reads the key. The mods never append the missing key: that would change the file, and mods
  on different core versions would race to write the player's own file. A game file the newer mod
  creates has the key and its comment. An existing game file is never rendered again, and a save
  writes only the rows it changes, so the file gains neither the comment nor the key (unless a
  save sets that row). A player with an existing file learns of the key from the log's built-in
  line and the README.
- **A Defaults.ini created by a newer core** has keys an older mod does not know. The older mod
  reads the rest and logs nothing about them.
- **A built-in default changes in core.** A Defaults.ini already on disk keeps the old value, so
  the change reaches only players who have none. Core does not change defaults (see
  [Changing the format](#changing-the-format)).
- **A concept stops being global, or a repo gains a `per_game` entry after its first converted
  release.** Rows holding `default` in files already on players' disks then read the game's own
  default instead of Defaults.ini's. For `UdpPort`, that stops tracking for a player whose tracker
  sends to another port. Both are breaking changes.

### What has been run, and what has not

`pixi run test-linux-probe` in core runs the owner and the resolver in Linux containers, through
the probe modes of the C++ test binary and of `CameraUnlock.Core.FrameworkTests` (net35 and
net472), over `DefaultsFile.PerUser()`. At core 122c6da it passed 50 of 50 cases (45 of 45 at
ec43c08, before the migration case was added). The image is Debian 13.6 (trixie) pinned by digest,
with apt pinned to snapshot.debian.org at 2026-09-11, Wine `10.0 (Debian 10.0~repack-6)` with a
64-bit prefix only, wine-mono 9.4.0, and Mono `6.12.0.199+dfsg-6`. Both C# builds ran on the 4.0
runtime (4.0.30319.42000) under Mono and under wine-mono.

- **Under Wine**, the C++ probe and both C# builds, with a home named `jösé-日本`:
  - `XDG_CONFIG_HOME` unset: the host file is created at `~\.config\CameraUnlock\Defaults.ini`,
    with bytes equal to the fixture, and a second start and a save leave it untouched.
  - `XDG_CONFIG_HOME` set, relative (ignored), and below a missing parent with Wine's menu builder
    off (the prefix file is created).
  - The host folder unwritable: the prefix file is created, with its reason.
  - Two prefixes sharing one home: the second reads the first's host file and creates nothing.
  - A prefix file made before a host file: the host file is read, and the two-files line and
    message appear once.
  - The C# builds also migrated a legacy file against a host Defaults.ini, writing `default` where
    the two agreed.
- **Natively under Mono**, both C# builds over a legacy file, a `CameraUnlock.ini` and nothing,
  with Defaults.ini at each native candidate, at the first with the second, at the second with the
  third, at none of them, and with `HOME` unset with and without `XDG_CONFIG_HOME`. Every case
  gave `ReadOnly`, the read-only line and message, `NotSaved`, and no file or folder changed.
- **What Wine 10.0 showed.** It passes `XDG_CONFIG_HOME` to the Windows environment unchanged, with
  `WINE_HOST_XDG_CONFIG_HOME` unset, and `WINEHOMEDIR` was `\??\Z:\home\jösé-日本`. Starting a Wine
  session runs its menu builder, which creates `$XDG_CONFIG_HOME/menus` (or `~/.config/menus`).
  So with Wine's default start, the host folder's parent exists before the mod runs, and the
  fallback to the prefix for a missing parent is reached only with the menu builder turned off.

On Windows, core's suites run the owner against scratch files, and a test in each language runs
the real probe and checks it creates nothing.

Not verified, because nobody has run it:

- Proton of any version, Steam's Linux runtime container (pressure-vessel) and whether it passes
  the host's `XDG_CONFIG_HOME` and `WINEHOMEDIR` and lets a game write `~/.config`, Proton-GE, and a
  Steam Deck.
- Sandboxed launchers: Flatpak Steam, Snap Steam, Bottles, Heroic and Lutris, each of which may
  give its games its own config folder and so its own Defaults.ini, and whether they turn off
  Wine's menu builder.
- CrossOver, Whisky and Apple's Game Porting Toolkit, and Wine on macOS.
- A 32-bit prefix or a 32-bit game under Wine, a host locale that is not UTF-8, and any Wine but
  10.0 for the C++ owner.
- Whether a Wine build that hides its exports (wine-staging's `HideWineExports`) is used by any
  Proton.
- How the checked writer's `File.Replace`, `File.Move`, `ReplaceFileW` and
  `GetFileInformationByHandle` behave on the host's file system under Proton.
- A packaged (Microsoft Store or Xbox app) game, and whether a mod in one reads the real
  Defaults.ini.
- Unity's own Mono on Windows, Linux or macOS, and a native Unity game on Linux or macOS: wine-mono
  and Debian's Mono are not Unity's. The first conversion of each runtime family is where a mod
  first runs the owner in game.

## Migration

### Which repos convert

`data/config-format.json` names three groups:

- **`legacy`**: the 89 repos that published a pre-canonical build (a `v*` release or the rolling
  `dev` pre-release on GitHub). Only these have a legacy import, because only their players have a
  file an older build wrote. The set is frozen: `pixi run check-config-format` pins its names.
- **`exempt`**: six repos that cannot move to a canonical reader or have no config, each with its
  reason.
- Every other repo has no import: the 46 unpublished repos that convert, and every new repo,
  which is canonical from its first build.

### The legacy import

The import is the repo's own config reading code as it was at the commit before the conversion,
moved into `src/legacy_config/` (C++) or `Legacy/` (C#), with its own frozen copy of that commit's
config struct and defaults. It reads the old file exactly as the published build did, through the
same file API, and fills the frozen struct. It then maps that struct field by field into the
runtime config: hotkey codes and chord switches into key lists, numbers into enum tokens, and the
rules below. It writes nothing. It stays for the life of the repo, since a player can update from
any older build.

- C++ `LegacyImport<Config>` (`config/legacy_import.h`) holds `run` and `keys`. `run` is called
  with a `LegacyInput` (the wide path, its ANSI form, and whether the ANSI form lost a character)
  and the config to fill. `keys` is every section and key the frozen reader reads. C#
  `LegacyImport<TConfig>(run, keys)` takes a `LegacyImportRun<TConfig>` delegate called with a
  `LegacyImportInput`. A `LegacyKey` with an empty section is a key the reader finds in any
  section.
- `run` returns an `ImportResult`. `Imported` (0) and `Absent` (3) carry the values it dropped and
  the pose-shaping values it read (below). `Refused` (1) and `Undecodable` (2) carry a reason. An
  import that throws is a bug, and the exception reaches the caller.
- A dropped value is a `DroppedValue` with its `DropRule`. These rules are the only differences a
  conversion may make between what the published build ran on and what the new file holds.
  `data/config-format.json` records each one the owner approved:

| DropRule | Recorded as | What is dropped |
|----------|-------------|-----------------|
| `NonFiniteNumber` (1) | normalisation N2 | A NaN or infinite float, which imports as the row's default (C++ `LegacyFiniteOrDefault`, C# `LegacyNormalisations.FiniteOrDefault`). On a row that follows Defaults.ini it is written `default` (below) |
| `PoseShaping` (2) | approved change `pose_shaping` | A sensitivity, unit scale, deadzone, response curve or axis inversion a player set away from the shipped default. A shipped unit scale, and a shipped default that is not identity, belong to the mod's axis conversion, so the conversion moves them into the mod's own code |
| `Reticle` (3) | approved change `reticle` | Reticle settings and a reticle toggle key |
| `FollowsDefault` (4) | approved change `follows_default` | The setting of a feature shipped switched off while untested, which now follows the mod's default |
| `KeyCodeOutOfRange` (5) | normalisation N1 | A hotkey code no hotkey value can spell, which imports as unbound: in a native import a virtual-key code outside 0x01-0xFE, 0xFF included (C++ `LegacyVirtualKeyToBindings`, recorded as the code in hex, or in decimal for a negative code); in a Unity import a `KeyCode` value `data/keys.json` has no name for (C# `LegacyNormalisations.KeyCodeToBindings`, recorded in decimal, with `KeyBindings.HasName` to test a code). Code 0, a legacy file's unbound, stays unbound and is not recorded. The C# log line reads `it is not a key code Unity names, so the action is unbound` |
| `ModifierKey` (6) | normalisation N3 | A hotkey bound to a Ctrl, Shift or Alt key on its own, which imports as unbound, since no hotkey value can hold one (C++ `LegacyVirtualKeyToBindings` for 0x10-0x12 and 0xA0-0xA5, recorded as the code in hex; C# `LegacyNormalisations.KeyCodeToBindings` for `LeftShift`, `RightShift`, `LeftControl`, `RightControl`, `LeftAlt` and `RightAlt`, recorded as the key name). A map that folds the action's Ctrl+Shift chord into the list appends it to what these give, so the player keeps the chord. Core's REFramework import does not apply it (see REFramework mods) |
| `CoupledAim` (7) | approved change `coupled_aim` | An aim decoupling switch (`AimDecoupling`, a BepInEx `EnableAimDecoupling`, or any other spelling of it) whose legacy value is false. Aim is always decoupled now, so that player gets decoupled aim, and the map records the value it read. A true value changes nothing and is not recorded. The conversion also deletes the mod's coupled-aim code path |
| `PositionSwitchOff` (8) | approved change `position_switch_off` | A position switch whose legacy value is false, where it also kept the mode hotkey off the position modes (the setting `PositionAllowed` stood for: amnesia-rebirth, soma, bully-scholarship-edition, a-plague-tale-innocence, the-painscreek-killings). The map writes the rotation-only tracking mode, `RotationEnabled` true and `PositionEnabled` false, which keeps the view the player had, and records the switch (C++ `LegacyPositionSwitch`, C# `LegacyPositionSwitch.Record`, called after the map has written the tracking mode). Nothing else carries it, so the mode hotkey can now turn positional tracking back on. A true value changes nothing and is not recorded |
| `TrackerPivot` (9) | approved change `tracker_pivot` | A neck pivot distance (`TrackerPivotForward`, `TrackerPivotUp`, or any other spelling of either) the player changed from the value the game shipped (C++ `LegacyTrackerPivot`, C# `LegacyTrackerPivot.Record`). Both are compared as the pipeline ran them, so a pivot behind the game's own switch set to off, or a key its code never read, counts as 0. The tracker is authoritative, so the setting has no row. The pivot the game shipped is no player's choice: the conversion keeps it in the mod's code, and a legacy value equal to it is not recorded |
| `NumberOutOfRange` (10) | normalisation N4 | A finite number outside the canonical row's range, which imports as the nearest end of the range and is recorded with the value read (C++ `LegacyClampToRange`, C# `LegacyNormalisations.ClampToRange`) |

**A setting the player never changed follows Defaults.ini** (owner rule of 2026-09-26). A
setting left at the legacy build's default was not chosen by the player, so it is migrated as
`default` and follows Defaults.ini. That covers a key the legacy file does not hold, a key it
holds at the value the build shipped (a shipped `[Position] Enabled=1` is the build's default, not
a choice), and a concept the legacy build had no setting for. Only a value the player changed from
the old default is written explicitly, and even that is written `default` where it equals what
`default` gives at that start. The rule this replaced compared the imported value with
Defaults.ini alone, so an old build's shipped value pinned the row wherever Defaults.ini held a
different one.

Every legacy import applies the rule the same way, through `LegacyFollowsDefaultsIni` (C++
`config/legacy_import.h`, C# `CameraUnlock.Core.Config`), with one call for each row of its table
that follows Defaults.ini:

- `Setting(concept, value, shipped)` compares the effective legacy value with the effective value
  the legacy build shipped, using `==` (C# `EqualityComparer<T>.Default`), and leaves the row to
  Defaults.ini when they are equal. `shipped` is the frozen struct's default, or the value the
  build's shipped file set where that file set a different one. Where one build shipped two,
  `conversion_notes` records which. The legacy build is the one that wrote the file (below).
- `Setting(concept, value, {a, b})` (C++ `const std::vector<T>&`, C# `IList<T>`) leaves the row to
  Defaults.ini when the value equals any of the listed shipped values. It is for a file that could
  have been written by any of several builds with different defaults. It throws for an empty list
  and, like `Setting`, for a float or double in the list that is not finite.
- `Setting(concept, unchanged)` takes a comparison the import makes itself, for a row read from
  more than one legacy key, such as a hotkey code and its chord switch.
- `NotInLegacy(concept)` names a concept the legacy build had no setting for. It is always left to
  Defaults.ini.
- `TrackingMode(value, shipped)` and `TrackingMode(unchanged)` take the tracking mode as one unit:
  `RotationEnabled` and `PositionEnabled` are either both left to Defaults.ini or neither is. The
  comparison covers every legacy setting the map derives the mode from, including a position
  switch. `Setting` refuses either half.

**A number outside the row's range is clamped** (N4, owner ruling of 2026-09-27). A legacy reader
that checked no range can give the map a finite number no canonical file can hold, and the
migration would then be unable to write the row. The map clamps it to the nearest end of the range
and records the clamp as `NumberOutOfRange`. The migration logs it as `not carried: [Position]
LimitZ=25.0, it is outside the range this setting takes, so the nearest end of the range is used`.

- C++ `LegacyClampToRange(value, lo, hi, section, key, dropped)` takes any number type but `bool`,
  and `LegacyClampToRange<schema::Concept::X>(value, section, key, dropped)` takes the concept's
  range from `schema::ConceptTraits` (an integral type that holds the range for an int concept, float
  or double for a float concept, checked at compile time).
- C# `LegacyNormalisations.ClampToRange(value, min, max, section, key, dropped)` for `int`, `float`
  and `double`, and `ClampToRange(ConfigConcepts.X, value, section, key, dropped)` for an int or float
  concept.
- N2 comes first: a value that is not finite throws, as do a bound that is not finite and a low end
  above the high end. A local row's range is the one its table's `Range` gives, passed as bounds.
- The player set the value, so it does not count as untouched even where the clamped value equals
  the shipped default. The map gives `LegacyFollowsDefaultsIni` the value read, not the clamped
  one, and the row is carried as a value the player changed.

**A number that is not finite follows Defaults.ini** (N2, owner ruling of 2026-09-27). A legacy
value that is NaN or infinite was not the player's choice either, so on a row that follows
Defaults.ini the migration writes it as `default`, not as the built-in number.
`Setting(concept, value, shipped)` and the list overload leave the row to Defaults.ini for a float
or double `value` that is not finite. So the map passes the value as the frozen reader read it and
gets this result with no other call. Passing what `LegacyFiniteOrDefault` returned would compare
the built-in number instead. An import that compares a row itself counts such a value as unchanged
in `Setting(concept, unchanged)`. A row that does not follow Defaults.ini (a `PerGame` row, or one
of a concept that is not global) keeps the row's default that `LegacyFiniteOrDefault` gives.

Each of these calls throws std::invalid_argument (C# `ArgumentException`) for a concept that is
not global or was given before, or a tracking mode given twice. `Setting` also throws for a float
or double `shipped` that is not finite.

`Concepts()` (C# `Concepts`) is what the map passes to the `Imported` or `Absent` factory as
`follows_defaults_ini` (C# `FollowsDefaultsIni`). The migration gives each row named there the
value `default` gives it at that start and writes it as `default`, so it follows Defaults.ini from
then on, whatever Defaults.ini holds. `RotationEnabled` or `PositionEnabled` there names the
tracking mode, and every row of the pair that the table has takes it, so a two-state table with no
`RotationEnabled` row still takes the pair. The map still sets every field from the legacy value,
which is what the import gives when it runs alone. A concept named there that is not a row of the
table following Defaults.ini makes the migration throw std::invalid_argument (C#
`ArgumentException`).

A `FollowsDefault` value is the one the build shipped, so the same `Setting` call leaves the row
it drops to Defaults.ini.

**The build that wrote the file is the one compared** (owner ruling of 2026-09-27). "Shipped" means
the default of whichever published build wrote the legacy file, not only the newest build's. Where
a setting's default changed between published builds, a value equal to an older build's default
counts as untouched when the import can tell that build wrote the file. The import then passes
that build's value as `shipped`. The evidence is in the file: gone-home v1.3.x files have a comment
naming false as the default, and subnautica-2 v0.1.0 to v0.6.0 shipped `InvertZ` true with `LimitZ`
0.10 and `LimitZBack` 0.40.

- Where the evidence narrows the file down to several builds with different defaults, the import
  passes each of their values to the list overload.
- Where the file shows nothing about which build wrote it, the import cannot tell an older build's
  untouched default from a value a player set on a newer build, so it compares with the newest
  published build's value.

A repo records each setting whose default changed between published builds in `conversion_notes`
in `data/config-format.json`, one note per setting, with:

- the setting as the legacy file spells it;
- each published range of versions with the value it shipped (`v1.0.0 to v1.2.3 shipped false;
  v1.3.0 and later shipped true`);
- the evidence in the file that the import reads to tell them apart, or that there is none;
- `approved`, the date of the owner ruling the note applies.

The repo's differential test runs the import on the file each such build shipped and checks that
the setting is left to Defaults.ini.

`conversion_notes` in `data/config-format.json` holds what the owner decided for one repo's
conversion, such as which of two shipped values is the default. The repo's conversion and its
differential test follow it.

A map passes every sensitivity, unit scale, deadzone, response curve and axis inversion its
frozen reader read through C++ `LegacyPoseShaping` or C# `LegacyPoseShaping.Record` (bool, float
and double), with the effective legacy value and the value the game shipped. Each call adds a
`PoseShapingValue` to the result's `pose_shaping` (C# `PoseShaping`) with:

- section and key;
- both values, written as the canonical codecs write them (`true`, `1.0`, `0.5`; `nan`, `inf` or
  `-inf` for a legacy value that is not finite);
- `folded`, true when the two are equal as numbers.

A folded value is what the game shipped. The conversion moves it into the mod's own axis code, so
the mod behaves as before with no setting. A value that is not folded is one the player changed.
The call also adds it to the dropped values as `PoseShaping`, which the migration logs as
`not carried: [Section] Key=value, sensitivity, scales, deadzones, response curves and axis
inversion are set in the tracker now, not in this mod`. The map sets no runtime field from either,
and a shipped value that is not finite throws. Core's REFramework import lists the values
`PluginConfig::Read` reads (the three multipliers, the three position sensitivities and, for a
schema with `positionInvertKeys`, the three position inversions) against
`PluginConfig::SetDefaults`, where an RE mod keeps the shaping it ships and still applies.

Core keeps two pieces of import code frozen, because several repos share them:

- the Win32 helpers the native imports call (`config/ini_reader.h` and `config/value_guards.h`,
  pinned by `cpp/tests/win32_profile_semantics_tests.cpp` and
  `cpp/tests/frozen_ini_helper_tests.cpp`);
- REFramework's `PluginConfig::Read`.

A C# import that calls another core reader keeps its own copy of that reader in its legacy folder,
so a later change to the public class cannot change a migration.

A repo proves its import with a differential test. The published build's reader and the import
both run on the shipped file and on every output of the corpus generator (C++
`GenerateIniMutations` in `config/testing/ini_mutations.h`, C# `IniMutations.Generate` in
`csharp/testing/IniMutations.cs`, which a test project links as source). Their results may differ
only in the ways the rules above allow. For pose shaping that means two things:

- On the shipped file, every `pose_shaping` entry is folded. This is where the test holds the
  conversion's axis code to the shipped value it replaces. Where one build shipped two values for
  a setting, only one can be the fold, and `conversion_notes` in data/config-format.json records
  which. Requiem v0.4.0's installer ships position sensitivity 1.0 and its launcher seed carried
  2.0. The owner ruled 1.0 on 2026-09-25, so nothing is folded and the seed's 2.0 is dropped as
  `PoseShaping`.
- On every corpus input, a pose-shaping value that the published build ran on and the new config
  does not hold is an expected difference exactly when the result lists it in `pose_shaping` with
  that value and in `dropped` as `PoseShaping`.

The test also holds the import to the follows-Defaults.ini rule above:

- On the shipped file and on an empty file, every row that follows Defaults.ini is in
  `follows_defaults_ini` and migrates as `default`, with the mode pair `default` on both rows.
- On each corpus input that changes one key to another valid value, the row it maps to is not
  listed. It migrates as that value wherever Defaults.ini gives a different one, and is written as
  a value together with the other row of the mode pair or, for an aim mode row, the other aim mode
  rows the table binds.
- A migration run against a Defaults.ini that holds a value other than the built-in one for every
  such row shows this: the untouched rows take Defaults.ini's values, and the changed row keeps the
  player's.

Comparison 2 allows for the difference this makes: where the two differ, a row in
`follows_defaults_ini` holds what `default` gives, not what the import read.

### What happens at the first launch

When `Load` finds no config file and the legacy file exists:

1. It opens the legacy file for reading, sharing read and write but not delete. It holds the file
   open while it reads the bytes, runs the import on that path and reads the bytes again. No
   program can newly lock, rename or delete the file in that time, and a write in between defers
   the import.
2. It gives each row the import names in `follows_defaults_ini` the value `default` gives it at
   this `Load`. It renders the imported settings, reads the render back through the table, and
   requires every row to equal the import's value (floats bit for bit).
   - The render writes `default` on a global concept row not marked `PerGame` where the imported
     value equals what `default` gives that row at this `Load` (floats by their bits, hotkey lists
     by their canonical text). Otherwise it writes the value.
   - The tracking-mode pair is `default` on both rows only when both are equal. The aim mode's
     `TrueFreeLook`, `FreeLookMarker` and `StockSights` rows are `default` only when every one of
     them that the table binds would be.
   - The read-back uses the same Defaults.ini values, so a `default` row reads back as the value
     it replaced.

   A player who never changed a setting gets the same file a new player gets, and takes
   Defaults.ini's values, which can differ from the defaults the legacy build ran on.
3. It creates the config file with the rendered bytes, but only if no file has appeared at its
   path.

The legacy file is never written, renamed, deleted or copied, whatever happens. A process killed
at any point leaves the config file either absent or complete, and a launch that finds it absent
imports again. Once the config file exists, the legacy file is not read again. Deleting only the
config file makes the next launch import the legacy file again.

The log names the file on every line. It says where the settings came from
(`<path>: created from <legacy path>, which is left as it was.`) and lists every dropped value and
every key line of the legacy file that the import does not read, for example:

```text
C:\Games\Example\HeadTracking.ini: not carried: [General] Smoothng=0.3 on line 5, this build does not read it
C:\Games\Example\HeadTracking.ini: not carried: [Smoothing] RemoteSmoothing=nan, it is not a finite number, so the default is used
```

Hand-written comments are not carried either: the new file's comments come from the renderer.

### When an import does not happen

The config file is not created and the legacy file is left as it was. The session runs on what
the import gave (or on the defaults), nothing is saved that session, and the player is told once
through the status sink. The message is `<legacy file> was not imported into <config file>:
<why>. The mod tries again at the next launch and saves nothing this session.`, where `<why>` is
one of:

- `the file is in use by another program`
- `the folder cannot be written`
- `it could not be read (...)` or `it could not be written (...)`, for any other I/O error, with
  the error in the brackets: `Windows error N:` and the system's text in C++, the exception's
  message in C#
- `the file was changed by another program while it was read`
- `[Section] Key=value cannot be converted`, for a value no codec writes or a render that does not
  read back
- `another program created the file at the same time`, when a file appeared at the config path
  before the owner created it
- `the old settings reader could not find the file`, when the import reports the legacy file
  absent while the owner holds it open
- the import's own reason, for `Undecodable`, and for `LegacyRefused`, where the mod then does
  what its published build did on that refusal

When another program created the config file first, the next launch reads that file and does not
import. The message then ends `The mod saves nothing this session and reads <config file>, not
<legacy file>, at the next launch.` instead.

In C++ the import is also given the legacy path in the ANSI code page. When that form lost a
character and the import reports the file absent, the published build, given the same ANSI path,
never saw the file and ran on its defaults. The owner then writes those defaults to the config
file instead of deferring, leaves the legacy file as it was, and logs the case.

A config file `Load` cannot open at all, or cannot create, gives `<file> cannot be read: <why>.` or
`<file> was not created: <why>.`, then `The mod runs on its default settings this session.`

A config file that is unreadable gives `<file> cannot be read: it is saved as UTF-16; save it as
ANSI or UTF-8. The mod runs on its default settings and saves nothing until the file is fixed.`
(or `line N holds a NUL byte`). A save that fails gives `Settings not saved: <why>.`, and an
unfinished replacement `Settings may not be saved: <why>.`

### What players are told

A converted repo's README has a config block that `scripts/generate-readme.mjs` renders from
`data/config-format.json` and the committed file (see [Tooling](#tooling)). It describes the mod as
it is now, so a repo in `legacy` gets the same block as one outside it. It says nothing about the
legacy file, the one-time import, what the import drops or what earlier versions read. Upgrade
notes belong in the changelog. Between the file's location and the committed file, the block
says:

- **For a BepInEx mod**, installed under `BepInEx\config\`: that BepInEx's ConfigurationManager
  does not list these settings.
- **For a committed file with `default` rows**, once, after the location:
  - that a `default` row takes its value from Defaults.ini, which every head tracking mod that
    keeps its settings in `CameraUnlock.ini` reads, and that head tracking mods keeping their
    settings in another file do not read it;
  - that changing a setting in Defaults.ini changes it in every game that has it set to
    `default`, and that a value changes that game only;
  - that a hotkey change the mod saves writes a value over `default`, so the row stops following
    Defaults.ini in that game;
  - the three locations from the file's header, and that the log names the file read;
  - that the mod creates Defaults.ini with the built-in values when it finds none, except in a
    packaged game, and never changes it afterwards;
  - for a repo whose `dialect` is `unity` (core's C# owner): that on Linux and macOS without Wine
    or Proton the mod reads its settings and saves none. It creates no `CameraUnlock.ini`, and a
    change made in game lasts until the game closes.

  The file is then preceded by the built-in value of each `default` row, from
  `data/config-schema.json`. A row that does not belong to a concept may hold the word as data and
  is not listed. A committed file that holds values gets none of this.

`scripts/templates/canonical-config-changelog.md` holds the matching changelog bullets for a
conversion release, with the Legacy ones for a repo in `legacy`. The untracked NEXUS_MODS.md is
updated by hand from `pixi run readme --print config`.

### Rolling back and forward

An older build reads the legacy file, which the canonical build never writes, so rolling back
needs no extra step. The older build runs on the settings the legacy file held when the player
updated. A setting changed after updating is only in `CameraUnlock.ini`, which the older build
does not read. An older build that saves writes the legacy file as it always did.

Rolling forward, `CameraUnlock.ini` is read as it was left. A setting an older build saved to the
legacy file in between is not carried over, unless `CameraUnlock.ini` is deleted first, which
imports the legacy file again at the next start.

### Install, uninstall and manual packages

- **`MOD_SEED_FILES`** in an install wrapper's CONFIG BLOCK lists files copied only when the game
  folder does not already have a file of the same name. The ASI, shim, shim-forwarder, xNVSE,
  BeamNG and REFramework bodies read it. A converted repo lists no config file in it, or in
  `MOD_DLLS` (which `copy /y` overwrites on every install): not `CameraUnlock.ini`, not the legacy
  file, and not the committed file under another name. The owner creates `CameraUnlock.ini` at
  first launch. An update from a legacy build finds no `CameraUnlock.ini`, so a seeded one would be
  written before the mod starts, and the mod would never import the player's legacy file. The
  uninstall wrapper's `MOD_SEED_FILES`, which `uninstall-body.cmd` deletes as files the install
  seeded, names neither file either.
- **`PRESERVE_FILES`** in an uninstall wrapper's CONFIG BLOCK lists config paths, relative to the
  game folder, that `uninstall-body.cmd` leaves in place, including inside a loader folder the
  uninstall removes. A converted repo lists every `installed` path, and a repo in `legacy` also
  lists the legacy file in the folder of each one. While it removes a loader folder, the uninstall
  moves each listed file inside it to `CameraUnlock-kept-configs\<path relative to the game
  folder>` and moves it back afterwards. If that run is cut short, every install body and the next
  uninstall first move each file in `CameraUnlock-kept-configs\` back to its own path and remove
  the folder. So a reinstall finds the player's `CameraUnlock.ini`, or the legacy file to import,
  where the mod reads it. When a file is already at one of those paths, the run names both copies,
  changes nothing and exits 1.
- **Manual (Nexus) ZIPs** contain neither `CameraUnlock.ini` nor the legacy file. Extracted over
  the game folder, the first would replace the player's settings with the defaults, and on an
  update from a legacy build it would stop the import. The second would replace the file an older
  build reads, which is also the file the mod imports while `CameraUnlock.ini` is absent.
  `pixi run validate-manifest` fails a converted repo's Nexus ZIP that contains either.
- **Launcher seeds**: a converted release seeds nothing in `launcher-manifest.json`. No seed and
  no `files[]` row writes `CameraUnlock.ini`, the legacy file or a file named like the committed
  config, in any folder, with or without a config block. The owner creates `CameraUnlock.ini` at
  first launch. Lopari v0.9.0 records a seeded file's hash in its receipt, and once the file has
  changed or is gone, it downloads and reinstalls the mod before launching. A `files[]` row is
  copied over whatever is there at every deploy. `pixi run validate-manifest` fails such a
  package, and conformance's `config-descriptor` fails the committed manifest.

### BepInEx

A BepInEx mod is a C# mod like any other. It uses core's owner and reader on
`BepInEx\config\CameraUnlock.ini`, with the plugin's `BepInEx\config\<GUID>.cfg` as its legacy
file. The plugin binds nothing through BepInEx's `ConfigFile` at runtime, so BepInEx's
ConfigurationManager no longer lists its settings, and the `.cfg` is never written again.

- `LegacySourcePath` names the `.cfg`. When `CameraUnlock.ini` is absent and the `.cfg` exists,
  the import reads the `.cfg` and the owner creates `CameraUnlock.ini` from it. A file at
  `CameraUnlock.ini` is always read as canonical. If neither file is present, the status is
  `Created`.
- The import is the plugin's own `Bind` calls, frozen, run on the plugin's `Config`. BepInEx's
  `ConfigFile` read the `.cfg` in its constructor, before the owner held the file. So the import
  sets `Config.SaveOnConfigSet = false`, then calls `Config.Reload()`, then binds. Without the
  `Reload`, the values would come from a read that the owner's snapshot does not cover. With
  `SaveOnConfigSet` off, no `Bind` writes the `.cfg`.
- The `.cfg` stays byte for byte as the last pre-canonical build left it, so an older build still
  reads it. Deleting only `CameraUnlock.ini` imports the `.cfg` again at the next start. Deleting
  both gives the defaults.

## Shared fixtures

`data/fixtures/canonical-ini/` holds byte fixtures that core's C++ suite, its xunit suite and
`CameraUnlock.Core.FrameworkTests` (.NET Framework 3.5 and 4.7.2) all run unchanged. A reader,
editor or codec in any other language must pass them too. Everything under `data/fixtures/` is
`-text` in git, because the line endings, byte order marks and stray bytes are what the cases
test. `data/fixtures/canonical-ini/README.md` defines every file byte for byte.

| Directory | What it pins | Files |
|-----------|--------------|-------|
| `reader/` | the reader and the stamp | per case, `input.ini` and `expected.tsv` with `status`, `format`, `stamp`, `key` and `diagnostic` rows |
| `editor/` | the editor | per case, `case.tsv` of `set`, `set_or_insert`, `set_first`, `set_or_insert_first`, `rejects` and `refused` directives, `input.ini`, and `expected.ini` for a case that succeeds |
| `keys/` | the hotkey binding codec, both dialects | `cases.tsv`: dialect, input, `canonical` or `invalid`, canonical text |
| `codecs/` | the value codecs | `cases.tsv`: codec, input, `canonical` or `invalid`, canonical text, and the IEEE 754 bits for floats |
| `table/` | tables, apply and render | a fixture table both suites declare, and per case `input.ini` with `expected.tsv`, or `values.tsv` with `expected.ini` |
| `head-tracking/` | `HeadTrackingConfigTable` | `all-concepts.ini` and three apply cases |
| `global/` | Defaults.ini: core's render of a new file, the reader, and where the file is | `Defaults.ini`; per case `input.ini` with `expected.tsv` of `unreadable`, `format`, `value`, `line` and `pair` rows; and `resolve.tsv`, whose cases give the resolver's inputs, its candidates, and the choice's reads, creations, log lines and messages |
| `preferences/` | the four preferences a mod saves (the tracking mode pair, world-space yaw, true free look and launch-enabled): what the file holds, what the mod runs on, what the owner's `Save` writes | per case, `case.tsv` of `binds`, `preference` and `change` rows, `input.ini`, and `expected.ini` for a case with a change |
| `mutations/` | the differential corpus generator | per case `input.ini`, `keys.tsv` and `expected.tsv` of output names and SHA-256 hashes |
| `example/` | the examples in this document | `CameraUnlock.ini` |

The TSV files share one shape: ASCII, one row per LF-terminated line, fields separated by one tab.
A line that is empty or starts with `#` is a note. Section, key and value fields use one byte
escape: a byte from 0x20 to 0x7E other than `\` stands for itself, `\` is `\\`, and every other
byte is `\x` and two upper-case hex digits (`\x09` for a tab, `\xE9` for a cp1252 `é`). A port
parses the rows, runs its own implementation, renders its result as the same rows and compares
the lists exactly.

## For a launcher or another tool that edits the file

The owner is not the only program that may edit a canonical file. A launcher edits Defaults.ini,
which holds the settings every game shares. It writes a game's `CameraUnlock.ini` in one case
only: where the mod ships the rows of its file as JSON (`cameraunlock_config_schema`,
[c-interface.md](c-interface.md#the-rows-as-json)), a launcher may edit the rows that JSON lists
and no others, each by the editor's rules and the checked write below. For every other mod a
launcher writes no game file. Lopari only edits Defaults.ini (owner answer of 2026-09-25), and a
per-game value other than the in-game toggles is set by editing that game's `CameraUnlock.ini` by
hand. The owner reads any valid edit to either file, so a tool that edits a game's file needs no
change in the mods. A tool that edits either file follows the owner's rules:

- Edit a game's `CameraUnlock.ini`, never the legacy file, and only when it has the stamp and a
  `ConfigFormat` the tool implements. The legacy file is what an older build reads, and the mod
  imports it only while `CameraUnlock.ini` is absent. On a global concept row not marked
  `PerGame`, a tool may write `default` to make that game follow Defaults.ini again. The config
  descriptor's `per_game` names the rows where `default` means the game's own value instead.
  `CollisionMargin` and `CollisionChannel`, which are not global, never follow it.
- Change values with the editor's rules and nothing else:
  - every other byte is kept;
  - a replaced line keeps its key's spelling and the white space around `=`;
  - a repeated key has its last occurrence replaced;
  - a missing key goes after the last key line of its section, and a missing section goes at the
    end;
  - new lines use the file's most common line ending;
  - a section and a key are written as printable ASCII, and a value as printable ASCII or
    well-formed UTF-8 with no control byte other than a tab inside it (this is how a string row
    holds a device's name in the player's own language);
  - the editor refuses a UTF-16 file and one holding a NUL byte.

  `editor/` pins all of it.
- Read with the reader's rules (`reader/`), and read the edited bytes back before writing them.
- Write a game's file the way the owner's `Save` does ([Save](#save)): the edited bytes go to a
  temporary file beside it, which takes the file's place only if the file still holds the bytes
  the tool read. A file that changed in the meantime is read and edited again, never overwritten.
- Expect no protection from the running mod. The owner's lock covers one process, and its check
  that the file still holds the bytes it read is a separate operation from its replacement. So a
  tool's edit that lands between the two is overwritten by the mod's save. Edit the file while the
  game is not running, or accept that the edit may be lost.
- Take section and key names from `data/config-schema.json`. A hotkey value written by a tool
  must be one the mod's dialect reads.

Defaults.ini has extra rules, since every mod that reads it reads it the same way (see
[Reading it](#reading-it)):

- Read it with the reader's rules. Refuse to edit a file saved as UTF-16, holding a NUL byte or
  with a newer `ConfigFormat`. Never delete it, regenerate it from scratch, or drop keys and
  comments the tool does not know: it holds the player's own values, and an uninstall leaves it in
  place.
- Write the whole file at once: the new bytes go to a temporary file beside it, which then takes
  its place by a rename or `File.Replace`, as the checked writer does. The owner reads whatever
  bytes are on disk at `Load`. A game that starts while a tool truncates the file and writes it in
  place can read it halfway, and then runs on the built-in value of every row not yet written,
  `UdpPort` included, until it reads the file again.
- Write values as the canonical codecs write them, within the schema's ranges, with hotkeys only
  from the 98 key names the file's header lists, and `RotationEnabled` and `PositionEnabled`
  together as a mode that `preference_modes` in `data/pipeline-conformance.json` lists. `default`
  is refused there. A key the file lacks is inserted by the editor's rule, and keys and comments
  the tool does not know stay as they are.
- A tool may edit it while games run. No mod writes it once it exists, so no update is lost. Each
  game reads the new values at its next start, or at its next `Reload`.
- A tool that creates it where none exists writes it only where no file has appeared, and keeps
  its own copy of the header lines identical to `data/fixtures/canonical-ini/global/Defaults.ini`.
  A key it leaves out reads as the built-in value.

### The config descriptor

A package tells a launcher where its canonical file is, and which of its rows the game keeps for
itself, with a top-level `config` block in `launcher-manifest.json`:

```text
"config": {
  "path": "BepInEx/config/CameraUnlock.ini",
  "anchor": "game_root",
  "legacy_source": "BepInEx/config/com.cameraunlock.subnautica.headtracking.cfg",
  "canonical_since": "1.1.0",
  "per_game": {
    "WorldSpaceYaw": "false"
  }
}
```

The paths and version above only show the shape. Each repo's values come from its own entry in
`data/config-format.json` and its own history.

- `path` is the file, relative to `anchor`, with `/` between segments. The file is named
  `CameraUnlock.ini`.
- `anchor` is `game_root` (the default when absent), `exe_dir` or `mod_home`, as for a seed.
- `legacy_source` is the legacy file the import reads, in the folder of `path`, present exactly
  where `data/config-format.json` records one.
- `canonical_since` is the first version of the mod that shipped the canonical file, present
  exactly when the repo is in `legacy`. A launcher can warn before installing an older version.
- `per_game` maps each concept id that `data/config-format.json` `per_game` lists for the repo to
  the value text the committed file holds on that row. It is `{}` for a repo with none. These are
  the rows the game keeps for itself: its table marks them `PerGame()`, so `default` there means
  the game's own value, and Defaults.ini never reaches them.

With this block alone, a launcher writes no game file. It edits Defaults.ini, and reads a game's
`CameraUnlock.ini` for display only. `per_game` tells it which rows are the game's own, and what
they hold when the file says `default`, leaves the row out, or holds a value the mod refuses.
Every other global concept row in the file follows Defaults.ini unless the file sets a value on
it. `CollisionMargin` and `CollisionChannel` are not global and are never in `per_game`: every
game keeps its own, and Defaults.ini has no line for either. The one case where a launcher edits a
game's file, a mod that ships its rows as JSON, is described at the top of this section.

There is no format field: the file's `[CameraUnlock] ConfigFormat` names the dialect. A package
with more than one config file has no block, and no variant has one.

`scripts/check-config-descriptor.mjs` holds every rule, and `pixi run validate-manifest` runs them
on the built ZIP against the repo it was built from:

- The block has those five fields and no others. A `rows` field (the preference values the block
  held before launchers stopped writing game files) is refused by name. `path` and
  `legacy_source` are relative, with no `\`, drive, root, or empty, `.` or `..` segment. `anchor`
  is one of the three values.
- `path` names `CameraUnlock.ini`, the fleet's one config name. No `v*` release from before the
  canonical format reads a file of that name, so a launcher that reads it never mistakes it for
  the file an older version of the mod reads after a rollback.
- `per_game` is an object whose values are text, and no value is `default` in any case.
- `canonical_since` is written `x.y.z`, and the built ZIP has a `mod_info.version` to compare it
  with. A package whose version is below `canonical_since` is a pre-release of it, and passes with
  a warning. A pre-release version sorts below its release, so a `1.1.0-rc1` build with
  `canonical_since` `1.1.0` warns too. Only a release below `canonical_since` fails (see below).
- `delivery_mode` is `manifest`, `manifest_variants` or `manifest_versioned`.
- The repo is converted, and `data/config-format.json` records one config file for it.
  - `game_root` needs exactly one `installed` path, and `path` is that path.
  - `exe_dir` needs `path` to be the tail of every `installed` path, and `path` beside each
    executable that `data/games.json` records for the game to be one of them. This is the anchor
    for a file with one path per store layout.
  - `mod_home` is for a file with no `installed` path.

  `legacy_source` is in the folder of `path` and has the name the entry records.
- The manifest seeds no config and ships none through `files[]`. That rule holds for every
  converted repo, with or without a block (Launcher seeds, under "Install, uninstall and manual
  packages").
- `per_game` names exactly the ids `data/config-format.json` `per_game` lists for the repo. A
  missing id and an extra one both fail. Each value is the committed file's text on the row, as
  the reader returns it, so a stale value fails, and the committed file holds a value there, never
  `default`. For a row the renderer comments out (`; Key=value`, an Engine row marked `PerGame()`
  at its default), the value is the commented value. An entry in `data/config-format.json` needs
  the owner's approval date, so a game cannot keep a row for itself by accident.

`path`, `anchor`, `legacy_source` and `canonical_since` are written by hand at the conversion,
with `"per_game": {}`. `scripts/encode-seed.mjs`, which `render-config` runs, then writes
`per_game` from `data/config-format.json` and the committed file, and changes no other byte of the
manifest. `--check` exits 1 when `per_game` is stale. It refuses a block that still has `rows`;
replace that with `"per_game": {}` by hand.

No rule compares the block with what the mod's code reads. The rules compare it with
`data/config-format.json`, which records `CameraUnlock.ini`. A repo whose build still reads its
legacy file must move its owner to `CameraUnlock.ini`, with the legacy file as the owner's legacy
path, before (or in the same change as) adding the block or re-rendering its README config block.
If either is written first, it passes every check and describes a file the build does not read.

The committed file keeps the rows the block lists the same as the rows the table marks
`PerGame()`. `render-config` writes a value on a `PerGame()` row and `default` on every other
global concept row, and the lint fails a value on a row `per_game` does not list and `default` on
one it lists.

A conversion writes `canonical_since` as the version it will be released in, and the repo keeps
its last release's version until the release bumps it. So every package built in between (a
local `pixi run package`, or a CI build of a branch) is below `canonical_since`, which is why
packaging only warns. A release below `canonical_since` fails, since the block says the canonical
file first shipped in a later version. The first release at `canonical_since` passes:

- `scripts/check-config-descriptor.mjs --release <x.y.z> <repo>` checks the committed manifest's
  `canonical_since` against the version being released, and `Assert-ReleaseNotBelowCanonicalSince`
  (`powershell/ReleaseWorkflow.psm1`) runs it. `New-ReleaseTag` runs it before it creates the
  tag. A release script that calls it as soon as it has resolved the version, before it writes
  any file, leaves nothing behind when the release is refused.
- In a GitHub Actions build for a `v<x.y.z>` tag (the trigger of every release workflow in the
  fleet), validate-manifest and `Copy-SharedBundle` (`check-config-descriptor.mjs --package`) fail
  a `canonical_since` above `x.y.z`. That catches a release whose script never ran the check, and
  a mod's own release workflow that packages through `Copy-SharedBundle` or runs validate-manifest.

Conformance's `config-descriptor` check runs the same rules on the committed manifest, except the
check of `mod_info.version`, which packaging stamps. It also fails:

- a converted repo delivered by manifest whose one config file `data/config-format.json` records
  as stamped, and which has no block (a stamped file the entry does not record is
  config-format's finding);
- in a clone with its tags, a `canonical_since` that is not above every `v*` tag whose committed
  config has no stamp. A shallow clone has no tags, and the check warns that it did not run.

Packaging stamps `mod_info.version` by reading the manifest with `ConvertFrom-Json` and writing it
with `ConvertTo-Json -Depth 10`. `pixi run test-config-descriptor` runs that round trip over a
block with a `per_game` row and one with `{}`, and compares the results. `Copy-SharedBundle` runs
the same rules on the committed manifest through `Assert-LauncherManifestConfig`. So a package
script that never calls validate-manifest still refuses `rows` and a stale `per_game`, and, in a
converted repo with or without a block, a seed or `files[]` row of `CameraUnlock.ini` or the
legacy file. A converted repo with no block yet fails conformance but still packages.
`scripts/check-config-descriptor.mjs --package` reads whether a repo is converted from its
committed config, so packaging any repo with a `launcher-manifest.json` needs `node` on `PATH`.

## Tooling

In core:

| Command | What it does |
|---------|--------------|
| `pixi run check-config-schema` | Fails when the C++ and C# files generated from `data/config-schema.json` and `data/keys.json` are stale. `node scripts/generate-config-schema.mjs` regenerates them |
| `pixi run check-config-format` | Checks the shape of `data/config-format.json` and pins its `legacy` names. A `per_game` entry names a canonical concept id, a reason and the date the owner approved it, and a repo's list names both of `RotationEnabled` and `PositionEnabled` or neither |
| `pixi run check-canonical-ini-js` | Runs the reader and key fixtures through core's script grammar (`scripts/lib/canonical-ini.mjs`, `scripts/lib/key-bindings.mjs`) and holds the lint to its rules |
| `pixi run check-doc-examples` | Fails when a C++ or C# block in `docs/` is not a run of lines of the test it names, or an ini block is not the fixture it names |
| `pixi run test-config-descriptor` | Checks that a good config descriptor passes and one mutation per rule fails, and runs encode-seed's `per_game`, validate-manifest, conformance and packaging on it. It also checks that a converted repo seeds and ships neither `CameraUnlock.ini` nor its legacy file, in the manifest or the install scripts. Entry shapes the fleet may stop having, such as a converted repo that records no committed file, are entries the test adds to its own copy of `data/config-format.json`, which the scripts it runs read through `CAMERAUNLOCK_CONFIG_FORMAT` |
| `pixi run config-report` | The fleet report: game-local keys three or more canonical repos share, local section names in use, and each repo's `per_game` rows with the value its canonical committed file holds there |

In a mod repo, and in conformance:

- **`render-config`**, the pixi task from `scripts/templates/render-config-task-cpp.toml` or
  `render-config-task-csharp.toml`, rewrites the committed file from the table (the C++ test
  binary's `--render-config <path>` mode, or the C# render test with
  `CAMERAUNLOCK_RENDER_CONFIG=write`) and then runs encode-seed.
- **`scripts/encode-seed.mjs`** rewrites the config descriptor's `per_game` in
  `launcher-manifest.json`: each row `data/config-format.json` `per_game` lists for the repo, with
  the value text the committed file holds there. It leaves every other byte of the manifest as it
  was, writes no seed, and refuses a block that still has `rows`. `--check` exits 1 when
  `per_game` is stale.
- **`node scripts/check-canonical-config.mjs [repo ...]`** lints each stamped committed file. It
  requires:
  - the reader finds nothing to report;
  - CRLF endings, no byte order mark, ASCII only;
  - `Key=value` and `[Name]` written plainly, each section once;
  - `[CameraUnlock]` holding `ConfigFormat=1` alone;
  - every concept at the schema's section and key, spelled as the schema spells it and not as an
    alias;
  - no non-canonical or retired concept, no spelling `non_canonical_keys` lists, no
    `[Sensitivity]`, `[Inversion]`, `[Reticle]` or `[Deadzone]` section, and no key in one of the
    sections `non_canonical_keys` lists;
  - each schema section spelled as the schema spells it;
  - local sections and keys in PascalCase, each local key used once in the file, none of the bare
    nouns above and none starting with `Chord`;
  - every global concept row holding `default` (compared without case), except the rows
    `data/config-format.json` `per_game` lists for the repo. Those hold the game's own value and
    never the token, and a hotkey one holds a key list in the file's dialect;
  - a `CollisionMargin` or `CollisionChannel` row holding a value or commented, never `default`;
  - every local key in `[Hotkeys]` a key list in the file's dialect, where `default` is an ordinary
    value like any other;
  - no global concept row commented out under its own section (`; Key=value`, the form the
    renderer gives an Engine row marked `PerGame()` at its default) unless `per_game` lists it;
  - the file tracked by git and `-text`.

  It checks no other comment. A hotkey a game takes for itself is a `per_game` hotkey row (see
  [A key the game takes](#a-key-the-game-takes)).
- **Conformance** (`pixi run conformance`) has these checks:
  - `config-format` runs the lint. It also fails a converted `legacy` repo with no legacy folder
    (an REFramework repo needs none: its import is core's `PluginConfigLegacyImport`), a repo
    outside `legacy` with one, and a repo outside `legacy` and `exempt` whose committed file is
    missing, unrecorded or unstamped.
  - `config-legacy-reader` fails a converted repo whose source outside its legacy folder uses
    `GetPrivateProfile*`, `WritePrivateProfile*`, `IniReader`, `IniWriter`, `ParseIniConfig`,
    `ParseIniFile` or BepInEx's `ConfigFile.Bind`, unless `allow_legacy_symbols` records a use that
    reads no config.
  - `config-preserve` fails `CameraUnlock.ini`, the legacy file or the committed file's name (a
    stamped file `data/config-format.json` does not record counts as the committed file) in
    `install.cmd`'s `MOD_DLLS` or `MOD_SEED_FILES`. Where `uninstall.cmd` dispatches to
    `uninstall-body.cmd`, it also fails the same names in its `MOD_SEED_FILES`, and an installed
    path, or the legacy file beside one, missing from its `PRESERVE_FILES`.
  - `readme` fails a converted repo whose README config block is missing or differs from the
    rendered one, and an unconverted repo that has one.
  - `config-descriptor` holds the committed manifest to the config descriptor's rules (see
    "The config descriptor") and fails a converted repo's manifest that seeds or ships its config.
  - `config-defaults` fails a converted repo's tracked C#, C++ or header source that:
    - names `DefaultsFile.At` / `DefaultsFile::At` outside a test folder, since a mod never points
      at a fixed path;
    - is inside a test folder and names `DefaultsFile.PerUser` / `DefaultsFile::PerUser`;
    - is inside a test folder, builds a `ConfigOwner` or initialises `PluginMod`, and never names
      `At`, since a test never reads or creates the player's real Defaults.ini. Building a
      `ConfigOwner` means `new ConfigOwner<`, a `ConfigOwner<...>` object, `make_unique`,
      `make_shared` or `make_optional` of one, a `std::optional` of one built `in_place`, or an
      `emplace` into a `std::optional` owner declared in any of the repo's C++ sources.
      Initialising `PluginMod` means `PluginMod::Instance().Initialize`, `Initialize` through a
      reference or pointer bound to `PluginMod::Instance()`, or `InitializePlugin`.

    A test folder is a folder named `test` or `tests` in any case, or one whose name ends in
    `Tests`, so the differential test's `tests/config_differential/` is one. The rule is per file:
    a test file that names `At` for one owner passes for every owner it builds.
- **The README config block** sits between `<!-- cameraunlock:config -->` and
  `<!-- /cameraunlock:config -->` in the Configuration section. From core's own checkout,
  `pixi run readme --write <repo>` inserts and updates it, and `pixi run readme --print config
  <repo>` prints it for NEXUS_MODS.md, where `<repo>` names a sibling checkout. With no repo name,
  `scripts/generate-readme.mjs` works on the folder above core, which is the mod when it runs from
  the mod's `cameraunlock-core` submodule.
- **`pixi run validate-manifest`**, in a converted repo, fails a package whose manifest seeds, or
  ships through `files[]`, `CameraUnlock.ini`, the legacy file or a file named like the committed
  config, with or without a config block. It also fails when the Nexus ZIP of the same build (the
  installer ZIP's name with `-nexus.zip`) contains a file at an `installed` path of the config, or
  at the legacy file beside one, or at the tail of either. Any other `release/*-nexus.zip` is from
  an older build, so it gets a warning and is not checked. A ZIP whose manifest has a config
  descriptor is held to its rules.

## Changing the format

- **Adding** a concept, a key name, an alias or a local row is safe and never changes
  `ConfigFormat`. A new concept goes into `data/config-schema.json` with a field on both
  `HeadTrackingConfigData` and `HeadTrackingConfig` and a binding in both `HeadTrackingConfigTable`s
  in the same change: `HeadTrackingConfigTable` throws for a canonical concept it has no binding
  for, and the tests that build it with every concept fail. The concept reaches a mod's file only
  when that mod names it.
- **Removing** a concept or an alias, or moving an alias between concepts, changes what files on
  players' disks mean. Changing a default in core's types is breaking too: it changes every new
  file, and every file that leaves the key out. It also never reaches a player whose Defaults.ini
  already exists, since that file keeps the value it was created with and no mod changes it.
- **A concept that stops being global** (`"global": false` in the schema) is breaking: rows
  holding `default` in files already on players' disks would read the game's own default instead
  of Defaults.ini's. `CollisionMargin` and `CollisionChannel` left the global set before any
  converted release, so no file on a player's disk holds `default` on them. A concept that
  becomes global is breaking in the opposite direction, for every game whose own default differs
  from the schema's.
- **A `per_game` entry added after a repo's first converted release** is breaking in the same way,
  for the same rows of that repo. For `UdpPort` it stops tracking for a player whose tracker sends
  to the port Defaults.ini names. Such an entry is approved as a breaking change and named in the
  repo's changelog.
- **A changed grammar or codec** that an older reader would misread needs a new `ConfigFormat`
  and a conversion from the old one, in core, for every mod at once. Nothing like that exists yet.
- The frozen code (`ini_reader`, `value_guards`, `PluginConfig::Read` and every repo's legacy
  folder) does not change: each import must read an old file the way its published build did.
