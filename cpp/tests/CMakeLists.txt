cmake_minimum_required(VERSION 3.20)

add_executable(cameraunlock_dxbc_tests dxbc_tests.cpp)
target_link_libraries(cameraunlock_dxbc_tests PRIVATE cameraunlock)
add_test(NAME cameraunlock_dxbc_tests COMMAND cameraunlock_dxbc_tests)

# Simple test executable
add_executable(cameraunlock_tests
    test_main.cpp
    ads_tests.cpp
    math_tests.cpp
    protocol_tests.cpp
    receiver_tests.cpp
    pose_jump_gate_tests.cpp
    util_tests.cpp
    session_tests.cpp
    smoothing_tests.cpp
    unreal_math_tests.cpp
    projection_tests.cpp
    hud_frame_tests.cpp
    re_math_tests.cpp
    interpolator_tests.cpp
    accela_filter_tests.cpp
    probe_selection_tests.cpp
    file_log_tests.cpp
    hotkey_tests.cpp
    hotkey_poller_swap_tests.cpp
    os_tests.cpp
    value_guard_tests.cpp
    frozen_ini_helper_tests.cpp
    win32_profile_semantics_tests.cpp
    config_schema_tests.cpp
    safe_memory_tests.cpp
    memory_view_tests.cpp
    word_scan_tests.cpp
    pe_image_tests.cpp
    msvc_rtti_tests.cpp
    lean_clamp_tests.cpp
    held_pointer_tests.cpp
    input_script_tests.cpp
    directinput_state_tests.cpp
    gameinput_state_tests.cpp
    lean_line_sweep_tests.cpp
    rig_lean_tests.cpp
    zoom_compensation_tests.cpp
    quat_helpers_tests.cpp
    head_bones_tests.cpp
    follow_turn_tests.cpp
    fov_axis_tests.cpp
    viewmodel_tests.cpp
    deferred_rig_lean_tests.cpp
    clock_gate_tests.cpp
    tracking_mode_tests.cpp
    ini_editor_tests.cpp
    checked_file_writer_tests.cpp
    canonical_ini_tests.cpp
    key_bindings_tests.cpp
    value_codecs_tests.cpp
    config_table_tests.cpp
    head_tracking_config_table_tests.cpp
    defaults_ini_tests.cpp
    defaults_location_tests.cpp
    preferences_fixture_tests.cpp
    legacy_import_tests.cpp
    ini_mutations_tests.cpp
    config_owner_tests.cpp
    config_watcher_tests.cpp
    canonical_config_example_tests.cpp
    getasynckeystate_probe.cpp
    defaults_ini_probe.cpp
)

target_link_libraries(cameraunlock_tests PRIVATE cameraunlock)
if(WIN32)
    target_link_libraries(cameraunlock_tests PRIVATE bcrypt)
    target_sources(cameraunlock_tests PRIVATE game_link_tests.cpp heap_exe_tests.cpp)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_GAME_LINK CAMERAUNLOCK_TESTS_HEAP_EXE)
endif()
target_compile_definitions(cameraunlock_tests PRIVATE
    CAMERAUNLOCK_INI_EDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../../data/fixtures/canonical-ini/editor"
    CAMERAUNLOCK_CANONICAL_INI_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../../data/fixtures/canonical-ini"
    CAMERAUNLOCK_POSE_JUMP_GATE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../../data/fixtures/pose-jump-gate/cases.tsv"
    CAMERAUNLOCK_ACCELA_CASES="${CMAKE_CURRENT_SOURCE_DIR}/../../data/accela-cases.json")

# plugin_config.cpp lives in the optional REFramework target, so its tests can
# only build when that target is configured.
if(CAMERAUNLOCK_BUILD_REFRAMEWORK)
    target_sources(cameraunlock_tests PRIVATE plugin_config_migration_tests.cpp plugin_config_canonical_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_reframework)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_REFRAMEWORK
        CAMERAUNLOCK_REFRAMEWORK_LEGACY_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../../data/fixtures/reframework-legacy")
endif()

if(TARGET cameraunlock_hooks)
    target_sources(cameraunlock_tests PRIVATE x86_decode_tests.cpp x64_analysis_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_hooks)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_HOOKS)
endif()

if(TARGET cameraunlock_unreal AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    target_sources(cameraunlock_tests PRIVATE unreal_reflection_tests.cpp unreal_crosshair_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_unreal)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_UNREAL)
endif()

if(TARGET cameraunlock_re_engine)
    target_sources(cameraunlock_tests PRIVATE re_engine_tests.cpp re_engine_tdb_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_re_engine_game)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_RE_ENGINE)
endif()

if(TARGET cameraunlock_discovery)
    target_sources(cameraunlock_tests PRIVATE rtti_vtable_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_discovery)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_DISCOVERY)
endif()

# reframework/API.hpp is C++20, and the rest of the suite is C++17.
if(CAMERAUNLOCK_BUILD_REFRAMEWORK)
    add_executable(cameraunlock_gameplay_gate_tests gameplay_gate_tests.cpp)
    target_link_libraries(cameraunlock_gameplay_gate_tests PRIVATE cameraunlock_reframework)
    set_target_properties(cameraunlock_gameplay_gate_tests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    add_test(NAME cameraunlock_gameplay_gate_tests COMMAND cameraunlock_gameplay_gate_tests)
endif()

if(TARGET cameraunlock_hooks)
    target_sources(cameraunlock_tests PRIVATE hook_manager_tests.cpp)
    target_link_libraries(cameraunlock_tests PRIVATE cameraunlock_hooks)
    target_compile_definitions(cameraunlock_tests PRIVATE CAMERAUNLOCK_TESTS_HOOKS)
endif()

add_test(NAME cameraunlock_tests COMMAND cameraunlock_tests)

# The native Linux build. The other tests are the Windows build's, which runs under Wine on Linux.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(cameraunlock_posix_host_tests posix_host_tests.cpp)
    target_link_libraries(cameraunlock_posix_host_tests PRIVATE cameraunlock)
    add_test(NAME cameraunlock_posix_host_tests COMMAND cameraunlock_posix_host_tests)
endif()

# The code patching helpers in the hooks target. Their own executable: the breakpoints arm every thread of the
# process, and OnReturn, which takes debug register 1 from slot 3, runs in a process of its own.
if(TARGET cameraunlock_hooks)
    add_executable(cameraunlock_hooks_patch_tests hooks_patch_tests.cpp)
    target_link_libraries(cameraunlock_hooks_patch_tests PRIVATE cameraunlock_hooks)
    target_compile_options(cameraunlock_hooks_patch_tests PRIVATE /W4 /WX)
    add_test(NAME cameraunlock_hooks_patch_tests COMMAND cameraunlock_hooks_patch_tests)
    add_test(NAME cameraunlock_hooks_patch_tests_on_return COMMAND cameraunlock_hooks_patch_tests --on-return)
endif()

# The C interface, driven as a host drives it: through CameraUnlockCore.dll and the C header
# alone. c_header.c compiles that header as C.
if(CAMERAUNLOCK_BUILD_C)
    enable_language(C)
    add_executable(cameraunlock_c_tests c_interface_tests.cpp c_header.c)
    target_link_libraries(cameraunlock_c_tests PRIVATE cameraunlock_c ws2_32)
    target_compile_options(cameraunlock_c_tests PRIVATE /W4 /WX)
    add_custom_command(TARGET cameraunlock_c_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:cameraunlock_c> $<TARGET_FILE_DIR:cameraunlock_c_tests>)
    add_test(NAME cameraunlock_c_tests COMMAND cameraunlock_c_tests)
    add_test(NAME cameraunlock_c_tests_saves_without_rows COMMAND cameraunlock_c_tests --saves-without-rows)
    add_test(NAME cameraunlock_c_tests_schema COMMAND cameraunlock_c_tests --schema)
endif()

# win32_host_types.h, which the WebAssembly build compiles in place of <windows.h>, against the
# SDK's own. C4201: the shim's LARGE_INTEGER has the SDK's nameless struct.
if(MSVC)
    add_executable(cameraunlock_win32_host_tests win32_host_constants.cpp)
    target_include_directories(cameraunlock_win32_host_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    target_link_libraries(cameraunlock_win32_host_tests PRIVATE ws2_32)
    target_compile_options(cameraunlock_win32_host_tests PRIVATE /W4 /WX /wd4201)
    target_compile_definitions(cameraunlock_win32_host_tests PRIVATE
        CAMERAUNLOCK_WIN32_HOST_TYPES_H="${CMAKE_CURRENT_SOURCE_DIR}/../include/cameraunlock/os/win32_host_types.h")
    add_test(NAME cameraunlock_win32_host_tests COMMAND cameraunlock_win32_host_tests)
endif()

# Compile-only, and STRICT. Every public header in one TU at the warning level the
# fleet's own mods use, because a problem that only appears when two headers meet is
# invisible to any build that includes them separately - which is every build here.
# `/WX` is deliberately NOT put on the `cameraunlock` library target: mods build the
# core from source via add_subdirectory, and forcing warnings-as-errors on them would
# turn any future compiler's new warning into a fleet-wide outage. This target carries
# the strictness instead. See cpp/tests/headers_strict.cpp for what it caught.
add_library(cameraunlock_headers_strict OBJECT headers_strict.cpp)
target_include_directories(cameraunlock_headers_strict PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
if(MSVC)
    target_compile_options(cameraunlock_headers_strict PRIVATE /W4 /WX)
else()
    # -Wshadow is deliberately absent: gcc flags a constructor parameter shadowing a
    # member, which is idiomatic here and is NOT what MSVC's C4459 reports.
    target_compile_options(cameraunlock_headers_strict PRIVATE -Wall -Wextra -Werror)
endif()

# Compile-only. The overlay headers are header-only templates whose bodies live
# behind CAMERAUNLOCK_DX*_OVERLAY_IMPLEMENTATION, so until this target existed
# nothing in this repo ever expanded them and a syntax or type error only
# surfaced in a consuming mod. Nothing is linked or run - see
# overlay_stubs/README.md.
if(WIN32)
    add_executable(cameraunlock_dx9_device_lifetime_tests dx9_device_lifetime_tests.cpp)
    target_include_directories(cameraunlock_dx9_device_lifetime_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/overlay_stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/../include
    )
    target_link_libraries(cameraunlock_dx9_device_lifetime_tests PRIVATE d3d9)
    add_test(NAME cameraunlock_dx9_device_lifetime_tests COMMAND cameraunlock_dx9_device_lifetime_tests)

    add_executable(cameraunlock_dx9_probe_failure_tests dx9_probe_failure_tests.cpp)
    target_include_directories(cameraunlock_dx9_probe_failure_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/overlay_stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/../include
    )
    target_link_libraries(cameraunlock_dx9_probe_failure_tests PRIVATE d3d9)
    add_test(NAME cameraunlock_dx9_probe_failure_tests COMMAND cameraunlock_dx9_probe_failure_tests)

    add_executable(cameraunlock_dx9_draw_list_tests dx9_draw_list_tests.cpp)
    target_include_directories(cameraunlock_dx9_draw_list_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/overlay_stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/../include
    )
    target_link_libraries(cameraunlock_dx9_draw_list_tests PRIVATE d3d9)
    add_test(NAME cameraunlock_dx9_draw_list_tests COMMAND cameraunlock_dx9_draw_list_tests)

    add_library(cameraunlock_overlay_compile OBJECT
        overlay_stubs/overlay_compile_dx9.cpp
        overlay_stubs/overlay_compile_dx11.cpp
        overlay_stubs/overlay_compile_dx12.cpp
        overlay_stubs/overlay_compile_aim_marker_dx9.cpp
        overlay_stubs/overlay_compile_aim_marker_dx11.cpp
        overlay_stubs/overlay_compile_aim_marker_dx12.cpp
    )
    target_include_directories(cameraunlock_overlay_compile PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/overlay_stubs
        ${CMAKE_CURRENT_SOURCE_DIR}/../include
    )
endif()
