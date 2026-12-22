#pragma once

// Windows for core's Win32 code. On Windows it is the system's <windows.h>. The WebAssembly
// build, which defines CAMERAUNLOCK_WIN32_HOST, has no Windows headers: there the functions core
// calls are imports, declared in win32_host.h, which the Java host behind core's jar implements
// with the same calls into Windows' own DLLs (docs/core-jar.md). CAMERAUNLOCK_WIN32 is 1 in both,
// and guards the code that calls Windows.
//
// A native Linux build has no Windows either: posix_host.h declares the file, text and error
// functions core calls, and src/os/posix_host.cpp answers them. CAMERAUNLOCK_POSIX_HOST marks that
// build, and CAMERAUNLOCK_WIN32 is 1 there too.

#if !defined(_WIN32) && !defined(CAMERAUNLOCK_WIN32_HOST) && defined(__linux__) && !defined(__ANDROID__)
#define CAMERAUNLOCK_POSIX_HOST 1
#endif

#if defined(_WIN32) || defined(CAMERAUNLOCK_WIN32_HOST) || defined(CAMERAUNLOCK_POSIX_HOST)
#define CAMERAUNLOCK_WIN32 1
#else
#define CAMERAUNLOCK_WIN32 0
#endif

#if defined(CAMERAUNLOCK_WIN32_HOST)
#include "cameraunlock/os/win32_host.h"
#elif defined(CAMERAUNLOCK_POSIX_HOST)
#include "cameraunlock/os/posix_host.h"
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cameraunlock::os {

// Whether paths are the POSIX kind: absolute from '/', and two that differ only in case are two
// files. In the WebAssembly build the host says, once: the jar's PosixHost answers the Win32
// calls on Linux with Linux paths, and Win32Host on Windows. The DLL is on Windows.
inline bool PosixPaths() {
#if defined(CAMERAUNLOCK_WIN32_HOST)
    static const bool posix = cameraunlock_win32_PosixPaths() != 0;
    return posix;
#elif defined(_WIN32)
    return false;
#else
    return true;
#endif
}

}  // namespace cameraunlock::os
