// SPDX-License-Identifier: MIT
// ConfigWatcher's thread on Linux, over inotify. config_watcher.cpp is the Windows one.
#include "cameraunlock/config/config_watcher.h"

#include "cameraunlock/os/win32.h"

#if defined(CAMERAUNLOCK_POSIX_HOST)

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <exception>
#include <system_error>
#include <thread>

namespace cameraunlock::config {

namespace {

std::int64_t Nanoseconds(const timespec& time) { return static_cast<std::int64_t>(time.tv_sec) * 1000000000 + time.tv_nsec; }

std::string ErrorText(int error) { return detail::OwnerErrorText(os::Win32ErrorOf(error)); }

std::runtime_error NotWatched(const std::string& what, int error) {
    return std::runtime_error("edits to the config are not watched, so an edit waits for the next start: " + what +
                              " failed with " + ErrorText(error));
}

}  // namespace

std::wstring ConfigFolderOf(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L'/');
    if (slash == std::wstring::npos) {
        throw std::invalid_argument("the config path " + detail::OwnerUtf8(path) + " has no folder in it");
    }
    return path.substr(0, slash);
}

ConfigFileStamp ReadConfigFileStamp(const std::wstring& path) {
    ConfigFolderOf(path);
    ConfigFileStamp stamp;
    struct stat found;
    if (stat(os::Utf8FromWide(path).c_str(), &found) != 0) {
        if (errno != ENOENT && errno != ENOTDIR) stamp.error = os::Win32ErrorOf(errno);
        return stamp;
    }
    stamp.present = true;
    stamp.id = static_cast<std::int64_t>(found.st_ino);
    stamp.write_time = Nanoseconds(found.st_mtim);
    stamp.change_time = Nanoseconds(found.st_ctim);
    stamp.size = found.st_size;
    return stamp;
}

namespace detail {

struct ConfigWatchThread::State {
    int changes = -1;
    int stop = -1;
    std::thread thread;

    ~State() {
        if (thread.joinable()) {
            const std::uint64_t one = 1;
            // An eventfd's write fails only when its counter is full, and this one is written once.
            [[maybe_unused]] const ssize_t put = write(stop, &one, sizeof one);
            thread.join();
        }
        if (changes >= 0) close(changes);
        if (stop >= 0) close(stop);
    }
};

namespace {

// Takes what inotify has to say, which the thread answers by looking at the files. False, with why
// logged, when a folder is no longer watched.
bool Drain(int changes, const std::function<void(const std::string&)>& log) {
    alignas(inotify_event) char buffer[4096];
    for (;;) {
        const ssize_t got = read(changes, buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && errno == EAGAIN) return true;
        if (got <= 0) {
            log("watching for edits stopped: reading the changes failed with " + ErrorText(errno));
            return false;
        }
        for (ssize_t at = 0; at < got;) {
            const auto* event = reinterpret_cast<const inotify_event*>(buffer + at);
            if ((event->mask & (IN_IGNORED | IN_MOVE_SELF)) != 0) {
                log("watching for edits stopped: a config folder was removed or renamed");
                return false;
            }
            at += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
        }
    }
}

void RunWatch(int changes, int stop, std::uint32_t retry_ms, const std::function<bool()>& step,
              const std::function<void(const std::string&)>& log) {
    int wait = 0;
    for (;;) {
        pollfd waits[] = {{stop, POLLIN, 0}, {changes, POLLIN, 0}};
        const int woke = poll(waits, 2, wait);
        if (woke < 0 && errno == EINTR) continue;
        if (woke < 0) {
            log("watching for edits stopped: the wait failed with " + ErrorText(errno));
            return;
        }
        if (waits[0].revents != 0) return;
        if (waits[1].revents != 0 && !Drain(changes, log)) return;
        try {
            wait = step() ? static_cast<int>(retry_ms) : -1;
        } catch (const std::exception& e) {
            log(std::string("watching for edits stopped: applying an edit threw: ") + e.what());
            return;
        } catch (...) {
            log("watching for edits stopped: applying an edit threw something that is not a std::exception");
            return;
        }
    }
}

}  // namespace

ConfigWatchThread::ConfigWatchThread() = default;
ConfigWatchThread::~ConfigWatchThread() = default;

void ConfigWatchThread::Start(const std::vector<std::wstring>& folders, std::uint32_t retry_ms, std::function<bool()> step,
                              std::function<void(const std::string&)> log) {
    if (state_) throw std::logic_error("ConfigWatchThread::Start while it runs");
    auto state = std::make_unique<State>();
    state->changes = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (state->changes < 0) throw NotWatched("inotify_init1", errno);
    for (const std::wstring& folder : folders) {
        // A path straight under / has an empty folder part.
        const std::string name = folder.empty() ? "/" : os::Utf8FromWide(folder);
        // Not IN_MODIFY or IN_CREATE: an editor that saves in place empties the file first, and an
        // empty file reads as every setting at its default. Its close says the new text is there.
        if (inotify_add_watch(state->changes, name.c_str(),
                              IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MOVE_SELF | IN_ONLYDIR) < 0)
            throw NotWatched("watching a config folder", errno);
    }
    state->stop = eventfd(0, EFD_CLOEXEC);
    if (state->stop < 0) throw NotWatched("making the watcher's stop event", errno);
    try {
        state->thread = std::thread([changes = state->changes, stop = state->stop, retry_ms, step = std::move(step),
                                     log = std::move(log)] { RunWatch(changes, stop, retry_ms, step, log); });
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("edits to the config are not watched, so an edit waits for the next start: "
                                             "the watcher's thread did not start (") +
                                 e.what() + ")");
    }
    state_ = std::move(state);
}

void ConfigWatchThread::Stop() {
    if (!state_) throw std::logic_error("ConfigWatchThread::Stop with no Start");
    state_.reset();
}

}  // namespace detail

}  // namespace cameraunlock::config

#endif  // CAMERAUNLOCK_POSIX_HOST
