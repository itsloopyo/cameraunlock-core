#include "cameraunlock/os/win32.h"

#if defined(CAMERAUNLOCK_POSIX_HOST)

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <locale.h>
#include <stdexcept>
#include <vector>

namespace {

constexpr DWORD kInvalidParameter = 87, kInvalidName = 123, kNoTranslation = 1113, kApplicationError = 0x20000000;
// 100 ns intervals from 1601 to 1970, which a FILETIME counts from.
constexpr std::uint64_t kFileTime1970 = 116444736000000000ULL;

thread_local DWORD t_last_error = 0;

BOOL Fail(DWORD error) {
    SetLastError(error);
    return FALSE;
}

BOOL FailErrno() { return Fail(cameraunlock::os::Win32ErrorOf(errno)); }

// A file handle is its descriptor plus one, so descriptor 0 is not a null handle.
HANDLE HandleOf(int fd) { return reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(fd) + 1); }
int DescriptorOf(HANDLE handle) { return static_cast<int>(reinterpret_cast<std::intptr_t>(handle)) - 1; }

// What FindFirstFileW gives: nothing is held open for one exact name.
char g_search;

void AppendUtf8(std::string& out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

// False when a value is not a Unicode character, which is written as U+FFFD.
bool Encode(const wchar_t* text, std::size_t length, std::string& out) {
    bool whole = true;
    for (std::size_t i = 0; i < length; ++i) {
        char32_t c = static_cast<char32_t>(text[i]);
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
            c = 0xFFFD;
            whole = false;
        }
        AppendUtf8(out, c);
    }
    return whole;
}

// False when bytes are not UTF-8. Each longest run that starts a character and does not finish it
// is one U+FFFD, as Windows writes it.
bool Decode(const char* text, std::size_t length, std::wstring& out) {
    bool whole = true;
    std::size_t i = 0;
    while (i < length) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        if (lead < 0x80) {
            out.push_back(static_cast<wchar_t>(lead));
            continue;
        }
        int more = 0;
        unsigned char least = 0x80, most = 0xBF;
        char32_t c = 0;
        if (lead >= 0xC2 && lead <= 0xDF) {
            more = 1;
            c = lead & 0x1F;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            more = 2;
            c = lead & 0x0F;
            if (lead == 0xE0) least = 0xA0;
            if (lead == 0xED) most = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            more = 3;
            c = lead & 0x07;
            if (lead == 0xF0) least = 0x90;
            if (lead == 0xF4) most = 0x8F;
        }
        bool good = more > 0;
        for (; good && more > 0; --more) {
            const unsigned char next = i < length ? static_cast<unsigned char>(text[i]) : 0;
            if (next < least || next > most) {
                good = false;
                break;
            }
            c = (c << 6) | (next & 0x3F);
            least = 0x80;
            most = 0xBF;
            ++i;
        }
        out.push_back(static_cast<wchar_t>(good ? c : 0xFFFD));
        whole = whole && good;
    }
    return whole;
}

// The path's bytes. False, with the error set, for a value no file name can hold.
bool PathBytes(LPCWSTR path, std::string& out) {
    if (path == nullptr || *path == L'\0') return Fail(ERROR_PATH_NOT_FOUND);
    if (!Encode(path, std::wcslen(path), out)) return Fail(kInvalidName);
    return true;
}

std::string FolderOf(const std::string& path) {
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

bool IsFolder(const std::string& path) {
    struct stat found;
    return stat(path.c_str(), &found) == 0 && S_ISDIR(found.st_mode);
}

// ENOENT is a missing file where its folder is there, and a missing path where it is not.
BOOL FailAt(const std::string& path) {
    const int error = errno;
    if (error == ENOENT && !IsFolder(FolderOf(path))) return Fail(ERROR_PATH_NOT_FOUND);
    errno = error;
    return FailErrno();
}

FILETIME FileTimeOf(const timespec& time) {
    const std::uint64_t ticks = kFileTime1970 + static_cast<std::uint64_t>(time.tv_sec) * 10000000ULL +
                                static_cast<std::uint64_t>(time.tv_nsec) / 100;
    return {static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
}

DWORD AttributesOf(const struct stat& found, bool writable) {
    if (S_ISDIR(found.st_mode)) return FILE_ATTRIBUTE_DIRECTORY;
    return writable ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_READONLY;
}

// A file this user may not write, which Windows will not rename another over. Linux would, since a
// rename asks only the folder.
bool IsReadOnlyFile(const std::string& path) {
    struct stat found;
    return stat(path.c_str(), &found) == 0 && S_ISREG(found.st_mode) && access(path.c_str(), W_OK) != 0;
}

// WIN32_FILE_ATTRIBUTE_DATA and WIN32_FIND_DATAW start with the same members.
template <class Data>
void FillAttributes(const std::string& path, const struct stat& found, Data& data) {
    data.dwFileAttributes = AttributesOf(found, access(path.c_str(), W_OK) == 0);
    data.ftCreationTime = FileTimeOf(found.st_ctim);
    data.ftLastAccessTime = FileTimeOf(found.st_atim);
    data.ftLastWriteTime = FileTimeOf(found.st_mtim);
    data.nFileSizeHigh = static_cast<DWORD>(static_cast<std::uint64_t>(found.st_size) >> 32);
    data.nFileSizeLow = static_cast<DWORD>(found.st_size);
}

bool IsUtf8CodePage(UINT code_page) { return code_page == CP_ACP || code_page == CP_UTF8; }

}  // namespace

DWORD GetLastError() { return t_last_error; }
void SetLastError(DWORD error) { t_last_error = error; }

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD, SECURITY_ATTRIBUTES* security, DWORD disposition, DWORD flags,
                   HANDLE template_file) {
    const bool reads = (access & GENERIC_READ) != 0, writes = (access & GENERIC_WRITE) != 0;
    int mode = reads && writes ? O_RDWR : writes ? O_WRONLY : O_RDONLY;
    if (disposition == CREATE_NEW) mode |= O_CREAT | O_EXCL;
    else if (disposition == CREATE_ALWAYS) mode |= O_CREAT | O_TRUNC;
    else if (disposition != OPEN_EXISTING) mode = -1;
    if (mode < 0 || (!reads && !writes) || security != nullptr || template_file != nullptr || flags != FILE_ATTRIBUTE_NORMAL) {
        Fail(kInvalidParameter);
        return INVALID_HANDLE_VALUE;
    }
    std::string name;
    if (!PathBytes(path, name)) return INVALID_HANDLE_VALUE;
    const bool existed = disposition == CREATE_ALWAYS && ::access(name.c_str(), F_OK) == 0;
    const int fd = open(name.c_str(), mode | O_CLOEXEC, 0666);
    if (fd < 0) {
        FailAt(name);
        return INVALID_HANDLE_VALUE;
    }
    // Windows opens no folder this way, where Linux opens one to read.
    struct stat found;
    if (fstat(fd, &found) == 0 && S_ISDIR(found.st_mode)) {
        close(fd);
        Fail(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    if (disposition == CREATE_ALWAYS) SetLastError(existed ? ERROR_ALREADY_EXISTS : 0);
    return HandleOf(fd);
}

BOOL ReadFile(HANDLE file, LPVOID buffer, DWORD to_read, DWORD* read_out, void*) {
    if (read_out) *read_out = 0;
    ssize_t got;
    do got = read(DescriptorOf(file), buffer, to_read);
    while (got < 0 && errno == EINTR);
    if (got < 0) return FailErrno();
    if (read_out) *read_out = static_cast<DWORD>(got);
    return TRUE;
}

BOOL WriteFile(HANDLE file, LPCVOID buffer, DWORD to_write, DWORD* written, void*) {
    const auto* bytes = static_cast<const char*>(buffer);
    DWORD done = 0;
    if (written) *written = 0;
    while (done < to_write) {
        const ssize_t put = write(DescriptorOf(file), bytes + done, to_write - done);
        if (put < 0 && errno == EINTR) continue;
        if (put < 0) return FailErrno();
        done += static_cast<DWORD>(put);
        if (written) *written = done;
    }
    return TRUE;
}

BOOL SetFilePointerEx(HANDLE file, LARGE_INTEGER distance, LARGE_INTEGER* position, DWORD method) {
    // FILE_BEGIN, FILE_CURRENT and FILE_END have SEEK_SET's, SEEK_CUR's and SEEK_END's values.
    const off_t at = lseek(DescriptorOf(file), static_cast<off_t>(distance.QuadPart), static_cast<int>(method));
    if (at < 0) return FailErrno();
    if (position) position->QuadPart = at;
    return TRUE;
}

BOOL FlushFileBuffers(HANDLE file) { return fsync(DescriptorOf(file)) == 0 ? TRUE : FailErrno(); }

// EINTR has closed the descriptor all the same on Linux.
BOOL CloseHandle(HANDLE handle) { return close(DescriptorOf(handle)) == 0 || errno == EINTR ? TRUE : FailErrno(); }

BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION* information) {
    struct stat found;
    if (fstat(DescriptorOf(file), &found) != 0) return FailErrno();
    *information = {};
    information->dwFileAttributes = AttributesOf(found, true);
    information->ftCreationTime = FileTimeOf(found.st_ctim);
    information->ftLastAccessTime = FileTimeOf(found.st_atim);
    information->ftLastWriteTime = FileTimeOf(found.st_mtim);
    information->dwVolumeSerialNumber = static_cast<DWORD>(found.st_dev);
    information->nFileSizeHigh = static_cast<DWORD>(static_cast<std::uint64_t>(found.st_size) >> 32);
    information->nFileSizeLow = static_cast<DWORD>(found.st_size);
    information->nNumberOfLinks = static_cast<DWORD>(found.st_nlink);
    information->nFileIndexHigh = static_cast<DWORD>(static_cast<std::uint64_t>(found.st_ino) >> 32);
    information->nFileIndexLow = static_cast<DWORD>(found.st_ino);
    return TRUE;
}

DWORD GetFileAttributesW(LPCWSTR path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    return GetFileAttributesExW(path, GetFileExInfoStandard, &data) ? data.dwFileAttributes : INVALID_FILE_ATTRIBUTES;
}

BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS, LPVOID information) {
    std::string name;
    if (!PathBytes(path, name)) return FALSE;
    struct stat found;
    if (stat(name.c_str(), &found) != 0) return FailAt(name);
    FillAttributes(name, found, *static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(information));
    return TRUE;
}

HANDLE FindFirstFileW(LPCWSTR path, WIN32_FIND_DATAW* found) {
    std::string name;
    if (!PathBytes(path, name)) return INVALID_HANDLE_VALUE;
    const std::wstring wide(path);
    const std::wstring file = wide.substr(wide.find_last_of(L'/') + 1);
    if (file.find_first_of(L"*?") != std::wstring::npos || file.size() >= MAX_PATH) {
        Fail(kInvalidParameter);
        return INVALID_HANDLE_VALUE;
    }
    struct stat status;
    if (stat(name.c_str(), &status) != 0) {
        FailAt(name);
        return INVALID_HANDLE_VALUE;
    }
    *found = {};
    FillAttributes(name, status, *found);
    std::copy(file.begin(), file.end(), found->cFileName);
    return &g_search;
}

BOOL FindClose(HANDLE) { return TRUE; }

DWORD GetFullPathNameW(LPCWSTR path, DWORD length, LPWSTR buffer, LPWSTR* file_part) {
    std::string name;
    if (!PathBytes(path, name)) return 0;
    std::wstring given(path);
    if (given[0] != L'/') {
        std::vector<char> here(PATH_MAX);
        if (getcwd(here.data(), here.size()) == nullptr) return static_cast<DWORD>(FailErrno());
        std::wstring folder;
        if (!Decode(here.data(), std::strlen(here.data()), folder)) return static_cast<DWORD>(Fail(kInvalidName));
        given = folder + L"/" + given;
    }
    // As Windows: . and .. are taken out without looking at the disk, and a slash at the end stays.
    std::vector<std::wstring> parts;
    for (std::size_t at = 0; at < given.size();) {
        std::size_t end = given.find(L'/', at);
        if (end == std::wstring::npos) end = given.size();
        const std::wstring part = given.substr(at, end - at);
        if (part == L"..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != L".") {
            parts.push_back(part);
        }
        at = end + 1;
    }
    std::wstring full;
    for (const std::wstring& part : parts) full += L"/" + part;
    if (full.empty() || given.back() == L'/') full += L"/";
    if (length <= full.size()) return static_cast<DWORD>(full.size() + 1);
    std::copy(full.c_str(), full.c_str() + full.size() + 1, buffer);
    if (file_part) *file_part = full.back() == L'/' ? nullptr : buffer + full.find_last_of(L'/') + 1;
    return static_cast<DWORD>(full.size());
}

// The replacement takes the replaced file's name in one rename, and its permissions first, as
// Windows carries the attributes over. They are set only where they differ, so a file system with
// fixed permissions (FAT, exFAT) is not asked to change them. A link keeps leading to its file, which
// is the one replaced.
BOOL ReplaceFileW(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID, LPVOID) {
    if (backup != nullptr || flags != 0) return Fail(kInvalidParameter);
    std::string to, from;
    if (!PathBytes(replaced, to) || !PathBytes(replacement, from)) return FALSE;
    struct stat old_file, new_file;
    if (stat(to.c_str(), &old_file) != 0) return FailAt(to);
    if (IsReadOnlyFile(to)) return Fail(ERROR_ACCESS_DENIED);
    if (stat(from.c_str(), &new_file) != 0) return FailAt(from);
    char target[PATH_MAX];
    if (realpath(to.c_str(), target) == nullptr) return FailErrno();
    const mode_t mode = old_file.st_mode & 07777;
    if (mode != (new_file.st_mode & 07777) && chmod(from.c_str(), mode) != 0) return FailErrno();
    return rename(from.c_str(), target) == 0 ? TRUE : FailAt(from);
}

BOOL MoveFileExW(LPCWSTR existing, LPCWSTR replacement, DWORD flags) {
    if ((flags & ~static_cast<DWORD>(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) != 0) return Fail(kInvalidParameter);
    std::string from, to;
    if (!PathBytes(existing, from) || !PathBytes(replacement, to)) return FALSE;
    if (access(from.c_str(), F_OK) != 0) return FailAt(from);
    if (!IsFolder(FolderOf(to))) return Fail(ERROR_PATH_NOT_FOUND);
    if ((flags & MOVEFILE_REPLACE_EXISTING) != 0) {
        if (IsReadOnlyFile(to)) return Fail(ERROR_ACCESS_DENIED);
        if (rename(from.c_str(), to.c_str()) != 0) return FailErrno();
    } else {
        // Refuses an existing name in the step that makes it, which the checked writer counts on: a
        // rename after a look would replace a file made between the two. By number, as glibc has had
        // the function only since 2.28. A file system that cannot do it (EINVAL) may have hard links.
        constexpr unsigned kNoReplace = 1;
        if (syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), kNoReplace) != 0) {
            if (errno == EEXIST) return Fail(ERROR_ALREADY_EXISTS);
            if (errno != EINVAL && errno != ENOSYS) return FailErrno();
            if (link(from.c_str(), to.c_str()) != 0) return errno == EEXIST ? Fail(ERROR_ALREADY_EXISTS) : FailErrno();
            if (unlink(from.c_str()) != 0) return FailErrno();
        }
    }
    if ((flags & MOVEFILE_WRITE_THROUGH) != 0) {
        // The file has its name by now, so a folder that cannot be flushed (one that may not be read,
        // or a file system that refuses) does not make this a failed move.
        const int folder = open(FolderOf(to).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (folder >= 0) {
            fsync(folder);
            close(folder);
        }
    }
    return TRUE;
}

BOOL DeleteFileW(LPCWSTR path) {
    std::string name;
    if (!PathBytes(path, name)) return FALSE;
    if (IsFolder(name)) return Fail(ERROR_ACCESS_DENIED);
    return unlink(name.c_str()) == 0 ? TRUE : FailAt(name);
}

BOOL CreateDirectoryW(LPCWSTR path, SECURITY_ATTRIBUTES*) {
    std::string name;
    if (!PathBytes(path, name)) return FALSE;
    while (name.size() > 1 && name.back() == '/') name.pop_back();
    if (mkdir(name.c_str(), 0777) == 0) return TRUE;
    if (errno == EEXIST) return Fail(ERROR_ALREADY_EXISTS);
    if (errno == ENOENT) return Fail(ERROR_PATH_NOT_FOUND);
    return FailErrno();
}

UINT GetACP() { return CP_UTF8; }

int MultiByteToWideChar(UINT code_page, DWORD flags, LPCSTR text, int length, LPWSTR wide, int wide_length) {
    if (!IsUtf8CodePage(code_page) || length == 0) return Fail(kInvalidParameter);
    std::wstring out;
    const std::size_t bytes = length < 0 ? std::strlen(text) + 1 : static_cast<std::size_t>(length);
    if (!Decode(text, bytes, out) && (flags & MB_ERR_INVALID_CHARS) != 0) return Fail(kNoTranslation);
    if (wide_length == 0) return static_cast<int>(out.size());
    if (static_cast<std::size_t>(wide_length) < out.size()) return Fail(ERROR_INSUFFICIENT_BUFFER);
    std::copy(out.begin(), out.end(), wide);
    return static_cast<int>(out.size());
}

int WideCharToMultiByte(UINT code_page, DWORD flags, LPCWSTR wide, int wide_length, LPSTR text, int length,
                        LPCSTR default_char, BOOL* used_default) {
    if (!IsUtf8CodePage(code_page) || flags != 0 || default_char != nullptr || used_default != nullptr || wide_length == 0)
        return Fail(kInvalidParameter);
    std::string out;
    Encode(wide, wide_length < 0 ? std::wcslen(wide) + 1 : static_cast<std::size_t>(wide_length), out);
    if (length == 0) return static_cast<int>(out.size());
    if (static_cast<std::size_t>(length) < out.size()) return Fail(ERROR_INSUFFICIENT_BUFFER);
    std::copy(out.begin(), out.end(), text);
    return static_cast<int>(out.size());
}

int CompareStringOrdinal(LPCWSTR first, int first_length, LPCWSTR second, int second_length, BOOL ignore_case) {
    // A locale of our own: the host program's is its business, and "C" upper-cases ASCII alone.
    static const locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
    const auto upper = [](wchar_t c) {
        if (locale != nullptr) return static_cast<wchar_t>(towupper_l(static_cast<wint_t>(c), locale));
        return c >= L'a' && c <= L'z' ? static_cast<wchar_t>(c - 32) : c;
    };
    const std::size_t a = first_length < 0 ? std::wcslen(first) : static_cast<std::size_t>(first_length);
    const std::size_t b = second_length < 0 ? std::wcslen(second) : static_cast<std::size_t>(second_length);
    for (std::size_t i = 0; i < (std::min)(a, b); ++i) {
        const wchar_t x = ignore_case ? upper(first[i]) : first[i], y = ignore_case ? upper(second[i]) : second[i];
        if (x != y) return x < y ? 1 : 3;
    }
    return a == b ? CSTR_EQUAL : a < b ? 1 : 3;
}

DWORD FormatMessageW(DWORD flags, LPCVOID source, DWORD message, DWORD, LPWSTR buffer, DWORD, void*) {
    if ((flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) == 0 || (flags & FORMAT_MESSAGE_FROM_SYSTEM) == 0 || source != nullptr)
        return static_cast<DWORD>(Fail(kInvalidParameter));
    int error = 0;
    switch (message) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND: error = ENOENT; break;
        case ERROR_ACCESS_DENIED: error = EACCES; break;
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS: error = EEXIST; break;
        case ERROR_NOT_ENOUGH_MEMORY: error = ENOMEM; break;
        case ERROR_WRITE_FAULT: error = EIO; break;
        case kInvalidParameter:
        case kInvalidName: error = EINVAL; break;
        case kNoTranslation: error = EILSEQ; break;
        default:
            if ((message & kApplicationError) == 0) return 0;
            error = static_cast<int>(message & ~kApplicationError);
    }
    // glibc's strerror_r and the POSIX one differ in what they return; the locale form has one shape.
    static const locale_t locale = newlocale(LC_ALL_MASK, "C", nullptr);
    std::wstring wide;
    const char* text = strerror_l(error, locale);
    Decode(text, std::strlen(text), wide);
    auto* out = static_cast<wchar_t*>(std::malloc((wide.size() + 1) * sizeof(wchar_t)));
    if (out == nullptr) return static_cast<DWORD>(Fail(ERROR_NOT_ENOUGH_MEMORY));
    std::copy(wide.c_str(), wide.c_str() + wide.size() + 1, out);
    *reinterpret_cast<LPWSTR*>(buffer) = out;
    return static_cast<DWORD>(wide.size());
}

HLOCAL LocalFree(HLOCAL memory) {
    std::free(memory);
    return nullptr;
}

void GetLocalTime(SYSTEMTIME* time) {
    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    tm local;
    localtime_r(&now.tv_sec, &local);
    time->wYear = static_cast<WORD>(local.tm_year + 1900);
    time->wMonth = static_cast<WORD>(local.tm_mon + 1);
    time->wDayOfWeek = static_cast<WORD>(local.tm_wday);
    time->wDay = static_cast<WORD>(local.tm_mday);
    time->wHour = static_cast<WORD>(local.tm_hour);
    time->wMinute = static_cast<WORD>(local.tm_min);
    time->wSecond = static_cast<WORD>(local.tm_sec);
    time->wMilliseconds = static_cast<WORD>(now.tv_nsec / 1000000);
}

void Sleep(DWORD milliseconds) {
    timespec left{static_cast<time_t>(milliseconds / 1000), static_cast<long>(milliseconds % 1000) * 1000000};
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {
    }
}

BOOL QueryPerformanceCounter(LARGE_INTEGER* count) {
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    count->QuadPart = static_cast<LONGLONG>(now.tv_sec) * 1000000000 + now.tv_nsec;
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency) {
    frequency->QuadPart = 1000000000;
    return TRUE;
}

short GetAsyncKeyState(int key) { return cameraunlock::os::KeyDown(key) ? static_cast<short>(0x8000) : short{0}; }

namespace cameraunlock::os {

DWORD Win32ErrorOf(int posix_error) {
    switch (posix_error) {
        case 0: return 0;
        case ENOENT: return ERROR_FILE_NOT_FOUND;
        case ENOTDIR: return ERROR_PATH_NOT_FOUND;
        case EACCES:
        case EPERM:
        case EISDIR: return ERROR_ACCESS_DENIED;
        case EEXIST: return ERROR_FILE_EXISTS;
        case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
        default: return kApplicationError | static_cast<DWORD>(posix_error);
    }
}

std::wstring WideFromUtf8(const std::string& text) {
    std::wstring wide;
    if (!Decode(text.data(), text.size(), wide)) throw std::invalid_argument("text that is not UTF-8");
    return wide;
}

std::string Utf8FromWide(const std::wstring& text) {
    std::string bytes;
    if (!Encode(text.data(), text.size(), bytes)) throw std::invalid_argument("text with a value that is not a Unicode character");
    return bytes;
}

}  // namespace cameraunlock::os

#endif  // CAMERAUNLOCK_POSIX_HOST
