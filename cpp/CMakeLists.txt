cmake_minimum_required(VERSION 3.20)
project(cameraunlock VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CAMERAUNLOCK_BUILD_TESTS "Build unit tests" ON)
# MSVC Release only. ON compiles cameraunlock, cameraunlock_unreal and cameraunlock_reframework
# with /GL and has everything that links them link with /LTCG, so each of those links generates
# the libraries' code again. A consumer with many binaries in one tree turns it OFF; the
# libraries keep /O2. Declared here because three targets below read it.
option(CAMERAUNLOCK_LTCG "Whole-program optimisation for the libraries, and /LTCG for whatever links them (MSVC Release)" ON)

# Windows-specific settings
if(WIN32)
    add_definitions(-DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Library source files
set(CAMERAUNLOCK_SOURCES
    src/graphics/dxbc.cpp
    src/graphics/dxbc_hash.cpp
    src/data/tracking_pose.cpp
    src/math/angle_utils.cpp
    src/math/deadzone_utils.cpp
    src/math/smoothing_utils.cpp
    src/protocol/opentrack_packet.cpp
    src/protocol/udp_socket.cpp
    src/protocol/udp_receiver.cpp
    src/protocol/polling_udp_receiver.cpp
    src/processing/center_offset_manager.cpp
    src/processing/tracking_processor.cpp
    src/processing/accela_filter.cpp
    src/config/ini_reader.cpp
    src/config/head_tracking_config.cpp
    src/config/ini_editor.cpp
    src/config/canonical_ini.cpp
    src/config/checked_file_writer.cpp
    src/config/retired_keys.cpp
    src/config/value_guards.cpp
    src/config/value_codecs.cpp
    src/config/hotkey_codec.cpp
    src/config/config_table.cpp
    src/config/legacy_import.cpp
    src/config/config_owner.cpp
    src/config/defaults_ini.cpp
    src/config/defaults_location.cpp
    src/os/module_paths.cpp
    src/os/game_window.cpp
    src/memory/pattern_scanner.cpp
    src/memory/memory_view.cpp
    src/memory/pe_image.cpp
    src/memory/msvc_rtti.cpp
    src/input/hotkey_poller.cpp
    src/input/hotkey_poller_swap.cpp
    src/input/key_bindings.cpp
    src/logging/file_log.cpp
)

# Create static library
add_library(cameraunlock STATIC ${CAMERAUNLOCK_SOURCES})

target_include_directories(cameraunlock
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

# Release optimization flags
if(MSVC)
    target_compile_options(cameraunlock PRIVATE $<$<CONFIG:Release>:/O2>)
    if(CAMERAUNLOCK_LTCG)
        target_compile_options(cameraunlock PRIVATE $<$<CONFIG:Release>:/GL>)
        set_target_properties(cameraunlock PROPERTIES
            STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>"
        )
        target_link_options(cameraunlock INTERFACE "$<$<CONFIG:Release>:/LTCG>")
    endif()
else()
    target_compile_options(cameraunlock PRIVATE
        $<$<CONFIG:Release>:-O3>
    )
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

# Link Winsock for UDP on Windows. The game link is Winsock too: it is reached only
# from isolated input, so a release build, which never compiles that, links none of it.
if(WIN32)
    target_link_libraries(cameraunlock PUBLIC ws2_32)
    target_sources(cameraunlock PRIVATE src/dev/game_link.cpp src/config/config_watcher.cpp)
endif()

# What reads or hooks a Windows program's code.
if(WIN32)
    target_sources(cameraunlock PRIVATE
        src/discovery/probe_selection.cpp
        src/memory/pe_fingerprint.cpp
        src/diagnostics/crash_handler.cpp)
endif()

# A plugin for a game's own Linux version (docs/linux-plugins.md): the Win32 calls core makes,
# answered by Linux, with the keyboard from the X server and config edits from inotify. Position
# independent, as the plugin that links it is a shared library.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(cameraunlock PRIVATE
        src/os/posix_host.cpp
        src/os/posix_keyboard.cpp
        src/os/module_paths_posix.cpp
        src/config/config_watcher_posix.cpp)
    find_package(Threads REQUIRED)
    target_link_libraries(cameraunlock PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    # Hidden here too: a plugin's own visibility settings do not reach what it links.
    set_target_properties(cameraunlock PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()

# Reads of this process through VirtualQuery and SEH, and exes mapped into it. Windows only, and not in
# scripts/build-wasm.mjs's list, like the game link above.
if(WIN32)
    target_sources(cameraunlock PRIVATE src/memory/process_memory.cpp src/memory/heap_search.cpp src/memory/exe_mapper.cpp)
endif()

# Optional hook manager module (requires MinHook)
option(CAMERAUNLOCK_BUILD_HOOKS "Build hook manager (uses the vendored MinHook unless the consumer supplies one)" OFF)
if(CAMERAUNLOCK_BUILD_HOOKS)
    # A consumer that already defines a `minhook` target keeps it - several mods
    # add their own before this point and must not be broken. Everyone else gets
    # the copy vendored here. Before that copy existed, the fleet provisioned
    # MinHook five incompatible ways across three versions, half of them
    # FetchContent calls that hit the network on every clean configure including
    # the release job, and one pinned to a MUTABLE TAG.
    if(NOT TARGET minhook)
        set(CAMERAUNLOCK_MINHOOK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/minhook")
        if(NOT EXISTS "${CAMERAUNLOCK_MINHOOK_DIR}/CMakeLists.txt")
            message(FATAL_ERROR "CAMERAUNLOCK_BUILD_HOOKS: no `minhook` target was supplied and the vendored copy is missing from ${CAMERAUNLOCK_MINHOOK_DIR}.")
        endif()
        # Apply current supported policies to the vendored MinHook build only.
        set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
        add_subdirectory("${CAMERAUNLOCK_MINHOOK_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/minhook")
        unset(CMAKE_POLICY_VERSION_MINIMUM)
    endif()

    # The instruction decoders compile the vendored hde32 and hde64 under names of
    # their own (src/memory/hde_names.h), whichever MinHook the consumer links.
    enable_language(C)
    add_library(cameraunlock_hooks STATIC
        src/hooks/hook_manager.cpp
        src/hooks/code_patch.cpp
        src/memory/x86_decode_x64.cpp
        src/memory/x86_decode_x86.cpp
        src/memory/x64_analysis.cpp
        src/memory/hde32_any.c
        src/memory/hde64_any.c
        src/hooks/vtable_slot.cpp
        src/hooks/hook_or_point.cpp
        src/hooks/hw_breakpoint.cpp
    )
    target_include_directories(cameraunlock_hooks
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    # cameraunlock for the file log, which the breakpoints' arming thread writes to.
    target_link_libraries(cameraunlock_hooks PUBLIC minhook cameraunlock)

    install(TARGETS cameraunlock_hooks
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
    )
endif()

# Optional camera discovery module (requires MinHook via cameraunlock_hooks)
option(CAMERAUNLOCK_BUILD_DISCOVERY "Build camera discovery (requires MinHook)" OFF)
if(CAMERAUNLOCK_BUILD_DISCOVERY)
    if(NOT TARGET cameraunlock_hooks)
        message(FATAL_ERROR "CAMERAUNLOCK_BUILD_DISCOVERY requires CAMERAUNLOCK_BUILD_HOOKS=ON")
    endif()

    add_library(cameraunlock_discovery STATIC
        src/memory/rtti_vtable.cpp
        src/discovery/camera_discovery.cpp
        src/discovery/float_classifier.cpp
    )
    target_include_directories(cameraunlock_discovery
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(cameraunlock_discovery PUBLIC cameraunlock cameraunlock_hooks)
    if(MSVC)
        target_compile_options(cameraunlock_discovery PRIVATE /EHa)
    endif()

    install(TARGETS cameraunlock_discovery
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
    )
endif()

# Optional Unreal Engine runtime helpers (UE5 LWC math, GUObjectArray/FName
# reflection, SEH-guarded memory access). Windows-only.
option(CAMERAUNLOCK_BUILD_UNREAL "Build Unreal Engine runtime helpers" OFF)
if(CAMERAUNLOCK_BUILD_UNREAL)
    # The name table, object array and reflection readers serve 32-bit UE3
    # games too.
    add_library(cameraunlock_unreal STATIC
        src/unreal/ue_runtime.cpp
        src/unreal/umg_reticle.cpp
        src/unreal/ue_names.cpp
        src/unreal/ue_objects.cpp
        src/unreal/ue_reflection.cpp
    )
    target_link_libraries(cameraunlock_unreal PUBLIC cameraunlock)
    # ProcessEvent calls, discovery and the UMG crosshair mover read 64-bit UE4
    # and UE5 layouts and call into the game, so they are built only for x64.
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_sources(cameraunlock_unreal PRIVATE
            src/unreal/ue_call.cpp
            src/unreal/ue_discovery.cpp
            src/unreal/ue_screen.cpp
            src/unreal/umg_crosshair.cpp
        )
    endif()
    target_include_directories(cameraunlock_unreal
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    if(MSVC)
        target_compile_options(cameraunlock_unreal PRIVATE $<$<CONFIG:Release>:/O2>)
        if(CAMERAUNLOCK_LTCG)
            target_compile_options(cameraunlock_unreal PRIVATE $<$<CONFIG:Release>:/GL>)
            set_target_properties(cameraunlock_unreal PROPERTIES
                STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>"
            )
            target_link_options(cameraunlock_unreal INTERFACE "$<$<CONFIG:Release>:/LTCG>")
        endif()
    endif()

    install(TARGETS cameraunlock_unreal
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
    )
endif()

# Optional RE Engine runtime: reads the script VM and the game's executable
# from inside a running RE Engine game without REFramework. Windows only, and
# x64 only, as RE Engine ships no 32-bit game. It reads instructions with the
# hde64 that cameraunlock_hooks compiles.
option(CAMERAUNLOCK_BUILD_RE_ENGINE "Build the RE Engine runtime (requires CAMERAUNLOCK_BUILD_HOOKS, x64)" OFF)
if(CAMERAUNLOCK_BUILD_RE_ENGINE)
    if(NOT TARGET cameraunlock_hooks)
        message(FATAL_ERROR "CAMERAUNLOCK_BUILD_RE_ENGINE requires CAMERAUNLOCK_BUILD_HOOKS=ON")
    endif()
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "CAMERAUNLOCK_BUILD_RE_ENGINE is x64 only: RE Engine games are 64-bit")
    endif()
    add_library(cameraunlock_re_engine STATIC
        src/re_engine/app_entries.cpp
        src/re_engine/discovery.cpp
        src/re_engine/exe.cpp
        src/re_engine/scene.cpp
        src/re_engine/tdb.cpp
        src/re_engine/tdb_reader.cpp
    )
    target_include_directories(cameraunlock_re_engine
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(cameraunlock_re_engine PUBLIC cameraunlock cameraunlock_hooks)

    # Game() as the process's own executable. A tool that stands a memory image
    # in for the game defines Game() itself and links only cameraunlock_re_engine.
    add_library(cameraunlock_re_engine_game STATIC src/re_engine/game.cpp)
    target_link_libraries(cameraunlock_re_engine_game PUBLIC cameraunlock_re_engine)

    install(TARGETS cameraunlock_re_engine cameraunlock_re_engine_game
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
    )
endif()

# Optional REFramework utilities module (requires REFramework headers from consumer)
option(CAMERAUNLOCK_BUILD_REFRAMEWORK "Build REFramework utilities" OFF)
if(CAMERAUNLOCK_BUILD_REFRAMEWORK)
    add_library(cameraunlock_reframework STATIC
        src/reframework/log_callback.cpp
        src/reframework/managed_utils.cpp
        src/reframework/game_state_probing.cpp
        src/reframework/tdb_inspector.cpp
        src/reframework/camera_chain.cpp
        src/reframework/camera_controller_hook.cpp
        src/reframework/game_window.cpp
        src/reframework/gameplay_gate.cpp
        src/reframework/manager_probe_checks.cpp
        src/reframework/plugin_config.cpp
        src/reframework/plugin_config_table.cpp
        src/reframework/plugin_mod.cpp
        src/reframework/camera_pipeline.cpp
        src/reframework/gui_elements.cpp
        src/reframework/plugin_bootstrap.cpp
    )
    # REFramework's API.hpp requires C++20 (std::span)
    set_target_properties(cameraunlock_reframework PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
    )
    target_include_directories(cameraunlock_reframework
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    # REFramework's plugin SDK headers (reframework/API.hpp, reframework/API.h).
    # A consumer that already vendors its own points CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR
    # at it and keeps that copy; everyone else gets the one vendored here, which is
    # praydog/REFramework plugin API 1.15.0 verbatim (MIT, vendor/reframework/LICENSE).
    #
    # Vendored rather than left to the consumer because until it was, nothing in this
    # repo could compile a single line of the RE Engine driver: the target could not
    # configure without headers it did not have, so `pixi run check` built none of it
    # and a compile error here reached the fleet.
    #
    # PUBLIC, not PRIVATE: the public headers under include/cameraunlock/reframework/
    # include <reframework/API.hpp> themselves, so a consumer of this target needs the
    # same include path to use them at all.
    if(NOT CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR)
        set(CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR
            "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/reframework/include")
    endif()
    if(NOT EXISTS "${CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR}/reframework/API.hpp")
        message(FATAL_ERROR "CAMERAUNLOCK_BUILD_REFRAMEWORK: no reframework/API.hpp under ${CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR}.")
    endif()
    target_include_directories(cameraunlock_reframework PUBLIC
        ${CAMERAUNLOCK_REFRAMEWORK_INCLUDE_DIR}
    )

    # game_window.cpp forwards to cameraunlock::os::CenterGameWindowOnce, which
    # lives in the always-on target.
    target_link_libraries(cameraunlock_reframework PUBLIC cameraunlock)

    if(MSVC)
        target_compile_options(cameraunlock_reframework PRIVATE $<$<CONFIG:Release>:/O2>)
        if(CAMERAUNLOCK_LTCG)
            target_compile_options(cameraunlock_reframework PRIVATE $<$<CONFIG:Release>:/GL>)
            set_target_properties(cameraunlock_reframework PROPERTIES
                STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>"
            )
            target_link_options(cameraunlock_reframework INTERFACE "$<$<CONFIG:Release>:/LTCG>")
        endif()
    endif()

    install(TARGETS cameraunlock_reframework
        ARCHIVE DESTINATION lib
        LIBRARY DESTINATION lib
    )
endif()

# Optional C interface: CameraUnlockCore.dll, the pipeline, the config owner, the hotkeys and the
# log for a host that is neither C++ nor C# (docs/c-interface.md). One DLL serves every such host.
option(CAMERAUNLOCK_BUILD_C "Build CameraUnlockCore.dll, the C interface" OFF)
if(CAMERAUNLOCK_BUILD_C)
    if(NOT WIN32)
        message(FATAL_ERROR "CAMERAUNLOCK_BUILD_C: the config owner and the hotkey poller it exports are Windows only.")
    endif()
    add_library(cameraunlock_c SHARED src/c/cameraunlock_c.cpp)
    set_target_properties(cameraunlock_c PROPERTIES OUTPUT_NAME CameraUnlockCore)
    target_compile_definitions(cameraunlock_c PRIVATE CAMERAUNLOCK_C_EXPORTS)
    target_include_directories(cameraunlock_c
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(cameraunlock_c PRIVATE cameraunlock)
    target_compile_options(cameraunlock_c PRIVATE /W4 /WX /permissive-)

    install(TARGETS cameraunlock_c
        RUNTIME DESTINATION bin
        ARCHIVE DESTINATION lib
    )

    # The same library with the entry points of cameraunlock/c/testing/cameraunlock_testing.h,
    # for the pipeline vectors' harness. Never shipped, never installed.
    add_library(cameraunlock_c_testing SHARED EXCLUDE_FROM_ALL src/c/cameraunlock_c.cpp)
    set_target_properties(cameraunlock_c_testing PROPERTIES OUTPUT_NAME CameraUnlockCoreTesting)
    target_compile_definitions(cameraunlock_c_testing PRIVATE CAMERAUNLOCK_C_EXPORTS CAMERAUNLOCK_C_TESTING)
    target_include_directories(cameraunlock_c_testing PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(cameraunlock_c_testing PRIVATE cameraunlock)
    target_compile_options(cameraunlock_c_testing PRIVATE /W4 /WX /permissive-)

    # A library that answers cameraunlock_abi with another number and has nothing else, for the
    # test of a binding's check at load. Never shipped, never installed.
    enable_language(C)
    add_library(cameraunlock_c_other_abi SHARED EXCLUDE_FROM_ALL tests/c_other_abi.c)
    set_target_properties(cameraunlock_c_other_abi PROPERTIES OUTPUT_NAME CameraUnlockCoreOtherAbi)
    target_compile_definitions(cameraunlock_c_other_abi PRIVATE CAMERAUNLOCK_C_EXPORTS)
    target_include_directories(cameraunlock_c_other_abi PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_options(cameraunlock_c_other_abi PRIVATE /W4 /WX)
endif()

# Tests
if(CAMERAUNLOCK_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Install rules
install(TARGETS cameraunlock
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
)
install(DIRECTORY include/ DESTINATION include)
