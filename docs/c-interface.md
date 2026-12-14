# The C interface

`CameraUnlockCore.dll` is cameraunlock-core for a host written in neither C++ nor C#: a Java
agent, a Lua or Python script, a Rust plugin. It exposes the head tracking pipeline, the config
owner, the hotkey poller and the file log as plain C functions. A host that loads it writes no
receiver, interpolation, smoothing, lean clamp, aim transition or config reader of its own, and no
C++.

- Declarations: `cpp/include/cameraunlock/c/cameraunlock.h`.
- Implementation: `cpp/src/c/cameraunlock_c.cpp`.
- Tests: `cpp/tests/c_interface_tests.cpp` calls every function through the DLL, with real
  OpenTrack datagrams and a config file in a scratch folder.

It is Windows only, because the config owner and the hotkey poller are.

## Building it

Core's CMake builds it when `CAMERAUNLOCK_BUILD_C` is on:

```text
cmake -S cameraunlock-core/cpp -B build/core -DCAMERAUNLOCK_BUILD_C=ON -DCAMERAUNLOCK_BUILD_TESTS=OFF
cmake --build build/core --config Release --target cameraunlock_c
```

The output is `build/core/Release/CameraUnlockCore.dll`, with the C++ runtime linked in. A mod
ships it beside its own code and loads it by full path.

## Rules that hold for every function

- Plain C and fixed-width types. Text in and out is UTF-8 and NUL terminated, except the path
  `cameraunlock_config_watched` gives, which is UTF-16. Paths are full paths.
- No exception leaves the library. A function that fails returns `CAMERAUNLOCK_ERROR` (-1), or
  `NULL` for `cameraunlock_aim_mode_label`. `cameraunlock_last_error` gives the calling thread's
  last reason as text. The same line goes to the log, at most once a second while one thread's
  call keeps failing for the same reason, so a call that fails every frame does not write a line
  every frame.
- The library never calls the host and keeps no pointer the host passed.
- Every struct starts with `struct_size`. The host sets it to the size it was compiled with, both
  in structs it fills and in structs the library fills. A size that differs from the library's is
  refused, and the reason names both sizes.
- `cameraunlock_abi()` returns `CAMERAUNLOCK_ABI`. When a host loads the DLL, it compares this with
  the number it was written against before it looks up any other function, and stops if they
  differ. The number goes up when a function is added, when a function's meaning changes and when
  a struct's layout changes, so the side with the lower number is the older one.
- `cameraunlock_struct_size(which)` returns the library's size for a struct. A binding that
  declares the structs in its own language checks each one against it at load.
- Nothing joins a thread when the process ends. The receiver's and the poller's threads belong to
  objects that are never destroyed, so the host's process simply ends. `cameraunlock_session_stop`
  joins the receiver's threads, for a host that stops tracking but keeps running.

## Threads

| Calls | Thread |
|---|---|
| `cameraunlock_session_frame`, then `cameraunlock_session_lean` | One thread, the one that draws. The pair is one frame's work. |
| `cameraunlock_view_frame`, then `cameraunlock_view_lean`, for each view | The same thread, one view after another. The pair is one view's work for the frame. |
| `cameraunlock_session_configure`, `_start`, `_stop`, `cameraunlock_view_start`, `_stop` | Any. They wait for a frame in progress to finish. |
| `cameraunlock_session_cycle_tracking_mode`, `_cycle_aim_mode`, `_set_aim_mode`, `cameraunlock_hotkeys_take`, `_drop`, `cameraunlock_log_*`, `cameraunlock_last_error`, `cameraunlock_abi`, `cameraunlock_struct_size`, `cameraunlock_aim_mode_label` | Any, at any time. |
| `cameraunlock_config_*` | Any, but only one of them at a time. `_load`, `_reload`, `_save_*`, `_option_save` and `_render` read or write a file, so never call them from the thread that draws. |

A mode changed on another thread takes effect from the next frame, in every view.

## The frame

Once per rendered frame the host fills a `CameraUnlockFrameInput` and calls
`cameraunlock_session_frame`. It gets back one `CameraUnlockFrame` holding the pose to apply and
the tracker's state.

Input:

| Member | Meaning |
|---|---|
| `flags` | `CAMERAUNLOCK_FRAME_ACTIVE` when tracking applies this frame. Clear it in a menu, on a loading screen or with the master toggle off: the pipeline's state is dropped, and the next active frame starts at the tracker's pose. `_LEAN` when the host applies a positional lean. `_AIMING` while the sights are up. `_RIG_AVAILABLE` when the transform that carries the weapon can be moved. `_CLOCK` to have core measure time. |
| `now_ms` | A clock in milliseconds that never goes backwards. The aim transitions run on it, and a clock that went back would freeze a transition where it is. |
| `delta_seconds` | The frame time. With `_CLOCK` set, core measures the frame time and the clock itself, and this is instead the longest frame taken whole (a longer one counts as that long). |
| `tan_half_fov`, `tan_half_fov_base` | The tangent of half the field of view drawn now, and of half the game's un-zoomed one, both measured the same way up the picture. Equal when nothing is zoomed. |
| `forward_stop` | With the sights up, how far along the aim a lean may move the eye. Infinity for no stop. |
| `aim_forward` | The direction the clean camera looks, unit length, in the host's world axes. |
| `tracker_to_world` | Three rows of three. The lean in the host's world axes is this matrix times the tracker's (x, y, z). It carries the host's axis signs and the direction the body faces, which only the host knows. |

Output:

| Member | Meaning |
|---|---|
| `flags` | `CAMERAUNLOCK_STATE_LISTENING`: the port is bound. `_POSE`: tracking applies and the tracker has sent a pose. `_FRESH`: a packet arrived within `data_freshness_ms`. `_REMOTE`: the sender is not on loopback. `_ROTATION`: apply yaw, pitch and roll. `_LEAN` and `_LEAN_QUERY`: see [The lean](#the-lean). `_RELEASE_RIG`: the rig was carrying a share of the lean and no longer is, after the last frame, a stop or a frame that did not ask for a lean. The host puts the rig back. `_LOG`: `cameraunlock_log_take` has lines. |
| `yaw`, `pitch`, `roll` | Degrees, in the tracker's directions. What the view turns by: all three scaled by `tracker_share`, and yaw and pitch also by the zoom and by stock sights. |
| `light_yaw`, `light_pitch`, `light_roll` | The same three times `light_multiplier`, for a carried light. |
| `head_yaw` to `head_z` | The tracker's pose after interpolation, smoothing and the position limits, before the zoom and stock sights. Degrees, and metres in the tracker's axes. For a trace. |
| `pose_share` | How much of yaw, pitch and the lean reaches the view: `tracker_share` times what stock sights leave, which is 1 at the hip and 0 with the sights up. |
| `tracker_share` | How much of the tracker's pose reaches the view at all: 1 while it sends, 0 once it has gone quiet. |
| `zoom_factor`, `delta_seconds` | The zoom factor and the frame time that were used. |
| `tracking_mode`, `aim_mode` | The modes this frame ran in. |

The pose is in the tracker's axes and signs. Converting it to the engine's is the only pipeline
code the host writes. Negative z is the forward lean, and the doctrine's "Tracker axis signs" says
where to start for yaw, roll and x.

When a tracker goes quiet:

- `_POSE` stays set and `_FRESH` clears.
- The last pose eases out of the view: `tracker_share` falls from 1 to 0 over a second, so closing
  the tracker gives the view back to the game.
- When it sends again, the pose eases back in over half a second.
- A view that starts applying (after a menu, a load or the master toggle) while the tracker is
  quiet starts at 0, and one that starts while it sends starts at 1.
- A tracker's first pose is applied in full at once, since there is nothing before it to ease out
  of.
- `head_yaw` to `head_z` keep reporting the last pose in full.

## The lean

No function takes a callback, so the world query the lean clamp needs stays in the host and the
host passes in its answer. When a frame's flags include `CAMERAUNLOCK_STATE_LEAN`, the host calls
`cameraunlock_session_lean` once before the next frame:

1. If the flags also include `CAMERAUNLOCK_STATE_LEAN_QUERY`, the host queries its world from the
   clean eye along `query_direction` for `query_reach`, and fills a `CameraUnlockObstruction`:
   `queried` 1, then `blocked` 1 with the `distance` to the surface, or `blocked` 0 for a clear
   path. `queried` 0 means the query could not run: the lean passes unclamped and
   `CAMERAUNLOCK_LEAN_QUERY_FAILED` is set for the host to log.
2. `cameraunlock_session_lean` returns a `CameraUnlockLean`. `camera` is the share that moves only
   the view. `rig` is the share that moves the weapon and the bullet's start point with the eye.
   Both are in the host's world axes, and the eye is at the clean eye plus both. `asked` and
   `given` are the lean's length before and after the world query, and `CAMERAUNLOCK_LEAN_CONTACT`
   says the eye is held short.

Core holds the eye `collision_margin` short of the surface. It tightens at once and opens again
slowly, and as the sights come up it hands the part of the lean across the aim to the rig. A host
whose query sweeps a shape of its own reports the distance at which the eye must stop, plus the
margin.

If a frame asked for a lean and the call never came, the next frame returns an error.

## Settings

`cameraunlock_settings_defaults` fills a `CameraUnlockSettings` with core's defaults.
`cameraunlock_session_configure` applies one to the session, whole, between one frame and the
next. It holds:

- the tracking mode and the aim mode
- the two smoothing values
- the five position limits
- the lean clamp's margin and release, and whether the clamp runs
- `data_freshness_ms` and `light_multiplier`

A host with a config file passes the `settings` member of the `CameraUnlockConfig` that the load
filled, unchanged.

`cameraunlock_session_cycle_tracking_mode` and `cameraunlock_session_cycle_aim_mode` move to the
next mode and return it. `cameraunlock_aim_mode_label` returns the text every mod shows for an aim
mode. `cameraunlock_session_set_aim_mode` sets one mode, for a game whose cycle is not core's four:
where the game draws its own reticle whenever the sights are up, free look without a marker is the
same as free look with one, so the host skips it.

## The receiver

`cameraunlock_session_start(port)` listens for OpenTrack datagrams. Starting a session that is
already started is an error. A port that cannot be bound is not an error: the system's reason goes
to the log, the bind is retried every 500 ms, and `CAMERAUNLOCK_STATE_LISTENING` shows when it
succeeds. Every start logs one of two lines, `Listening for OpenTrack datagrams on UDP port <n>` or
`Failed to bind UDP port <n>: <the system's reason>`, and a later successful retry logs
`Bound UDP port <n> after <s>s of waiting`. A host's troubleshooting text can name them.

What a host can tell its users about the tracker:

- It must send the OpenTrack UDP protocol over IPv4 to the port in `[Network] UdpPort`. Core
  listens on IPv4 only, so a tracker pointed at `::1` or any other IPv6 address reaches nothing.
- A tracker sending to `127.0.0.1` (any `127.x.x.x`) is local and gets `LocalSmoothing`. A tracker
  sending to any other address is remote and gets `RemoteSmoothing`, including this machine's own
  network address.
- One tracker at a time. The receiver follows the first sender it hears and ignores any second
  sender until the first has been silent for two seconds. The log names both.
- A datagram is dropped whole if a value is not a number, an angle is beyond 360 degrees or a
  position is beyond 100 m.

## Views

A game that draws more than one first person view in a frame, as split screen does, gives each one
its own view: there are `CAMERAUNLOCK_VIEWS` of them, numbered from 0. A view is one camera and one
tracker. It has its own receiver on its own port, and its own interpolation, smoothing state, lean
clamp, aim transitions, frame clock and pending lean, so no player's head, wall or sights affect
another's.

| Function | Equivalent, for the view named |
|---|---|
| `cameraunlock_view_start(view, port)` | `cameraunlock_session_start` |
| `cameraunlock_view_stop(view)` | `cameraunlock_session_stop` |
| `cameraunlock_view_frame(view, input, out)` | `cameraunlock_session_frame` |
| `cameraunlock_view_lean(view, obstruction, out)` | `cameraunlock_session_lean` |

- View 0 is the session. Each of those four `cameraunlock_session_*` functions is its
  `cameraunlock_view_*` counterpart with view 0, so a host with one view calls what it always did,
  and a host that adds a second player starts view 1 alongside it.
- Settings and the two modes are shared by all views. `cameraunlock_session_configure`,
  `_cycle_tracking_mode`, `_cycle_aim_mode` and `_set_aim_mode` reach every view, including one
  started later, and every view's frame returns the same `tracking_mode` and `aim_mode`.
  `cameraunlock_config_save_tracking_mode` and `_save_aim_mode` save that one pair.
- A view outside 0 to `CAMERAUNLOCK_VIEWS` - 1 is an error, and the reason names the number.
- Two started views cannot listen on the same port, because two receivers there would split one
  tracker's datagrams between two players. The second start is an error that names both views and
  the port. Stopping a view frees its port.
- A view that was never started behaves like a session that was never started: its frame
  succeeds, with no `_LISTENING` and no `_POSE`.
- Frame and lean are a pair in each view. If a view's frame asked for a lean and the call never
  came, that view's next frame returns the error, and the other views carry on.
- Log lines about a view other than 0 end in ` (view <n>)`, including the receiver's own lines:
  `Listening for OpenTrack datagrams on UDP port 4243 (view 1)`. View 0's lines are the session's
  and are not marked.

The host decides which tracker belongs to which player: it starts each view on a port and tells
its users which port is whose.

## The config

A host describes its `CameraUnlock.ini` at run time, then loads it:

1. `cameraunlock_config_describe(display_name)`.
2. `cameraunlock_config_concept(name, flags, comment, default_text)` for each row from the fleet's
   vocabulary, by its name in `data/config-schema.json`. `CAMERAUNLOCK_ROW_WRITABLE` marks a row a
   save may change. `default_text` sets the game's own default for a concept that is not global
   (`CollisionMargin`, `CollisionChannel`). For a global concept it needs
   `CAMERAUNLOCK_ROW_PER_GAME`, which in turn needs the owner-approved `per_game` entry described
   in `docs/canonical-config.md`.
3. `cameraunlock_config_local_bool`, `_int`, `_float`, `_enum`, `_text`, `_hotkey`, `_hotkey_held`
   and `_hotkey_taps` for the game's own rows. Each returns the row's number.
   `CAMERAUNLOCK_ROW_LIVE` marks a row that `cameraunlock_config_reload` reads again while the game
   runs. When a hotkey row is reloaded, its new keys replace its old ones on the poller.
4. `cameraunlock_config_load(path, defaults_path, out)`. `defaults_path` is `NULL` in a mod, which
   means the player's own Defaults.ini, and a scratch file in every test.

The description builds the same table a C++ mod builds, so every rule the config owner and the
table enforce on a C++ table applies here too. A refused row is an error at the call that added it,
with the table's own reason.

`cameraunlock_config_render(path)` writes the file a first start creates. A mod's build calls it,
after the same description, to produce its committed `config/CameraUnlock.ini`, from which the
README's config block is generated. So the description lives in one place in the host, called by
both the mod and its build.

`cameraunlock_config_schema(buffer, capacity)` returns the description's rows as JSON, for a
program that shows and edits the game's `CameraUnlock.ini` without any of the game's code: see [The
rows as JSON](#the-rows-as-json).

`cameraunlock_config_watched(which, buffer, capacity, recorded)` returns what the reload checks:
the path of the file or of Defaults.ini, and the write time the library recorded for it. A host can
read the two write times itself, and if both match what was recorded, treat the result as
`CAMERAUNLOCK_RELOAD_UNCHANGED` without calling `cameraunlock_config_reload`. That way a poll that
finds nothing changed holds none of the library's locks while it waits for Windows. The path is
UTF-16, the only text here that is not UTF-8, because the host passes it to Windows and an
unpaired surrogate has to come through unchanged.

Reading and saving rows:

- `cameraunlock_config_get_int`, `_get_float` and `_get_text` read a local row.
- `cameraunlock_config_get_concept_keys(name, buffer, capacity)` reads one of the fleet's key lists
  by name, such as `CycleTrackingModeKey` or `FirstPersonKey`: the keys the load gave the row,
  which `cameraunlock_hotkeys_start` listens for and which a reload does not change.
- `cameraunlock_config_save_int`, `_save_float` and `_save_text` write a local row.
- `cameraunlock_config_save_keys(row, keys)` writes a local key list row, and
  `cameraunlock_config_save_concept_keys(name, keys)` writes one of the fleet's by name. The row
  must be marked `CAMERAUNLOCK_ROW_WRITABLE`, and the keys are stored as their canonical text. Once
  `cameraunlock_hotkeys_start` has run, the poller listens for the new keys from its next check
  and stops listening for the old ones. A key that is down when the list changes does nothing for
  that press, since it is most likely the key the player pressed to choose it.
- `cameraunlock_config_save_rows(rows, values, count)` writes several rows that are not text or
  keys in one write of the file, or writes none of them if one is refused.
- A text row holds exactly what the file holds, such as a device's name, and a save writes it as
  UTF-8. A text row is not an option (see [Options](#options)): a host that shows one on an
  options screen uses a control of its own.
- `cameraunlock_config_save_tracking_mode` and `_save_aim_mode` write the session's modes, and
  `_save_world_space_yaw` writes the yaw mode, which the host holds. Each of these three is an
  error, and writes nothing, if the mod did not describe every row it writes.

## The rows as JSON

A program other than the mod, such as a launcher with a settings page for it, cannot run the
description. `cameraunlock_config_schema(buffer, capacity)` gives it the rows as text instead. A
mod's build calls it after the description, the same way it calls `cameraunlock_config_render`,
and the mod's package carries the result. It reads no file and needs nothing loaded, and returns
the same text after a load. It returns the text's length in bytes, and copies the text with its
NUL when `capacity` is at least length + 1.

The result is one line of JSON in UTF-8 with no spaces between its parts. Laid out, with two of its
rows:

```text
{
  "schema": 1,
  "file": "CameraUnlock.ini",
  "rows": [
    {
      "section": "General",
      "key": "FieldOfView",
      "label": "Field of view",
      "help": "Field of view in degrees.",
      "kind": "float",
      "default": "65.0",
      "follows_defaults": false,
      "live": true,
      "writable": false,
      "min": 40,
      "max": 110
    },
    {
      "section": "Hotkeys",
      "key": "ToggleKey",
      "label": "Toggle key",
      "help": "Turns head tracking on and off.",
      "kind": "hotkeys",
      "default": "End, Ctrl+Shift+Y",
      "follows_defaults": true,
      "live": false,
      "writable": false
    }
  ]
}
```

`schema` is 1. `file` is `CameraUnlock.ini`, the name of every game's file. `rows` holds the rows
of the file `cameraunlock_config_render` writes, in that file's order, concept rows and local rows
alike. It leaves out `[CameraUnlock] ConfigFormat`, and any Engine row (`CollisionChannel`), which a
fresh file holds as a comment. Every row has the first nine keys below, in this order, followed by
any its kind adds:

| Key | Holds |
|---|---|
| `section`, `key` | The row's section and key, spelled as in the file. |
| `label` | The key as words, the label an option has: "Field of view" for `FieldOfView`. |
| `help` | The comment above the row in the file, with lines separated by `\n`. Empty for a local row that shares the comment of the row above it. |
| `kind` | `bool`, `int`, `float`, `enum`, `text` or `hotkeys`. A key list is `hotkeys` whether its keys act on press, on hold or on taps. |
| `default` | The row's value when the file does not set it, written as the file would hold it: `true`, `65.0`, `Low`, `End, Ctrl+Shift+Y`, and empty for a key list with no keys. On a row that follows Defaults.ini, it is the value used when Defaults.ini gives none, never the word `default`. |
| `follows_defaults` | `true` for a concept row that is global in `data/config-schema.json` and not marked `CAMERAUNLOCK_ROW_PER_GAME`: writing `default` on that row of the game's file takes Defaults.ini's value. `false` for every other row: a local row, a row marked `CAMERAUNLOCK_ROW_PER_GAME`, and a concept that is not global (`CollisionMargin`). |
| `live` | `true` for a local row marked `CAMERAUNLOCK_ROW_LIVE`, which `cameraunlock_config_reload` reads again while the game runs. |
| `writable` | `true` for a row marked `CAMERAUNLOCK_ROW_WRITABLE`. |
| `min`, `max` | On `int` and `float` rows only: the lowest and highest allowed values, inclusive, as numbers. For a float these are the numbers the file's text reads as: 0.1, even though the nearest float is 0.10000000149011612. A row with no upper bound of its own gets its type's largest value: `CollisionMargin` has `3.4028235e+38`. |
| `choices` | On `enum` rows only: its words as the file holds them (`RotationOnly`), in order. |

`RotationEnabled` and `PositionEnabled` are two rows here, as in the file, although the options
combine them into one. The three rows of the aim mode are likewise separate.

It returns an error for a description `cameraunlock_config_render` refuses, for a row whose kind is
none of the six (`AccelaPlayers`, a list of players), which the reason names, and for a text row
whose default is not UTF-8.

## Options

A host whose game has an options screen a mod can add to fills it from the loaded file, with no
list of its own to keep in sync with the rows:

1. Call `cameraunlock_config_option_count()`. Then for each option call
   `cameraunlock_config_option(option, out)` and `cameraunlock_config_option_text(option, which,
   buffer, capacity)` for its id, its section, its label, the file's comment and each word of an
   enum.
2. Make one control per option according to its `kind`: a tick box for `CAMERAUNLOCK_OPTION_BOOL`,
   a slider from `min` to `max` in steps of `step` for `_INT` and `_FLOAT`, and a list of its
   `choices` words for `_ENUM`. The label names the control and the comment is its tooltip.
3. Call `cameraunlock_config_option_get(option, out)` for the value the control shows, every time
   the screen opens: a hotkey, or a hand edit of a `CAMERAUNLOCK_ROW_LIVE` row that
   `cameraunlock_config_reload` has read, may have changed it.
4. Call `cameraunlock_config_option_save(option, value)` when the player applies a change, then
   apply the value to the host's own running state, as after any save.

The options are `ConfigTable::Options()` of the described table
([canonical-config.md](canonical-config.md#options-for-a-games-own-options-screen)): every row
marked `CAMERAUNLOCK_ROW_WRITABLE` that holds a bool, an int, a float or an enum, in file order.
Marking a row writable is how a host puts it on the screen. Key lists and rows that are not
writable are not options.

Two options cover several rows:

- `RotationEnabled` and `PositionEnabled` are the one option `TrackingMode`.
- `TrueFreeLook`, `FreeLookMarker` and `StockSights` are the one option `AimMode`.

Their `source` says so, and their value is a `CAMERAUNLOCK_TRACKING_*` or a `CAMERAUNLOCK_AIM_*`.
A get returns the session's mode, and a save sets the mode on the session before it writes the
rows.

A value is always one `double`: a bool as 0 or 1, an int, a float, or an enum as the index of its
word. A value the option cannot hold is an error, and nothing is written or set on the session.

A game without the whole aim cycle leaves a word out of its list and maps the indexes itself.
`CAMERAUNLOCK_OPTION_AIM_MODE` tells it which option that is.

## Hotkeys

`cameraunlock_hotkeys_start` puts the loaded file's key lists on core's poller: the fleet's four,
where the description has their rows, and every local hotkey row with the bit it was described
with. `cameraunlock_hotkeys_take` returns, as bits, the actions whose keys went down since the last
call, and clears them. `cameraunlock_hotkeys_drop` clears them without returning them. A host calls
it when it starts acting on keys again, so a key pressed in a menu does not fire on the first frame
of play.

### Tap and hold

A key that does one thing when tapped and another when held is a row of
`cameraunlock_config_local_hotkey_held(key, comment, flags, default_keys, hotkey_bit, held_bit)`.
In the file and in every rule it is a key list under `[Hotkeys]`, like a row of
`cameraunlock_config_local_hotkey`, but with two bits instead of one:

- `hotkey_bit` fires when a key of the list is released less than `CAMERAUNLOCK_HOLD_MS` (400 ms)
  after it went down. A tap fires on release, not on press.
- `held_bit` fires once, when the key has been down that long and is still down. Releasing it
  afterwards fires nothing.
- Each is a single bit at `CAMERAUNLOCK_HOTKEY_LOCAL` or above, the two differ, and neither is used
  by another row, tapped or held.
- A chord is judged when its key goes down: `Ctrl+Shift+J` with Ctrl released before J is still
  that chord's tap or hold, and a bare key pressed while Ctrl and Shift are both held is neither.
- As with every hotkey, nothing fires while the game is not in the foreground, and a press that
  began there fires neither bit, however it ends.
- `cameraunlock_hotkeys_drop` also cancels every such press that is down when it is called: that
  press fires neither bit, on release or on hold, and the next press is treated normally. So a key
  that went down in a menu, where the host drops, does not fire in play.
- The poller checks the keys every 16 ms. If more than 100 ms pass between two checks, a key down
  at both may have been released and pressed again unseen, so it is timed as a press that began at
  the second check.

### Multiple taps

A key that does one thing on one tap, another on two taps and so on, and another when held, is a
row of `cameraunlock_config_local_hotkey_taps(key, comment, flags, default_keys, tap_bits, taps,
held_bit)`. `tap_bits` holds `taps` bits: the first for one tap, the second for two, and so on.
`taps` is 2 to `CAMERAUNLOCK_MOST_TAPS` (8). A run of presses, each going down within
`CAMERAUNLOCK_TAP_GAP_MS` (300 ms) of the previous one being released, counts as that many taps:

- A run shorter than `taps` fires its bit once `CAMERAUNLOCK_TAP_GAP_MS` have passed since its
  last press was released with no further press. It fires that much late, which is the cost of
  telling it apart from a longer run.
- The press that makes the run `taps` long fires the last bit as it goes down. That press fires
  nothing else, however long it is held and whenever it is released. The press after it starts a
  new run.
- The first press of a run is a tap only if it is released before `CAMERAUNLOCK_HOLD_MS`. A later
  press counts as soon as it goes down, however long it is held, and the gap to the next press is
  timed from its release.
- `held_bit` fires once, when a first press has been down for `CAMERAUNLOCK_HOLD_MS` and is still
  down. Releasing it fires nothing, and a press right after it starts a new run: a hold and a tap
  do not make a run together.
- Each bit is a single bit at `CAMERAUNLOCK_HOTKEY_LOCAL` or above, they all differ, and none is
  used by another row of any kind.
- A chord is judged as each press goes down. A press that does not match the chord is ignored: it
  is not a tap, a hold or a next press, and a run waiting for its time keeps waiting and fires when
  the time is up, as if that press never happened.
- The foreground rule is the same. A press that began while the game was not in the foreground is
  ignored too, a first press released there is not a tap, a run whose later press is released
  there is dropped, and a run whose time runs out there is dropped rather than fired late.
- `cameraunlock_hotkeys_drop` clears a waiting run, as well as cancelling every press that is down.
- After more than 100 ms between two checks of the keys, a key still down is treated as a first press
  that began at the second check, and the run it was part of is dropped. A run whose last press was
  let go fires as the taps that were seen, at the second check if its time is already up.

### Fleet key lists with taps

A key list from the fleet's vocabulary that has no `CAMERAUNLOCK_HOTKEY_*` bit of its own (today
only `FirstPersonKey`) goes on the poller as a row of
`cameraunlock_config_concept_hotkey_taps(name, flags, comment, default_keys, tap_bits, taps,
held_bit)`. Taps and holds work as for a row of `cameraunlock_config_local_hotkey_taps`, and its
bits follow the same rules. In the file it is a concept row: `comment` and `default_keys` are
`cameraunlock_config_concept`'s `comment` and `default_text`, so a global concept takes
`default_keys` only with `CAMERAUNLOCK_ROW_PER_GAME`, and the get and save calls take it by name.
The fleet's four have their own bits and are refused here. A row like this described with
`cameraunlock_config_concept` instead is in the file but on no poller.

### Keys taken by someone else

`cameraunlock_hotkeys_leave_out(keys)` is for keys another mod or the game has taken while the
game runs. From the next check, no row listens for an entry whose key is in `keys`, with any
modifiers, and every other entry of the row works as before. With `Delete` left out,
`FirstPersonKey=Delete, ScrollLock, Ctrl+Shift+B` responds to Scroll Lock and the chord.

- `keys` names keys alone, without modifiers.
- Each call replaces the previous one, and an empty list listens for every entry again.
- A call before `cameraunlock_hotkeys_start` applies from the start.
- The file is not changed.
- A key that is down when the list changes does nothing for that press.

A background test taps such a key any number of times, or holds it, through isolated input's
`tap <key> <ms>` and `wait <ms>` ([isolated-input.md](isolated-input.md), The command file).

## The log

`cameraunlock_log_open(path)` opens core's file log. It keeps the previous run's file as
`<name>.prev.log` and flushes each line. A file that cannot be created is an error. After that,
core's lines and the host's (`cameraunlock_log_write`) go to that one file. An entry can be any
length and can contain line breaks, as a stack trace does. A host that keeps its own log does not
open this one, and instead drains core's lines with `cameraunlock_log_take` whenever a frame's
flags include `CAMERAUNLOCK_STATE_LOG`.

## The game's window

`cameraunlock_window_center(window)` is `os::CenterWindowInWorkArea` for a host. It centres a
windowed, bordered game window in the work area of the monitor it is on. It keeps no latch and
never activates the window, so a host calls it after every time the game places the window. It
returns 1 when the window is at the centred position on return, and 0 when it was left alone. The
reason for a move or a refusal goes to the log.

## Testing without a socket

`CameraUnlockCoreTesting.dll` (CMake target `cameraunlock_c_testing`, never shipped) is the same
library with extra functions, declared in `cameraunlock/c/testing/cameraunlock_testing.h`:

| Function | Does |
|---|---|
| `cameraunlock_testing_deliver` | Hands a session that is not started one datagram, as if it had just arrived. |
| `cameraunlock_testing_deliver_view` | The same, for one view. |
| `cameraunlock_testing_reset` | Gives a fresh session, in every view. |
| `cameraunlock_testing_defaults_path` | Returns where the owner looks for Defaults.ini. |
| `cameraunlock_testing_win32` | Makes one of the Windows calls core makes. |
| `cameraunlock_testing_trap` | Traps. WebAssembly build only. |

They are for core's vectors harness and a binding's own harness. A mod has no use for them: a
tracker's poses reach it as datagrams.

## Layouts

Every member is four bytes except `now_ms` and the three doubles of `CameraUnlockOption`, and no
struct has padding. `cpp/tests/c_header.c`, compiled as C, checks these against the header.

| Struct | Bytes | Offsets |
|---|---|---|
| `CameraUnlockSettings` | 60 | `struct_size` 0, `tracking_mode` 4, `aim_mode` 8, `data_freshness_ms` 12, `collision_enabled` 16, `local_smoothing` 20, `remote_smoothing` 24, `limit_x` 28, `limit_y` 32, `limit_y_down` 36, `limit_z` 40, `limit_z_back` 44, `collision_margin` 48, `collision_release_smoothing` 52, `light_multiplier` 56 |
| `CameraUnlockFrameInput` | 80 | `struct_size` 0, `flags` 4, `now_ms` 8 (eight bytes), `delta_seconds` 16, `tan_half_fov` 20, `tan_half_fov_base` 24, `forward_stop` 28, `aim_forward` 32, `tracker_to_world` 44 |
| `CameraUnlockFrame` | 96 | `struct_size` 0, `flags` 4, `tracking_mode` 8, `aim_mode` 12, `yaw` 16, `pitch` 20, `roll` 24, `light_yaw` 28, `light_pitch` 32, `light_roll` 36, `head_yaw` 40, `head_pitch` 44, `head_roll` 48, `head_x` 52, `head_y` 56, `head_z` 60, `pose_share` 64, `tracker_share` 68, `zoom_factor` 72, `delta_seconds` 76, `query_direction` 80, `query_reach` 92 |
| `CameraUnlockObstruction` | 16 | `struct_size` 0, `queried` 4, `blocked` 8, `distance` 12 |
| `CameraUnlockLean` | 40 | `struct_size` 0, `flags` 4, `camera` 8, `rig` 20, `asked` 32, `given` 36 |
| `CameraUnlockConfig` | 76 | `struct_size` 0, `udp_port` 4, `enable_on_startup` 8, `world_space_yaw` 12, `settings` 16 |
| `CameraUnlockOption` | 40 | `struct_size` 0, `kind` 4, `source` 8, `choices` 12, `min` 16 (eight bytes), `max` 24 (eight bytes), `step` 32 (eight bytes) |

A binding declares each struct once, as a named layout in its own language, and reads members by
name. Use the table to check that declaration, not as numbers to copy.

## The Java binding

`java/src/com/cameraunlock/core/CameraUnlock.java` is this interface for a Java host, through
`java.lang.foreign`: one method per function and one class with public fields per struct. A mod
compiles it into its own jar from the submodule's source. [java-agent-mod.md](java-agent-mod.md)
covers a mod that uses it.

- It needs Java 25 or later. `pixi run build-java` compiles it for 25.
- `CameraUnlock.load()` loads `CameraUnlockCore.dll` only from the folder its jar or class folder
  is in.
- At load it compares `cameraunlock_abi()` with the version it was written for, then each
  `cameraunlock_struct_size` with its own declaration. A mismatch throws. The message names the
  DLL (or, for the module, the jar or class folder its classes are in), both versions and which
  side is older. The DLL and the Java code beside it come from one build of the mod, so a mismatch
  there means one was replaced without the other. The module's classes and the binding come from
  two builds of core.
- Each struct is declared once, as a layout with the header's member names, and every member is
  read and written by name. `pixi run test-java` checks those layouts against the table above.
- A call that returns `CAMERAUNLOCK_ERROR` throws an `IllegalStateException` whose message is
  `cameraunlock_last_error`.
- With the DLL, `frame`, `lean`, `viewFrame`, `viewLean`, `hotkeysTake` and `hotkeysDrop` allocate
  nothing. On the module ([core-jar.md](core-jar.md)) every call allocates copies of its arguments.
- It needs no upcall, since the interface has no callbacks.
- Start the JVM with `--enable-native-access=ALL-UNNAMED`. Without it, Java 25 prints a warning at
  the first call saying a later release will refuse such calls.

`pixi run vectors-java` runs the pipeline vectors through it
(`java/harness/com/cameraunlock/core/ConformanceHarness.java`), the same five the C harness runs.

For a host that cannot ship a native file, the same binding runs on the C interface compiled to
WebAssembly and carried in the jar as JVM classes: `CameraUnlock.loadBundled()`, see
[core-jar.md](core-jar.md).

## What a new host writes

1. Load `CameraUnlockCore.dll` by full path and check `cameraunlock_abi()`.
2. Describe the config, load it, pass `settings` to `cameraunlock_session_configure`, start the
   session on `udp_port`, and start the hotkeys.
3. Each frame: one `cameraunlock_session_frame`, the conversion of the pose to the engine's axes,
   and, where the mod leans, its world query and `cameraunlock_session_lean`. With more than one
   first person view, the same for each view through `cameraunlock_view_frame` and `_lean`.
4. On a separate thread: `cameraunlock_config_reload` about once a second, and the saves.
5. A build step that runs the same description and `cameraunlock_config_render`.

## What it does not do

- The frame is its only entry to the pipeline. So of the pipeline conformance vectors
  (`pixi run vectors-c`, harness in `scripts/pipeline-vectors/harness/c/`) it runs only the ones
  that go from datagram in to pose out. The harness skips the rest by name, with a reason: those
  that drive one interpolator or processor on its own, those that check whether a datagram carried
  a trailer, and two whose stream drops to zero and then repeats, which the receiver's
  lost-tracker gate catches.
- No legacy import: a described config has no legacy file. A mod that published builds before the
  canonical format keeps its C++ table and import.
- No list or color local rows, no `Engine()` rows, and no concept rows that
  `cameraunlock_config_reload` reads again.
- `os::CenterGameWindowOnce`, the one-shot that also raises the window, is not exported.
- No camera cut signal for the lean clamp. An inactive frame resets it.
