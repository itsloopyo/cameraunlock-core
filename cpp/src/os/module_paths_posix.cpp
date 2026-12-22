#include <cameraunlock/os/module_paths.h>

#include "cameraunlock/os/win32.h"

#if defined(CAMERAUNLOCK_POSIX_HOST)

#include <limits.h>
#include <unistd.h>

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace cameraunlock::os {

namespace {

void SelfAnchor() {}

// Empty for a path that is not UTF-8. The kernel marks a file replaced since it was loaded.
std::wstring Path(std::string bytes) {
    constexpr std::string_view kDeleted = " (deleted)";
    if (bytes.size() > kDeleted.size() && bytes.compare(bytes.size() - kDeleted.size(), kDeleted.size(), kDeleted) == 0)
        bytes.resize(bytes.size() - kDeleted.size());
    try {
        return WideFromUtf8(bytes);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::wstring Folder(const std::wstring& path) {
    std::wstring folder;
    return DirectoryOf(path, folder) ? folder : std::wstring();
}

}  // namespace

bool DirectoryOf(const std::wstring& module_path, std::wstring& directory) {
    const std::size_t separator = module_path.find_last_of(L'/');
    if (separator == std::wstring::npos) return false;
    directory = module_path.substr(0, separator);
    return true;
}

std::wstring SelfModulePath() {
    // Not dladdr: it gives the name the library was asked for by, which may be relative to a folder
    // the program has left since. Each line here is `start-end access offset device inode path`.
    const auto self = reinterpret_cast<std::uintptr_t>(&SelfAnchor);
    std::ifstream maps("/proc/self/maps");
    for (std::string line; std::getline(maps, line);) {
        std::uintptr_t start = 0, end = 0;
        if (std::sscanf(line.c_str(), "%" SCNxPTR "-%" SCNxPTR, &start, &end) != 2 || self < start || self >= end) continue;
        const std::size_t path = line.find('/');
        return path == std::string::npos ? std::wstring() : Path(line.substr(path));
    }
    return {};
}

std::wstring HostExePath() {
    char path[PATH_MAX];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof path);
    if (length <= 0 || static_cast<std::size_t>(length) == sizeof path) return {};
    return Path(std::string(path, static_cast<std::size_t>(length)));
}

std::wstring SelfModuleDirectory() { return Folder(SelfModulePath()); }

std::wstring HostExeDirectory() { return Folder(HostExePath()); }

}  // namespace cameraunlock::os

#endif  // CAMERAUNLOCK_POSIX_HOST
