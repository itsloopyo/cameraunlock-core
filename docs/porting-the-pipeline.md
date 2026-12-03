# Porting the tracking pipeline to another language

This is for mods that cannot link `cameraunlock-core` and write its pipeline
again instead: CET Lua, UE4SS Lua, Rust ASI, Python add-ins. A port does not get
core's fixes, so it has to implement and test every invariant below itself.

The reason for this document: an audit of four independent ports found that all
four got the HCAM trailer right, and **three of four** got the interpolator's
angle handling wrong, in the same way. HCAM had `hcam-inband-protocol.md` with a
conformance vector; the pipeline had nothing. So each section below ends with a
check that fails on the wrong implementation, with the numbers a real port
produced.

## Before porting: if you can link the core, link it

Port only where the host forbids native code. If the mod already loads a native DLL of its own, link `cameraunlock` and do not port - not the packet layer, not the interpolators, not the processors.
A mod with an ASI, a RED4ext plugin, a UE4SS C++ module or any other DLL of its
own has already paid the cost that a port exists to avoid.

The audit bears this out. Every port that wrote its own packet layer has a defect
in it. The one port whose packet layer has no defect is the one that did not
write it: `cyberpunk-2077-headtracking` is Lua on top of a native DLL, and that
DLL links the core (`native/CMakeLists.txt` links `cameraunlock`, and
`native/src/UdpReceiver.cpp` instantiates `cameraunlock::UdpReceiver`). So its
finiteness gate, cm-to-metres conversion and trailer parse are the ones this
library ships and fixes. Its remaining defects are all in the Lua half, the part
it really had to port.

The same applies inside a port. Put the line between native and script code as
low as you can. Everything below it is shared and maintained; everything above
it is yours to test for as long as the mod lives.

Conformance's `pipeline-port` check holds a repo to both halves of this
(`pixi run conformance -Check pipeline-port`):

- It reads the tracked `.java`, `.kt`, `.lua`, `.py` and `.rs` sources outside
  `cameraunlock-core/`, vendored folders, test folders and a Rust file's
  `#[cfg(test)]` modules.
- It finds a port by two of the stages below: the packet layer (a file that names
  OpenTrack, opens a UDP socket and reads from it) and the interpolator (a file
  that names a sample interval and extrapolates).
- A repo with either stage fails, quoting the paragraph above, when a
  `CMakeLists.txt` of its own links `cameraunlock` or a `build.rs` of its own
  compiles sources from `cameraunlock-core/cpp/`.
- Otherwise it fails unless `pixi run test` runs a task that calls
  `run-vectors.mjs`.
- A port of only the processors or the lean clamp matches neither stage, so the
  check does not see it.

## Conformance vectors

`data/pipeline-conformance.json` holds the checks below in a form you can run:
input sequence, expected output and tolerance, plus the constants block. That
keeps one source instead of the same number copied into six repos. Run it
rather than working the numbers out again:

    node scripts/pipeline-vectors/run-vectors.mjs --harness "<your harness>"

The runner makes every assertion. A port supplies only a small executor that
reads a line-oriented command stream and prints one line of numbers per step. The
protocol is described in the comment at the top of `run-vectors.mjs`, and the C++
and C# harnesses in `scripts/pipeline-vectors/harness/` are two working examples.
`pixi run vectors` runs the vectors against both of core's own implementations,
so a change here fails in core before it reaches a mod. Every vector carries the
`section` number of the invariant below that it comes from, so a failure names
the section that explains it.

A port whose pipeline does not have a unit answers `skip <reason>` for it, and
the runner reports SKIP instead of a silent pass. A harness must also skip on a
configuration key it does not recognise. Ignoring the key would run a different
test from the one the vector describes and report a pass.

Every skip has to be declared. By default the runner accepts none, so a harness
that answers `skip` to everything fails the run instead of reporting `0/0
conformance vectors passed` and exiting 0. A run that executed nothing fails
for the same reason. List the vectors your implementation really does not cover
with `--expect-skips <id,id>`. The runner checks the list both ways: an
undeclared skip fails, and so does a declared vector that the harness turns out
to run, so the list cannot turn into a permanent excuse.

Where a local test and a vector disagree, the vector is right. Several ports'
own tests encode the defect instead of catching it: one asserts the
held-forever extrapolation value exactly, one builds its expected pivot input
with the same wrong sign as the implementation so it passes either way, and one
asserts only that the output is finite.

The runner does not read the same file's `preference_modes` block. That block
records how a runtime preference is stored in config: `tracking_mode` gives the
`RotationEnabled` / `PositionEnabled` pair for each mode, in cycle order, and a
pair it does not list, false/false included, is not a mode. Core's C# and C++
encode/decode are tested against it. A port that saves or reads the tracking mode
should pin its own mapping to that block, as it pins the constants.

## Ports found

Checked against each repo on 2026-10-07. "Runs the vectors" means its `pixi.toml` has a task
that calls `run-vectors.mjs`.

| Repo | Language | Notes |
|---|---|---|
| `cyberpunk-2077-headtracking` | Lua over a native DLL | Links the core for the packet layer; only the Lua half is a port. Runs the vectors |
| `the-pathless-headtracking` | Lua (UE4SS) | 3DOF only: no position processor and no interpolator. Runs the vectors |
| `beamng-drive-headtracking` | Lua | `mod/lua/ge/extensions/headTracking/pipeline.lua`. No task that runs the vectors |
| `minecraft-java-edition-headtracking` | Java | 15 hand-written classes under `core/src/main/java/com/cameraunlock/core/`; the submodule is present but the Gradle build compiles nothing from it. Runs the vectors with declared skips |
| `project-zomboid-headtracking` | Java on core's jar | Core's C interface carried in the mod's jar as JVM classes ([core-jar.md](core-jar.md)); the mod writes none of the pipeline |
| `fusion-360-headtracking` | Python | Runs the vectors |
| `euro-truck-simulator-2-headtracking` | Python | `bridge/opentrack_to_freetrack.py` reads OpenTrack datagrams and hands them to FreeTrack. No core submodule, no interpolator |
| `lopari` | Rust over C++ | Was a port: `src-tauri/src/opentrack.rs` read the packet and `src-tauri/src/bridge/interp.rs` interpolated. `src-tauri/build.rs` now compiles core's receiver, parser and session in behind `src-tauri/src/pose_feed.rs`, and no Rust there reads a datagram |

`bioshock-infinite-headtracking` used to be listed here as Rust. It is C++ now and links the core.

`bioshock-remastered-headtracking` used to be listed here as a Rust port that ran the vectors.
Its `build.rs` now compiles `cpp/src/c/cameraunlock_c.cpp` and what that needs into the mod's own
DLL, and its Rust calls `cameraunlock_session_frame` and `cameraunlock_session_lean` once a frame
and keeps the engine boundary. A Rust mod that is already a DLL can do the same instead of loading
`CameraUnlockCore.dll`.

## Do not port: load the DLL

A host that can load a DLL and call C functions needs none of what follows.
`CameraUnlockCore.dll` ([c-interface.md](c-interface.md)) is the receiver, the
interpolators, the processors, the lean clamp, the zoom compensation, the aim
modes, the config owner and the hotkey poller as built from this repo, behind one
call a frame. A Java agent (`java.lang.foreign`, Java 25 on), LuaJIT's `ffi`,
Python's `ctypes` and Rust can all call it. The host then writes only the axis
conversion at its engine's boundary and its world query for the lean, and neither
is covered by the checks below. A port is for a host that cannot load a native
library at all, such as stock Lua in a sandbox.

A JVM host that can load a DLL but cannot ship one, such as a Steam Workshop
item, does not port either: core's jar carries the same C++ as JVM classes
([core-jar.md](core-jar.md)).

## 1. Yaw and roll traverse the shortest arc

Reference: `cpp/include/cameraunlock/processing/pose_interpolator.h`,
`math::ShortestAngleDelta` and `math::NormalizeAngle`.

Angles arrive in `(-180, 180]`. A plain lerp between two samples on either side
of the seam goes the long way round. Wrap **yaw and roll only**. Pitch comes from
`asin`, is bounded to +/-90 and cannot wrap, so wrapping it is wrong.

Wrap in **both** places: at the output, and when a new sample captures `from`.
If only the output is fixed, an unwrapped value is stored as `from` and the next
segment goes the long way instead.

**Check.** Interpolate yaw 175 -> -175. Every value in between must satisfy
`|out| >= 175`, and total travel must be 10 degrees, not 350. Test both
directions: a sign error in the delta passes one and fails the other.

Measured on real ports before the fix: a quarter of the way across the seam gave
87.5 instead of 177.5 (Lua). A 2-degree turn with the origin near the seam drove
the camera to -90 degrees and **held it** there until the head crossed back,
because the difference of about 360 degrees was then clamped to the rotation
limit.

## 2. Extrapolation expires on a wall clock

Reference: `PoseInterpolator::SegmentPosition`.

Progress past 1.0 is a short prediction that keeps velocity continuous between
samples. If it is clamped to `1.0 + max_extrapolation_fraction` and then
**held**, the output parks at up to 1.5x the last reported pose for as long as no
samples arrive. That happens when a tracker app keeps streaming its last value
while the face is lost, or when the head is so still that consecutive samples are
bit-identical and the duplicate filter drops them. A 25-degree head turn is drawn
as 37.5 and stays there.

So the prediction expires: hold for `kExtrapolationHoldSeconds` (0.25), then ease
to 1.0 over `kExtrapolationDecaySeconds` (0.35) with smoothstep.

The hold matters as much as the decay. A packet or two dropped is still a live
feed and must behave as before. Pulling back on a dropped packet moves the camera
*backwards* while the head is still turning, which looks worse than the flat spot
it would replace.

**Time it on the wall clock, not on progress.** Progress is measured in units of
an estimated sample interval, and that estimate only updates when a new sample
arrives. So it is always stale in exactly the stall this rule handles.

**Check.** Feed samples, then stop. The output must settle on the last *reported*
pose (25, not 37.5) and stay there. A second check must confirm that a dropout
shorter than 0.25 s still reaches and holds the 1.5x cap, so the anti-judder
behaviour has not been lost.

## 3. The default sample interval is 1/30, not 1/60

Reference: `kDefaultSampleInterval`.

Until the first two samples give a real interval, the estimate is a guess.
Guessing 1/60 for a 30 Hz tracker makes the first second of a session jolt.
Native mods had that jolt and Unity mods did not, because only the native side
had the wrong default.

**Check.** Drive a 30 Hz feed from cold and assert the first second has no step
larger than an ordinary step between samples.

## 4. Position clamps before AND after smoothing

Reference: `cpp/include/cameraunlock/processing/position_processor.h`, `ClampToLimits`
(called both before and after smoothing).

If only the output is clamped, the smoothing state itself can wind up outside
the limits, and the output then sticks at a limit for hundreds of milliseconds
after the head has come back.

Ports also get two other things wrong here:

- **The vertical clamp is asymmetric**: `[-limit_y_down, +limit_y]`. A mod whose
  config has one vertical limit must copy it into both (see
  `PositionSettings::Symmetric`). Otherwise the downward limit stays at the core
  default, with no link to the value the user set.
- **Negative z is the forward lean.** Engines whose camera-local +z is forward
  negate at the boundary, not with an `invert_z` flag.

## 5. Gimbal lock - and it is not only in quaternion conversion

Reference: `Quat4::ToEulerYXZ`, `QuaternionUtils.ToEulerYXZ`.

There are two separate bugs, and a port can easily reproduce both:

- The lock branch must not reuse the general yaw formula. At exactly 90 degrees
  of pitch both of its `atan2` arguments are zero, so it returns `atan2(0, 0)` =
  0 and the rotation is lost. Use
  `atan2(2*(x*y - w*z), 1 - 2*(y*y + z*z))`.
- The threshold must be `0.9999995`, not `1.0`. A test of `sinPitch >= 1.0`
  almost never fires: float error leaves the value just under 1 even for a
  quaternion built at exactly 90 degrees (measured 0.99999982), so the general
  branch runs on the degenerate case.

**The singularity is not only in quaternion->Euler.** A port with no quaternion
type still has it wherever it decomposes an orientation. A matrix->Euler
`basis_to_rotator` has the same degenerate case. One Rust port decided it was
"not applicable, no quaternion conversion" and had a worst-case error of 1.5708
radians: a full right angle of rotation dropped without any error.

It also happens in practice. Engines with a quantised integer rotator (Unreal's
`FRotator`) quantise both the game's view pitch and the head pitch, so their sum
often lands on exactly 90 degrees.

**Check.** Decompose an orientation built at exactly 90 degrees of pitch and
assert the heading survives. Sweep a few hundred thousand random orientations and
assert the worst-case round-trip error stays at the representation's quantisation
floor and nowhere near a right angle.

## 6. Pivot compensation is built on negative z, and defaults to off

Reference: `PositionProcessor`, `TrackerPivotForward`.

Turning the head moves the tracked point even when the body has not moved.
Subtracting that movement stops a pure head turn from also panning the view. The
pivot vector must be `(0, 0, -TrackerPivotForward)`.

Rotation is linear, so `R(-v) - (-v) == -(R(v) - v)`. Building the vector on
`+z` computes the exact negative of the real movement, and subtracting that
**adds** the phantom translation instead of removing it, doubling it.

The default is **0**, which turns compensation off. The right arm length depends
on the tracker app, not on this library: the Headcam Android app already applies
its own eye-anchor offset and iOS applies none. A port that ships a non-zero
default is guessing for the user.

## 7. Deadzone must be continuous at its edge

Reference: `math::deadzone_utils`, `DeadzoneSettings`.

Subtract the deadzone in the direction of the input instead of using it as a
gate. With a gate, an input just past the threshold jumps: with a deadzone of 5,
an input of 4.99 gives 0 and 5.01 gives 5.01, so a 0.02-degree movement moves the
camera 5 degrees. This happens on the DEFAULT settings, where `DeadzoneMax <=
DeadzoneMin`.

## 8. Reset the interpolator on recenter

Reference: `PoseInterpolator::Reset`, documented "call on recenter".

A recenter captures a neutral pose. If the interpolator is not reset first, it
captures whatever the interpolator is *showing*: a blend between two samples, or,
on a frame with no new packet, the whole pose from before the press.

The leftover offset is permanent and, because yaw and roll are inverted
downstream, it is **mirrored**. That is the same visible symptom as the
double-subtract bug that `hcam-inband-protocol.md` describes, reached without any
double subtraction.

It does not show at 60 fps on a 60 Hz tracker, where `dt >= sampleInterval` and
the blend finishes within the frame. One Lua port measured this, with 8 degrees
of drift before the press:

| render fps | parked residual, mirrored |
|---|---|
| 60 | 0.000 |
| 75 | 8.000 |
| 144 | 4.847 |
| 240 | 8.000 |

Trigger the reset from the "capture armed" state rather than from the keypress,
so it covers every path that recenters: the hotkey and a remote HCAM press.
Wiring it to the hotkey misses the other one.

**Check.** Arm a recenter at several render rates above the tracker rate and
assert the captured neutral equals the raw pose the tracker reported, exactly.
Include a press while the head is *moving*, which is the local-hotkey form of the
same defect.

## 9. The HCAM trailer does not recenter

A port must **parse** a 54-byte datagram, because bytes 0-47 are the pose and it
has to reach the pipeline like any other packet. It must **not** recenter on it.

Headcam owns centring: it zeroes its own output when the player presses CENTER.
With the mod's centre at identity (invariant 10) that zeroed stream is already
correct, so the mod has nothing left to do. Acting on the trailer as well gives
the double centre this doctrine exists to prevent, by another route.

Older Headcam builds still send the trailer, so ignoring it is something a port
has to do on purpose. If you already expose an accessor like
`TryConsumeRecenterRequest`, keep it and have it report nothing. Deleting it
would break callers.

**Check.** Send a trailered packet and assert two things: the pose it carried
reaches the output, and no recenter happened. Then set a centre with the hotkey,
send a trailered packet, and assert the hotkey centre survives.

A datagram is also refused whole, like one holding a NaN, when an angle on any
axis is past 360 degrees or a position is past 10000 cm, compared after the
narrowing to float (constants `max_rotation_degrees` and `max_position_cm`).
Before this, any finite float passed, and two datagrams with pitch at opposite
ends of a float's range made the interpolator's step between them infinite: the
pose went to NaN and smoothing kept it there. A refused datagram changes nothing,
including the source the receiver follows and the locality flag.

**Check.** `wire-rejects-a-pose-no-tracker-sends`.

## 10. The mod-side center starts at identity

The pipeline takes the tracker's pose as absolute. The tracker owns the center,
and the mod keeps no center of its own until the player asks for one. Headcam
zeroes at tracking start and on every CENTER press, and opentrack centers on its
own Center bind, so the stream that reaches a port is already centered.

A port that captures the incoming pose as a center when the connection comes up
puts a SECOND center in series with the tracker's. The two drift apart, because
each side recenters at moments the other cannot see. At startup both are near
zero and everything looks fine. The problem shows later: the player presses
Center on a tracker that sends no HCAM trailer, the tracker's output drops to
zero, the port keeps subtracting the pose it captured at session start, and the
view sits at the negated drift until the player also presses the mod's hotkey.
Two presses for one recenter.

So the center is identity until the recenter hotkey or an HCAM trailer press sets
one. This is the mistake an older port is most likely to carry over: it was
`cameraunlock-core`'s own behaviour until the CHANGELOG entry "the session no
longer captures a center on connect", and every full local port copied it.

**Check.** Feed an uncentered stream (yaw 40) for a few hundred frames, then drop
the stream to zero with no trailer, and assert the output lands at zero and not
at -40. Do this for position as well as rotation: the position center is captured
separately, and a rotation-only test passes with the position half broken.

## 11. The engine boundary owns the z flip, never `InvertZ`

Reference: `PositionApplicator`, `ViewMatrixModifier`, `PositionSettings.InvertZ`.

Inside the pipeline, negative z is the forward lean everywhere, and the
asymmetric clamp depends on it: `[-LimitZ, +LimitZBack]` puts the larger 0.40m
allowance on the negative side. Most engines call +z forward, so exactly one flip
is needed, and it goes in the code that hands the offset to the engine.

`InvertZ` cannot do that job. It is applied in step 2 of the processor, *before*
the clamp, so a mod that flips there clamps an axis that is already flipped: the
forward lean gets the 0.10m backward allowance and the backward lean gets the
0.40m forward one. The direction looks right, which is why this gets past
testing; only the distance is wrong, and it has been found in shipped mods more
than once. `InvertZ` is only for a tracker whose z really runs the other way. The
same goes for `InvertY` against a y-down engine.

Watch out for a port with two apply paths. Ours has two: a view-space matrix
composition and a transform-space decomposition. Unity's view space looks down
-z while its transforms call +z forward, so one path needed the flip and the
other did not. They disagreed: one mode leaned forward and the other backward,
and the yaw-mode toggle switched between them mid-session.

**Check.** Feed the same forward-lean offset through every apply path with a
rotated game camera and assert they put the camera at the same world point.

## 12. A frame that froze catches up, it does not play out

Reference: `PoseInterpolator::Update`, `kMaxIntervalGrowth`.

When the game stalls, the next frame's `delta_time` is the whole stall. The
interpolator must not take it at face value in two places.

First, the new segment. It runs from the pose shown before the stall to the
newest sample. Advancing it by the stalled frame's `delta_time` drives progress
straight to the `1.0 + max_extrapolation_fraction` cap, and that cap is a
fraction of a segment that now spans the whole stall. So a frame whose
`delta_time` is more than `sample_interval * (1 + max_extrapolation_fraction)`,
using the estimate as it was before that frame's sample updated it, marks a long
frame. The next new sample, on that frame or a later one (the first sample after
a freeze can arrive a frame late), is drawn as it is, and the segment starts from
it (`from = to`), so the view holds on it until the next sample. Off a 30 Hz
tracker turning 60 degrees a second, a 500 ms freeze drew 103 degrees for a head
at 88 and swung back over 150 ms. An ordinary hitch falls under the same rule
when it is long enough: off a 60 Hz tracker, any frame over about 25 ms counts.

Second, the interval estimate. The stall is the game's gap, not the tracker's.
When the whole gap went into the interval estimate, it set the estimate to
173 ms. Every later segment is spread over the estimate, so the view lagged the
head by an extra 10 to 20 ms for 300 ms while the estimate came back down. A gap
now counts into the estimate as at most `kMaxIntervalGrowth` (2) times the
estimate. The estimate still follows a tracker that really slows down, by up to
1.3x per sample: from 30 Hz to 4 Hz in about 7 samples, where taking the whole
gap took 4. The first measured gap is still taken whole.

**Check.** A 30 Hz tracker turning 2 degrees a sample at 60 fps, then one 500 ms
frame with the newest sample at 88: that frame draws 88, the next two draw no
more than the newest sample, and 14 frames (233 ms) later the view is back to its
usual lag. Repeat with the freeze's sample arriving on the frame after the long
one: that frame draws it.
