# Plugins for a game's own Linux version

Most games on Linux run through Proton, and there core is the Windows library: the mod is a DLL
and nothing here applies. A game with a Linux version of its own that loads plugins takes a `.so`,
and the C++ library builds for that too. `cpp/CMakeLists.txt` adds what it needs when the target is
Linux, position independent, and links pthreads and libdl.

What a plugin gets, with the same headers as on Windows:

- the tracker's receiver, the session and the processing
- the config owner, `Defaults.ini`, the checked writer and the file log
- `ConfigWatcher`, over inotify
- `HotkeyPoller`, `HotkeyPollerSwap` and `RegisterKeyBindings`, over the X server
- `os/module_paths.h`: `SelfModulePath`, `SelfModuleDirectory`, `HostExePath`, `HostExeDirectory`

What it does not: hooks, pattern scans, the crash handler, the overlays and the engine modules, which
are about Windows programs. `os/game_window.h` has only `CenteredOrigin` there.

## How it works

Core's file and text code calls Win32. `os/win32.h` includes `<windows.h>` on Windows,
`win32_host.h` in the WebAssembly build and `posix_host.h` on Linux, where
`cpp/src/os/posix_host.cpp` answers the calls, as `PosixHost.java` does for core's jar.
`CAMERAUNLOCK_POSIX_HOST` marks the Linux build.

`wchar_t` is 32 bits on Linux and paths are UTF-32 `std::wstring`s with `/` in them.
`os::WideFromUtf8` and `os::Utf8FromWide` convert.

## Keys

Keys are read from the X server, over a connection of core's own, so they work in a game with an X
window, under XWayland included. In a game that draws straight to Wayland no key is read.
Start the poller's thread with `Start()`. `Poll()` from the game's own thread would hold the game up
for as long as the X server does not answer.

`os::KeyboardProblem()` says why when keys cannot be read: log it once.

A key acts only while a window of the game's own process has the keyboard. The server is asked whose
window that is (X-Resource 1.2), since a game need not set `_NET_WM_PID`.

Letters and modifiers follow the first keyboard layout. Every other key is found by its place on a
US keyboard. The numpad's keys are always the numpad's: on Windows, with Num Lock off, numpad 1 is
End.

## What the plugin does itself

- Build with hidden visibility, as core is, and mark its entry points, so its copy of core is its own.
- Link the C++ library in, and build against an old glibc: the game may run in a Steam runtime.
- Keep itself loaded (`dlopen` its own path with `RTLD_NOLOAD | RTLD_NODELETE`) if the game unloads
  plugins, as the receiver's and the poller's threads run on.

## Tests

`pixi run test-posix` builds and runs `posix_host_tests.cpp`, and is part of `check` on Linux.
`scripts/test-posix-keyboard.sh` runs the keyboard against an X server in a container.
