#pragma once

// The Win32 functions core's file, text and log code calls, answered by a native Linux build
// (src/os/posix_host.cpp) with the system's own calls. The contract is the one
// java/src/com/cameraunlock/core/PosixHost.java keeps for core's jar: the results and the Win32
// error codes core branches on, over Linux paths. Where Linux cannot give what Windows does:
//  - There are no share modes, so nothing fails with ERROR_SHARING_VIOLATION.
//  - The ANSI code page is UTF-8.
//  - A failure with no Win32 code is errno with bit 29 set, the bit Win32 leaves to applications,
//    and FormatMessageW gives strerror's text for it.
// wchar_t is 32 bits, so a W function's text is UTF-32.
//
// These are C++ functions, not the C ones Windows exports, so a plugin that links core gives its
// host process no symbol another library could take for the real one.
//
// Include cameraunlock/os/win32.h, which chooses this header.

#ifndef CAMERAUNLOCK_POSIX_HOST
#error "posix_host.h is for the native Linux build: include cameraunlock/os/win32.h"
#endif

#include <cstddef>
#include <string>

#include "cameraunlock/os/win32_host_types.h"

DWORD GetLastError();
void SetLastError(DWORD error);

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, SECURITY_ATTRIBUTES* security, DWORD disposition,
                   DWORD flags, HANDLE template_file);
BOOL ReadFile(HANDLE file, LPVOID buffer, DWORD to_read, DWORD* read, void* overlapped);
BOOL WriteFile(HANDLE file, LPCVOID buffer, DWORD to_write, DWORD* written, void* overlapped);
BOOL SetFilePointerEx(HANDLE file, LARGE_INTEGER distance, LARGE_INTEGER* position, DWORD method);
BOOL FlushFileBuffers(HANDLE file);
BOOL CloseHandle(HANDLE handle);
BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION* information);
DWORD GetFileAttributesW(LPCWSTR path);
BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID information);
// One file, named exactly: a wildcard fails with ERROR_INVALID_PARAMETER.
HANDLE FindFirstFileW(LPCWSTR path, WIN32_FIND_DATAW* found);
BOOL FindClose(HANDLE search);
DWORD GetFullPathNameW(LPCWSTR path, DWORD length, LPWSTR buffer, LPWSTR* file_part);
BOOL ReplaceFileW(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved);
BOOL MoveFileExW(LPCWSTR existing, LPCWSTR replacement, DWORD flags);
BOOL DeleteFileW(LPCWSTR path);
BOOL CreateDirectoryW(LPCWSTR path, SECURITY_ATTRIBUTES* security);

UINT GetACP();
int MultiByteToWideChar(UINT code_page, DWORD flags, LPCSTR text, int length, LPWSTR wide, int wide_length);
int WideCharToMultiByte(UINT code_page, DWORD flags, LPCWSTR wide, int wide_length, LPSTR text, int length,
                        LPCSTR default_char, BOOL* used_default);
int CompareStringOrdinal(LPCWSTR first, int first_length, LPCWSTR second, int second_length, BOOL ignore_case);
// FORMAT_MESSAGE_ALLOCATE_BUFFER only; LocalFree frees the text.
DWORD FormatMessageW(DWORD flags, LPCVOID source, DWORD message, DWORD language, LPWSTR buffer, DWORD size,
                     void* arguments);
HLOCAL LocalFree(HLOCAL memory);

void GetLocalTime(SYSTEMTIME* time);
void Sleep(DWORD milliseconds);
// Nanoseconds on CLOCK_MONOTONIC, std::chrono::steady_clock's.
BOOL QueryPerformanceCounter(LARGE_INTEGER* count);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency);

// cameraunlock::os::KeyDown in the high bit. The low bit, a press since the last call, is never set.
short GetAsyncKeyState(int key);

namespace cameraunlock::os {

/// The Win32 code for an errno, as GetLastError gives it here.
DWORD Win32ErrorOf(int posix_error);

/// UTF-8 as a wide string. Throws std::invalid_argument for bytes that are not UTF-8.
std::wstring WideFromUtf8(const std::string& text);
/// A wide string as UTF-8. Throws std::invalid_argument for a value that is not a Unicode character.
std::string Utf8FromWide(const std::wstring& text);

/// Whether the window with the keyboard belongs to this process, asked of the X server. False
/// where there is none.
bool GameHasKeyboardFocus();

/// Whether the key or mouse button with this Windows virtual-key code is held, asked of the X
/// server (an XWayland one tells a program its keys only while an X window has the keyboard).
/// Letters and modifiers are found by the first keyboard layout, every other key by its place on a
/// US keyboard. The numpad's keys are the numpad's whatever Num Lock says.
bool KeyDown(int virtual_key);

/// Whether KeyDown knows which key this code is.
bool KeyIsKnown(int virtual_key);

/// Why no key can be read (no X server, for one), or empty when keys can. Connects to the X
/// server the first time any of these four is called.
std::string KeyboardProblem();

}  // namespace cameraunlock::os
