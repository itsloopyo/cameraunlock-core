# A Java agent mod

This page is for a game that runs on a JVM started by the game's own launcher. Project Zomboid is
the first. The mod is a jar that the JVM loads as a Java agent, with core inside it
([core-jar.md](core-jar.md)). There is no mod loader and no native file. Core gives such a mod five
pieces:

| Piece | Where | What it is |
|---|---|---|
| The binding | `java/src/com/cameraunlock/core/CameraUnlock.java` | cameraunlock-core for Java: the C interface ([c-interface.md](c-interface.md)), run from the jar's own classes (`loadBundled`) |
| The boot class | `java/src/com/cameraunlock/core/agent/Boot.java` | The main class the installed game starts instead of its own. It loads the mod's jar as an agent, then runs the game |
| The bytecode patcher | `java/src/com/cameraunlock/core/bytecode/Patch.java` | Called from the agent's class file transformer. Writes a call to the mod's bridge class into a game method: after a named call, before each return, or at the method's start |
| The site config | `scripts/jvm-site-config.ps1` | Writes the JVM arguments that name the boot class, the jar and the game's own main class |
| Install and deploy | `scripts/install-body-javaagent.cmd`, `scripts/uninstall-body.cmd`, `Invoke-DevDeployJavaAgent` | Put the jar beside the game's exe and call the site config script |

A mod builds core's jar from the submodule with
`node cameraunlock-core/scripts/build-core-jar.mjs build/cameraunlock-core.jar`, compiles against
it, and copies its whole content into its own jar. No artifact is published. `java/` needs Java 25
or later, the first long-term release in which `java.lang.foreign` and `java.lang.classfile` are
both final. `pixi run build-java` compiles it for 25 to enforce that.

## What the mod writes

The mod writes its agent class, the camera hook, the conversion of the pose at the engine boundary,
and the world query for the lean. It does not write a receiver, interpolation, smoothing, a lean
clamp, an aim transition, a config reader or any C++. Those are core's, behind `CameraUnlock`.

## The boot contract

The game's launcher reads its JVM arguments from `<Exe>.json` beside the exe, or from
`<Exe>.site.json` instead when that file exists. `jvm-site-config.ps1` writes the site file as a
copy of the stock one with three changes:

- `mainClass` is `com/cameraunlock/core/agent/Boot`.
- Each agent jar is added to `classpath`.
- `vmArgs` starts with `-Dcameraunlock.mainClass=<the game's own mainClass>`,
  `-XX:+EnableDynamicAgentLoading` and `--enable-native-access=ALL-UNNAMED`.

`Boot.main` loads `jli.dll` from the runtime and asks the JVM to load the jar it is in as an agent.
It then calls `main` on the class that `cameraunlock.mainClass` names, with the arguments it was
given. `Boot.java` explains why the agent is not named with `-javaagent`.

The mod's side of the contract:

- The jar's manifest names an `Agent-Class`.
- That class's `agentmain` calls `Boot.agentStarted()` before anything that can throw. The JVM's
  reply to the load request does not say whether the agent class ran, so this call is how the boot
  class finds out. Without it, the boot class stops with
  `the JVM did not start <jar> as a Java agent` and the game does not run.
- An agent that makes the call and then fails has still started, so the game runs without the mod.
  The agent therefore writes its reason to its log before it throws.

`java/tests/com/cameraunlock/core/Tests.java` runs the boot class with three fixture agents: one
that starts, one that starts and then fails, and one that never reports that it started.

## The bytecode patcher

`com.cameraunlock.core.bytecode.Patch` rewrites game classes with `java.lang.classfile`. A patch
has:

- a kind
- a site number
- the game method it goes into
- for `AFTER_CALL`, the call inside that method that it goes after
- two local slots to pass on, each holding a reference (0 is `this` in an instance method, -1 is
  null)

At each place it writes a call to `static boolean call(int site, Object a, Object b)` on the bridge
class the mod passes to `Patch.apply`:

- `AFTER_CALL` goes after every call to the callee. Its return value is ignored.
- `BEFORE_RETURN` goes before each return. Its return value is ignored.
- `SKIP_AT_START` goes at the start of the method, and when it returns true the method returns at
  once. It is only for a method that returns void, and making one for any other method is refused.

The bridge class is the mod's own. Patched game code finds it through the game class's own loader,
so the mod puts it where that loader can see it (on the boot class path, for example), and the
bridge class must not refer to anything that loader cannot see.

`Patch.apply(bytes, patches, loader, bridge)` returns the class's bytes with every patch written in.
`loader` is the game class's loader, which the class file writer reads the class hierarchy through.
It throws:

- `IllegalArgumentException` when a patch's target is not declared in that class. So a transformer
  passes only the patches for the class it was given.
- `IllegalStateException`, naming the patch, when a patch finds nowhere to go in the method's code.

`Tests.java` patches a fixture class with all three kinds, runs it through its own loader, and
checks the message of each refusal.

## Core in the jar

`CameraUnlock.loadBundled()` starts core from the jar's own classes. A mod calls it first, before it
opens its log. [core-jar.md](core-jar.md) covers how the module is built and how it reaches Windows.
`CameraUnlock.load()` is the same binding for a host that ships the DLL: it loads
`CameraUnlockCore.dll` from beside the jar.

## Installing

The install wrapper is `scripts/templates/install-wrapper-javaagent.cmd`, with
`FRAMEWORK_TYPE=JavaAgent`.

- `MOD_DLLS` names the jar. Every file it lists is copied beside the exe, and each `.jar` among them
  is added to the classpath.
- `LEGACY_DLLS` names files that an older version of the mod put there under names it no longer
  uses. An install removes them once the new files and the new site config are in place. An
  uninstall removes them too.

`Invoke-DevDeployJavaAgent` makes the same writes for a development build, with `-AgentJars` and
`-LegacyFiles`.

If a site config already exists and names none of the mod's jars, it belongs to the player or to
another mod. The install and the deploy do not overwrite it, and the uninstall leaves it alone.

`scripts/test-javaagent-installer.ps1` runs the install and uninstall bodies against a scratch game
folder that includes an older layout.

## Testing

- `pixi run test-java` tests the binding's layouts against the table in
  [c-interface.md](c-interface.md), every function through the testing DLL and again through the
  testing module, a tracker's datagrams over a real socket, the refusal at load of a library built
  for another ABI, and the boot class.
- `pixi run vectors-java` runs the pipeline conformance vectors through the binding, on the DLL and
  on the module. Each run covers the five the C harness runs and skips the 29 it skips, for the
  same reasons.
- A mod's own tests cover what belongs to the mod: the boundary conversion, its config rows (the
  rendered file), and what each hotkey's action does. project-zomboid-headtracking's
  `CoreTests.java` is the worked example. Core reads one settings file per process, so a test of
  what happens on the next start needs a second process.

## Background in-game tests

`data/isolated-input.json` has the `jvm` mod host. The dev agent loads the isolated input host DLL
through `java.lang.foreign` and calls `CameraUnlockStartIsolatedInput`
([isolated-input.md](isolated-input.md)).

## What is not here

These still belong to project-zomboid-headtracking: the bytecode patching a Java agent does to a
game's classes, the two-jar `javac` build, the signature stubs a mod compiles against, and the
script player a rig runs inside the game. They move here when a second Java agent mod needs them.
