// The native Linux build's Win32 host (os/posix_host.h), config owner, watcher and file log, against
// real files. The keyboard needs an X server: scripts/test-posix-keyboard.sh runs posix_keyboard_tests.cpp.

#include "cameraunlock/os/win32.h"

#include <cameraunlock/config/checked_file_writer.h>
#include <cameraunlock/config/config_watcher.h>
#include <cameraunlock/config/defaults_location.h>
#include <cameraunlock/config/head_tracking_config_table.h>
#include <cameraunlock/logging/file_log.h>
#include <cameraunlock/os/module_paths.h>

#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace os = cameraunlock::os;
namespace cfg = cameraunlock::config;
using cameraunlock::CheckedWriteStatus;
using cameraunlock::HeadTrackingConfig;
using cfg::schema::Concept;

int g_checks = 0, g_failures = 0;

void Check(bool good, const std::string& name) {
    ++g_checks;
    if (good) return;
    ++g_failures;
    std::cout << "  [FAIL] " << name << "\n";
}

std::string ReadAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void Put(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

std::wstring Full(const std::wstring& path) {
    wchar_t buffer[512];
    const DWORD length = GetFullPathNameW(path.c_str(), 512, buffer, nullptr);
    return std::wstring(buffer, length);
}

void TestText() {
    const std::string utf8 = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x9A\x9A";
    const std::wstring wide = L"a\u00E9\u20AC\U0001F69A";
    Check(os::WideFromUtf8(utf8) == wide, "UTF-8 is read as one wchar_t a character");
    Check(os::Utf8FromWide(wide) == utf8, "and written back as it was");
    for (const char* bad : {"\xC0\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xE2\x82", "\x80", "\xFF"}) {
        bool threw = false;
        try {
            os::WideFromUtf8(bad);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Check(threw, "bytes that are not UTF-8 are refused");
        Check(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bad, -1, nullptr, 0) == 0, "and by MultiByteToWideChar where it is asked to");
    }
    wchar_t out[8];
    Check(MultiByteToWideChar(CP_UTF8, 0, "\xE2\x82x", 3, out, 8) == 2 && out[0] == 0xFFFD && out[1] == L'x',
          "a sequence cut short is one replacement character");
    Check(CompareStringOrdinal(L"\u00C9.INI", -1, L"\u00E9.ini", -1, TRUE) == CSTR_EQUAL, "case is ignored past ASCII");
    Check(CompareStringOrdinal(L"A", -1, L"a", -1, FALSE) == 1, "and compared where it is asked to be");
}

void TestPaths(const fs::path& root) {
    Check(Full(L"/a/./b//c/../d.ini") == L"/a/b/d.ini", "a full path has no . or ..");
    Check(Full(L"/../a/") == L"/a/", "nothing is above the root, and a last slash stays");
    Check(Full(L"x.ini") == root.wstring() + L"/x.ini", "a relative path is under the working folder");
    wchar_t small[4];
    Check(GetFullPathNameW(L"/abcd", 4, small, nullptr) == 6, "a buffer too small gives the size it takes");
    Check(os::HostExePath() == fs::read_symlink("/proc/self/exe").wstring(), "the program's own path");
    Check(os::SelfModulePath() == os::HostExePath(), "which is where core is linked here");
}

void TestFiles(const fs::path& root) {
    const std::wstring file = (root / "f.ini").wstring(), other = (root / "g.ini").wstring();
    Check(GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND,
          "a missing file is not found");
    Check(GetFileAttributesW((root / "no/f.ini").wstring().c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_PATH_NOT_FOUND,
          "nor is the path of one in a missing folder");
    Put(file, "one");
    Put(other, "two");
    Check(!MoveFileExW(file.c_str(), other.c_str(), 0) && GetLastError() == ERROR_ALREADY_EXISTS, "a move keeps an existing file");
    Check(ReadAll(other) == "two" && fs::exists(file), "and changes neither");
    chmod(fs::path(other).c_str(), 0640);
    Check(ReplaceFileW(other.c_str(), file.c_str(), nullptr, 0, nullptr, nullptr) != FALSE, "a replacement goes in");
    struct stat found {};
    stat(fs::path(other).c_str(), &found);
    Check(ReadAll(other) == "one" && !fs::exists(file) && (found.st_mode & 0777) == 0640, "with the replaced file's permissions");
    Check(CreateFileW(root.wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) == INVALID_HANDLE_VALUE &&
              GetLastError() == ERROR_ACCESS_DENIED,
          "a folder does not open as a file");
    Check(!CreateDirectoryW(root.wstring().c_str(), nullptr) && GetLastError() == ERROR_ALREADY_EXISTS, "a folder that is there is there");

    using cameraunlock::WriteFileChecked;
    const std::wstring made = (root / "made.ini").wstring();
    Check(WriteFileChecked(made, std::nullopt, "a").status == CheckedWriteStatus::Committed && ReadAll(made) == "a", "the checked writer creates");
    Check(WriteFileChecked(made, std::nullopt, "b").status == CheckedWriteStatus::TargetAppeared, "refuses a file that appeared");
    Check(WriteFileChecked(made, "x", "b").status == CheckedWriteStatus::TargetChanged, "refuses one that changed");
    Check(WriteFileChecked(made, "a", "b").status == CheckedWriteStatus::Committed && ReadAll(made) == "b", "and replaces");
    if (geteuid() != 0) {
        chmod(fs::path(made).c_str(), 0440);
        const cameraunlock::CheckedWriteResult refused = WriteFileChecked(made, "b", "c");
        Check(refused.status == CheckedWriteStatus::Failed && refused.error == ERROR_ACCESS_DENIED && ReadAll(made) == "b",
              "a read-only file is not replaced");
    }
    int left = 0;
    for (const auto& entry : fs::directory_iterator(root)) left += entry.path().extension() == ".tmp" ? 1 : 0;
    Check(left == 0, "no temporary is left");
}

void TestLog(const fs::path& root) {
    namespace log = cameraunlock::logging;
    const fs::path file = root / "game.log";
    Put(file, "before");
    log::Open(file.wstring());
    Check(log::IsOpen(), "the log opens");
    log::Line("hello %d", 7);
    log::Close();
    Check(ReadAll(file).find("] hello 7\r\n") != std::string::npos, "a line is written");
    Check(ReadAll(root / "game.prev.log") == "before", "and the last run's log is kept");
}

void TestDefaults() {
    setenv("HOME", "/home/j\xC3\xB6rg", 1);
    unsetenv("XDG_CONFIG_HOME");
    const cfg::detail::DefaultsProbe probe = cfg::detail::ProbeDefaults();
    Check(probe.platform == cfg::detail::DefaultsPlatform::kNative && probe.home == L"/home/j\u00F6rg" && probe.xdg_config_home.empty(),
          "Defaults.ini is looked for in the user's own config folder");
}

void TestWatcher(const fs::path& root) {
    const fs::path file = root / "watched.ini";
    cfg::ConfigOwnerOptions<HeadTrackingConfig> options;
    options.path = file.wstring();
    options.table = cfg::HeadTrackingConfigTable({Concept::UdpPort, Concept::WorldSpaceYaw});
    options.table.Select(Concept::WorldSpaceYaw).Writable();
    options.header.display_name = "Test";
    options.defaults = cfg::DefaultsFile::At((root / "missing/Defaults.ini").wstring());
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> lines;
    int port = 0, reads = 0;
    bool defaulted = false;
    cfg::ConfigWatcher<HeadTrackingConfig> watcher(std::move(options), [&](const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.push_back(line);
    });
    Check(watcher.Load().config.udp_port == 4242 && fs::exists(file), "the config owner makes the file");
    watcher.Start([&](cfg::ConfigReloadResult<HeadTrackingConfig> result) {
        std::lock_guard<std::mutex> lock(mutex);
        ++reads;
        if (result.config) port = result.config->udp_port, defaulted = defaulted || port == 4242;
        changed.notify_all();
    });
    const auto sees = [&](int wanted) {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(5), [&] { return port == wanted; });
    };
    std::string text = ReadAll(file);
    const auto with = [&](const std::string& value) {
        std::string next = text;
        const std::size_t at = next.find("\nUdpPort");
        next.replace(at, next.find('\n', at + 1) - at, "\nUdpPort = " + value + "\r");
        return next;
    };
    Check(text.find("\nUdpPort") != std::string::npos, "with its rows");
    // As the launcher writes it, then as an editor that writes in place does.
    Put(root / "watched.tmp", with("5001"));
    fs::rename(root / "watched.tmp", file);
    Check(sees(5001), "a file renamed over it is read");
    Put(file, with("5002"));
    Check(sees(5002), "so is one written in place");
    // An editor empties the file, then writes it.
    for (int i = 0; i < 20; ++i) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        out << with(std::to_string(5100 + i));
        out.close();
        Check(sees(5100 + i), "each save in place is read");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard<std::mutex> lock(mutex);
        Check(!defaulted, "and none as an empty file, which is every setting at its default");
        reads = 0;
    }
    Put(root / "unrelated.txt", "x");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard<std::mutex> lock(mutex);
        Check(reads == 0, "another file in the folder is not");
    }
    Check(watcher.Owner().Save([](HeadTrackingConfig& c) { c.world_space_yaw = false; }).status == cfg::ConfigSaveStatus::Saved,
          "a setting is saved");
    const std::string saved = ReadAll(file);
    fs::create_directory(root / "dotfiles");
    fs::rename(file, root / "dotfiles/real.ini");
    fs::create_symlink("dotfiles/real.ini", file);
    Check(watcher.Owner().Save([](HeadTrackingConfig& c) { c.world_space_yaw = true; }).status == cfg::ConfigSaveStatus::Saved &&
              fs::is_symlink(file) && ReadAll(root / "dotfiles/real.ini") != saved,
          "a save through a link changes the file it leads to");
    Put(file, "");
    Check(watcher.Owner().Save([](HeadTrackingConfig& c) { c.world_space_yaw = false; }).status != cfg::ConfigSaveStatus::Saved &&
              ReadAll(file).empty(),
          "a file another program has just emptied is not saved over");
    watcher.Stop();
    Check(!watcher.Running(), "and the watcher stops");
    for (const std::string& line : lines)
        if (line.find("stopped") != std::string::npos) Check(false, line);
    bool threw = false;
    try {
        cfg::detail::ConfigWatchThread().Start({(root / "absent").wstring()}, 50, [] { return false; }, [](const std::string&) {});
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Check(threw, "a folder that is not there cannot be watched");
}

}  // namespace

int main() {
    std::string made = (fs::temp_directory_path() / "cameraunlock-posix-XXXXXX").string();
    if (mkdtemp(made.data()) == nullptr) {
        std::cout << "no temporary folder\n";
        return 1;
    }
    const fs::path root = fs::canonical(made);
    fs::current_path(root);
    TestText();
    TestPaths(root);
    TestFiles(root);
    TestLog(root);
    TestDefaults();
    TestWatcher(root);
    fs::current_path("/");
    fs::remove_all(root);
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
