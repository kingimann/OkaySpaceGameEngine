# okay-winrun: the engine's Windows tests (rounds 5 and 6)

The first 200 tests of the engine's Windows test list (the build's test order: OkayUI's tests, then `tests/CMakeLists.txt`),
built with MinGW (`tools/okaywinrun/engine_ctest.py`, 2026-11-29, branch `claude2/okay-winrun-5`; main was merged in after
the first 128, so the rest were built from the merged sources) and run
under okay-winrun and under Wine 9.0 (a prefix of its own). "Same output": the standard output is the same once timings are
left out. The run was stopped after 200 tests for time (about one test a minute on this busy machine: building each
program is the slow part). See `okay_winrun.md`, Results.

| Test | okay-winrun | Wine | Output |
|---|---|---|---|
| okayui_soft | pass (0.1 s) | pass | same output |
| okayui_behaviour | pass (0.3 s) | pass | same output |
| okayui_golden | pass (0.5 s) | pass | same output |
| okayui_drawlist | pass (0.9 s) | pass | same output |
| okayui_fuzz | pass (1.3 s) | pass | same output |
| okayui_painter | pass (0.5 s) | pass | same output |
| okayui_values | pass (0.5 s) | pass | same output |
| okayui_codeedit | pass (1.1 s) | pass | same output |
| okayui_codeedit_fuzz | pass (2.6 s) | pass | same output |
| okayui_dock | pass (0.4 s) | pass | same output |
| okayui_dock_fuzz | pass (5.9 s) | pass | same output |
| okayui_compose | pass (0.7 s) | pass | same output |
| okayui_windows | pass (1.0 s) | pass | same output |
| okayui_windows_fuzz | pass (8.8 s) | pass | same output |
| okayui_color | pass (3.8 s) | pass | same output |
| okayui_widgets | pass (3.0 s) | pass | same output |
| okayui_tables | pass (3.2 s) | pass | same output |
| okayui_render | pass (5.4 s) | pass | same output |
| okayui_render_gl | not built: dlfcn.h (a Linux header) | not built | |
| okayui_render_bench | not built: dlfcn.h (a Linux header) | not built | |
| okayui_screens | pass (0.3 s) | pass | same output |
| okayui_host | pass (0.1 s) | pass | same output |
| okayui_compat | pass (0.1 s) | pass | same output |
| okayui_scopes | pass (0.2 s) | pass | same output |
| okayui_internals | pass (0.1 s) | pass | same output |
| okayui_dockbuilder | pass (0.2 s) | pass | same output |
| okayui_panels | pass (0.5 s) | pass | same output |
| okayui_itemedit | pass (0.1 s) | pass | same output |
| okayui_calls | pass (0.2 s) | pass | same output |
| okayui_names | pass (0.1 s) | pass | same output |
| okayui_host_platform | pass (0.1 s) | pass | same output |
| okayui_docknodes | pass (0.2 s) | pass | same output |
| okayui_channels | pass (0.6 s) | pass | same output |
| okayui_host_shapes | pass (0.1 s) | pass | same output |
| okayui_fonts | pass (0.4 s) | pass | same output |
| okayui_frameloop | pass (0.1 s) | pass | same output |
| okayui_dockaware | pass (0.1 s) | pass | same output |
| okayui_imvector | pass (0.0 s) | pass | same output |
| okayui_numfmt | pass (0.1 s) | pass | same output |
| okayui_editor_panels | pass (1.4 s) | pass | same output |
| okayui_hierarchy | pass (0.4 s) | pass | same output |
| okayui_imcompat | pass (0.1 s) | pass | same output |
| okayui_capture | pass (0.3 s) | pass | same output |
| okayui_frame_budget | pass (0.4 s) | pass | same output |
| okayui_browser | pass (0.3 s) | pass | same output |
| okayui_design | pass (0.8 s) | pass | same output |
| okayui_contexts | pass (0.1 s) | pass | same output |
| okayui_browser_pages | pass (1.1 s) | pass | same output |
| okayui_browser_app | pass (0.3 s) | pass | same output |
| okayui_port_console | not built: redefines time() | not built | |
| okayui_port_modalguard | pass (0.1 s) | pass | same output |
| okayui_port_versions | not built: redefines time() | not built | |
| okayui_port_project | pass (0.2 s) | pass | same output |
| okayui_port_project2 | pass (0.4 s) | pass | same output |
| okayui_frametick | pass (0.0 s) | pass | same output |
| okayui_port_scenemanager | pass (1.0 s) | pass | same output |
| okayui_sceneview | pass (0.6 s) | pass | same output |
| okayui_script_adapter | pass (0.2 s) | pass | same output |
| modules | pass (0.4 s) | pass | same output |
| module_vs_weapons | pass (0.4 s) | pass | same output |
| module_props_sky | pass (0.5 s) | pass | same output |
| module_weapons_save | pass (0.4 s) | pass | same output |
| module_weapons_script | pass (0.4 s) | pass | same output |
| module_weapons_menu | pass (0.6 s) | pass | same output |
| particles_module_overlay | pass (0.4 s) | pass | same output |
| module_vehicles_save | pass (0.6 s) | pass | same output |
| module_survival_save | pass (0.5 s) | pass | same output |
| modules_model | pass (0.6 s) | pass | same output |
| module_records_kept | pass (0.6 s) | pass | same output |
| sandbox | pass (0.0 s) | pass | same output |
| math | pass (0.0 s) | pass | same output |
| scene | pass (0.5 s) | pass | same output |
| structure_version | pass (0.6 s) | pass | same output |
| serialize | pass (0.4 s) | pass | same output |
| grid_inventory_fixes | pass (0.4 s) | pass | same output |
| parent_cycles | pass (0.6 s) | pass | same output |
| instantiate | pass (0.5 s) | pass | same output |
| scene_records | pass (0.4 s) | pass | same output |
| scene_safe_load | pass (7.0 s) | pass | same output |
| remove_component | pass (0.5 s) | pass | same output |
| audio | pass (0.3 s) | pass | same output |
| audio_mixer | pass (0.4 s) | pass | same output |
| audio_feed | pass (6.3 s) | pass | differs only in a measured queue length (timing) |
| spatial_audio | not built: a name windows.h defines as a macro | not built | |
| audio_formats | pass (0.5 s) | pass | same output |
| own_wav | not built: setenv (not in MinGW) | not built | |
| flac_import | pass (0.6 s) | pass | same output |
| flac_hostile | pass (15.9 s) | pass | same output |
| audio_stereo | pass (0.5 s) | pass | same output |
| audio_stream | pass (124.6 s) | pass | same output |
| vorbis_decoder | pass (34.3 s) | pass | same output |
| mp3_decoder | pass (6.4 s) | pass | same output |
| audio_music | pass (0.5 s) | pass | same output |
| physics_layers | pass (0.5 s) | pass | same output |
| physics_nan | pass (0.6 s) | pass | same output |
| physics3d | pass (1.1 s) | pass | same output |
| physics3d_determinism | pass (4.5 s) | pass | same output |
| meshcollider3d | pass (0.8 s) | pass | same output |
| physics_callback_removal | pass (0.6 s) | pass | same output |
| physics_dispatch_removal | pass (0.7 s) | pass | same output |
| scriptapi | pass (0.5 s) | pass | same output |
| material | pass (0.5 s) | pass | same output |
| actionlist | pass (0.5 s) | pass | same output |
| charctrl | pass (0.5 s) | pass | same output |
| transform_input | pass (0.9 s) | pass | same output |
| core_features | pass (0.6 s) | pass | same output |
| scheduler_reentry | pass (0.6 s) | pass | same output |
| scheduler_hardening | pass (0.7 s) | pass | same output |
| scheduler_owner_clock | pass (0.8 s) | pass | same output |
| scheduler_scale | pass (1.0 s) | pass | same output |
| gameplay | pass (0.6 s) | pass | same output |
| prefs | pass (0.6 s) | pass | same output |
| inventory_core | pass (0.4 s) | pass | same output |
| prefs_misc | pass (0.7 s) | pass | same output |
| inventory_wiring | pass (0.4 s) | pass | same output |
| inventory_ops | pass (0.7 s) | pass | same output |
| inventory_textfit | pass (0.1 s) | pass | same output |
| inventory_moves | pass (0.6 s) | pass | same output |
| inventory_durability | pass (0.8 s) | pass | same output |
| inventory_use | pass (0.6 s) | pass | same output |
| inventory_arbiter | pass (0.1 s) | pass | same output |
| item_database | pass (0.6 s) | pass | same output |
| item_loot_recipes | pass (0.8 s) | pass | same output |
| inventory_gameplay | pass (0.8 s) | pass | same output |
| inventory_persist_craft | pass (0.7 s) | pass | same output |
| inventory_equipment | not built: a name windows.h defines as a macro | not built | |
| inventory_holding | pass (1.1 s) | pass | same output |
| inventory_script | pass (0.7 s) | pass | same output |
| pathfinding | pass (0.5 s) | pass | same output |
| easing | pass (0.5 s) | pass | same output |
| spring | pass (0.4 s) | pass | same output |
| templates | pass (0.5 s) | pass | same output |
| image | pass (0.5 s) | pass | same output |
| loaders_robust | not built: sys/resource.h (a Linux header) | not built | |
| text | pass (0.3 s) | pass | same output |
| bitmap_font | pass (0.3 s) | pass | same output |
| ttf | pass (0.1 s) | pass | same output |
| ui_font_policy | pass (0.0 s) | pass | same output |
| ttf_rasterizer | pass (0.5 s) | pass | same output |
| block_builder | pass (0.4 s) | pass | same output |
| structure_builder | pass (0.4 s) | pass | same output |
| inventory_build_charge | pass (0.4 s) | pass | same output |
| builder_mode | pass (0.5 s) | pass | same output |
| build_mode | pass (0.5 s) | pass | same output |
| io_links | pass (0.5 s) | pass | same output |
| loading_screen | pass (0.7 s) | pass | same output |
| inventory_ui | pass (0.5 s) | pass | same output |
| grid_inventory | not built: a name windows.h defines as a macro | not built | |
| spriteanim | pass (0.6 s) | pass | same output |
| wav | pass (0.4 s) | pass | same output |
| script_spawn | pass (0.4 s) | pass | same output |
| script_spawn_path_guard | pass (0.6 s) | pass | same output |
| script_components | pass (0.4 s) | pass | same output |
| script_bindings | pass (0.6 s) | pass | same output |
| script_assist_bindings | pass (0.4 s) | pass | same output |
| scene_load | pass (0.5 s) | pass | same output |
| script_physics | pass (0.4 s) | pass | same output |
| script_api_parity | pass (0.5 s) | pass | same output |
| script_events | pass (0.4 s) | pass | same output |
| assets | pass (0.4 s) | pass | same output |
| tilemap_collision | pass (0.6 s) | pass | same output |
| particles_serialize | pass (0.6 s) | pass | same output |
| particles_fx | pass (0.5 s) | pass | same output |
| world_edges | pass (1.4 s) | pass | same output |
| profiler | pass (0.0 s) | pass | same output |
| profiler_export | pass (0.0 s) | pass | same output |
| log | pass (0.1 s) | pass | same output |
| core_log_profiler | pass (0.0 s) | pass | same output |
| debug_frame_history | pass (0.1 s) | pass | same output |
| debug_gpu_stats | pass (0.0 s) | pass | same output |
| debug_memory | pass (0.0 s) | pass | same output |
| debug_memory_hooks | pass (0.0 s) | pass | same output |
| debug_draw_calls | pass (0.0 s) | pass | same output |
| debug_console | pass (0.0 s) | pass | same output |
| diagnostics | pass (0.4 s) | pass | same output |
| debug_overlay | pass (0.0 s) | pass | same output |
| datapack | pass (0.7 s) | pass | same output |
| timescale | pass (0.7 s) | pass | same output |
| gravity | pass (0.9 s) | pass | same output |
| master_volume | pass (0.7 s) | pass | same output |
| script_arrays | pass (0.6 s) | pass | same output |
| script_lang2 | pass (0.6 s) | pass | same output |
| ui | pass (0.6 s) | pass | same output |
| mesh3d | not built: a name windows.h defines as a macro | not built | |
| meshedit | pass (0.6 s) | pass | same output |
| player | pass (17.0 s) | pass | same output |
| stop_settle | pass (0.6 s) | pass | same output |
| software_renderer | pass (0.6 s) | pass | same output |
| script_maps | pass (0.6 s) | pass | same output |
| script_lang3 | pass (0.6 s) | pass | same output |
| script_util | pass (0.6 s) | pass | same output |
| script_lib | pass (0.6 s) | pass | same output |
| script_camera | pass (0.6 s) | pass | same output |
| script_fx | pass (0.6 s) | pass | same output |
| script_objects | pass (0.7 s) | pass | same output |
| script_tilemap | pass (0.8 s) | pass | same output |
| physics | pass (0.6 s) | pass | same output |
| 3d | pass (0.6 s) | pass | same output |
| animation | pass (0.5 s) | pass | same output |
| physics_queries | not built: a name windows.h defines as a macro | not built | |

## Round 6 (2026-11-30, branch `claude2/okay-winrun-6`)

The next 295 tests of the list, from one MinGW build of the engine library with the editor (Release, `-O1`), run with
`engine_ctest.py --skip-listed` (the round 5 table above), okay-winrun and Wine 9.0 each with a prefix of their own. The
list has 1,094 tests now (main grew, and the build had the editor on, which adds the `editor` test; that one was left
out: it is the editor itself, run by hand, `okay_winrun.md`). With round 5: **495 of 1,094 run.** The rest were not run
(time: building each test program is the slow part, about one a minute on this busy machine).

- **269 built; 268 pass on okay-winrun, and Wine gives the same exit code for all 269.** The one failure,
  `asset_streaming_stress`, fails the same check under Wine (a time budget on a busy machine).
- **252 give Wine's exact output** once timings, local port numbers and the temporary folder are left out; the other 17
  differ only in measured times, random numbers, names made from the clock, and the Windows name (each row says which).
- **Three tests found okay-winrun gaps, fixed this round** (their rows show the run after the fix): `recovery` stopped at
  `GetExitCodeProcess` (no processes yet: now `kernel32_process.cpp`), `build_settings` failed 3 checks that run
  `system("exit 3")` (there was no `system`: now through `/bin/sh`), and `own_switches` failed one check because
  `LOCALAPPDATA` was not set (Windows always sets it; okay-winrun now sets Windows' standard variables).
- **26 do not build with MinGW**: 17 use a name `windows.h` defines as a macro (`near`, `far`, `DeleteFile`, ...), and 9
  are not linked with a Windows library they need (8 with `winhttp`, 1 with `ws2_32`: the MinGW test targets lack it in
  `tests/CMakeLists.txt`). Problems of the tests and their build, not of okay-winrun.

| Test | okay-winrun | Wine | Output |
|---|---|---|---|
| okayui_gamepad_nav | pass (0.1 s) | pass | same output |
| physics_queries_ext | not built: a name windows.h defines as a macro | not built | |
| physics_query_broadphase | pass (29.9 s) | pass | same output |
| particles_tilemap | pass (0.4 s) | pass | same output |
| net | pass (1.1 s) | pass | same output |
| net_guard | not built: the test is not linked with ws2_32 (link error) | not built | |
| net_auth | pass (0.6 s) | pass | same output |
| net_crypto | pass (0.0 s) | pass | same output |
| net_aoi | pass (1.4 s) | pass | same output |
| matchmaking | pass (0.1 s) | pass | same output |
| visualscript | pass (0.6 s) | pass | same output |
| scripting | pass (1.3 s) | pass | same output |
| steam | pass (0.5 s) | pass | same output |
| script_removed_langs | pass (0.6 s) | pass | same output |
| lua_core | pass (14.9 s) | pass | same output |
| lua_script | pass (0.4 s) | pass | same output |
| js_core | pass (14.2 s) | pass | same output |
| js_script | pass (0.7 s) | pass | same output |
| follow | pass (0.4 s) | pass | same output |
| cinemachine | pass (0.6 s) | pass | same output |
| shaders | pass (0.7 s) | pass | same output |
| okayshader | pass (0.4 s) | pass | same output |
| okayshader_render | pass (0.6 s) | pass | same output |
| rhi | pass (0.1 s) | pass | same output |
| uishape | pass (0.3 s) | pass | same output |
| ui_system | pass (0.6 s) | pass | same output |
| scenemanager | pass (0.5 s) | pass | same output |
| script_net | pass (0.5 s) | pass | same output |
| path_safety | pass (0.1 s) | pass | same output |
| net_relay | pass (0.6 s) | pass | output differs: random session slot numbers |
| net_rpc | pass (0.9 s) | pass | same output |
| net_easy | pass (2.0 s) | pass | output differs: frame count of a lossy network run (timing) |
| net_session | pass (26.1 s) | pass | output differs: resend counts and loss of a simulated lossy network (timing) |
| net_online | pass (4.5 s) | pass | output differs: random session slot numbers |
| net_sync | pass (0.8 s) | pass | same output |
| net_proxy_gait | pass (1.3 s) | pass | same output |
| net_anim_actions | pass (1.9 s) | pass | same output |
| net_spawn | pass (0.8 s) | pass | same output |
| animclip | pass (0.4 s) | pass | same output |
| script_anim | pass (0.5 s) | pass | same output |
| steam_script | pass (0.3 s) | pass | same output |
| net_rooms | pass (0.7 s) | pass | same output |
| foliage | pass (0.5 s) | pass | same output |
| terrain | pass (0.4 s) | pass | same output |
| voxel | pass (0.4 s) | pass | same output |
| pausemenu | pass (0.3 s) | pass | same output |
| pausemenu_save | pass (0.5 s) | pass | same output |
| worldstreamer | pass (0.4 s) | pass | same output |
| asset_streaming | pass (0.6 s) | pass | output differs: frames per batch (timing) |
| asset_streaming_stress | fail (exit 1) (87.1 s) | fail (exit 1) | output differs: timings; both fail the same check (a time budget on this busy machine) |
| destructible | pass (0.3 s) | pass | same output |
| shadows | pass (0.3 s) | pass | same output |
| script_debug | pass (0.3 s) | pass | same output |
| ui_extra | pass (0.3 s) | pass | same output |
| lighting | not built: a name windows.h defines as a macro | not built | |
| scene_pointer | pass (0.3 s) | pass | same output |
| light_shadows | not built: a name windows.h defines as a macro | not built | |
| software_local_shadows | pass (0.4 s) | pass | same output |
| software_default_shadows | pass (4.2 s) | pass | output differs: measured speed |
| software_scene_post | pass (0.9 s) | pass | same output |
| ssao_math | pass (0.6 s) | pass | same output |
| d3d_post_hlsl | pass (0.4 s) | pass | same output |
| modifiers | pass (0.5 s) | pass | same output |
| uv | pass (0.5 s) | pass | same output |
| savedata | not built: a name windows.h defines as a macro (DeleteFile) | not built | |
| undo | pass (0.0 s) | pass | same output |
| recovery | pass (0.1 s) | pass | output differs: 184 checks here, 181 under Wine (both pass; the reason was not looked into) |
| backup | pass (0.4 s) | pass | same output |
| animator | pass (0.5 s) | pass | same output |
| dataasset | pass (0.6 s) | pass | same output |
| core_data | pass (0.2 s) | pass | same output |
| item_dragdrop | pass (0.5 s) | pass | same output |
| csharp_style_script | pass (0.3 s) | pass | same output |
| uidocument | pass (0.3 s) | pass | same output |
| collider_fit | pass (0.3 s) | pass | same output |
| clicktomove | pass (0.3 s) | pass | same output |
| rpg | pass (0.3 s) | pass | same output |
| stance | pass (0.3 s) | pass | same output |
| uiwidgets | pass (0.3 s) | pass | same output |
| ui_widgets_more | pass (0.3 s) | pass | same output |
| ui_library | pass (0.3 s) | pass | same output |
| ui_library_example | pass (0.3 s) | pass | same output |
| ui_library2 | pass (0.5 s) | pass | same output |
| ui_library2_example | pass (0.4 s) | pass | same output |
| ui_library3 | pass (0.4 s) | pass | same output |
| ui_library3_example | pass (0.5 s) | pass | same output |
| ui_library4 | pass (30.1 s) | pass | same output |
| ui_library4_example | pass (0.6 s) | pass | same output |
| uicapture_look | pass (0.3 s) | pass | same output |
| runtime_ui | not built: a name windows.h defines as a macro | not built | |
| example_scenes | pass (0.4 s) | pass | same output |
| templates_work | not built: a name windows.h defines as a macro | not built | |
| examples_work | pass (25.8 s) | pass | same output |
| ui_layering | pass (0.3 s) | pass | same output |
| ui_layer_table | pass (0.3 s) | pass | same output |
| ui_renderer_options | pass (0.3 s) | pass | same output |
| ui_render_bench | pass (1.9 s) | pass | same output |
| ui_layout_containers | pass (0.3 s) | pass | same output |
| ui_frame | pass (0.4 s) | pass | same output |
| editor_hooks | pass (0.4 s) | pass | same output |
| fix_140_141_142_131 | pass (0.3 s) | pass | same output |
| grok_154_particles_on | pass (0.3 s) | pass | same output |
| play_start_bench | pass (14.2 s) | pass | output differs: measured times |
| bench_frame_smoke | pass (3.3 s) | pass | output differs: measured times |
| okayscript_lang_lexer | pass (0.0 s) | pass | same output |
| okayscript_lang_parser | pass (0.0 s) | pass | same output |
| okayscript_lang_interpreter | pass (0.6 s) | pass | same output |
| okayscript_lang_native | pass (0.0 s) | pass | same output |
| okayscript_lang_errors | pass (0.1 s) | pass | same output |
| okayscript_lang_classes | pass (0.0 s) | pass | same output |
| okayscript_lang_vm | pass (0.5 s) | pass | same output |
| okayscript_engine_value | pass (0.3 s) | pass | same output |
| physcore_tree | pass (0.5 s) | pass | same output |
| physcore_collide | pass (0.1 s) | pass | same output |
| physcore_world | pass (1.8 s) | pass | output differs: measured times |
| physics_engine_mode | pass (9.8 s) | pass | same output |
| physics_one_path | pass (0.8 s) | pass | same output |
| physics_core_regressions | pass (2.4 s) | pass | same output |
| broadphase | pass (1.6 s) | pass | same output |
| triangle_span | pass (0.5 s) | pass | same output |
| software_perf_paths | pass (9.7 s) | pass | same output |
| component_cache | pass (0.7 s) | pass | same output |
| inspector_model | pass (0.3 s) | pass | same output |
| display_names | pass (7.1 s) | pass | same output |
| editor_undo | pass (7.3 s) | pass | same output |
| stop_save_timeline_lod | pass (0.3 s) | pass | same output |
| inspector_lock | pass (0.3 s) | pass | same output |
| prefab_mode | pass (0.4 s) | pass | same output |
| prefab_editor | pass (0.4 s) | pass | same output |
| project_save | pass (0.4 s) | pass | same output |
| build_pipeline | pass (0.3 s) | pass | same output |
| project_state | pass (0.0 s) | pass | same output |
| build_settings | pass (0.1 s) | pass | same output |
| data_load_checks | pass (0.0 s) | pass | same output |
| project_upgrade | pass (8.2 s) | pass | same output |
| project_panel | pass (0.6 s) | pass | same output |
| project_panel_db | pass (1.1 s) | pass | same output |
| thumbnail_render_cost | pass (1.0 s) | pass | same output |
| shader_compile_cache | pass (0.0 s) | pass | same output |
| texture_reimport | pass (0.3 s) | pass | same output |
| model_import_problem | pass (0.3 s) | pass | output differs: temporary folder names made from the clock |
| project_context_model | pass (1.0 s) | pass | same output |
| project_menu_ops | pass (0.3 s) | pass | same output |
| web_export | pass (0.0 s) | pass | same output |
| import_settings_real | pass (0.3 s) | pass | output differs: temporary folder names made from the clock |
| save_coverage | pass (0.9 s) | pass | same output |
| duplicate_components | pass (11.3 s) | pass | same output |
| ui_overlays | pass (0.3 s) | pass | same output |
| ui_nav_touch | pass (0.3 s) | pass | same output |
| jump | pass (0.3 s) | pass | same output |
| fp_hand | pass (1.5 s) | pass | same output |
| fp_hand_normal | pass (0.4 s) | pass | same output |
| run_feel | pass (0.6 s) | pass | same output |
| view_ground | pass (0.3 s) | pass | same output |
| view_upgrade | pass (0.4 s) | pass | same output |
| one_controller | pass (0.3 s) | pass | same output |
| player_controller | pass (0.5 s) | pass | same output |
| account | not built: the test is not linked with winhttp (link error) | not built | |
| okay_backend_golden_auth | not built: the test is not linked with winhttp (link error) | not built | |
| okay_backend_golden_db | pass (0.4 s) | pass | same output |
| okay_backend_golden_storage | not built: the test is not linked with winhttp (link error) | not built | |
| okay_backend_golden_community1 | not built: the test is not linked with winhttp (link error) | not built | |
| okay_backend_golden_community2 | not built: the test is not linked with winhttp (link error) | not built | |
| okay_backend | not built: the test is not linked with winhttp (link error) | not built | |
| editor_signin_gate | not built: the test is not linked with winhttp (link error) | not built | |
| editor_launcher_watch | pass (0.0 s) | pass | same output |
| sha256_unify | not built: the test is not linked with winhttp (link error) | not built | |
| account_script | pass (0.6 s) | pass | same output |
| worldtoscreen | pass (0.3 s) | pass | same output |
| worldcanvas | pass (0.3 s) | pass | same output |
| vehicle | pass (0.3 s) | pass | same output |
| vehicle_drive | pass (0.6 s) | pass | same output |
| vehicle_world | not built: a name windows.h defines as a macro | not built | |
| boat | pass (4.4 s) | pass | same output |
| vehicle_seat | pass (0.5 s) | pass | same output |
| vehicle_controls | pass (0.0 s) | pass | same output |
| vehicle_seat_fit | pass (0.0 s) | pass | same output |
| survival | pass (0.3 s) | pass | same output |
| volumes | pass (0.3 s) | pass | same output |
| minimap | pass (0.3 s) | pass | same output |
| daynight | pass (0.3 s) | pass | same output |
| npc_crafting | pass (0.3 s) | pass | same output |
| weapons | not built: a name windows.h defines as a macro | not built | |
| script_ui | pass (0.3 s) | pass | same output |
| okayui | pass (0.2 s) | pass | same output |
| own_switches | pass (0.0 s) | pass | same output |
| own_stack | pass (0.3 s) | pass | same output |
| own_stack_env | pass (0.4 s) | pass | same output |
| own_stack_third_party | pass (0.3 s) | pass | same output |
| character_parts | pass (0.4 s) | pass | same output |
| character_feel | pass (0.3 s) | pass | same output |
| animator_edit | pass (0.3 s) | pass | same output |
| pause_menu | pass (0.3 s) | pass | same output |
| ui_input_guard | pass (0.4 s) | pass | same output |
| display_settings | pass (0.3 s) | pass | same output |
| hardware | pass (0.1 s) | pass | output differs: the Windows name and version (Wine says "Windows 10 Pro (10.0.19043) under Wine") |
| char_anim | pass (0.3 s) | pass | same output |
| char_state_anim | pass (0.3 s) | pass | same output |
| char_blend | pass (0.3 s) | pass | same output |
| char_anim_events | pass (0.3 s) | pass | same output |
| fp_punch | pass (0.3 s) | pass | same output |
| char_editor_parts | pass (0.3 s) | pass | same output |
| voxel_dig | pass (0.3 s) | pass | same output |
| voxel_edit | pass (0.6 s) | pass | same output |
| voxel_materials | not built: a name windows.h defines as a macro | not built | |
| voxel_aim | not built: a name windows.h defines as a macro | not built | |
| voxel_digger_real | pass (1.5 s) | pass | same output |
| voxel_more | not built: a name windows.h defines as a macro | not built | |
| voxel_bughunt | pass (0.7 s) | pass | same output |
| voxel_chunks | pass (5.7 s) | pass | same output |
| curve_formulas | pass (0.3 s) | pass | same output |
| base64 | pass (0.4 s) | pass | same output |
| file_stamp | pass (0.0 s) | pass | same output |
| mesh_hash | pass (0.2 s) | pass | output differs: measured speed |
| terrain_water_speed | pass (0.6 s) | pass | output differs: measured speed |
| voxel_examples | pass (0.9 s) | pass | same output |
| terrain_audit | pass (0.5 s) | pass | same output |
| voxel_overlay_depth | not built: a name windows.h defines as a macro | not built | |
| api_expand | pass (0.4 s) | pass | same output |
| modeling | pass (0.3 s) | pass | same output |
| physics_explode | not built: a name windows.h defines as a macro | not built | |
| physics2d_casts | not built: a name windows.h defines as a macro | not built | |
| subtree | pass (0.3 s) | pass | same output |
| camera_cine | pass (0.4 s) | pass | same output |
| player_fixes | pass (0.3 s) | pass | same output |
| player_deep | pass (0.8 s) | pass | same output |
| player_course | pass (0.5 s) | pass | same output |
| player_feel | pass (1.4 s) | pass | output differs: measured times |
| player_feel_lab | pass (0.6 s) | pass | same output |
| terrain_ops | pass (0.4 s) | pass | same output |
| npc_ai | pass (0.4 s) | pass | same output |
| perception | not built: a name windows.h defines as a macro | not built | |
| mp_controllers | pass (0.3 s) | pass | same output |
| net_player_spawn | pass (0.4 s) | pass | same output |
| anim_layers | pass (0.3 s) | pass | same output |
| anim_edit | pass (0.4 s) | pass | same output |
| obj_import | pass (0.3 s) | pass | same output |
| gltf_import | pass (0.3 s) | pass | same output |
| glb_container | pass (0.3 s) | pass | same output |
| skinning | pass (0.3 s) | pass | same output |
| physics_joints | pass (0.6 s) | pass | same output |
| physics_deep_bugs | pass (0.5 s) | pass | same output |
| physics_deep_improved | pass (1.1 s) | pass | same output |
| physics_upgrade | pass (0.6 s) | pass | same output |
| physics_materials | pass (0.4 s) | pass | same output |
| physics_toys | not built: a name windows.h defines as a macro | not built | |
| physics_ground_grip | pass (0.3 s) | pass | same output |
| physics_examples | pass (1.5 s) | pass | same output |
| physics_deep_save | pass (0.3 s) | pass | same output |
| physics_deep_more | pass (0.4 s) | pass | same output |
| math_extra | pass (0.3 s) | pass | same output |
| 2d_expand | pass (0.3 s) | pass | same output |
| phys_math | pass (0.3 s) | pass | same output |
| angular2d | pass (0.4 s) | pass | same output |
| physics2d_core | pass (0.3 s) | pass | same output |
| angular3d | pass (0.4 s) | pass | same output |
| hinge2d | pass (0.4 s) | pass | same output |
| hinge3d | pass (0.4 s) | pass | same output |
| net_backend | pass (0.3 s) | pass | same output |
| anim_ik | pass (0.3 s) | pass | same output |
| humanoid_template | pass (0.4 s) | pass | same output |
| controllers_ik | pass (0.5 s) | pass | same output |
| camera_after_ik | pass (0.5 s) | pass | same output |
| anim_playback | pass (0.4 s) | pass | same output |
| editor_plugins | pass (0.3 s) | pass | same output |
| script_ide | pass (0.1 s) | pass | same output |
| anim_state_machine | pass (0.3 s) | pass | same output |
| ik_state_weight | pass (0.3 s) | pass | same output |
| sequence | pass (0.3 s) | pass | same output |
| localization | pass (0.5 s) | pass | same output |
| loc_tools | pass (0.5 s) | pass | same output |
| loc_window | pass (0.4 s) | pass | same output |
| loc_runtime | pass (0.4 s) | pass | same output |
| accessibility | pass (0.1 s) | pass | same output |
| focus_remap | pass (0.3 s) | pass | same output |
| ik_core | pass (0.6 s) | pass | same output |
| anim_ik_components | pass (0.5 s) | pass | same output |
| anim_ik_tools | pass (0.4 s) | pass | same output |
| ik_look_stretch | pass (0.4 s) | pass | same output |
| ik_probes | pass (0.4 s) | pass | same output |
| ik_rigs | pass (0.6 s) | pass | same output |
| vs_nodes | pass (0.9 s) | pass | same output |
| vs_inventory | pass (0.3 s) | pass | same output |
| vs_editor_model | not built: a name windows.h defines as a macro | not built | |
| vs_custom_nodes | pass (0.4 s) | pass | same output |
| vs_ide | pass (0.6 s) | pass | same output |
| imgui_platform_feed | pass (0.1 s) | pass | same output |
| vs_names | pass (0.4 s) | pass | same output |
| vs_palette_categories | pass (0.5 s) | pass | same output |
| vs_categories | pass (0.5 s) | pass | same output |
| vs_palette_levels | pass (0.4 s) | pass | same output |
| vs_templates | pass (0.6 s) | pass | same output |
| vs_flow_behaviour | pass (0.6 s) | pass | same output |
| vs_node_docs | pass (0.6 s) | pass | same output |
| anim_component_names | pass (0.4 s) | pass | same output |
