// os/posix_keyboard.cpp against a live X server, with keys pressed by xdotool and a window of this
// process's own and one of another's. scripts/test-posix-keyboard.sh runs it in a container; it
// types into whatever X server DISPLAY names, so never run it on a desktop.

#include "cameraunlock/os/win32.h"

#include <xcb/xcb.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {

namespace os = cameraunlock::os;

int g_checks = 0, g_failures = 0;

void Check(bool good, const std::string& name) {
    ++g_checks;
    if (good) return;
    ++g_failures;
    std::cout << "  [FAIL] " << name << "\n";
}

void Run(const std::string& command) {
    if (std::system(command.c_str()) != 0) Check(false, command);
}

void Settle() { std::this_thread::sleep_for(std::chrono::milliseconds(50)); }

xcb_window_t Window(xcb_connection_t* x) {
    const xcb_screen_t* screen = xcb_setup_roots_iterator(xcb_get_setup(x)).data;
    const xcb_window_t window = xcb_generate_id(x);
    xcb_create_window(x, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 200, 200, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      screen->root_visual, 0, nullptr);
    xcb_map_window(x, window);
    xcb_flush(x);
    Settle();
    xcb_set_input_focus(x, XCB_INPUT_FOCUS_POINTER_ROOT, window, XCB_CURRENT_TIME);
    xcb_flush(x);
    Settle();
    return window;
}

void Held(const std::string& key, int code, const std::string& name) {
    Settle();
    Check(!os::KeyDown(code), name + " is up");
    Run("xdotool keydown " + key);
    Settle();
    Check(os::KeyDown(code) && GetAsyncKeyState(code) < 0, name + " is down");
    Run("xdotool keyup " + key);
    Settle();
    Check(!os::KeyDown(code), name + " is up again");
}

}  // namespace

int main(int argc, char** argv) {
    xcb_connection_t* x = xcb_connect(nullptr, nullptr);
    if (argc > 1 && std::string(argv[1]) == "--other") {
        Window(x);
        std::this_thread::sleep_for(std::chrono::seconds(2));
        return 0;
    }
    Check(os::KeyboardProblem().empty(), "the keyboard is read: " + os::KeyboardProblem());
    Check(!os::GameHasKeyboardFocus(), "with no window of ours, the keyboard is not ours");
    const xcb_window_t window = Window(x);
    Check(os::GameHasKeyboardFocus(), "with ours in front, it is");

    // By keycode where the key is found by its place, 8 above Linux's own code.
    Held("End", 0x23, "End");
    Held("Scroll_Lock", 0x91, "Scroll Lock");
    Held("Next", 0x22, "Page Down");
    Held("79", 0x67, "the numpad's 7");
    Held("191", 0x7C, "F13");
    Held("Shift_R", 0x10, "either Shift");
    Held("Control_L", 0xA2, "the left Ctrl");
    Held("h", 0x48, "H");
    Run("xdotool mousemove 50 50 mousedown 8");
    Settle();
    Check(os::KeyDown(0x05) && !os::KeyDown(0x06) && !os::KeyDown(0x01), "the first side button alone");
    Run("xdotool mouseup 8");
    Settle();
    Check(!os::KeyDown(0x05), "and let go");

    // Q is where a US keyboard has A.
    Run("setxkbmap fr");
    Settle();
    os::KeyDown(0x41);
    Run("xdotool keydown 24");
    Settle();
    Check(os::KeyDown(0x41) && !os::KeyDown(0x51), "a letter is where the layout has it");
    Run("xdotool keyup 24");
    Run("setxkbmap ru");
    Settle();
    os::KeyDown(0x48);
    Run("xdotool keydown 43");
    Settle();
    Check(os::KeyDown(0x48), "and by its place where the layout has no such letter");
    Run("xdotool keyup 43");

    Run(std::string(argv[0]) + " --other & sleep 0.5");
    Check(!os::GameHasKeyboardFocus(), "with another program's window in front, it is not");
    xcb_set_input_focus(x, XCB_INPUT_FOCUS_POINTER_ROOT, window, XCB_CURRENT_TIME);
    xcb_flush(x);
    Settle();
    Check(os::GameHasKeyboardFocus(), "and ours again once ours is");
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
