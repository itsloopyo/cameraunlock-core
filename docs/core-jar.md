# Core as a jar

`CameraUnlockCore.dll` is core for a host that can load a DLL. Some hosts cannot ship one. A Steam
Workshop item for Project Zomboid is uploaded by the game's own uploader, which refuses any file
under the item's `Contents/` whose name ends in `.exe`, `.dll`, `.bat`, `.app`, `.dylib`, `.sh`,
`.so` or `.zip` (`zombie.core.znet.SteamWorkshopItem.validateFileTypes`). The check is
case-sensitive, and a name ending in `pyramid.zip`, in any case, is allowed through. So for a host
on a JVM, core is also available as a jar with no native file in it. It is the same C++, the same C
interface and the same Java binding, so nothing is written twice.

## What is in it

`node scripts/build-core-jar.mjs <out.jar>` writes one jar:

| Part | From |
|---|---|
| The binding, the boot class and the bytecode patcher | `java/src` |
| The C interface as JVM classes, `com.cameraunlock.core.wasm.CoreModule` | `cpp/` compiled to WebAssembly, then to Java bytecode by Endive's build-time compiler, which also copies some of its own code into them (`CoreModuleMachineShaded`) |
| The classes those run on | Endive 1.1.0: `runtime`, `wasm`, `wasi`, `log`, `annotations` |
| Their licence notices | `META-INF/licenses/`, from `legal/` |

`CameraUnlock.loadBundled()` starts it. Every method of `CameraUnlock` behaves as it does with
`CameraUnlock.load()` and the DLL, and `pixi run test-java` and `pixi run vectors-java` run every
check on both.

A mod compiles against the jar and puts its whole content into the mod's own jar. A loader that
takes one jar per mod (ZombieBuddy) needs that. So does the boot class a site config names
([java-agent-mod.md](java-agent-mod.md)): `Boot` loads the jar it is in as the agent, so it must be
in the mod's jar.

## How it is built

`scripts/build-wasm.mjs` compiles the C interface's sources with wasi-sdk's clang for
`wasm32-wasip1`, as a reactor module, with standard WebAssembly exception handling
(`-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false`), the only kind Endive runs. Endive's
build-time compiler turns the module into Java bytecode, one class per group of functions. If a
function does not fit in one JVM method, it stops the build instead of leaving that function to its
interpreter. The build writes three variants under `cpp/build-wasm/`:

- `core`, which ships.
- `testing`, with the entry points of `cameraunlock_testing.h`.
- `other-abi`, for the test of a module built for the previous ABI.

Every source of the C interface is compiled here with `-Werror -Wall`, while the MSVC build holds
only the C interface's own targets to `/W4 /WX`. This is deliberate. Clang sees warnings MSVC does
not (it found a dead constant the DLL build let through), and `pixi run check` builds the module,
so a warning in any of core's C++ that the jar carries fails the check before it reaches a mod.

The toolchain (wasi-sdk 34, Endive 1.1.0) is pinned by version and SHA-256 in
`scripts/wasm-toolchain.mjs`. It is downloaded once into `%LOCALAPPDATA%\cameraunlock-core\toolchain`
and verified before use. It runs on Windows, and a developer's `pixi run` and CI run the same build.

## How the module reaches Windows

The module has no Windows headers. Core's Win32 code includes `cameraunlock/os/win32.h`. On Windows
that is `<windows.h>`. In the WebAssembly build (`CAMERAUNLOCK_WIN32_HOST`) it is
`cameraunlock/os/win32_host.h`: the types, constants and functions core calls, with each function
an import from module `cameraunlock_win32`. `java/src/com/cameraunlock/core/Win32Host.java`
implements each import with the same call into kernel32, user32 or ws2_32 through
`java.lang.foreign`. So the config owner's atomic replace, its file times, the hotkeys and the
window centring behave as they do in the DLL. The Defaults.ini probe also calls shell32
(`SHGetKnownFolderPath`), ole32 (`CoTaskMemFree`) and, where they exist, Wine's functions in ntdll
and kernel32. It calls only Windows' own DLLs, and nothing native ships.

The two sides differ in three ways, and Win32Host converts on each call:

- `wchar_t` is 32 bits in the module, so a W function's text is UTF-32 there and lengths count
  code points.
- Pointers are 32 bits in the module, and so are `HANDLE`, `HWND`, `HMONITOR` and `SOCKET`. The
  host sign-extends each to 64 bits on the way to Windows. Before it cuts a value Windows returns
  down to 32 bits, it checks that the value sign-extends back to itself (an invalid handle or
  `INVALID_SOCKET` is -1, which does), and anything else throws `IllegalStateException`.
  `FindFirstFileW` returns handles that are pointers above 32 bits, so the module holds a number
  the host gives it in their place.
- A struct passed by value is passed by pointer instead (`SetFilePointerEx`'s `LARGE_INTEGER`).

`win32_host.h` declares only what core uses. A new Win32 call in core's Windows code will not
compile for WebAssembly until it is declared there. An import that is declared but not registered
by Win32Host would still link, and fail only when the module is instantiated. So
`pixi run build-java` first runs `scripts/check-win32-imports.mjs`, which reads the modules'
imports from `cameraunlock_win32` and fails on any that Win32Host does not register with the same
signature, and on any function Win32Host registers that no module imports.

The types and constants are in `win32_host_types.h`. `cpp/tests/win32_host_constants.cpp` compiles
it alongside the Windows SDK's headers in `pixi run test-cpp` and checks that each constant's value
and type, the base types and each structure's layout match the SDK, and that its own `inet_pton`,
`inet_ntop` and byte order functions give the same results as Winsock's.

The Defaults.ini probe is the exception to one import per call. It finds its functions by name
with `GetProcAddress`, which WebAssembly code cannot call through, so `ProbeDefaults` and
`WineDosFileName` are imports that Win32Host answers with the same lookups. The file log writes
through `CreateFileW` and `WriteFile`, as in the DLL.

## On Linux

The module is the same on Linux. Where `os.name` is `Linux`, `WasmCore` hands its imports to
`java/src/com/cameraunlock/core/PosixHost.java`. PosixHost answers each one in plain Java
(`java.nio.file`, `DatagramChannel`, `System.nanoTime`) with no native call, and returns the
results and Win32 error codes the C++ expects. `check-win32-imports.mjs` checks both hosts against
the modules' imports. `pixi run test-java-linux` runs `java/tests/.../LinuxTests.java` in a pinned
Linux container with Temurin 25. It needs Docker with Linux containers, so it is not part of
`check`.

What differs from Windows, and what a mod on Linux does about it:

- Paths are POSIX. The import `PosixPaths` returns 1 there, and the config owner then accepts a
  path starting with `/` as fully qualified and compares paths case-sensitively.
- The ANSI code page is UTF-8. Text in any other code page is refused.
- There are no share modes, so nothing fails as in use by another program. A file is read-only when
  this user cannot write it, and the config owner's replace refuses it, as on Windows.
- A first save puts the new file in place with a hard link, which fails if another program took
  the name in the meantime, as Windows' move does. On a file system without hard links (FAT, exFAT)
  that save fails, and the log says why.
- A file name must be representable in the locale's encoding. Under `LANG=C`, a path with a
  non-ASCII letter cannot be opened, and the log names the encoding.
- Defaults.ini is looked for at `$XDG_CONFIG_HOME/CameraUnlock/Defaults.ini`, or at
  `~/.config/CameraUnlock/Defaults.ini` when `XDG_CONFIG_HOME` is not set, then at
  `~/Library/Application Support/CameraUnlock/Defaults.ini`. It is never created there.
- Core cannot read the keyboard, so the mod must give it a key source before `hotkeysStart`:
  - Call `CameraUnlock.keySource(IntPredicate)`. Core calls the predicate on its tick thread with a
    Windows virtual-key code, asking whether that key is down in the game's window. `VK_SHIFT`,
    `VK_CONTROL` and `VK_MENU` mean either key of the pair.
  - The predicate runs inside a call into the module, under its lock. So it must only read a state
    the game's own thread keeps: it takes no lock and calls nothing on `CameraUnlock`.
  - `hotkeysStart` throws without a key source. `keySource` throws on Windows, where core reads the
    keys itself.
- There is no window to centre: `windowCenter` throws `UnsupportedOperationException` before it
  calls the module.
- A datagram longer than a pose is read whole and reported as Windows reports it (`WSAEMSGSIZE`).
  An ICMP port unreachable is never reported on the unconnected socket, so there is nothing for
  `SIO_UDP_CONNRESET` to turn off.

## Threads

The module runs on one thread at a time and has no threads of its own.
`java/src/com/cameraunlock/core/WasmCore.java` holds one lock around every call into it, and does
the work the DLL's threads do:

- One thread calls `cameraunlock_host_tick` every 16 ms, the hotkey poller's interval. Each tick
  checks the keys once and runs one step of each receiver's supervisor (which retries the bind every
  500 ms while it fails, and reopens the socket after its receive loop gives up).
- For each socket a receiver opens, one thread waits with `select` (100 ms, so it notices a stop),
  calls `recvfrom`, and passes each result to `cameraunlock_host_received`. `UdpReceiver` has the
  steps both builds share: `SupervisorStep`, `Received`, `ReceiveLoopFailed`.

`cameraunlock/c/host/cameraunlock_host.h` declares those three entry points. A DLL host never calls
them.

## When the module stops

A trap, or an exception thrown by an import, leaves the module without running the C++ code that
would have released its mutexes. So after one, the module is never called again: every later call
throws `IllegalStateException` with the first cause, and the tick and receive threads end. A tick
that returns `CAMERAUNLOCK_ERROR` stops it the same way, where the DLL's poller would log and carry
on, because otherwise the hotkeys and the receivers' retries would stop with nothing said.

The reason for a failed call is read inside that call and kept for the thread that made it, so
`cameraunlock_last_error` gives each thread its own, as the DLL's thread_local does.

## Cost

`pixi run bench-java` measures both backends. On the machine core is developed on, with other
builds running at the same time:

| | DLL | Module |
|---|---|---|
| Load, first in the JVM | 0.15 to 0.18 s | 1.7 to 2.7 s |
| A frame, a datagram every fourth, warm | 0.3 to 0.4 us | 3.7 to 3.9 us |
| The same at the 99th percentile | 0.5 us | 7.6 to 9.9 us |
| A settings save, median | 5 ms | 7 ms |
| The longest save | 10 to 46 ms | 9 to 18 ms |
| The longest frame on another thread while saves run | under 1 ms | the longest save |
| The same while the main thread only waits | 0.2 to 1.1 ms | 0.2 to 2.1 ms |

The load is the whole of `loadBundled` or `load`. A mod pays it once, where it loads core.

Every call allocates copies of its arguments, so `frame`, `lean`, `viewFrame`, `viewLean`,
`hotkeysTake` and `hotkeysDrop` allocate on the module, where with the DLL they do not.

One lock is held through each call, so a call that waits holds up every other thread's call too:

- A settings save holds up a frame on another thread for as long as the save takes. In the Module
  column, the longest frame while saves ran was the longest save every time. A save that finds the
  file in use by another program sleeps and retries, up to nine times 20 ms, and holds the lock
  through that too. A mod saves on a hotkey or a change in its options, so this is a hitch at that
  moment.
- `configReload` reads the two write times itself, outside the lock, and calls the module only
  when one differs from the time the module recorded. Each poll still makes four short calls for
  the paths and the times. When the stat was inside the module, a write time Windows was slow to
  return (a virus scanner, a busy disk) once held a frame for 1.87 s. `configChanged` is the same
  check on its own, for a host that reads its rows before a reload to compare them afterwards: it
  reads them only when `configChanged` is true.
- `windowCenter` moves the window with `SetWindowPos`, which waits for the window's own thread to
  respond. If it is called from another thread while the window's thread waits for the lock (in
  `frame`, for example), both wait forever. Call it on the thread that created the window.

## What it does not do

- It runs only on Windows and Linux. On any other system `loadBundled` throws.
- No legacy import, and none of the rest of what [c-interface.md](c-interface.md) lists under "What
  it does not do".
- Finding the window and the one-shot raise (`os::FindGameWindow`, `os::CenterGameWindowOnce`) are
  not included.
