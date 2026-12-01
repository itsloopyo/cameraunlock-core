// Compile-only header-hygiene check: every self-contained public header in one TU,
// at the strictest warning level the fleet's own mods use, so a problem that only
// appears when two headers MEET is caught here.
//
// It exists because quat4.h declared function-local kDegToRad / kRadToDeg that
// shadowed angle_utils.h's namespace-scope constants of the same name. Neither header
// is wrong on its own; together they are MSVC C4459, and the mods that compile with
// /W4 /WX turned that into error C2220 and a dead build. Nothing in this repo included
// both headers in one TU, so nothing here saw it - it surfaced only after the fleet had
// already pulled the change.
//
// Adding a public header means adding it here. Excluded, and why:
//   cameraunlock/reframework/camera_chain.h        external dep: reframework/API.hpp
//   cameraunlock/reframework/camera_controller_hook.h external dep: reframework/API.hpp
//   cameraunlock/reframework/camera_pipeline.h     external dep: via camera_chain.h
//   cameraunlock/reframework/game_state_probing.h  external dep: reframework/API.hpp
//   cameraunlock/reframework/gameplay_gate.h       external dep: reframework/API.hpp
//   cameraunlock/reframework/gui_elements.h        external dep: reframework/API.hpp
//   cameraunlock/reframework/managed_utils.h       external dep: reframework/API.hpp
//   cameraunlock/reframework/plugin_bootstrap.h    external dep: reframework/API.hpp
//   cameraunlock/reframework/tdb_inspector.h       external dep: reframework/API.hpp
//   cameraunlock/rendering/aim_marker.h            overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/rendering/aim_marker_dx11.h       overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/rendering/aim_marker_dx12.h       overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/rendering/dx11_overlay.h          overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/rendering/dx12_overlay.h          overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/rendering/dx9_overlay.h           overlay: covered by cameraunlock_overlay_compile
//   cameraunlock/os/win32_host.h                   WebAssembly build only: #errors elsewhere
//   cameraunlock/os/win32_host_types.h             WebAssembly build only: compiled beside the SDK by win32_host_constants.cpp
//   cameraunlock/c/host/cameraunlock_host.h        WebAssembly build only, beside the C interface's headers
//
// This target's include path is the public include/ directory alone, so the
// REFramework plugin SDK is not reachable from it. That is what "external dep"
// above means, and it is why a reframework/ header that reaches API.hpp - at
// any depth - is excluded while the three that do not are compiled below.

#ifdef _WIN32
#include <windows.h>
#endif

#include "cameraunlock/ads/ads_fade.h"
#include "cameraunlock/ads/aim_mode.h"
#include "cameraunlock/ads/deferred_rig_lean.h"
#include "cameraunlock/ads/lean_handover.h"
#include "cameraunlock/camera/fov_axis.h"
#include "cameraunlock/camera/head_bones.h"
#include "cameraunlock/camera/lean_clamp.h"
#include "cameraunlock/camera/lean_line_sweep.h"
#include "cameraunlock/camera/viewmodel_fov.h"
#include "cameraunlock/camera/viewmodel_matrix.h"
#include "cameraunlock/camera/zoom_compensation.h"
#include "cameraunlock/camera/zoom_reference.h"
#include "cameraunlock/config/canonical_ini.h"
#include "cameraunlock/config/checked_file_writer.h"
#include "cameraunlock/config/config_concepts.g.h"
#include "cameraunlock/config/config_key_schema.g.h"
#include "cameraunlock/config/config_owner.h"
#include "cameraunlock/config/config_table.h"
#ifdef _WIN32
#include "cameraunlock/config/config_watcher.h"
#endif
#include "cameraunlock/config/defaults_file.h"
#include "cameraunlock/config/defaults_ini.h"
#include "cameraunlock/config/defaults_location.h"
#include "cameraunlock/config/head_tracking_config.h"
#include "cameraunlock/config/head_tracking_config_table.h"
#include "cameraunlock/config/hotkey_codec.h"
#include "cameraunlock/config/ini_editor.h"
#include "cameraunlock/config/ini_reader.h"
#include "cameraunlock/config/legacy_import.h"
#include "cameraunlock/config/player_list_codec.h"
#include "cameraunlock/config/value_codecs.h"
#include "cameraunlock/config/testing/ini_mutations.h"
#include "cameraunlock/config/value_guards.h"
#include "cameraunlock/data/position_data.h"
#include "cameraunlock/data/position_settings.h"
#include "cameraunlock/data/tracking_pose.h"
#include "cameraunlock/dev/directinput_state.h"
#include "cameraunlock/dev/gameinput_state.h"
#include "cameraunlock/dev/game_link.h"
#include "cameraunlock/diagnostics/crash_handler.h"
#include "cameraunlock/diagnostics/fail.h"
#include "cameraunlock/discovery/camera_discovery.h"
#include "cameraunlock/discovery/float_classifier.h"
#include "cameraunlock/discovery/probe_selection.h"
#include "cameraunlock/effects/follow_turn.h"
#include "cameraunlock/effects/head_follow_light.h"
#include "cameraunlock/gating/clock_gate.h"
#include "cameraunlock/hooks/hook_manager.h"
#include "cameraunlock/hooks/planted_jump.h"
#ifdef _WIN32
#include "cameraunlock/hooks/code_patch.h"
#include "cameraunlock/hooks/hook_or_point.h"
#include "cameraunlock/hooks/hw_breakpoint.h"
#include "cameraunlock/hooks/vtable_slot.h"
#endif
#include "cameraunlock/input/chord_hotkeys.h"
#include "cameraunlock/input/deferred_actions.h"
#include "cameraunlock/input/hotkey_poller.h"
#include "cameraunlock/input/hotkey_poller_swap.h"
#include "cameraunlock/input/key_binding_registration.h"
#include "cameraunlock/input/key_bindings.h"
#include "cameraunlock/input/key_names.g.h"
#include "cameraunlock/logging/file_log.h"
#include "cameraunlock/logging/log_limit.h"
#include "cameraunlock/math/angle_utils.h"
#include "cameraunlock/math/deadzone_utils.h"
#include "cameraunlock/math/finite_utils.h"
#include "cameraunlock/math/quat4.h"
#include "cameraunlock/math/rotation_utils.h"
#include "cameraunlock/math/smoothing_utils.h"
#include "cameraunlock/math/vec3.h"
#include "cameraunlock/memory/memory_view.h"
#include "cameraunlock/memory/word_scan.h"
#include "cameraunlock/memory/msvc_rtti.h"
#include "cameraunlock/memory/pattern_scanner.h"
#include "cameraunlock/memory/pe_image.h"
#include "cameraunlock/memory/pe_fingerprint.h"
#include "cameraunlock/memory/rtti_vtable.h"
#ifdef _WIN32
// SEH-only, so it #errors rather than degrading on a non-Windows build.
#include "cameraunlock/memory/safe_memory.h"
#include "cameraunlock/memory/x86_decode.h"
#include "cameraunlock/memory/x64_analysis.h"
#include "cameraunlock/memory/process_memory.h"
#include "cameraunlock/memory/heap_search.h"
#include "cameraunlock/memory/exe_mapper.h"
#endif
#include "cameraunlock/os/game_window.h"
#include "cameraunlock/os/module_paths.h"
#include "cameraunlock/os/win32.h"
#include "cameraunlock/processing/accela_filter.h"
#include "cameraunlock/processing/center_offset_manager.h"
#include "cameraunlock/processing/pose_interpolator.h"
#include "cameraunlock/processing/position_interpolator.h"
#include "cameraunlock/processing/position_processor.h"
#include "cameraunlock/processing/tracking_processor.h"
#include "cameraunlock/protocol/opentrack_packet.h"
#include "cameraunlock/protocol/polling_udp_receiver.h"
#include "cameraunlock/protocol/pose_jump_gate.h"
#include "cameraunlock/protocol/port_utils.h"
#include "cameraunlock/protocol/socket_types.h"
#include "cameraunlock/protocol/udp_receiver.h"
#include "cameraunlock/protocol/udp_socket.h"
#include "cameraunlock/re_engine/app_entries.h"
#include "cameraunlock/re_engine/discovery.h"
#include "cameraunlock/re_engine/exe.h"
#include "cameraunlock/re_engine/scene.h"
#include "cameraunlock/re_engine/tdb.h"
#include "cameraunlock/re_engine/tdb_reader.h"
#include "cameraunlock/reframework/game_window.h"
#include "cameraunlock/reframework/log_callback.h"
#include "cameraunlock/reframework/manager_probe_checks.h"
#include "cameraunlock/reframework/plugin_config.h"
#include "cameraunlock/reframework/plugin_config_table.h"
#include "cameraunlock/reframework/plugin_mod.h"
#include "cameraunlock/reframework/re_math.h"
#include "cameraunlock/reframework/rig_lean.h"
#include "cameraunlock/rendering/aim_ndc_projection.h"
#include "cameraunlock/rendering/aim_quat_projection.h"
#include "cameraunlock/rendering/crosshair_projection.h"
#include "cameraunlock/rendering/gui_marker_compensation.h"
#include "cameraunlock/rendering/hud_frame.h"
#include "cameraunlock/rendering/overlay_draw_list.h"
#include "cameraunlock/rendering/weapon_pass_axes.h"
#include "cameraunlock/rendering/world_reprojection.h"
#include "cameraunlock/time/frame_clock.h"
#include "cameraunlock/time/qpc_clock.h"
#include "cameraunlock/tracking/head_tracking_session.h"
#include "cameraunlock/tracking/tracking_mode.h"
#include "cameraunlock/unreal/ue_math.h"
#include "cameraunlock/unreal/ue_runtime.h"
#include "cameraunlock/unreal/crosshair_split.h"
#include "cameraunlock/unreal/split_layout.h"
#include "cameraunlock/unreal/ue_call.h"
#include "cameraunlock/unreal/ue_discovery.h"
#include "cameraunlock/unreal/ue_names.h"
#include "cameraunlock/unreal/ue_object_sweep.h"
#include "cameraunlock/unreal/ue_objects.h"
#include "cameraunlock/unreal/ue_params.h"
#include "cameraunlock/unreal/ue_reflection.h"
#include "cameraunlock/unreal/ue_screen.h"
#include "cameraunlock/unreal/umg_crosshair.h"
#include "cameraunlock/unreal/umg_translation_scale.h"

// A template is only compiled where it is instantiated, and nothing above instantiates one, so
// core's table over its own config type is instantiated here to hold it to this warning level.
template cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>
cameraunlock::config::HeadTrackingConfigTable<cameraunlock::HeadTrackingConfig>(
    std::initializer_list<cameraunlock::config::schema::Concept>);
template cameraunlock::config::ApplyReport cameraunlock::config::ApplyCanonical<cameraunlock::HeadTrackingConfig>(
    const cameraunlock::config::CanonicalIni&, const cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>&,
    cameraunlock::HeadTrackingConfig&);
template std::string cameraunlock::config::RenderCanonical<cameraunlock::HeadTrackingConfig>(
    const cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>&, const cameraunlock::HeadTrackingConfig&,
    const cameraunlock::config::RenderHeader&);
template std::string cameraunlock::config::RenderCanonicalFresh<cameraunlock::HeadTrackingConfig>(
    const cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>&, const cameraunlock::config::RenderHeader&);
template cameraunlock::config::detail::EffectiveApplyResult
cameraunlock::config::detail::ApplyCanonicalEffective<cameraunlock::HeadTrackingConfig>(
    const cameraunlock::config::CanonicalIni&, const cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>&,
    cameraunlock::HeadTrackingConfig&, const cameraunlock::HeadTrackingConfig&,
    const std::vector<cameraunlock::config::schema::Concept>&);
template std::string cameraunlock::config::detail::RenderCanonicalMigration<cameraunlock::HeadTrackingConfig>(
    const cameraunlock::config::ConfigTable<cameraunlock::HeadTrackingConfig>&, const cameraunlock::HeadTrackingConfig&,
    const cameraunlock::HeadTrackingConfig&, const cameraunlock::config::RenderHeader&);
#ifdef _WIN32
template class cameraunlock::config::ConfigOwner<cameraunlock::HeadTrackingConfig>;
template class cameraunlock::config::ConfigOwner<cameraunlock::reframework::PluginConfig>;
template class cameraunlock::config::ConfigWatcher<cameraunlock::HeadTrackingConfig>;
#endif
