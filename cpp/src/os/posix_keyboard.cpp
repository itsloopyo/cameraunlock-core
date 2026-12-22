#include "cameraunlock/os/win32.h"

#if defined(CAMERAUNLOCK_POSIX_HOST)

#include <dlfcn.h>
#include <sys/uio.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// The keyboard through an X connection of our own, over libxcb: Xlib reports a failed request (a
// window closed between two questions) to one handler the whole process shares, whose default ends
// the program. xcb gives each failure to whoever asked. The library is opened by name, as a build
// needs no X headers and a program without X still starts, and requests are written out here by
// the X11 protocol, the X-Resource extension 1.2 and the X Input extension 2.0.
namespace cameraunlock::os {
namespace {

struct ProtocolRequest {
    std::size_t count;
    void* extension;
    std::uint8_t opcode;
    std::uint8_t is_void;
};

struct Xcb {
    void* (*connect)(const char*, int*) = nullptr;
    int (*has_error)(void*) = nullptr;
    const std::uint8_t* (*get_setup)(void*) = nullptr;
    unsigned (*send_request)(void*, int, iovec*, const ProtocolRequest*) = nullptr;
    void* (*wait_for_reply)(void*, unsigned, void**) = nullptr;
    void* (*poll_for_event)(void*) = nullptr;
};

constexpr int kChecked = 1;
constexpr std::uint8_t kGetInputFocus = 43, kQueryKeymap = 44, kQueryExtension = 98, kGetKeyboardMapping = 101;
constexpr std::uint8_t kResQueryVersion = 0, kResQueryClientIds = 4, kInputQueryPointer = 40, kInputQueryVersion = 47;
constexpr std::uint8_t kMappingNotify = 34;
constexpr std::uint32_t kLocalClientPid = 2;
constexpr std::uint16_t kMasterPointer = 2;
constexpr std::size_t kReplyHead = 32;
// One poll of the hotkeys asks after several keys; they are answered from one look.
constexpr auto kLookLasts = std::chrono::milliseconds(2);
// Linux's own key codes, which an X server's keycodes are 8 above.
constexpr int kEvdevToX = 8;

using Bytes = std::vector<std::uint8_t>;

std::uint16_t U16(const Bytes& b, std::size_t at) {
    std::uint16_t v;
    std::memcpy(&v, b.data() + at, sizeof v);
    return v;
}
std::uint32_t U32(const Bytes& b, std::size_t at) {
    std::uint32_t v;
    std::memcpy(&v, b.data() + at, sizeof v);
    return v;
}

struct Place {
    int virtual_key;
    int evdev;
};

constexpr Place kPlaces[] = {
    {0x08, 14},  {0x09, 15},  {0x0D, 28},  {0x0D, 96},  {0x13, 119}, {0x14, 58},  {0x1B, 1},   {0x20, 57},
    {0x21, 104}, {0x22, 109}, {0x23, 107}, {0x24, 102}, {0x25, 105}, {0x26, 103}, {0x27, 106}, {0x28, 108},
    {0x2C, 99},  {0x2D, 110}, {0x2E, 111}, {0x30, 11},  {0x31, 2},   {0x32, 3},   {0x33, 4},   {0x34, 5},
    {0x35, 6},   {0x36, 7},   {0x37, 8},   {0x38, 9},   {0x39, 10},  {0x41, 30},  {0x42, 48},  {0x43, 46},
    {0x44, 32},  {0x45, 18},  {0x46, 33},  {0x47, 34},  {0x48, 35},  {0x49, 23},  {0x4A, 36},  {0x4B, 37},
    {0x4C, 38},  {0x4D, 50},  {0x4E, 49},  {0x4F, 24},  {0x50, 25},  {0x51, 16},  {0x52, 19},  {0x53, 31},
    {0x54, 20},  {0x55, 22},  {0x56, 47},  {0x57, 17},  {0x58, 45},  {0x59, 21},  {0x5A, 44},  {0x5B, 125},
    {0x5C, 126}, {0x5D, 127}, {0x60, 82},  {0x61, 79},  {0x62, 80},  {0x63, 81},  {0x64, 75},  {0x65, 76},
    {0x66, 77},  {0x67, 71},  {0x68, 72},  {0x69, 73},  {0x6A, 55},  {0x6B, 78},  {0x6D, 74},  {0x6E, 83},
    {0x6F, 98},  {0x70, 59},  {0x71, 60},  {0x72, 61},  {0x73, 62},  {0x74, 63},  {0x75, 64},  {0x76, 65},
    {0x77, 66},  {0x78, 67},  {0x79, 68},  {0x7A, 87},  {0x7B, 88},  {0x7C, 183}, {0x7D, 184}, {0x7E, 185},
    {0x7F, 186}, {0x80, 187}, {0x81, 188}, {0x82, 189}, {0x83, 190}, {0x84, 191}, {0x85, 192}, {0x86, 193},
    {0x87, 194}, {0x90, 69},  {0x91, 70},  {0xA0, 42},  {0xA1, 54},  {0xA2, 29},  {0xA3, 97},  {0xA4, 56},
    {0xA5, 100}, {0xAD, 113}, {0xAE, 114}, {0xAF, 115}, {0xB0, 163}, {0xB1, 165}, {0xB2, 166}, {0xB3, 164},
    {0xBA, 39},  {0xBB, 13},  {0xBC, 51},  {0xBD, 12},  {0xBE, 52},  {0xBF, 53},  {0xC0, 41},  {0xDB, 26},
    {0xDC, 43},  {0xDD, 27},  {0xDE, 40},  {0xE2, 86},
};

// The X button a mouse button's virtual-key code is, or 0.
int ButtonOf(int virtual_key) {
    switch (virtual_key) {
        case 0x01: return 1;
        case 0x02: return 3;
        case 0x04: return 2;
        case 0x05: return 8;
        case 0x06: return 9;
        default: return 0;
    }
}

// The keysym a letter or a modifier has in a layout, or 0 for a key found by its place.
std::uint32_t SymbolOf(int virtual_key) {
    if (virtual_key >= 'A' && virtual_key <= 'Z') return static_cast<std::uint32_t>(virtual_key - 'A' + 'a');
    switch (virtual_key) {
        case 0xA0: return 0xFFE1;
        case 0xA1: return 0xFFE2;
        case 0xA2: return 0xFFE3;
        case 0xA3: return 0xFFE4;
        case 0xA4: return 0xFFE9;
        case 0xA5: return 0xFFEA;
        default: return 0;
    }
}

class Keyboard {
public:
    std::string Problem() {
        std::lock_guard<std::mutex> lock(mutex_);
        return Ready() ? std::string() : problem_;
    }

    bool Focused() {
        std::lock_guard<std::mutex> lock(mutex_);
        Bytes reply;
        if (!Ready() || !Ask({kGetInputFocus, 0, 0, 0}, 32, reply)) return false;
        const std::uint32_t window = U32(reply, 8);
        if (window != asked_window_) {
            asked_window_ = window;
            // 0 is no window and 1 is whichever the pointer is over.
            window_is_ours_ = window > 1 && ProcessOf(window) == own_process_;
        }
        return window_is_ours_;
    }

    bool Down(int virtual_key) {
        // Either side's.
        if (virtual_key >= 0x10 && virtual_key <= 0x12) {
            const int left = 0xA0 + 2 * (virtual_key - 0x10);
            return Down(left) || Down(left + 1);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (!Ready()) return false;
        Look();
        if (const int button = ButtonOf(virtual_key)) return Bit(buttons_, button);
        for (const int code : codes_[static_cast<std::size_t>(virtual_key & 0xFF)])
            if (Bit(keys_, code)) return true;
        return false;
    }

private:
    static bool Bit(const Bytes& bits, int at) {
        const auto byte = static_cast<std::size_t>(at / 8);
        return byte < bits.size() && (bits[byte] >> (at % 8) & 1) != 0;
    }

    bool Fail(const std::string& why) {
        problem_ = why;
        return false;
    }

    bool Ready() {
        if (!started_) {
            started_ = true;
            ready_ = Start();
        }
        if (ready_ && xcb_.has_error(connection_) != 0) ready_ = Fail("the connection to the X server was lost");
        return ready_;
    }

    template <class F>
    bool Find(void* library, F& function, const char* name) {
        function = reinterpret_cast<F>(dlsym(library, name));
        return function != nullptr || Fail(std::string("libxcb.so.1 has no ") + name);
    }

    bool Start() {
        void* library = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return Fail("libxcb.so.1 did not load");
        if (!Find(library, xcb_.connect, "xcb_connect") || !Find(library, xcb_.has_error, "xcb_connection_has_error") ||
            !Find(library, xcb_.get_setup, "xcb_get_setup") || !Find(library, xcb_.send_request, "xcb_send_request") ||
            !Find(library, xcb_.wait_for_reply, "xcb_wait_for_reply") ||
            !Find(library, xcb_.poll_for_event, "xcb_poll_for_event"))
            return false;
        connection_ = xcb_.connect(nullptr, nullptr);
        if (xcb_.has_error(connection_) != 0) return Fail("no X server answered");
        const std::uint8_t* setup = xcb_.get_setup(connection_);
        std::uint32_t own_resource;
        std::uint16_t vendor;
        std::memcpy(&own_resource, setup + 12, sizeof own_resource);
        std::memcpy(&vendor, setup + 24, sizeof vendor);
        // The first screen follows the vendor's name, padded to 4, and 8 bytes a pixmap format.
        std::memcpy(&root_, setup + 40 + (vendor + 3u) / 4 * 4 + 8u * setup[29], sizeof root_);
        least_code_ = setup[34];
        most_code_ = setup[35];
        if (!ReadLayout()) return Fail("the X server gave no keyboard layout");

        resources_ = Extension("X-Resource");
        Bytes reply;
        if (resources_ == 0 || !Ask({resources_, kResQueryVersion, 0, 0, 1, 2, 0, 0}, 12, reply) ||
            U16(reply, 8) != 1 || U16(reply, 10) < 2)
            return Fail("the X server has no X-Resource 1.2, which says whose window has the keyboard");
        // Our own process as the server numbers it, which a sandbox's own numbering may not match.
        own_process_ = ProcessOf(own_resource);
        if (own_process_ == 0) return Fail("the X server does not say which process this is");

        // Without it, mouse buttons are never held.
        input_ = Extension("XInputExtension");
        if (input_ != 0 && !Ask({input_, kInputQueryVersion, 0, 0, 2, 0, 0, 0}, 12, reply)) input_ = 0;
        return true;
    }

    // Sends one request, its length filled in by xcb, and takes its reply. False for an error and
    // for a reply shorter than `least`.
    bool Ask(Bytes request, std::size_t least, Bytes& reply) {
        // xcb writes into the two entries before the ones it is given.
        std::array<iovec, 3> parts{};
        parts[2] = {request.data(), request.size()};
        const ProtocolRequest protocol{1, nullptr, request[0], 0};
        const unsigned sequence = xcb_.send_request(connection_, kChecked, &parts[2], &protocol);
        void* error = nullptr;
        const std::unique_ptr<void, decltype(&std::free)> got(xcb_.wait_for_reply(connection_, sequence, &error), &std::free);
        std::free(error);
        if (!got) return false;
        const auto* bytes = static_cast<const std::uint8_t*>(got.get());
        std::uint32_t more;
        std::memcpy(&more, bytes + 4, sizeof more);
        reply.assign(bytes, bytes + kReplyHead + std::size_t{more} * 4);
        return reply.size() >= least;
    }

    // The extension's major opcode, or 0 where the server has none.
    std::uint8_t Extension(const std::string& name) {
        Bytes request{kQueryExtension, 0, 0, 0, static_cast<std::uint8_t>(name.size()), 0, 0, 0};
        request.insert(request.end(), name.begin(), name.end());
        request.resize((request.size() + 3) / 4 * 4);
        Bytes reply;
        return Ask(request, kReplyHead, reply) && reply[8] != 0 ? reply[9] : std::uint8_t{0};
    }

    static void Put32(Bytes& to, std::uint32_t value) {
        std::uint8_t bytes[4];
        std::memcpy(bytes, &value, sizeof bytes);
        to.insert(to.end(), bytes, bytes + 4);
    }

    // The process whose connection made `resource`, or 0 when the server does not say.
    std::uint32_t ProcessOf(std::uint32_t resource) {
        Bytes request{resources_, kResQueryClientIds, 0, 0};
        Put32(request, 1);
        Put32(request, resource);
        Put32(request, kLocalClientPid);
        Bytes reply;
        // One answer: its client, its kind, its length in bytes, then the process id.
        if (!Ask(request, kReplyHead + 16, reply) || U32(reply, 8) == 0 || U32(reply, kReplyHead + 8) < 4) return 0;
        return U32(reply, kReplyHead + 12);
    }

    bool ReadLayout() {
        const auto count = static_cast<std::uint8_t>(most_code_ - least_code_ + 1);
        Bytes reply;
        if (!Ask({kGetKeyboardMapping, 0, 0, 0, least_code_, count, 0, 0}, kReplyHead, reply)) return false;
        const std::size_t columns = reply[1];
        if (columns == 0 || reply.size() < kReplyHead + columns * count * 4) return false;
        for (int key = 0; key < 256; ++key) {
            std::vector<int>& codes = codes_[static_cast<std::size_t>(key)];
            codes.clear();
            if (const std::uint32_t symbol = SymbolOf(key)) {
                // The first layout's plain letters, then any other column's: under a Cyrillic first
                // layout the Latin letters are the second's.
                for (std::size_t column = 0; column < columns && codes.empty(); ++column)
                    for (std::size_t i = 0; i < count; ++i)
                        if (U32(reply, kReplyHead + (i * columns + column) * 4) == symbol)
                            codes.push_back(least_code_ + static_cast<int>(i));
            }
            if (!codes.empty()) continue;
            for (const Place& place : kPlaces)
                if (place.virtual_key == key) codes.push_back(place.evdev + kEvdevToX);
        }
        return true;
    }

    void Look() {
        const auto now = std::chrono::steady_clock::now();
        if (looked_ && now - looked_at_ < kLookLasts) return;
        looked_ = true;
        looked_at_ = now;
        // The server tells every program of a changed layout, unasked.
        bool changed = false;
        while (void* event = xcb_.poll_for_event(connection_)) {
            changed = changed || (*static_cast<const std::uint8_t*>(event) & 0x7F) == kMappingNotify;
            std::free(event);
        }
        if (changed) ReadLayout();
        Bytes reply;
        keys_.clear();
        buttons_.clear();
        if (Ask({kQueryKeymap, 0, 0, 0}, 40, reply)) keys_.assign(reply.begin() + 8, reply.begin() + 40);
        if (input_ == 0) return;
        Bytes request{input_, kInputQueryPointer, 0, 0};
        Put32(request, root_);
        Put32(request, kMasterPointer);
        if (Ask(request, 56, reply)) buttons_.assign(reply.begin() + 56, reply.end());
    }

    std::mutex mutex_;
    Xcb xcb_;
    void* connection_ = nullptr;
    bool started_ = false;
    bool ready_ = false;
    std::string problem_;
    std::uint32_t root_ = 0;
    std::uint8_t least_code_ = 0, most_code_ = 0;
    std::uint8_t resources_ = 0, input_ = 0;
    std::uint32_t own_process_ = 0;
    std::uint32_t asked_window_ = 0;
    bool window_is_ours_ = false;
    std::array<std::vector<int>, 256> codes_;
    bool looked_ = false;
    std::chrono::steady_clock::time_point looked_at_;
    Bytes keys_, buttons_;
};

// Never freed: a hotkey thread may still ask while the process ends.
Keyboard& TheKeyboard() {
    static Keyboard& keyboard = *new Keyboard();
    return keyboard;
}

}  // namespace

bool GameHasKeyboardFocus() { return TheKeyboard().Focused(); }

bool KeyDown(int virtual_key) { return KeyIsKnown(virtual_key) && TheKeyboard().Down(virtual_key); }

bool KeyIsKnown(int virtual_key) {
    if (ButtonOf(virtual_key) != 0 || (virtual_key >= 0x10 && virtual_key <= 0x12)) return true;
    for (const Place& place : kPlaces)
        if (place.virtual_key == virtual_key) return true;
    return false;
}

std::string KeyboardProblem() { return TheKeyboard().Problem(); }

}  // namespace cameraunlock::os

#endif  // CAMERAUNLOCK_POSIX_HOST
