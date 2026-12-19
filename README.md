# CameraUnlock Core

The shared library behind itsloopyo's head tracking mods. It receives head pose
data from an OpenTrack compatible tracker, turns it into camera movement, keeps
the player's aim independent of where they look, and moves the crosshair to
match. It comes in C# for Unity and other .NET games, and in C++ for native
games. Hosts written in other languages use it through a C interface, and Java
mods have a ready-made binding.

Each mod pulls this repo in as a git submodule. Besides the library, the repo
holds what the mods share for building, packaging and installing: PowerShell
modules, install scripts, CI workflows and the game detection data.

## What it does

- Receives OpenTrack's 48-byte UDP packets on a background thread, which the
  game thread can read safely at any time.
- Smooths the pose, with separate settings for a tracker on the same PC and one
  on another device on the network, and interpolates between packets so the
  camera moves at the game's frame rate rather than the tracker's.
- Handles head position (leaning) as well as rotation, with travel limits.
- Keeps aim separate from the camera, so looking around does not move the
  crosshair off the target, and works out where the crosshair belongs on screen.
- Reads and writes every converted mod's settings in one shared config format.
- Supports .NET Framework 3.5 through .NET Standard 2.0, Unity's Mono runtime,
  and IL2CPP games (as shared source).

## Repository layout

```
cameraunlock-core/
├── csharp/
│   ├── src/
│   │   ├── CameraUnlock.Core/                   # The core library (multi-target)
│   │   ├── CameraUnlock.Core.Unity/             # Unity helpers
│   │   ├── CameraUnlock.Core.Unity.BepInEx/     # BepInEx helpers
│   │   ├── CameraUnlock.Core.Unity.Harmony/     # Harmony patching helpers
│   │   ├── CameraUnlock.Core.Tests/             # xUnit tests (net8.0)
│   │   ├── CameraUnlock.Core.Unity.Tests/       # xUnit tests for the Unity helpers (net8.0)
│   │   └── CameraUnlock.Core.FrameworkTests/    # The config code run on CLR 2 and 4 (net35, net472)
│   ├── il2cpp/                                  # Shared source for IL2CPP mods (see its README.md)
│   ├── stubs/                                   # Reference stubs for Unity and BepInEx
│   ├── testing/                                 # Source a test project links in, not shipped
│   └── CameraUnlock.Core.sln
├── cpp/
│   ├── include/cameraunlock/                    # Public headers
│   ├── src/                                     # Implementation
│   ├── tests/                                   # C++ tests
│   └── CMakeLists.txt
├── java/
│   ├── src/                                     # The Java binding, the Java agent boot class and the bytecode patcher
│   ├── harness/                                 # Runs the pipeline test vectors and benchmarks through the binding
│   └── tests/
├── powershell/                                  # 11 .psm1 modules used by the mods' release scripts and tests
├── scripts/
│   ├── templates/                               # Files a new mod copies: install wrappers, CI steps, pixi tasks
│   └── install-body-*.cmd, *.ps1, *.mjs         # Install bodies, game detection, packaging and checks
├── data/
│   ├── games.json                               # Game detection data
│   ├── config-schema.json                       # Every setting a mod's config file can name
│   ├── keys.json                                # Key names for hotkey bindings
│   ├── config-format.json                       # Which mods use the shared config format, and how
│   └── fixtures/canonical-ini/                  # Byte-exact test files for the config format
├── docs/                                        # The longer explanations, linked below
├── legal/                                       # Licence texts of the third-party code the mods carry
├── vendor/                                      # MinHook, REFramework's plugin headers, DXC's DXBC hash
├── .github/workflows/
│   ├── check.yml                                # Core's own build and tests
│   ├── release-mod.yml                          # The mods' shared release workflow
│   └── release-bepinex-mod.yml                  # Release of committed prebuilt DLLs
└── pixi.toml                                    # Build and test tasks
```

## The C# library

### Data types

| Type | What it is |
|------|------------|
| `TrackingPose` | Yaw, pitch and roll, with a timestamp |
| `PositionData` | Head position X, Y and Z, with a timestamp |
| `Vec3`, `Quat4` | Vector and quaternion |
| `SensitivitySettings` | Per-axis multipliers and invert flags |
| `DeadzoneSettings` | Per-axis deadzones |
| `PositionSettings` | Position scaling and travel limits |

### Receiving

```csharp
var receiver = new OpenTrackReceiver();
receiver.Start(port: 4242);

// Each frame:
TrackingPose pose = receiver.GetLatestPose();
if (receiver.IsDataFresh())
{
    // Apply tracking
}
```

### Processing

```csharp
var processor = new TrackingProcessor();
processor.LocalSmoothing = 0.0f;    // tracker on the same PC
processor.RemoteSmoothing = 0.15f;  // tracker on another device

// Each frame:
processor.IsRemoteConnection = receiver.IsRemoteConnection;
TrackingPose processed = processor.Process(pose, deltaTime: Time.deltaTime);
```

`TrackingProcessor.Process` does four things in order:

1. Converts the pose to a quaternion and applies the centre offset. The offset is
   zero unless a mod calls `Recenter`, and new mods do not: the tracker app owns
   the centre.
2. Applies the per-axis deadzone.
3. Smooths each axis separately. This is deliberate: smoothing the quaternion as
   a whole (SLERP) produces roll the player never made.
4. Applies the per-axis sensitivity.

The tracker app shapes the pose (its own curves, deadzones and sensitivity), so
mods leave the deadzone and sensitivity at their defaults and do not offer them
to the player. Both stay in the API so older mods still compile.

`PositionProcessor` and `PositionInterpolator` do the same for head position.
`PoseInterpolator` fills in the frames between packets.

### Aim

```csharp
// The camera turns with the head; the aim does not.
Vec3 aimDirection = AimDecoupler.ComputeAimDirectionLocal(trackingRotation);
```

### Larger pieces

| Type | What it does |
|------|--------------|
| `HeadTrackingSession` | Runs the whole per-frame pipeline: receiver, interpolators and processors, plus holding the last pose when tracking drops out and cycling tracking modes |
| `MultiPlayerTrackingManager` | One session per local player, each on its own UDP port, for split screen |
| `StaticHeadTrackingCore` | A static receiver and processor that survives Unity scene changes |
| `CenterOffsetManager` | The centre offset. Kept for older mods; new code does not recentre |
| `MappingConfig`, `MappingPreset`, `SensitivityCurve` | Axis remapping and response curves |
| `ProfileManager`, `ProfileSerializer` | Named config profiles |
| `HotkeyHandler` | Hotkey dispatch that does not depend on a game framework |
| `PerformanceMonitor` | Per-frame timing statistics |

### Maths helpers

| Class | Functions |
|-------|-----------|
| `MathUtils` | Clamp, Clamp01, Lerp |
| `QuaternionUtils` | FromYawPitchRoll, Multiply, Slerp, Normalize, Inverse |
| `AngleUtils` | NormalizeAngle, ShortestAngleDelta, ToRadians, ToDegrees |
| `SmoothingUtils` | GetEffectiveSmoothing (picks the local or remote setting), Smooth |
| `DeadzoneUtils` | Apply |

## Unity helpers

### AimDecouplingState

One shared instance holding the aim state:

```csharp
AimDecouplingState.Instance.UpdateTracking(trackingQuaternion, trackingEuler);

Vector3 aimDir = AimDecouplingState.Instance.GetAimDirection(camera);
Vector2 offset = AimDecouplingState.Instance.GetScreenOffset(camera);  // for moving the crosshair
```

### BaseRotationTracker

Keeps the rotation the game wants apart from the head tracking added on top:

```csharp
var tracker = new BaseRotationTracker();

// In the camera patch:
tracker.Update(cameraTransform, gameWantedRotation, headTrackingRotation);
Quaternion baseRotation = tracker.BaseRotation;      // what the game wants, in world space
Quaternion combined = tracker.CombinedRotation;      // what the camera shows
```

### SelfHealingModBase

A MonoBehaviour that recreates itself if a scene change destroys it:

```csharp
public class MyMod : SelfHealingModBase
{
    protected override void Initialize()
    {
        // Setup
    }
}

SelfHealingModBase.CreateMod<MyMod>();
```

### Everything else

| Area | Types |
|------|-------|
| Tracking | `ViewMatrixModifier`, `ViewMatrixTrackingController`, `TrackingLossHandler`, `CameraLifecycleManager`, `CameraRotationComposer`, `PositionApplicator` |
| Rendering and UI | `IMGUIReticle`, `RenderPipelineHelper`, `NotificationUI`, `StatusIndicatorUI`, `CanvasCompensation`, `UIElementOffsetController` |
| Input | `UnityHotkeyHandler`, `ChordHotkeys` |
| Utilities | `PerFrameCache`, `CrosshairUtility`, `GameUIFinder`, `FramerateHelper` |

### IL2CPP games

An IL2CPP mod (BepInEx 6 with Il2CppInterop) cannot reference the
`CameraUnlock.Core.Unity*` DLLs, so it compiles the Unity helpers from source
through `csharp/il2cpp/CameraUnlock.Core.Unity.Il2Cpp.props`. See
[csharp/il2cpp/README.md](csharp/il2cpp/README.md).

## Configuration

Mods are moving to one shared config format: a `CameraUnlock.ini` per game, and
a `Defaults.ini` per user that holds the settings shared by every game. A
converted mod reads and writes its file through `ConfigOwner`, with a table that
`HeadTrackingConfigTable` builds over core's config types. The format, the owner,
how an older mod's file is imported, and the tools that check it are all in
[docs/canonical-config.md](docs/canonical-config.md).

`StaticHeadTrackingCore.Initialize` takes an `IHeadTrackingConfig`, which
`HeadTrackingConfigData` implements:

```csharp
public interface IHeadTrackingConfig
{
    int UdpPort { get; }
    bool EnableOnStartup { get; }
    SensitivitySettings Sensitivity { get; }
    string RecenterKeyName { get; }
    string ToggleKeyName { get; }
    bool AimDecouplingEnabled { get; }  // deprecated: aim is always decoupled
    bool ShowDecoupledReticle { get; }
    float[] ReticleColorRgba { get; }
    float LocalSmoothing { get; }
    float RemoteSmoothing { get; }
}
```

## The C++ library

A static library, `cameraunlock`, built with CMake 3.20 or later in C++17. It
has the same pipeline as the C# library, plus the tools for modding native games
from inside the game's process.

| Folder | What is in it |
|--------|---------------|
| `data/`, `math/`, `processing/`, `protocol/` | The pipeline: pose types, vector and quaternion maths, deadzone and smoothing, the OpenTrack receiver (threaded and polling) |
| `tracking/` | `HeadTrackingSession`, which runs the pipeline each frame, and the tracking modes |
| `config/` | The shared config format: reader, editor, checked writer, config tables, the config owner, and the import of older files |
| `input/` | Hotkey polling, key bindings, chords, deferred actions |
| `ads/` | Aiming down sights: the fade in and out, the aim modes, and handing the lean over to the weapon |
| `camera/` | The lean collision clamp, field of view and zoom, view model handling, head bones |
| `effects/` | A carried light that turns with the head |
| `rendering/` | Aim and crosshair projection, aim markers and overlays for DirectX 9, 11 and 12, HUD maths |
| `graphics/` | DXBC shader hashing |
| `memory/` | Pattern scanning, PE image and RTTI inspection, guarded memory reads, x64 code analysis |
| `gating/` | Whether the game world is running or paused, read from the game's clock |
| `time/` | The high-resolution clock and the frame clock |
| `os/` | Window, module path and Win32 helpers |
| `logging/`, `diagnostics/` | The file log and the crash handler |
| `dev/` | Test input for running a mod in the background ([docs/isolated-input.md](docs/isolated-input.md)) |
| `c/` | The C interface ([docs/c-interface.md](docs/c-interface.md)) |
| `hooks/` | Function hooking (optional) |
| `discovery/` | Finding the camera at run time (optional) |
| `unreal/` | Unreal Engine helpers: object and name lookup, reflection, UMG crosshairs (optional) |
| `re_engine/` | RE Engine support without REFramework (optional) |
| `reframework/` | RE Engine support through REFramework (optional) |

The optional parts are off by default:

| CMake option | Target | Needs |
|--------------|--------|-------|
| `CAMERAUNLOCK_BUILD_HOOKS` | `cameraunlock_hooks` | The mod's own `minhook` target, or the copy in `vendor/minhook` |
| `CAMERAUNLOCK_BUILD_DISCOVERY` | `cameraunlock_discovery` | `CAMERAUNLOCK_BUILD_HOOKS=ON` |
| `CAMERAUNLOCK_BUILD_UNREAL` | `cameraunlock_unreal` | Windows |
| `CAMERAUNLOCK_BUILD_RE_ENGINE` | `cameraunlock_re_engine`, `cameraunlock_re_engine_game` | Windows x64 and `CAMERAUNLOCK_BUILD_HOOKS=ON` |
| `CAMERAUNLOCK_BUILD_REFRAMEWORK` | `cameraunlock_reframework` | C++20, and the mod's own REFramework headers or the copy in `vendor/reframework` |
| `CAMERAUNLOCK_BUILD_C` | `cameraunlock_c` (`CameraUnlockCore.dll`) | Windows |

The tests build by default (`CAMERAUNLOCK_BUILD_TESTS=ON`) into `cameraunlock_tests`.

`CAMERAUNLOCK_LTCG` is on by default. With MSVC in Release, `cameraunlock`, `cameraunlock_unreal`
and `cameraunlock_reframework` are compiled with `/GL`, and whatever links them links with `/LTCG`,
so every such link generates the libraries' code again. A project that links them into many
binaries in one tree can set `CAMERAUNLOCK_LTCG=OFF` before adding this directory: the libraries
are then compiled with `/O2` alone and add no `/LTCG` to what links them.

### Pinning a known camera function

`CameraDiscovery` normally guesses which virtual function is the per-frame
camera update by counting calls while it probes, and picking the one called
closest to once a frame. That guess can go wrong: if the probe happens during a
loading screen, the real update has not started yet, and the probe can latch on
to a getter that is called far more often. The mod then never starts on that
launch.

If you already know the right index, pin it:

```cpp
cameraunlock::discovery::DiscoveryConfig config;
config.candidate_names = {"CCustomCamera", "CCamera"};
config.forced_vfunc_index = 2;  // the default, -1, means find it automatically
```

The index applies only to the first candidate name. Probing still runs, so the
camera instance is captured as usual, and the pinned function is only used once
it is actually being called about once a frame. That wait has no time limit, so
a long loading screen cannot send the choice back to automatic discovery, and it
logs a line about every five seconds. An index the class does not have is
logged as an error once and then ignored, and automatic discovery carries on.

The choice is made by `SelectProbeSlot` in `discovery/probe_selection.h`. It
needs no hooks or live process, so it has unit tests. It is part of the
base `cameraunlock` library, not the optional discovery module.

## Other languages

A mod that can load a DLL does not need its own copy of the pipeline.
`CameraUnlockCore.dll` exposes the pipeline, the config owner, the hotkey poller
and the file log as plain C functions, for a host written in Java, Lua, Python,
Rust or anything else that can call C: [docs/c-interface.md](docs/c-interface.md).

Java mods have a binding to it in
`java/src/com/cameraunlock/core/CameraUnlock.java`, for Java 25 or later. The
same binding can also run the C interface compiled to WebAssembly and carried as
JVM classes, so a mod ships one jar and no native file
([docs/core-jar.md](docs/core-jar.md)). Java agent mods also get a boot class and
a bytecode patcher for game methods (`com.cameraunlock.core.bytecode.Patch`).
How a mod builds the jar is in [docs/java-agent-mod.md](docs/java-agent-mod.md).

A mod that cannot load a DLL at all has to carry its own port of the pipeline,
and does not get fixes made here. What such a port has to get right, each point
with a test that catches it, is in
[docs/porting-the-pipeline.md](docs/porting-the-pipeline.md). That document was
written after an audit of four ports found three had made the same mistake with
angles. A port that reads or writes a mod's config file follows
[docs/canonical-config.md](docs/canonical-config.md) and runs the test files in
`data/fixtures/canonical-ini/`.

## Building

Everything goes through [pixi](https://pixi.sh):

```bash
pixi run build            # build the C# solution (Release)
pixi run check            # what CI runs: the data checks, the pipeline vectors, C#, C++, Java and the install scripts
pixi run test             # check, plus the PowerShell tests, the CLR 2 config tests and the in-game test harness checks
pixi run test-csharp      # the C# tests only
pixi run pack             # build NuGet packages into dist/
pixi run test-powershell  # the PowerShell modules, conformance checks and install scripts (Windows only)
pixi run build-wasm       # the C interface as WebAssembly and JVM classes (Windows only)
pixi run test-java        # the Java binding on the DLL and on WebAssembly (Windows only)
pixi run vectors-java     # the pipeline test vectors through the Java binding
pixi run bench-java       # what a load, a frame and a save cost through the Java binding
pixi run test-linux-probe # the config owners under Wine and Mono in Linux containers (needs Docker)
```

To build without pixi:

```bash
cd csharp
dotnet build CameraUnlock.Core.sln
```

```bash
cd cpp
cmake -B build
cmake --build build
ctest --test-dir build
```

The repo builds from a clean clone with no game installed. The Unity and BepInEx
projects compile against the reference stubs in `csharp/stubs/` unless you pass
`-p:UnityEnginePath=...` or `-p:BepInExPath=...` to check against a real
install. `csharp/stubs/UnityStubs.cs` and `UnityUIStubs.cs` are the stubs every
mod builds against too (`csharp/stubs/build-unity-stubs.ps1` compiles them into
a mod's `libs/` folder). Which assembly each type sits in matters, and the file's
header explains why, so add a missing type there rather than in a mod.

## Target frameworks

| Project | Targets | Notes |
|---------|---------|-------|
| CameraUnlock.Core | net35, net40, net472, net48, netstandard2.0 | |
| CameraUnlock.Core.Unity | net35, net472, net48 | Unity's Mono runtime |
| CameraUnlock.Core.Unity.BepInEx | net472, net48 | |
| CameraUnlock.Core.Unity.Harmony | net35, net472, net48 | Uses Lib.Harmony 2.2.2 |
| CameraUnlock.Core.Tests | net8.0 | A pass here does not prove the code works on Unity's Mono. Build the whole solution too |
| CameraUnlock.Core.Unity.Tests | net8.0 | Compiles the Unity helpers from source against its own `UnityStubs.cs`, a working fake with real maths, because the real Unity assemblies will not load in a test process |
| CameraUnlock.Core.FrameworkTests | net35, net472 | Runs the config code on the old .NET runtimes |

net35, net40 and net472 are limited to C# 7.3. net48 and netstandard2.0 use C# 9
with nullable reference types. net35 is for older Unity games such as Return of
the Obra Dinn.

## PowerShell modules

In `powershell/`, imported by the mods' `release.ps1`, `update-deps.ps1` and
test scripts:

| Module | What it does |
|--------|--------------|
| `AssemblyPatching.psm1` | Patches game assemblies with Mono.Cecil (`Invoke-HeadTrackingPatch`, `New-ScreenCenterPatcher`) |
| `DevDeploy.psm1` | Installs a dev build into the game, per loader (`Invoke-DevDeployBepInEx`, `-Cecil`, `-MelonLoader`, `-ASILoader`, `-REFramework`, `-Shim`, `-JavaAgent`) |
| `DifferentialGate.psm1` | Runs the config import's differential test unless its last pass still holds (`Invoke-ConfigDifferential`) |
| `FileHash.psm1` | SHA-256 of a file that works under Windows PowerShell 5.1 started from pwsh (`Get-FileSha256`) |
| `GamePathDetection.psm1` | Finds a game's install across Steam, GOG, Epic, Ubisoft, Xbox and the registry (`Find-GamePath`, `Get-GameConfig`) |
| `HeadstartCatalog.psm1` | Publishes a mod's Headstart package pin to the package catalog |
| `IsolatedGameTest.psm1` | Runs a game in the background for in-game tests, with its own input (`Start-IsolatedGame`, `Invoke-GameInput`, `Stop-IsolatedGame`) |
| `ModDeployment.psm1` | Copies mod files, with backups and checks (`Copy-ModFiles`, `Test-ModDeployment`) |
| `ModLoaderSetup.psm1` | Installs mod loaders and updates the vendored copies (`Install-BepInEx`, `Update-VendoredLoader`) |
| `NightlyRelease.psm1` | Publishes the rolling dev pre-release on GitHub (`Publish-NightlyBuild`) |
| `ReleaseWorkflow.psm1` | Versions, changelogs, tags and the core submodule (`Get-CsprojVersion`, `New-ChangelogFromCommits`, `Update-CameraUnlockCoreToRemoteTip`) |

## Install scripts

Each mod's `install.cmd` and `uninstall.cmd` are thin wrappers: a block of
settings for that mod, then a call into one of the shared bodies in `scripts/`
(`install-body-asi.cmd`, `-beamng`, `-bepinex`, `-cecil`, `-javaagent`,
`-melonloader`, `-reframework`, `-shim`, `-shim-forwarder`, `-ue4ss`, `-xnvse`,
and `uninstall-body.cmd`). The wrappers a new mod starts from are in
`scripts/templates/`. A fix to a body reaches every mod at its next core update.

Other scripts the install and release steps use:

- `find-game.ps1` connects `install.cmd` to `GamePathDetection.psm1`, and asks
  for the game folder when it cannot find one and `/y` was not passed.
- `restore-kept-configs.ps1` puts back config files an interrupted uninstall
  moved aside.
- `package-bepinex-mod.ps1` builds a BepInEx mod's release ZIP.
- `check-loader-arch.ps1` checks that a loader DLL already in the game is the
  architecture (x86 or x64) the install expects.
- `generate-release-notes.ps1` writes release notes from the git history.

Mod loaders are committed to each mod under `vendor/` and installed from there.
`pixi run update-deps` is how a developer refreshes them, and it will not take a
GitHub release less than 14 days old (`Invoke-FetchLatestLoader -MinimumAgeDays`),
so a compromised upstream release has time to be noticed first. The one exception
is xNVSE, which has no licence and so cannot be bundled:
`install-body-xnvse.cmd` downloads the exact file the mod names and refuses it
unless its SHA-256 matches.

## Game detection data

`data/games.json` maps each game id to what is needed to find the game: its
display name, an environment variable that overrides the search, the path of
its executable, store lookups (Steam, GOG, Epic, Ubisoft, Xbox, registry), and
for Cecil-patched mods the game's data folder. `GamePathDetection.psm1` and
`find-game.ps1` read it.

## CI workflows

`.github/workflows/release-mod.yml` is the release workflow every mod calls from
its own tag-triggered `release.yml`, pinned to a core commit. It checks the tag
against the mod's version, runs `pixi run package`, runs
`pixi run test-differential` where the mod has `tests/config_differential`, and
publishes the GitHub release with the installer ZIP, plus the Nexus and Steam
Workshop ZIPs if the package step made them. A mod that builds core's jar sets
`wasm-toolchain: true` so the WebAssembly toolchain is cached between runs.

`.github/workflows/release-bepinex-mod.yml` packages prebuilt DLLs that are
committed to the repo, for a mod whose build cannot run on a CI runner. It
builds and tests nothing, and new mods do not use it.

## Dependencies

C# (NuGet):
- Lib.Harmony 2.2.2, for CameraUnlock.Core.Unity.Harmony only
- xUnit 2.9.3 and Microsoft.NET.Test.Sdk 17.14.1, for the tests

C++:
- Winsock2, for UDP on Windows
- MinHook 1.3.4, vendored in `vendor/minhook`, for the hooks and discovery modules
- REFramework plugin API 1.15.0 headers, vendored in `vendor/reframework`, for the reframework module
- The DXBC hash from DirectX Shader Compiler 1.8.2505.1, vendored in `vendor/dxc-hash`

Java and WebAssembly:
- OpenJDK 25, from the pixi environment
- wasi-sdk 34 and Endive 1.1.0, for core's jar. `scripts/wasm-toolchain.mjs`
  downloads them once per user and checks each against a pinned SHA-256
- Node.js 20.12 or later, from the pixi environment, for the build scripts

At run time:
- Unity's assemblies and BepInEx come from the game and its mod loader
- The Java binding and core's jar need Java 25 or later, started with
  `--enable-native-access=ALL-UNNAMED`

## Licence

MIT. See [LICENSE](LICENSE).

The code in `vendor/` keeps its own licence, in the licence file beside it:
MinHook is BSD-2-Clause (including the Hacker Disassembler Engine), REFramework
is MIT, and DirectX Shader Compiler's DXBC hash is University of Illinois/NCSA.
[legal/](legal/README.md) has the licence text of every third-party component
the mods bundle, vendor or link.
