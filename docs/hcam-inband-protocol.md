# HCAM in-band tracker signalling, version 1

Status: draft, not implemented. Revised after adversarial review.

This is how a Headcam tracker app tells a cameraunlock receiver "this stream is
mine, and here is my recenter state" without changing the size of an OpenTrack
datagram.

It replaces the 54-byte HCAM trailer. The trailer stays supported until the mod
fleet has re-synced (see Migration).


> **Superseded in part.** This was written when the mod captured a centre on
> tracker connection. That capture is now opt-in and off by default
> (`AutoRecenterOnConnect`), so the races discussed below do not happen in a
> default build, and every source line number cited is from before that change.
> The reasoning is kept because it still applies to a mod that opts back in, and
> because clearing on identification is still cheaper than listing every site
> that centres.

## Problem

The trailer only works when the receiver is already running at the moment the
player presses CENTER. Steady-state packets have to stay 48 bytes, so a mod that
starts later never sees a trailer. It falls back to centring on whatever pose is
in flight at the time: the player mid-launch, halfway out of their chair, or
looking at their phone.

That is the whole reason for this design. Two claims that used to be made here
do not hold up, so they are no longer reasons:

- The repo has long said that plain opentrack discards oversized datagrams with
  WSAEMSGSIZE, costing about 500 ms per CENTER press. Qt's Windows socket engine
  swallows WSAEMSGSIZE and returns a truncated read, so opentrack most likely
  reads the first 48 bytes and carries on. **Test this against a real opentrack
  before anything in this repo relies on it either way**, including the comments
  in `PacketEncoder.kt:12` and `OpenTrackPacket.cs:120-123` that assert it today.
  Staying at 48 bytes is good practice anyway, but it is not why this design
  exists.
- "The mod cannot tell a Headcam stream from opentrack" is true and is a real
  benefit, but identification is a heuristic and proves nothing about the sender
  (see Identification).

## Design constraint

Every datagram is exactly 48 bytes and is a valid OpenTrack pose. No bursts and
no size changes.

The marker is inert, but it can be seen. It shows plainly in a hex dump (`H`,
`C`, `M` at offsets 0, 8 and 16 of every packet), and a consumer that tests a
pose axis for exact zero can observe the zero-substitution rule below. What the
marker does not do is change any value by an amount a consumer could act on.

## Wire layout

The packet is unchanged: six little-endian IEEE 754 doubles, in the order
`x, y, z, yaw, pitch, roll`, 48 bytes.

The marker is six bytes, one in the low eight mantissa bits of each double. The
wire encoding is little-endian, so the low eight mantissa bits of double `i` are
wire byte `8 * i`. Stated as wire bytes this does not depend on the host's byte
order. A big-endian host has to byte-swap, as it already does for the pose.

| Wire offset | Carried in | Marker field |
| --- | --- | --- |
| 0  | x     | magic 0 = `0x48` (`H`) |
| 8  | y     | magic 1 = `0x43` (`C`) |
| 16 | z     | magic 2 = `0x4D` (`M`) |
| 24 | yaw   | version (high nibble) and flags (low nibble) |
| 32 | pitch | recenter counter (u8, wraps) |
| 40 | roll  | checksum |

The three magic bytes spell `HCM`, on purpose, and **not** `HCAM`. The trailer's
4-byte magic is `HCAM` (`OpenTrackPacket.cs:42-45`), and someone porting from the
prose rather than the table must never mix the two up. Call this one the in-band
magic and never write it as `HCAM`.

Byte 3 is `(version << 4) | flags`. The version is 1. Flags:

| Bit | Meaning |
| --- | --- |
| 0 | NEUTRAL_PENDING: the app is mid-recenter and its neutral is about to change |
| 1-3 | reserved, sender writes 0, receiver ignores |

`checksum = (0xA5 + magic0 + magic1 + magic2 + versionflags + counter) & 0xFF`

The checksum is additive on purpose. Against uniformly random low mantissa bits,
any surjective 8-bit function collides at 1/256, so a CRC of the same width would
gain nothing here, and an additive sum is trivial to port. In general it is
weaker than a CRC: it cannot see errors that cancel out across fields. That is
acceptable because the magic is checked separately and there is no adversary to
defeat (see Identification).

Offset 32 is the recenter counter in every version of this protocol. A later
version may reuse the flag nibble but must not move the counter, because a
version-1 receiver reads offset 32 without condition once the magic and checksum
pass.

### Precision cost

Overwriting the low eight mantissa bits moves a value by up to 255 ULP **in
either direction**. The marker replaces the byte rather than ORing into it, so a
field whose low byte was already high can go down. The sign bit is in the high
byte and is never touched, so the sign never changes, but the magnitude can move
either way.

The relative bound is `255 x 2^-52` = `5.66e-14`, reached only when the
significand is 1.0. For example:

- yaw at 180 degrees is in the binade [128, 256), so it moves by at most
  `255 x 2^-45` = `7.25e-12` degrees.
- a position of 50 cm is in the binade [32, 64), so it moves by at most
  `255 x 2^-47` = `1.81e-12` cm.

Both are far below any tracker's noise floor and below float32 resolution. That
second point matters because every consumer in this repo narrows to `float` on
parse (`OpenTrackPacket.cs:83`, `:114`), and the narrowing is what keeps the
marker from upsetting the C++ session's exact-equality duplicate-sample filter
(`head_tracking_session.h:187-188`).

This bound covers fields that are marked in place. Substituted fields (below)
are outside it.

### Non-normal fields

Marking a double whose exponent field is zero gives a subnormal. Marking one
whose exponent is all ones is worse: `+Inf` (`7FF0...00`) with magic `0x48`
written in becomes `7FF0000000000048`, a **signalling** NaN. The reverse also
happens: a NaN whose payload is only in the low byte becomes exactly `+Inf` when
a zero counter byte is written. Both have been verified.

Rules, in order:

1. If any of the six fields is NaN or infinite, **send the packet unmarked**. Do
   not substitute. A tracker that emits Inf has a bug, and the receiver has to see
   it; the receiver already rejects NaN and Inf (`OpenTrackPacket.cs:76-81`).
   Losing the marker on those packets costs nothing, and the stream
   re-identifies as soon as sane values come back.
2. Otherwise, for each field that is zero or subnormal, replace it with
   `copysign(1e-9, value)` before writing the marker byte. Use `copysign` and not
   `value < 0`. With `value < 0`, `-0.0` maps to `+1e-9`, and the Kotlin and
   Swift encoders then disagree bit for bit on a case that happens in every
   session with position disabled.
3. Write the six marker bytes.

`1e-9` is used instead of leaving a subnormal on the wire because a subnormal
operand can hit a microcode assist in a consumer's per-frame maths. It can still
go subnormal downstream: a pure decay chain `x *= 0.15` reaches subnormal in
about 3 seconds at 120 Hz. Starting from a realistic pose value of 0.5 instead
only buys about 11 more frames, so the substitution makes no real difference to
anyone's subnormal exposure, and real smoothing filters converge on their input
rather than decaying to zero.

Exact zero is common: a user who disables position or locks roll sends those
fields as hard zeros for the whole session. That is why the rule substitutes
instead of skipping the marker. The cost is that those users send `1e-9` instead
of `0.0`, which a consumer testing `== 0.0` can see. No consumer in this repo or
in opentrack does that, but that only covers the consumers we know of.

## Sender rules

1. Encode the pose as now.
2. Apply the non-normal rules above.
3. Write the six marker bytes at wire offsets 0, 8, 16, 24, 32 and 40.
4. Mark every packet. There is no burst and no unmarked steady state.
5. Set NEUTRAL_PENDING from the moment a recenter is requested until the
   capture completes.
6. **Increment the counter on every change to the wire zero, without exception.**

The receiver depends on rule 6, and the current app breaks it in two places.
`calibrate(recenterReason = null)`, the blind first-frame grab
(`HeadTrackingViewModel.kt:1083`), redefines the wire zero without firing
`onRecenter`, so `signalRecenter` never runs. `handleSessionReset()`
(`CalibrationCoordinator.kt:520-540`) zeroes the calibration offset without
saying so. Either path moves the centre with no announcement, and the receiver
reads that as the player's head moving. Both must bump the counter.

Rule 5 is there because an app-side recenter takes time. It is pending for at
least `DETECTION_GRACE_S` + `STILL_HOLD_S`, and for up to `PENDING_MAX_WAIT_S` =
10 s (`CalibrationCoordinator.kt:86-92`). Throughout that window the app sends
poses against the *previous* neutral. A mod that identified the stream in that
window and dropped its own centring would sit on a stale neutral for up to 10
seconds and then snap. NEUTRAL_PENDING lets the receiver hold instead.

## Receiver rules

### Identification

A packet is marked if the three magic bytes match, the version nibble is >= 1
and the checksum is correct. A source is identified after 30 consecutive marked
packets during which the upper seven bytes of at least one field differ from
their value at the start of the window. In other words, the marker has to stay
valid while the pose values change.

The motion requirement matters. Against a uniformly random source, the chance
that one packet passes is `2^-32`, about once per 1.1 years of continuous 120 Hz
streaming. But consecutive packets from a real tracker are not independent. The
sources that can collide are the ones whose low mantissa bytes are *frozen*, and
for those, `P(next packet also matches) = 1`. Requiring N consecutive matches
does nothing against exactly the sources that can fail. Requiring the marker to
stay valid while the values move does, because a low byte that comes from the
value cannot stay fixed while the value changes.

Trackers that compute in float32 and widen to double cannot collide at all.
Widening zeroes the low 29 mantissa bits, so byte 0 is always `0x00` and the
magic check rejects the packet at once. That covers a large share of third-party
trackers.

The marker is a hint for identification and authenticates nothing. It holds no
secret, and this document is public. Anything on the network that wants to be
identified as a Headcam stream will be. See Threat model.

**Identification can be revoked.** It is dropped after 30 consecutive packets
from the current source that fail the marker check, and cleared at once when the
source endpoint changes. It does not last for the lifetime of the source: a
misidentification that stuck could not be undone without restarting the game.

**Identification survives silence.** A source that goes quiet for minutes and
comes back keeps its identification and its counter baseline. Identifying again
from scratch would re-arm the mod's connection auto-recenter. That would then
fire during the app's hold-still prompt and capture exactly the wrong centre,
which is the failure this design exists to prevent. After 10 s of loss the app
runs its own guided recenter and bumps the counter
(`CalibrationCoordinator.kt:353-355`), so the receiver is told anything it needs
to know.

**Source state is a single slot**: the endpoint currently being read, plus its
identification state and counter baseline. There is no per-source map, because
an unbounded map keyed on an endpoint chosen by a remote sender could exhaust
memory inside a game process. Two senders on one port at once are already broken
today (neither receiver separates packets by source; `OpenTrackReceiver.cs:446`
uses the endpoint only for an `IsLoopback` test) and stay out of scope. So that
an interleaving sender cannot keep identification from ever completing, a
foreign packet does not clear the slot at once; the 30-packet revocation window
covers it.

### Centre semantics

For an identified stream the receiver's centre is identity, for rotation and for
position. It is set on identification and again on every counter change.

The app has already subtracted its own neutral, so in wire terms the centre is
zero. There is no pose to send and nothing to subtract. Centring on the latest
pose, which the trailer path does today (`HeadTrackingSession.cs:137`), is only
right when the packet arrives at the same instant the app zeroed. That is the
assumption that breaks when the mod starts late. Identity is right in both cases,
and it removes the double-subtract class of bug (fixed once in `613a0d0`) by
removing the subtraction.

**Zero both centre levels, not only the processor.** The C# stack has two: the
receiver-level offset (`OpenTrackReceiver._offsetYaw` and the rest, set by the
public `Recenter()`, subtracted inside `GetLatestPose()`, cleared only by
`ResetOffset()`) and the processor-level centre (`TrackingProcessor.RecenterTo`,
`PositionProcessor.SetCenter`). A mod that has ever called `receiver.Recenter()`
carries a receiver-level bias that an identity centre at the processor level
cannot see or clear. The C++ stack is worse. It centres at the receiver level *on
purpose*, because its `TrackingProcessor` centre manager overwrites rather than
composes (`head_tracking_session.h:65-72`), and `UdpReceiver` has no
`ResetOffset()` at all while its sibling `PollingUdpReceiver` does. See
Implementation notes.

**Identification clears existing offsets; suppressing future ones is not
enough.** This mattered because several auto-recenter sites fired before
identification could complete:

- `StaticHeadTrackingCore.cs:149-154` centres on the first frame `IsReceiving` is
  true, and `IsReceiving` goes true after one packet (`OpenTrackReceiver.cs:447`),
  before a 30-packet identification window can close.
- `ViewMatrixTrackingController` centres on session start (`:310-323`), again
  after transition-in (`:343-363`), and again on every `OnTrackingEnabled`
  (`:257-264`).
- `HeadTrackingSession.Update` runs `HandleConnectionRecenter()` at line 122
  before it consumes the request at line 124, and `StabilizationFrames` is
  publicly settable (`:86`).

Suppression alone loses every one of those races. Clearing on identification
wins all of them, because whatever they set is thrown away when identification
lands.

The mod's automatic connection recenter is also suppressed while a source is
identified, so it cannot fire again later.

### The mod's own recenter hotkey

A recenter from the mod must **compose** with the app's neutral and **survive**
counter changes. It must not share a slot with the stream centre.

This is required. The app's neutral is defined against the phone and cannot know
where the monitor is, so a player whose phone is mounted 15 degrees off-axis
needs a lasting correction on the mod side. If a counter change wiped it, the
correction would be lost on every sagging stand (`DEVICE_MOVED` fires on a 5
degree tilt held 1.5 s), every 10-second face loss and every display rotation,
none of which the player started.

### Counter handling

Read the counter only from a packet that passes the full magic, version and
checksum check. Never read offset 32 from an unvalidated packet: on an
unidentified stream that byte is a live mantissa byte that changes on nearly
every packet, and reading it would fire a recenter every frame.

A press is a counter delta of 1 to 127, treating the byte as wrapping. Do **not**
test `!=`. UDP reorders and duplicates packets, and a sequence like
`N-1, N, N-1, N` around a press gives three change events under `!=`. Each one
resets both interpolators and the processor smoothing and fires
`OnRemoteRecenter`, which mods act on. With the trailer this was limited to a
500 ms burst. With the counter on every packet it is continuous, so the delta
rule is essential.

On a press: reset the pose and position interpolators and the processor
smoothing so the view snaps instead of blending from the drift before the press,
set both centre levels to identity, then notify (`OnRemoteRecenter`).

While NEUTRAL_PENDING is set, do not fire the connection auto-recenter where a
mod has opted back into it (a recenter is coming), and hold the current centre.
Take identity when the flag clears with its counter change.

For centring, the counter is only advisory: the centre is identity whether or
not a given press was seen, so a missed press costs an interpolator reset and
never a wrong centre. For the mod's own hotkey offset it is not advisory, which
is why that offset must survive counter changes instead of being cleared by them.

## Threat model

The design cannot guarantee anything here, and this section says so.

The marker is unauthenticated and this spec is public. Anyone who can send UDP
to the tracking port can send a conforming stream. That lets them force the
centre to identity, suppress the mod's auto-recenter and, because neither
receiver filters poses by source endpoint today, drive the player's view. The
last part is already true before any of this ships: one forged 48-byte packet is
enough, because the receiver accepts whatever arrives.

So this protocol does not widen the existing exposure in any way that matters.
The real fix is the one that was always needed: accept poses from a single
source endpoint only. That is out of scope here and should be tracked
separately.

Revocable identification (above) lets an *accidental* misidentification recover
on its own. It does not defend against a deliberate one.

## Removed from this version: the presence reply

An earlier draft had an 8-byte "receiver alive" reply so the app could show a
real connection indicator. It was cut for three reasons that came up in review:

- Nothing needs it. With the counter in band, the mod needs nothing from the app
  and the app needs nothing from the mod. The reply only bought a badge.
- It turns a silent port into one that answers and gives away its version. For
  anyone who forwards the tracking port to use a phone over the internet, that
  lets anyone on the internet find "this host runs a cameraunlock mod, this
  version, and the game is running right now". No argument about amplification
  addresses that.
- It brings back a problem this repo has already fixed once. The C++ socket
  disables `SIO_UDP_CONNRESET`, with a comment explaining that Windows reports
  ICMP port-unreachable as a recv error and kills throughput
  (`udp_socket.cpp:61-71`). The C# receiver has no such ioctl
  (`OpenTrackReceiver.cs:135`) and handles only `TimedOut` and `Interrupted` in
  its receive loop (`:451-470`). As soon as it sends to a phone that has closed
  its socket, `ConnectionReset` starts arriving and is swallowed without even
  updating the disconnect counter.

Two of its rules also could not be implemented as written. "Never reply to a
broadcast source" needs the datagram's *destination* address, which requires
`IP_PKTINFO` and `ReceiveMessageFrom`. And on a host with several network
interfaces, the routing table chooses the reply's source address, not the
interface the request came in on, so a VPN or a Hyper-V adapter breaks it with no
error.

If a connection indicator is wanted later, specify it on its own, with those
three problems solved first.

## Implementation notes

New public API needed:

- C++ `UdpReceiver::ResetOffset()`, to match `PollingUdpReceiver::ResetOffset()`
  (`polling_udp_receiver.cpp:184`). Without it the threaded C++ receiver cannot
  be set to identity at all.
- A way to set the centre to identity that also snaps. In C#,
  `TrackingProcessor.RecenterTo(TrackingPose.Zero)` sets the centre but leaves
  `_hasSmoothedValue` true, so the next `Process()` lerps
  (`TrackingProcessor.cs:98-103`). `ResetSmoothing()` is needed too, and the
  order matters. Position identity is
  `PositionProcessor.SetCenter(default(PositionData))`.
- The marker parse helpers must have a `byte[]` overload. The
  `ReadOnlySpan<byte>` paths in `OpenTrackPacket.cs:154` are gated behind
  `NETSTANDARD2_1_OR_GREATER || NET5_0_OR_GREATER`, so net35/net40/net472/
  netstandard2.0 get nothing from them. `double.IsSubnormal` is .NET Core 3.0+,
  so on the old targets the sender-side check needs
  `BitConverter.DoubleToInt64Bits` and masks the exponent by hand.

Consumers to change (the first draft listed none of them):

- C#: `OpenTrackPacket.cs`, `OpenTrackReceiver.cs`, `HeadTrackingSession.cs`,
  `RemoteRecenter.cs`, `StaticHeadTrackingCore.cs:149-162` and `:247-252`,
  `ViewMatrixTrackingController.cs:180-184`, `:257-264`, `:310-323`, `:325-329`,
  `:343-363`.
- C++: `opentrack_packet.h`, `head_tracking_session.h`, and the `.cpp` files
  that hold the counter state: `udp_receiver.cpp:292`, `:316-321`,
  `udp_receiver.h:141-143`, `polling_udp_receiver.cpp:62`, `:217-222`,
  `polling_udp_receiver.h:76`, `:126-127`.
- Rust: `bioshock-infinite-headtracking/src/opentrack.rs` and
  `bioshock-remastered-headtracking/src/opentrack.rs`. These re-arm on a
  wall-clock gap instead of a timeout counter, so the edit differs from the C#
  one.
- Lua: none. The Cyberpunk mod's `modules/udp.lua` reads a flag off a text frame
  that the vendored C++ core produces over TCP, and never sees a packet byte. The
  additive checksum therefore needs no justification on Lua grounds, and that
  argument has been dropped.

Tests that will fail on day one and must be updated in the same change:

- `RecenterTrailerTests.cs:137-157` sends a pose that is not zeroed,
  `(45, 30, 15)`, with a counter change and asserts the output is 0. That holds
  only under `RecenterTo(latest)`. Under identity the output is 45/30/15.
- `cpp/tests/session_tests.cpp:312-331` asserts `GetLastRaw().yaw == 0` and
  depends on `Recenter()` changing the receiver's offset.
  `head_tracking_session.h:72` names this test as the guard for exactly this
  refactor.

Problems found during review that this protocol did not cause, to be tracked
separately:

- `OpenTrackReceiver.cs:13` says the coordinate transformer is applied at receive
  time, but `ReceiveLoop` never touches it and no session calls the transformed
  accessor, so a configured transformer is dead code.
- The C++ auto-recenter is already a hold-still settle detector keyed on packets
  (`head_tracking_session.h:138-167`), while the C# side still counts frames, so
  the two implementations disagree today.

## Migration

The apps ship through the App Store and Play Store and auto-update within days.
Mods update when a user downloads a new installer ZIP, which can take months, and
every mod pins the core as a submodule that tracks `main` rather than a version.
There is no release cycle to hang a deprecation on: the csproj is at `1.0.0` and
the repo has no tags. So the slow side sets the order.

1. Receivers accept the in-band marker **and** the existing trailer. At the same
   time the trailer path switches to identity centring. That is safe for shipped
   apps: they zero their output before signalling, so identity was always right
   at press time. Mark the trailer constants and `TryParseRecenterCounter`
   `[Obsolete]` in this step, because C# inlines a `public const` into the
   consumer when it compiles. Removing one without warning later breaks the
   mod's next build, not the mod already shipped.
2. The apps mark every packet and **keep** sending the trailer. Android and iOS
   move together.
3. The trailer comes out of the apps only once the mod fleet has actually
   re-synced, measured by mod releases and not by elapsed time. If the apps drop
   it before a mod re-syncs, that mod loses its remote recenter with no
   diagnostic.
4. Receivers drop trailer parsing at a major version bump, which first needs the
   repo to have versions at all.

`PacketEncoder.kt` and `PacketEncoder.swift` are described elsewhere as mirrors
that must not diverge. They already have. Swift splits `encode` and
`encodeForBroadcast` and has a test-reset hook, Kotlin has one `encode` that
appends the trailer for every consumer, and their recenter-reason enums differ.
Do not assume one implementation can be ported to both.

**The USB path needs an explicit decision.** iOS's TCP transport keeps fixed
48-byte frames because `headcam-usb` framing depends on it
(`PacketEncoder.swift:13-14`, `TCPTrackingServer.swift:183`), and
`headcam-usb/src/forwarder.rs:14` forwards to UDP 4242, the port every mod binds.
In-band marking works on that path with no framing change, so USB users would get
remote recenter for the first time. Nobody has asked for that. Decide it on
purpose instead of letting it happen.

## Consequences for other trackers

- opentrack, Tobii, SmoothTrack and anything else that sends plain OpenTrack see
  no change on the wire. We send them nothing, and the marker changes nothing
  they read.
- A Headcam stream relayed through opentrack arrives with the marker destroyed.
  opentrack resamples every axis through a 16384-bucket integer-indexed spline
  LUT and clamps the result, so the output depends on LUT samples and not on the
  input's low bits. No configuration bypasses this. The mod treats such a stream
  as unidentified and, where a mod has opted back into it, falls back to its own
  auto-recenter. That is what this chain did before the auto-recenter became
  opt-in.
- A **pure byte relay** (socat, a fan-out forwarder, a router hairpin) keeps the
  marker exactly, so identification and remote recenter work through one. The
  mod identifies the relay's endpoint. Several phones behind one relay share a
  single endpoint and their counters interleave; that setup is not supported.
- opentrack's UDP tracker also defaults to port 4242 and binds with
  `ShareAddress | ReuseAddressHint`. Running both on one PC is an existing
  problem this repo already documents (`udp_socket.cpp:40-48`), and this
  protocol makes it neither better nor worse.

## Conformance vector

Pose `x=1.0, y=2.0, z=3.0, yaw=10.0, pitch=-5.0, roll=0.0`, version 1, flags 0,
counter 7.

- roll is zero, so it is replaced with `+1e-9` before marking.
- byte 3 = `(1 << 4) | 0` = `0x10`.
- checksum = `(0xA5 + 0x48 + 0x43 + 0x4D + 0x10 + 0x07) & 0xFF` = `0x94`.

The 48 bytes on the wire, which is what to diff against:

```text
off 0  : 48 00 00 00 00 00 F0 3F
off 8  : 43 00 00 00 00 00 00 40
off 16 : 4D 00 00 00 00 00 08 40
off 24 : 10 00 00 00 00 00 24 40
off 32 : 07 00 00 00 00 00 14 C0
off 40 : 94 D6 26 E8 0B 2E 11 3E
```

Resulting values:

| Field | Sent | Delta from input |
| --- | --- | --- |
| x | `1.0 + 72 x 2^-52` | `+1.599e-14` |
| y | `2.0 + 67 x 2^-51` | `+2.975e-14` |
| z | `3.0 + 77 x 2^-51` | `+3.419e-14` |
| yaw | `10.0 + 16 x 2^-49` | `+2.842e-14` |
| pitch | `-(5.0 + 7 x 2^-50)` | `-6.217e-15` |
| roll | `1e-9` with low byte `0x94` | `-2.068e-25` |

Look at the last two rows. pitch is negative and grows in magnitude here only
because its low byte was `0x00`. roll **decreases**, because `1e-9` has low byte
`0x95` and the marker overwrites it with a smaller one. A test vector whose
inputs all have zero low bytes hides the fact that the marker overwrites, so also
test implementations with inputs whose low bytes are high.

## Rejected alternatives

- **Periodic hello from the app.** Any announce packet is oversized. Even if
  WSAEMSGSIZE turns out to cost nothing, a recurring size change in an otherwise
  fixed-width stream is a compatibility risk with no benefit once the counter
  fits in the payload.
- **Trailer plus a receiver reply that asks for another burst.** It needs
  traffic both ways to fix what six spare bytes fix on their own, and it keeps the
  oversized burst in the protocol for good. See also the reply's own problems
  above.
- **Sniffing ICMP port-unreachable in the app.** It adds nothing to the wire, but
  the evidence only works one way: errors prove nobody is listening, and silence
  proves nothing, because a firewall dropping inbound traffic looks the same as a
  live receiver.
