# Every test in this folder gets the ctest label module:<name> from the tests= patterns of engine/modules/*/module.okaymodule
# (module:core when no module claims it): run one module's tests with  ctest -L module:physics3d . Deferred to the end of
# this file, so tests added anywhere below are labelled (cmake/OkayModules.cmake). Needs CMake 3.19; older ones skip it.
if(COMMAND okay_modules_label_tests AND NOT CMAKE_VERSION VERSION_LESS 3.19)
    cmake_language(DEFER CALL okay_modules_label_tests)
endif()

# Engine modules (docs/engine/modular_engine.md): the manifest parser, the module registry and the list the build generated.
add_executable(test_modules test_modules.cpp)
target_link_libraries(test_modules PRIVATE okay::engine)
add_test(NAME modules COMMAND test_modules)

# module:weapons — visual-script weapon nodes come from the node registry.
add_executable(test_module_vs_weapons test_module_vs_weapons.cpp)
target_link_libraries(test_module_vs_weapons PRIVATE okay::engine)
add_test(NAME module_vs_weapons COMMAND test_module_vs_weapons)

# Review fix: first use of the module registry from many threads at once (uses <thread>, so not built for Windows).
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_module_registry_threads test_module_registry_threads.cpp)
    target_link_libraries(test_module_registry_threads PRIVATE okay::engine Threads::Threads)
    add_test(NAME module_registry_threads COMMAND test_module_registry_threads)
endif()

# module:sky_weather — DayNightCycle's property table is registered by that module.
add_executable(test_module_props_sky test_module_props_sky.cpp)
target_link_libraries(test_module_props_sky PRIVATE okay::engine)
add_test(NAME module_props_sky COMMAND test_module_props_sky)

add_executable(test_module_weapons_save test_module_weapons_save.cpp)
target_link_libraries(test_module_weapons_save PRIVATE okay::engine)
add_test(NAME module_weapons_save COMMAND test_module_weapons_save)

add_executable(test_module_weapons_script test_module_weapons_script.cpp)
target_link_libraries(test_module_weapons_script PRIVATE okay::engine)
add_test(NAME module_weapons_script COMMAND test_module_weapons_script)

add_executable(test_module_weapons_menu test_module_weapons_menu.cpp)
target_link_libraries(test_module_weapons_menu PRIVATE okay::engine)
add_test(NAME module_weapons_menu COMMAND test_module_weapons_menu)

add_executable(test_particles_module_overlay test_particles_module_overlay.cpp)
target_link_libraries(test_particles_module_overlay PRIVATE okay::engine)
add_test(NAME particles_module_overlay COMMAND test_particles_module_overlay)

add_executable(test_module_vehicles_save test_module_vehicles_save.cpp)
target_link_libraries(test_module_vehicles_save PRIVATE okay::engine)
add_test(NAME module_vehicles_save COMMAND test_module_vehicles_save)

add_executable(test_module_survival_save test_module_survival_save.cpp)
target_link_libraries(test_module_survival_save PRIVATE okay::engine)
add_test(NAME module_survival_save COMMAND test_module_survival_save)
# Project Settings > Modules: the model behind the page (editor/ModulesModel.hpp) and the project file line, no drawing.
add_executable(test_modules_model test_modules_model.cpp)
target_link_libraries(test_modules_model PRIVATE okay::engine)
target_include_directories(test_modules_model PRIVATE ${PROJECT_SOURCE_DIR}/editor)
add_test(NAME modules_model COMMAND test_modules_model)
# scripts/check_modules.py (the module dependency check) on a made-up tree.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME check_modules_script COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_check_modules.py
             ${PROJECT_SOURCE_DIR}/scripts/check_modules.py)
    # scripts/module_sizes.py (bytes of each module in a linked program) on a made-up linker map.
    add_test(NAME module_sizes_script COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_module_sizes.py
             ${PROJECT_SOURCE_DIR}/scripts/module_sizes.py)
    # scripts/web_package.py (the web game folder: index.html, the gzip program and game pack, the itch.io zip) on a made-up build.
    add_test(NAME web_package_script COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_web_package.py
             ${PROJECT_SOURCE_DIR}/scripts/web_package.py)
endif()
# Review fix: a record whose module is off, or has no reader, is kept by load then save (all six gated records).
add_executable(test_module_records_kept test_module_records_kept.cpp)
target_link_libraries(test_module_records_kept PRIVATE okay::engine)
add_test(NAME module_records_kept COMMAND test_module_records_kept)

# Our own model readers are the default since 2026-11-17 (owner approval). Tests that check "what a build does with nothing set"
# get OKAY_EXPECT_OWN_READERS when every model reader option is ON (the default; NDO is a seam and stays OFF, so it is not listed).
# FBX is not in the list: its option (OKAY_OWN_FBX) was deleted with ufbx and our FBX reader is always on. Listing it made the
# undefined option count as OFF, so no build got OKAY_EXPECT_OWN_READERS (own_stack, own_dispatch_c/_d/_gap went red).
set(_okay_all_readers_on TRUE)
foreach(_f COLLADA 3DS BVH OFF SMD MD5 MS3D ASE BLEND 3MF AMF X3D DXF LWO MD2 MD3 IRRMESH B3D X AC3D OGRE XGL IRR NFF TER MDC HMP CSM
        Q3D RAW IQM COB PMX LWS OGREBIN ZAE XML LXO)
    if(NOT OKAY_OWN_${_f})
        set(_okay_all_readers_on FALSE)
    endif()
endforeach()

# The tests folder as an absolute path, for tests that read source files next to them. __FILE__ is relative to the
# build folder in some builds (the MinGW cross build gives "../tests/x.cpp"), so it cannot be used to find them.
add_compile_definitions(OKAY_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# The sandbox the file-writing tests run in (temp folder as working and save folder; guard against writes into the source tree)
add_executable(test_sandbox test_sandbox.cpp)
target_link_libraries(test_sandbox PRIVATE okay::engine)
add_test(NAME sandbox COMMAND test_sandbox)

add_executable(test_math test_math.cpp)
target_link_libraries(test_math PRIVATE okay::engine)
add_test(NAME math COMMAND test_math)

add_executable(test_scene test_scene.cpp)
target_link_libraries(test_scene PRIVATE okay::engine)
add_test(NAME scene COMMAND test_scene)

# Scene::StructureVersion changes only when the hierarchy does (animation caches key on it)
add_executable(test_structure_version test_structure_version.cpp)
target_link_libraries(test_structure_version PRIVATE okay::engine)
add_test(NAME structure_version COMMAND test_structure_version)

# scripts/versions_index.py maintains the release feed's versions.json (release channels).
find_program(OKAY_PYTHON NAMES python3 python)
if(OKAY_PYTHON)
    add_test(NAME versions_index COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/versions_index.py --self-test)
    # scripts/dev_index.py maintains dev/versions.json, the list of test builds (the dev channel; docs/release/release_channels.md "Test builds").
    add_test(NAME dev_index COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/dev_index.py --self-test)
    # scripts/install_manifest.py writes the per-file list the launcher's "Verify files" checks an install against.
    add_test(NAME install_manifest COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/install_manifest.py --self-test)
    # scripts/run_windows_tests.py runs the cross-compiled tests on the Windows runner; its self-test includes printing a
    # test's non-ASCII output to a cp1252 console without stopping the run.
    add_test(NAME run_windows_tests_script COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/run_windows_tests.py --self-test)
    # SDL use may only go down: fails and lists the words when a file uses more SDL than tests/data/sdl_ratchet.json
    # (docs/platform/platform_layer.md). Reads the working tree, so it sees an uncommitted new SDL call too.
    add_test(NAME sdl_ratchet COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/sdl_inventory.py --ratchet)
    # scripts/main_position.sh: a build's place on main (mainCount in both lists, OKAY_MAIN_COUNT in the launcher), on a throw-away git repository.
    find_program(OKAY_GIT_FOR_TESTS git)
    if(OKAY_GIT_FOR_TESTS AND NOT WIN32)
        add_test(NAME main_position COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/main_position.sh --self-test)
    endif()
    # The systems list (docs/SYSTEMS.md) made by scripts/gen_feature_map.py: temp folders only.
    add_test(NAME gen_feature_map_script COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/tests/test_gen_feature_map.py)
    # Which changes start a test build (.github/workflows/test-build-on-push.yml): docs, tests and CI alone start none.
    add_test(NAME engine_changed_script COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/engine_changed.py --self-test)
    # The collaboration scripts (docs/process/collaboration.md): throw-away git repos only, no GitHub, no feature map.
    find_program(OKAY_GIT NAMES git)
    if(OKAY_GIT)
        add_test(NAME collab_scripts COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/tests/test_collab.py)
        add_test(NAME dup_lint_script COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/tests/test_dup_lint.py)
        # Generated docs rebuilt on main only: scripts/precheck.sh --list/--regen/--restore-generated and the commit-back
        # step of .github/workflows/regen-docs.yml, against a throw-away bare repository (no GitHub).
        add_test(NAME precheck_generated COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/tests/test_precheck_generated.py)
        # scripts/integration_merge.py: all open PRs merged together (docs/process/collaboration.md "Integration check").
        add_test(NAME integration_merge COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/integration_merge.py --self-test)
    endif()
endif()

add_executable(test_serialize test_serialize.cpp)
target_link_libraries(test_serialize PRIVATE okay::engine)
add_test(NAME serialize COMMAND test_serialize)

# Grid inventory: drag rotation/cancel, enforced weight, stack merge/split, Validate()
add_executable(test_grid_inventory_fixes test_grid_inventory_fixes.cpp)
target_link_libraries(test_grid_inventory_fixes PRIVATE okay::engine)
add_test(NAME grid_inventory_fixes COMMAND test_grid_inventory_fixes)

# Robustness: parent cycles (Transform::SetParent + scene/prefab/creation loaders)
add_executable(test_parent_cycles test_parent_cycles.cpp)
target_link_libraries(test_parent_cycles PRIVATE okay::engine)
add_test(NAME parent_cycles COMMAND test_parent_cycles)

add_executable(test_instantiate test_instantiate.cpp)
target_link_libraries(test_instantiate PRIVATE okay::engine)
add_test(NAME instantiate COMMAND test_instantiate)

# Robustness: scene record counts / indices are validated on load
add_executable(test_scene_records test_scene_records.cpp)
target_link_libraries(test_scene_records PRIVATE okay::engine)
add_test(NAME scene_records COMMAND test_scene_records)

# Safe loading: bad / cut-short / newer documents never damage the live scene
add_executable(test_scene_safe_load test_scene_safe_load.cpp)
target_link_libraries(test_scene_safe_load PRIVATE okay::engine)
target_compile_definitions(test_scene_safe_load PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME scene_safe_load COMMAND test_scene_safe_load)

add_executable(test_remove test_remove.cpp)
target_link_libraries(test_remove PRIVATE okay::engine)
add_test(NAME remove_component COMMAND test_remove)

add_executable(test_audio test_audio.cpp)
target_link_libraries(test_audio PRIVATE okay::engine)
add_test(NAME audio COMMAND test_audio)

add_executable(test_audio_mixer test_audio_mixer.cpp)
target_link_libraries(test_audio_mixer PRIVATE okay::engine)
add_test(NAME audio_mixer COMMAND test_audio_mixer)

# The shared audio feed (AudioFeed, used by the player and the editor's Play mode): the queue lead follows slow frames
# (no gaps at 5 fps), stays about 71 ms at 60 fps and never passes 0.5 s; a simulated device and the null device.
add_executable(test_audio_feed test_audio_feed.cpp)
target_link_libraries(test_audio_feed PRIVATE okay::engine)
add_test(NAME audio_feed COMMAND test_audio_feed)

add_executable(test_spatial_audio test_spatial_audio.cpp)
target_link_libraries(test_spatial_audio PRIVATE okay::engine)
target_compile_definitions(test_spatial_audio PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME spatial_audio COMMAND test_spatial_audio)

add_executable(test_audio_formats test_audio_formats.cpp)
target_link_libraries(test_audio_formats PRIVATE okay::engine)
target_compile_definitions(test_audio_formats PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME audio_formats COMMAND test_audio_formats)

# Own WAV decoder (PCM, float, A-law, mu-law, MS and IMA ADPCM): hand-computed values, hostile input, the opt-in switch, and an
# IMA differential against Python's audioop (python3 optional: SKIP; OKAY_REQUIRE_DIFFERENTIAL=1 makes a skip a failure).
add_executable(test_own_wav test_own_wav.cpp)
target_link_libraries(test_own_wav PRIVATE okay::engine)
add_test(NAME own_wav COMMAND test_own_wav WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(own_wav PROPERTIES TIMEOUT 240)

# FLAC decoding against known samples, and audio import settings (mono, stream).
add_executable(test_flac_import test_flac_import.cpp)
target_link_libraries(test_flac_import PRIVATE okay::engine)
target_compile_definitions(test_flac_import PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME flac_import COMMAND test_flac_import)
# Hostile FLAC files: every truncation, bit flips (checksums repaired), lying headers, garbage; whole vs streamed decode.
add_executable(test_flac_hostile test_flac_hostile.cpp)
target_link_libraries(test_flac_hostile PRIVATE okay::engine)
target_compile_definitions(test_flac_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME flac_hostile COMMAND test_flac_hostile)

# Stereo clips and placement (balance for 2D, mono-then-pan for 3D).
add_executable(test_audio_stereo test_audio_stereo.cpp)
target_link_libraries(test_audio_stereo PRIVATE okay::engine)
add_test(NAME audio_stereo COMMAND test_audio_stereo)

# Streaming audio: streamed vs whole-file decode, seek, loop, memory bound, underruns, hostile files.
add_executable(test_audio_stream test_audio_stream.cpp)
target_link_libraries(test_audio_stream PRIVATE okay::engine)
target_compile_definitions(test_audio_stream PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME audio_stream COMMAND test_audio_stream)
# Own Ogg Vorbis decoder: SNR vs libvorbis references, Ogg framing, headers, truncation, bit-flip and noise fuzzing.
add_executable(test_vorbis_decoder test_vorbis_decoder.cpp)
target_link_libraries(test_vorbis_decoder PRIVATE okay::engine)
target_compile_definitions(test_vorbis_decoder PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vorbis_decoder COMMAND test_vorbis_decoder)

# Own MP3 decoder: SNR vs ffmpeg references, gapless/tags/resync, truncation, bit-flip and noise fuzzing.
add_executable(test_mp3_decoder test_mp3_decoder.cpp)
target_link_libraries(test_mp3_decoder PRIVATE okay::engine)
target_compile_definitions(test_mp3_decoder PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME mp3_decoder COMMAND test_mp3_decoder)

add_executable(test_audio_music test_audio_music.cpp)
target_link_libraries(test_audio_music PRIVATE okay::engine)
add_test(NAME audio_music COMMAND test_audio_music)

add_executable(test_layers test_layers.cpp)
target_link_libraries(test_layers PRIVATE okay::engine)
add_test(NAME physics_layers COMMAND test_layers)

# Robustness: a NaN body can't poison statics / other bodies
add_executable(test_physics_nan test_physics_nan.cpp)
target_link_libraries(test_physics_nan PRIVATE okay::engine)
add_test(NAME physics_nan COMMAND test_physics_nan)

add_executable(test_physics3d test_physics3d.cpp)
target_link_libraries(test_physics3d PRIVATE okay::engine)
add_test(NAME physics3d COMMAND test_physics3d)

# Classic and Improved 3D physics give bit-identical results for the same scene, wherever the heap puts the objects
add_executable(test_physics3d_determinism test_physics3d_determinism.cpp)
target_link_libraries(test_physics3d_determinism PRIVATE okay::engine)
add_test(NAME physics3d_determinism COMMAND test_physics3d_determinism)

# MeshCollider3D: real triangle-mesh collision (BVH): rays, overlaps, casts, bodies, edits, perf
add_executable(test_meshcollider3d test_meshcollider3d.cpp)
target_link_libraries(test_meshcollider3d PRIVATE okay::engine)
add_test(NAME meshcollider3d COMMAND test_meshcollider3d)

# Robustness: removing colliders / bodies / components from contact callbacks
add_executable(test_physics_callback_removal test_physics_callback_removal.cpp)
target_link_libraries(test_physics_callback_removal PRIVATE okay::engine)
add_test(NAME physics_callback_removal COMMAND test_physics_callback_removal)

# Robustness: a handler removing the OTHER collider stops the rest of that dispatch
add_executable(test_physics_dispatch_removal test_physics_dispatch_removal.cpp)
target_link_libraries(test_physics_dispatch_removal PRIVATE okay::engine)
add_test(NAME physics_dispatch_removal COMMAND test_physics_dispatch_removal)

add_executable(test_scriptapi test_scriptapi.cpp)
target_link_libraries(test_scriptapi PRIVATE okay::engine)
add_test(NAME scriptapi COMMAND test_scriptapi)

add_executable(test_material test_material.cpp)
target_link_libraries(test_material PRIVATE okay::engine)
add_test(NAME material COMMAND test_material)

add_executable(test_actionlist test_actionlist.cpp)
target_link_libraries(test_actionlist PRIVATE okay::engine)
add_test(NAME actionlist COMMAND test_actionlist)

add_executable(test_charctrl test_charctrl.cpp)
target_link_libraries(test_charctrl PRIVATE okay::engine)
add_test(NAME charctrl COMMAND test_charctrl)

add_executable(test_transform_input test_transform_input.cpp)
target_link_libraries(test_transform_input PRIVATE okay::engine)
add_test(NAME transform_input COMMAND test_transform_input)

add_executable(test_core_features test_core_features.cpp)
target_link_libraries(test_core_features PRIVATE okay::engine)
add_test(NAME core_features COMMAND test_core_features)

# Robustness: Scheduler callbacks that Invoke / Cancel / Clear during Update
add_executable(test_scheduler_reentry test_scheduler_reentry.cpp)
target_link_libraries(test_scheduler_reentry PRIVATE okay::engine)
add_test(NAME scheduler_reentry COMMAND test_scheduler_reentry)
add_executable(test_scheduler_hardening test_scheduler_hardening.cpp)
target_link_libraries(test_scheduler_hardening PRIVATE okay::engine)
add_test(NAME scheduler_hardening COMMAND test_scheduler_hardening)
add_executable(test_scheduler_owner_clock test_scheduler_owner_clock.cpp)
target_link_libraries(test_scheduler_owner_clock PRIVATE okay::engine)
add_test(NAME scheduler_owner_clock COMMAND test_scheduler_owner_clock)
add_executable(test_scheduler_scale test_scheduler_scale.cpp)
target_link_libraries(test_scheduler_scale PRIVATE okay::engine)
add_test(NAME scheduler_scale COMMAND test_scheduler_scale)

add_executable(test_gameplay test_gameplay.cpp)
target_link_libraries(test_gameplay PRIVATE okay::engine)
add_test(NAME gameplay COMMAND test_gameplay)

add_executable(test_prefs test_prefs.cpp)
target_link_libraries(test_prefs PRIVATE okay::engine)
add_test(NAME prefs COMMAND test_prefs)

# Inventory core correctness: no dupes, no item loss, maxStack respected
add_executable(test_inventory_core test_inventory_core.cpp)
target_link_libraries(test_inventory_core PRIVATE okay::engine)
add_test(NAME inventory_core COMMAND test_inventory_core)

# Robustness: Prefs escaping/precision, TweenSequence cycles, Mat4::Inverse, UB-free hashes
add_executable(test_prefs_misc test_prefs_misc.cpp)
target_link_libraries(test_prefs_misc PRIVATE okay::engine)
add_test(NAME prefs_misc COMMAND test_prefs_misc)

# Inventory wiring: nearest chest/bench opens, who the player is, slots = capacity, craft buttons not saved
add_executable(test_inventory_wiring test_inventory_wiring.cpp)
target_link_libraries(test_inventory_wiring PRIVATE okay::engine)
add_test(NAME inventory_wiring COMMAND test_inventory_wiring)

# InventoryOps + InventoryInput: the one path the player and the editor Play view share
add_executable(test_inventory_ops test_inventory_ops.cpp)
target_link_libraries(test_inventory_ops PRIVATE okay::engine)
add_test(NAME inventory_ops COMMAND test_inventory_ops)

# Item names cut to a measured width (pure text-fit logic)
add_executable(test_inventory_textfit test_inventory_textfit.cpp)
target_link_libraries(test_inventory_textfit PRIVATE okay::engine)
add_test(NAME inventory_textfit COMMAND test_inventory_textfit)

# Moving items between bags: hostile inputs, stack/weight limits, slot<->grid moves, old saves
add_executable(test_inventory_moves test_inventory_moves.cpp)
target_link_libraries(test_inventory_moves PRIVATE okay::engine)
add_test(NAME inventory_moves COMMAND test_inventory_moves)
add_executable(test_inventory_durability test_inventory_durability.cpp)
target_link_libraries(test_inventory_durability PRIVATE okay::engine)
add_test(NAME inventory_durability COMMAND test_inventory_durability)
add_executable(test_inventory_use test_inventory_use.cpp)
target_link_libraries(test_inventory_use PRIVATE okay::engine)
add_test(NAME inventory_use COMMAND test_inventory_use)
add_executable(test_inventory_arbiter test_inventory_arbiter.cpp)
target_link_libraries(test_inventory_arbiter PRIVATE okay::engine)
add_test(NAME inventory_arbiter COMMAND test_inventory_arbiter)

# Item definitions: .okayitems database, legacy names, per-instance data, def-driven stack/icon/rarity/use
add_executable(test_item_database test_item_database.cpp)
target_link_libraries(test_item_database PRIVATE okay::engine)
add_test(NAME item_database COMMAND test_item_database)

# Item, loot and recipe files: round trip, plain-English missing-item checks, loot roll distribution
add_executable(test_item_loot_recipes test_item_loot_recipes.cpp)
target_link_libraries(test_item_loot_recipes PRIVATE okay::engine)
add_test(NAME item_loot_recipes COMMAND test_item_loot_recipes)

# Inventory gameplay: pickups/drops, using the held item, encumbrance, loot tables
add_executable(test_inventory_gameplay test_inventory_gameplay.cpp)
target_link_libraries(test_inventory_gameplay PRIVATE okay::engine)
add_test(NAME inventory_gameplay COMMAND test_inventory_gameplay)

# Inventories across scenes + save/load, one crafting system (books, craft time, benches, unlocks), def-based sorting
add_executable(test_inventory_persist_craft test_inventory_persist_craft.cpp)
target_link_libraries(test_inventory_persist_craft PRIVATE okay::engine)
add_test(NAME inventory_persist_craft COMMAND test_inventory_persist_craft)
# Equipment: drag to equip, sockets, armor/defence, worn backpacks, save/load and scene carry
add_executable(test_inventory_equipment test_inventory_equipment.cpp)
target_link_libraries(test_inventory_equipment PRIVATE okay::engine)
add_test(NAME inventory_equipment COMMAND test_inventory_equipment)
# Equipment / pickups with Procedural Object Holding: main hand in the hands, hold-in-hands pickups
add_executable(test_inventory_holding test_inventory_holding.cpp)
target_link_libraries(test_inventory_holding PRIVATE okay::engine)
add_test(NAME inventory_holding COMMAND test_inventory_holding)
# Inventory scripting: inv_* calls, events to scripts / visual scripts / C++, ActionList give / take / has_item
add_executable(test_inventory_script test_inventory_script.cpp)
target_link_libraries(test_inventory_script PRIVATE okay::engine)
add_test(NAME inventory_script COMMAND test_inventory_script)

add_executable(test_pathfinding test_pathfinding.cpp)
target_link_libraries(test_pathfinding PRIVATE okay::engine)
add_test(NAME pathfinding COMMAND test_pathfinding)

add_executable(test_easing test_easing.cpp)
target_link_libraries(test_easing PRIVATE okay::engine)
add_test(NAME easing COMMAND test_easing)
add_executable(test_spring test_spring.cpp)
target_link_libraries(test_spring PRIVATE okay::engine)
add_test(NAME spring COMMAND test_spring)

add_executable(test_templates test_templates.cpp)
target_link_libraries(test_templates PRIVATE okay::engine)
add_test(NAME templates COMMAND test_templates)

add_executable(test_image test_image.cpp)
target_link_libraries(test_image PRIVATE okay::engine)
add_test(NAME image COMMAND test_image)

# Robustness: OBJ / glTF / image loaders reject malformed input
add_executable(test_loaders_robust test_loaders_robust.cpp)
target_link_libraries(test_loaders_robust PRIVATE okay::engine)
add_test(NAME loaders_robust COMMAND test_loaders_robust)
set_tests_properties(loaders_robust PROPERTIES TIMEOUT 120)   # a glTF node cycle used to hang the import

add_executable(test_text test_text.cpp)
target_link_libraries(test_text PRIVATE okay::engine)
add_test(NAME text COMMAND test_text)
add_executable(test_bitmap_font test_bitmap_font.cpp)
target_link_libraries(test_bitmap_font PRIVATE okay::engine)
add_test(NAME bitmap_font COMMAND test_bitmap_font)

add_executable(test_ttf test_ttf.cpp)
target_link_libraries(test_ttf PRIVATE okay::engine)
add_test(NAME ttf COMMAND test_ttf)

add_executable(test_ui_font_policy test_ui_font_policy.cpp)
target_link_libraries(test_ui_font_policy PRIVATE okay::engine)
add_test(NAME ui_font_policy COMMAND test_ui_font_policy)

# Our own TrueType reader / rasterizer: synthetic fonts, DejaVu references, fuzzed files.
add_executable(test_ttf_rasterizer test_ttf_rasterizer.cpp)
target_link_libraries(test_ttf_rasterizer PRIVATE okay::engine)
target_compile_definitions(test_ttf_rasterizer PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ttf_rasterizer COMMAND test_ttf_rasterizer)
set_tests_properties(ttf_rasterizer PROPERTIES TIMEOUT 120)

add_executable(test_block_builder test_block_builder.cpp)
target_link_libraries(test_block_builder PRIVATE okay::engine)
add_test(NAME block_builder COMMAND test_block_builder)

add_executable(test_structure_builder test_structure_builder.cpp)
target_link_libraries(test_structure_builder PRIVATE okay::engine)
add_test(NAME structure_builder COMMAND test_structure_builder)

# Builds are paid in full or not at all; a full-bag demolish refund drops a pickup
add_executable(test_inventory_build_charge test_inventory_build_charge.cpp)
target_link_libraries(test_inventory_build_charge PRIVATE okay::engine)
add_test(NAME inventory_build_charge COMMAND test_inventory_build_charge)

add_executable(test_builder_mode test_builder_mode.cpp)
target_link_libraries(test_builder_mode PRIVATE okay::engine)
add_test(NAME builder_mode COMMAND test_builder_mode)

add_executable(test_build_mode test_build_mode.cpp)
target_link_libraries(test_build_mode PRIVATE okay::engine)
add_test(NAME build_mode COMMAND test_build_mode)

# Generalised I/O links on a Logic Source: named outputs, inputs, delay, once, save/load, prefab overrides
add_executable(test_io_links test_io_links.cpp)
target_link_libraries(test_io_links PRIVATE okay::engine)
add_test(NAME io_links COMMAND test_io_links)

add_executable(test_loading_screen test_loading_screen.cpp)
target_link_libraries(test_loading_screen PRIVATE okay::engine)
add_test(NAME loading_screen COMMAND test_loading_screen)

add_executable(test_inventory_ui test_inventory_ui.cpp)
target_link_libraries(test_inventory_ui PRIVATE okay::engine)
add_test(NAME inventory_ui COMMAND test_inventory_ui)

add_executable(test_grid_inventory test_grid_inventory.cpp)
target_link_libraries(test_grid_inventory PRIVATE okay::engine)
add_test(NAME grid_inventory COMMAND test_grid_inventory)

add_executable(test_spriteanim test_spriteanim.cpp)
target_link_libraries(test_spriteanim PRIVATE okay::engine)
add_test(NAME spriteanim COMMAND test_spriteanim)

add_executable(test_wav test_wav.cpp)
target_link_libraries(test_wav PRIVATE okay::engine)
add_test(NAME wav COMMAND test_wav)

add_executable(test_script_spawn test_script_spawn.cpp)
target_link_libraries(test_script_spawn PRIVATE okay::engine)
add_test(NAME script_spawn COMMAND test_script_spawn)

# Script prefab paths stay inside the game (issue #888 finding 51): OkayScript spawn/spawn3/shoot_at/spawn_wave, the ActionList
# spawn ops and the Visual Script Spawn node refuse absolute, drive-letter and ".." paths with a log line; relative ones still spawn.
add_executable(test_script_spawn_path_guard test_script_spawn_path_guard.cpp)
target_link_libraries(test_script_spawn_path_guard PRIVATE okay::engine)
add_test(NAME script_spawn_path_guard COMMAND test_script_spawn_path_guard)

add_executable(test_script_components test_script_components.cpp)
target_link_libraries(test_script_components PRIVATE okay::engine)
add_test(NAME script_components COMMAND test_script_components)
add_executable(test_script_bindings test_script_bindings.cpp)
target_link_libraries(test_script_bindings PRIVATE okay::engine)
add_test(NAME script_bindings COMMAND test_script_bindings)
# The Script Editor's completion and hover docs read the same table (editor/ScriptAssistBindings.cpp: no Dear ImGui).
add_executable(test_script_assist_bindings test_script_assist_bindings.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptAssistBindings.cpp)
target_include_directories(test_script_assist_bindings PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_script_assist_bindings PRIVATE okay::engine)
add_test(NAME script_assist_bindings COMMAND test_script_assist_bindings)
if(OKAY_PYTHON)
    # The generated script bindings (engine/src/Scripting/ScriptBindingsGenerated.cpp) match the headers.
    add_test(NAME script_bindings_generated COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/gen_script_bindings.py --check)
    # No bound method reaches files, sockets, platform services or the clipboard; enum and count arguments are
    # range-checked (docs/scripting/script_bindings.md "Side effects scripts cannot reach").
    add_test(NAME script_bindings_rules COMMAND ${OKAY_PYTHON} -I ${CMAKE_SOURCE_DIR}/scripts/tests/test_gen_script_bindings.py)
endif()

add_executable(test_scene_load test_scene_load.cpp)
target_link_libraries(test_scene_load PRIVATE okay::engine)
add_test(NAME scene_load COMMAND test_scene_load)

add_executable(test_script_physics test_script_physics.cpp)
target_link_libraries(test_script_physics PRIVATE okay::engine)
add_test(NAME script_physics COMMAND test_script_physics)

add_executable(test_script_api_parity test_script_api_parity.cpp)
target_link_libraries(test_script_api_parity PRIVATE okay::engine)
add_test(NAME script_api_parity COMMAND test_script_api_parity)

# The OkayEngine script API (docs/scripting/okay_api.md): one scene calling every area from OkayScript and a visual
# script, cross-language messages (OkayScript, Lua, JavaScript, the typed language, visual scripts), every entry bound,
# removed names refused with line and column, old graph node tokens still load.
add_executable(test_okay_api test_okay_api.cpp)
target_link_libraries(test_okay_api PRIVATE okay::engine)
target_include_directories(test_okay_api PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
add_test(NAME okay_api COMMAND test_okay_api)

add_executable(test_script_events test_script_events.cpp)
target_link_libraries(test_script_events PRIVATE okay::engine)
add_test(NAME script_events COMMAND test_script_events)

add_executable(test_assets test_assets.cpp)
target_link_libraries(test_assets PRIVATE okay::engine)
add_test(NAME assets COMMAND test_assets)

add_executable(test_tilemap_collision test_tilemap_collision.cpp)
target_link_libraries(test_tilemap_collision PRIVATE okay::engine)
add_test(NAME tilemap_collision COMMAND test_tilemap_collision)

add_executable(test_particles_serialize test_particles_serialize.cpp)
target_link_libraries(test_particles_serialize PRIVATE okay::engine)
add_test(NAME particles_serialize COMMAND test_particles_serialize)

add_executable(test_particles_fx test_particles_fx.cpp)
target_link_libraries(test_particles_fx PRIVATE okay::engine)
add_test(NAME particles_fx COMMAND test_particles_fx)

add_executable(test_world_edges test_world_edges.cpp)
target_link_libraries(test_world_edges PRIVATE okay::engine)
add_test(NAME world_edges COMMAND test_world_edges)

add_executable(test_profiler test_profiler.cpp)
target_link_libraries(test_profiler PRIVATE okay::engine)
add_test(NAME profiler COMMAND test_profiler)

add_executable(test_profiler_export test_profiler_export.cpp)
target_link_libraries(test_profiler_export PRIVATE okay::engine)
add_test(NAME profiler_export COMMAND test_profiler_export)

add_executable(test_log test_log.cpp)
target_link_libraries(test_log PRIVATE okay::engine)
add_test(NAME log COMMAND test_log)

# Core wave 6, 1.10: $OKAY_LOG vs Configure, log file cap / flush / failing disk, sink recursion, profiler bounds, threads and trace validity
add_executable(test_core_log_profiler test_core_log_profiler.cpp)
target_link_libraries(test_core_log_profiler PRIVATE okay::engine)
add_test(NAME core_log_profiler COMMAND test_core_log_profiler)

# Profiling & debugging data layers (okay/Debug): frame history, GPU/render stats, memory, frame debugger, console, overlay
add_executable(test_debug_frame_history test_debug_frame_history.cpp)
target_link_libraries(test_debug_frame_history PRIVATE okay::engine)
add_test(NAME debug_frame_history COMMAND test_debug_frame_history)

add_executable(test_debug_gpu_stats test_debug_gpu_stats.cpp)
target_link_libraries(test_debug_gpu_stats PRIVATE okay::engine)
add_test(NAME debug_gpu_stats COMMAND test_debug_gpu_stats)

add_executable(test_debug_memory test_debug_memory.cpp)
target_link_libraries(test_debug_memory PRIVATE okay::engine)
add_test(NAME debug_memory COMMAND test_debug_memory)

# The one test that turns the opt-in operator new/delete hooks on (OKAY_ENABLE_MEMORY_HOOKS, defined in the file itself)
add_executable(test_debug_memory_hooks test_debug_memory_hooks.cpp)
target_link_libraries(test_debug_memory_hooks PRIVATE okay::engine)
add_test(NAME debug_memory_hooks COMMAND test_debug_memory_hooks)

add_executable(test_debug_draw_calls test_debug_draw_calls.cpp)
target_link_libraries(test_debug_draw_calls PRIVATE okay::engine)
add_test(NAME debug_draw_calls COMMAND test_debug_draw_calls)

add_executable(test_debug_console test_debug_console.cpp)
target_link_libraries(test_debug_console PRIVATE okay::engine)
add_test(NAME debug_console COMMAND test_debug_console)

add_executable(test_diagnostics test_diagnostics.cpp)
target_link_libraries(test_diagnostics PRIVATE okay::engine)
add_test(NAME diagnostics COMMAND test_diagnostics)
# The Problems list's runner (editor/ProjectDiagRunner.*): the project-wide check off the editor's thread, once per change of files.
# Not built for Windows: the test waits with <thread> (CLAUDE.md 21a).
if(NOT WIN32)
    add_executable(test_project_diag_runner test_project_diag_runner.cpp ${CMAKE_SOURCE_DIR}/editor/ProjectDiagRunner.cpp ${CMAKE_SOURCE_DIR}/editor/WorkerCall.cpp)
    target_include_directories(test_project_diag_runner PRIVATE ${CMAKE_SOURCE_DIR}/editor)
    target_link_libraries(test_project_diag_runner PRIVATE okay::engine)
    add_test(NAME project_diag_runner COMMAND test_project_diag_runner)
    # editor/WorkerCall: the update check and download run on their own thread, collected on a later frame (editor perf, 2026-11-25).
    add_executable(test_worker_call test_worker_call.cpp ${CMAKE_SOURCE_DIR}/editor/WorkerCall.cpp)
    target_include_directories(test_worker_call PRIVATE ${CMAKE_SOURCE_DIR}/editor)
    target_link_libraries(test_worker_call PRIVATE okay::engine)
    add_test(NAME worker_call COMMAND test_worker_call)
endif()

add_executable(test_debug_overlay test_debug_overlay.cpp)
target_link_libraries(test_debug_overlay PRIVATE okay::engine)
add_test(NAME debug_overlay COMMAND test_debug_overlay)

add_executable(test_datapack test_datapack.cpp)
target_link_libraries(test_datapack PRIVATE okay::engine)
add_test(NAME datapack COMMAND test_datapack)

add_executable(test_timescale test_timescale.cpp)
target_link_libraries(test_timescale PRIVATE okay::engine)
add_test(NAME timescale COMMAND test_timescale)

add_executable(test_gravity test_gravity.cpp)
target_link_libraries(test_gravity PRIVATE okay::engine)
add_test(NAME gravity COMMAND test_gravity)

add_executable(test_master_volume test_master_volume.cpp)
target_link_libraries(test_master_volume PRIVATE okay::engine)
add_test(NAME master_volume COMMAND test_master_volume)

add_executable(test_script_arrays test_script_arrays.cpp)
target_link_libraries(test_script_arrays PRIVATE okay::engine)
add_test(NAME script_arrays COMMAND test_script_arrays)

add_executable(test_script_lang2 test_script_lang2.cpp)
target_link_libraries(test_script_lang2 PRIVATE okay::engine)
add_test(NAME script_lang2 COMMAND test_script_lang2)

add_executable(test_ui test_ui.cpp)
target_link_libraries(test_ui PRIVATE okay::engine)
add_test(NAME ui COMMAND test_ui)

add_executable(test_mesh3d test_mesh3d.cpp)
target_link_libraries(test_mesh3d PRIVATE okay::engine)
add_test(NAME mesh3d COMMAND test_mesh3d)

add_executable(test_meshedit test_meshedit.cpp)
target_link_libraries(test_meshedit PRIVATE okay::engine)
add_test(NAME meshedit COMMAND test_meshedit)

add_executable(test_player test_player.cpp)
target_link_libraries(test_player PRIVATE okay::engine)
add_test(NAME player COMMAND test_player)

add_executable(test_stop_settle test_stop_settle.cpp)
target_link_libraries(test_stop_settle PRIVATE okay::engine)
add_test(NAME stop_settle COMMAND test_stop_settle)

add_executable(test_software_renderer test_software_renderer.cpp)
target_link_libraries(test_software_renderer PRIVATE okay::engine)
add_test(NAME software_renderer COMMAND test_software_renderer)

add_executable(test_script_maps test_script_maps.cpp)
target_link_libraries(test_script_maps PRIVATE okay::engine)
add_test(NAME script_maps COMMAND test_script_maps)

add_executable(test_script_lang3 test_script_lang3.cpp)
target_link_libraries(test_script_lang3 PRIVATE okay::engine)
add_test(NAME script_lang3 COMMAND test_script_lang3)

add_executable(test_script_util test_script_util.cpp)
target_link_libraries(test_script_util PRIVATE okay::engine)
add_test(NAME script_util COMMAND test_script_util)

add_executable(test_script_lib test_script_lib.cpp)
target_link_libraries(test_script_lib PRIVATE okay::engine)
add_test(NAME script_lib COMMAND test_script_lib)

add_executable(test_script_camera test_script_camera.cpp)
target_link_libraries(test_script_camera PRIVATE okay::engine)
add_test(NAME script_camera COMMAND test_script_camera)

add_executable(test_script_fx test_script_fx.cpp)
target_link_libraries(test_script_fx PRIVATE okay::engine)
add_test(NAME script_fx COMMAND test_script_fx)

add_executable(test_script_objects test_script_objects.cpp)
target_link_libraries(test_script_objects PRIVATE okay::engine)
add_test(NAME script_objects COMMAND test_script_objects)

add_executable(test_script_tilemap test_script_tilemap.cpp)
target_link_libraries(test_script_tilemap PRIVATE okay::engine)
add_test(NAME script_tilemap COMMAND test_script_tilemap)

add_executable(test_physics test_physics.cpp)
target_link_libraries(test_physics PRIVATE okay::engine)
add_test(NAME physics COMMAND test_physics)

add_executable(test_3d test_3d.cpp)
target_link_libraries(test_3d PRIVATE okay::engine)
add_test(NAME 3d COMMAND test_3d)

add_executable(test_animation test_animation.cpp)
target_link_libraries(test_animation PRIVATE okay::engine)
add_test(NAME animation COMMAND test_animation)

add_executable(test_queries test_queries.cpp)
target_link_libraries(test_queries PRIVATE okay::engine)
add_test(NAME physics_queries COMMAND test_queries)

add_executable(test_physics_queries_ext test_physics_queries_ext.cpp)
target_link_libraries(test_physics_queries_ext PRIVATE okay::engine)
add_test(NAME physics_queries_ext COMMAND test_physics_queries_ext)

add_executable(test_physics_query_broadphase test_physics_query_broadphase.cpp)
target_link_libraries(test_physics_query_broadphase PRIVATE okay::engine)
add_test(NAME physics_query_broadphase COMMAND test_physics_query_broadphase)

add_executable(test_particles_tilemap test_particles_tilemap.cpp)
target_link_libraries(test_particles_tilemap PRIVATE okay::engine)
add_test(NAME particles_tilemap COMMAND test_particles_tilemap)

add_executable(test_net test_net.cpp)
target_link_libraries(test_net PRIVATE okay::engine)
add_test(NAME net COMMAND test_net)

add_executable(test_net_guard test_net_guard.cpp)
target_include_directories(test_net_guard PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/launcher)
add_test(NAME net_guard COMMAND test_net_guard)

add_executable(test_net_auth test_net_auth.cpp)
target_link_libraries(test_net_auth PRIVATE okay::engine)
add_test(NAME net_auth COMMAND test_net_auth)

add_executable(test_net_crypto test_net_crypto.cpp)
target_link_libraries(test_net_crypto PRIVATE okay::engine)
add_test(NAME net_crypto COMMAND test_net_crypto)

add_executable(test_net_aoi test_net_aoi.cpp)
target_link_libraries(test_net_aoi PRIVATE okay::engine)
add_test(NAME net_aoi COMMAND test_net_aoi)

add_executable(test_matchmaking test_matchmaking.cpp)
target_link_libraries(test_matchmaking PRIVATE okay::engine)
add_test(NAME matchmaking COMMAND test_matchmaking)

add_executable(test_visualscript test_visualscript.cpp)
target_link_libraries(test_visualscript PRIVATE okay::engine)
add_test(NAME visualscript COMMAND test_visualscript)

add_executable(test_scripting test_scripting.cpp)
target_link_libraries(test_scripting PRIVATE okay::engine)
add_test(NAME scripting COMMAND test_scripting)

add_executable(test_steam test_steam.cpp)
target_link_libraries(test_steam PRIVATE okay::engine)
add_test(NAME steam COMMAND test_steam)


# Old scenes naming the removed Lua / Mono C# backends still load and say "no longer supported".
add_executable(test_script_removed_langs test_script_removed_langs.cpp)
target_link_libraries(test_script_removed_langs PRIVATE okay::engine)
add_test(NAME script_removed_langs COMMAND test_script_removed_langs)

# okay::lua, our own Lua 5.4 interpreter: conformance checks written from the reference manual
# (tests/lua/conformance.lua), errors with line/column, run budget, memory limit, host API and a
# mutation fuzz. Standalone (only the interpreter sources) so it also builds under sanitizers.
add_executable(test_lua_core test_lua_core.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaCompiler.cpp ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaState.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaLibBase.cpp ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaLibString.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaLibTable.cpp ${PROJECT_SOURCE_DIR}/engine/src/Lua/LuaLibUtf8.cpp)
target_compile_features(test_lua_core PRIVATE cxx_std_17)
target_include_directories(test_lua_core PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_lua_core PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME lua_core COMMAND test_lua_core)
set_tests_properties(lua_core PROPERTIES TIMEOUT 600)
# Lua game scripts (language "lua") on okay::lua driving GameObjects through the shared engine binding table.
add_executable(test_lua_script test_lua_script.cpp)
target_link_libraries(test_lua_script PRIVATE okay::engine)
add_test(NAME lua_script COMMAND test_lua_script)
# okay::js, our own JavaScript engine (ECMA-262): parser and machine on spec behaviours, the conformance
# script tests/javascript/conformance.js, hostile one-liners against the run budget and memory limit, a
# collection at every safe point and a mutation fuzz. Standalone (only engine/src/JavaScript/Js*.cpp), so it
# also builds under sanitizers.
set(OKAY_JS_CORE_SOURCES
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLexer.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsParser.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsCompiler.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsRuntime.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsInterpreter.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibObject.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibArray.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibString.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibNumber.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibJson.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsLibCollections.cpp ${PROJECT_SOURCE_DIR}/engine/src/JavaScript/JsRegExp.cpp)
add_executable(test_js_core test_js_core.cpp ${OKAY_JS_CORE_SOURCES})
target_compile_features(test_js_core PRIVATE cxx_std_17)
target_include_directories(test_js_core PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_js_core PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME js_core COMMAND test_js_core)
set_tests_properties(js_core PROPERTIES TIMEOUT 600)
# JavaScript game scripts (language "javascript") on okay::js driving GameObjects through the shared binding table.
add_executable(test_js_script test_js_script.cpp)
target_link_libraries(test_js_script PRIVATE okay::engine)
target_compile_definitions(test_js_script PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")   # tests/javascript/game_scripts
add_test(NAME js_script COMMAND test_js_script)
# Lua and JavaScript on the shared script debugger (breakpoints, steps, locals, watches, stop on errors) and hot reload.
add_executable(test_lua_js_debug test_lua_js_debug.cpp)
target_link_libraries(test_lua_js_debug PRIVATE okay::engine)
add_test(NAME lua_js_debug COMMAND test_lua_js_debug)
# C# scripts on our own interpreter (docs/scripting/csharp.md); with the Script Editor's model (editor/ScriptIde.cpp) so every
# C# New Script template is compiled and run by the engine.
add_executable(test_csharp_script test_csharp_script.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptIde.cpp ${CMAKE_SOURCE_DIR}/editor/PluginRegistry.cpp)
target_include_directories(test_csharp_script PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_csharp_script PRIVATE okay::engine)
target_compile_definitions(test_csharp_script PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")   # examples/csharp
add_test(NAME csharp_script COMMAND test_csharp_script)

add_executable(test_follow test_follow.cpp)
target_link_libraries(test_follow PRIVATE okay::engine)
add_test(NAME follow COMMAND test_follow)

add_executable(test_cinemachine test_cinemachine.cpp)
target_link_libraries(test_cinemachine PRIVATE okay::engine)
add_test(NAME cinemachine COMMAND test_cinemachine)

add_executable(test_shaders test_shaders.cpp)
target_link_libraries(test_shaders PRIVATE okay::engine)
add_test(NAME shaders COMMAND test_shaders)

# OkayShader language (docs/rendering/shaders.md): parser / checker errors, hostile inputs and fuzz, GLSL / HLSL text,
# the CPU program, material property text, file hot reload, the shipped example shaders.
add_executable(test_okayshader test_okayshader.cpp)
target_link_libraries(test_okayshader PRIVATE okay::engine)
target_compile_definitions(test_okayshader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okayshader COMMAND test_okayshader)
# The Custom shader mode on the software renderer (fields, per-pixel surface, error material, discard, hot reload, example scene).
add_executable(test_okayshader_render test_okayshader_render.cpp)
target_link_libraries(test_okayshader_render PRIVATE okay::engine)
target_compile_definitions(test_okayshader_render PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okayshader_render COMMAND test_okayshader_render)
# OkayRenderer's shader pipeline: .okayshader programs to bgfx shader binaries, SPIR-V checks, cache, hot reload
# (docs/rendering/okay_renderer_shaders.md).
add_executable(test_okr_shaders test_okr_shaders.cpp)
target_link_libraries(test_okr_shaders PRIVATE okay::engine)
target_compile_definitions(test_okr_shaders PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okr_shaders COMMAND test_okr_shaders)
# The same programs' GLSL on Mesa llvmpipe under Xvfb: compiled and linked as GLSL 4.30 and ESSL 3.00, three drawn and read
# back; skips (77) without Xvfb or a GL 4.3 core context.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_okr_shaders_gl test_okr_shaders_gl.cpp)
    target_link_libraries(test_okr_shaders_gl PRIVATE okay::engine okay::platform)
    target_compile_definitions(test_okr_shaders_gl PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME okr_shaders_gl COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_okr_shaders_gl>)
    set_tests_properties(okr_shaders_gl PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()
# Software vs OpenGL (Mesa llvmpipe on a private Xvfb display) on the same .okayshader surfaces; skips (77) without Xvfb.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_okayshader_gl test_okayshader_gl.cpp)
    target_link_libraries(test_okayshader_gl PRIVATE okay::engine okay::platform)
    target_compile_definitions(test_okayshader_gl PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME okayshader_gl COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_okayshader_gl>)
    set_tests_properties(okayshader_gl PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()

# The RHI (docs/rendering/rhi.md): its Software backend headless, and OpenGL against Software under Xvfb.
add_executable(test_rhi test_rhi.cpp)
target_link_libraries(test_rhi PRIVATE okay::engine)
target_compile_definitions(test_rhi PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME rhi COMMAND test_rhi)
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_rhi_gl test_rhi_gl.cpp)
    target_link_libraries(test_rhi_gl PRIVATE okay::engine okay::platform)
    add_test(NAME rhi_gl COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_rhi_gl>)
    set_tests_properties(rhi_gl PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()
# OkayRenderer (docs/rendering/okay_renderer.md): headless (backend choice, fallback, the override, the shader container, the
# scene path on bgfx's Noop renderer, the software fallback, the C interface), then real pixels on bgfx's OpenGL under Xvfb.
add_executable(test_okay_renderer test_okay_renderer.cpp)
target_link_libraries(test_okay_renderer PRIVATE okay::engine)
add_test(NAME okay_renderer COMMAND test_okay_renderer)
set_tests_properties(okay_renderer PROPERTIES TIMEOUT 300)
# Isolation: bgfx / bx / bimg headers only in OkayRenderer's backend folder (scripts/branch_lint.py bgfx, the whole tree).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME okay_renderer_isolation
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/scripts/branch_lint.py bgfx --root ${PROJECT_SOURCE_DIR})
endif()
# Also built for Windows (not a ctest there): CI's "OkayRenderer on Windows (WARP)" job runs it on Direct3D 11 and 12 with
# OKAY_RENDERER_TEST_BACKEND and OKAY_RENDERER_ADAPTER=warp (.github/workflows/ci.yml).
if(NOT EMSCRIPTEN)
    add_executable(test_okay_renderer_gl test_okay_renderer_gl.cpp)
    target_link_libraries(test_okay_renderer_gl PRIVATE okay::engine okay::platform)
    if(NOT WIN32)
        add_test(NAME okay_renderer_gl COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_okay_renderer_gl>)
        # 900 s: the program draws every step on llvmpipe in one process. Measured here on 4 busy cores (2026-12-09): 203 s
        # with round 10, 310 s with round 11, more with the LOD steps; 300 s was no longer enough.
        set_tests_properties(okay_renderer_gl PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
    endif()
endif()
# The shader pipeline's programs through bgfx itself: every program and target on the Noop renderer (bgfx's own reader and
# stage pairing), then the clear and lit programs drawn on bgfx's OpenGL under Xvfb (that part skips without a display).
add_executable(test_okr_shaders_bgfx test_okr_shaders_bgfx.cpp)
target_link_libraries(test_okr_shaders_bgfx PRIVATE okay::engine)
target_compile_definitions(test_okr_shaders_bgfx PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_test(NAME okr_shaders_bgfx COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_okr_shaders_bgfx>)
else()
    add_test(NAME okr_shaders_bgfx COMMAND test_okr_shaders_bgfx)
endif()
set_tests_properties(okr_shaders_bgfx PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
# Direct3D 11 on WARP (Microsoft's software rasteriser, part of Windows): the RHI's Direct3D 11 device, the Direct3D 11 scene
# renderer and the Direct3D 11 painter on a real device, against the software references. Windows builds only: the windows-tests
# workflow (.github/workflows/windows-tests.yml) cross-compiles them with MinGW and runs them on its runner, which has no
# graphics card. docs/rendering/rhi.md, "Presentation".
if(WIN32)
    add_executable(test_rhi_d3d11 test_rhi_d3d11.cpp)
    target_link_libraries(test_rhi_d3d11 PRIVATE okay::engine)
    add_test(NAME rhi_d3d11 COMMAND test_rhi_d3d11)
    add_executable(test_d3d11_renderer test_d3d11_renderer.cpp)
    target_link_libraries(test_d3d11_renderer PRIVATE okay::engine)
    add_test(NAME d3d11_renderer COMMAND test_d3d11_renderer)
    # Direct3D 12 on WARP (IDXGIFactory4::EnumWarpAdapter): the Direct3D 12 scene renderer (d3d12_renderer). The RHI's own
    # Direct3D 12 and Vulkan devices (rhi_d3d12, rhi_vulkan) were deleted on 2026-12-05: no renderer used them, and
    # OkayRenderer (bgfx) is the Direct3D 12 and Vulkan path (docs/status/duplicates_script_render.md).
    add_executable(test_d3d12_renderer test_d3d12_renderer.cpp)
    target_link_libraries(test_d3d12_renderer PRIVATE okay::engine)
    add_test(NAME d3d12_renderer COMMAND test_d3d12_renderer)
    set_tests_properties(rhi_d3d11 d3d11_renderer d3d12_renderer PROPERTIES TIMEOUT 300)
    if(TARGET okay_ui_soft)
        add_executable(test_d3d11_painter test_d3d11_painter.cpp)
        target_link_libraries(test_d3d11_painter PRIVATE okay_ui_soft)
        add_test(NAME d3d11_painter COMMAND test_d3d11_painter)
        set_tests_properties(d3d11_painter PROPERTIES TIMEOUT 300)
    endif()
endif()

add_executable(test_uishape test_uishape.cpp)
target_link_libraries(test_uishape PRIVATE okay::engine)
add_test(NAME uishape COMMAND test_uishape)

add_executable(test_ui_system test_ui_system.cpp)
target_link_libraries(test_ui_system PRIVATE okay::engine)
add_test(NAME ui_system COMMAND test_ui_system)

add_executable(test_scenemanager test_scenemanager.cpp)
target_link_libraries(test_scenemanager PRIVATE okay::engine)
add_test(NAME scenemanager COMMAND test_scenemanager)

add_executable(test_script_net test_script_net.cpp)
target_link_libraries(test_script_net PRIVATE okay::engine)
add_test(NAME script_net COMMAND test_script_net)

add_executable(test_path_safety test_path_safety.cpp)
target_include_directories(test_path_safety PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME path_safety COMMAND test_path_safety)

add_executable(test_command_line_strict test_command_line_strict.cpp ${CMAKE_SOURCE_DIR}/engine/src/Core/CommandLine.cpp)
target_include_directories(test_command_line_strict PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME command_line_strict COMMAND test_command_line_strict)

add_executable(test_css_color test_css_color.cpp)
target_include_directories(test_css_color PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME css_color COMMAND test_css_color)

add_executable(test_net_relay test_net_relay.cpp)
target_link_libraries(test_net_relay PRIVATE okay::engine)
add_test(NAME net_relay COMMAND test_net_relay)

add_executable(test_net_rpc test_net_rpc.cpp)
target_link_libraries(test_net_rpc PRIVATE okay::engine)
add_test(NAME net_rpc COMMAND test_net_rpc)
# The easy multiplayer layer end to end: C++ (okay::Net), a Visual Script graph and .okay scripts on two peers.
add_executable(test_net_easy test_net_easy.cpp)
target_link_libraries(test_net_easy PRIVATE okay::engine)
target_compile_definitions(test_net_easy PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME net_easy COMMAND test_net_easy)

add_executable(test_net_session test_net_session.cpp)
target_link_libraries(test_net_session PRIVATE okay::engine)
add_test(NAME net_session COMMAND test_net_session)

add_executable(test_net_online test_net_online.cpp)
target_link_libraries(test_net_online PRIVATE okay::engine)
add_test(NAME net_online COMMAND test_net_online)

add_executable(test_net_sync test_net_sync.cpp)
target_link_libraries(test_net_sync PRIVATE okay::engine)
add_test(NAME net_sync COMMAND test_net_sync)

# Remote players' gait: proxies get the speed they really move at, one anim writer
add_executable(test_net_proxy_gait test_net_proxy_gait.cpp)
target_link_libraries(test_net_proxy_gait PRIVATE okay::engine)
add_test(NAME net_proxy_gait COMMAND test_net_proxy_gait)

add_executable(test_net_anim_actions test_net_anim_actions.cpp)
target_link_libraries(test_net_anim_actions PRIVATE okay::engine)
add_test(NAME net_anim_actions COMMAND test_net_anim_actions)

add_executable(test_net_spawn test_net_spawn.cpp)
target_link_libraries(test_net_spawn PRIVATE okay::engine)
add_test(NAME net_spawn COMMAND test_net_spawn)

add_executable(test_animclip test_animclip.cpp)
target_link_libraries(test_animclip PRIVATE okay::engine)
add_test(NAME animclip COMMAND test_animclip)

add_executable(test_script_anim test_script_anim.cpp)
target_link_libraries(test_script_anim PRIVATE okay::engine)
add_test(NAME script_anim COMMAND test_script_anim)

add_executable(test_steam_script test_steam_script.cpp)
target_link_libraries(test_steam_script PRIVATE okay::engine)
add_test(NAME steam_script COMMAND test_steam_script)

add_executable(test_net_rooms test_net_rooms.cpp)
target_link_libraries(test_net_rooms PRIVATE okay::engine)
add_test(NAME net_rooms COMMAND test_net_rooms)

add_executable(test_foliage test_foliage.cpp)
target_link_libraries(test_foliage PRIVATE okay::engine)
add_test(NAME foliage COMMAND test_foliage)

add_executable(test_terrain test_terrain.cpp)
target_link_libraries(test_terrain PRIVATE okay::engine)
add_test(NAME terrain COMMAND test_terrain)

add_executable(test_voxel test_voxel.cpp)
target_link_libraries(test_voxel PRIVATE okay::engine)
add_test(NAME voxel COMMAND test_voxel)

add_executable(test_pausemenu test_pausemenu.cpp)
target_link_libraries(test_pausemenu PRIVATE okay::engine)
add_test(NAME pausemenu COMMAND test_pausemenu)
add_executable(test_pausemenu_save test_pausemenu_save.cpp)
target_link_libraries(test_pausemenu_save PRIVATE okay::engine)
add_test(NAME pausemenu_save COMMAND test_pausemenu_save)

add_executable(test_worldstreamer test_worldstreamer.cpp)
target_link_libraries(test_worldstreamer PRIVATE okay::engine)
add_test(NAME worldstreamer COMMAND test_worldstreamer)

# Asset streaming core: AssetManager::Stream priorities / cancel / RAM budget, streamed scene loads under the frame
# budget, spread unloads, WorldStreamer cells (docs/engine/asset_streaming.md).
add_executable(test_asset_streaming test_asset_streaming.cpp)
target_link_libraries(test_asset_streaming PRIVATE okay::engine)
add_test(NAME asset_streaming COMMAND test_asset_streaming)
# Large-world stress test: streamed vs. everything up front (frame time, memory, pop-in).
add_executable(test_asset_streaming_stress test_asset_streaming_stress.cpp)
target_link_libraries(test_asset_streaming_stress PRIVATE okay::engine)
add_test(NAME asset_streaming_stress COMMAND test_asset_streaming_stress)

add_executable(test_destructible test_destructible.cpp)
target_link_libraries(test_destructible PRIVATE okay::engine)
add_test(NAME destructible COMMAND test_destructible)

add_executable(test_shadows test_shadows.cpp)
target_link_libraries(test_shadows PRIVATE okay::engine)
add_test(NAME shadows COMMAND test_shadows)

add_executable(test_script_debug test_script_debug.cpp)
target_link_libraries(test_script_debug PRIVATE okay::engine)
add_test(NAME script_debug COMMAND test_script_debug)

add_executable(test_ui_extra test_ui_extra.cpp)
target_link_libraries(test_ui_extra PRIVATE okay::engine)
add_test(NAME ui_extra COMMAND test_ui_extra)

add_executable(test_lighting test_lighting.cpp)
target_link_libraries(test_lighting PRIVATE okay::engine)
add_test(NAME lighting COMMAND test_lighting)

add_executable(test_scene_pointer test_scene_pointer.cpp)
target_link_libraries(test_scene_pointer PRIVATE okay::engine)
add_test(NAME scene_pointer COMMAND test_scene_pointer)

add_executable(test_light_shadows test_light_shadows.cpp)
target_link_libraries(test_light_shadows PRIVATE okay::engine)
add_test(NAME light_shadows COMMAND test_light_shadows)
add_executable(test_software_local_shadows test_software_local_shadows.cpp)
target_link_libraries(test_software_local_shadows PRIVATE okay::engine)
add_test(NAME software_local_shadows COMMAND test_software_local_shadows)
add_executable(test_software_default_shadows test_software_default_shadows.cpp)
target_link_libraries(test_software_default_shadows PRIVATE okay::engine)
add_test(NAME software_default_shadows COMMAND test_software_default_shadows)
add_executable(test_software_scene_post test_software_scene_post.cpp)
target_link_libraries(test_software_scene_post PRIVATE okay::engine)
add_test(NAME software_scene_post COMMAND test_software_scene_post)
add_executable(test_ssao_math test_ssao_math.cpp)
target_link_libraries(test_ssao_math PRIVATE okay::engine)
add_test(NAME ssao_math COMMAND test_ssao_math)
add_executable(test_d3d_post_hlsl test_d3d_post_hlsl.cpp)
target_link_libraries(test_d3d_post_hlsl PRIVATE okay::engine)
add_test(NAME d3d_post_hlsl COMMAND test_d3d_post_hlsl)

add_executable(test_modifiers test_modifiers.cpp)
target_link_libraries(test_modifiers PRIVATE okay::engine)
add_test(NAME modifiers COMMAND test_modifiers)

add_executable(test_uv test_uv.cpp)
target_link_libraries(test_uv PRIVATE okay::engine)
add_test(NAME uv COMMAND test_uv)

add_executable(test_model_material test_model_material.cpp)
target_link_libraries(test_model_material PRIVATE okay::engine)
add_test(NAME model_material COMMAND test_model_material)

add_executable(test_savedata test_savedata.cpp)
target_link_libraries(test_savedata PRIVATE okay::engine)
add_test(NAME savedata COMMAND test_savedata)

# Undo/redo and recovery: command based undo stack (groups, merge, caps, dirty tracking),
# autosave + crash recovery, rolling file backups
add_executable(test_undo test_undo.cpp)
target_link_libraries(test_undo PRIVATE okay::engine)
add_test(NAME undo COMMAND test_undo)

add_executable(test_recovery test_recovery.cpp)
target_link_libraries(test_recovery PRIVATE okay::engine)
add_test(NAME recovery COMMAND test_recovery)

add_executable(test_backup test_backup.cpp)
target_link_libraries(test_backup PRIVATE okay::engine)
add_test(NAME backup COMMAND test_backup)

add_executable(test_animator test_animator.cpp)
target_link_libraries(test_animator PRIVATE okay::engine)
add_test(NAME animator COMMAND test_animator)

add_executable(test_dataasset test_dataasset.cpp)
target_link_libraries(test_dataasset PRIVATE okay::engine)
add_test(NAME dataasset COMMAND test_dataasset)

# Core wave 6, 1.14: DataAsset BOM / numbers / typed getters / safe Invalidate, DataPack damage and size cases
add_executable(test_core_data test_core_data.cpp)
target_link_libraries(test_core_data PRIVATE okay::engine)
add_test(NAME core_data COMMAND test_core_data)

add_executable(test_item_dragdrop test_item_dragdrop.cpp)
target_link_libraries(test_item_dragdrop PRIVATE okay::engine)
add_test(NAME item_dragdrop COMMAND test_item_dragdrop)

add_executable(test_csharp_style_script test_csharp_style_script.cpp)
target_link_libraries(test_csharp_style_script PRIVATE okay::engine)
add_test(NAME csharp_style_script COMMAND test_csharp_style_script)

add_executable(test_uidocument test_uidocument.cpp)
target_link_libraries(test_uidocument PRIVATE okay::engine)
add_test(NAME uidocument COMMAND test_uidocument)

add_executable(test_collider_fit test_collider_fit.cpp)
target_link_libraries(test_collider_fit PRIVATE okay::engine)
add_test(NAME collider_fit COMMAND test_collider_fit)

add_executable(test_clicktomove test_clicktomove.cpp)
target_link_libraries(test_clicktomove PRIVATE okay::engine)
add_test(NAME clicktomove COMMAND test_clicktomove)

add_executable(test_rpg test_rpg.cpp)
target_link_libraries(test_rpg PRIVATE okay::engine)
add_test(NAME rpg COMMAND test_rpg)

add_executable(test_stance test_stance.cpp)
target_link_libraries(test_stance PRIVATE okay::engine)
add_test(NAME stance COMMAND test_stance)

add_executable(test_uiwidgets test_uiwidgets.cpp)
target_link_libraries(test_uiwidgets PRIVATE okay::engine)
add_test(NAME uiwidgets COMMAND test_uiwidgets)

add_executable(test_ui_widgets_more test_ui_widgets_more.cpp)
target_link_libraries(test_ui_widgets_more PRIVATE okay::engine)
add_test(NAME ui_widgets_more COMMAND test_ui_widgets_more)

add_executable(test_ui_library test_ui_library.cpp)
target_link_libraries(test_ui_library PRIVATE okay::engine)
add_test(NAME ui_library COMMAND test_ui_library)

# The shipped sample scene examples/ui_library/ui_library_1.okayscene, loaded and played
add_executable(test_ui_library_example test_ui_library_example.cpp)
target_link_libraries(test_ui_library_example PRIVATE okay::engine)
target_compile_definitions(test_ui_library_example PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_library_example COMMAND test_ui_library_example)

# UI library slice 2: game HUD parts and the data-driven glue (bind, visible-if, list bind, rich links, focus hints, hot reload)
add_executable(test_ui_library2 test_ui_library2.cpp)
target_link_libraries(test_ui_library2 PRIVATE okay::engine)
add_test(NAME ui_library2 COMMAND test_ui_library2)

# The shipped sample scene examples/ui_library/ui_library_2.okayscene, loaded and played
add_executable(test_ui_library2_example test_ui_library2_example.cpp)
target_link_libraries(test_ui_library2_example PRIVATE okay::engine)
target_compile_definitions(test_ui_library2_example PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_library2_example COMMAND test_ui_library2_example)

# UI library slice 3: app parts (menu bar, toolbar, tree view, data table, wizard, form group) and the colour picker's advanced mode
add_executable(test_ui_library3 test_ui_library3.cpp)
target_link_libraries(test_ui_library3 PRIVATE okay::engine)
add_test(NAME ui_library3 COMMAND test_ui_library3)

# The shipped sample scene examples/ui_library/ui_library_3.okayscene, loaded and played
add_executable(test_ui_library3_example test_ui_library3_example.cpp)
target_link_libraries(test_ui_library3_example PRIVATE okay::engine)
target_compile_definitions(test_ui_library3_example PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_library3_example COMMAND test_ui_library3_example)

# UI library slice 4: styles, themes, icons and screens as data (registries, theme switching, icon pixels, every screen builds and fits, gallery search, catalogue numbers)
add_executable(test_ui_library4 test_ui_library4.cpp)
target_link_libraries(test_ui_library4 PRIVATE okay::engine)
target_include_directories(test_ui_library4 PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_ui_library4 PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_library4 COMMAND test_ui_library4)

# The shipped sample scenes examples/ui_library/ui_library_4.okayscene and ui_starter_pack.okayscene, loaded and played (theme switch, the whole starter flow)
add_executable(test_ui_library4_example test_ui_library4_example.cpp)
target_link_libraries(test_ui_library4_example PRIVATE okay::engine)
target_compile_definitions(test_ui_library4_example PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_library4_example COMMAND test_ui_library4_example)

add_executable(test_uicapture_look test_uicapture_look.cpp)
target_link_libraries(test_uicapture_look PRIVATE okay::engine)
add_test(NAME uicapture_look COMMAND test_uicapture_look)

add_executable(test_runtime_ui test_runtime_ui.cpp)
target_link_libraries(test_runtime_ui PRIVATE okay::engine)
target_compile_definitions(test_runtime_ui PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME runtime_ui COMMAND test_runtime_ui)

# File > Examples: the UI Gallery builds and saves itself into the project (ImGui-free part of the editor).
add_executable(test_example_scenes test_example_scenes.cpp ${PROJECT_SOURCE_DIR}/editor/ExampleScenes.cpp)
target_include_directories(test_example_scenes PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_compile_definitions(test_example_scenes PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(test_example_scenes PRIVATE okay_editor_core okay::engine)
add_test(NAME example_scenes COMMAND test_example_scenes)

# Every project template is proven to work (docs/process/templates_check.md): the launcher's flow (CreateProject into a temp folder,
# the version gate, reopen), one Main Camera, a stable save, the Problems model, 120 Play frames, and the family's own
# interaction with simulated keys and mouse. Links the ImGui-free EditorState and the version gate, like test_example_scenes.
add_executable(test_templates_work test_templates_work.cpp)
target_include_directories(test_templates_work PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_compile_definitions(test_templates_work PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}" OKAY_TEST_ENGINE_VERSION="${PROJECT_VERSION}")
target_link_libraries(test_templates_work PRIVATE okay_editor_core okay::engine)
add_test(NAME templates_work COMMAND test_templates_work)

# Every example scene in examples/ (from a copy) and every File > Examples entry loads, has no Problems error, shows
# something to the camera and plays 60 frames; the Windows release carries the folders the menu needs.
add_executable(test_examples_work test_examples_work.cpp ${PROJECT_SOURCE_DIR}/editor/ExampleScenes.cpp)
target_include_directories(test_examples_work PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_compile_definitions(test_examples_work PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}" OKAY_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
target_link_libraries(test_examples_work PRIVATE okay_editor_core okay::engine)
add_test(NAME examples_work COMMAND test_examples_work)

add_executable(test_ui_layering test_ui_layering.cpp)
target_link_libraries(test_ui_layering PRIVATE okay::engine)
add_test(NAME ui_layering COMMAND test_ui_layering)

add_executable(test_ui_layer_table test_ui_layer_table.cpp)
target_link_libraries(test_ui_layer_table PRIVATE okay::engine)
target_compile_definitions(test_ui_layer_table PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_layer_table COMMAND test_ui_layer_table)

add_executable(test_ui_renderer_options test_ui_renderer_options.cpp)
target_link_libraries(test_ui_renderer_options PRIVATE okay::engine)
add_test(NAME ui_renderer_options COMMAND test_ui_renderer_options)

add_executable(test_ui_render_bench test_ui_render_bench.cpp)
target_link_libraries(test_ui_render_bench PRIVATE okay::engine)
target_compile_definitions(test_ui_render_bench PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_render_bench COMMAND test_ui_render_bench)

add_executable(test_ui_layout_containers test_ui_layout_containers.cpp)
target_link_libraries(test_ui_layout_containers PRIVATE okay::engine)
add_test(NAME ui_layout_containers COMMAND test_ui_layout_containers)

# UIFrame conversion and mirroring; also drives the editor's (ImGui-free) undo stack.
add_executable(test_ui_frame test_ui_frame.cpp)
target_include_directories(test_ui_frame PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_ui_frame PRIVATE okay_editor_core okay::engine)
add_test(NAME ui_frame COMMAND test_ui_frame)

# The editor's hooks into the core systems (Play on GameLoop, Pause / Step, Duplicate, tag lists); links the ImGui-free EditorState.
add_executable(test_editor_hooks test_editor_hooks.cpp)   # EditorState cancels queued built-in dialogs on scene rebuilds (#732)
target_include_directories(test_editor_hooks PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_editor_hooks PRIVATE okay_editor_core okay::engine)
add_test(NAME editor_hooks COMMAND test_editor_hooks)
# Lifecycle soak (docs/status/lifecycle.md): 100 cycles of scene switch, additive load / unload, Play / Stop, a script change
# during Play, an asset change and a project switch; exact counts and the heap trend checked after every cycle.
add_executable(test_lifecycle_soak test_lifecycle_soak.cpp)
target_include_directories(test_lifecycle_soak PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_lifecycle_soak PRIVATE okay_editor_core okay::engine)
add_test(NAME lifecycle_soak COMMAND test_lifecycle_soak)
# Issue #888 findings 140 (particle fade), 141 (Scene Manager rename keeps unsaved edits in memory),
# 142 (quit request while another modal is open) and 131 (UIInputField repeat, Delete, caret).
add_executable(test_fix_140_141_142_131 test_fix_140_141_142_131.cpp)
target_include_directories(test_fix_140_141_142_131 PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_fix_140_141_142_131 PRIVATE okay_editor_core okay::engine)
add_test(NAME fix_140_141_142_131 COMMAND test_fix_140_141_142_131)
# Issue #888 finding 154 (switching a parent off and on keeps a child that was off, off; editor/InspectorModel SetObjectActive)
# and OkayScript particles_on() going through ParticleSystem::Play() / Stop() so a finished one-shot plays again.
add_executable(test_grok_154 test_grok_154.cpp)
target_include_directories(test_grok_154 PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_grok_154 PRIVATE okay_editor_core okay::engine)
add_test(NAME grok_154_particles_on COMMAND test_grok_154)
add_executable(test_play_start_bench test_play_start_bench.cpp)   # times what Play does on the click frame and the first ticks
target_include_directories(test_play_start_bench PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_compile_definitions(test_play_start_bench PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OKAY_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
target_link_libraries(test_play_start_bench PRIVATE okay_editor_core okay::engine)
add_test(NAME play_start_bench COMMAND test_play_start_bench)

# Frame-time benchmark: whole frames (scene update, physics, animation, software render, UI) split by phase, with output
# hashes to prove a speed-up changed nothing. NOT a test: run `bench_frame` by hand (docs/engine/perf_log.md, docs/try_it.md).
# The ctest below only checks that it still builds and runs, on a tiny scale.
add_executable(bench_frame bench_frame.cpp)
target_link_libraries(bench_frame PRIVATE okay::engine)
target_compile_definitions(bench_frame PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(NOT MSVC)
    target_compile_options(bench_frame PRIVATE -g)   # line numbers for callgrind / perf; no effect on speed
endif()
add_test(NAME bench_frame_smoke COMMAND bench_frame --scale 0.05 --frames 3 --warmup 1)
# OkayRenderer's frame of the island scene (tests/island_scene.hpp): draws per frame and CPU ms, on the Noop device or
# OpenGL (docs/engine/perf_log.md). NOT a test: run `bench_okr_frame` by hand; the smoke run only shows it still works.
add_executable(bench_okr_frame bench_okr_frame.cpp)
target_link_libraries(bench_okr_frame PRIVATE okay::engine)
add_test(NAME bench_okr_frame_smoke COMMAND bench_okr_frame --trees 30 --frames 2 --warmup 2 --size 160x90)
set_tests_properties(bench_okr_frame_smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
# okay-render-bench (tools/render_bench, docs/rendering/benchmarks.md): the same fixed scenes, frames, camera path and size on
# any renderer (--renderer software | gl | d3d11 | d3d12, and OkayRenderer once its adapter is added); writes results.json
# (FPS, CPU / GPU frame ms, first frame, shader builds, memory, draw calls, state changes) and a picture per scene.
# render_bench_smoke runs it briefly on the software renderer, checks the output is sane and compares the pictures with
# the stored baseline (tests/render_bench/baseline/software).
if(TARGET okay_render_bench)   # tools/render_bench/CMakeLists.txt
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME render_bench_smoke COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_render_bench.py
                 $<TARGET_FILE:okay_render_bench> ${PROJECT_SOURCE_DIR}/tools/render_bench/compare_runs.py
                 ${PROJECT_SOURCE_DIR}/tests/render_bench/baseline/software ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(render_bench_smoke PROPERTIES TIMEOUT 300)
    endif()
endif()
# GPU frame benchmark (OpenGL on a hidden window; Mesa llvmpipe under Xvfb here): per scene draws, uploads, constants
# set, program / material / texture switches, CPU ms and GPU ms (GL timestamp queries). The ctest below is the check:
# a count above its line in tests/gpu_frame_bench_baseline.txt fails it (times are only reported). Skips (77) without
# Xvfb or GL. docs/rendering/rhi.md "Upgrade round".
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(bench_gpu_frame bench_gpu_frame.cpp)
    target_link_libraries(bench_gpu_frame PRIVATE okay::engine okay::platform)
    add_test(NAME gpu_frame_bench COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:bench_gpu_frame>
             --frames 3 --warmup 3 --check ${CMAKE_CURRENT_SOURCE_DIR}/gpu_frame_bench_baseline.txt)
    set_tests_properties(gpu_frame_bench PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
    # Draw order on OpenGL: transparent objects back to front whatever the scene order, constants grouped by material.
    add_executable(test_gl_draw_order test_gl_draw_order.cpp)
    target_link_libraries(test_gl_draw_order PRIVATE okay::engine okay::platform)
    add_test(NAME gl_draw_order COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_gl_draw_order>)
    set_tests_properties(gl_draw_order PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()

# Physics broad phase: the sort-and-sweep pair finder gives the brute force pair list in the same order, and whole 2D and 3D
# physics scenes move bit-for-bit the same with either one (docs/engine/perf_log.md)
# OkayScript, the standalone language (okayscript/, docs/scripting/scripting.md "Standalone OkayScript"): its tests link
# only okayscript_lang, never the engine. Lexer, parser, interpreter, natives and errors run real code and check output.
foreach(_oks lexer parser interpreter native errors classes vm bytecode fuzz language migrate wide)
    add_executable(test_okayscript_lang_${_oks} ${PROJECT_SOURCE_DIR}/okayscript/tests/test_${_oks}.cpp)
    target_link_libraries(test_okayscript_lang_${_oks} PRIVATE okayscript::lang)
    add_test(NAME okayscript_lang_${_oks} COMMAND test_okayscript_lang_${_oks})
endforeach()
# wide: the 128-bit whole numbers for compilers with none (MSVC; the CI job msvc-build runs it there too).
target_compile_definitions(test_okayscript_lang_wide PRIVATE OKS_BOTH_CASES="${PROJECT_SOURCE_DIR}/okayscript/native/tests/both")
# vm: the bytecode machine gives the recorded output, errors and lines (vm_expected.txt; every CLI case script too).
target_compile_definitions(test_okayscript_lang_vm PRIVATE OKS_CLI_CASES="${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli"
                           OKS_VM_EXPECTED="${PROJECT_SOURCE_DIR}/okayscript/tests/vm_expected.txt")
# bytecode: the .okbc format (versions, checksum, refusals), the verifier and the run limits (VM1 and VM2,
# docs/scripting/okayscript_bytecode.md). fuzz: damaged, cut and random .okbc files are refused or run safely, never
# crash (run it under -fsanitize=address,undefined for the full check; OKS_FUZZ_ROUNDS sets how many).
target_compile_definitions(test_okayscript_lang_fuzz PRIVATE OKS_CLI_CASES="${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli")
# The same core instantiated for the engine's own value (vs::VsValue), as the engine's OkayScriptVM runs it.
add_executable(test_okayscript_engine_value test_okayscript_engine_value.cpp)
target_link_libraries(test_okayscript_engine_value PRIVATE okay::engine okayscript::lang)
add_test(NAME okayscript_engine_value COMMAND test_okayscript_engine_value)
# OkayScript hot loops (arithmetic, calls, 50-deep reads, lists, text) counted with the CPU's instruction counter
# around OkayScriptVM::Load (perf_event_open, okayscript/native/tests/bench/instruction_counter.hpp) against a stored
# baseline; fails at more than 10% slower. Release on Linux only (the baseline is for optimised code); skips without a
# hardware counter, and while the baseline is still the old callgrind one (tests/okayscript_bench.cmake).
add_executable(bench_okayscript bench_okayscript.cpp)
target_link_libraries(bench_okayscript PRIVATE okay::engine)
target_include_directories(bench_okayscript PRIVATE ${PROJECT_SOURCE_DIR}/okayscript/native/tests/bench)
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT OKAY_SANITIZE AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME okayscript_bench
             COMMAND ${CMAKE_COMMAND} -DBENCH=$<TARGET_FILE:bench_okayscript>
                     -DBASELINE=${CMAKE_CURRENT_SOURCE_DIR}/okayscript_bench_baseline.txt
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_bench.cmake)
    set_tests_properties(okayscript_bench PROPERTIES SKIP_REGULAR_EXPRESSION "okayscript_bench skipped" TIMEOUT 600 RUN_SERIAL TRUE)
endif()
# The okayscript CLI: each tests/okayscript_cli/<case> runs the real program and checks stdout, stderr and the exit code.
file(GLOB _oks_cases RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli
     ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli/*.out ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli/*.err
     ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli/*.code)
set(_oks_names "")
foreach(_c IN LISTS _oks_cases)
    get_filename_component(_n ${_c} NAME_WE)
    list(APPEND _oks_names ${_n})
endforeach()
list(REMOVE_DUPLICATES _oks_names)
foreach(_n IN LISTS _oks_names)
    add_test(NAME okayscript_cli_${_n}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:okayscript_cli> -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli
                     -DCASE=${_n} -P ${PROJECT_SOURCE_DIR}/okayscript/tests/run_cli_case.cmake)
    # The same case from a bytecode file: compiled with --compile, then run as .okbc (same output, errors and code).
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli/${_n}.okay)
        add_test(NAME okayscript_cli_bc_${_n}
                 COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:okayscript_cli> -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/okayscript_cli
                         -DCASE=${_n} -DBYTECODE=ON -P ${PROJECT_SOURCE_DIR}/okayscript/tests/run_cli_case.cmake)
    endif()
endforeach()
# `okayscript migrate` against scripts/okayscript_migrate_types.py (the same rules give the same text: the script's
# self-test inputs and examples/okayscript_old_project) and the command's safety (dry run, backup, idempotent, refusals).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME okayscript_migrate_matches_script
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_okayscript_migrate_cmd.py $<TARGET_FILE:okayscript_cli>)
endif()
# The shipped example (examples/okayscript_bytecode, docs/try_it/vm1-okayscript-bytecode.md): the same output from source and
# from its bytecode file, as the try-it steps promise.
foreach(_bc OFF ON)
    add_test(NAME okayscript_example_bytecode_demo_${_bc}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:okayscript_cli> -DDIR=${PROJECT_SOURCE_DIR}/examples/okayscript_bytecode
                     -DCASE=bytecode_demo -DBYTECODE=${_bc} -P ${PROJECT_SOURCE_DIR}/okayscript/tests/run_cli_case.cmake)
endforeach()
# The language and its CLI do not depend on the engine: no engine include in okayscript/, no engine library anywhere in
# the link closure of okayscript_lang or the CLI.
add_test(NAME okayscript_no_engine
         COMMAND ${CMAKE_COMMAND} -DSRC=${PROJECT_SOURCE_DIR}/okayscript
                 -DCLOSURE=${CMAKE_BINARY_DIR}/okayscript_link_closure.txt
                 -P ${PROJECT_SOURCE_DIR}/okayscript/tests/check_no_engine.cmake)

# Our own physics core (okay::physcore, docs/physics/physics_core.md): links only that small library, not the engine.
add_executable(test_physcore_tree test_physcore_tree.cpp)
target_link_libraries(test_physcore_tree PRIVATE okay::physcore)
add_test(NAME physcore_tree COMMAND test_physcore_tree)
add_executable(test_physcore_collide test_physcore_collide.cpp)
target_link_libraries(test_physcore_collide PRIVATE okay::physcore)
add_test(NAME physcore_collide COMMAND test_physcore_collide)
add_executable(test_physcore_world test_physcore_world.cpp)
target_link_libraries(test_physcore_world PRIVATE okay::physcore)
add_test(NAME physcore_world COMMAND test_physcore_world)
add_executable(test_physics_engine_mode test_physics_engine_mode.cpp)
target_link_libraries(test_physics_engine_mode PRIVATE okay::engine)
add_test(NAME physics_engine_mode COMMAND test_physics_engine_mode)
add_executable(test_physics_one_path test_physics_one_path.cpp)
target_link_libraries(test_physics_one_path PRIVATE okay::engine)
add_test(NAME physics_one_path COMMAND test_physics_one_path)
add_executable(test_physics_core_regressions test_physics_core_regressions.cpp)
target_link_libraries(test_physics_core_regressions PRIVATE okay::engine)
add_test(NAME physics_core_regressions COMMAND test_physics_core_regressions)
# Writes the physics example scenes (not a test; build by hand: ninja gen_physics_examples, run with the examples folder).
add_executable(gen_physics_examples EXCLUDE_FROM_ALL gen_physics_examples.cpp)
target_link_libraries(gen_physics_examples PRIVATE okay::engine)

add_executable(test_broadphase test_broadphase.cpp)
target_link_libraries(test_broadphase PRIVATE okay::engine)
add_test(NAME broadphase COMMAND test_broadphase)

# Software renderer speed-ups change no pixel: row spans and four texel loop for the sun's shadow maps (TriangleSpan.hpp),
# band skipping and per-mesh light culling in RenderMeshes (docs/engine/perf_log.md)
add_executable(test_triangle_span test_triangle_span.cpp)
target_link_libraries(test_triangle_span PRIVATE okay::engine)
add_test(NAME triangle_span COMMAND test_triangle_span)
add_executable(test_software_perf_paths test_software_perf_paths.cpp)
target_link_libraries(test_software_perf_paths PRIVATE okay::engine)
add_test(NAME software_perf_paths COMMAND test_software_perf_paths)

# CachedComponents: the cached scene-wide component lists always equal a fresh walk (docs/engine/perf_log.md)
add_executable(test_component_cache test_component_cache.cpp)
target_link_libraries(test_component_cache PRIVATE okay::engine)
add_test(NAME component_cache COMMAND test_component_cache)

# The Hierarchy and Inspector logic (editor/InspectorModel, EditUndo; ImGui-free): search filter, drag-and-drop reparenting, mixed values, copy / paste / reset, prefab changes, one undo step per edit.
add_executable(test_inspector_model test_inspector_model.cpp)
target_include_directories(test_inspector_model PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_inspector_model PRIVATE okay_editor_core okay::engine)
add_test(NAME inspector_model COMMAND test_inspector_model)

# The display names table (okay/Scene/DisplayNames.hpp): every addable part and Add Part row has a row, Basic settings, old
# and new names in search, scenes and prefabs save byte for byte the same with and without the words, Advanced state.
add_executable(test_display_names test_display_names.cpp)
target_include_directories(test_display_names PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_display_names PRIVATE okay_editor_core okay::engine)
target_compile_definitions(test_display_names PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME display_names COMMAND test_display_names)

# The editor's undo (EditorState + SceneUndo.hpp on okay::UndoStack): every kind of edit does / undoes / redoes to the same scene text, merging, delete restores GUIDs, limits, new scene / Play, saved tracking.
add_executable(test_editor_undo test_editor_undo.cpp)
target_include_directories(test_editor_undo PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_editor_undo PRIVATE okay_editor_core okay::engine)
add_test(NAME editor_undo COMMAND test_editor_undo)

# Issue #888 findings 85, 76, 77: Save in the Stop prompt writes the edit-time scene (SaveBeforePrompt.hpp + EditorState), a
# dragged Timeline key passes other keys without deleting them (TimelineKeyMove.hpp), LOD distance mode keeps typed distances.
add_executable(test_stop_save_timeline_lod test_stop_save_timeline_lod.cpp)
target_include_directories(test_stop_save_timeline_lod PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_stop_save_timeline_lod PRIVATE okay_editor_core okay::engine)
add_test(NAME stop_save_timeline_lod COMMAND test_stop_save_timeline_lod)

# The Inspector lock and other editor object references (editor/ObjectRef.hpp): held by GUID, so undo / redo / delete / a new
# scene never make them point at another object that reused a freed address; a lock on a gone object shows nothing.
add_executable(test_inspector_lock test_inspector_lock.cpp)
target_include_directories(test_inspector_lock PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_inspector_lock PRIVATE okay_editor_core okay::engine)
add_test(NAME inspector_lock COMMAND test_inspector_lock)

# Prefab mode (EditorState): open a prefab on its own, edit, save, go back; nested levels, per-level undo, instance refresh, Play refused.
add_executable(test_prefab_mode test_prefab_mode.cpp)
target_include_directories(test_prefab_mode PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_prefab_mode PRIVATE okay_editor_core okay::engine)
add_test(NAME prefab_mode COMMAND test_prefab_mode)

# The editor's prefab actions (editor/PrefabEdit; ImGui-free): override detection, per-field and per-component Revert / Apply, Apply updating the
# other instances, nested prefabs and variants, objects added to or lost from an instance, Create Variant, and undo / redo that moves the prefab files too.
add_executable(test_prefab_editor test_prefab_editor.cpp)
target_include_directories(test_prefab_editor PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_prefab_editor PRIVATE okay_editor_core okay::engine)
add_test(NAME prefab_editor COMMAND test_prefab_editor)

# Save, load and unsaved changes in the editor (ImGui-free EditorState): atomic saves, all-or-nothing Open and New Project, Play edits never saved.
add_executable(test_project_save test_project_save.cpp)
target_link_libraries(test_project_save PRIVATE okay_editor_core okay::engine)
add_test(NAME project_save COMMAND test_project_save)

# The project's own state (project.okayproj, build settings, profiles, tags, layers): every field set, written, read back; old files load.
# The build pipeline's pure logic (okay/Core/BuildPipeline.hpp): layout planner, data-folder lookup, dependency walk,
# build manifest, report, zip, and the Build Settings text. The end-to-end export check is tests/export/verify_layout.sh.
add_executable(test_build_pipeline test_build_pipeline.cpp)
target_link_libraries(test_build_pipeline PRIVATE okay::engine)
add_test(NAME build_pipeline COMMAND test_build_pipeline)

add_executable(test_project_state test_project_state.cpp)
target_link_libraries(test_project_state PRIVATE okay::engine)
add_test(NAME project_state COMMAND test_project_state)
# Secrets that were plain lines now live in protected per-user files (shared/SavedSecret.hpp, editor/BuildSecrets.hpp): the
# Build Settings' game server password (was srvPassword= in the project folder) and the launcher's Tenor key (was tenor_key= in
# launcher.cfg). Round trip, the move from the old line, no plain secret in the new file. A fake protector stands in for DPAPI.
add_executable(test_saved_secrets test_saved_secrets.cpp)
target_link_libraries(test_saved_secrets PRIVATE okay::engine)
add_test(NAME saved_secrets COMMAND test_saved_secrets)

# The Build Settings window's logic (pages, search, presets, validation, history, commands) and the player's extra config keys.
add_executable(test_build_settings test_build_settings.cpp)
target_link_libraries(test_build_settings PRIVATE okay::engine)
add_test(NAME build_settings COMMAND test_build_settings)

# Damaged or unusual project, texture-meta and material files load safely (issue #888 findings 74, 75, 78).
add_executable(test_data_load_checks test_data_load_checks.cpp)
target_link_libraries(test_data_load_checks PRIVATE okay::engine)
add_test(NAME data_load_checks COMMAND test_data_load_checks)

# Upgrading a project to the editor's version (editor/ProjectUpgrade.*, ImGui-free): backup, check and rewrite of scenes and prefabs, stamp, restore, failure injection at every step, and the gate that asks before anything is touched.
add_executable(test_project_upgrade test_project_upgrade.cpp)
target_include_directories(test_project_upgrade PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_project_upgrade PRIVATE okay_editor_core okay::engine)
target_compile_definitions(test_project_upgrade PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME project_upgrade COMMAND test_project_upgrade)

# The Project panel's logic (editor/ProjectBrowser.*, ImGui-free): folder model, safe create / rename / move / copy / delete with undo, references rewritten, clipboard, failure injection at every file step.
add_executable(test_project_panel test_project_panel.cpp)
target_include_directories(test_project_panel PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_project_panel PRIVATE okay_editor_core okay::engine)
add_test(NAME project_panel COMMAND test_project_panel)

# The Project panel on the asset database and the thumbnail cache: listing / search / filters / used-by / info from the database, incremental refresh (5,000 assets timed), thumbnails by GUID + hash (hit, miss, invalidate, disk, frame budget), rename / move / delete keep GUIDs and badge broken references.
add_executable(test_project_panel_db test_project_panel_db.cpp)
target_include_directories(test_project_panel_db PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_project_panel_db PRIVATE okay_editor_core okay::engine)
add_test(NAME project_panel_db COMMAND test_project_panel_db)

# A Project panel thumbnail renders without shadow maps or post passes and leaves the Scene view's state (editor perf, 2026-11-25).
add_executable(test_thumbnail_render_cost test_thumbnail_render_cost.cpp)
target_link_libraries(test_thumbnail_render_cost PRIVATE okay::engine)
add_test(NAME thumbnail_render_cost COMMAND test_thumbnail_render_cost)

# The Direct3D 11 renderer's compiled shaders kept between runs (ShaderBundle.hpp CompileCache): compile counts per start (editor perf, 2026-11-25).
add_executable(test_shader_compile_cache test_shader_compile_cache.cpp)
target_link_libraries(test_shader_compile_cache PRIVATE okay::engine)
add_test(NAME shader_compile_cache COMMAND test_shader_compile_cache)

# A picture changed on disk or reimported is shown changed in the Scene view: InvalidateTextureCacheForFile drops every cache key that names the file (relative, ./, absolute), and Browser::TakeChangedFiles hands out the files a scan found changed plus every hand reimport, once each.
add_executable(test_texture_reimport test_texture_reimport.cpp)
target_include_directories(test_texture_reimport PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_texture_reimport PRIVATE okay_editor_core okay::engine)
add_test(NAME texture_reimport COMMAND test_texture_reimport)

# Why a model did not import, in plain words (DescribeModelImportProblem): missing, folder, empty, unknown extension, a picture renamed to .glb, text in a .glb, glTF 1, cut-off files, broken JSON, not an FBX, the seam reader's own error.
add_executable(test_model_import_problem test_model_import_problem.cpp)
target_link_libraries(test_model_import_problem PRIVATE okay::engine)
add_test(NAME model_import_problem COMMAND test_model_import_problem)

# The Project panel's right-click menus (editor/ProjectContextModel.hpp, header-only, no ImGui, no engine): order, labels and plurals of the item, folder, tree, favourites and empty-space menus, what is greyed and why, no doubled separators, Copy Text, Assets-relative paths, the file types that run code (never offered to the system's open, and .js is not a text file), a folder that is gone, the path text helpers (Outermost, NearestFolder), the Move to... rule, Set as Start Scene, dates and the Properties rows.
add_executable(test_project_context_model test_project_context_model.cpp)
target_compile_features(test_project_context_model PRIVATE cxx_std_17)
target_include_directories(test_project_context_model PRIVATE ${PROJECT_SOURCE_DIR}/editor)
add_test(NAME project_context_model COMMAND test_project_context_model)

# What the new Project panel menu items do on real folders: the dialogue / quest / behavior tree / cutscene files the Create menu makes (read back and validated, written safely), Reimport All in Folder, folder numbers for Properties, Duplicate and Paste on a selection, and Move to... (the picker's rule and Browser::Move agree).
add_executable(test_project_menu_ops test_project_menu_ops.cpp)
target_include_directories(test_project_menu_ops PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_project_menu_ops PRIVATE okay_editor_core okay::engine)
add_test(NAME project_menu_ops COMMAND test_project_menu_ops)

# The editor's launcher (editor/LaunchFile.cpp: Open with Default App, Open in External Editor, Show in Explorer) with fake programs on PATH: a hostile file name arrives as one argument, a name that starts with "-" is not an option, programs and scripts are refused, nothing goes through a shell. Linux only (fork + execv); the Windows half uses ShellExecuteW and is only compile-checked.
if(NOT WIN32)
    add_executable(test_launch_file test_launch_file.cpp ${PROJECT_SOURCE_DIR}/editor/LaunchFile.cpp)
    target_compile_features(test_launch_file PRIVATE cxx_std_17)
    target_include_directories(test_launch_file PRIVATE ${PROJECT_SOURCE_DIR}/editor)
    add_test(NAME launch_file COMMAND test_launch_file)
endif()

# The web export's C++ parts: Build Settings > Web's sizes and local Run in browser server (editor/WebRun.cpp: request
# parsing, the path rules, a real loopback GET of a 3 MB file, an idle connection) and the web player's save folder and
# prefs timing (platform/web/WebPlayer.hpp). The loopback part runs on Linux; on Windows the pure parts run.
add_executable(test_web_export test_web_export.cpp ${PROJECT_SOURCE_DIR}/editor/WebRun.cpp)
target_link_libraries(test_web_export PRIVATE okay::engine)
add_test(NAME web_export COMMAND test_web_export)

# Import settings that really change behaviour: texture Filter / Wrap / Mipmaps (software sampler + sidecar read by the OpenGL path), model Normals / Smoothing angle / Import animations.
add_executable(test_import_settings_real test_import_settings_real.cpp)
target_link_libraries(test_import_settings_real PRIVATE okay::engine)
add_test(NAME import_settings_real COMMAND test_import_settings_real)

# Save coverage: every component type the engine has survives a scene save and load (and the Enabled switch with it); two colliders / audio sources on one object both do.
add_executable(test_save_coverage test_save_coverage.cpp)
target_link_libraries(test_save_coverage PRIVATE okay::engine)
add_test(NAME save_coverage COMMAND test_save_coverage)

# Two of every serializable component, plus prefab apply, undo deltas, diff/merge, copy and export.
add_executable(test_duplicate_components test_duplicate_components.cpp)
target_link_libraries(test_duplicate_components PRIVATE okay::engine)
target_compile_definitions(test_duplicate_components PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME duplicate_components COMMAND test_duplicate_components)

add_executable(test_ui_overlays test_ui_overlays.cpp)
target_link_libraries(test_ui_overlays PRIVATE okay::engine)
add_test(NAME ui_overlays COMMAND test_ui_overlays)

add_executable(test_ui_nav_touch test_ui_nav_touch.cpp)
target_link_libraries(test_ui_nav_touch PRIVATE okay::engine)
add_test(NAME ui_nav_touch COMMAND test_ui_nav_touch)

add_executable(test_jump test_jump.cpp)
target_link_libraries(test_jump PRIVATE okay::engine)
add_test(NAME jump COMMAND test_jump)

add_executable(test_fp_hand test_fp_hand.cpp)
target_link_libraries(test_fp_hand PRIVATE okay::engine)
add_test(NAME fp_hand COMMAND test_fp_hand)

add_executable(test_fp_hand_normal test_fp_hand_normal.cpp)
target_link_libraries(test_fp_hand_normal PRIVATE okay::engine)
add_test(NAME fp_hand_normal COMMAND test_fp_hand_normal)

# Headless pictures of the first-person hand (a tool, not a test). docs/try_it.md 7z.
add_executable(fp_hand_shot fp_hand_shot.cpp)
target_link_libraries(fp_hand_shot PRIVATE okay::engine)
if(FP_SHOT_BEFORE)
    target_compile_definitions(fp_hand_shot PRIVATE FPSHOT_BEFORE)
endif()

add_executable(test_run_feel test_run_feel.cpp)
target_link_libraries(test_run_feel PRIVATE okay::engine)
add_test(NAME run_feel COMMAND test_run_feel)

add_executable(test_view_ground test_view_ground.cpp)
target_link_libraries(test_view_ground PRIVATE okay::engine)
add_test(NAME view_ground COMMAND test_view_ground)

add_executable(test_view_upgrade test_view_upgrade.cpp)
target_link_libraries(test_view_upgrade PRIVATE okay::engine)
add_test(NAME view_upgrade COMMAND test_view_upgrade)

add_executable(test_one_controller test_one_controller.cpp)
target_link_libraries(test_one_controller PRIVATE okay::engine)
add_test(NAME one_controller COMMAND test_one_controller)

add_executable(test_player_controller test_player_controller.cpp)
target_link_libraries(test_player_controller PRIVATE okay::engine)
add_test(NAME player_controller COMMAND test_player_controller)

# The account service core is header-only, so this test just needs the engine's
# public include path and C++17 — no engine link required.
add_executable(test_account test_account.cpp)
target_compile_features(test_account PRIVATE cxx_std_17)
target_include_directories(test_account PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME account COMMAND test_account)

# OkayBackend round 2 (docs/platform/okay_backend.md): every auth flow AccountService sends (sign-up, sign-in, refresh, session
# check, password reset, account changes, sign-out) must send byte-identical requests to the golden texts recorded before the
# move, and the Supabase provider called directly must send the same. Fake server only: no request leaves the process.
add_executable(test_okay_backend_golden_auth test_okay_backend_golden_auth.cpp)
target_compile_features(test_okay_backend_golden_auth PRIVATE cxx_std_17)
target_include_directories(test_okay_backend_golden_auth PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME okay_backend_golden_auth COMMAND test_okay_backend_golden_auth)
# OkayBackend round 3: every table request and database function call that moved onto okay::backend::Database
# (AccountService's username check, cloud saves and leaderboards; Matchmaking; MatchResults; Matchmaker's queue) must send
# byte-identical requests to the golden texts recorded before the move, and the Supabase provider called directly the same.
# Fake server only. Links the engine for Matchmaker and the shared account.
add_executable(test_okay_backend_golden_db test_okay_backend_golden_db.cpp)
target_link_libraries(test_okay_backend_golden_db PRIVATE okay::engine)
add_test(NAME okay_backend_golden_db COMMAND test_okay_backend_golden_db)
# OkayBackend round 4: every Storage and Functions request (chat attachments and media library, workshop uploads, the
# launcher's Official game admin tab, "Delete my account", the session ticket) must send byte-identical requests, file bodies
# and time limits included, to the golden texts recorded before the move, and the Supabase provider called directly the
# same; the updater's releases address must keep its exact text and never follow the backend setting. Fake server only.
# Small on purpose: the shared account (Account.cpp) and the version list reader are compiled in, not the whole engine.
add_executable(test_okay_backend_golden_storage test_okay_backend_golden_storage.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Platform/Account/Account.cpp)
target_compile_features(test_okay_backend_golden_storage PRIVATE cxx_std_17)
target_include_directories(test_okay_backend_golden_storage PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared
    ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(test_okay_backend_golden_storage PRIVATE Threads::Threads ${CMAKE_DL_LIBS} okay::crypto)
if(WIN32)
    target_link_libraries(test_okay_backend_golden_storage PRIVATE shell32)
endif()
add_test(NAME okay_backend_golden_storage COMMAND test_okay_backend_golden_storage)
# OkayBackend round 5: every table request and database function call of the community headers, part 1 (Profiles, Friends,
# BlockList, Privacy's ProfilesGet, Invites, Parties) must send byte-identical requests to the golden texts recorded before the
# move, and the Supabase provider called directly the same. Fake server only. Header-only, like test_okay_backend.
# OkayGateway on the client (docs/online/okay_gateway.md): admin writes go to the gateway's admin routes with the session,
# fall back to the direct table write only when the gateway is not deployed, and never after a refusal. Fake server only.
add_executable(test_gateway_client test_gateway_client.cpp)
target_compile_features(test_gateway_client PRIVATE cxx_std_17)
target_include_directories(test_gateway_client PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME gateway_client COMMAND test_gateway_client)
add_executable(test_okay_backend_golden_community1 test_okay_backend_golden_community1.cpp)
target_compile_features(test_okay_backend_golden_community1 PRIVATE cxx_std_17)
target_include_directories(test_okay_backend_golden_community1 PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME okay_backend_golden_community1 COMMAND test_okay_backend_golden_community1)
# OkayBackend round 6: every table request and database function call of the community headers, part 2 (Messages: direct
# messages, group chats, reactions, typing and read marks, search, edit history, pins; Servers: servers, channels, members,
# likes, owner management; both with the text form of ProfilesGet) must send byte-identical requests to the golden texts
# recorded before the move, and the Supabase provider called directly the same. Fake server only. Header-only.
add_executable(test_okay_backend_golden_community2 test_okay_backend_golden_community2.cpp)
target_compile_features(test_okay_backend_golden_community2 PRIVATE cxx_std_17)
target_include_directories(test_okay_backend_golden_community2 PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME okay_backend_golden_community2 COMMAND test_okay_backend_golden_community2)
# OkayBackend core: provider choice (OKAY_BACKEND, backend.json) and AccountService following it, the request builder's
# header order, the transports, reading token claims. Header-only, no network.
add_executable(test_okay_backend test_okay_backend.cpp)
target_compile_features(test_okay_backend PRIVATE cxx_std_17)
target_include_directories(test_okay_backend PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME okay_backend COMMAND test_okay_backend)

# OkayBackend, the move to AWS round 1 (docs/platform/okay_backend.md section 20): SigV4 against AWS's published examples, the
# per-service switch (config/backend.json) and StorageSwitch's modes, S3 request shapes through a recording transport,
# AccountService::Storage() following the switch, and the migration copy between two fake stores (copy, SHA-256 check, resume,
# dry run). No network, no real account. Built twice: linked with the engine (libsodium's HMAC, as in a release) and header-only
# (the engine's own HMAC-SHA256, where libsodium is not built); both must give AWS's documented signatures.
foreach(_okay_aws_t okay_backend_aws okay_backend_aws_nosodium)
    add_executable(test_${_okay_aws_t} test_okay_backend_aws.cpp)
    target_compile_features(test_${_okay_aws_t} PRIVATE cxx_std_17)
    target_include_directories(test_${_okay_aws_t} PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    target_compile_definitions(test_${_okay_aws_t} PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${_okay_aws_t} COMMAND test_${_okay_aws_t})
endforeach()
target_link_libraries(test_okay_backend_aws PRIVATE okay::engine)

# The mobile app's server clients against a fake server (no network): project cloud sync (okay/Platform/ProjectSync.hpp) with
# every three-way case, conflict copies, offline and resumed syncs, a refused (stale) commit, bad downloads and scene merging
# through a merge hook; private test sessions (TestSessions.hpp); server notifications (Notifications.hpp) folded into the one
# feed (shared/NotificationFeed.hpp); the text filter (TextFilter.hpp) and where it is applied; avatar upload (Friends) and the
# workshop's platform field. Header-only. The SQL side is tests/scripts/test_mobile_backend_sql.sh.
add_executable(test_mobile_backend test_mobile_backend.cpp)
target_compile_features(test_mobile_backend PRIVATE cxx_std_17)
target_include_directories(test_mobile_backend PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME mobile_backend COMMAND test_mobile_backend)

# The editor's sign-in gate (editor/SignInGate.hpp): no session blocked, a confirmed session opens, an unconfirmed one is
# blocked (no offline grace), the test switch, and the player / exported games never gated. Header-only like test_account.
add_executable(test_editor_signin_gate test_editor_signin_gate.cpp)
target_compile_features(test_editor_signin_gate PRIVATE cxx_std_17)
target_include_directories(test_editor_signin_gate PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_editor_signin_gate PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME editor_signin_gate COMMAND test_editor_signin_gate)

# The editor closes when the launcher that started it has gone (editor/LauncherWatch.hpp): once a second, one close
# request through the quit prompt, not repeated after Cancel; plus source checks of the editor and launcher wiring.
add_executable(test_editor_launcher_watch test_editor_launcher_watch.cpp)
target_compile_features(test_editor_launcher_watch PRIVATE cxx_std_17)
target_include_directories(test_editor_launcher_watch PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_editor_launcher_watch PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME editor_launcher_watch COMMAND test_editor_launcher_watch)

# The ONE SHA-256 (engine/include/okay/Crypto/Sha256.hpp) against the three old copies kept as references, RFC 4231 HMAC and
# RFC 7914 PBKDF2 vectors, and password records written by the old code (docs/platform/sha256_comparison.md). Header-only: no link needed.
add_executable(test_sha256_unify test_sha256_unify.cpp)
target_compile_features(test_sha256_unify PRIVATE cxx_std_17)
target_include_directories(test_sha256_unify PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME sha256_unify COMMAND test_sha256_unify)
# Comparison tool (not a test): speed, memory and Python-hashlib differential of the old copies and the new one.
# python3 scripts/sha256_python_diff.py <build>/tests/sha256_compare   |   sha256_compare bench
add_executable(sha256_compare sha256_compare.cpp)
target_compile_features(sha256_compare PRIVATE cxx_std_17)
target_include_directories(sha256_compare PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)

# Exercises the okay::Account facade and the account_* OkayScript builtins, so
# this one links the engine.
add_executable(test_account_script test_account_script.cpp)
target_link_libraries(test_account_script PRIVATE okay::engine)
add_test(NAME account_script COMMAND test_account_script)

add_executable(test_worldtoscreen test_worldtoscreen.cpp)
target_link_libraries(test_worldtoscreen PRIVATE okay::engine)
add_test(NAME worldtoscreen COMMAND test_worldtoscreen)

add_executable(test_worldcanvas test_worldcanvas.cpp)
target_link_libraries(test_worldcanvas PRIVATE okay::engine)
add_test(NAME worldcanvas COMMAND test_worldcanvas)

add_executable(test_vehicle test_vehicle.cpp)
target_link_libraries(test_vehicle PRIVATE okay::engine)
add_test(NAME vehicle COMMAND test_vehicle)
add_executable(test_vehicle_drive test_vehicle_drive.cpp)
target_link_libraries(test_vehicle_drive PRIVATE okay::engine)
add_test(NAME vehicle_drive COMMAND test_vehicle_drive)
add_executable(test_vehicle_world test_vehicle_world.cpp)
target_link_libraries(test_vehicle_world PRIVATE okay::engine)
target_compile_definitions(test_vehicle_world PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vehicle_world COMMAND test_vehicle_world)
# Water surface (Gerstner-style waves), buoyancy, the boat and the Boat Lake example (docs/rendering/terrain_water.md).
add_executable(test_boat test_boat.cpp)
target_link_libraries(test_boat PRIVATE okay::engine)
target_compile_definitions(test_boat PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME boat COMMAND test_boat)

add_executable(test_vehicle_seat test_vehicle_seat.cpp)
target_link_libraries(test_vehicle_seat PRIVATE okay::engine)
target_compile_definitions(test_vehicle_seat PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vehicle_seat COMMAND test_vehicle_seat)
add_executable(test_vehicle_controls test_vehicle_controls.cpp)
target_link_libraries(test_vehicle_controls PRIVATE okay::engine)
add_test(NAME vehicle_controls COMMAND test_vehicle_controls)
add_executable(test_vehicle_seat_fit test_vehicle_seat_fit.cpp)
target_link_libraries(test_vehicle_seat_fit PRIVATE okay::engine)
add_test(NAME vehicle_seat_fit COMMAND test_vehicle_seat_fit)

add_executable(test_survival test_survival.cpp)
target_link_libraries(test_survival PRIVATE okay::engine)
add_test(NAME survival COMMAND test_survival)

add_executable(test_volumes test_volumes.cpp)
target_link_libraries(test_volumes PRIVATE okay::engine)
add_test(NAME volumes COMMAND test_volumes)

add_executable(test_minimap test_minimap.cpp)
target_link_libraries(test_minimap PRIVATE okay::engine)
add_test(NAME minimap COMMAND test_minimap)

add_executable(test_daynight test_daynight.cpp)
target_link_libraries(test_daynight PRIVATE okay::engine)
add_test(NAME daynight COMMAND test_daynight)

add_executable(test_npc_crafting test_npc_crafting.cpp)
target_link_libraries(test_npc_crafting PRIVATE okay::engine)
add_test(NAME npc_crafting COMMAND test_npc_crafting)

# Melee hit window and arc, gun fire rate / ammo / reload, weapon files.
add_executable(test_weapons test_weapons.cpp)
target_link_libraries(test_weapons PRIVATE okay::engine)
target_compile_definitions(test_weapons PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME weapons COMMAND test_weapons)

add_executable(test_script_ui test_script_ui.cpp)
target_link_libraries(test_script_ui PRIVATE okay::engine)
add_test(NAME script_ui COMMAND test_script_ui)

# OkayUI's widgets drawn on the software painter (okayui/soft) and read back pixel by pixel.
if(TARGET okay_ui_soft)
    add_executable(test_okayui test_okayui.cpp)
    target_link_libraries(test_okayui PRIVATE okay_ui_soft)
    add_test(NAME okayui COMMAND test_okayui)
endif()

# The own-stack dogfood switch (OKAY_OWN_STACK build option, OKAY_OWN_STACK=1 at run time) and the one-line startup stack report.
# Two entries because the platform and FBX choices are cached on first use: what the build does alone, and what the variable does.
add_executable(test_own_stack test_own_stack.cpp)
target_include_directories(test_own_stack PRIVATE ${CMAKE_SOURCE_DIR}/shared)
target_link_libraries(test_own_stack PRIVATE okay::engine)
add_executable(test_own_switches test_own_switches.cpp)
target_include_directories(test_own_switches PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME own_switches COMMAND test_own_switches)
# The configured okay::platform default (cmake/OkayPlatform.cmake: own on every desktop since SDL2 left, sdl2 only on the web): the default-build check expects it.
target_compile_definitions(test_own_stack PRIVATE OKAY_EXPECT_PLATFORM="${OKAY_PLATFORM_BACKEND}")
add_test(NAME own_stack COMMAND test_own_stack)
add_test(NAME own_stack_env COMMAND test_own_stack env)
add_test(NAME own_stack_third_party COMMAND test_own_stack thirdparty)
# Our own model readers are the default (2026-11-17): the default-build check expects them when every reader option is ON.
if(_okay_all_readers_on)
    target_compile_definitions(test_own_stack PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME release_refuses_own_crypto COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_release_own_stack.sh --self-test)
add_test(NAME fetch_tarball_pin COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/test_fetch_tarball.sh)   # SHA-256 pinning of downloads (offline)

add_executable(test_character_parts test_character_parts.cpp)
target_link_libraries(test_character_parts PRIVATE okay::engine)
add_test(NAME character_parts COMMAND test_character_parts)

add_executable(test_character_feel test_character_feel.cpp)
target_link_libraries(test_character_feel PRIVATE okay::engine)
add_test(NAME character_feel COMMAND test_character_feel)

add_executable(test_animator_edit test_animator_edit.cpp)
target_link_libraries(test_animator_edit PRIVATE okay::engine)
add_test(NAME animator_edit COMMAND test_animator_edit)

add_executable(test_pause_menu test_pause_menu.cpp)
target_link_libraries(test_pause_menu PRIVATE okay::engine)
add_test(NAME pause_menu COMMAND test_pause_menu)

add_executable(test_ui_input_guard test_ui_input_guard.cpp)
target_link_libraries(test_ui_input_guard PRIVATE okay::engine)
add_test(NAME ui_input_guard COMMAND test_ui_input_guard)

# Display settings model: window modes, resolutions, vsync, quality preset (no window needed)
add_executable(test_display_settings test_display_settings.cpp)
target_link_libraries(test_display_settings PRIVATE okay::engine)
add_test(NAME display_settings COMMAND test_display_settings)

# okay::hw: cpuid decoding, profile pick, overrides, fallbacks, real detection and its cost (docs/engine/hardware_detection.md)
add_executable(test_hardware test_hardware.cpp)
target_link_libraries(test_hardware PRIVATE okay::engine)
add_test(NAME hardware COMMAND test_hardware)

add_executable(test_char_anim test_char_anim.cpp)
target_link_libraries(test_char_anim PRIVATE okay::engine)
add_test(NAME char_anim COMMAND test_char_anim)

add_executable(test_char_state_anim test_char_state_anim.cpp)
target_link_libraries(test_char_state_anim PRIVATE okay::engine)
add_test(NAME char_state_anim COMMAND test_char_state_anim)

add_executable(test_char_blend test_char_blend.cpp)
target_link_libraries(test_char_blend PRIVATE okay::engine)
add_test(NAME char_blend COMMAND test_char_blend)

add_executable(test_char_anim_events test_char_anim_events.cpp)
target_link_libraries(test_char_anim_events PRIVATE okay::engine)
add_test(NAME char_anim_events COMMAND test_char_anim_events)

add_executable(test_fp_punch test_fp_punch.cpp)
target_link_libraries(test_fp_punch PRIVATE okay::engine)
add_test(NAME fp_punch COMMAND test_fp_punch)

add_executable(test_char_editor_parts test_char_editor_parts.cpp)
target_link_libraries(test_char_editor_parts PRIVATE okay::engine)
add_test(NAME char_editor_parts COMMAND test_char_editor_parts)

add_executable(test_voxel_dig test_voxel_dig.cpp)
target_link_libraries(test_voxel_dig PRIVATE okay::engine)
add_test(NAME voxel_dig COMMAND test_voxel_dig)

# Voxel terrain edit path (docs/rendering/terrain_water.md): the surface after any edit equals a full rebuild, the faster marching-cubes
# loop equals the original bit for bit, the running game draws the terrain in chunk objects that look like one big mesh, the
# brushes and the local floater cleanup do what they always did, and bad brush numbers no longer write NaN into the field.
add_executable(test_voxel_edit test_voxel_edit.cpp)
target_link_libraries(test_voxel_edit PRIVATE okay::engine)
add_test(NAME voxel_edit COMMAND test_voxel_edit)

add_executable(test_voxel_materials test_voxel_materials.cpp)
target_link_libraries(test_voxel_materials PRIVATE okay::engine)
add_test(NAME voxel_materials COMMAND test_voxel_materials)

add_executable(test_voxel_aim test_voxel_aim.cpp)
target_link_libraries(test_voxel_aim PRIVATE okay::engine)
add_test(NAME voxel_aim COMMAND test_voxel_aim)

add_executable(test_voxel_digger_real test_voxel_digger_real.cpp)
target_link_libraries(test_voxel_digger_real PRIVATE okay::engine)
add_test(NAME voxel_digger_real COMMAND test_voxel_digger_real)

add_executable(test_voxel_more test_voxel_more.cpp)
target_link_libraries(test_voxel_more PRIVATE okay::engine)
target_compile_definitions(test_voxel_more PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME voxel_more COMMAND test_voxel_more)

add_executable(test_voxel_bughunt test_voxel_bughunt.cpp)
target_link_libraries(test_voxel_bughunt PRIVATE okay::engine)
add_test(NAME voxel_bughunt COMMAND test_voxel_bughunt)
add_executable(test_voxel_chunks test_voxel_chunks.cpp)
target_link_libraries(test_voxel_chunks PRIVATE okay::engine)
add_test(NAME voxel_chunks COMMAND test_voxel_chunks)
# One set of curve formulas (Math/Curves) for Spline, Modeling/Curve, DollyPath and the DOTween path (#422 finding 6): same bits.
add_executable(test_curve_formulas test_curve_formulas.cpp)
target_link_libraries(test_curve_formulas PRIVATE okay::engine)
add_test(NAME curve_formulas COMMAND test_curve_formulas)

# Constraints kept true and shape-keeping deform (docs/design/automation_capabilities.md, rows M-38, M-39): the part
# placement solver (every kind, conflicts, free directions, a recipe's constraints), mean value coordinates, the lattice,
# cage and handle-move rows. With OKAY_SHOT_DIR set it saves pictures of the deformed models.
add_executable(test_model_constraints test_model_constraints.cpp)
target_link_libraries(test_model_constraints PRIVATE okay::engine)
add_test(NAME model_constraints COMMAND test_model_constraints)
# One Base64 (engine/include/okay/Core/Base64.hpp, #422 audit item 24): the same bytes as the copies it replaced.
# Engine systems compiled from OkayScript against their C++ versions (docs/status/okayscript_migration.md).
add_executable(test_okayscript_systems test_okayscript_systems.cpp)
target_link_libraries(test_okayscript_systems PRIVATE okay::engine)
add_test(NAME okayscript_systems COMMAND test_okayscript_systems)

add_executable(test_base64 test_base64.cpp)
target_link_libraries(test_base64 PRIVATE okay::engine)
add_test(NAME base64 COMMAND test_base64)
# One file size + time helper (engine/include/okay/Core/FileStamp.hpp, #422 audit item 26): the same answers as the three copies.
add_executable(test_file_stamp test_file_stamp.cpp)
target_link_libraries(test_file_stamp PRIVATE okay::engine)
add_test(NAME file_stamp COMMAND test_file_stamp)
# The renderers' mesh-change hash (engine/include/okay/Render/MeshHash.hpp): every bit counts, and it is much faster.
add_executable(test_mesh_hash test_mesh_hash.cpp)
target_link_libraries(test_mesh_hash PRIVATE okay::engine)
add_test(NAME mesh_hash COMMAND test_mesh_hash)
# Terrain and Water rebuilt every vertex normal through a std::map weld (docs/rendering/terrain_water.md): same normals, far faster.
add_executable(test_terrain_water_speed test_terrain_water_speed.cpp)
target_link_libraries(test_terrain_water_speed PRIVATE okay::engine)
add_test(NAME terrain_water_speed COMMAND test_terrain_water_speed)
# The shipped examples/voxel scenes open and dig (OKAY_WRITE_VOXEL_EXAMPLES=1 rewrites them from the Sandbox template).
add_executable(test_voxel_examples test_voxel_examples.cpp)
target_link_libraries(test_voxel_examples PRIVATE okay::engine)
target_compile_definitions(test_voxel_examples PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME voxel_examples COMMAND test_voxel_examples)
# Bugs the terrain audit proved (docs/rendering/terrain_water.md): the heightmap digger ignored open bags and the main camera, and a
# World Streamer threw away a dug voxel cell when it unloaded it.
add_executable(test_terrain_audit test_terrain_audit.cpp)
target_link_libraries(test_terrain_audit PRIVATE okay::engine)
add_test(NAME terrain_audit COMMAND test_terrain_audit)
# Not a test: prints per-frame numbers for digging in a voxel terrain (docs/rendering/terrain_water.md). Built, never run by ctest.
add_executable(bench_voxel_edit bench_voxel_edit.cpp)
target_link_libraries(bench_voxel_edit PRIVATE okay::engine)
add_executable(bench_voxel_real bench_voxel_real.cpp)
target_link_libraries(bench_voxel_real PRIVATE okay::engine)
add_executable(test_voxel_overlay_depth test_voxel_overlay_depth.cpp)
target_link_libraries(test_voxel_overlay_depth PRIVATE okay::engine)
add_test(NAME voxel_overlay_depth COMMAND test_voxel_overlay_depth)

add_executable(bench_voxel_frame bench_voxel_frame.cpp)
target_link_libraries(bench_voxel_frame PRIVATE okay::engine)

add_executable(test_api_expand test_api_expand.cpp)
target_link_libraries(test_api_expand PRIVATE okay::engine)
add_test(NAME api_expand COMMAND test_api_expand)

add_executable(test_modeling test_modeling.cpp)
target_link_libraries(test_modeling PRIVATE okay::engine)
add_test(NAME modeling COMMAND test_modeling)

add_executable(test_physics_explode test_physics_explode.cpp)
target_link_libraries(test_physics_explode PRIVATE okay::engine)
add_test(NAME physics_explode COMMAND test_physics_explode)

add_executable(test_physics2d_casts test_physics2d_casts.cpp)
target_link_libraries(test_physics2d_casts PRIVATE okay::engine)
target_compile_definitions(test_physics2d_casts PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME physics2d_casts COMMAND test_physics2d_casts)

add_executable(test_subtree test_subtree.cpp)
target_link_libraries(test_subtree PRIVATE okay::engine)
add_test(NAME subtree COMMAND test_subtree)

add_executable(test_camera_cine test_camera_cine.cpp)
target_link_libraries(test_camera_cine PRIVATE okay::engine)
add_test(NAME camera_cine COMMAND test_camera_cine)

add_executable(test_player_fixes test_player_fixes.cpp)
target_link_libraries(test_player_fixes PRIVATE okay::engine)
add_test(NAME player_fixes COMMAND test_player_fixes)

# The player deep audit (docs/status/player_audit.md): one check per proven bug, each failing with OKAY_OLD_PLAYER=1.
add_executable(test_player_deep test_player_deep.cpp)
target_link_libraries(test_player_deep PRIVATE okay::engine)
add_test(NAME player_deep COMMAND test_player_deep)

# The shipped obstacle course scene (examples/player): the file is what the code writes; a player walks its stations.
add_executable(test_player_course test_player_course.cpp)
target_link_libraries(test_player_course PRIVATE okay::engine)
target_compile_definitions(test_player_course PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME player_course COMMAND test_player_course)
add_executable(test_player_feel test_player_feel.cpp)
target_link_libraries(test_player_feel PRIVATE okay::engine)
add_test(NAME player_feel COMMAND test_player_feel)
add_executable(test_player_feel_lab test_player_feel_lab.cpp)
target_link_libraries(test_player_feel_lab PRIVATE okay::engine)
target_compile_definitions(test_player_feel_lab PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME player_feel_lab COMMAND test_player_feel_lab)

add_executable(test_terrain_ops test_terrain_ops.cpp)
target_link_libraries(test_terrain_ops PRIVATE okay::engine)
add_test(NAME terrain_ops COMMAND test_terrain_ops)

add_executable(test_npc_ai test_npc_ai.cpp)
target_link_libraries(test_npc_ai PRIVATE okay::engine)
add_test(NAME npc_ai COMMAND test_npc_ai)

add_executable(test_perception test_perception.cpp)
target_link_libraries(test_perception PRIVATE okay::engine)
add_test(NAME perception COMMAND test_perception)

add_executable(test_mp_controllers test_mp_controllers.cpp)
target_link_libraries(test_mp_controllers PRIVATE okay::engine)
add_test(NAME mp_controllers COMMAND test_mp_controllers)

add_executable(test_net_player_spawn test_net_player_spawn.cpp)
target_link_libraries(test_net_player_spawn PRIVATE okay::engine)
add_test(NAME net_player_spawn COMMAND test_net_player_spawn)

add_executable(test_anim_layers test_anim_layers.cpp)
target_link_libraries(test_anim_layers PRIVATE okay::engine)
add_test(NAME anim_layers COMMAND test_anim_layers)

# Clip editing tools behind the Animation window: per-key easing (file + scene
# round-trips, older files), retiming, insert / remove time, mirror, pose values.
add_executable(test_anim_edit test_anim_edit.cpp)
target_link_libraries(test_anim_edit PRIVATE okay::engine)
add_test(NAME anim_edit COMMAND test_anim_edit)

add_executable(test_obj_import test_obj_import.cpp)
target_link_libraries(test_obj_import PRIVATE okay::engine)
add_test(NAME obj_import COMMAND test_obj_import)

add_executable(test_gltf_import test_gltf_import.cpp)
target_link_libraries(test_gltf_import PRIVATE okay::engine)
add_test(NAME gltf_import COMMAND test_gltf_import)

add_executable(test_glb_container test_glb_container.cpp)
target_link_libraries(test_glb_container PRIVATE okay::engine)
add_test(NAME glb_container COMMAND test_glb_container)

add_executable(test_skinning test_skinning.cpp)
target_link_libraries(test_skinning PRIVATE okay::engine)
add_test(NAME skinning COMMAND test_skinning)

add_executable(test_physics_joints test_physics_joints.cpp)
target_link_libraries(test_physics_joints PRIVATE okay::engine)
add_test(NAME physics_joints COMMAND test_physics_joints)

# Physics audit (docs/physics/physics.md): box contact points, the iterated solver on its own, the bugs the audit found
# (both physics qualities), the Improved quality, and how its settings are saved.
add_executable(test_physics_deep_bugs test_physics_deep_bugs.cpp)
target_link_libraries(test_physics_deep_bugs PRIVATE okay::engine)
add_test(NAME physics_deep_bugs COMMAND test_physics_deep_bugs)
add_executable(test_physics_deep_improved test_physics_deep_improved.cpp)
target_link_libraries(test_physics_deep_improved PRIVATE okay::engine)
add_test(NAME physics_deep_improved COMMAND test_physics_deep_improved)
add_executable(test_physics_upgrade test_physics_upgrade.cpp)
target_link_libraries(test_physics_upgrade PRIVATE okay::engine)
add_test(NAME physics_upgrade COMMAND test_physics_upgrade)
add_executable(test_physics_materials test_physics_materials.cpp)
target_link_libraries(test_physics_materials PRIVATE okay::engine)
add_test(NAME physics_materials COMMAND test_physics_materials)
add_executable(test_physics_toys test_physics_toys.cpp)
target_link_libraries(test_physics_toys PRIVATE okay::engine)
add_test(NAME physics_toys COMMAND test_physics_toys)
add_executable(test_physics_ground_grip test_physics_ground_grip.cpp)
target_link_libraries(test_physics_ground_grip PRIVATE okay::engine)
add_test(NAME physics_ground_grip COMMAND test_physics_ground_grip)
add_executable(test_physics_examples test_physics_examples.cpp)
target_link_libraries(test_physics_examples PRIVATE okay::engine)
add_test(NAME physics_examples COMMAND test_physics_examples WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_executable(test_physics_deep_save test_physics_deep_save.cpp)
target_link_libraries(test_physics_deep_save PRIVATE okay::engine)
add_test(NAME physics_deep_save COMMAND test_physics_deep_save)
add_executable(test_physics_deep_more test_physics_deep_more.cpp)
target_link_libraries(test_physics_deep_more PRIVATE okay::engine)
add_test(NAME physics_deep_more COMMAND test_physics_deep_more)

add_executable(test_math_extra test_math_extra.cpp)
target_link_libraries(test_math_extra PRIVATE okay::engine)
add_test(NAME math_extra COMMAND test_math_extra)

add_executable(test_2d_expand test_2d_expand.cpp)
target_link_libraries(test_2d_expand PRIVATE okay::engine)
add_test(NAME 2d_expand COMMAND test_2d_expand)

add_executable(test_phys_math test_phys_math.cpp)
target_link_libraries(test_phys_math PRIVATE okay::engine)
add_test(NAME phys_math COMMAND test_phys_math)

add_executable(test_angular2d test_angular2d.cpp)
target_link_libraries(test_angular2d PRIVATE okay::engine)
add_test(NAME angular2d COMMAND test_angular2d)

add_executable(test_physics2d_core test_physics2d_core.cpp)
target_link_libraries(test_physics2d_core PRIVATE okay::engine)
add_test(NAME physics2d_core COMMAND test_physics2d_core)

add_executable(test_angular3d test_angular3d.cpp)
target_link_libraries(test_angular3d PRIVATE okay::engine)
add_test(NAME angular3d COMMAND test_angular3d)

add_executable(test_hinge2d test_hinge2d.cpp)
target_link_libraries(test_hinge2d PRIVATE okay::engine)
add_test(NAME hinge2d COMMAND test_hinge2d)

add_executable(test_hinge3d test_hinge3d.cpp)
target_link_libraries(test_hinge3d PRIVATE okay::engine)
add_test(NAME hinge3d COMMAND test_hinge3d)

add_executable(test_net_backend test_net_backend.cpp)
target_link_libraries(test_net_backend PRIVATE okay::engine)
add_test(NAME net_backend COMMAND test_net_backend)

add_executable(test_anim_ik test_anim_ik.cpp)
target_link_libraries(test_anim_ik PRIVATE okay::engine)
add_test(NAME anim_ik COMMAND test_anim_ik)

add_executable(test_humanoid_template test_humanoid_template.cpp)
target_link_libraries(test_humanoid_template PRIVATE okay::engine)
add_test(NAME humanoid_template COMMAND test_humanoid_template)

add_executable(test_controllers_ik test_controllers_ik.cpp)
target_link_libraries(test_controllers_ik PRIVATE okay::engine)
add_test(NAME controllers_ik COMMAND test_controllers_ik)
add_executable(test_camera_after_ik test_camera_after_ik.cpp)
target_link_libraries(test_camera_after_ik PRIVATE okay::engine)
add_test(NAME camera_after_ik COMMAND test_camera_after_ik)


add_executable(test_anim_playback test_anim_playback.cpp)
target_link_libraries(test_anim_playback PRIVATE okay::engine)
add_test(NAME anim_playback COMMAND test_anim_playback)

add_executable(test_editor_plugins test_editor_plugins.cpp ${CMAKE_SOURCE_DIR}/editor/PluginScriptApi.cpp
               ${CMAKE_SOURCE_DIR}/editor/PluginRegistry.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptIde.cpp)
target_include_directories(test_editor_plugins PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_editor_plugins PRIVATE okay::engine)
find_package(Threads)
if(TARGET Threads::Threads)
    target_link_libraries(test_editor_plugins PRIVATE Threads::Threads)
endif()
target_compile_definitions(test_editor_plugins PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME editor_plugins COMMAND test_editor_plugins)

# The Script Editor's workspace model and the plugin registry (editor/ScriptIde.hpp, editor/PluginRegistry.hpp): Quick Open
# ranking, the symbol index (definitions, references, rename across OkayScript and Lua files), find/replace with regex, comment
# toggle, quick fixes, templates, local history and plugin commands / providers. Headless; the engine headers only.
add_executable(test_script_ide test_script_ide.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptIde.cpp ${CMAKE_SOURCE_DIR}/editor/PluginRegistry.cpp)
target_include_directories(test_script_ide PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_script_ide PRIVATE cxx_std_17)
target_link_libraries(test_script_ide PRIVATE okayscript::lang)   # the OkayScript templates and snippets go through the VM's parser
if(TARGET Threads::Threads)
    target_link_libraries(test_script_ide PRIVATE Threads::Threads)
endif()
add_test(NAME script_ide COMMAND test_script_ide)

# The Script Editor's compiled OkayScript (shared/ScriptIdeRunKinds.hpp, shared/ScriptIdeLanguageServer.hpp): game scripts, programs
# and module files told apart (the repository's own files), what okayscript is asked for each, the New Program / Module starters,
# the language server protocol's pieces, and the client against a stand-in server (this test run with --fake-lsp: it answers, dies,
# is started again, shuts down). OKAY_TEST_OKAYSCRIPT=<okayscript from okayscript/native/build.sh> also tries the real compiler.
add_executable(test_script_ide_compiled test_script_ide_compiled.cpp ${CMAKE_SOURCE_DIR}/shared/ScriptIdeRunKinds.cpp
               ${CMAKE_SOURCE_DIR}/shared/ScriptIdeLanguageServer.cpp ${CMAKE_SOURCE_DIR}/shared/ChildProcess.cpp
               ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptIde.cpp ${CMAKE_SOURCE_DIR}/editor/PluginRegistry.cpp)
target_include_directories(test_script_ide_compiled PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/tools/okay-cli
                           ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_script_ide_compiled PRIVATE cxx_std_17)
target_compile_definitions(test_script_ide_compiled PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(TARGET Threads::Threads)
    target_link_libraries(test_script_ide_compiled PRIVATE Threads::Threads)
endif()
add_test(NAME script_ide_compiled COMMAND test_script_ide_compiled)
set_tests_properties(script_ide_compiled PROPERTIES TIMEOUT 120)

add_executable(test_anim_state_machine test_anim_state_machine.cpp)
target_link_libraries(test_anim_state_machine PRIVATE okay::engine)
add_test(NAME anim_state_machine COMMAND test_anim_state_machine)

add_executable(test_ik_state_weight test_ik_state_weight.cpp)
target_link_libraries(test_ik_state_weight PRIVATE okay::engine)
add_test(NAME ik_state_weight COMMAND test_ik_state_weight)

# Cutscene sequences: the .okayseq text, evaluation, the SequencePlayer's events and actions
add_executable(test_sequence test_sequence.cpp)
target_link_libraries(test_sequence PRIVATE okay::engine)
target_compile_definitions(test_sequence PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME sequence COMMAND test_sequence)

# Localization: .okayloc / CSV round trips, fallback, plurals, settings, localized widgets, scripts, fonts
add_executable(test_localization test_localization.cpp)
target_link_libraries(test_localization PRIVATE okay::engine)
add_test(NAME localization COMMAND test_localization)

# Localization tools: translation grid, CSV / JSON, checker, key scanner, previews, font coverage
add_executable(test_loc_tools test_loc_tools.cpp)
target_link_libraries(test_loc_tools PRIVATE okay::engine)
add_test(NAME loc_tools COMMAND test_loc_tools)

# The Localization window's path onto those tools (editor/LocalizationTools, ImGui-free): a missing
# key, a placeholder mismatch and a pseudo-locale preview, the same functions DrawLocalizationWindow calls.
add_executable(test_loc_window test_loc_window.cpp ${PROJECT_SOURCE_DIR}/editor/LocalizationTools.cpp)
target_include_directories(test_loc_window PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(test_loc_window PRIVATE okay::engine)
add_test(NAME loc_window COMMAND test_loc_window)

# Localization runtime, second pass: keys, language matching, plural rules, number/select placeholders, CSV
add_executable(test_loc_runtime test_loc_runtime.cpp)
target_link_libraries(test_loc_runtime PRIVATE okay::engine)
add_test(NAME loc_runtime COMMAND test_loc_runtime)

# Accessibility: colour vision, safe palette, subtitles and captions, settings
add_executable(test_accessibility test_accessibility.cpp)
target_link_libraries(test_accessibility PRIVATE okay::engine)
add_test(NAME accessibility COMMAND test_accessibility)

# Focus graph (gamepad / keyboard UI navigation), the scene adapter, and the controls-screen model
add_executable(test_focus_remap test_focus_remap.cpp)
target_link_libraries(test_focus_remap PRIVATE okay::engine)
add_test(NAME focus_remap COMMAND test_focus_remap)

add_executable(test_ik_core test_ik_core.cpp)
target_link_libraries(test_ik_core PRIVATE okay::engine)
add_test(NAME ik_core COMMAND test_ik_core)

# IK Target, Aim Offset (recoil), and Pose Capture.
add_executable(test_anim_ik_components test_anim_ik_components.cpp)
target_link_libraries(test_anim_ik_components PRIVATE okay::engine)
add_test(NAME anim_ik_components COMMAND test_anim_ik_components)

# Animator getters, layer weight, root motion, per-kind IK, and the matching Engine API nodes.
add_executable(test_anim_ik_tools test_anim_ik_tools.cpp)
target_link_libraries(test_anim_ik_tools PRIVATE okay::engine)
add_test(NAME anim_ik_tools COMMAND test_anim_ik_tools)

# Look-At IK shares, clamp and eyes; Limb IK stretch.
add_executable(test_ik_look_stretch test_ik_look_stretch.cpp)
target_link_libraries(test_ik_look_stretch PRIVATE okay::engine)
add_test(NAME ik_look_stretch COMMAND test_ik_look_stretch)

# Foot IK toe/heel probes on a step, Look-At IK distance fade, Full Body IK stretch.
add_executable(test_ik_probes test_ik_probes.cpp)
target_link_libraries(test_ik_probes PRIVATE okay::engine)
add_test(NAME ik_probes COMMAND test_ik_probes)

# Look-At IK on imported rigs: the head's forward axis read off the rest pose.
add_executable(test_ik_rigs test_ik_rigs.cpp)
target_link_libraries(test_ik_rigs PRIVATE okay::engine)
target_compile_definitions(test_ik_rigs PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ik_rigs COMMAND test_ik_rigs)

add_executable(test_vs_nodes test_vs_nodes.cpp)
target_link_libraries(test_vs_nodes PRIVATE okay::engine)
add_test(NAME vs_nodes COMMAND test_vs_nodes)
add_executable(test_vs_inventory test_vs_inventory.cpp)
target_link_libraries(test_vs_inventory PRIVATE okay::engine)
target_compile_definitions(test_vs_inventory PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_inventory COMMAND test_vs_inventory)

# The Visual Script editor's graph model (save / load / paste), without drawing: the editor headers it includes take Dear ImGui's
# names, which OkayUI's compatibility layer declares (okayui/probe first: "imgui.h" is OkayUI's). Nothing is linked, nothing fetched.
# (Before 2026-11-27 these tests took Dear ImGui's own headers; Dear ImGui is no longer in the repository, docs/ui/own_ui_toolkit.md 33.)
set(OKAY_UI_COMPAT_INCLUDE ${CMAKE_SOURCE_DIR}/okayui/probe ${CMAKE_SOURCE_DIR}/okayui/include)
# The comparison tests okayui_editor_panels_imgui, okayui_hierarchy_imgui, okayui_inspector_imgui (Dear ImGui reference bodies against the
# OkayUI ports), okayui_host_layering, okayui_codeedit_imgui, okayui_panels_imgui (OkayUI hosted inside Dear ImGui windows) and
# editor_stale_modal (editor/ModalGuard.hpp over Dear ImGui's popup stack) were deleted with Dear ImGui: the OkayUI sides keep their golden
# pictures and behaviour checks (okayui_editor_panels, okayui_hierarchy, okayui_inspector, okayui_panels, okayui_codeedit,
# okayui_port_modalguard), and the hosting they checked is gone.

add_executable(test_vs_editor_model test_vs_editor_model.cpp)
target_include_directories(test_vs_editor_model PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_editor_model PRIVATE okay::engine)
target_compile_definitions(test_vs_editor_model PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_editor_model COMMAND test_vs_editor_model)
# Custom nodes (feature map 24.3): the registry, script nodes in OkayScript / Lua / C#, hot reload, placeholders, Make a custom version.
add_executable(test_vs_custom_nodes test_vs_custom_nodes.cpp)
target_include_directories(test_vs_custom_nodes PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_custom_nodes PRIVATE okay::engine)
target_compile_definitions(test_vs_custom_nodes PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_custom_nodes COMMAND test_vs_custom_nodes)

# The Visual Script editor's IDE tools (model level): pin-aware search, watches and the lit path while stepping in a
# GameFiber, collapse to function (same results before and after), layout, references across graph files, bookmarks,
# checker fixes, graph diff, and the providers for the script IDE's shared layers.
add_executable(test_vs_ide test_vs_ide.cpp)
target_include_directories(test_vs_ide PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_ide PRIVATE okay::engine)
target_compile_definitions(test_vs_ide PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_ide COMMAND test_vs_ide)

# The platform feed (shared/ImGuiPlatformFeed.hpp): key table, event translation, and a real OkayUI context fed through a fake host (no window,
# no SDL), compiled the way the editor and launcher are (okayui/probe first). The test of the Dear ImGui painter renderer
# (imgui_painter_render, shared/ImGuiPainterRenderer.hpp) was deleted with it: OkayUI's frame drawer has its own tests (okayui_soft*).
if(TARGET okay_ui)
    add_executable(test_imgui_platform_feed test_imgui_platform_feed.cpp)
    target_include_directories(test_imgui_platform_feed BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)
    target_include_directories(test_imgui_platform_feed PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_imgui_platform_feed PRIVATE okay_ui okay::engine)
    target_compile_features(test_imgui_platform_feed PRIVATE cxx_std_17)
    add_test(NAME imgui_platform_feed COMMAND test_imgui_platform_feed)
endif()

# Scripted input for headless app runs (shared/TestHooks.hpp): parser, events, runner on a real backend queue.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_test_hooks test_test_hooks.cpp)
    target_include_directories(test_test_hooks PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_test_hooks PRIVATE okay::platform)
    target_compile_features(test_test_hooks PRIVATE cxx_std_17)
    add_test(NAME test_hooks COMMAND test_test_hooks)
endif()

# Our own threads, recursive mutexes and atomics (shared/OkayThreads.hpp): the launcher's replacement for SDL's thread calls.
if(NOT EMSCRIPTEN AND NOT WIN32)   # (the test sleeps with nanosleep; the header itself is for Windows too)
    add_executable(test_okay_threads test_okay_threads.cpp)
    target_include_directories(test_okay_threads PRIVATE ${CMAKE_SOURCE_DIR}/shared)
    target_compile_features(test_okay_threads PRIVATE cxx_std_17)
    find_package(Threads)
    if(TARGET Threads::Threads)
        target_link_libraries(test_okay_threads PRIVATE Threads::Threads)
    endif()
    add_test(NAME okay_threads COMMAND test_okay_threads)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)   # every launcher thread / mutex / atomic use is a 1:1 translation of the SDL call it replaced (counts against a recorded baseline)
        add_test(NAME thread_conversion_review COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/review_thread_conversion.py)
    endif()
endif()

add_executable(test_vs_names test_vs_names.cpp)
target_include_directories(test_vs_names PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_names PRIVATE okay::engine)
add_test(NAME vs_names COMMAND test_vs_names)

add_executable(test_vs_palette_categories test_vs_palette_categories.cpp)
target_include_directories(test_vs_palette_categories PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_palette_categories PRIVATE okay::engine)
target_compile_definitions(test_vs_palette_categories PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_palette_categories COMMAND test_vs_palette_categories)

# Where every node sits in the Add Node menu: one place each, no catch-all, no oversized topic, old topic names still search.
add_executable(test_vs_categories test_vs_categories.cpp)
target_include_directories(test_vs_categories PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_categories PRIVATE okay::engine)
target_compile_definitions(test_vs_categories PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_categories COMMAND test_vs_categories)

add_executable(test_vs_palette_levels test_vs_palette_levels.cpp)
target_include_directories(test_vs_palette_levels PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_palette_levels PRIVATE okay::engine)
add_test(NAME vs_palette_levels COMMAND test_vs_palette_levels)

add_executable(test_vs_templates test_vs_templates.cpp)
target_include_directories(test_vs_templates PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_templates PRIVATE okay::engine)
target_compile_definitions(test_vs_templates PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_templates COMMAND test_vs_templates)

add_executable(test_vs_flow_behaviour test_vs_flow_behaviour.cpp)
target_include_directories(test_vs_flow_behaviour PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_flow_behaviour PRIVATE okay::engine)
target_compile_definitions(test_vs_flow_behaviour PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_flow_behaviour COMMAND test_vs_flow_behaviour)

add_executable(test_vs_node_docs test_vs_node_docs.cpp)
target_include_directories(test_vs_node_docs PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_node_docs PRIVATE okay::engine)
add_test(NAME vs_node_docs COMMAND test_vs_node_docs)

# The simple clip player is shown as "Clip Player", the state graph as "Animator" (#422 finding 8); saved scenes unchanged.
add_executable(test_anim_component_names test_anim_component_names.cpp)
target_include_directories(test_anim_component_names PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_anim_component_names PRIVATE okay::engine)
target_compile_definitions(test_anim_component_names PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME anim_component_names COMMAND test_anim_component_names)

add_executable(test_vs_guide test_vs_guide.cpp)
target_include_directories(test_vs_guide PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_guide PRIVATE okay::engine)
add_test(NAME vs_guide COMMAND test_vs_guide)

add_executable(test_vs_clarity test_vs_clarity.cpp)
target_include_directories(test_vs_clarity PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_clarity PRIVATE okay::engine)
add_test(NAME vs_clarity COMMAND test_vs_clarity)

add_executable(test_doc_recovery test_doc_recovery.cpp)
target_include_directories(test_doc_recovery PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_doc_recovery PRIVATE okay::engine)
add_test(NAME doc_recovery COMMAND test_doc_recovery)

add_executable(test_anim_clip_tools test_anim_clip_tools.cpp)
target_link_libraries(test_anim_clip_tools PRIVATE okay::engine)
add_test(NAME anim_clip_tools COMMAND test_anim_clip_tools)

add_executable(test_anim_core test_anim_core.cpp)
target_link_libraries(test_anim_core PRIVATE okay::engine)
add_test(NAME anim_core COMMAND test_anim_core)

add_executable(test_model_import_rig test_model_import_rig.cpp)
target_link_libraries(test_model_import_rig PRIVATE okay::engine)
add_test(NAME model_import_rig COMMAND test_model_import_rig)

add_executable(test_anim_sm_layers test_anim_sm_layers.cpp)
target_link_libraries(test_anim_sm_layers PRIVATE okay::engine)
add_test(NAME anim_sm_layers COMMAND test_anim_sm_layers)

# Robustness: AnimStateMachine layers survive `states` reallocating
add_executable(test_anim_sm_realloc test_anim_sm_realloc.cpp)
target_link_libraries(test_anim_sm_realloc PRIVATE okay::engine)
add_test(NAME anim_sm_realloc COMMAND test_anim_sm_realloc)

add_executable(test_clip_graph test_clip_graph.cpp)
target_link_libraries(test_clip_graph PRIVATE okay::engine)
target_compile_definitions(test_clip_graph PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME clip_graph COMMAND test_clip_graph)

add_executable(test_strafe_blend test_strafe_blend.cpp)
target_link_libraries(test_strafe_blend PRIVATE okay::engine)
target_compile_definitions(test_strafe_blend PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME strafe_blend COMMAND test_strafe_blend)

add_executable(test_foot_planting test_foot_planting.cpp)
target_link_libraries(test_foot_planting PRIVATE okay::engine)
add_test(NAME foot_planting COMMAND test_foot_planting)

add_executable(test_blend_shapes test_blend_shapes.cpp)
target_link_libraries(test_blend_shapes PRIVATE okay::engine)
add_test(NAME blend_shapes COMMAND test_blend_shapes)

add_executable(test_frustum_culling test_frustum_culling.cpp)
target_link_libraries(test_frustum_culling PRIVATE okay::engine)
add_test(NAME frustum_culling COMMAND test_frustum_culling)

add_executable(test_vs_pin_defaults test_vs_pin_defaults.cpp)
target_link_libraries(test_vs_pin_defaults PRIVATE okay::engine)
add_test(NAME vs_pin_defaults COMMAND test_vs_pin_defaults)

add_executable(test_vs_variables test_vs_variables.cpp)
target_link_libraries(test_vs_variables PRIVATE okay::engine)
target_compile_definitions(test_vs_variables PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_variables COMMAND test_vs_variables)

add_executable(test_vs_refs test_vs_refs.cpp)
target_link_libraries(test_vs_refs PRIVATE okay::engine)
add_test(NAME vs_refs COMMAND test_vs_refs)

add_executable(test_vs_choices test_vs_choices.cpp)
target_include_directories(test_vs_choices PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_choices PRIVATE okay::engine)
add_test(NAME vs_choices COMMAND test_vs_choices)

# C# / OkayScript: classes, generics, lambdas, coroutines, components.
add_executable(test_okayscript_csharp test_okayscript_csharp.cpp)
target_link_libraries(test_okayscript_csharp PRIVATE okay::engine)
add_test(NAME okayscript_csharp COMMAND test_okayscript_csharp)

# OkayScript object references carry the object's id (#888 Findings 108-111): spawned copies with one
# name, the 3D Rigidbody API, Find skipping inactive objects, other.GetComponent<T>() on the other object.
add_executable(test_okayscript_object_refs test_okayscript_object_refs.cpp)
target_link_libraries(test_okayscript_object_refs PRIVATE okay::engine)
target_compile_definitions(test_okayscript_object_refs PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okayscript_object_refs COMMAND test_okayscript_object_refs)

# Built-in animations on imported rigs: humanoid bone matching (Mixamo / UE / Rigify).
add_executable(test_humanoid_retarget test_humanoid_retarget.cpp)
target_link_libraries(test_humanoid_retarget PRIVATE okay::engine)
add_test(NAME humanoid_retarget COMMAND test_humanoid_retarget)

add_executable(test_humanoid_bones test_humanoid_bones.cpp)
target_link_libraries(test_humanoid_bones PRIVATE okay::engine)
add_test(NAME humanoid_bones COMMAND test_humanoid_bones)

add_executable(test_character_model_setup test_character_model_setup.cpp)
target_link_libraries(test_character_model_setup PRIVATE okay::engine)
add_test(NAME character_model_setup COMMAND test_character_model_setup)

# Imported (linear) clips keep their shape through Save + Reopen.
add_executable(test_modelanim_save test_modelanim_save.cpp)
target_link_libraries(test_modelanim_save PRIVATE okay::engine)
add_test(NAME modelanim_save COMMAND test_modelanim_save)

# Foot IK on a retargeted imported rig: walking doesn't sink the feet.
add_executable(test_footik_drift test_footik_drift.cpp)
target_link_libraries(test_footik_drift PRIVATE okay::engine)
target_compile_definitions(test_footik_drift PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME footik_drift COMMAND test_footik_drift)

# Imported characters: template foot IK, model swap, state crossfades, uneven frames.
add_executable(test_imported_glitches test_imported_glitches.cpp)
target_link_libraries(test_imported_glitches PRIVATE okay::engine)
target_compile_definitions(test_imported_glitches PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME imported_glitches COMMAND test_imported_glitches)

add_executable(test_make_playable test_make_playable.cpp)
target_link_libraries(test_make_playable PRIVATE okay::engine)
target_compile_definitions(test_make_playable PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME make_playable COMMAND test_make_playable)

add_executable(test_gait_continuity test_gait_continuity.cpp)
target_link_libraries(test_gait_continuity PRIVATE okay::engine)
add_test(NAME gait_continuity COMMAND test_gait_continuity)

add_executable(test_player_setup test_player_setup.cpp)
target_link_libraries(test_player_setup PRIVATE okay::engine)
target_compile_definitions(test_player_setup PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME player_setup COMMAND test_player_setup)

add_executable(test_destroy_unstarted test_destroy_unstarted.cpp)
target_link_libraries(test_destroy_unstarted PRIVATE okay::engine)
add_test(NAME destroy_unstarted COMMAND test_destroy_unstarted)

add_executable(test_head_stability test_head_stability.cpp)
target_link_libraries(test_head_stability PRIVATE okay::engine)
target_compile_definitions(test_head_stability PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME head_stability COMMAND test_head_stability)

add_executable(test_clear_spawn test_clear_spawn.cpp)
target_link_libraries(test_clear_spawn PRIVATE okay::engine)
add_test(NAME clear_spawn COMMAND test_clear_spawn)

add_executable(test_play_look test_play_look.cpp)
target_link_libraries(test_play_look PRIVATE okay::engine)
add_test(NAME play_look COMMAND test_play_look)

add_executable(test_gap_stuck test_gap_stuck.cpp)
target_link_libraries(test_gap_stuck PRIVATE okay::engine)
add_test(NAME gap_stuck COMMAND test_gap_stuck)

add_executable(test_anim_jitter test_anim_jitter.cpp)
target_link_libraries(test_anim_jitter PRIVATE okay::engine)
target_compile_definitions(test_anim_jitter PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME anim_jitter COMMAND test_anim_jitter)

add_executable(test_controller_interpolation test_controller_interpolation.cpp)
target_link_libraries(test_controller_interpolation PRIVATE okay::engine)
target_compile_definitions(test_controller_interpolation PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME controller_interpolation COMMAND test_controller_interpolation)

add_executable(test_rig_sweep test_rig_sweep.cpp)
target_link_libraries(test_rig_sweep PRIVATE okay::engine)
target_compile_definitions(test_rig_sweep PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME rig_sweep COMMAND test_rig_sweep)

# OkayScript in a running scene: the whole language changes real engine state over frames, the engine's debugger stops in it,
# hot reload keeps its state (docs/scripting/okayscript.md).
add_executable(test_okayscript_engine_lang test_okayscript_engine_lang.cpp)
target_link_libraries(test_okayscript_engine_lang PRIVATE okay::engine)
add_test(NAME okayscript_engine_lang COMMAND test_okayscript_engine_lang)

add_executable(test_starter_script test_starter_script.cpp)
target_link_libraries(test_starter_script PRIVATE okay::engine)
add_test(NAME starter_script COMMAND test_starter_script)

add_executable(test_mixamo_locomotion test_mixamo_locomotion.cpp)
target_link_libraries(test_mixamo_locomotion PRIVATE okay::engine)
target_compile_definitions(test_mixamo_locomotion PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME mixamo_locomotion COMMAND test_mixamo_locomotion)

add_executable(test_scene_defaults test_scene_defaults.cpp)
target_link_libraries(test_scene_defaults PRIVATE okay::engine)
add_test(NAME scene_defaults COMMAND test_scene_defaults)

add_executable(test_vs_wave4 test_vs_wave4.cpp)
target_link_libraries(test_vs_wave4 PRIVATE okay::engine)
add_test(NAME vs_wave4 COMMAND test_vs_wave4)

add_executable(test_vs_runtime test_vs_runtime.cpp)
target_link_libraries(test_vs_runtime PRIVATE okay::engine)
target_compile_definitions(test_vs_runtime PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_runtime COMMAND test_vs_runtime)

add_executable(test_vs_gameplay test_vs_gameplay.cpp)
target_link_libraries(test_vs_gameplay PRIVATE okay::engine)
target_compile_definitions(test_vs_gameplay PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_gameplay COMMAND test_vs_gameplay)

add_executable(test_vs_node_behavior test_vs_node_behavior.cpp)
target_link_libraries(test_vs_node_behavior PRIVATE okay::engine)
target_compile_definitions(test_vs_node_behavior PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_node_behavior COMMAND test_vs_node_behavior)

add_executable(test_vs_playground test_vs_playground.cpp)
target_link_libraries(test_vs_playground PRIVATE okay::engine)
target_compile_definitions(test_vs_playground PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

add_executable(test_vs_logic_round test_vs_logic_round.cpp)
target_link_libraries(test_vs_logic_round PRIVATE okay::engine)
add_test(NAME vs_logic_round COMMAND test_vs_logic_round)

add_executable(test_vs_smart_logic test_vs_smart_logic.cpp)
target_link_libraries(test_vs_smart_logic PRIVATE okay::engine)
add_test(NAME vs_smart_logic COMMAND test_vs_smart_logic)

add_executable(test_vs_flow_playground test_vs_flow_playground.cpp)
target_link_libraries(test_vs_flow_playground PRIVATE okay::engine)
target_compile_definitions(test_vs_flow_playground PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_flow_playground COMMAND test_vs_flow_playground)

add_executable(test_vs_registry_effect test_vs_registry_effect.cpp)
target_include_directories(test_vs_registry_effect PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_registry_effect PRIVATE okay::engine)
target_compile_definitions(test_vs_registry_effect PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_registry_effect COMMAND test_vs_registry_effect)

add_executable(test_vs_node_effect test_vs_node_effect.cpp)
target_include_directories(test_vs_node_effect PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_node_effect PRIVATE okay::engine)
add_test(NAME vs_node_effect COMMAND test_vs_node_effect)

add_executable(test_vs_gameplay_library test_vs_gameplay_library.cpp)
target_link_libraries(test_vs_gameplay_library PRIVATE okay::engine)
target_compile_definitions(test_vs_gameplay_library PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_gameplay_library COMMAND test_vs_gameplay_library)

add_executable(test_vs_logic_library test_vs_logic_library.cpp)
target_link_libraries(test_vs_logic_library PRIVATE okay::engine)
add_test(NAME vs_logic_library COMMAND test_vs_logic_library)
add_test(NAME vs_playground COMMAND test_vs_playground)

add_executable(test_vs_script_coverage test_vs_script_coverage.cpp)
target_link_libraries(test_vs_script_coverage PRIVATE okay::engine)
target_compile_definitions(test_vs_script_coverage PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_script_coverage COMMAND test_vs_script_coverage)

add_executable(test_ui_animation test_ui_animation.cpp)
target_link_libraries(test_ui_animation PRIVATE okay::engine)
add_test(NAME ui_animation COMMAND test_ui_animation)

add_executable(test_action_graph test_action_graph.cpp)
target_link_libraries(test_action_graph PRIVATE okay::engine)
add_test(NAME action_graph COMMAND test_action_graph)

add_executable(test_scene_cameras test_scene_cameras.cpp)
target_link_libraries(test_scene_cameras PRIVATE okay::engine)
add_test(NAME scene_cameras COMMAND test_scene_cameras)

add_executable(test_dedicated_server test_dedicated_server.cpp)
target_link_libraries(test_dedicated_server PRIVATE okay::engine)
add_test(NAME dedicated_server COMMAND test_dedicated_server)

add_executable(test_launcher_join test_launcher_join.cpp)
target_link_libraries(test_launcher_join PRIVATE okay::engine)
add_test(NAME launcher_join COMMAND test_launcher_join)

add_executable(test_net_authority test_net_authority.cpp)
target_link_libraries(test_net_authority PRIVATE okay::engine)
add_test(NAME net_authority COMMAND test_net_authority)

add_executable(test_net_anticheat test_net_anticheat.cpp)
target_link_libraries(test_net_anticheat PRIVATE okay::engine)
add_test(NAME net_anticheat COMMAND test_net_anticheat)

# Anti-cheat plan phase 1: always-on holes, OkayScript handlers, uninstall, RPC rate limit
# The detection engine (behavioural detectors, risk score, evidence bundle), driven with fake time
add_executable(test_cheat_detect test_cheat_detect.cpp)
target_link_libraries(test_cheat_detect PRIVATE okay::engine)
add_test(NAME cheat_detect COMMAND test_cheat_detect)

# Scripted cheating and honest players against the detection engine and a real NetworkManager server (prints detection / false-positive rates)
add_executable(test_anticheat_sim test_anticheat_sim.cpp)
target_link_libraries(test_anticheat_sim PRIVATE okay::engine)
add_test(NAME anticheat_sim COMMAND test_anticheat_sim)

# Anti-cheat hardening follow-up: ban list file, audit log, packet ceiling, input regularity, cheat simulator, hostile-field fuzz
add_executable(test_anticheat_hard test_anticheat_hard.cpp)
target_link_libraries(test_anticheat_hard PRIVATE okay::engine)
add_test(NAME anticheat_hard COMMAND test_anticheat_hard)

add_executable(test_net_anticheat_ph1 test_net_anticheat_ph1.cpp)
target_link_libraries(test_net_anticheat_ph1 PRIVATE okay::engine)
add_test(NAME net_anticheat_ph1 COMMAND test_net_anticheat_ph1)
# Anti-cheat plan phase 2: relay-hosted games get the server checks; the relay
# forwards only client<->host, keeps codes from being taken over, caps rates
add_executable(test_net_anticheat_ph2 test_net_anticheat_ph2.cpp)
target_link_libraries(test_net_anticheat_ph2 PRIVATE okay::engine)
add_test(NAME net_anticheat_ph2 COMMAND test_net_anticheat_ph2)
# Anti-cheat plan phase 3: client listens only to its server, sealed Join with a
# version, AEAD associated data, bounded reliable de-dup, pinned host keys, clock heartbeat
add_executable(test_net_anticheat_ph3 test_net_anticheat_ph3.cpp)
target_link_libraries(test_net_anticheat_ph3 PRIVATE okay::engine)
add_test(NAME net_anticheat_ph3 COMMAND test_net_anticheat_ph3)
# The account token goes only to hosts that check sign-ins
add_executable(test_net_token_policy test_net_token_policy.cpp)
target_link_libraries(test_net_token_policy PRIVATE okay::engine)
add_test(NAME net_token_policy COMMAND test_net_token_policy)
# Anti-cheat plan phase 4: server-only SyncVars, fire rate / ammo budgets,
# hit claims checked against the server's view, kicks filed for review
add_executable(test_net_anticheat_ph4 test_net_anticheat_ph4.cpp)
target_link_libraries(test_net_anticheat_ph4 PRIVATE okay::engine)
add_test(NAME net_anticheat_ph4 COMMAND test_net_anticheat_ph4)
# Anti-cheat plan 5a: the opt-in fixed network tick
add_executable(test_net_tick test_net_tick.cpp)
target_link_libraries(test_net_tick PRIVATE okay::engine)
add_test(NAME net_tick COMMAND test_net_tick)
# Net plan 5b: server-authoritative movement (inputs, not positions)
add_executable(test_net_auth_move test_net_auth_move.cpp)
target_link_libraries(test_net_auth_move PRIVATE okay::engine)
add_test(NAME net_auth_move COMMAND test_net_auth_move)

# The session cookie on plaintext sessions: forged inputs, reliable / direct messages and
# ready from a player's address are refused; the player's own and an older client's work.
add_executable(test_net_cookie_spoof test_net_cookie_spoof.cpp)
target_link_libraries(test_net_cookie_spoof PRIVATE okay::engine)
add_test(NAME net_cookie_spoof COMMAND test_net_cookie_spoof)
# Net plan 5c: client prediction and reconciliation (through a delaying proxy)
add_executable(test_net_predict test_net_predict.cpp)
target_link_libraries(test_net_predict PRIVATE okay::engine)
add_test(NAME net_predict COMMAND test_net_predict)
# Net plan 5d: the remote interpolation buffer (through a jittery proxy)
add_executable(test_net_interp test_net_interp.cpp)
target_link_libraries(test_net_interp PRIVATE okay::engine)
add_test(NAME net_interp COMMAND test_net_interp)
# Net plan 5e: lag compensation (hit claims and RewindRaycast against the pose history)
add_executable(test_net_lagcomp test_net_lagcomp.cpp)
target_link_libraries(test_net_lagcomp PRIVATE okay::engine)
add_test(NAME net_lagcomp COMMAND test_net_lagcomp)

# Anti-cheat as a game uses it: AntiCheatConfig / NetValidator components and the VS nodes
add_executable(test_net_anticheat_components test_net_anticheat_components.cpp)
target_link_libraries(test_net_anticheat_components PRIVATE okay::engine)
add_test(NAME net_anticheat_components COMMAND test_net_anticheat_components)

# Anti-cheat P2: signed session tickets, replay window, encryption required
add_executable(test_net_anticheat_p2 test_net_anticheat_p2.cpp)
target_link_libraries(test_net_anticheat_p2 PRIVATE okay::engine)
add_test(NAME net_anticheat_p2 COMMAND test_net_anticheat_p2)

add_executable(test_match_results test_match_results.cpp)
target_link_libraries(test_match_results PRIVATE okay::engine)
add_test(NAME match_results COMMAND test_match_results)

add_executable(test_matchmaker test_matchmaker.cpp)
target_link_libraries(test_matchmaker PRIVATE okay::engine)
add_test(NAME matchmaker COMMAND test_matchmaker)

add_executable(test_ui_templates test_ui_templates.cpp)
target_link_libraries(test_ui_templates PRIVATE okay::engine)
add_test(NAME ui_templates COMMAND test_ui_templates)

# Toast stack: pushing past the stack size used to spin forever (the "UI Notify" template froze the editor).
add_executable(test_ui_toast test_ui_toast.cpp)
target_link_libraries(test_ui_toast PRIVATE okay::engine)
add_test(NAME ui_toast COMMAND test_ui_toast)
set_tests_properties(ui_toast PROPERTIES TIMEOUT 60)

add_executable(test_gltf_cubicspline test_gltf_cubicspline.cpp)
target_link_libraries(test_gltf_cubicspline PRIVATE okay::engine)
add_test(NAME gltf_cubicspline COMMAND test_gltf_cubicspline)

add_executable(test_crash_reports test_crash_reports.cpp)
target_include_directories(test_crash_reports PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME crash_reports COMMAND test_crash_reports)

# Crash reports in detail (docs/online/crash_reports.md): the context the handler keeps and the text it writes, the handler itself (a child
# process really faults: POSIX only; the Windows half is compiled by the Windows build but cannot run here), and the scrubber.
add_executable(test_crash_context test_crash_context.cpp)
target_include_directories(test_crash_context PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME crash_context COMMAND test_crash_context)

add_executable(test_crash_upload test_crash_upload.cpp)
target_include_directories(test_crash_upload PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME crash_upload COMMAND test_crash_upload)

add_executable(test_crash_scrub test_crash_scrub.cpp)
target_include_directories(test_crash_scrub PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME crash_scrub COMMAND test_crash_scrub)

if(NOT WIN32 AND NOT EMSCRIPTEN AND NOT OKAY_SANITIZE)   # (a sanitizer installs its own fault handlers and reports the null write itself)
    find_package(Threads REQUIRED)
    add_executable(test_crash_handler test_crash_handler.cpp)
    target_include_directories(test_crash_handler PRIVATE ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(test_crash_handler PRIVATE Threads::Threads)   # (the test starts a second thread that faults too)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE)
        target_link_options(test_crash_handler PRIVATE -rdynamic)   # so backtrace_symbols names the faulting functions
    endif()
    add_test(NAME crash_handler COMMAND test_crash_handler)
endif()

# The launcher's "Delete project" safety checks (shared/ProjectDelete.hpp).
add_executable(test_project_delete test_project_delete.cpp)
target_compile_features(test_project_delete PRIVATE cxx_std_17)
target_include_directories(test_project_delete PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME project_delete COMMAND test_project_delete)
# The launcher's library scan (shared/LibraryScan.hpp): overlapping folders list each scene once (the Community page showed every game twice).
add_executable(test_library_scan test_library_scan.cpp)
target_compile_features(test_library_scan PRIVATE cxx_std_17)
target_include_directories(test_library_scan PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME library_scan COMMAND test_library_scan)
add_executable(test_project_list test_project_list.cpp)
target_compile_features(test_project_list PRIVATE cxx_std_17)
target_include_directories(test_project_list PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME project_list COMMAND test_project_list)

# New-project rules shared by the editor and the launcher: name, location, folder choice, skeleton, atomic writes.
add_executable(test_project_create test_project_create.cpp)
target_link_libraries(test_project_create PRIVATE okay::engine)
add_test(NAME project_create COMMAND test_project_create)

# okay::CopyFileOver (engine/include/okay/Core/FileCopy.hpp): copy over an existing file, onto a new one, from a missing source, onto a folder
# (the fallback cleans up and leaves the target as it was), and the throwing form. Header-only: no engine link.
add_executable(test_file_copy test_file_copy.cpp)
target_compile_features(test_file_copy PRIVATE cxx_std_17)
target_include_directories(test_file_copy PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME file_copy COMMAND test_file_copy)

# The project's engine version (shared/ProjectVersion.hpp): parse / compare / Decide, the engine_version line in project.okayproj, the launcher's Versions layout. Header-only: no engine link.
add_executable(test_project_version test_project_version.cpp)
target_compile_features(test_project_version PRIVATE cxx_std_17)
target_include_directories(test_project_version PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME project_version COMMAND test_project_version)

# The launcher's Versions page logic (launcher/VersionsManager.cpp, VersionsNet.cpp): versions.json, install / remove / prune on a temp folder with an injected downloader,
# keeping the current editor on update, the Latest / LTS channel, project badges and "Open with" command lines, the `--versions` hand-off. No SDL, ImGui, engine link or network.
find_package(Threads REQUIRED)
add_executable(test_launcher_versions test_launcher_versions.cpp
    ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsInstall.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsNet.cpp)
target_compile_features(test_launcher_versions PRIVATE cxx_std_17)
target_include_directories(test_launcher_versions PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(test_launcher_versions PRIVATE Threads::Threads okay::crypto)   # okay::crypto: okay/AntiCheat/AntiCheatCrypto.hpp (signed versions.json)
target_link_libraries(test_launcher_versions PRIVATE okayinstall_core)   # installing goes through OkayInstaller's core (VersionsInstall.cpp)
if(WIN32)
    target_link_libraries(test_launcher_versions PRIVATE winhttp)   # VersionsNet.cpp downloads through the HTTP seam (WinHTTP)
endif()
add_test(NAME launcher_versions COMMAND test_launcher_versions)

# "Verify files" (launcher/InstallVerify.cpp): the per-file list, scanning a fake install (missing, changed, extra, read-only, unreadable,
# cancel), repairing from a fake server (a bad download refused, temp name then rename, a file in use, cancel), the release zip, user data.
add_executable(test_install_verify test_install_verify.cpp
    ${PROJECT_SOURCE_DIR}/launcher/InstallVerify.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)   # (okay::Inflate for the zip)
target_compile_features(test_install_verify PRIVATE cxx_std_17)
target_include_directories(test_install_verify PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include
                           ${PROJECT_SOURCE_DIR}/engine/src/Render)
target_link_libraries(test_install_verify PRIVATE Threads::Threads okay::crypto okayinstall_core)   # the check and the repair are the core's
add_test(NAME install_verify COMMAND test_install_verify)

# The HTTP seam (NativeFetch.hpp) on WinHTTP against a loopback server, with the curl fallback off: downloads, retries, a size
# cap, cancel, resume with Range, HEAD, a prefix fetch, a POST. Windows only (the Windows test job runs it).
if(WIN32)
    add_executable(test_winhttp_loopback test_winhttp_loopback.cpp)
    target_compile_features(test_winhttp_loopback PRIVATE cxx_std_17)
    target_include_directories(test_winhttp_loopback PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
    target_link_libraries(test_winhttp_loopback PRIVATE winhttp ws2_32)
    add_test(NAME winhttp_loopback COMMAND test_winhttp_loopback)
    set_tests_properties(winhttp_loopback PROPERTIES TIMEOUT 120)
endif()

# The same download through our own HTTP client (docs/platform/own_http.md): only with -DOKAY_OWN_HTTP=ON, loopback server, no network.
if(OKAY_OWN_HTTP AND UNIX AND NOT APPLE)
    add_executable(test_launcher_download_own test_launcher_download_own.cpp
        ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsNet.cpp)
    target_compile_features(test_launcher_download_own PRIVATE cxx_std_17)
    target_compile_definitions(test_launcher_download_own PRIVATE OKAY_OWN_HTTP=1)
    target_include_directories(test_launcher_download_own PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
    target_link_libraries(test_launcher_download_own PRIVATE Threads::Threads ${CMAKE_DL_LIBS} okay::crypto)   # okay::crypto: okay/AntiCheat/AntiCheatCrypto.hpp (VersionsManager.cpp verifies signed versions.json)
    add_test(NAME launcher_download_own COMMAND test_launcher_download_own)
    set_tests_properties(launcher_download_own PROPERTIES TIMEOUT 60)
    # The call-site helpers (downloads, HEAD probes, link-preview prefix, retries) through our own client, loopback servers only.
    add_executable(test_native_fetch test_native_fetch.cpp)
    target_compile_features(test_native_fetch PRIVATE cxx_std_17)
    target_compile_definitions(test_native_fetch PRIVATE OKAY_OWN_HTTP=1)
    target_include_directories(test_native_fetch PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/engine/include)
    target_link_libraries(test_native_fetch PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME native_fetch COMMAND test_native_fetch)
    set_tests_properties(native_fetch PROPERTIES TIMEOUT 120)
    # The GET answer cache (okay/Platform/HttpCache.hpp: fresh hits, ETag / Last-Modified revalidation, 304, Cache-Control,
    # offline copies, the least-recently-used size cap) over a fake network and a fake clock.
    add_executable(test_http_cache test_http_cache.cpp)
    target_compile_features(test_http_cache PRIVATE cxx_std_17)
    target_compile_definitions(test_http_cache PRIVATE OKAY_OWN_HTTP=1)
    target_include_directories(test_http_cache PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
    target_link_libraries(test_http_cache PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME http_cache COMMAND test_http_cache)
    # PlayFab's HTTP helper through our own client against a loopback server (only a fake curl that counts its runs is on PATH there: a POST must never be re-sent).
    add_executable(test_playfab_own test_playfab_own.cpp)
    target_compile_features(test_playfab_own PRIVATE cxx_std_17)
    target_compile_definitions(test_playfab_own PRIVATE OKAY_OWN_HTTP=1)
    target_include_directories(test_playfab_own PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
    target_link_libraries(test_playfab_own PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME playfab_own COMMAND test_playfab_own)
    set_tests_properties(playfab_own PROPERTIES TIMEOUT 120)
endif()

# The self-update decisions (shared/SelfUpdate.hpp, launcher/UpdaterCore.hpp): state file, start-up verdict, retry rule, self-check, rollback,
# all-or-nothing swap, hostile versions.json. Temp folders only; no window, no network.
add_executable(test_self_update test_self_update.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp)
target_compile_features(test_self_update PRIVATE cxx_std_17)
target_include_directories(test_self_update PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(test_self_update PRIVATE Threads::Threads okay::crypto)
if(WIN32)
    target_link_libraries(test_self_update PRIVATE shell32)
endif()
add_test(NAME self_update COMMAND test_self_update)

# Signed releases: versions.json must verify under a trusted ed25519 key (shared/UpdateSignature.hpp, LoadIndex), key rotation, refusal wording,
# the transition without a key, and the publish tool scripts/sign_index.py against the C++ verifier. Throwaway keys, fake server, no network.
add_executable(test_update_signature test_update_signature.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp)
target_compile_features(test_update_signature PRIVATE cxx_std_17)
target_link_libraries(test_update_signature PRIVATE okay::crypto)   # okay/AntiCheat/AntiCheatCrypto.hpp is a thin wrapper over okay::crypto
target_include_directories(test_update_signature PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_update_signature PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME update_signature COMMAND test_update_signature)

# Content delivery (docs/release/content_delivery.md): manifest format and limits, signature, the download state machine (resume, retry, corrupt files,
# budget, replay floor, rollback), the overlay lookup and the start-up wiring. A fake server behind the Transport interface; throwaway keys; no network.
add_executable(test_content_delivery test_content_delivery.cpp)
target_compile_features(test_content_delivery PRIVATE cxx_std_17)
target_link_libraries(test_content_delivery PRIVATE okay::crypto)
target_include_directories(test_content_delivery PRIVATE ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
add_test(NAME content_delivery COMMAND test_content_delivery)

# Live Updates where the engine meets it: the LiveUpdate.* script entries, the scene-load hook, and multiplayer joins refusing
# incompatible game / content versions on loopback sockets (the download and apply logic is in content_delivery).
add_executable(test_live_updates_game test_live_updates_game.cpp)
target_link_libraries(test_live_updates_game PRIVATE okay::engine)
target_include_directories(test_live_updates_game PRIVATE ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME live_updates_game COMMAND test_live_updates_game)

# The script / graph checks that downloaded content passes before it is visible (shared/GameContentValidators.hpp), with the real engine parsers.
add_executable(test_content_validators test_content_validators.cpp)
target_compile_features(test_content_validators PRIVATE cxx_std_17)
target_link_libraries(test_content_validators PRIVATE okay::engine)
target_include_directories(test_content_validators PRIVATE ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME content_validators COMMAND test_content_validators)

# SEC1 item 3: the update path against a hostile release server (tampered / truncated / mixed-up files, damaged and replayed signed lists, the
# signature ON/OFF status line). A map of address -> bytes plays the server; throwaway keys; no network.
add_executable(test_update_security test_update_security.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsInstall.cpp)
target_link_libraries(test_update_security PRIVATE okayinstall_core)   # (VersionsInstall.cpp installs through OkayInstaller's core)
target_compile_features(test_update_security PRIVATE cxx_std_17)
target_link_libraries(test_update_security PRIVATE okay::crypto)
target_include_directories(test_update_security PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
add_test(NAME update_security COMMAND test_update_security)

# Test builds (the dev channel; shared/TestBuild.hpp, LoadDevIndex in launcher/VersionsManager.cpp, scripts/dev_index.py): the order of a four-number version, the
# real list and VERSION.txt ignoring such versions, the dev list read from dev/ only and signed like the real one, ChooseTarget (what the update check installs),
# the "Get test builds" setting (off by default, nothing written when off) and the same install rules. No window, no network; python3 is run when it is there.
add_executable(test_dev_channel test_dev_channel.cpp ${PROJECT_SOURCE_DIR}/launcher/VersionsManager.cpp ${PROJECT_SOURCE_DIR}/shared/ProgramLink.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp)
target_compile_features(test_dev_channel PRIVATE cxx_std_17)
target_include_directories(test_dev_channel PRIVATE ${PROJECT_SOURCE_DIR}/launcher ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(test_dev_channel PRIVATE okay::crypto)   # okay::crypto: okay/AntiCheat/AntiCheatCrypto.hpp (signed lists)
target_compile_definitions(test_dev_channel PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME dev_channel COMMAND test_dev_channel)
find_program(OKAY_BASH bash)
find_program(OKAY_PYTHON3 python3)
if(OKAY_PYTHON3 AND NOT WIN32)
    # The reference account server (examples/account-server/server.py): body cap, rate limits, lock-out, token expiry / persistence, password rounds.
    add_test(NAME account_server_hardening COMMAND ${OKAY_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_account_server.py)
endif()
if(OKAY_BASH AND OKAY_PYTHON3 AND NOT WIN32)
    add_test(NAME sign_index_script COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_sign_index.sh)
    if(TARGET okay-content)
        # okay-content end to end: signed manifest, refusals, file:// sync, and (when built with the own HTTP client) a resumed HTTP download from a loopback server.
        add_test(NAME content_cli COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_content_cli.sh $<TARGET_FILE:okay-content>)
        set_tests_properties(content_cli PROPERTIES TIMEOUT 120)
        # scripts/publish-content.sh against the fake storage server: upload order (manifest last), no secret printed, refusals upload nothing.
        add_test(NAME publish_content_script COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_publish_content.sh $<TARGET_FILE:okay-content>)
        set_tests_properties(publish_content_script PROPERTIES TIMEOUT 120)
    endif()
    add_test(NAME sign_release_script COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_sign_release.sh)
    # The test builds' publisher (scripts/publish-supabase-dev.sh) against a fake storage server on loopback, and the real publisher's refusals.
    add_test(NAME dev_publish_script COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_dev_publish.sh)
    # The OkaySpace app's build publisher (scripts/publish-app-build.sh) against the same fake: file first, list last, never a replaced build.
    add_test(NAME app_publish_script COMMAND ${OKAY_BASH} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_app_publish.sh)
    # scripts/s3_storage.py (the publishers' copy to S3 during the move to AWS) against AWS's published SigV4 examples; no network.
    add_test(NAME s3_storage_script COMMAND ${OKAY_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_s3_storage.py)
    # .github/workflows/dev-build.yml read and its shell steps run offline (exit 77 = PyYAML missing: shown as skipped, never as passed).
    add_test(NAME dev_workflow_lint COMMAND ${OKAY_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_dev_workflow.py)
    set_tests_properties(dev_workflow_lint PROPERTIES SKIP_RETURN_CODE 77)
    # The one-dispatch fast release (scripts/fast_release.py, .github/workflows/fast-release.yml): version, CI gate, changelog entries, stamp,
    # after-check with fake data, the workflows read as YAML, and every real entry in dist/changelog.d checked.
    add_test(NAME fast_release_lint COMMAND ${OKAY_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_fast_release.py)
    set_tests_properties(fast_release_lint PROPERTIES SKIP_RETURN_CODE 77)
endif()
add_test(NAME update_keys_ok COMMAND ${CMAKE_COMMAND} "-DKEYS=d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a" -P ${CMAKE_CURRENT_SOURCE_DIR}/anticheat_keys_check.cmake)

# The launcher / game side of the session-ticket flow: retries, 401, banned, clock skew, expiry, "no ticket, no join", and the whole chain through a real
# local HTTP server standing in for the ticket service, a real ticket-requiring server NetworkManager and the client join gate. Loopback only.
add_executable(test_ticket_client test_ticket_client.cpp)
target_link_libraries(test_ticket_client PRIVATE okay::engine)
target_include_directories(test_ticket_client PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME ticket_client COMMAND test_ticket_client)

# Editor/launcher self-update: wait for the old process, swap, relaunch once.
add_executable(test_app_restart test_app_restart.cpp)
target_compile_features(test_app_restart PRIVATE cxx_std_17)
target_include_directories(test_app_restart PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(test_app_restart PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(test_app_restart PRIVATE shell32)
endif()
add_test(NAME app_restart COMMAND test_app_restart)

# The launcher's official game (shared/OfficialGame.hpp): header-only, so no engine link.
add_executable(test_official_game test_official_game.cpp)
target_include_directories(test_official_game PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME official_game COMMAND test_official_game)
# Publishing it from the launcher's Admin page (same header).
add_executable(test_official_publish test_official_publish.cpp)
target_include_directories(test_official_publish PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME official_publish COMMAND test_official_publish)

# The launcher's Publishing Manager core (launcher/Publishing/): the product model, storefront adapters, SteamPipe scripts,
# steamcmd runs through a fake steamcmd (tests/fake_steamcmd.cpp, test only), the Steamworks Web API client against a recording
# transport, confirmations, store page checks, the wizard, credentials and the audit sinks. Threads in the test: not for Windows.
if(NOT WIN32)
    add_executable(fake_steamcmd fake_steamcmd.cpp)
    target_compile_features(fake_steamcmd PRIVATE cxx_std_17)
    set(OKAY_PUBLISHING_SOURCES
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/PublishingModel.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/Storefronts.cpp
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/SteamPipe.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/SteamCmd.cpp
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/SteamCmdDownload.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/SteamWebApi.cpp
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/StorePage.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/PublishingWizard.cpp
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/SteamFeatures.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/PublishingAudit.cpp
        ${PROJECT_SOURCE_DIR}/launcher/Publishing/PublishingExport.cpp ${PROJECT_SOURCE_DIR}/launcher/Publishing/Publishing.cpp
        ${PROJECT_SOURCE_DIR}/shared/DownloadQueue.cpp ${PROJECT_SOURCE_DIR}/shared/FileLock.cpp ${PROJECT_SOURCE_DIR}/shared/FileDialog.cpp
        ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp
        ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
    add_executable(test_publishing test_publishing.cpp test_publishing_web.cpp test_publishing_flow.cpp ${OKAY_PUBLISHING_SOURCES}
        ${PROJECT_SOURCE_DIR}/tools/okay-cli/Process.cpp)
    target_include_directories(test_publishing PRIVATE ${PROJECT_SOURCE_DIR}/launcher/Publishing ${PROJECT_SOURCE_DIR}/launcher
        ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/tools/okay-cli ${PROJECT_SOURCE_DIR}/engine/include)
    target_compile_definitions(test_publishing PRIVATE FAKE_STEAMCMD="$<TARGET_FILE:fake_steamcmd>")
    target_compile_features(test_publishing PRIVATE cxx_std_17)
    add_dependencies(test_publishing fake_steamcmd)
    add_test(NAME publishing COMMAND test_publishing)
    set_tests_properties(publishing PROPERTIES TIMEOUT 120)
endif()
# ...and scripts/publish-official-game.sh, against a stub curl (no network).
if(UNIX)
    add_test(NAME publish_official_cleanup COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_publish_official_cleanup.sh)
    add_test(NAME publish_supabase_checks COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_publish_supabase_checks.sh)
endif()

# The hosted password-reset page (supabase/auth-pages/reset-password): its pure logic, under node (skipped when node is absent).
find_program(OKAY_NODE node)
if(OKAY_NODE)
    add_test(NAME password_reset_page COMMAND ${OKAY_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_password_reset_page.js)
    # okay.js (web/okayjs/, docs/scripting/okayjs.md): maths, meshes, scene graph, input, game loop and the engine's game
    # scripts in plain node; then the examples in headless Chromium (skipped, 77, when playwright cannot be loaded).
    add_test(NAME okayjs_unit COMMAND ${OKAY_NODE} --test ${CMAKE_CURRENT_SOURCE_DIR}/okayjs/test_okayjs_math.mjs
             ${CMAKE_CURRENT_SOURCE_DIR}/okayjs/test_okayjs_script.mjs ${CMAKE_CURRENT_SOURCE_DIR}/okayjs/test_okayjs_renderer.mjs)
    add_test(NAME okayjs_browser COMMAND ${OKAY_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/okayjs/test_okayjs_browser.js)
    set_tests_properties(okayjs_browser PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()

# The launcher's chat JSON (Messages / Servers): header-only, no engine link.
add_executable(test_chat_json test_chat_json.cpp)
target_compile_features(test_chat_json PRIVATE cxx_std_17)
target_include_directories(test_chat_json PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME chat_json COMMAND test_chat_json)
# Server-side blocks + privacy: rule parsing, missing-table detection, settings, pending changes.
add_executable(test_blocks_privacy test_blocks_privacy.cpp)
target_compile_features(test_blocks_privacy PRIVATE cxx_std_17)
target_include_directories(test_blocks_privacy PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME blocks_privacy COMMAND test_blocks_privacy)
# Kick / ban / unban / promote logic for servers and group chats (shared/MemberModeration.hpp): permissions, requests, error mapping.
add_executable(test_member_moderation test_member_moderation.cpp)
target_compile_features(test_member_moderation PRIVATE cxx_std_17)
target_include_directories(test_member_moderation PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME member_moderation COMMAND test_member_moderation)
# Typing indicator / read receipts: missing-table detection (docs/sql/chat_receipts.sql).
add_executable(test_chat_receipts test_chat_receipts.cpp)
target_compile_features(test_chat_receipts PRIVATE cxx_std_17)
target_include_directories(test_chat_receipts PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME chat_receipts COMMAND test_chat_receipts)
# ...and the friends / profile JSON (Friends.hpp).
add_executable(test_friends_json test_friends_json.cpp)
target_compile_features(test_friends_json PRIVATE cxx_std_17)
target_include_directories(test_friends_json PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME friends_json COMMAND test_friends_json)
# ...chat delivery, limits, safe links, game invites and which program a join starts (ChatDelivery.hpp, Invites.hpp, JoinPlan.hpp).
add_executable(test_chat_invites test_chat_invites.cpp)
target_compile_features(test_chat_invites PRIVATE cxx_std_17)
target_include_directories(test_chat_invites PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME chat_invites COMMAND test_chat_invites)

# Anti-cheat (opt-in): the build's integrity manifest + ed25519, and the runtime
# checks' logic. Linked to the engine so a libsodium build tests that backend too.
add_executable(test_anticheat_integrity test_anticheat_integrity.cpp)
target_link_libraries(test_anticheat_integrity PRIVATE okay::engine)
target_include_directories(test_anticheat_integrity PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_integrity COMMAND test_anticheat_integrity)
# The same test compiled two more ways WITHOUT the engine, so okay/AntiCheat/AntiCheatCrypto.hpp is proven to work where the
# engine is not linked: (a) with -DOKAY_OWN_CRYPTO against okay::crypto alone, (b) with neither the define nor libsodium
# (the fallback a no-libsodium launcher or player build uses: also okay::crypto, which is now the only non-libsodium path;
# the TweetNaCl-derived port that used to be here is deleted).
add_executable(test_anticheat_integrity_ownlib test_anticheat_integrity.cpp)
target_link_libraries(test_anticheat_integrity_ownlib PRIVATE okay::crypto)
target_include_directories(test_anticheat_integrity_ownlib PRIVATE ${CMAKE_SOURCE_DIR}/shared)
target_compile_definitions(test_anticheat_integrity_ownlib PRIVATE OKAY_OWN_CRYPTO)
add_test(NAME anticheat_integrity_ownlib COMMAND test_anticheat_integrity_ownlib)
add_executable(test_anticheat_integrity_fallback test_anticheat_integrity.cpp)
target_link_libraries(test_anticheat_integrity_fallback PRIVATE okay::crypto)
target_include_directories(test_anticheat_integrity_fallback PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_integrity_fallback COMMAND test_anticheat_integrity_fallback)
# What the old TweetNaCl-derived Ed25519 and SHA-512 answered on a fixed set of inputs (recorded before it was deleted),
# checked against whatever backend this build uses; and again against okay::crypto alone, and with OKAY_OWN_CRYPTO.
add_executable(test_anticheat_golden test_anticheat_golden.cpp)
target_link_libraries(test_anticheat_golden PRIVATE okay::crypto)
target_include_directories(test_anticheat_golden PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_golden COMMAND test_anticheat_golden)
add_executable(test_anticheat_golden_engine test_anticheat_golden.cpp)
target_link_libraries(test_anticheat_golden_engine PRIVATE okay::engine)   # libsodium when the build has it
target_include_directories(test_anticheat_golden_engine PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_golden_engine COMMAND test_anticheat_golden_engine)
# OkayAntiCheat anti-bot (docs/status/anti_bot.md): the server-side core, signals, risk ladder, reviews, the JSON contract
# and the bot simulator's confusion table (no legitimate account warned). Engine-independent: okay::crypto only.
add_executable(test_anticheat_bots test_anticheat_bots.cpp ${CMAKE_SOURCE_DIR}/engine/src/AntiCheat/BotSim.cpp)
target_link_libraries(test_anticheat_bots PRIVATE okay::crypto)
target_include_directories(test_anticheat_bots PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME anticheat_bots COMMAND test_anticheat_bots)
set_tests_properties(anticheat_bots PROPERTIES TIMEOUT 900)
# The C interface, compiled as C and linked against okay_anticheat_sdk alone (a game server outside OkayEngine).
add_executable(test_anticheat_sdk test_anticheat_sdk.c)
set_source_files_properties(test_anticheat_sdk.c PROPERTIES LANGUAGE C)
target_link_libraries(test_anticheat_sdk PRIVATE okay_anticheat_sdk)
set_target_properties(test_anticheat_sdk PROPERTIES LINKER_LANGUAGE CXX)
add_test(NAME anticheat_sdk COMMAND test_anticheat_sdk)
# The SDK's HMAC goes through the anti-cheat crypto wrapper (libsodium in release builds): same answer, RFC 4231, end to end.
add_executable(test_anticheat_sdk_mac test_anticheat_sdk_mac.cpp)
target_link_libraries(test_anticheat_sdk_mac PRIVATE okay_anticheat_sdk)
target_include_directories(test_anticheat_sdk_mac PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_sdk_mac COMMAND test_anticheat_sdk_mac)
# OkayAntiCheat rules database, enforcement levels, evidence log and server validation (docs/online/okay_anticheat.md 12).
add_executable(test_anticheat_rules test_anticheat_rules.cpp)
target_link_libraries(test_anticheat_rules PRIVATE okay::engine)
target_include_directories(test_anticheat_rules PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_rules COMMAND test_anticheat_rules)
# OkayAntiCheat client detectors: made-up probe answers everywhere, the real probes against the test process on Linux.
add_executable(test_anticheat_detectors test_anticheat_detectors.cpp)
target_link_libraries(test_anticheat_detectors PRIVATE okay::engine)
target_include_directories(test_anticheat_detectors PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_detectors COMMAND test_anticheat_detectors)
# The rule-pack tool end to end with a throwaway test key (never a real one): build + sign, verify, refuse a changed pack.
if(TARGET okayac-rules)
    add_test(NAME anticheat_rules_tool COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:okayac-rules>
             -DSRC=${CMAKE_SOURCE_DIR}/docs/online/anticheat_rules_example.txt -DWORK=${CMAKE_CURRENT_BINARY_DIR}/acrules_tool
             -P ${CMAKE_CURRENT_SOURCE_DIR}/anticheat_rules_tool.cmake)
endif()
add_executable(test_anticheat_checks test_anticheat_checks.cpp)
target_link_libraries(test_anticheat_checks PRIVATE okay::engine)
target_include_directories(test_anticheat_checks PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_checks COMMAND test_anticheat_checks)
# -DOKAY_AC_TRUSTED_KEYS validation (cmake/OkayAntiCheatKeys.cmake): good lists pass,
# anything but exactly 64 hex digits per key fails the configure.
set(_okay_ac_k64 "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
add_test(NAME anticheat_keys_ok COMMAND ${CMAKE_COMMAND} "-DKEYS=${_okay_ac_k64}" -P ${CMAKE_CURRENT_SOURCE_DIR}/anticheat_keys_check.cmake)
add_test(NAME anticheat_keys_two_ok COMMAND ${CMAKE_COMMAND} "-DKEYS=${_okay_ac_k64},${_okay_ac_k64}" -P ${CMAKE_CURRENT_SOURCE_DIR}/anticheat_keys_check.cmake)
string(SUBSTRING "${_okay_ac_k64}" 0 63 _okay_ac_k63)
string(SUBSTRING "${_okay_ac_k64}" 0 62 _okay_ac_k62)
foreach(_bad "${_okay_ac_k63}" "${_okay_ac_k64}0" "${_okay_ac_k64},${_okay_ac_k63}" "${_okay_ac_k64}," "zz${_okay_ac_k62}")
    string(MD5 _id "${_bad}")
    add_test(NAME anticheat_keys_bad_${_id} COMMAND ${CMAKE_COMMAND} "-DKEYS=${_bad}" -P ${CMAKE_CURRENT_SOURCE_DIR}/anticheat_keys_check.cmake)
    set_tests_properties(anticheat_keys_bad_${_id} PROPERTIES WILL_FAIL TRUE)
endforeach()
# Anti-cheat P4: the salted hardware hash + the backend's request building / parsing.
add_executable(test_anticheat_backend test_anticheat_backend.cpp)
target_link_libraries(test_anticheat_backend PRIVATE okay::engine)
target_include_directories(test_anticheat_backend PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_backend COMMAND test_anticheat_backend)
add_executable(test_anticheat_wiring test_anticheat_wiring.cpp)
target_link_libraries(test_anticheat_wiring PRIVATE okay::engine)
target_include_directories(test_anticheat_wiring PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME anticheat_wiring COMMAND test_anticheat_wiring)
# Easy anti-cheat setup (editor/AntiCheatSetup.hpp): presets, Add Anti-Cheat, the checklist, and the round trip to the build.
add_executable(test_anticheat_setup test_anticheat_setup.cpp)
target_link_libraries(test_anticheat_setup PRIVATE okay::engine)
add_test(NAME anticheat_setup COMMAND test_anticheat_setup)
# OkayAntiCheat has no launcher or editor code in it (docs/online/okay_anticheat.md, round 2): nothing in its home
# (engine/include/okay/AntiCheat, engine/src/AntiCheat) includes a launcher/ or editor/ header, and okay_anticheat is not
# compiled with a launcher/ or editor/ include folder. The selftest shows the check refuses such an include.
add_test(NAME anticheat_deps COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR}
         -DINCLUDES=${CMAKE_BINARY_DIR}/okay_anticheat_includes.txt -P ${CMAKE_CURRENT_SOURCE_DIR}/check_anticheat_deps.cmake)
add_test(NAME anticheat_deps_selftest COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR}
         -DSELFTEST=${CMAKE_CURRENT_BINARY_DIR}/anticheat_deps_selftest -P ${CMAKE_CURRENT_SOURCE_DIR}/check_anticheat_deps.cmake)
# User reports (docs/sql/reports.sql): requests, honest outcomes, the moderator list...
add_executable(test_user_reports test_user_reports.cpp)
target_link_libraries(test_user_reports PRIVATE okay::engine)
target_include_directories(test_user_reports PRIVATE ${CMAKE_SOURCE_DIR}/shared)
add_test(NAME user_reports COMMAND test_user_reports)
# ...and docs/sql/anticheat.sql on a LOCAL Postgres (skipped unless
# OKAY_SQL_TEST_PGHOST names one; see the script).
if(UNIX)
    add_test(NAME anticheat_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_anticheat_sql.sh)
    set_tests_properties(anticheat_sql PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME reports_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_reports_sql.sh)
    set_tests_properties(reports_sql PROPERTIES SKIP_RETURN_CODE 77)

    add_test(NAME blocks_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_blocks_sql.sh)
    set_tests_properties(blocks_sql PROPERTIES SKIP_RETURN_CODE 77)
    # docs/sql/public_names.sql (server-filled public names, never an email) on a LOCAL Postgres, same opt-in as above.
    add_test(NAME public_names_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_public_names_sql.sh)
    set_tests_properties(public_names_sql PROPERTIES SKIP_RETURN_CODE 77)
    # docs/sql/forum_edits.sql (authors edit their own forum posts and replies) on a LOCAL Postgres, same opt-in as above.
    add_test(NAME forum_edits_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_forum_edits_sql.sh)
    set_tests_properties(forum_edits_sql PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME reactions_sql_static COMMAND ${OKAY_PYTHON} -I ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_reactions_sql_static.py)
    # docs/sql/reactions_privacy.sql (SEC1 item 4) on a LOCAL Postgres, same opt-in as above.
    add_test(NAME reactions_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_reactions_sql.sh)
    set_tests_properties(reactions_sql PROPERTIES SKIP_RETURN_CODE 77)
    # scripts/sign-windows.sh (Authenticode signing of the Windows programs) with a throwaway certificate; needs osslsigncode, openssl and MinGW.
    add_test(NAME sign_windows COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_sign_windows.sh)
    set_tests_properties(sign_windows PROPERTIES SKIP_RETURN_CODE 77)
    # docs/sql/member_moderation.sql (kick / ban / roles) on a LOCAL Postgres, same opt-in as above.
    add_test(NAME member_moderation_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_member_moderation_sql.sh)
    set_tests_properties(member_moderation_sql PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME chat_receipts_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_chat_receipts_sql.sh)
    set_tests_properties(chat_receipts_sql PROPERTIES SKIP_RETURN_CODE 77)
    # docs/sql/chat_invites.sql (client ids, chat limits, friends-only invites, game_invites) on a LOCAL Postgres, same opt-in.
    add_test(NAME chat_invites_sql COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_chat_invites_sql.sh)
    set_tests_properties(chat_invites_sql PROPERTIES SKIP_RETURN_CODE 77)
endif()

add_executable(test_tween test_tween.cpp)
target_link_libraries(test_tween PRIVATE okay::engine)
add_test(NAME tween COMMAND test_tween)
add_executable(test_tween_edges test_tween_edges.cpp)
target_link_libraries(test_tween_edges PRIVATE okay::engine)
add_test(NAME tween_edges COMMAND test_tween_edges)
add_executable(test_tween_features test_tween_features.cpp)
target_link_libraries(test_tween_features PRIVATE okay::engine)
add_test(NAME tween_features COMMAND test_tween_features)
add_executable(test_tween_long_run test_tween_long_run.cpp)
target_link_libraries(test_tween_long_run PRIVATE okay::engine)
add_test(NAME tween_long_run COMMAND test_tween_long_run)
add_executable(test_tween_sequencing test_tween_sequencing.cpp)
target_link_libraries(test_tween_sequencing PRIVATE okay::engine)
add_test(NAME tween_sequencing COMMAND test_tween_sequencing)
add_executable(test_timer_debug test_timer_debug.cpp)
target_link_libraries(test_timer_debug PRIVATE okay::engine)
add_test(NAME timer_debug COMMAND test_timer_debug)
add_executable(test_timers_audit test_timers_audit.cpp)
target_link_libraries(test_timers_audit PRIVATE okay::engine)
add_test(NAME timers_audit COMMAND test_timers_audit)
add_executable(test_timers_fifth test_timers_fifth.cpp)
target_link_libraries(test_timers_fifth PRIVATE okay::engine)
add_test(NAME timers_fifth COMMAND test_timers_fifth)

add_executable(test_editor_tabs test_editor_tabs.cpp ${CMAKE_SOURCE_DIR}/engine/src/Core/Paths.cpp)   # Paths: where the editor keeps its files
target_include_directories(test_editor_tabs PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME editor_tabs COMMAND test_editor_tabs)

add_executable(test_ui_tabs test_ui_tabs.cpp)
target_link_libraries(test_ui_tabs PRIVATE okay::engine)
add_test(NAME ui_tabs COMMAND test_ui_tabs)

add_executable(test_shooter25d test_shooter25d.cpp)
target_link_libraries(test_shooter25d PRIVATE okay::engine)
add_test(NAME shooter25d COMMAND test_shooter25d)

add_executable(test_script_semantics test_script_semantics.cpp)
target_link_libraries(test_script_semantics PRIVATE okay::engine)
add_test(NAME script_semantics COMMAND test_script_semantics)

add_executable(test_okayscript_next test_okayscript_next.cpp)
target_link_libraries(test_okayscript_next PRIVATE okay::engine)
add_test(NAME okayscript_next COMMAND test_okayscript_next)

add_executable(test_anim_script_control test_anim_script_control.cpp)
target_link_libraries(test_anim_script_control PRIVATE okay::engine)
add_test(NAME anim_script_control COMMAND test_anim_script_control)

add_executable(test_okayscript_next_csharp test_okayscript_next_csharp.cpp)
target_link_libraries(test_okayscript_next_csharp PRIVATE okay::engine)
add_test(NAME okayscript_next_csharp COMMAND test_okayscript_next_csharp)

add_executable(test_vs_acceptance test_vs_acceptance.cpp)
target_link_libraries(test_vs_acceptance PRIVATE okay::engine)
add_test(NAME vs_acceptance COMMAND test_vs_acceptance)

add_executable(test_vs_types test_vs_types.cpp)
target_link_libraries(test_vs_types PRIVATE okay::engine)
target_compile_definitions(test_vs_types PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_types COMMAND test_vs_types)

add_executable(test_vs_debug test_vs_debug.cpp)
target_link_libraries(test_vs_debug PRIVATE okay::engine)
add_test(NAME vs_debug COMMAND test_vs_debug)

add_executable(test_game_fiber test_game_fiber.cpp)
target_include_directories(test_game_fiber PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME game_fiber COMMAND test_game_fiber)

add_executable(test_edit_transform test_edit_transform.cpp)
target_link_libraries(test_edit_transform PRIVATE okay::engine)
add_test(NAME edit_transform COMMAND test_edit_transform)

add_executable(test_polymesh test_polymesh.cpp)
target_link_libraries(test_polymesh PRIVATE okay::engine)
add_test(NAME polymesh COMMAND test_polymesh)
add_executable(test_guided test_guided.cpp)
target_link_libraries(test_guided PRIVATE okay::engine)
add_test(NAME guided_modeling COMMAND test_guided)
add_executable(test_guided_architecture test_guided_architecture.cpp)
target_link_libraries(test_guided_architecture PRIVATE okay::engine)
add_test(NAME guided_architecture COMMAND test_guided_architecture)
add_executable(test_guided_vehicles test_guided_vehicles.cpp)
target_link_libraries(test_guided_vehicles PRIVATE okay::engine)
add_test(NAME guided_vehicles COMMAND test_guided_vehicles)
add_executable(test_guided_detail test_guided_detail.cpp)
target_link_libraries(test_guided_detail PRIVATE okay::engine)
add_test(NAME guided_detail COMMAND test_guided_detail)
add_executable(test_guided_quality test_guided_quality.cpp)
target_link_libraries(test_guided_quality PRIVATE okay::engine)
add_test(NAME guided_quality COMMAND test_guided_quality)
add_executable(test_guided_animation test_guided_animation.cpp)
target_link_libraries(test_guided_animation PRIVATE okay::engine)
add_test(NAME guided_animation COMMAND test_guided_animation)
add_test(NAME guided_roundtrip COMMAND test_guided_quality)
add_executable(test_guided_characters test_guided_characters.cpp)
target_link_libraries(test_guided_characters PRIVATE okay::engine)
add_test(NAME guided_characters COMMAND test_guided_characters)
add_executable(test_guided_environment test_guided_environment.cpp)
target_link_libraries(test_guided_environment PRIVATE okay::engine)
add_test(NAME guided_environment COMMAND test_guided_environment)

# Modeling "more": per-face material slots, dissolve fixes (docs/editor/modeling.md)
add_executable(test_modeling_more test_modeling_more.cpp)
target_link_libraries(test_modeling_more PRIVATE okay::engine)
add_test(NAME modeling_more COMMAND test_modeling_more)
add_executable(test_modeling_more_scene test_modeling_more_scene.cpp)
target_link_libraries(test_modeling_more_scene PRIVATE okay::engine)
add_test(NAME modeling_more_scene COMMAND test_modeling_more_scene)
add_executable(test_modeling_fuzz test_modeling_fuzz.cpp)
target_link_libraries(test_modeling_fuzz PRIVATE okay::engine)
add_test(NAME modeling_fuzz COMMAND test_modeling_fuzz)

# Modeling fixes from issue #888 findings 134-139: pivot ops saved, one undo step per button, NaN guards,
# Solidify rim, OBJ export round trip (colours, polygons, normals, precision), one implementation per tool
add_executable(test_modeling_fixes_134_139 test_modeling_fixes_134_139.cpp)
target_link_libraries(test_modeling_fixes_134_139 PRIVATE okay::engine)
add_test(NAME modeling_fixes_134_139 COMMAND test_modeling_fixes_134_139)

# Robustness: Mesh::PropRand without signed overflow (UBSan), same values
add_executable(test_mesh_variant_hash test_mesh_variant_hash.cpp)
target_link_libraries(test_mesh_variant_hash PRIVATE okay::engine)
add_test(NAME mesh_variant_hash COMMAND test_mesh_variant_hash)

add_executable(test_mesh_asset test_mesh_asset.cpp)
target_link_libraries(test_mesh_asset PRIVATE okay::engine)
add_test(NAME mesh_asset COMMAND test_mesh_asset)

add_executable(test_poly_ops test_poly_ops.cpp)
target_link_libraries(test_poly_ops PRIVATE okay::engine)
add_test(NAME poly_ops COMMAND test_poly_ops)

add_executable(test_sculpt_paint test_sculpt_paint.cpp)
target_link_libraries(test_sculpt_paint PRIVATE okay::engine)
add_test(NAME sculpt_paint COMMAND test_sculpt_paint)

add_executable(test_locomotion test_locomotion.cpp)
target_link_libraries(test_locomotion PRIVATE okay::engine)
add_test(NAME locomotion COMMAND test_locomotion)

# QA regression tests for PR #250 (fail until the reported bugs are fixed)
add_executable(test_qa_pr250 test_qa_pr250.cpp)
target_link_libraries(test_qa_pr250 PRIVATE okay::engine)
add_test(NAME qa_pr250 COMMAND test_qa_pr250)

# A scene saved crouched / prone reloads in that stance (not stood up inside low cover)
add_executable(test_stance_save test_stance_save.cpp)
target_link_libraries(test_stance_save PRIVATE okay::engine)
add_test(NAME stance_save COMMAND test_stance_save)

# The relay is internet-facing: same-session forwarding, random slots, caps, fuzz
add_executable(test_relay_security test_relay_security.cpp)
target_link_libraries(test_relay_security PRIVATE okay::engine)
add_test(NAME relay_security COMMAND test_relay_security)

# The relay client trusts nothing on its socket: welcome timeout, nonce echo, refusal codes
add_executable(test_net_relay_hardening test_net_relay_hardening.cpp)
target_link_libraries(test_net_relay_hardening PRIVATE okay::engine)
add_test(NAME net_relay_hardening COMMAND test_net_relay_hardening)

# The packet wire format is little-endian on every host: pinned byte for byte
add_executable(test_net_packet_layout test_net_packet_layout.cpp)
target_link_libraries(test_net_packet_layout PRIVATE okay::engine)
add_test(NAME net_packet_layout COMMAND test_net_packet_layout)

# Script file APIs stay inside the game's folders (no absolute paths, no "..")
add_executable(test_script_paths test_script_paths.cpp)
target_link_libraries(test_script_paths PRIVATE okay::engine)
add_test(NAME script_paths COMMAND test_script_paths)

# Golden images and pictures of the engine UI renderer, drawn on our own software painter (okayui/soft, tests/ui_soft_render.hpp).
if(TARGET okay_ui_soft)
    add_executable(test_ui_widgets_more_shots test_ui_widgets_more_shots.cpp)
    target_link_libraries(test_ui_widgets_more_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_widgets_more_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_widgets_more_shots COMMAND test_ui_widgets_more_shots)

    add_executable(test_ui_library_shots test_ui_library_shots.cpp)
    target_link_libraries(test_ui_library_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_library_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_library_shots COMMAND test_ui_library_shots)

    add_executable(test_ui_library2_shots test_ui_library2_shots.cpp)
    target_link_libraries(test_ui_library2_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_library2_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ui_library2_shots COMMAND test_ui_library2_shots)

    add_executable(test_ui_library3_shots test_ui_library3_shots.cpp)
    target_link_libraries(test_ui_library3_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_library3_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ui_library3_shots COMMAND test_ui_library3_shots)

    add_executable(test_ui_library4_shots test_ui_library4_shots.cpp)
    target_link_libraries(test_ui_library4_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_library4_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}" OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ui_library4_shots COMMAND test_ui_library4_shots)

    # Picture tool for the typed-input Controls screen (no add_test: it writes nothing without an output folder).
    add_executable(shot_controls_screen shot_controls_screen.cpp)
    target_link_libraries(shot_controls_screen PRIVATE okay::engine okay_ui_soft)

    add_executable(test_ui_renderer_golden test_ui_renderer_golden.cpp)
    target_link_libraries(test_ui_renderer_golden PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_renderer_golden PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_compile_definitions(test_ui_renderer_golden PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_renderer_golden COMMAND test_ui_renderer_golden)

    # The start-up splash (shared/Splash.hpp) on the software painter: bar fill per progress, status text, failed state, fade,
    # the steps and the finish, and one golden picture (tests/golden/splash/loading_50.png).
    if(TARGET okay_ui_soft)
        add_executable(test_splash test_splash.cpp)
        target_include_directories(test_splash PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
        target_link_libraries(test_splash PRIVATE okay_ui_soft okay::engine)
        target_compile_definitions(test_splash PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
        target_compile_features(test_splash PRIVATE cxx_std_17)
        add_test(NAME splash COMMAND test_splash)
    endif()

    # Accessibility settings in rendered pixels (text size, colour filter, high contrast)
    add_executable(test_accessibility_render test_accessibility_render.cpp)
    target_link_libraries(test_accessibility_render PRIVATE okay::engine okay_ui_soft)
    add_test(NAME accessibility_render COMMAND test_accessibility_render)

    # 1280x720 menu picture for the crisp-UI before/after. Not a ctest.
    add_executable(crisp_ui_shot crisp_ui_shot.cpp)
    target_link_libraries(crisp_ui_shot PRIVATE okay::engine okay_ui_soft)
    # Crisp-UI picture tool (headless renders at 1x..6x) and its numeric test.
    add_executable(test_ui_quality test_ui_quality.cpp)
    target_link_libraries(test_ui_quality PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_quality PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_quality COMMAND test_ui_quality)
    add_executable(ui_quality_shot ui_quality_shot.cpp)
    target_link_libraries(ui_quality_shot PRIVATE okay::engine okay_ui_soft)
    add_executable(ui_crisp_shot ui_crisp_shot.cpp)
    target_link_libraries(ui_crisp_shot PRIVATE okay::engine okay_ui_soft)
    add_executable(test_ui_crisp test_ui_crisp.cpp)
    target_link_libraries(test_ui_crisp PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_crisp PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_crisp COMMAND test_ui_crisp)
    add_executable(test_display_screen test_display_screen.cpp)
    target_link_libraries(test_display_screen PRIVATE okay::engine okay_ui_soft)
    add_test(NAME display_screen COMMAND test_display_screen)
    add_executable(test_ui_focus_render test_ui_focus_render.cpp)
    target_link_libraries(test_ui_focus_render PRIVATE okay::engine okay_ui_soft)
    add_test(NAME ui_focus_render COMMAND test_ui_focus_render)

    # Pictures of the nameplate, the rich-text sign and the shipped sample scene (examples/ui_text), drawn headless
    # through the same UI pass as the game. They are written to OKAY_SHOT_DIR (or argv[1]) and checked for what they show.
    add_executable(test_ui_text_shots test_ui_text_shots.cpp)
    target_link_libraries(test_ui_text_shots PRIVATE okay::engine okay_ui_soft)
    target_compile_definitions(test_ui_text_shots PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_compile_definitions(test_ui_text_shots PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME ui_text_shots COMMAND test_ui_text_shots)
endif()

# Untrusted network input + thread safety of the shared net state (also run under ASan/UBSan/TSan)
add_executable(test_net_hardening test_net_hardening.cpp)
target_link_libraries(test_net_hardening PRIVATE okay::engine)
add_test(NAME net_hardening COMMAND test_net_hardening)
add_executable(test_net_races test_net_races.cpp)
target_link_libraries(test_net_races PRIVATE okay::engine)
add_test(NAME net_races COMMAND test_net_races)
add_executable(test_net_multiplayer_fixes test_net_multiplayer_fixes.cpp)
target_link_libraries(test_net_multiplayer_fixes PRIVATE okay::engine)
add_test(NAME net_multiplayer_fixes COMMAND test_net_multiplayer_fixes)

# The launcher's voice session (header-only): its net thread's failure text vs the per-frame Error() read.
add_executable(test_voice_races test_voice_races.cpp)
target_link_libraries(test_voice_races PRIVATE okay::engine)
add_test(NAME voice_races COMMAND test_voice_races)
# The null audio device (OKAY_AUDIO_DEVICE=null, engine/src/Platform/NullAudio.cpp) through the public okay::platform API:
# real-rate queue drain, silent capture, callbacks one period at a time, Pause and close. Built for Windows too, so the
# Windows test job checks it on a machine with no sound card.
if(NOT EMSCRIPTEN)
    add_executable(test_platform_null_audio test_platform_null_audio.cpp)
    target_link_libraries(test_platform_null_audio PRIVATE okay::platform)
    add_test(NAME platform_null_audio COMMAND test_platform_null_audio)
endif()

# Procedural object holding: hands on the grips (built-in + imported rigs), reach, drop, save/load.
add_executable(test_object_holding test_object_holding.cpp)
target_link_libraries(test_object_holding PRIVATE okay::engine)
target_compile_definitions(test_object_holding PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME object_holding COMMAND test_object_holding)

# Input actions: bindings, gamepad sticks / triggers, rebinding saved per player, keybind fields
add_executable(test_input_actions test_input_actions.cpp)
target_link_libraries(test_input_actions PRIVATE okay::engine)
add_test(NAME input_actions COMMAND test_input_actions)

# Touch: gesture recogniser (synthetic finger streams) and on-screen controls driving the action map.
add_executable(test_touch_controls test_touch_controls.cpp)
target_link_libraries(test_touch_controls PRIVATE okay::engine)
target_compile_definitions(test_touch_controls PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME touch_controls COMMAND test_touch_controls)

# Input: F-keys / nav keys / left-right modifiers, input contexts that swallow keys, gamepad dead zones,
# response curves, trigger thresholds and several controllers
add_executable(test_input_keys_gamepad test_input_keys_gamepad.cpp)
target_link_libraries(test_input_keys_gamepad PRIVATE okay::engine)
add_test(NAME input_keys_gamepad COMMAND test_input_keys_gamepad)

# Input audit, end to end and headless: the bugs found (fast taps, typing moving the player, layouts without Latin letters,
# rebinding Move), chords, wheel bindings, response curves, buffering, per-player actions, glyph families, recording and replay,
# the debugger model, and the fast evaluation path against the old one (docs/engine/input.md)
add_executable(test_input_deep test_input_deep.cpp)
target_link_libraries(test_input_deep PRIVATE okay::engine)
add_test(NAME input_deep COMMAND test_input_deep)

# Keyboard and mouse regression suite (OkayInput stage 1, docs/engine/input_plan.md): made-up Windows messages through the
# backend's pure message code (engine/src/Platform/Win32KeyMouse.hpp) to Input to actions, fed as player/PlayerRun.cpp feeds them.
add_executable(test_input_keyboard_mouse test_input_keyboard_mouse.cpp)
target_link_libraries(test_input_keyboard_mouse PRIVATE okay::engine)
target_include_directories(test_input_keyboard_mouse PRIVATE ${CMAKE_SOURCE_DIR}/engine/src/Platform)
add_test(NAME input_keyboard_mouse COMMAND test_input_keyboard_mouse)

# OkayInput Driver seam (designed, not built; docs/engine/okayinput_driver.md): the protocol message layouts, every check
# the future driver runs on a request (malformed messages, limits, access, a fuzz loop), and the VirtualPad unavailable
# and fake backends. Header-only: no engine link (the headers live in the input core, okayinput/, since OkayInput stage 4).
add_executable(test_okayinput_driver test_okayinput_driver.cpp)
target_link_libraries(test_okayinput_driver PRIVATE okay_input)
add_test(NAME okayinput_driver COMMAND test_okayinput_driver)

# Per-frame input cost: 100 actions, 4 controllers (prints microseconds and allocations per frame; checks 0 allocations)
add_executable(test_input_bench test_input_bench.cpp)
target_link_libraries(test_input_bench PRIVATE okay::engine)
add_test(NAME input_bench COMMAND test_input_bench)

# The shipped examples/input/input_playground.okayscene run headless: every station's script, with a software-rendered picture
add_executable(test_input_playground test_input_playground.cpp)
target_link_libraries(test_input_playground PRIVATE okay::engine)
target_compile_definitions(test_input_playground PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_include_directories(test_input_playground PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME input_playground COMMAND test_input_playground)

# Save games: slots, whole-scene state, script variables, deferred load, autosave
add_executable(test_save_game test_save_game.cpp)
target_link_libraries(test_save_game PRIVATE okay::engine)
add_test(NAME save_game COMMAND test_save_game)

add_executable(test_ragdoll test_ragdoll.cpp)
target_link_libraries(test_ragdoll PRIVATE okay::engine)
add_test(NAME ragdoll COMMAND test_ragdoll)

# ActiveRagdoll core (DynamicCharacter): balance, stepping, falls, get-up, hostile input, determinism
add_executable(test_active_ragdoll test_active_ragdoll.cpp)
target_link_libraries(test_active_ragdoll PRIVATE okay::engine)
target_compile_definitions(test_active_ragdoll PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME active_ragdoll COMMAND test_active_ragdoll)

# Ragdoll limbs as real bodies: stopped by and pushing dynamic crates, no limb through another limb, resting on a pile
add_executable(test_ragdoll_collisions test_ragdoll_collisions.cpp)
target_link_libraries(test_ragdoll_collisions PRIVATE okay::engine)
add_test(NAME ragdoll_collisions COMMAND test_ragdoll_collisions)

# Fixed-step physics: same result at any frame rate, catch-up limit, render interpolation
add_executable(test_fixed_step test_fixed_step.cpp)
target_link_libraries(test_fixed_step PRIVATE okay::engine)
add_test(NAME fixed_step COMMAND test_fixed_step)

# Step rate is a setting; parented bodies follow and detach. Loads a real scene.
add_executable(test_rigidbody_step_parent test_rigidbody_step_parent.cpp)
target_link_libraries(test_rigidbody_step_parent PRIVATE okay::engine)
target_compile_definitions(test_rigidbody_step_parent PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME rigidbody_step_parent COMMAND test_rigidbody_step_parent)

# Post-processing, sky, fog and weather: settings round trip, presets, the weather rig, sky / fog / tonemap maths
add_executable(test_post_sky test_post_sky.cpp)
target_link_libraries(test_post_sky PRIVATE okay::engine)
add_test(NAME post_sky COMMAND test_post_sky)
# Which lighting / post / fog / sky switches each renderer actually draws
add_executable(test_renderer_features test_renderer_features.cpp)
target_link_libraries(test_renderer_features PRIVATE okay::engine)
add_test(NAME renderer_features COMMAND test_renderer_features)
# Navigation mesh: bake (walls, doorways, slopes, steps, bridges), queries, agents, files, records
add_executable(test_play_hitch test_play_hitch.cpp)   # sources on one file share one decoded clip; a nav surface skips an unchanged bake
target_link_libraries(test_play_hitch PRIVATE okay::engine)
target_compile_definitions(test_play_hitch PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME play_hitch COMMAND test_play_hitch)

add_executable(test_navmesh test_navmesh.cpp)
target_link_libraries(test_navmesh PRIVATE okay::engine)
add_test(NAME navmesh COMMAND test_navmesh)
# Navigation areas (modifier, costs, masks) and off-mesh links (jump / drop / ladder): bake, path search, crossing, scene file
add_executable(test_navmesh_areas test_navmesh_areas.cpp)
target_link_libraries(test_navmesh_areas PRIVATE okay::engine)
add_test(NAME navmesh_areas COMMAND test_navmesh_areas)
# Navigation obstacle carving: footprint strips, polygon subtraction, portals, stationary timing, agents replanning, scene file, validator
add_executable(test_navmesh_carving test_navmesh_carving.cpp)
target_link_libraries(test_navmesh_carving PRIVATE okay::engine)
add_test(NAME navmesh_carving COMMAND test_navmesh_carving)
# Dialogue graphs: parse / write, traversal (lines, choices, conditions, sets, events,
# items, quests), validation, the runner's Advance / Choose, the StoryState record
add_executable(test_dialogue test_dialogue.cpp)
target_link_libraries(test_dialogue PRIVATE okay::engine)
add_test(NAME dialogue COMMAND test_dialogue)
# Shared Interact action (seat, dialogue, pickups; lean-right off E), death on a seat goes to the exit point,
# per-line dialogue camera shots (blend in on the line, back at the end, scene record)
add_executable(test_interact_seat_dialogue test_interact_seat_dialogue.cpp)
target_link_libraries(test_interact_seat_dialogue PRIVATE okay::engine)
add_test(NAME interact_seat_dialogue COMMAND test_interact_seat_dialogue)

# Quests: objectives from every source, prerequisites, rewards once, scene + save-game round trips
add_executable(test_quests test_quests.cpp)
target_link_libraries(test_quests PRIVATE okay::engine)
add_test(NAME quests COMMAND test_quests)

# Behavior trees: file round trip, composites, decorators, guards, blackboard, perception, navigation tasks, scripts, scene record
add_executable(test_behavior_tree test_behavior_tree.cpp)
target_link_libraries(test_behavior_tree PRIVATE okay::engine)
target_compile_definitions(test_behavior_tree PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")   # examples/behavior_trees from any build folder
add_test(NAME behavior_tree COMMAND test_behavior_tree)

# Splines, spline meshes / instancers / followers, line and trail renderers: evaluation, records, scripts
add_executable(test_splines test_splines.cpp)
target_link_libraries(test_splines PRIVATE okay::engine)
add_test(NAME splines COMMAND test_splines)

# Scheduler: global (persistent) timers, per-task options, cancel by tag / owner;
# Tween: callback order, re-entrancy, hitches, lifetime
add_executable(test_timers_tweens test_timers_tweens.cpp)
target_link_libraries(test_timers_tweens PRIVATE okay::engine)
add_test(NAME timers_tweens COMMAND test_timers_tweens)

add_executable(test_random test_random.cpp)
target_link_libraries(test_random PRIVATE okay::engine)
add_test(NAME random COMMAND test_random)

add_executable(test_eventbus test_eventbus.cpp)
target_link_libraries(test_eventbus PRIVATE okay::engine)
add_test(NAME eventbus COMMAND test_eventbus)

add_executable(test_utf8 test_utf8.cpp)
target_link_libraries(test_utf8 PRIVATE okay::engine)
add_test(NAME utf8 COMMAND test_utf8)

add_executable(test_time_pause test_time_pause.cpp)
target_link_libraries(test_time_pause PRIVATE okay::engine)
add_test(NAME time_pause COMMAND test_time_pause)

add_executable(test_scene_lifecycle test_scene_lifecycle.cpp)
target_link_libraries(test_scene_lifecycle PRIVATE okay::engine)
add_test(NAME scene_lifecycle COMMAND test_scene_lifecycle)

# Scene lifecycle audit: event order across a swap, loads from callbacks, two loads at once, failed loads, DontDestroyOnLoad order, unloading the camera's scene
add_executable(test_scene_lifecycle_audit test_scene_lifecycle_audit.cpp)
target_link_libraries(test_scene_lifecycle_audit PRIVATE okay::engine)
add_test(NAME scene_lifecycle_audit COMMAND test_scene_lifecycle_audit)

add_executable(test_durable_saves test_durable_saves.cpp)
target_link_libraries(test_durable_saves PRIVATE okay::engine)
add_test(NAME durable_saves COMMAND test_durable_saves)

# Saves and prefs hardening: the shared atomic write, SaveFile checksum and backup, Prefs recovery, SaveGame listing
add_executable(test_save_hardening test_save_hardening.cpp)
target_link_libraries(test_save_hardening PRIVATE okay::engine)
add_test(NAME save_hardening COMMAND test_save_hardening)

# Save game framework: typed blocks, slot files + headers, migration chain, forward
# compatibility, sync backends, menu model (no scene needed).
add_executable(test_save_framework test_save_framework.cpp)
target_link_libraries(test_save_framework PRIVATE okay::engine)
add_test(NAME save_framework COMMAND test_save_framework)

# One store for whole-game saves: SaveGame is the save framework's whole-scene mode; old .okaygame files still load (Grok #422 item 1).
add_executable(test_save_merge test_save_merge.cpp)
target_link_libraries(test_save_merge PRIVATE okay::engine)
add_test(NAME save_merge COMMAND test_save_merge)

# Save framework on a Scene: Saveable capture/apply, dynamic spawn, destroyed objects,
# checkpoints, quick save, autosave ring, continue.
add_executable(test_save_scene test_save_scene.cpp)
target_link_libraries(test_save_scene PRIVATE okay::engine)
add_test(NAME save_scene COMMAND test_save_scene)

# Save framework without code: Saveable in the scene file, GameSaves, autosave, script / visual-script /
# Action List routes, the Save Slots screen.
add_executable(test_save_nocode test_save_nocode.cpp)
target_link_libraries(test_save_nocode PRIVATE okay::engine)
add_test(NAME save_nocode COMMAND test_save_nocode)

# Script builtins batch 1: stats, hierarchy, light setters, WaitUntil/WaitWhile
add_executable(test_script_batch1 test_script_batch1.cpp)
target_link_libraries(test_script_batch1 PRIVATE okay::engine)
add_test(NAME script_batch1 COMMAND test_script_batch1)

add_executable(test_assetmanager test_assetmanager.cpp)
target_link_libraries(test_assetmanager PRIVATE okay::engine)
add_test(NAME assetmanager COMMAND test_assetmanager)

# Asset database: GUID metas, move detection, dependency graph, import settings, thumbnails, search
add_executable(test_asset_database test_asset_database.cpp)
target_link_libraries(test_asset_database PRIVATE okay::engine)
target_compile_definitions(test_asset_database PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME asset_database COMMAND test_asset_database)

# Core audit regressions: math edge cases, Camera degenerate
# viewports, Layers names, DataAsset load, input binding persistence.
add_executable(test_core_audit test_core_audit.cpp)
target_link_libraries(test_core_audit PRIVATE okay::engine)
add_test(NAME core_audit COMMAND test_core_audit)

# Core math extras: Quat::Normalized NaN, Color::Parse (hex and "r,g,b")
add_executable(test_core_math_extra test_core_math_extra.cpp)
target_link_libraries(test_core_math_extra PRIVATE okay::engine)
add_test(NAME core_math_extra COMMAND test_core_math_extra)

# Core audit: terminal input session (pty based, so POSIX only).
if(UNIX)
    add_executable(test_core_audit_input test_core_audit_input.cpp)
    target_link_libraries(test_core_audit_input PRIVATE okay::engine)
    add_test(NAME core_audit_input COMMAND test_core_audit_input)
endif()

# Visual-script nodes for music, camera and particles
add_executable(test_vs_media test_vs_media.cpp)
target_link_libraries(test_vs_media PRIVATE okay::engine)
add_test(NAME vs_media COMMAND test_vs_media)
add_executable(test_vs_tween test_vs_tween.cpp)
target_link_libraries(test_vs_tween PRIVATE okay::engine)
add_test(NAME vs_tween COMMAND test_vs_tween)

# Script navmesh queries: nav_path_exists / nav_path_length / nav_point_walkable / nav_nearest_point
add_executable(test_script_nav test_script_nav.cpp)
target_link_libraries(test_script_nav PRIVATE okay::engine)
add_test(NAME script_nav COMMAND test_script_nav)

# Math: Mat3, Mat4::Decompose, geometry (Ray/Plane/Sphere/AABB/OBB/Frustum/Capsule), Vec2i/Vec3i, noise, curves, colour spaces, Rng streams
add_executable(test_math_geometry test_math_geometry.cpp)
target_link_libraries(test_math_geometry PRIVATE okay::engine)
add_test(NAME math_geometry COMMAND test_math_geometry)

# Core fixes: Application quit handling, strict Rect::Overlaps, SmoothStep edges, ToEuler near the poles
add_executable(test_core_fixes test_core_fixes.cpp)
target_link_libraries(test_core_fixes PRIVATE okay::engine)
add_test(NAME core_fixes COMMAND test_core_fixes)

# Core tools: CommandLine, Paths, BuildInfo, Stopwatch, StateMachine
add_executable(test_core_cli test_core_cli.cpp)
target_link_libraries(test_core_cli PRIVATE okay::engine)
target_compile_definitions(test_core_cli PRIVATE OKAY_ENGINE_VERSION_FOR_TEST="${PROJECT_VERSION}")
add_test(NAME core_cli COMMAND test_core_cli)

# The okay command line (tools/okay-cli): arguments, help, .gitignore/.gitattributes, git status grouping, empty projects,
# and with git installed: init, save, history, undo, branches, sync and the scene merge/diff drivers on temp repos (77 = no git).
if(TARGET okay_cli_lib)
    add_executable(test_okay_cli test_okay_cli.cpp)
    target_link_libraries(test_okay_cli PRIVATE okay_cli_lib)
    target_include_directories(test_okay_cli PRIVATE ${PROJECT_SOURCE_DIR}/shared)
    # The checkout, for build-local.ps1 and the example graph: __FILE__ is relative under Ninja (Windows job runs elsewhere).
    target_compile_definitions(test_okay_cli PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME okay_cli COMMAND test_okay_cli)
    set_tests_properties(okay_cli PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()
# okay run inside another program (tools/okay-cli/CommandJob.hpp): lines and exit codes from words, the project folder as the working
# folder, a worker-thread job that streams and stops (also inside a program it started), git told to use okay and never the host.
if(TARGET okay_cli_lib)
    add_executable(test_okay_cli_run test_okay_cli_run.cpp)
    target_link_libraries(test_okay_cli_run PRIVATE okay_cli_lib)
    target_include_directories(test_okay_cli_run PRIVATE ${PROJECT_SOURCE_DIR}/shared)
    add_test(NAME okay_cli_run COMMAND test_okay_cli_run)
    set_tests_properties(okay_cli_run PROPERTIES TIMEOUT 120)
endif()
# The AI chat's model (okay/Automation/Chat.hpp, the Connect to Claude window's chat): server-sent events, the Messages API stream
# put back together, token counts, chats saved and loaded, Markdown, settings, and the API key never saved. Built from Chat.cpp
# alone (header-only JSON), so it needs no engine library.
add_executable(test_ai_chat test_ai_chat.cpp ${PROJECT_SOURCE_DIR}/engine/src/Automation/Chat.cpp)
target_include_directories(test_ai_chat PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
add_test(NAME ai_chat COMMAND test_ai_chat)
set_tests_properties(ai_chat PROPERTIES TIMEOUT 60)

# Automation (okay/Automation, editor/AutomationEditor.hpp, docs/engine/automation.md): the command table, its checks and errors, MCP
# in process, the editor link, and each command group against the real system (scene text, undo, properties, bindings, physics, Play,
# animation, modeling, UI layout, visual script files, screenshots, the log). tests/scripts/test_automation_mcp.py runs a real okay mcp.
add_executable(test_automation test_automation.cpp
               ${PROJECT_SOURCE_DIR}/editor/AutomationClaudeCode.cpp ${PROJECT_SOURCE_DIR}/tools/okay-cli/Process.cpp)   # the Claude Code backend
target_include_directories(test_automation PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/tools/okay-cli)
# The fake Claude Code (tests/scripts/fake_claude.py) the Claude Code backend's checks run, and the Python that runs it.
target_compile_definitions(test_automation PRIVATE OKAY_TEST_FAKE_CLAUDE="${PROJECT_SOURCE_DIR}/tests/scripts/fake_claude.py"
                           $<$<BOOL:${OKAY_PYTHON}>:OKAY_TEST_PYTHON="${OKAY_PYTHON}">)
target_link_libraries(test_automation PRIVATE okay_editor_core okay::engine okayscript::lang)   # okayscript/Runtime.hpp (the step budget)
if(WIN32)
    target_link_libraries(test_automation PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME automation COMMAND test_automation)
set_tests_properties(automation PROPERTIES TIMEOUT 300)

# Automation, the Scripting lane (docs/design/automation_capabilities.md, section S): api.describe / api.check, script.project /
# impact / sandbox / test / make_test / modules / add_module, vs.generate / arrange / to_script, each on the editor host headless
# against the real systems; the examples/ scripts are checked for false alarms.
add_executable(test_automation_scripting test_automation_scripting.cpp)
target_include_directories(test_automation_scripting PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_compile_definitions(test_automation_scripting PRIVATE OKAY_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(test_automation_scripting PRIVATE okay_editor_core okay::engine)
add_test(NAME automation_scripting COMMAND test_automation_scripting)
set_tests_properties(automation_scripting PROPERTIES TIMEOUT 300)

# World Building (okay/Scene/WorldBuild.hpp): the engine functions scripts, the automation commands (world.*) and a rule-based map
# generator share: kinds with measured sizes, the scene read back, the ground under a point, batch placing, the placement check and fix.
add_executable(test_world_build test_world_build.cpp)
target_link_libraries(test_world_build PRIVATE okay::engine)
add_test(NAME world_build COMMAND test_world_build)
set_tests_properties(world_build PROPERTIES TIMEOUT 120)
# Three maps built by rules from those functions (a village, a forest valley with a lake, a road town): each must pass the placement
# check and fill its pictures; OKAY_SHOT_DIR=<folder> writes the pictures for a person to judge (never into the repository).
add_executable(test_world_maps test_world_maps.cpp)
target_link_libraries(test_world_maps PRIVATE okay::engine)
add_test(NAME world_maps COMMAND test_world_maps)
set_tests_properties(world_maps PROPERTIES TIMEOUT 300)

# The engine registry (okay/Automation/EngineRegistry.hpp) against its checked-in snapshot scripts/okay_registry.json: a command, a
# component, a script API entry or a shape that exists in code but not in the snapshot fails (run the program with --write to refresh
# it). Built with the same command table okay mcp serves: the engine's, the editor's and the okay command line's.
if(TARGET okay_cli_lib)
    add_executable(test_engine_registry test_engine_registry.cpp)
    target_include_directories(test_engine_registry PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared ${PROJECT_SOURCE_DIR}/tools/okay-cli)
    target_compile_definitions(test_engine_registry PRIVATE OKAY_REGISTRY_FILE="${PROJECT_SOURCE_DIR}/scripts/okay_registry.json")
    target_link_libraries(test_engine_registry PRIVATE okay_cli_lib okay_editor_core okay::engine)
    if(WIN32)
        target_link_libraries(test_engine_registry PRIVATE comdlg32 ole32 shell32 user32)
    endif()
    add_test(NAME engine_registry COMMAND test_engine_registry)
    set_tests_properties(engine_registry PROPERTIES TIMEOUT 120)
endif()
if(TARGET okay_cli AND OKAY_PYTHON AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME automation_mcp COMMAND ${OKAY_PYTHON} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_automation_mcp.py $<TARGET_FILE:okay_cli>)
    set_tests_properties(automation_mcp PROPERTIES TIMEOUT 300)
endif()

# The Command Line panel (shared/CommandLinePanel.hpp, View > Panels > Command Line in the editor): its model (history, Tab completion,
# problems apart, Copy, the folder) and, drawn headless with OkayUI, keys and the golden picture (okayui/tests/golden).
if(TARGET okay_cli_panel AND TARGET okay_ui_soft)
    add_executable(test_command_line_panel test_command_line_panel.cpp)
    target_link_libraries(test_command_line_panel PRIVATE okay_cli_panel okay_ui_soft)
    target_include_directories(test_command_line_panel PRIVATE ${PROJECT_SOURCE_DIR}/okayui/tests ${PROJECT_SOURCE_DIR}/okayui/soft)
    target_compile_definitions(test_command_line_panel PRIVATE OKAYUI_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/okayui/tests/golden")
    add_test(NAME command_line_panel COMMAND test_command_line_panel)
    set_tests_properties(command_line_panel PROPERTIES TIMEOUT 120)
endif()

# Core console: EventBus extras, Cvars, Console, debug overlay lines
add_executable(test_core_console test_core_console.cpp)
target_link_libraries(test_core_console PRIVATE okay::engine)
add_test(NAME core_console COMMAND test_core_console)
# The console with a real host (okay/Core/ConsoleHost.hpp): GameLoop commands, the typed line, --cvar, standard cvars, player-style profiler sections
add_executable(test_console_host test_console_host.cpp)
target_link_libraries(test_console_host PRIVATE okay::engine)
add_test(NAME console_host COMMAND test_console_host)
# Core wave 6, 1.18: CommandLine defaults, Cvar extremes and flags (read-only, cheat, restart required), Console nesting, StateMachine exit
add_executable(test_core_utils_audit test_core_utils_audit.cpp)
target_link_libraries(test_core_utils_audit PRIVATE okay::engine)
add_test(NAME core_utils_audit COMMAND test_core_utils_audit)
# Localization formatting + plural rules, typed Prefs, FixedTimestep (docs/engine/localization.md)
add_executable(test_loc_prefs_time test_loc_prefs_time.cpp)
target_link_libraries(test_loc_prefs_time PRIVATE okay::engine)
add_test(NAME loc_prefs_time COMMAND test_loc_prefs_time)


# Core wave 6, 1.9: Subscription::Active, throwing handlers (event bus)
add_executable(test_core_events_ecs test_core_events_ecs.cpp)
target_link_libraries(test_core_events_ecs PRIVATE okay::engine)
add_test(NAME core_events_ecs COMMAND test_core_events_ecs)

# Multi-frame scene loads (progress, additive load + unload by handle), ObjectPool, RequireComponent rules
add_executable(test_scene_load_pool test_scene_load_pool.cpp)
target_link_libraries(test_scene_load_pool PRIVATE okay::engine)
add_test(NAME scene_load_pool COMMAND test_scene_load_pool)

# Persistent object ids, sibling order / enabled flags, duplicate components, component serializer registry, prefab overrides
add_executable(test_scene_ids_prefabs test_scene_ids_prefabs.cpp)
target_link_libraries(test_scene_ids_prefabs PRIVATE okay::engine)
add_test(NAME scene_ids_prefabs COMMAND test_scene_ids_prefabs)

# Scene serializer audit: key bindings in the one-token records, several components of one type, asset paths, number and text round trips
add_executable(test_scene_serializer_audit test_scene_serializer_audit.cpp)
target_link_libraries(test_scene_serializer_audit PRIVATE okay::engine)
target_include_directories(test_scene_serializer_audit PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)   # SceneSerializerInternal.hpp (the stream the big records match)
add_test(NAME scene_serializer_audit COMMAND test_scene_serializer_audit)

add_executable(test_layers_tags_cameras test_layers_tags_cameras.cpp)
target_link_libraries(test_layers_tags_cameras PRIVATE okay::engine)
add_test(NAME layers_tags_cameras COMMAND test_layers_tags_cameras)

add_executable(test_scene_hierarchy_search test_scene_hierarchy_search.cpp)
target_link_libraries(test_scene_hierarchy_search PRIVATE okay::engine)
add_test(NAME scene_hierarchy_search COMMAND test_scene_hierarchy_search)

# Scene graph (1.3): a 100000-deep chain, Transform audit and helpers, scene / GameObject audit,
# project tag list and layer names, spawning (Instantiate / Duplicate / unique names), Mover / Spinner / Lifetime
add_executable(test_deep_hierarchy test_deep_hierarchy.cpp)
target_link_libraries(test_deep_hierarchy PRIVATE okay::engine)
add_test(NAME deep_hierarchy COMMAND test_deep_hierarchy)

add_executable(test_transform_graph test_transform_graph.cpp)
target_link_libraries(test_transform_graph PRIVATE okay::engine)
add_test(NAME transform_graph COMMAND test_transform_graph)

add_executable(test_scene_graph_audit test_scene_graph_audit.cpp)
target_link_libraries(test_scene_graph_audit PRIVATE okay::engine)
add_test(NAME scene_graph_audit COMMAND test_scene_graph_audit)

add_executable(test_layers_tags_project test_layers_tags_project.cpp)
target_link_libraries(test_layers_tags_project PRIVATE okay::engine)
add_test(NAME layers_tags_project COMMAND test_layers_tags_project)

add_executable(test_scene_spawn test_scene_spawn.cpp)
target_link_libraries(test_scene_spawn PRIVATE okay::engine)
add_test(NAME scene_spawn COMMAND test_scene_spawn)

add_executable(test_mover_spinner_lifetime test_mover_spinner_lifetime.cpp)
target_link_libraries(test_mover_spinner_lifetime PRIVATE okay::engine)
add_test(NAME mover_spinner_lifetime COMMAND test_mover_spinner_lifetime)

# Scene graph (1.3, wave 4): world math (singular inverse, shear, negative scale), a cached active state and linear
# destroy on deep / wide hierarchies, Clear and loads from inside callbacks, saved component order, audit and additions
add_executable(test_transform_world test_transform_world.cpp)
target_link_libraries(test_transform_world PRIVATE okay::engine)
add_test(NAME transform_world COMMAND test_transform_world)

add_executable(test_scene_graph_perf test_scene_graph_perf.cpp)
target_link_libraries(test_scene_graph_perf PRIVATE okay::engine)
add_test(NAME scene_graph_perf COMMAND test_scene_graph_perf)
set_tests_properties(scene_graph_perf PROPERTIES TIMEOUT 240)   # the old per-object detach took minutes at these sizes

add_executable(test_scene_reentrant test_scene_reentrant.cpp)
target_link_libraries(test_scene_reentrant PRIVATE okay::engine)
add_test(NAME scene_reentrant COMMAND test_scene_reentrant)

add_executable(test_component_order test_component_order.cpp)
target_link_libraries(test_component_order PRIVATE okay::engine)
add_test(NAME component_order COMMAND test_component_order)

add_executable(test_scene_graph_wave4 test_scene_graph_wave4.cpp)
target_link_libraries(test_scene_graph_wave4 PRIVATE okay::engine)
add_test(NAME scene_graph_wave4 COMMAND test_scene_graph_wave4)

# Scene graph (1.3, wave 5): world-cache check against a plain walk, constant-cost child-list removal, look-at variants,
# GetOrAddComponent / ForEachDescendant, FindByPath with duplicates, Stats on a huge scene, tag / layer names in other languages
add_executable(test_scene_graph_wave5 test_scene_graph_wave5.cpp)
target_link_libraries(test_scene_graph_wave5 PRIVATE okay::engine)
add_test(NAME scene_graph_wave5 COMMAND test_scene_graph_wave5)
set_tests_properties(scene_graph_wave5 PROPERTIES TIMEOUT 240)   # 300000 children, 100000-deep chains

add_executable(test_object_pool_wave5 test_object_pool_wave5.cpp)
target_link_libraries(test_object_pool_wave5 PRIVATE okay::engine)
add_test(NAME object_pool_wave5 COMMAND test_object_pool_wave5)

# Object pooling audit: idle objects not saved, Shrink, Scene::Despawn, resets, Spawner usePool, script pool calls
add_executable(test_object_pool_audit test_object_pool_audit.cpp)
target_link_libraries(test_object_pool_audit PRIVATE okay::engine)
add_test(NAME object_pool_audit COMMAND test_object_pool_audit)

# Loading Screen with a background load: progress, kept across the swap, failures, scenes saved before keep loading in one go
add_executable(test_loading_screen_async test_loading_screen_async.cpp)
target_link_libraries(test_loading_screen_async PRIVATE okay::engine)
add_test(NAME loading_screen_async COMMAND test_loading_screen_async)

# Optimization tools (27): mesh simplification, LOD chains, LOD group selection
add_executable(test_optimize_simplify test_optimize_simplify.cpp)
target_link_libraries(test_optimize_simplify PRIVATE okay::engine)
add_test(NAME optimize_simplify COMMAND test_optimize_simplify)

# Optimization tools (27): CPU occlusion buffer and portal / cell visibility
add_executable(test_optimize_occlusion test_optimize_occlusion.cpp)
target_link_libraries(test_optimize_occlusion PRIVATE okay::engine)
add_test(NAME optimize_occlusion COMMAND test_optimize_occlusion)

# Optimization tools (27): draw call batching planner and static mesh merge
add_executable(test_optimize_batching test_optimize_batching.cpp)
target_link_libraries(test_optimize_batching PRIVATE okay::engine)
add_test(NAME optimize_batching COMMAND test_optimize_batching)

# Optimization tools (27): streaming cell grid and texture mip budget
add_executable(test_optimize_streaming test_optimize_streaming.cpp)
target_link_libraries(test_optimize_streaming PRIVATE okay::engine)
add_test(NAME optimize_streaming COMMAND test_optimize_streaming)

# Optimization tools (27): scene optimization report (JSON / text)
add_executable(test_camera_stack test_camera_stack.cpp)
target_link_libraries(test_camera_stack PRIVATE okay::engine)
add_test(NAME camera_stack COMMAND test_camera_stack)

add_executable(test_visibility_lod test_visibility_lod.cpp)
target_link_libraries(test_visibility_lod PRIVATE okay::engine)
add_test(NAME visibility_lod COMMAND test_visibility_lod)

add_executable(test_gltf_pbr_maps test_gltf_pbr_maps.cpp)
target_link_libraries(test_gltf_pbr_maps PRIVATE okay::engine)
add_test(NAME gltf_pbr_maps COMMAND test_gltf_pbr_maps)

add_executable(test_optimize_report test_optimize_report.cpp)
target_link_libraries(test_optimize_report PRIVATE okay::engine)
add_test(NAME optimize_report COMMAND test_optimize_report)

# ---- Automated testing (feature map area 33) --------------------------------
# 33.1 play-mode tests: the registry / runner, then PlayTest (headless frame stepping,
# input injection, log capture) on procedurally built scenes.
add_executable(test_testing_registry test_testing_registry.cpp)
target_link_libraries(test_testing_registry PRIVATE okay::engine)
target_compile_definitions(test_testing_registry PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME testing_registry COMMAND test_testing_registry)

add_executable(test_playtest test_playtest.cpp)
target_link_libraries(test_playtest PRIVATE okay::engine)
target_compile_definitions(test_playtest PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME playtest COMMAND test_playtest)

# 33.2 scene validation: missing assets, cameras, duplicate names, scripts, references, transforms
add_executable(test_scene_validator test_scene_validator.cpp)
target_link_libraries(test_scene_validator PRIVATE okay::engine)
target_compile_definitions(test_scene_validator PRIVATE OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME scene_validator COMMAND test_scene_validator)

# Core wave 6, 1.17: the two validators agree (asset rule, damaged packs, fonts) and the semantic one carries the file-level checks
add_executable(test_core_validation test_core_validation.cpp)
target_link_libraries(test_core_validation PRIVATE okay::engine)
add_test(NAME core_validation COMMAND test_core_validation)

# 33.3 regression helpers: golden text/binary files, the scene digest, golden images
# (the software renderer drawn into memory and compared with tests/golden/regression/cube.png;
#  refresh it on purpose with OKAY_UPDATE_GOLDEN=1 test_regression).
add_executable(test_regression test_regression.cpp)
target_link_libraries(test_regression PRIVATE okay::engine)
target_compile_definitions(test_regression PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
                                                  OKAY_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME regression COMMAND test_regression)

# 33.1 the command-line runner: okay-playtest runs every OKAY_PLAYTEST linked into it. This one
# carries the framework's own play-tests (tests/playtest/selftest_playtests.cpp); a game makes its
# own by linking its tests with okay::engine and calling okay::testing::RunMain from main().
add_executable(okay-playtest playtest/playtest_main.cpp playtest/selftest_playtests.cpp)
target_link_libraries(okay-playtest PRIVATE okay::engine)
target_compile_definitions(okay-playtest PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
set_target_properties(okay-playtest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
add_test(NAME playtest_runner COMMAND okay-playtest --junit ${CMAKE_CURRENT_BINARY_DIR}/okay-playtest-junit.xml
                                                      --text ${CMAKE_CURRENT_BINARY_DIR}/okay-playtest.txt)
add_test(NAME playtest_runner_list COMMAND okay-playtest --list)
set_tests_properties(playtest_runner_list PROPERTIES PASS_REGULAR_EXPRESSION "selftest\\.script_moves_object")

# 1.1 Loop and time (docs/engine/loop_and_time.md): GameLoop, Time effects + clocks, Game pause reasons /
# quit guard, Random extras, Application on the shared loop. Deterministic: fake frame times,
# fixed seeds, no sleeping except the Application config checks (a few tens of milliseconds).
add_executable(test_game_loop test_game_loop.cpp)
target_link_libraries(test_game_loop PRIVATE okay::engine)
add_test(NAME game_loop COMMAND test_game_loop)

add_executable(test_clock test_clock.cpp)
target_link_libraries(test_clock PRIVATE okay::engine)
add_test(NAME clock COMMAND test_clock)

add_executable(test_time_extras test_time_extras.cpp)
target_link_libraries(test_time_extras PRIVATE okay::engine)
add_test(NAME time_extras COMMAND test_time_extras)

add_executable(test_game_state test_game_state.cpp)
target_link_libraries(test_game_state PRIVATE okay::engine)
add_test(NAME game_state COMMAND test_game_state)

add_executable(test_random_extras test_random_extras.cpp)
target_link_libraries(test_random_extras PRIVATE okay::engine)
add_test(NAME random_extras COMMAND test_random_extras)

# 1.1 fourth pass (docs/engine/loop_and_time.md): Random / RandomExtras audit, SampleIndices, PoissonDisk2D, saving a bag or table
add_executable(test_random_wave4 test_random_wave4.cpp)
target_link_libraries(test_random_wave4 PRIVATE okay::engine)
add_test(NAME random_wave4 COMMAND test_random_wave4)

# 1.1 fifth pass: Random::Shared() is thread safe (std::thread tests; header-only, also built standalone under a thread sanitizer)
add_executable(test_random_threads test_random_threads.cpp)
target_link_libraries(test_random_threads PRIVATE okay::engine)
add_test(NAME random_threads COMMAND test_random_threads)

add_executable(test_application_loop test_application_loop.cpp)
target_link_libraries(test_application_loop PRIVATE okay::engine)
add_test(NAME application_loop COMMAND test_application_loop)
# ---- Prefab system wave 2 (docs/engine/prefabs.md): nested prefabs, variants, per-field apply / revert
add_executable(test_prefab_nested test_prefab_nested.cpp)
target_link_libraries(test_prefab_nested PRIVATE okay::engine)
add_test(NAME prefab_nested COMMAND test_prefab_nested)
add_executable(test_prefab_variants test_prefab_variants.cpp)
target_link_libraries(test_prefab_variants PRIVATE okay::engine)
add_test(NAME prefab_variants COMMAND test_prefab_variants)

add_executable(test_prefab_apply_revert test_prefab_apply_revert.cpp)
target_link_libraries(test_prefab_apply_revert PRIVATE okay::engine)
add_test(NAME prefab_apply_revert COMMAND test_prefab_apply_revert)
# Property reflection: values and text round trips, registry paths, change hook,
# snapshot / diff / copy, and a cross-check of every registered property against the scene serializer
add_executable(test_property_registry test_property_registry.cpp)
target_link_libraries(test_property_registry PRIVATE okay::engine)
add_test(NAME property_registry COMMAND test_property_registry)
# One registry drives serialization: coverage gate (every component class registered or a known gap that only
# shrinks), the generic key=value record from a registry entry, and a scene main wrote re-saves byte for byte.
add_executable(test_registry_serializer test_registry_serializer.cpp)
target_link_libraries(test_registry_serializer PRIVATE okay::engine)
target_compile_definitions(test_registry_serializer PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME registry_serializer COMMAND test_registry_serializer)
# ---- Core runtime foundations (docs/engine/core_runtime.md) ----
# Job system: pool, task graph, ParallelFor / ParallelReduce, cancellation, shutdown, main-thread queue.
# Takes an optional repeat count: `test_jobs 20` runs the threaded suites 20 times to shake out races.
add_executable(test_jobs test_jobs.cpp)
target_link_libraries(test_jobs PRIVATE okay::engine)
add_test(NAME jobs COMMAND test_jobs 3)

# The engine's own work on the job system (physics bounds, skinning, asset loads, navmesh bakes):
# 0 and 4 workers give bit-identical results. `test_jobs_adoption bench 2000` prints step times.
add_executable(test_jobs_adoption test_jobs_adoption.cpp)
target_link_libraries(test_jobs_adoption PRIVATE okay::engine)
add_test(NAME jobs_adoption COMMAND test_jobs_adoption)

# FrameArena, PoolAllocator, SlotMap / Handle, StringId.
add_executable(test_arena_handles test_arena_handles.cpp)
target_link_libraries(test_arena_handles PRIVATE okay::engine)
add_test(NAME arena_handles COMMAND test_arena_handles)


# Frame delta clamp, frame timer and frame limiter.
add_executable(test_frame_pacing test_frame_pacing.cpp)
target_link_libraries(test_frame_pacing PRIVATE okay::engine)
add_test(NAME frame_pacing COMMAND test_frame_pacing)

# ---- Scene text tools for version control (docs/engine/scene_diff_merge.md) ----------------
# Canonical form, structured diff, three-way merge and format migration. They share
# scene_text_testkit.hpp (seeded random scene generator, messy-layout perturbation, edit
# helpers). Property tests read OKAY_TEST_SEEDS to run over more random seeds.
add_executable(test_scene_canonical test_scene_canonical.cpp)
target_link_libraries(test_scene_canonical PRIVATE okay::engine)
add_test(NAME scene_canonical COMMAND test_scene_canonical)

add_executable(test_scene_diff test_scene_diff.cpp)
target_link_libraries(test_scene_diff PRIVATE okay::engine)
add_test(NAME scene_diff COMMAND test_scene_diff)

add_executable(test_scene_merge test_scene_merge.cpp)
target_link_libraries(test_scene_merge PRIVATE okay::engine)
add_test(NAME scene_merge COMMAND test_scene_merge)
# Unity project import (okay/Scene/UnityFiles.hpp). test_unity_files.cpp checks the core (the YAML reader, the first
# converters, templates, the Z mirror); each area of the importer (engine/src/Scene/UnityFiles<Area>.cpp) has a test
# file of its own, test_unity_<area>.cpp. They are found by name, so a new area's test needs no line here: the test
# test_unity_mesh.cpp becomes the program test_unity_mesh and the test "unity_mesh".
file(GLOB _unity_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test_unity_*.cpp)
list(SORT _unity_tests)
foreach(_unity_src ${_unity_tests})
    get_filename_component(_unity_prog ${_unity_src} NAME_WE)
    string(REGEX REPLACE "^test_" "" _unity_case ${_unity_prog})
    add_executable(${_unity_prog} ${_unity_src})
    target_link_libraries(${_unity_prog} PRIVATE okay::engine)
    add_test(NAME ${_unity_case} COMMAND ${_unity_prog})
endforeach()
# Project cloud sync's scene merge hook (okay::projectsync::SceneMergeHook) on the engine's real SceneMerge: a clean merge is
# taken, a clash is refused (then the sync keeps both copies).
add_executable(test_mobile_backend_scene test_mobile_backend_scene.cpp)
target_include_directories(test_mobile_backend_scene PRIVATE ${CMAKE_SOURCE_DIR}/shared)
target_link_libraries(test_mobile_backend_scene PRIVATE okay::engine)
add_test(NAME mobile_backend_scene COMMAND test_mobile_backend_scene)

add_executable(test_scene_migration test_scene_migration.cpp)
target_link_libraries(test_scene_migration PRIVATE okay::engine)
target_compile_definitions(test_scene_migration PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME scene_migration COMMAND test_scene_migration)

# 1.1 Loop and time, second pass: audit regressions, frame stepping, frame recorder / player, capture
# mode, frame statistics, the server tick pacer and the player-style loop harness. All deterministic:
# made-up frame times, no sleeping (the record tests write a few small files in the build directory).
add_executable(test_loop_audit2 test_loop_audit2.cpp)
target_link_libraries(test_loop_audit2 PRIVATE okay::engine)
add_test(NAME loop_audit2 COMMAND test_loop_audit2)

add_executable(test_frame_step test_frame_step.cpp)
target_link_libraries(test_frame_step PRIVATE okay::engine)
add_test(NAME frame_step COMMAND test_frame_step)

add_executable(test_capture_mode test_capture_mode.cpp)
target_link_libraries(test_capture_mode PRIVATE okay::engine)
add_test(NAME capture_mode COMMAND test_capture_mode)

add_executable(test_frame_record test_frame_record.cpp)
target_link_libraries(test_frame_record PRIVATE okay::engine)
add_test(NAME frame_record COMMAND test_frame_record)

add_executable(test_frame_stats test_frame_stats.cpp)
target_link_libraries(test_frame_stats PRIVATE okay::engine)
add_test(NAME frame_stats COMMAND test_frame_stats)

add_executable(test_tick_pacer test_tick_pacer.cpp)
target_link_libraries(test_tick_pacer PRIVATE okay::engine)
add_test(NAME tick_pacer COMMAND test_tick_pacer)

add_executable(test_loop_player_style test_loop_player_style.cpp)
target_link_libraries(test_loop_player_style PRIVATE okay::engine)
add_test(NAME loop_player_style COMMAND test_loop_player_style)

# 1.1 third pass (docs/engine/loop_and_time.md): GameLoop / Game / Application edge cases, timers and clock
# ramps, the loop's save snapshot, frame-stat export and console commands.
add_executable(test_loop_audit3 test_loop_audit3.cpp)
target_link_libraries(test_loop_audit3 PRIVATE okay::engine)
add_test(NAME loop_audit3 COMMAND test_loop_audit3)

# 1.1 fourth pass: TogglePause, session clocks, RunFrames, debug scale presets, edge cases of Time / GameLoop / TickPacer / Utf8
add_executable(test_loop_audit4 test_loop_audit4.cpp)
target_link_libraries(test_loop_audit4 PRIVATE okay::engine)
add_test(NAME loop_audit4 COMMAND test_loop_audit4)

# 1.1 fifth pass: script access to the clocks, real FPS, TimeSnapshot ramps, replay pauses and seeds, console arguments
add_executable(test_loop_audit5 test_loop_audit5.cpp)
target_link_libraries(test_loop_audit5 PRIVATE okay::engine)
add_test(NAME loop_audit5 COMMAND test_loop_audit5)

add_executable(test_script_time test_script_time.cpp)
target_link_libraries(test_script_time PRIVATE okay::engine)
add_test(NAME script_time COMMAND test_script_time)
add_executable(test_script_vm_aliases test_script_vm_aliases.cpp)
target_link_libraries(test_script_vm_aliases PRIVATE okay::engine)
add_test(NAME script_vm_aliases COMMAND test_script_vm_aliases)

add_executable(test_frame_overlay test_frame_overlay.cpp)
target_link_libraries(test_frame_overlay PRIVATE okay::engine)
add_test(NAME frame_overlay COMMAND test_frame_overlay)

add_executable(test_countdown test_countdown.cpp)
target_link_libraries(test_countdown PRIVATE okay::engine)
add_test(NAME countdown COMMAND test_countdown)

add_executable(test_time_snapshot test_time_snapshot.cpp)
target_link_libraries(test_time_snapshot PRIVATE okay::engine)
add_test(NAME time_snapshot COMMAND test_time_snapshot)

add_executable(test_dev_log test_dev_log.cpp)
target_include_directories(test_dev_log PRIVATE ${CMAKE_SOURCE_DIR}/shared)
target_link_libraries(test_dev_log PRIVATE okay::engine)
add_test(NAME dev_log COMMAND test_dev_log)

add_executable(test_image_write test_image_write.cpp)
target_link_libraries(test_image_write PRIVATE okay::engine)
target_include_directories(test_image_write PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/src)   # OkfDecode.hpp, Render/ZipLite.hpp (one CRC-32 check)
add_test(NAME image_write COMMAND test_image_write)

# Our own image decoder (Core/ImageDecode): PNG / JPEG / BMP / TGA / GIF / HDR / PSD fixtures vs reference pixels
# (tests/data/images), the inflater, and truncated / bit-flipped / absurd input.
add_executable(test_image_decoder test_image_decoder.cpp)
target_compile_definitions(test_image_decoder PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(test_image_decoder PRIVATE okay::engine)
add_test(NAME image_decoder COMMAND test_image_decoder)
set_tests_properties(image_decoder PROPERTIES TIMEOUT 300)

# Our own PNM decoder (P1 to P6; Core/ImageDecode): hand-computed fixtures, rejections, truncations, routing off by default (OKAY_OWN_PNM=1).
add_executable(test_image_pnm test_image_pnm.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageWrite.cpp)
target_include_directories(test_image_pnm PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
add_test(NAME image_pnm COMMAND test_image_pnm)

# Hostile-input + mutation fuzz of the image decoders (lying header fields, PNG with valid CRCs, decompression bombs, memory and time budgets).
# Standalone: only the decoder sources, so it also builds under -fsanitize=address,undefined.
add_executable(test_image_hostile test_image_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageWrite.cpp)
target_include_directories(test_image_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_image_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME image_hostile COMMAND test_image_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(image_hostile PROPERTIES TIMEOUT 600)

# Our own WebP decoder (Core/ImageDecodeWebp, RFC 9649 + RFC 6386): lossless and lossy files made by the test-only
# encoders in webp_test_encoder.hpp, alpha, the extended format, animation, malformed files. Standalone: decoder sources only.
add_executable(test_image_webp test_image_webp.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_image_webp PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
add_test(NAME image_webp COMMAND test_image_webp)
set_tests_properties(image_webp PROPERTIES TIMEOUT 300)

# Our own SVG renderer (Core/ImageDecodeSvg, W3C SVG 1.1 / 2): hand-written documents against worked-out pixels and areas
# (sizing, path grammar, shapes, transforms, fill rules, strokes, gradients, CSS, use, clip paths, entities) and hostile ones.
add_executable(test_image_svg test_image_svg.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_image_svg PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
add_test(NAME image_svg COMMAND test_image_svg)
set_tests_properties(image_svg PROPERTIES TIMEOUT 300)

# shared/FileDialog: our own open / save / folder dialogs (replaced the vendored tinyfiledialogs): path and glob helpers,
# argument lists for zenity / kdialog / osascript (no injection), result parsing, extension enforcing, the built-in browser's
# model and queue, and a run through fake helper programs on PATH. No window.
add_executable(test_file_dialog test_file_dialog.cpp ${PROJECT_SOURCE_DIR}/shared/FileDialog.cpp)
target_compile_features(test_file_dialog PRIVATE cxx_std_17)
target_include_directories(test_file_dialog PRIVATE ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME file_dialog COMMAND test_file_dialog)

# Accessibility settings that change behaviour: reduced motion and flashing, colour filter on a software
# frame, text size layout, and the Settings screen controls that set and save them
add_executable(test_accessibility_wired test_accessibility_wired.cpp)
target_link_libraries(test_accessibility_wired PRIVATE okay::engine)
add_test(NAME accessibility_wired COMMAND test_accessibility_wired)
add_executable(test_accessibility_remaining test_accessibility_remaining.cpp)
target_link_libraries(test_accessibility_remaining PRIVATE okay::engine)
add_test(NAME accessibility_remaining COMMAND test_accessibility_remaining)
add_executable(test_ui_focus test_ui_focus.cpp)
target_link_libraries(test_ui_focus PRIVATE okay::engine)
add_test(NAME ui_focus COMMAND test_ui_focus)
# okay::platform (engine/include/okay/Platform): our own backends (the sdl2 one exists only in the web build).
# platform: registry, timers, audio devices, controllers on the compiled-in backend (no
# display needed; ALSA's null device) + the own evdev mapping.
# platform_window_*: windows, GL clear colour, keyboard / mouse / text / clipboard on a real
# X server (Xvfb) with xdotool injecting the input. They skip (exit 77) without Xvfb / xdotool.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_platform test_platform.cpp)
    target_link_libraries(test_platform PRIVATE okay::platform)
    target_include_directories(test_platform PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
    add_test(NAME platform COMMAND test_platform)
    # OKAY_PLATFORM_BACKEND in the environment picks a backend at run time; one this build lacks (sdl2 on the desktop) is ignored.
    add_test(NAME platform_default_env_own COMMAND test_platform --print-default)
    set_tests_properties(platform_default_env_own PROPERTIES ENVIRONMENT "OKAY_PLATFORM_BACKEND=own" PASS_REGULAR_EXPRESSION "default=own")
    add_test(NAME platform_default_env_sdl2_ignored COMMAND test_platform --print-default)
    set_tests_properties(platform_default_env_sdl2_ignored PROPERTIES ENVIRONMENT "OKAY_PLATFORM_BACKEND=sdl2" PASS_REGULAR_EXPRESSION "default=own")

    # File drops on the own X11 backend (XDND) with a fake drag source on a second X connection, and the URI list parser.
    add_executable(test_platform_xdnd test_platform_xdnd.cpp)
    target_link_libraries(test_platform_xdnd PRIVATE okay::platform)
    target_include_directories(test_platform_xdnd PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
    find_library(OKAY_TEST_X11_LIB X11)
    if(OKAY_TEST_X11_LIB AND EXISTS /usr/include/X11/Xlib.h)
        target_compile_definitions(test_platform_xdnd PRIVATE OKAY_TEST_HAVE_X11)
        target_link_libraries(test_platform_xdnd PRIVATE ${OKAY_TEST_X11_LIB})
    endif()
    add_test(NAME platform_xdnd COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_xdnd>)
    set_tests_properties(platform_xdnd PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    # The programs on shared/OkayUIFrameLoop.hpp (Script Editor, Visual Script, Browser) give their window the OkaySpace icon
    # (shared/AppIcon.hpp), read back through the window's _NET_WM_ICON on a second X connection.
    if(TARGET okay_ui_soft)
        add_executable(test_program_window_icon test_program_window_icon.cpp)
        target_link_libraries(test_program_window_icon PRIVATE okay_ui_soft okay_ui okay::engine)
        target_include_directories(test_program_window_icon PRIVATE ${CMAKE_SOURCE_DIR}/shared)
        if(OKAY_TEST_X11_LIB AND EXISTS /usr/include/X11/Xlib.h)
            target_compile_definitions(test_program_window_icon PRIVATE OKAY_TEST_HAVE_X11)
            target_link_libraries(test_program_window_icon PRIVATE ${OKAY_TEST_X11_LIB})
        endif()
        add_test(NAME program_window_icon COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_program_window_icon>)
        set_tests_properties(program_window_icon PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()

    # The idle wait (Backend::WaitEvents / WakeWait): it ends at once on a mouse move, a key, a window event (from a second X
    # connection) and a finished okay::thr job, and lasts its timeout otherwise. Skips (77) without Xvfb.
    add_executable(test_platform_wait test_platform_wait.cpp)
    target_link_libraries(test_platform_wait PRIVATE okay::platform)
    target_include_directories(test_platform_wait PRIVATE ${CMAKE_SOURCE_DIR}/engine/src ${CMAKE_SOURCE_DIR}/shared)
    if(OKAY_TEST_X11_LIB AND EXISTS /usr/include/X11/Xlib.h)
        target_compile_definitions(test_platform_wait PRIVATE OKAY_TEST_HAVE_X11)
        target_link_libraries(test_platform_wait PRIVATE ${OKAY_TEST_X11_LIB})
    endif()
    find_package(Threads)
    if(Threads_FOUND)
        target_link_libraries(test_platform_wait PRIVATE Threads::Threads)
    endif()
    add_test(NAME platform_wait COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_wait>)
    set_tests_properties(platform_wait PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    # Tray-icon callback protocol model (header only, hand-computed Win32 message values).
    add_executable(test_platform_tray test_platform_tray.cpp)
    target_include_directories(test_platform_tray PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
    add_test(NAME platform_tray COMMAND test_platform_tray)

    # The event queue (push, poll, pump, CharForKey): no display needed.
    add_executable(test_platform_events test_platform_events.cpp)
    target_link_libraries(test_platform_events PRIVATE okay::platform)
    add_test(NAME platform_events COMMAND test_platform_events)
    set_tests_properties(platform_events PROPERTIES TIMEOUT 60)

    # Own BMP writer (the screenshot tools' BMP files): header only, no display needed.
    add_executable(test_bmp_writer test_bmp_writer.cpp)
    target_include_directories(test_bmp_writer PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    add_test(NAME bmp_writer COMMAND test_bmp_writer)
    set_tests_properties(bmp_writer PROPERTIES TIMEOUT 60)

    add_executable(test_platform_window test_platform_window.cpp)
    target_link_libraries(test_platform_window PRIVATE okay::platform okay::input)   # okay::input: PlatformKeys.hpp includes okay/Input/Input.hpp (header use only)
    target_include_directories(test_platform_window PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
    foreach(_okay_pb own)
        add_test(NAME platform_window_${_okay_pb}
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_window> ${_okay_pb})
        set_tests_properties(platform_window_${_okay_pb} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endforeach()

    # Displays through the seam (shared/PlatformDisplays.cpp, which replaced shared/SdlDisplays.cpp): pure checks, then the own
    # X11 RandR list on an Xvfb server.
    add_executable(test_platform_displays test_platform_displays.cpp ${CMAKE_SOURCE_DIR}/shared/PlatformDisplays.cpp)
    target_link_libraries(test_platform_displays PRIVATE okay::engine)
    target_include_directories(test_platform_displays PRIVATE ${CMAKE_SOURCE_DIR}/engine/src ${CMAKE_SOURCE_DIR}/shared)
    add_test(NAME platform_displays COMMAND test_platform_displays)
    add_test(NAME platform_displays_xvfb COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_displays> xvfb)
    set_tests_properties(platform_displays_xvfb PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    # Ending through std::exit while globals still own windows (the editor's g_glWin): the backends are destroyed first, the
    # windows must then let go without calling them. Must end with 0 (the editor crashed with 139 on OKAY_UI_QUIT runs).
    add_executable(test_platform_exit test_platform_exit.cpp)
    target_link_libraries(test_platform_exit PRIVATE okay::platform)
    foreach(_okay_pb own)
        add_test(NAME platform_exit_${_okay_pb}
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_exit> ${_okay_pb})
        set_tests_properties(platform_exit_${_okay_pb} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endforeach()
endif()

# The software okay::platform::Painter (okayui/soft) on a real own-backend window under Xvfb: what it draws is what
# the X server holds. Own code, not ready, off by default; the test only checks it.
if(NOT WIN32 AND NOT EMSCRIPTEN AND TARGET okay_ui_soft AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(test_platform_painter_window test_platform_painter_window.cpp)
    target_link_libraries(test_platform_painter_window PRIVATE okay_ui_soft)
    target_include_directories(test_platform_painter_window PRIVATE ${CMAKE_SOURCE_DIR}/engine/src)
    add_test(NAME platform_painter_window
             COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_platform_painter_window>)
    set_tests_properties(platform_painter_window PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    # The OpenGL painter (engine/src/Platform/GLPainter.cpp) on an own-backend GL window against the software painter. Own code, off by default.
    add_executable(test_gl_painter test_gl_painter.cpp)
    target_link_libraries(test_gl_painter PRIVATE okay_ui_soft)
    add_test(NAME gl_painter COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_gl_painter>)
    set_tests_properties(gl_painter PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()

# The controller -> Input bridge (Input/PlatformGamepad.hpp) with a fake okay::platform::Gamepad.
add_executable(test_platform_gamepad test_platform_gamepad.cpp)
target_link_libraries(test_platform_gamepad PRIVATE okay::engine)
add_test(NAME platform_gamepad COMMAND test_platform_gamepad)
# OkayInput stage 2, the device model (docs/engine/input_plan.md): the Windows XInput <-> Raw Input pairing (pure), the id
# table, evdev ids through the pipe harness (Linux), hot-plug with fake pads, the active device, prompt glyphs, the Controllers page model.
add_executable(test_device_model test_device_model.cpp)
target_link_libraries(test_device_model PRIVATE okay::engine)
target_include_directories(test_device_model PRIVATE ${CMAKE_SOURCE_DIR}/engine/src/Platform)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(test_device_model PRIVATE OKAY_TEST_EVDEV)
endif()
add_test(NAME device_model COMMAND test_device_model)
# OkayInput stage 3 (docs/engine/input_plan.md section 13.2): controller capture and replay (.okaypadcap), a replay that
# matches the live run frame for frame, and the remapping profiles (.okayremap) applied before Input. Fake pads only.
add_executable(test_pad_capture test_pad_capture.cpp)
target_link_libraries(test_pad_capture PRIVATE okay::engine)
add_test(NAME pad_capture COMMAND test_pad_capture)
add_executable(test_input_replay_determinism test_input_replay_determinism.cpp)
target_link_libraries(test_input_replay_determinism PRIVATE okay::engine)
add_test(NAME input_replay_determinism COMMAND test_input_replay_determinism)
add_executable(test_pad_remap test_pad_remap.cpp)
target_link_libraries(test_pad_remap PRIVATE okay::engine)
add_test(NAME pad_remap COMMAND test_pad_remap)
# OkayInput stage 5: a pad sends the game's own keys and mouse (layers too), and the remapping editor's model.
add_executable(test_pad_to_keys test_pad_to_keys.cpp)
target_link_libraries(test_pad_to_keys PRIVATE okay::engine)
add_test(NAME pad_to_keys COMMAND test_pad_to_keys)
add_executable(test_pad_remap_editor test_pad_remap_editor.cpp)
target_link_libraries(test_pad_remap_editor PRIVATE okay::engine)
add_test(NAME pad_remap_editor COMMAND test_pad_remap_editor)
# The Controllers page (shared/ControllersPageUI.hpp) drawn headless with OkayUI over fake pads, worked with gamepad navigation.
if(TARGET okay_ui_render)
    add_executable(test_controllers_page_ui test_controllers_page_ui.cpp)
    target_include_directories(test_controllers_page_ui BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)
    target_include_directories(test_controllers_page_ui PRIVATE ${CMAKE_SOURCE_DIR}/okayui/tests ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(test_controllers_page_ui PRIVATE okay_ui_render okay::engine)
    add_test(NAME controllers_page_ui COMMAND test_controllers_page_ui)
endif()

# Pure tests for the Windows audio helpers (WASAPI formats, buffer maths, byte queue, pump decisions) and the
# Win32 scan code table. They need no Windows, so they run everywhere the Windows code is checked from.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_platform_audio_pump test_platform_audio_pump.cpp)
    target_include_directories(test_platform_audio_pump PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/engine/src/Platform)
    target_compile_features(test_platform_audio_pump PRIVATE cxx_std_17)
    add_test(NAME platform_audio_pump COMMAND test_platform_audio_pump)
    add_executable(test_platform_bmp_writer test_platform_bmp_writer.cpp)
    target_include_directories(test_platform_bmp_writer PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    target_compile_features(test_platform_bmp_writer PRIVATE cxx_std_17)
    add_test(NAME platform_bmp_writer COMMAND test_platform_bmp_writer)
    add_executable(test_platform_win32_pure test_platform_win32_pure.cpp)
    target_include_directories(test_platform_win32_pure PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/engine/src/Platform)
    target_compile_features(test_platform_win32_pure PRIVATE cxx_std_17)
    add_test(NAME platform_win32_pure COMMAND test_platform_win32_pure)
    # The web backend's decisions with no browser (engine/src/Platform/WebInput.hpp): DOM key codes, which keys the page must
    # not act on, wheel units, the Gamepad API's standard layout, the canvas's device pixels, the learned keyboard layout.
    add_executable(test_platform_web_pure test_platform_web_pure.cpp)
    target_include_directories(test_platform_web_pure PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/engine/src/Platform)
    target_compile_features(test_platform_web_pure PRIVATE cxx_std_17)
    add_test(NAME platform_web_pure COMMAND test_platform_web_pure)
    add_executable(test_platform_selftest_logic test_platform_selftest_logic.cpp)
    target_include_directories(test_platform_selftest_logic PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${CMAKE_SOURCE_DIR}/tools/platform_selftest)
    target_compile_features(test_platform_selftest_logic PRIVATE cxx_std_17)
    add_test(NAME platform_selftest_logic COMMAND test_platform_selftest_logic)
    # OKAY_OWN_PLATFORM=1 is a short way to say OKAY_PLATFORM_BACKEND=own.
    add_test(NAME platform_default_env_own_short COMMAND test_platform --print-default)
    set_tests_properties(platform_default_env_own_short PROPERTIES
        ENVIRONMENT "OKAY_OWN_PLATFORM=1" PASS_REGULAR_EXPRESSION "default=own")
    # The selftest program itself, headless under Xvfb (only when it is built: -DOKAY_BUILD_PLATFORM_SELFTEST=ON).
    # Not in a Windows build: there it runs as its own step of .github/workflows/windows-tests.yml (`--ci`), on
    # the runner's real desktop, with its report in the job summary.
    if(TARGET okay-platform-selftest AND NOT WIN32)
        add_test(NAME platform_selftest_auto
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:okay-platform-selftest> --auto)
        set_tests_properties(platform_selftest_auto PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
                             ENVIRONMENT "OKAY_ALSA_DEVICE=null")   # a machine without a sound card still has ALSA's null device
        # The --ci mode the Windows workflow uses, here with no sound device at all: audio is NOT TESTED, not FAIL,
        # and the event pump check (pushed event, resize through the X server) must pass.
        add_test(NAME platform_selftest_ci
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:okay-platform-selftest> --ci)
        set_tests_properties(platform_selftest_ci PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
                             ENVIRONMENT "OKAY_ALSA_DEVICE=okay-no-such-device"
                             PASS_REGULAR_EXPRESSION "\\[PASS\\] event pump.*RESULT: nothing failed")
    endif()
endif()

# Safety nets for library code that previously had no test naming it.
add_executable(test_lightmap test_lightmap.cpp)
target_link_libraries(test_lightmap PRIVATE okay::engine)
add_test(NAME lightmap COMMAND test_lightmap)

add_executable(test_ui_touch_scroll test_ui_touch_scroll.cpp)
target_link_libraries(test_ui_touch_scroll PRIVATE okay::engine)
add_test(NAME ui_touch_scroll COMMAND test_ui_touch_scroll)

add_executable(test_item_presentation test_item_presentation.cpp)
target_link_libraries(test_item_presentation PRIVATE okay::engine)
add_test(NAME item_presentation COMMAND test_item_presentation)

add_executable(test_loading_screen_layout test_loading_screen_layout.cpp)
target_link_libraries(test_loading_screen_layout PRIVATE okay::engine)
add_test(NAME loading_screen_layout COMMAND test_loading_screen_layout)

add_executable(test_death_lock test_death_lock.cpp)
target_link_libraries(test_death_lock PRIVATE okay::engine)
add_test(NAME death_lock COMMAND test_death_lock)
# okay::crypto (our own, UNREVIEWED crypto primitives; docs/platform/crypto.md): RFC known-answer vectors,
# tamper tests, edge cases. tests/crypto_rfc_vectors.hpp is extracted from the RFC text.
add_executable(test_crypto test_crypto.cpp)
target_link_libraries(test_crypto PRIVATE okay::crypto)
add_test(NAME crypto COMMAND test_crypto)

# The embedded fonts in our own OKF1 container (shared/OkfDecode.hpp): decoded bytes must equal the original TrueType files
# (pinned by size and SHA-256 in assets/fonts/embedded_fonts.sha256), the decoder's every token form and damaged input.
# EmbeddedFont.cpp is compiled in directly, so this needs only okay::crypto (for SHA-256), not the engine.
add_executable(test_embedded_font test_embedded_font.cpp ${CMAKE_SOURCE_DIR}/engine/src/Graphics/EmbeddedFont.cpp)
target_link_libraries(test_embedded_font PRIVATE okay::crypto)
target_include_directories(test_embedded_font PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_embedded_font PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME embedded_font COMMAND test_embedded_font)
add_test(NAME embedded_font_generator COMMAND python3 ${PROJECT_SOURCE_DIR}/scripts/gen_embedded_fonts.py --check)

# The internal arithmetic: the 51-bit and the portable 16-bit field against each other, the Barrett scalar
# reduction against a bit-by-bit reference (includes engine/src/Crypto headers; needs __int128).
add_executable(test_crypto_field test_crypto_field.cpp)
target_include_directories(test_crypto_field PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME crypto_field COMMAND test_crypto_field)
# The whole primitive test again with the portable 16-bit field forced on (what MSVC and WebAssembly use),
# so the fallback cannot rot: the same sources compiled with OKAY_CRYPTO_FE16.
add_executable(test_crypto_fe16 test_crypto.cpp
    ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Util.cpp ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Random.cpp
    ${CMAKE_SOURCE_DIR}/engine/src/Crypto/ChaCha20.cpp ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Poly1305.cpp
    ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Aead.cpp ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Blake2b.cpp
    ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Sha512.cpp
    ${CMAKE_SOURCE_DIR}/engine/src/Crypto/X25519.cpp ${CMAKE_SOURCE_DIR}/engine/src/Crypto/Ed25519.cpp)
target_include_directories(test_crypto_fe16 PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_crypto_fe16 PRIVATE OKAY_CRYPTO_FE16)
if(WIN32)
    target_link_libraries(test_crypto_fe16 PRIVATE bcrypt)
endif()
add_test(NAME crypto_fe16 COMMAND test_crypto_fe16)

# Constant-time audit 1 of 2: valgrind marks every secret undefined and reports any branch or address that
# depends on one (docs/platform/crypto_review_package.md section 4). Built only when the valgrind headers exist; the
# ctest runs it under valgrind and is skipped when valgrind itself is missing.
find_path(OKAY_VALGRIND_INCLUDE valgrind/memcheck.h)
find_program(OKAY_VALGRIND valgrind)
if(OKAY_VALGRIND_INCLUDE AND NOT WIN32)
    set(_okay_ct_srcs "")
    foreach(_f IN ITEMS Util Random ChaCha20 Poly1305 Aead Blake2b Sha512 X25519 Ed25519)
        list(APPEND _okay_ct_srcs ${CMAKE_SOURCE_DIR}/engine/src/Crypto/${_f}.cpp)
    endforeach()
    add_executable(crypto_ct_valgrind crypto_ct_valgrind.cpp ${_okay_ct_srcs})
    target_include_directories(crypto_ct_valgrind PRIVATE ${CMAKE_SOURCE_DIR}/engine/include ${OKAY_VALGRIND_INCLUDE})
    target_compile_definitions(crypto_ct_valgrind PRIVATE OKAY_CRYPTO_CTGRIND)
    target_compile_options(crypto_ct_valgrind PRIVATE -g)
    if(OKAY_VALGRIND)
        add_test(NAME crypto_ct_valgrind COMMAND ${OKAY_VALGRIND} -q $<TARGET_FILE:crypto_ct_valgrind>)
    endif()
endif()

# Fuzz target. Default: a built-in mutator drives it for a few hundred iterations (a quick
# smoke test; run `fuzz_crypto_smoke 100000` under -DOKAY_SANITIZE=address,undefined for more, or
# scripts/crypto_fuzz_sanitized.sh).
# -DOKAY_CRYPTO_LIBFUZZER=ON (clang) builds the real libFuzzer binaries `fuzz_crypto` and `fuzz_net_crypto` instead.
option(OKAY_CRYPTO_LIBFUZZER "Build the okay::crypto libFuzzer target (clang -fsanitize=fuzzer)" OFF)
if(OKAY_CRYPTO_LIBFUZZER)
    add_executable(fuzz_crypto fuzz_crypto.cpp)
    target_link_libraries(fuzz_crypto PRIVATE okay::crypto)
    target_compile_definitions(fuzz_crypto PRIVATE OKAY_CRYPTO_LIBFUZZER)
    target_compile_options(fuzz_crypto PRIVATE -fsanitize=fuzzer-no-link,address,undefined)
    target_link_options(fuzz_crypto PRIVATE -fsanitize=fuzzer,address,undefined)
else()
    add_executable(fuzz_crypto_smoke fuzz_crypto.cpp)
    target_link_libraries(fuzz_crypto_smoke PRIVATE okay::crypto)
    add_test(NAME crypto_fuzz_smoke COMMAND fuzz_crypto_smoke 300)
endif()
# Fuzz target for what parses attacker bytes around the primitives: key exchange, sealed-message open and the replay
# window, session tickets, mutated valid signatures and AEAD messages (fuzz_net_crypto.cpp). Compiled against okay::crypto
# alone (SessionTicket.cpp and the header-only SecureChannel are built in), so it needs neither libsodium nor the engine.
set(_okay_fuzznet_defs OKAY_OWN_CRYPTO OKAY_NET_CRYPTO)
if(OKAY_CRYPTO_LIBFUZZER)
    add_executable(fuzz_net_crypto fuzz_net_crypto.cpp ${CMAKE_SOURCE_DIR}/engine/src/Net/SessionTicket.cpp)
    target_link_libraries(fuzz_net_crypto PRIVATE okay::crypto)
    target_compile_definitions(fuzz_net_crypto PRIVATE OKAY_CRYPTO_LIBFUZZER ${_okay_fuzznet_defs})
    target_compile_options(fuzz_net_crypto PRIVATE -fsanitize=fuzzer-no-link,address,undefined)
    target_link_options(fuzz_net_crypto PRIVATE -fsanitize=fuzzer,address,undefined)
else()
    add_executable(fuzz_net_crypto_smoke fuzz_net_crypto.cpp ${CMAKE_SOURCE_DIR}/engine/src/Net/SessionTicket.cpp)
    target_link_libraries(fuzz_net_crypto_smoke PRIVATE okay::crypto)
    target_compile_definitions(fuzz_net_crypto_smoke PRIVATE ${_okay_fuzznet_defs})
    add_test(NAME crypto_fuzz_net_smoke COMMAND fuzz_net_crypto_smoke 300)
endif()

# Project Wycheproof vectors (Apache-2.0, copied unmodified into tests/wycheproof/): every X25519, Ed25519, ChaCha20-Poly1305,
# XChaCha20-Poly1305, HMAC (built on our SHA-2), HKDF and ChaCha20 counter vector. OKAY_WYCHEPROOF_DIR points the test at another
# copy (e.g. a fresh clone's testvectors_v1/). With libsodium installed (found below) every X25519 and Ed25519 vector is also
# compared with it.
add_executable(test_crypto_wycheproof test_crypto_wycheproof.cpp)
target_link_libraries(test_crypto_wycheproof PRIVATE okay::crypto)
target_compile_definitions(test_crypto_wycheproof PRIVATE OKAY_WYCHEPROOF_DEFAULT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/wycheproof")
add_test(NAME crypto_wycheproof COMMAND test_crypto_wycheproof)

# Cross-checks against other implementations (both directions, thousands of random cases).
# 1) libsodium, in process (only when it is installed; independent of OKAY_USE_SODIUM / OKAY_OWN_CRYPTO).
find_package(PkgConfig QUIET)
set(_okay_xc_sodium FALSE)
if(PkgConfig_FOUND AND NOT CMAKE_CROSSCOMPILING)   # (a cross build would find the HOST's libsodium)
    pkg_check_modules(OKAY_XC_SODIUM QUIET libsodium)
    if(OKAY_XC_SODIUM_FOUND)
        set(_okay_xc_sodium TRUE)
    endif()
endif()
if(_okay_xc_sodium)
    target_link_libraries(test_crypto_wycheproof PRIVATE ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(test_crypto_wycheproof SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    target_compile_definitions(test_crypto_wycheproof PRIVATE OKAY_WY_SODIUM)
    add_executable(test_crypto_sodium_xcheck test_crypto_sodium_xcheck.cpp)
    target_link_libraries(test_crypto_sodium_xcheck PRIVATE okay::crypto ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(test_crypto_sodium_xcheck SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    add_test(NAME crypto_sodium_xcheck COMMAND test_crypto_sodium_xcheck)
    # The large differential test (against libsodium; structured edge-case inputs). The ctest is a smoke run;
    # `OKAY_DIFF_N=1000000 build/tests/crypto_difftest` is the ten-minute run (see docs/platform/crypto_review_package.md).
    add_executable(crypto_difftest crypto_difftest.cpp)
    target_link_libraries(crypto_difftest PRIVATE okay::crypto ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(crypto_difftest SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    add_test(NAME crypto_difftest_smoke COMMAND crypto_difftest 1500)
endif()
# 2) Python `cryptography` (OpenSSL) and hashlib, through a line-protocol front end to our code.
add_executable(crypto_xcheck_tool crypto_xcheck_tool.cpp)
target_link_libraries(crypto_xcheck_tool PRIVATE okay::crypto)
set(_okay_xc_python "")
foreach(_py IN ITEMS python3 /usr/bin/python3 python)
    if(NOT _okay_xc_python)
        execute_process(COMMAND ${_py} -c "from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305; from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey"
                        RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
        if(_rc EQUAL 0)
            set(_okay_xc_python ${_py})
        endif()
    endif()
endforeach()
if(_okay_xc_python)
    add_test(NAME crypto_python_xcheck
             COMMAND ${_okay_xc_python} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/crypto_xcheck.py $<TARGET_FILE:crypto_xcheck_tool> 1500)
else()
    message(STATUS "OkaySpace tests: python 'cryptography' not found; crypto_python_xcheck skipped")
endif()

# Benchmark (not a test): microseconds per operation, next to libsodium when it is installed.
add_executable(bench_crypto bench_crypto.cpp)
target_link_libraries(bench_crypto PRIVATE okay::crypto)
if(_okay_xc_sodium)
    target_link_libraries(bench_crypto PRIVATE ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(bench_crypto SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    target_compile_definitions(bench_crypto PRIVATE OKAY_BENCH_SODIUM)
endif()

# Constant-time audit 2 of 2: a fixed-versus-random statistical timing test. NOT run by ctest at full length (it needs
# a quiet machine and millions of measurements); the ctest is a short smoke run that only checks that the
# harness runs. See the header of crypto_timing.cpp and docs/platform/crypto_review_package.md section 4.
add_executable(crypto_timing crypto_timing.cpp)
target_link_libraries(crypto_timing PRIVATE okay::crypto)
add_test(NAME crypto_timing_smoke COMMAND crypto_timing 300 X25519Base)
if(_okay_xc_sodium)   # reference rows: libsodium under the same harness, to tell CPU/measurement effects from ours
    target_link_libraries(crypto_timing PRIVATE ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(crypto_timing SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    target_compile_definitions(crypto_timing PRIVATE OKAY_TIMING_SODIUM)
endif()

# The existing SecureChannel test, compiled once per backend IN THE SAME BUILD (tests/test_net_crypto_*.cpp
# rename the class so the two copies never meet at link time). With -DOKAY_OWN_CRYPTO=ON the engine's
# own net code (net_*, net_auth, dedicated_server, ...) runs on okay::crypto as well.
add_executable(test_net_crypto_own test_net_crypto_own.cpp)
target_link_libraries(test_net_crypto_own PRIVATE okay::crypto)
add_test(NAME net_crypto_own COMMAND test_net_crypto_own)
if(_okay_xc_sodium)
    add_executable(test_net_crypto_sodium test_net_crypto_sodium.cpp)
    target_link_libraries(test_net_crypto_sodium PRIVATE okay::crypto ${OKAY_XC_SODIUM_LIBRARIES})
    target_include_directories(test_net_crypto_sodium SYSTEM PRIVATE ${OKAY_XC_SODIUM_INCLUDE_DIRS})
    add_test(NAME net_crypto_sodium COMMAND test_net_crypto_sodium)
endif()

# Our own model readers (OBJ+MTL, STL, PLY) + the import seam: fixtures in tests/data/models,
# malformed input, a fuzz sweep, the backend switch, and fixed counts for the files once compared with Assimp.
add_executable(test_model_readers test_model_readers.cpp)
target_link_libraries(test_model_readers PRIVATE okay::engine)
target_compile_definitions(test_model_readers PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(_okay_all_readers_on)
    target_compile_definitions(test_model_readers PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME model_readers COMMAND test_model_readers WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(model_readers PROPERTIES TIMEOUT 300)
add_executable(test_collada_reader test_collada_reader.cpp)
target_link_libraries(test_collada_reader PRIVATE okay::engine)
target_compile_definitions(test_collada_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME collada_reader COMMAND test_collada_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

add_executable(test_model_readers_fuzz test_model_readers_fuzz.cpp)
target_link_libraries(test_model_readers_fuzz PRIVATE okay::engine)
target_compile_definitions(test_model_readers_fuzz PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME model_readers_fuzz COMMAND test_model_readers_fuzz WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(model_readers_fuzz PROPERTIES TIMEOUT 300)

# "Download my data" / "Delete my account": client request building, confirmation
# gating, export assembly, error mapping (engine/include/okay/Platform/Account/AccountData.hpp).
add_executable(test_account_data test_account_data.cpp)
target_compile_features(test_account_data PRIVATE cxx_std_17)
target_include_directories(test_account_data PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME account_data COMMAND test_account_data)

# The delete-account Edge Function's logic against a fake client (needs Node 22+;
# skipped without it). Same file also runs under Deno.
find_program(OKAY_NODE node)
if(OKAY_NODE)
    add_test(NAME delete_account_function
             COMMAND ${OKAY_NODE} --experimental-strip-types --test
                     ${CMAKE_SOURCE_DIR}/supabase/functions/delete-account/delete_account_test.ts)
    # OkayGateway (supabase/functions/okay-gateway): every route group's checks, keys, signing, limits, validation, against a fake
    add_test(NAME okay_gateway_function
             COMMAND ${OKAY_NODE} --experimental-strip-types --test
                     ${CMAKE_SOURCE_DIR}/supabase/functions/okay-gateway/gateway_test.ts)
endif()

# Our own FBX reader (okay::fbx): fixtures from scripts/gen_fbx_fixtures.py, checked against hand-computed values and the importer output
# recorded when ufbx and ours last agreed (tests/assets/fbx/expected_import.txt, tests/data/fbx_corpus_expected.txt)
add_executable(test_fbx_reader test_fbx_reader.cpp)
target_link_libraries(test_fbx_reader PRIVATE okay::engine)
target_compile_definitions(test_fbx_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME fbx_reader COMMAND test_fbx_reader)

# FBX is read only by our own reader: no ufbx in the build, and every .fbx of the corpora (tests/, examples/, assets/ and, with
# OKAY_MODEL_CORPUS, the Assimp test folder) is read by okay::fbx.
add_executable(test_fbx_route test_fbx_route.cpp)
target_link_libraries(test_fbx_route PRIVATE okay::engine)
target_compile_definitions(test_fbx_route PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME fbx_route COMMAND test_fbx_route)

# Model naming conventions at import (*_COL colliders, *_LOD<n> sets, markers) and textures found by name in sibling
# Textures folders, on copies of OpenWar models (tests/assets/fbx/openwar) and, when pulled, the Git LFS set in OpenWarModels/.
add_executable(test_model_conventions test_model_conventions.cpp)
target_link_libraries(test_model_conventions PRIVATE okay::engine)
target_compile_definitions(test_model_conventions PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME model_conventions COMMAND test_model_conventions)

# Hostile FBX files through the importer (our reader): deep node chains, animation counts, the whole-file bake budget.
add_executable(test_fbx_import_limits test_fbx_import_limits.cpp)
target_link_libraries(test_fbx_import_limits PRIVATE okay::engine)
add_test(NAME fbx_import_limits COMMAND test_fbx_import_limits)

# Hostile-input tests for okay::fbx. Standalone (no engine library) so it can run under sanitizers:
#   cmake -DOKAY_SANITIZE=address,undefined ...   (CI's sanitizer job), OKAY_FBX_FUZZ_ITERS=20000 for a longer fuzz.
add_executable(test_fbx_hostile test_fbx_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxScene.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxSceneClips.cpp)
target_include_directories(test_fbx_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_fbx_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME fbx_hostile COMMAND test_fbx_hostile)
# The animation keys our FBX reader makes at the file's own key times, against the curves (a 240 Hz bake), the old 30 Hz
# clip and the file's key times; fixtures, plus the real files when OKAY_MODEL_CORPUS is set. Standalone, for sanitizers.
# docs/content/model_readers.md (FBX part), "Animation keys".
add_executable(test_fbx_file_keys test_fbx_file_keys.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxScene.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxSceneClips.cpp)
target_include_directories(test_fbx_file_keys PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_fbx_file_keys PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME fbx_file_keys COMMAND test_fbx_file_keys)
# The output-preserving fast paths of our FBX reader against the plain code they replaced, bit for bit, on random
# inputs (white-box: compiles FbxScene.cpp and FbxReader.cpp itself, no engine library). docs/content/model_readers.md (FBX part).
add_executable(test_fbx_exact test_fbx_exact.cpp test_fbx_exact_numbers.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxSceneClips.cpp)
target_include_directories(test_fbx_exact PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render)
add_test(NAME fbx_exact COMMAND test_fbx_exact)
# The FBX node transform rules real files rely on (Model property templates, RotationActive /
# RotationSpaceForLimitOnly, InheritType RrSs and Rrs) and a bone idle clip with a PreRotation and a take offset, on small
# ASCII files the test writes in memory, against hand-worked values. White-box like test_fbx_exact. docs/content/model_readers.md (FBX part).
add_executable(test_fbx_transform_rules test_fbx_transform_rules.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/FbxSceneClips.cpp)
target_include_directories(test_fbx_transform_rules PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render)
add_test(NAME fbx_transform_rules COMMAND test_fbx_transform_rules)
# The exact decimal-to-double conversion used for ASCII numbers (engine/src/Render/DecimalToDouble.hpp) against strtod,
# bit for bit, and its 5^q table re-derived with big integers. Standalone (header only). OKAY_DECIMAL_ITERS=100000000 for
# the full run (docs/content/model_readers.md (FBX part), "Exact ASCII numbers").
add_executable(test_decimal_to_double test_decimal_to_double.cpp)
add_test(NAME decimal_to_double COMMAND test_decimal_to_double)
set_tests_properties(decimal_to_double PROPERTIES TIMEOUT 300)
# C-style numbers read by our own code, the same on every platform (engine/include/okay/Core/NumberParse.hpp: strtod,
# strtof, strtol, strtoull, atoi, atof rules): hand-worked bits and, on glibc, random texts against the C library.
add_executable(test_number_parse test_number_parse.cpp)
target_include_directories(test_number_parse PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
add_test(NAME number_parse COMMAND test_number_parse)
# Not a test: speed and peak heap of our FBX reader and import (docs/content/model_readers.md (FBX part), "Speed and memory").
# Built, never run by ctest. Synthetic large inputs: python3 scripts/gen_fbx_bench.py <dir>.
add_executable(bench_fbx_reader bench_fbx_reader.cpp)
target_link_libraries(bench_fbx_reader PRIVATE okay::engine)
target_compile_definitions(bench_fbx_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# The editor's layout maths (editor/EditorLayoutMath.hpp, UI-library free): overlay anchoring, label placement and crowd fading, Inspector density, toolbar planning, maximize bookkeeping, view preferences.
add_executable(test_editor_layout test_editor_layout.cpp)
target_include_directories(test_editor_layout PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/okayui/include)   # okay/UI/OkayUITabFit.hpp: header only
add_test(NAME editor_layout COMMAND test_editor_layout)
# The Scene view's light and camera gizmos (editor/SceneGizmos.hpp, header only, no UI library): camera frustum and
# orthographic box, the far-plane cap, spot cone radii, the sphere outline, handle placement, handle drags to clamped
# values, camera fields from a dragged lens, icon size and icon picking (feature map 15.3.14).
add_executable(test_scene_gizmos test_scene_gizmos.cpp)
target_include_directories(test_scene_gizmos PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME scene_gizmos COMMAND test_scene_gizmos)
# The Game view's device emulator model (editor/DeviceEmulatorModel.hpp, no UI library): the device table and safe areas in all four
# orientations, screen placement and mouse-to-touch mapping, touch emulation with a second finger, rotation, the on-screen keyboard,
# the motion sensor, conditions, multi-device layout, screenshots, settings with the old keys, and the Screen API values; and the
# Simulator window's model: performance caps and throttle, touch in every turn and zoom, sensors, location, network timing, the
# app lifecycle events, custom devices, the AVI recording file, and the engine's device status queue (okay/Core/DeviceStatus.hpp).
# Since the Mobile layer (2026-11-30) the model also calls okay::mobile and okay::hw (the permission prompt text, the device's hardware facts and tier), so it links the engine.
add_executable(test_device_emulator test_device_emulator.cpp ${CMAKE_SOURCE_DIR}/editor/DeviceEmulatorModel.cpp)
target_link_libraries(test_device_emulator PRIVATE okay::engine)
target_include_directories(test_device_emulator PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_device_emulator PRIVATE cxx_std_17)
add_test(NAME device_emulator COMMAND test_device_emulator)
add_executable(test_launcher_nav_layout test_launcher_nav_layout.cpp)
target_include_directories(test_launcher_nav_layout PRIVATE ${CMAKE_SOURCE_DIR}/launcher)
add_test(NAME launcher_nav_layout COMMAND test_launcher_nav_layout)
# The launcher's page layouts (launcher/PageLayout.hpp): Marketplace, Community and Notifications at three window sizes and
# UI scale 1.0 / 1.5, with the launcher's own font as OkayUI draws it (the launcher is OkayUI only), else a stand-in width.
add_executable(test_launcher_page_layout test_launcher_page_layout.cpp)
target_include_directories(test_launcher_page_layout PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)   # engine/include: shared/EmbeddedFonts.hpp reads okay/Core/Base64.hpp
target_compile_features(test_launcher_page_layout PRIVATE cxx_std_17)
if(TARGET okay_ui)
    target_include_directories(test_launcher_page_layout BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)   # "imgui.h" is OkayUI's, as in the launcher
    target_link_libraries(test_launcher_page_layout PRIVATE okay_ui)
    target_compile_definitions(test_launcher_page_layout PRIVATE OKAY_LAYOUT_REAL_FONT=1)
endif()
add_test(NAME launcher_page_layout COMMAND test_launcher_page_layout)
# OkayConsole's home screen (console/src/Home.hpp): focus, sections, A / B / Start / Y / X / View, the Settings page, and the layout
# at 1280 x 720, 1920 x 1080 and 3840 x 2160 (UI scale 1 and 1.5, text size 1 and 1.3). The model only: std, no ImGui.
add_executable(test_okayconsole_home test_okayconsole_home.cpp)
target_include_directories(test_okayconsole_home PRIVATE ${CMAKE_SOURCE_DIR}/console/src ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_okayconsole_home PRIVATE cxx_std_17)
add_test(NAME okayconsole_home COMMAND test_okayconsole_home)
# The game library the launcher and OkayConsole share (shared/GameLibrary.cpp): scanning, export info, the history's launcher.cfg
# keys, playtime and the library list, on a temporary folder.
if(TARGET okay::engine)
    add_executable(test_game_library test_game_library.cpp ${CMAKE_SOURCE_DIR}/shared/GameLibrary.cpp ${CMAKE_SOURCE_DIR}/shared/ChatSeen.cpp ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp)
    target_include_directories(test_game_library PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_game_library PRIVATE okay::engine)
    target_compile_features(test_game_library PRIVATE cxx_std_17)
    add_test(NAME game_library COMMAND test_game_library)
endif()
# The launcher's themes (shared/OkayTheme.hpp): text contrast in every theme, the themes differ, and no hard-coded colour in
# launcher/ (it reads the sources). Needs only imgui.h: OkayUI's, as in the launcher.
if(TARGET okay_ui)
    add_executable(test_launcher_theme test_launcher_theme.cpp)
    target_include_directories(test_launcher_theme BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)
    target_include_directories(test_launcher_theme PRIVATE ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(test_launcher_theme PRIVATE okay_ui)   # (the palettes come from OkayUI's designs, okay/UI/OkayUIDesign.hpp)
    target_compile_definitions(test_launcher_theme PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_compile_features(test_launcher_theme PRIVATE cxx_std_17)
    add_test(NAME launcher_theme COMMAND test_launcher_theme)
endif()
# The launcher's drawing kit: forgetting a picture forgets every size copy of it (launcher/PictureCache.hpp), and the icon pen draws an
# outline of any length (launcher/IconPen.hpp). Draws headless through OkayUI.
if(TARGET okay_ui)
    add_executable(test_launcher_draw_kit test_launcher_draw_kit.cpp)
    target_include_directories(test_launcher_draw_kit BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/okayui/probe)
    target_include_directories(test_launcher_draw_kit PRIVATE ${CMAKE_SOURCE_DIR}/launcher)
    target_link_libraries(test_launcher_draw_kit PRIVATE okay_ui)
    target_compile_features(test_launcher_draw_kit PRIVATE cxx_std_17)
    add_test(NAME launcher_draw_kit COMMAND test_launcher_draw_kit)
endif()
# The launcher's sign-in gate and welcome screen rules (launcher/SignInGate.hpp, launcher/AuthForm.hpp). Std only.
add_executable(test_signin_gate test_signin_gate.cpp)
target_include_directories(test_signin_gate PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_signin_gate PRIVATE cxx_std_17)
add_test(NAME signin_gate COMMAND test_signin_gate)
# The name shown to other people is never an email address (okay::account::PublicName, used by every platform client).
add_executable(test_public_name test_public_name.cpp)
target_include_directories(test_public_name PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_public_name PRIVATE cxx_std_17)
add_test(NAME public_name COMMAND test_public_name)
# The launcher's Software Update dialog as a view of the updater's state (launcher/UpdateView.hpp). Std only.
add_executable(test_update_view test_update_view.cpp)
target_include_directories(test_update_view PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_update_view PRIVATE cxx_std_17)
add_test(NAME update_view COMMAND test_update_view)

# The editor's frame-time maths (editor/EditorPerf.hpp, UI-library free): section breakdown, history numbers, idle throttle, viewport scale, performance mode.
# The editor's hang watchdog (editor/HangWatchdog.*): the rules on a fake clock, and the real thread reporting a fake main loop that stops.
# Not built for Windows: the fake main loop sleeps with <thread> (CLAUDE.md 21a); the watchdog itself is checked there by the editor build.
if(NOT WIN32)
    add_executable(test_hang_watchdog test_hang_watchdog.cpp ${CMAKE_SOURCE_DIR}/editor/HangWatchdog.cpp)
    target_include_directories(test_hang_watchdog PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
    target_link_libraries(test_hang_watchdog PRIVATE okay::engine)
    add_test(NAME hang_watchdog COMMAND test_hang_watchdog)
endif()

add_executable(test_editor_perf test_editor_perf.cpp)
target_include_directories(test_editor_perf PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_editor_perf PRIVATE okay::engine)
add_test(NAME editor_perf COMMAND test_editor_perf)

add_executable(test_net_reconnect test_net_reconnect.cpp)
target_link_libraries(test_net_reconnect PRIVATE okay::engine)
add_test(NAME net_reconnect COMMAND test_net_reconnect)

add_executable(test_net_relay_clients test_net_relay_clients.cpp)
target_link_libraries(test_net_relay_clients PRIVATE okay::engine)
add_test(NAME net_relay_clients COMMAND test_net_relay_clients)

add_executable(test_net_resume_resend test_net_resume_resend.cpp)
target_link_libraries(test_net_resume_resend PRIVATE okay::engine)
add_test(NAME net_resume_resend COMMAND test_net_resume_resend)

add_executable(test_net_resume_token test_net_resume_token.cpp)
target_link_libraries(test_net_resume_token PRIVATE okay::engine)
add_test(NAME net_resume_token COMMAND test_net_resume_token)

add_executable(test_net_relay_nat test_net_relay_nat.cpp)
target_link_libraries(test_net_relay_nat PRIVATE okay::engine)
add_test(NAME net_relay_nat COMMAND test_net_relay_nat)

add_executable(test_net_respawn_anim test_net_respawn_anim.cpp)
target_link_libraries(test_net_respawn_anim PRIVATE okay::engine)
add_test(NAME net_respawn_anim COMMAND test_net_respawn_anim)

add_executable(test_net_lossy test_net_lossy.cpp)
target_link_libraries(test_net_lossy PRIVATE okay::engine)
add_test(NAME net_lossy COMMAND test_net_lossy)

add_executable(test_net_build_sync test_net_build_sync.cpp)
target_link_libraries(test_net_build_sync PRIVATE okay::engine)
add_test(NAME net_build_sync COMMAND test_net_build_sync)

add_executable(test_net_quest_sync test_net_quest_sync.cpp)
target_link_libraries(test_net_quest_sync PRIVATE okay::engine)
add_test(NAME net_quest_sync COMMAND test_net_quest_sync)

add_executable(test_net_life_late test_net_life_late.cpp)
target_link_libraries(test_net_life_late PRIVATE okay::engine)
add_test(NAME net_life_late COMMAND test_net_life_late)

add_executable(test_net_build_quest_lossy test_net_build_quest_lossy.cpp)
target_link_libraries(test_net_build_quest_lossy PRIVATE okay::engine)
add_test(NAME net_build_quest_lossy COMMAND test_net_build_quest_lossy)

add_executable(test_net_fuzz test_net_fuzz.cpp)
target_link_libraries(test_net_fuzz PRIVATE okay::engine)
add_test(NAME net_fuzz COMMAND test_net_fuzz)

add_executable(test_net_rejoin test_net_rejoin.cpp)
target_link_libraries(test_net_rejoin PRIVATE okay::engine)
add_test(NAME net_rejoin COMMAND test_net_rejoin)


add_executable(test_bughunt_round3 test_bughunt_round3.cpp)
target_link_libraries(test_bughunt_round3 PRIVATE okay::engine)
add_test(NAME bughunt_round3 COMMAND test_bughunt_round3)

# Our own 3DS and BVH readers (okay/Render/ModelData.hpp): fixtures from scripts/gen_3ds_fixtures.py and
# scripts/gen_bvh_fixtures.py in tests/data/models, checked by hand-computed values and through the import seam.
add_executable(test_3ds_reader test_3ds_reader.cpp)
target_link_libraries(test_3ds_reader PRIVATE okay::engine)
target_compile_definitions(test_3ds_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME 3ds_reader COMMAND test_3ds_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_bvh_reader test_bvh_reader.cpp)
target_link_libraries(test_bvh_reader PRIVATE okay::engine)
target_compile_definitions(test_bvh_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME bvh_reader COMMAND test_bvh_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# Hostile input + mutation fuzz for the 3DS and BVH readers. Standalone (no engine library, only the two reader files)
# so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow; OKAY_3DS_FUZZ_ITERS raises the sweep.
add_executable(test_3ds_bvh_hostile test_3ds_bvh_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/Max3dsReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BvhReader.cpp)
target_include_directories(test_3ds_bvh_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_3ds_bvh_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME 3ds_bvh_hostile COMMAND test_3ds_bvh_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(3ds_bvh_hostile PROPERTIES TIMEOUT 300)

# Our own OFF reader (okay/Render/ModelData.hpp): fixtures from scripts/gen_off_fixtures.py, values computed by hand,
# the import seam, then a standalone hostile-input + mutation-fuzz test that builds under -fsanitize=address,undefined.
add_executable(test_off_reader test_off_reader.cpp)
target_link_libraries(test_off_reader PRIVATE okay::engine)
target_compile_definitions(test_off_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME off_reader COMMAND test_off_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_off_hostile test_off_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/OffReader.cpp)
target_include_directories(test_off_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_off_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME off_hostile COMMAND test_off_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(off_hostile PROPERTIES TIMEOUT 300)

# Our own SMD reader: fixtures from scripts/gen_smd_fixtures.py, values computed by hand, the import seam (skinned and
# animation-only scenes), then a standalone hostile-input + mutation-fuzz test.
add_executable(test_smd_reader test_smd_reader.cpp)
target_link_libraries(test_smd_reader PRIVATE okay::engine)
target_compile_definitions(test_smd_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME smd_reader COMMAND test_smd_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_smd_hostile test_smd_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/SmdReader.cpp)
target_include_directories(test_smd_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_smd_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME smd_hostile COMMAND test_smd_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(smd_hostile PROPERTIES TIMEOUT 300)

# Our own MD5 reader: fixtures from scripts/gen_md5_fixtures.py (md5mesh + md5anim pairs), values computed by hand, the
# import seam, then a standalone hostile-input + mutation-fuzz test.
add_executable(test_md5_reader test_md5_reader.cpp)
target_link_libraries(test_md5_reader PRIVATE okay::engine)
target_compile_definitions(test_md5_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME md5_reader COMMAND test_md5_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_md5_hostile test_md5_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/Md5Reader.cpp)
target_include_directories(test_md5_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_md5_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME md5_hostile COMMAND test_md5_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(md5_hostile PROPERTIES TIMEOUT 300)

# Our own MS3D reader: binary fixtures from scripts/gen_ms3d_fixtures.py, values computed by hand, the import seam,
# then a standalone hostile-input + mutation-fuzz test.
add_executable(test_ms3d_reader test_ms3d_reader.cpp)
target_link_libraries(test_ms3d_reader PRIVATE okay::engine)
target_compile_definitions(test_ms3d_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ms3d_reader COMMAND test_ms3d_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_ms3d_hostile test_ms3d_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/Ms3dReader.cpp)
target_include_directories(test_ms3d_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_ms3d_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ms3d_hostile COMMAND test_ms3d_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(ms3d_hostile PROPERTIES TIMEOUT 300)

# Our own ASE reader: fixtures from scripts/gen_ase_fixtures.py (UTF-8, CRLF and UTF-16 variants), values computed by hand,
# the import seam, then a standalone hostile-input + mutation-fuzz test.
add_executable(test_ase_reader test_ase_reader.cpp)
target_link_libraries(test_ase_reader PRIVATE okay::engine)
target_compile_definitions(test_ase_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ase_reader COMMAND test_ase_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_ase_hostile test_ase_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/AseReader.cpp)
target_include_directories(test_ase_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(test_ase_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ase_hostile COMMAND test_ase_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(ase_hostile PROPERTIES TIMEOUT 300)
# Our own Blender (.blend) reader (docs/content/model_readers.md): synthetic fixtures from scripts/gen_blend_fixtures.py, checked by
# hand-computed values and through the import seam; the hostile test is standalone (reader + the in-tree inflate) so it can also be
# built by hand under -fsanitize=address,undefined,float-cast-overflow; OKAY_BLEND_FUZZ_ITERS raises the sweep.
add_executable(test_blend_reader test_blend_reader.cpp)
target_link_libraries(test_blend_reader PRIVATE okay::engine)
target_compile_definitions(test_blend_reader PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME blend_reader COMMAND test_blend_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_blend_hostile test_blend_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendReaderBuild.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendModifiers.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_blend_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_blend_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME blend_hostile COMMAND test_blend_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(blend_hostile PROPERTIES TIMEOUT 600)
# Mirror and Subdivision Surface modifiers of the Blender reader (BlendModifiers.cpp): hand-computed Catmull-Clark and
# mirror results, the synthetic fixture blend_modifiers.blend, the real corpus files with modifiers (OKAY_MODEL_CORPUS) and
# a fuzz of the modifier code on random meshes (OKAY_BLEND_MOD_FUZZ_ITERS). Standalone like blend_hostile, for sanitizer builds.
add_executable(test_blend_modifiers test_blend_modifiers.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendModifiers.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/BlendReaderBuild.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_blend_modifiers PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core ${PROJECT_SOURCE_DIR}/engine/src/Render)
target_compile_definitions(test_blend_modifiers PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME blend_modifiers COMMAND test_blend_modifiers WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(blend_modifiers PROPERTIES TIMEOUT 600)
# The committed synthetic .blend fixtures must be exactly what scripts/gen_blend_fixtures.py writes (fails on drift).
if(OKAY_PYTHON)
    add_test(NAME blend_fixtures_check COMMAND ${OKAY_PYTHON} -I ${PROJECT_SOURCE_DIR}/scripts/gen_blend_fixtures.py --check)
endif()
# Batch B own readers (3MF / AMF / X3D / DXF / LWO): one test per reader on SYNTHETIC fixtures built in memory, and one
# standalone hostile-input + mutation-fuzz test for all of them (no engine library: reader sources and the engine's
# inflate only, so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow;
# OKAY_BATCHB_FUZZ_ITERS raises the sweep).
add_executable(test_3mf_reader test_3mf_reader.cpp)
target_link_libraries(test_3mf_reader PRIVATE okay::engine)
add_test(NAME 3mf_reader COMMAND test_3mf_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_amf_reader test_amf_reader.cpp)
target_link_libraries(test_amf_reader PRIVATE okay::engine)
add_test(NAME amf_reader COMMAND test_amf_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
foreach(_fmt x3d dxf lwo)
    add_executable(test_${_fmt}_reader test_${_fmt}_reader.cpp)
    target_link_libraries(test_${_fmt}_reader PRIVATE okay::engine)
    add_test(NAME ${_fmt}_reader COMMAND test_${_fmt}_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endforeach()
add_executable(test_batchb_hostile test_batchb_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/ThreeMfReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/AmfReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/X3dReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/DxfReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/LwoReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_batchb_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_batchb_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME batchb_hostile COMMAND test_batchb_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(batchb_hostile PROPERTIES TIMEOUT 600)

# Batch C own readers (MD2 / MD3 / IRRMESH / B3D / DirectX .x): one test per reader on SYNTHETIC fixtures built in memory
# (tests/batchc_fixtures.hpp), and one standalone hostile-input + mutation-fuzz test for all of them (reader sources only,
# no engine library, so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow;
# OKAY_BATCHC_FUZZ_ITERS raises the sweep).
function(okay_batchc_reader_test fmt src)
    add_executable(test_${fmt}_reader test_${fmt}_reader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${src} ${ARGN})
    target_include_directories(test_${fmt}_reader PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${fmt}_reader PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${fmt}_reader COMMAND test_${fmt}_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endfunction()
okay_batchc_reader_test(md2 Md2Reader.cpp)
okay_batchc_reader_test(md3 Md3Reader.cpp)
okay_batchc_reader_test(irrmesh IrrMeshReader.cpp)
okay_batchc_reader_test(b3d B3dReader.cpp)
# the .x reader unpacks MSZIP with the engine's own inflate
okay_batchc_reader_test(x XFileReader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
add_executable(test_batchc_hostile test_batchc_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/Md2Reader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/Md3Reader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/IrrMeshReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/B3dReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/XFileReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_batchc_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_batchc_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME batchc_hostile COMMAND test_batchc_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(batchc_hostile PROPERTIES TIMEOUT 600)

# Batch D own readers (AC3D / OGRE XML / XGL+ZGL / Irrlicht scene / NFF): one test per reader on SYNTHETIC fixtures built in memory
# (tests/batchd_fixtures.hpp), and one standalone hostile-input + mutation-fuzz test for all of them (reader sources and the engine's
# inflate only, no engine library, so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow;
# OKAY_BATCHD_FUZZ_ITERS raises the sweep).
function(okay_batchd_reader_test fmt src)
    add_executable(test_${fmt}_reader test_${fmt}_reader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${src} ${ARGN})
    target_include_directories(test_${fmt}_reader PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${fmt}_reader PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${fmt}_reader COMMAND test_${fmt}_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endfunction()
okay_batchd_reader_test(ac3d Ac3dReader.cpp)
okay_batchd_reader_test(ogre OgreXmlReader.cpp)
# OGRE skeletons (.skeleton.xml) and skinned .mesh.xml: hand-computed fixtures, reader source only
okay_batchd_reader_test(ogre_skeleton OgreXmlReader.cpp)
# Binary .mesh skinned with the XML skeleton (0x4100 / 0x7000 bone assignments): hand-built binary fixtures, reader source only
okay_batchd_reader_test(ogre_skinbin OgreXmlReader.cpp)
# Binary OGRE skeletons (.skeleton): hand-built binary fixtures compared with the XML form; real files with OKAY_MODEL_CORPUS
okay_batchd_reader_test(ogre_skelbin OgreXmlReader.cpp)
# the XGL reader unpacks ZGL with the engine's own inflate
okay_batchd_reader_test(xgl XglReader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
okay_batchd_reader_test(irr IrrSceneReader.cpp)
okay_batchd_reader_test(nff NffReader.cpp)
add_executable(test_batchd_hostile test_batchd_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/Ac3dReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/OgreXmlReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/XglReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/IrrSceneReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/NffReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_batchd_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_batchd_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME batchd_hostile COMMAND test_batchd_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(batchd_hostile PROPERTIES TIMEOUT 600)

# Budgets, OGRE strips and fans, and where a scene may point (counting operator new inside; reader sources only).
add_executable(test_batchd_budget test_batchd_budget.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/Ac3dReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/OgreXmlReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/XglReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/IrrSceneReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/NffReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_batchd_budget PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_batchd_budget PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME batchd_budget COMMAND test_batchd_budget WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(batchd_budget PROPERTIES TIMEOUT 300)

# Batch E own readers (MDC / HMP / CSM): one test per reader on SYNTHETIC fixtures built in memory (tests/batche_fixtures.hpp), one standalone
# hostile-input + mutation-fuzz + worst-case-memory test for all three (reader sources only, no engine library; it also reads the four real
# files when OKAY_MODEL_CORPUS is set), the dispatch test (needs the engine), and a CMake-time check that every opt-in reader in the import
# table has its option, its compile-definition loop entry and its #ifdef (a merge once dropped a name from that loop without anyone noticing).
okay_batchd_reader_test(mdc MdcReader.cpp)
okay_batchd_reader_test(hmp HmpReader.cpp)
okay_batchd_reader_test(csm CsmReader.cpp)
add_executable(test_batche_hostile test_batche_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/MdcReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/HmpReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/CsmReader.cpp)
target_include_directories(test_batche_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_batche_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME batche_hostile COMMAND test_batche_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(batche_hostile PROPERTIES TIMEOUT 600)

add_executable(test_own_dispatch_e test_own_dispatch_e.cpp)
target_link_libraries(test_own_dispatch_e PRIVATE okay::engine)
foreach(_f MDC HMP CSM)   # -DOKAY_OWN_<FMT>=ON: the test then requires the own reader to be the default
    if(OKAY_OWN_${_f})
        target_compile_definitions(test_own_dispatch_e PRIVATE OKAY_EXPECT_OWN_${_f})
    endif()
endforeach()
add_test(NAME own_dispatch_e COMMAND test_own_dispatch_e WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# WAV playback seam (okay/Audio/WavPlayback.hpp, shared/WavPlayback.hpp): own path, error paths and the launcher's seam (no SDL).
# check_wav_seam_wiring fails if SDL_LoadWAV or the deleted OKAY_OWN_WAV switch comes back anywhere in shipped code.
add_executable(test_wav_playback test_wav_playback.cpp)
target_link_libraries(test_wav_playback PRIVATE okay::engine)
target_include_directories(test_wav_playback PRIVATE ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME wav_playback COMMAND test_wav_playback WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME wav_seam_wiring COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/check_wav_seam_wiring.cmake)
# HTTP seam (okay/Platform/NativeFetch.hpp): no shipped program starts the external curl program; WinHTTP on Windows,
# our own client elsewhere. Fails and names the file for any curl spawn in engine/launcher/editor/player/server/shared/platform.
add_test(NAME no_curl_spawn COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/check_no_curl.cmake)

add_test(NAME own_reader_wiring COMMAND ${CMAKE_COMMAND}
    -DROOT_CMAKE=${PROJECT_SOURCE_DIR}/CMakeLists.txt
    -DENGINE_CMAKE=${PROJECT_SOURCE_DIR}/engine/CMakeLists.txt
    -DMODEL_IMPORT=${PROJECT_SOURCE_DIR}/engine/src/Render/ModelImport.cpp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/check_own_reader_wiring.cmake)

# The import seam routes the batch-D formats (slots 22 to 26) to their own readers; needs the whole engine (ImportModelData).
add_executable(test_own_dispatch_d test_own_dispatch_d.cpp)
target_link_libraries(test_own_dispatch_d PRIVATE okay::engine)
if(_okay_all_readers_on)
    target_compile_definitions(test_own_dispatch_d PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME own_dispatch_d COMMAND test_own_dispatch_d WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Batch E3 own readers (IQM / COB / NDO seam): one test per reader on SYNTHETIC fixtures built in memory (tests/e3_fixtures.hpp), each with its own
# hostile-input sweeps, budget refusals and a counting operator new for the worst allowed file; reader sources only (no engine library), so they
# can also be built by hand under -fsanitize=address,undefined. OKAY_E3_SAMPLES (a folder with the real mrfixit.iqm and *.cob files, not in this repo)
# adds the real-file checks; without it they say "skipped".
function(okay_e3_reader_test fmt src)
    add_executable(test_${fmt}_reader test_${fmt}_reader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${src})
    target_include_directories(test_${fmt}_reader PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${fmt}_reader PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${fmt}_reader COMMAND test_${fmt}_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(${fmt}_reader PROPERTIES TIMEOUT 600)
endfunction()
okay_e3_reader_test(iqm IqmReader.cpp)
okay_e3_reader_test(cob CobReader.cpp)
okay_e3_reader_test(ndo NdoReader.cpp)

# The import seam routes the batch-E3 formats (slots 34 to 36) to their own readers; needs the whole engine (ImportModelData).
add_executable(test_own_dispatch_e3 test_own_dispatch_e3.cpp)
target_link_libraries(test_own_dispatch_e3 PRIVATE okay::engine)
foreach(_f IQM COB)   # -DOKAY_OWN_<FMT>=ON: the off-by-default checks are skipped for that format
    if(OKAY_OWN_${_f})
        target_compile_definitions(test_own_dispatch_e3 PRIVATE OKAY_EXPECT_OWN_${_f})
    endif()
endforeach()
add_test(NAME own_dispatch_e3 COMMAND test_own_dispatch_e3 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Fails when OKAY_OWN_IQM / OKAY_OWN_COB / OKAY_OWN_NDO is ON but the engine did not get the matching OKAY_OWN_<FMT>_DEFAULT (see engine/CMakeLists.txt).
add_executable(test_own_default_e3 test_own_default_e3.cpp)
target_link_libraries(test_own_default_e3 PRIVATE okay::engine)
foreach(_fmt IQM COB NDO)
    if(OKAY_OWN_${_fmt})
        target_compile_definitions(test_own_default_e3 PRIVATE OKAY_EXPECT_OWN_${_fmt})
    endif()
endforeach()
add_test(NAME own_default_e3 COMMAND test_own_default_e3 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# Own PMX and LWS / MOT readers (batch E5, slots 39 and 40): one test per reader on SYNTHETIC fixtures built in memory
# (tests/pmxlws_fixtures.hpp), and one standalone budget / memory / path test for both (counting operator new inside; reader sources only,
# so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow).
foreach(_t pmx lws)
    string(SUBSTRING ${_t} 0 1 _first)
    string(TOUPPER ${_first} _FIRST)
    string(SUBSTRING ${_t} 1 -1 _rest)
    add_executable(test_${_t}_reader test_${_t}_reader.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${_FIRST}${_rest}Reader.cpp)
    target_include_directories(test_${_t}_reader PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${_t}_reader PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${_t}_reader COMMAND test_${_t}_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endforeach()
add_executable(test_pmxlws_hostile test_pmxlws_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/PmxReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/LwsReader.cpp)
target_include_directories(test_pmxlws_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_pmxlws_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME pmxlws_hostile COMMAND test_pmxlws_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(pmxlws_hostile PROPERTIES TIMEOUT 600)

# The import seam routes PMX (slot 39) and LWS / MOT (slot 40) to their own readers; needs the whole engine (ImportModelData).
add_executable(test_own_dispatch_e5 test_own_dispatch_e5.cpp)
target_link_libraries(test_own_dispatch_e5 PRIVATE okay::engine)
foreach(_f PMX LWS)   # -DOKAY_OWN_<FMT>=ON: the off-by-default checks are skipped for that format
    if(OKAY_OWN_${_f})
        target_compile_definitions(test_own_dispatch_e5 PRIVATE OKAY_EXPECT_OWN_${_f})
    endif()
endforeach()
add_test(NAME own_dispatch_e5 COMMAND test_own_dispatch_e5 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# -DOKAY_OWN_PMX=ON / -DOKAY_OWN_LWS=ON must make our reader the default for that format: fails when the engine did not get the
# OKAY_OWN_<FMT>_DEFAULT define (the foreach list in engine/CMakeLists.txt). With the options OFF it checks that the default stayed off.
add_executable(test_own_pmx_lws_default test_own_pmx_lws_default.cpp)
target_link_libraries(test_own_pmx_lws_default PRIVATE okay::engine)
if(OKAY_OWN_PMX)
    target_compile_definitions(test_own_pmx_lws_default PRIVATE OKAY_EXPECT_OWN_PMX)
endif()
if(OKAY_OWN_LWS)
    target_compile_definitions(test_own_pmx_lws_default PRIVATE OKAY_EXPECT_OWN_LWS)
endif()
add_test(NAME own_pmx_lws_default COMMAND test_own_pmx_lws_default WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# The import seam routes the batch-C formats (slots 17 to 21) to their own readers; needs the whole engine (ImportModelData).
add_executable(test_own_dispatch_c test_own_dispatch_c.cpp)
target_link_libraries(test_own_dispatch_c PRIVATE okay::engine)
if(_okay_all_readers_on)
    target_compile_definitions(test_own_dispatch_c PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME own_dispatch_c COMMAND test_own_dispatch_c WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# The "Assimp gap" readers: OGRE binary .mesh and ZAE (fixtures, truncation, mutation sweep, memory and time caps; reader sources and
# the engine's inflate only, so it also builds by hand under -fsanitize=address,undefined; OKAY_GAP_FUZZ_ITERS raises the sweep),
# and the import seam's slots 43 to 45 (.mesh, .zae, .xml by root element), which needs the whole engine.
add_executable(test_gap_readers test_gap_readers.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/OgreXmlReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/ZaeReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/ColladaReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_gap_readers PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_gap_readers PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME gap_readers COMMAND test_gap_readers WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(gap_readers PROPERTIES TIMEOUT 600)
add_executable(test_own_dispatch_gap test_own_dispatch_gap.cpp)
target_link_libraries(test_own_dispatch_gap PRIVATE okay::engine)
target_compile_definitions(test_own_dispatch_gap PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(_okay_all_readers_on)
    target_compile_definitions(test_own_dispatch_gap PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME own_dispatch_gap COMMAND test_own_dispatch_gap WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# The last Assimp-only extensions routed to our readers: .ask (ASE), .scn (COB), .prj (3DS), .x3db (X3D), .vta (SMD), .md5camera
# (the MD5 camera reader) and .vrm (glTF 2.0); fixtures built in memory
add_executable(test_model_import_aliases test_model_import_aliases.cpp)
target_link_libraries(test_model_import_aliases PRIVATE okay::engine)
if(_okay_all_readers_on)
    target_compile_definitions(test_model_import_aliases PRIVATE OKAY_EXPECT_OWN_READERS)
endif()
add_test(NAME model_import_aliases COMMAND test_model_import_aliases WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Real-file corpus check for the own FBX / COLLADA / 3DS / BVH readers. Needs OKAY_MODEL_CORPUS (a directory of
# real exporter files, not in this repo; docs/content/model_corpus.md); without it the test prints "skipped" and passes.
add_executable(test_model_corpus test_model_corpus.cpp)
target_link_libraries(test_model_corpus PRIVATE okay::engine)
target_compile_definitions(test_model_corpus PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME model_corpus COMMAND test_model_corpus WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(model_corpus PROPERTIES TIMEOUT 600)
# Not a test: speed and peak heap of our own model readers, per corpus file (docs/content/own_readers_speed.md).
# Built, never run by ctest. OKAY_MODEL_CORPUS names the files.
add_executable(bench_model_readers bench_model_readers.cpp)
target_link_libraries(bench_model_readers PRIVATE okay::engine)

# Game clipboard: sanitize, input-field copy/paste, text-script and visual-script nodes.
add_executable(test_clipboard test_clipboard.cpp)
target_link_libraries(test_clipboard PRIVATE okay::engine)
target_include_directories(test_clipboard PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_clipboard PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME clipboard COMMAND test_clipboard)

# Our own HTTP/1.1 client (docs/platform/own_http.md). The pure layer (parser, builder, redirects) is tested and
# fuzzed over in-memory streams; the transports (TCP, CONNECT proxy, OpenSSL loaded with dlopen) are tested against
# local servers, `openssl s_server` and throw-away certificates from tests/scripts/gen_http_test_certs.sh.
# Header-only: neither links the engine. The TLS cases skip (and say so) when libssl or the openssl program is missing.
add_executable(test_own_http test_own_http.cpp)
target_include_directories(test_own_http PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME own_http COMMAND test_own_http)
# The inflate (OwnHttpInflate.hpp) on its own: derived tables, long codes, zip-bomb cap and peak heap, and a differential
# run against Python's zlib (python3 optional: the test says SKIP; OKAY_REQUIRE_DIFFERENTIAL=1 makes a skip a failure).
add_executable(test_own_http_inflate test_own_http_inflate.cpp)
target_include_directories(test_own_http_inflate PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
find_package(Threads REQUIRED)
target_link_libraries(test_own_http_inflate PRIVATE Threads::Threads)
add_test(NAME own_http_inflate COMMAND test_own_http_inflate)
set_tests_properties(own_http_inflate PROPERTIES TIMEOUT 240)
# The ONE inflate (engine/include/okay/Core/Inflate.hpp) against a slow reference written fresh from the RFCs
# (tests/inflate_reference_slow.hpp): same accept/refuse and same bytes on every valid, bit-flipped, truncated and spliced stream,
# in lenient, PNG and strict mode. About 7 s optimised and about 1 minute under ASan+UBSan of CPU time (limit 600 s).
# python3 optional (SKIPs the Python-made corpus with a message); OKAY_REQUIRE_DIFFERENTIAL=1 makes a skip a failure.
add_executable(test_inflate_differential test_inflate_differential.cpp)
target_include_directories(test_inflate_differential PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME inflate_differential COMMAND test_inflate_differential)
set_tests_properties(inflate_differential PROPERTIES TIMEOUT 600)
# A PNG header that claims a huge size with a few bytes of data is refused without allocating the claimed size (peak heap
# measured with a counting operator new). Standalone: the image decoder sources only.
add_executable(test_png_hint test_png_hint.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecode.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeJpeg.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeWebp.cpp ${PROJECT_SOURCE_DIR}/engine/src/Core/ImageDecodeSvg.cpp)
target_include_directories(test_png_hint PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
add_test(NAME png_hint COMMAND test_png_hint)
if(UNIX AND NOT APPLE)
    add_executable(test_own_http_net test_own_http_net.cpp)
    target_include_directories(test_own_http_net PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_own_http_net PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
    add_test(NAME own_http_net COMMAND test_own_http_net ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_http_test_certs.sh ${CMAKE_SOURCE_DIR})
    set_tests_properties(own_http_net PROPERTIES TIMEOUT 240 ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    # Retries, downloads to a file (temporary file, SHA-256 while streaming, resume with Range, atomic rename) against a
    # local server written in the test: redirects, chunked, gzip, drops, stalls, 5xx/429 with Retry-After, wrong
    # checksum, a 200 MB file with flat memory, plain and CONNECT proxies (https to openssl s_server; SKIP without it).
    # Also the server and client for scripts/own_http_bench.py (--serve, --get).
    add_executable(test_own_http_download test_own_http_download.cpp)
    target_include_directories(test_own_http_download PRIVATE ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_own_http_download PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
    add_test(NAME own_http_download COMMAND test_own_http_download ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_http_test_certs.sh)
    set_tests_properties(own_http_download PROPERTIES TIMEOUT 300 ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
endif()

add_executable(test_editor_play_input test_editor_play_input.cpp)
target_link_libraries(test_editor_play_input PRIVATE okay::engine)
target_compile_definitions(test_editor_play_input PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME editor_play_input COMMAND test_editor_play_input)

# The import seam routes every opt-in own-reader format (slots 3-16) to its own reader (one tiny fixture each).
add_executable(test_own_dispatch test_own_dispatch.cpp)
target_link_libraries(test_own_dispatch PRIVATE okay::engine)
target_compile_definitions(test_own_dispatch PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME own_dispatch COMMAND test_own_dispatch WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

add_executable(test_dof_math test_dof_math.cpp)
target_link_libraries(test_dof_math PRIVATE okay::engine)
add_test(NAME dof_math COMMAND test_dof_math)
# OpenGL post chain keeps the frame's coverage (a transparent clear stays transparent through depth of field):
# a real GL context on Xvfb (Mesa software GL); skips (77) without Xvfb or GL.
if(NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(test_gl_post_alpha test_gl_post_alpha.cpp)
    target_link_libraries(test_gl_post_alpha PRIVATE okay::engine)
    add_test(NAME gl_post_alpha COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_under_xvfb.sh $<TARGET_FILE:test_gl_post_alpha>)
    set_tests_properties(gl_post_alpha PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()
add_executable(test_post_quality_math test_post_quality_math.cpp)
target_link_libraries(test_post_quality_math PRIVATE okay::engine)
add_test(NAME post_quality_math COMMAND test_post_quality_math)

# The start-up update screen's decisions (shared/StartupUpdate.hpp): when the check runs, and what the panel shows. Docs: docs/release/updater.md.
add_executable(test_startup_update test_startup_update.cpp)
target_compile_features(test_startup_update PRIVATE cxx_std_17)
target_include_directories(test_startup_update PRIVATE ${PROJECT_SOURCE_DIR}/shared)
add_test(NAME startup_update COMMAND test_startup_update)

add_executable(test_navmesh_mesh_collider test_navmesh_mesh_collider.cpp)
target_link_libraries(test_navmesh_mesh_collider PRIVATE okay::engine)
add_test(NAME navmesh_mesh_collider COMMAND test_navmesh_mesh_collider)


add_executable(test_reduce_motion_bob test_reduce_motion_bob.cpp)
target_link_libraries(test_reduce_motion_bob PRIVATE okay::engine)
add_test(NAME reduce_motion_bob COMMAND test_reduce_motion_bob)
add_executable(test_turn_interpolation test_turn_interpolation.cpp)
target_link_libraries(test_turn_interpolation PRIVATE okay::engine)
add_test(NAME turn_interpolation COMMAND test_turn_interpolation)

# Our own Terragen (.ter) reader (docs/content/model_readers.md): synthetic files built in memory, values worked out by hand
# from the specification, the import seam; and the hostile-input test, which builds without the engine library.
add_executable(test_terragen_reader test_terragen_reader.cpp)
target_link_libraries(test_terragen_reader PRIVATE okay::engine)
add_test(NAME terragen_reader COMMAND test_terragen_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_terragen_hostile test_terragen_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/TerragenReader.cpp)
target_include_directories(test_terragen_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render)
target_compile_definitions(test_terragen_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME terragen_hostile COMMAND test_terragen_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(terragen_hostile PROPERTIES TIMEOUT 300)
add_executable(test_own_ter_default test_own_ter_default.cpp)
target_link_libraries(test_own_ter_default PRIVATE okay::engine)
if(OKAY_OWN_TER)
    target_compile_definitions(test_own_ter_default PRIVATE OKAY_EXPECT_OWN_TER)
endif()
add_test(NAME own_ter_default COMMAND test_own_ter_default WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Texture paths named in model files (okay/Render/TexturePath.hpp, #753): inside the model's folder, or inside an allowed root
# (the open project) with links followed; both OBJ/MTL code paths (ReadObjFile and Mesh::LoadOBJ).
add_executable(test_obj_texture_roots test_obj_texture_roots.cpp)
target_link_libraries(test_obj_texture_roots PRIVATE okay::engine)
add_test(NAME obj_texture_roots COMMAND test_obj_texture_roots WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Batch E own readers (Q3D, RAW; SIB has its own tests below, sib_reader and sib_import): one test per reader on SYNTHETIC hand-built fixtures
# (tests/batche2_fixtures.hpp), a hostile-input / bit-flip test, a budget + memory test (counting operator new), and the dispatch test.
# The reader tests build on their own from the reader sources (no engine library).
foreach(_e_t IN ITEMS q3d_reader:Q3dReader.cpp raw_reader:RawReader.cpp)
    string(REPLACE ":" ";" _e_p "${_e_t}")
    list(GET _e_p 0 _e_name)
    list(GET _e_p 1 _e_src)
    add_executable(test_${_e_name} test_${_e_name}.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${_e_src})
    target_include_directories(test_${_e_name} PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${_e_name} PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${_e_name} COMMAND test_${_e_name} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endforeach()
foreach(_e_t IN ITEMS batche2_hostile batche2_budget)
    add_executable(test_${_e_t} test_${_e_t}.cpp
        ${PROJECT_SOURCE_DIR}/engine/src/Render/Q3dReader.cpp
        ${PROJECT_SOURCE_DIR}/engine/src/Render/RawReader.cpp)
    target_include_directories(test_${_e_t} PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${_e_t} PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${_e_t} COMMAND test_${_e_t} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(${_e_t} PROPERTIES TIMEOUT 600)
endforeach()

# The number scanner of the text model readers (engine/src/Render/NumParse.hpp), built twice: with the build's own path (four
# digits at a time on little-endian machines) and with OKAY_NUMPARSE_NO_FOUR_DIGITS, the digit-by-digit path a big-endian machine
# takes. Both check every token against FastDecimal, so they give identical values (with OKAY_MODEL_CORPUS set, on every number
# of the corpus text files too). No engine library.
foreach(_np IN ITEMS reader_numparse reader_numparse_portable)
    add_executable(test_${_np} test_reader_numparse.cpp)
    add_test(NAME ${_np} COMMAND test_${_np} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endforeach()
target_compile_definitions(test_reader_numparse_portable PRIVATE OKAY_NUMPARSE_NO_FOUR_DIGITS)

# The import seam routes the batch-E formats (slots 31 and 33) to their own readers; needs the whole engine (ImportModelData).
add_executable(test_own_dispatch_e2 test_own_dispatch_e2.cpp)
target_link_libraries(test_own_dispatch_e2 PRIVATE okay::engine)
foreach(_e_f IN ITEMS Q3D RAW)
    if(OKAY_OWN_${_e_f})
        target_compile_definitions(test_own_dispatch_e2 PRIVATE OKAY_EXPECT_OWN_${_e_f})
    endif()
endforeach()
add_test(NAME own_dispatch_e2 COMMAND test_own_dispatch_e2 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# The OKAY_OWN_<FMT>_DEFAULT definitions of the own model readers must exist in engine/CMakeLists.txt for every reader option
# (a merge once silently dropped one from the foreach list): checked at configure time by engine/CMakeLists.txt itself (FATAL_ERROR),
# and here again from the outside so a change to that guard cannot remove the check silently.
add_test(NAME own_reader_cmake_defaults
    COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/check_own_reader_defaults.cmake)

add_executable(test_wav_ffmpeg_diff test_wav_ffmpeg_diff.cpp)
target_link_libraries(test_wav_ffmpeg_diff PRIVATE okay::engine)
target_compile_definitions(test_wav_ffmpeg_diff PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME wav_ffmpeg_diff COMMAND test_wav_ffmpeg_diff)

add_executable(test_ui_nameplate_bound test_ui_nameplate_bound.cpp)
target_link_libraries(test_ui_nameplate_bound PRIVATE okay::engine)
add_test(NAME ui_nameplate_bound COMMAND test_ui_nameplate_bound)

add_executable(test_world_text_rich test_world_text_rich.cpp)
target_link_libraries(test_world_text_rich PRIVATE okay::engine)
add_test(NAME world_text_rich COMMAND test_world_text_rich)

# The shipped sample scene (examples/ui_text): two characters with bound nameplates and a rich-text world sign
add_executable(test_ui_text_example test_ui_text_example.cpp)
target_link_libraries(test_ui_text_example PRIVATE okay::engine)
target_compile_definitions(test_ui_text_example PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME ui_text_example COMMAND test_ui_text_example)

# The editor's main menu bar and the Hierarchy menus as data (editor/MenuBarModel.hpp, editor/HierarchyContextModel.hpp; no ImGui, header-only):
# the menu order, nothing listed twice, every greyed-out item says why, shortcuts that work, plural labels, and that every item of the old menus still has a home.
# (They also read editor/*.cpp to check that every menu id has a handler there: OKAY_SOURCE_DIR.)
add_executable(test_menu_bar_model test_menu_bar_model.cpp)
target_include_directories(test_menu_bar_model PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_menu_bar_model PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME menu_bar_model COMMAND test_menu_bar_model)

# Density of the Visual Script and Script editor windows (editor/ScriptingDensity.hpp): numbers, node-width maths, eliding, settings.
add_executable(test_scripting_density test_scripting_density.cpp)
target_include_directories(test_scripting_density PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_scripting_density PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME scripting_density COMMAND test_scripting_density)

# The Project panel's tab strip as data (editor/ProjectTabs.hpp): which tab is active, tab clicks, the remembered tab and folder.
add_executable(test_project_tabs test_project_tabs.cpp)
target_include_directories(test_project_tabs PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME project_tabs COMMAND test_project_tabs)
# The Project panel's One column / Two columns layouts as data (editor/ProjectLayout.hpp): divider clamp, widths, open-in-place rows, keys, saved choice.
add_executable(test_project_layout test_project_layout.cpp)
target_include_directories(test_project_layout PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME project_layout COMMAND test_project_layout)
add_executable(test_hierarchy_context_model test_hierarchy_context_model.cpp)
target_include_directories(test_hierarchy_context_model PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_hierarchy_context_model PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME hierarchy_context_model COMMAND test_hierarchy_context_model)
# The Hierarchy panel's flat row list and visible range (editor/HierarchyRowModel.hpp, Finding 99).
add_executable(test_hierarchy_row_model test_hierarchy_row_model.cpp)
target_include_directories(test_hierarchy_row_model PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
target_link_libraries(test_hierarchy_row_model PRIVATE okay::engine)
add_test(NAME hierarchy_row_model COMMAND test_hierarchy_row_model)

# The Scene view's right-click "add here" menu as data (editor/SceneAddMenu.hpp): click versus drag, where the new object goes
# (surface, ground, in front of the camera, 2D, snapping), the menu groups and the search box.
add_executable(test_scene_add_menu test_scene_add_menu.cpp)
target_include_directories(test_scene_add_menu PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/engine/include)   # the shape tables (okay/Scene/WorldKinds.hpp)
add_test(NAME scene_add_menu COMMAND test_scene_add_menu)

# Walking must look like walking and running like running (docs/gameplay/walk_vs_run.md). The second entry runs the same program with
# OKAY_OLD_GAIT=1 and shows the old gait's walk was NOT clearly different from its run; the strips program draws the pictures.
add_executable(test_walk_vs_run test_walk_vs_run.cpp)
target_link_libraries(test_walk_vs_run PRIVATE okay::engine)
add_test(NAME walk_vs_run COMMAND test_walk_vs_run)
add_test(NAME walk_vs_run_old COMMAND ${CMAKE_COMMAND} -E env OKAY_OLD_GAIT=1 $<TARGET_FILE:test_walk_vs_run> --old)
add_executable(test_walk_dynamics test_walk_dynamics.cpp)
target_link_libraries(test_walk_dynamics PRIVATE okay::engine)
add_test(NAME walk_dynamics COMMAND test_walk_dynamics)
add_executable(walk_vs_run_strips walk_vs_run_strips.cpp)
target_link_libraries(walk_vs_run_strips PRIVATE okay::engine)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/walk_vs_run_pictures)
add_test(NAME walk_vs_run_strips COMMAND walk_vs_run_strips ${CMAKE_CURRENT_BINARY_DIR}/walk_vs_run_pictures)
add_executable(test_guided_perf test_guided_perf.cpp)
target_link_libraries(test_guided_perf PRIVATE okay::engine)
add_test(NAME guided_perf COMMAND test_guided_perf)

# Controller identification, generic fallback, Controller Setup, saved mapping, glyph names and hot-plug slots, all with fake devices.
add_executable(test_controller_mapping test_controller_mapping.cpp)
target_link_libraries(test_controller_mapping PRIVATE okay::engine)
add_test(NAME controller_mapping COMMAND test_controller_mapping)

# Tests that time a real operation against a tight limit (a 6 ms physics step, a 500 ms loop, sleeps that must land in a window,
# a 2 s network cancel). CI runs ctest with -j4, and a test sharing the machine with three others could miss such a limit for
# reasons that have nothing to do with the code. RUN_SERIAL makes ctest run each of these with nothing else running, so they
# see the same quiet machine as before; the other tests still run four at a time. Nothing is skipped or loosened (docs/process/automated_testing.md "CI speed").
# ui_render_bench (3 ms per UI frame) and project_panel_db (re-checking 5,000 assets) missed their limits on the Windows test run
# while sharing the runner with other tests; scripts/run_windows_tests.py honours RUN_SERIAL the same way.
foreach(_serial_test physics_deep_improved loop_audit2 bughunt_round3 frame_pacing platform own_http_net
                     launcher_download_own launcher_versions native_fetch playfab_own ui_render_bench project_panel_db)
    if(TEST ${_serial_test})
        set_tests_properties(${_serial_test} PROPERTIES RUN_SERIAL TRUE)
    endif()
endforeach()
# asset_streaming_stress holds streaming work per frame to a few-millisecond budget. On Linux it measures the main thread's
# CPU time, so sharing the machine does not matter; Windows has no fine thread-CPU clock and it measures wall time, which
# counts the moments the OS gave the CPU to the other tests (it failed one of its 620 checks on the Windows runner while
# sharing it, 2026-11-27). There it runs alone, as the timing tests above do.
if(WIN32 AND TEST asset_streaming_stress)
    set_tests_properties(asset_streaming_stress PROPERTIES RUN_SERIAL TRUE)
endif()

# Typed actions, composites, processors and control schemes (Input/ActionSet.hpp), with the real Input fed by hand; pictures with OKAY_SHOT_DIR.
add_executable(test_action_set test_action_set.cpp)
target_link_libraries(test_action_set PRIVATE okay::engine)
target_include_directories(test_action_set PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME action_set COMMAND test_action_set)

# Interactions and phases (tap, hold, multi-tap, repeat, chorded), the input buffer and coyote time.
add_executable(test_action_phases test_action_phases.cpp)
target_link_libraries(test_action_phases PRIVATE okay::engine)
target_include_directories(test_action_phases PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME action_phases COMMAND test_action_phases)

# The .okayinput asset, default asset, migration, action maps, rebinding overrides and local players.
add_executable(test_input_asset test_input_asset.cpp)
target_link_libraries(test_input_asset PRIVATE okay::engine)
target_include_directories(test_input_asset PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(test_input_asset PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME input_asset COMMAND test_input_asset)

# The ia_* script functions (typed actions, maps, phases, local players, rebinding).
add_executable(test_input_script_api test_input_script_api.cpp)
target_link_libraries(test_input_script_api PRIVATE okay::engine)
add_test(NAME input_script_api COMMAND test_input_script_api)

# The Input Actions window's logic (ActionEditor) and the live debugger lines.
add_executable(test_action_editor test_action_editor.cpp)
target_link_libraries(test_action_editor PRIVATE okay::engine)
target_include_directories(test_action_editor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME action_editor COMMAND test_action_editor)

# The Controls screen on the typed input system: fields on "ia:<action>@<player>" show and rebind a local player's inputs.
add_executable(test_controls_screen test_controls_screen.cpp)
target_link_libraries(test_controls_screen PRIVATE okay::engine)
add_test(NAME controls_screen COMMAND test_controls_screen)

# The Player Input component: joins a local player on scene start, with its device, scheme, maps and asset.
add_executable(test_local_player_input test_local_player_input.cpp)
target_link_libraries(test_local_player_input PRIVATE okay::engine)
add_test(NAME local_player_input COMMAND test_local_player_input)

# Editor Play uses the project's Assets/input.okayinput (or the default asset) with no setup.
add_executable(test_input_autoload test_input_autoload.cpp)
target_include_directories(test_input_autoload PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_input_autoload PRIVATE okay_editor_core okay::engine)
add_test(NAME input_autoload COMMAND test_input_autoload)

# Input pieces that were not connected: the built game's input asset, gesture bindings, mouse side buttons and sideways
# wheel, the Guide button, punctuation / numpad / lock keys, eight controllers, controller toasts.
add_executable(test_input_wiring test_input_wiring.cpp)
target_link_libraries(test_input_wiring PRIVATE okay::engine)
target_compile_definitions(test_input_wiring PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME input_wiring COMMAND test_input_wiring)

# The node search popup's pure logic (editor/VisualScriptSearchNav.hpp): panel size, selection movement, scroll-into-view, recent list, pin filter.
add_executable(test_vs_search_nav test_vs_search_nav.cpp)
target_include_directories(test_vs_search_nav PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME vs_search_nav COMMAND test_vs_search_nav)

add_executable(test_vs_plain_names test_vs_plain_names.cpp)
target_include_directories(test_vs_plain_names PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_plain_names PRIVATE okay::engine)
add_test(NAME vs_plain_names COMMAND test_vs_plain_names)

add_executable(test_vs_recipes test_vs_recipes.cpp)
target_include_directories(test_vs_recipes PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_recipes PRIVATE okay::engine)
target_compile_definitions(test_vs_recipes PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_recipes COMMAND test_vs_recipes)

# The Visual Script panel's per-frame work: the graph checker is not run in every frame of a node drag (editor perf, 2026-11-25).
add_executable(test_vs_check_cost test_vs_check_cost.cpp)
target_include_directories(test_vs_check_cost PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_check_cost PRIVATE okay::engine)
add_test(NAME vs_check_cost COMMAND test_vs_check_cost)

add_executable(test_vs_saved_graphs test_vs_saved_graphs.cpp)
target_include_directories(test_vs_saved_graphs PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_saved_graphs PRIVATE okay::engine)
target_compile_definitions(test_vs_saved_graphs PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_saved_graphs COMMAND test_vs_saved_graphs)

# OkayBuilder (docs/design/okaybuilder.md): Stage 0's cost of one case and same-case-twice; Stage 1's names and records; Stage 3's
# rules, body language, setups, resolver, writer, gate and the generated graphs (goldens in tests/golden/okaybuilder/, test rules in
# tests/builder/).
add_executable(test_vs_builder test_vs_builder.cpp)
target_include_directories(test_vs_builder PRIVATE ${CMAKE_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_builder PRIVATE okay::engine)
target_compile_definitions(test_vs_builder PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_builder COMMAND test_vs_builder)

add_executable(test_vs_search_connect test_vs_search_connect.cpp)
target_include_directories(test_vs_search_connect PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_search_connect PRIVATE okay::engine)
add_test(NAME vs_search_connect COMMAND test_vs_search_connect)

add_executable(test_vs_quick_blocks test_vs_quick_blocks.cpp)
target_include_directories(test_vs_quick_blocks PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_vs_quick_blocks PRIVATE okay::engine)
add_test(NAME vs_quick_blocks COMMAND test_vs_quick_blocks)

# Beginner layer of the Modeling window as pure data (editor/ModelingEasy.hpp): plain names, banned-jargon check, hints, quick actions, recent tools, click counts.
add_executable(test_modeling_easy test_modeling_easy.cpp)
target_include_directories(test_modeling_easy PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_modeling_easy PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME modeling_easy COMMAND test_modeling_easy)

# One-click starter models (editor/ModelingStarters.hpp) built headlessly: closed, sane size, a colour per face.
add_executable(test_modeling_starters test_modeling_starters.cpp)
target_include_directories(test_modeling_starters PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_modeling_starters PRIVATE okay::engine)
add_test(NAME modeling_starters COMMAND test_modeling_starters)

# The beginner tools mapped onto the engine's own mesh operations (editor/ModelingEasyOps.hpp), run headless on real meshes.
add_executable(test_modeling_easy_ops test_modeling_easy_ops.cpp)
target_include_directories(test_modeling_easy_ops PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_modeling_easy_ops PRIVATE okay::engine)
add_test(NAME modeling_easy_ops COMMAND test_modeling_easy_ops)

# The Modeling window as data (editor/ModelingToolIndex.hpp): pages by job, every tool once, search by name and alias.
# Also reads editor/main.cpp: a button added to the window without an index entry fails (OKAY_SOURCE_DIR).
add_executable(test_modeling_tool_index test_modeling_tool_index.cpp)
target_include_directories(test_modeling_tool_index PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_modeling_tool_index PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME modeling_tool_index COMMAND test_modeling_tool_index)

# The Lighting window (editor/LightingPanelModel.hpp): a renderer's caveat only while that renderer draws the views. Also reads
# editor/main.cpp (OKAY_SOURCE_DIR): the window keeps the Inspector's rows and headers, and every setting it had.
add_executable(test_lighting_panel_model test_lighting_panel_model.cpp)
target_include_directories(test_lighting_panel_model PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_lighting_panel_model PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME lighting_panel_model COMMAND test_lighting_panel_model)

# Fold state and width maths of the Modeling window's page list (editor/ModelingSidebar.hpp), its settings key and strip labels.
add_executable(test_modeling_sidebar test_modeling_sidebar.cpp)
target_include_directories(test_modeling_sidebar PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_compile_definitions(test_modeling_sidebar PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME modeling_sidebar COMMAND test_modeling_sidebar)

add_executable(test_vs_pan test_vs_pan.cpp)
target_include_directories(test_vs_pan PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME vs_pan COMMAND test_vs_pan)
# Easier canvas use: auto-connect, place beside, split a wire, delete and rejoin, start screen, hints, plain words.
foreach(vs_usage_test vs_easy_ops vs_start vs_hints vs_plain_words vs_what_happened)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_${vs_usage_test}.cpp)
        add_executable(test_${vs_usage_test} test_${vs_usage_test}.cpp)
        target_include_directories(test_${vs_usage_test} PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
        target_link_libraries(test_${vs_usage_test} PRIVATE okay::engine)
        add_test(NAME ${vs_usage_test} COMMAND test_${vs_usage_test})
    endif()
endforeach()

# Camera upgrade (docs/gameplay/cameras.md): the pure camera maths over simulated frames at 30, 60 and 144 fps.
add_executable(test_camera_math test_camera_math.cpp)
target_link_libraries(test_camera_math PRIVATE okay::engine)
add_test(NAME camera_math COMMAND test_camera_math)

# Camera rigs over simulated frames (docs/gameplay/cameras.md): follow, zones, look ahead, groups, collision, blends, effects, 2D, saves.
add_executable(test_camera_rig test_camera_rig.cpp)
target_link_libraries(test_camera_rig PRIVATE okay::engine)
target_compile_definitions(test_camera_rig PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME camera_rig COMMAND test_camera_rig)

# Area 4 fixes (claude2/area4-chars-2): click-to-move camera below y = 0, remote copies leave the main camera alone,
# the dolly cart's position, ends, facing and metre speed, click-to-move ground picking and giving up when stuck.
add_executable(test_char_cam_fixes test_char_cam_fixes.cpp)
target_link_libraries(test_char_cam_fixes PRIVATE okay::engine)
add_test(NAME char_cam_fixes COMMAND test_char_cam_fixes)

# Water visuals: shading maths, ring grid, depth colour, foam, ripples, splashes, underwater, presets, pictures (docs/rendering/terrain_water.md).
add_executable(test_water_visuals test_water_visuals.cpp)
target_link_libraries(test_water_visuals PRIVATE okay::engine)
target_include_directories(test_water_visuals PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME water_visuals COMMAND test_water_visuals)

# Water pictures, example scenes (examples/water/) and speed numbers. A tool, not a test.
add_executable(water_shot water_shot.cpp)
target_link_libraries(water_shot PRIVATE okay::engine)
target_include_directories(water_shot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Headless pictures of the lighting test scenes (a tool, not a test). docs/rendering/lighting.md
add_executable(lighting_shot lighting_shot.cpp)
target_link_libraries(lighting_shot PRIVATE okay::engine)

add_executable(test_lighting_upgrade test_lighting_upgrade.cpp)
target_link_libraries(test_lighting_upgrade PRIVATE okay::engine)
add_test(NAME lighting_upgrade COMMAND test_lighting_upgrade)

add_executable(test_d3d11_layout test_d3d11_layout.cpp)
target_link_libraries(test_d3d11_layout PRIVATE okay::engine)
add_test(NAME d3d11_layout COMMAND test_d3d11_layout)
# Wind field maths: noise, gusts, zones, blending, curve (docs/gameplay/wind.md)
add_executable(test_wind_field test_wind_field.cpp)
target_link_libraries(test_wind_field PRIVATE okay::engine)
add_test(NAME wind_field COMMAND test_wind_field)

# Wind components in a scene: zones, particles, drag, sway, foliage, cable, sound, save/load (docs/gameplay/wind.md)
add_executable(test_wind test_wind.cpp)
target_link_libraries(test_wind PRIVATE okay::engine)
add_test(NAME wind COMMAND test_wind)
# okay::tex, our own texture library (docs/rendering/own_texture_library.md). Pure CPU, deterministic.
foreach(_t IN ITEMS mip atlas convert bc dds_stream dds_load)
    add_executable(test_tex_${_t} test_tex_${_t}.cpp)
    target_link_libraries(test_tex_${_t} PRIVATE okay::engine)
    add_test(NAME tex_${_t} COMMAND test_tex_${_t} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(tex_${_t} PROPERTIES TIMEOUT 240)
endforeach()
# The OpenGL renderer uploading .dds files and compressed import copies, on Mesa llvmpipe through EGL (SKIPPED without one).
add_executable(test_gl_dds_upload test_gl_dds_upload.cpp)
target_link_libraries(test_gl_dds_upload PRIVATE okay::engine ${CMAKE_DL_LIBS})
add_test(NAME gl_dds_upload COMMAND test_gl_dds_upload WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(gl_dds_upload PROPERTIES TIMEOUT 240)
# One shared texture asset for every renderer: handles through AssetManager, hot reload, settings, gamma-correct mips, memory count and budget.
add_executable(test_texture_asset test_texture_asset.cpp)
target_link_libraries(test_texture_asset PRIVATE okay::engine)
add_test(NAME texture_asset COMMAND test_texture_asset)
set_tests_properties(texture_asset PROPERTIES TIMEOUT 240)
# The OpenGL renderer drawing from the shared texture asset: our own mip chain, hot reload re-upload, anisotropy, freeing (Mesa llvmpipe through EGL; SKIPPED without one).
add_executable(test_gl_texture_asset test_gl_texture_asset.cpp)
target_link_libraries(test_gl_texture_asset PRIVATE okay::engine ${CMAKE_DL_LIBS})
add_test(NAME gl_texture_asset COMMAND test_gl_texture_asset WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(gl_texture_asset PROPERTIES TIMEOUT 240)

# Colliders behave as the shapes they are (not boxes): Cylinder, Cone, Convex Hull, Compound, Plane, Heightfield, 2D polygon / capsule / composite.
add_executable(test_collider_shapes test_collider_shapes.cpp)
target_link_libraries(test_collider_shapes PRIVATE okay::engine)
add_test(NAME collider_shapes COMMAND test_collider_shapes)

# Ctrl+S / Ctrl+Shift+S / Ctrl+Alt+S decisions (editor/SaveShortcutModel.hpp, no ImGui, header-only).
add_executable(test_save_shortcut_model test_save_shortcut_model.cpp)
target_include_directories(test_save_shortcut_model PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME save_shortcut_model COMMAND test_save_shortcut_model)

add_executable(test_vs_pan_model test_vs_pan_model.cpp)
target_include_directories(test_vs_pan_model PRIVATE ${CMAKE_SOURCE_DIR}/editor)
add_test(NAME vs_pan_model COMMAND test_vs_pan_model)

add_executable(test_ledge_hands_ik test_ledge_hands_ik.cpp)
target_link_libraries(test_ledge_hands_ik PRIVATE okay::engine)
add_test(NAME ledge_hands_ik COMMAND test_ledge_hands_ik)

add_executable(test_damage test_damage.cpp)
target_link_libraries(test_damage PRIVATE okay::engine)
add_test(NAME damage COMMAND test_damage)
# Collider shapes under bad input: NaN / huge numbers, flat or tiny hulls, empty or over-large compounds and grids, scale, order.
add_executable(test_collider_hardening test_collider_hardening.cpp)
target_link_libraries(test_collider_hardening PRIVATE okay::engine)
add_test(NAME collider_hardening COMMAND test_collider_hardening)
add_executable(test_anim_quat_slerp test_anim_quat_slerp.cpp)
target_link_libraries(test_anim_quat_slerp PRIVATE okay::engine)
add_test(NAME anim_quat_slerp COMMAND test_anim_quat_slerp)
# okay_run: plays a scene headless with scripted input and writes a per-frame trace, the log and pictures
# (scripts/okay_run.py drives it; docs/process/okay_run.md). A tool, not a test; tests/scripts/test_okay_run.py checks it.
add_executable(okay_run okay_run.cpp ${PROJECT_SOURCE_DIR}/editor/ExampleScenes.cpp)
target_include_directories(okay_run PRIVATE ${PROJECT_SOURCE_DIR}/editor)
target_link_libraries(okay_run PRIVATE okay_editor_core okay::engine)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME okay_run_selftest COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/scripts/test_okay_run.py $<TARGET_FILE:okay_run>)
    set_tests_properties(okay_run_selftest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()

# The Vehicle Controller Inspector pure decisions (editor/VehicleEditorModel.hpp, UI-library free).
add_executable(test_vehicle_editor_model test_vehicle_editor_model.cpp)
target_include_directories(test_vehicle_editor_model PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_vehicle_editor_model PRIVATE okay::engine)
add_test(NAME vehicle_editor_model COMMAND test_vehicle_editor_model)
add_executable(test_camera_robust test_camera_robust.cpp)
target_link_libraries(test_camera_robust PRIVATE okay::engine)
add_test(NAME camera_robust COMMAND test_camera_robust)

# Controller audit, Simple view model and frame-rate check (claude/controller-1)
add_executable(test_controller_tuning test_controller_tuning.cpp)
target_link_libraries(test_controller_tuning PRIVATE okay::engine)
add_test(NAME controller_tuning COMMAND test_controller_tuning)

# #888 Grok findings 145, 146, 153, 155 (claude2/grok-145-146-153-155): particle replay, terrain resample, lights under
# inactive parents, reverse one-shot animation end.
add_executable(test_grok_145_146_153_155 test_grok_145_146_153_155.cpp)
target_link_libraries(test_grok_145_146_153_155 PRIVATE okay::engine)
add_test(NAME grok_145_146_153_155 COMMAND test_grok_145_146_153_155)
# Foundation item 10: built-in controllers read named actions, so rebinding reaches them
add_executable(test_controller_actions test_controller_actions.cpp)
target_link_libraries(test_controller_actions PRIVATE okay::engine)
add_test(NAME controller_actions COMMAND test_controller_actions)
add_executable(test_controller_feel2 test_controller_feel2.cpp)
target_link_libraries(test_controller_feel2 PRIVATE okay::engine)
add_test(NAME controller_feel2 COMMAND test_controller_feel2)

# One rebinding store for InputActions and the typed ActionSet (duplicate audit #422, item 2).
add_executable(test_input_one_store test_input_one_store.cpp)
target_link_libraries(test_input_one_store PRIVATE okay::engine)
add_test(NAME input_one_store COMMAND test_input_one_store)

# Our own glTF 1.0 reader (docs/content/model_readers.md, section glTF 1.0): files built in memory with hand-computed values,
# the binary form, external files and the folder rule, refusals and the import seam; the hostile test builds without the
# engine library (so it can be built by hand under -fsanitize=address,undefined); the default test fails if
# -DOKAY_OWN_GLTF1=ON stops making the reader the default; the samples test imports examples/own_readers/box_v1.gltf / .glb.
add_executable(test_gltf1_reader test_gltf1_reader.cpp)
target_link_libraries(test_gltf1_reader PRIVATE okay::engine)
add_test(NAME gltf1_reader COMMAND test_gltf1_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_gltf1_hostile test_gltf1_hostile.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/Gltf1Reader.cpp)
target_include_directories(test_gltf1_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render)
target_compile_definitions(test_gltf1_hostile PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME gltf1_hostile COMMAND test_gltf1_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(gltf1_hostile PROPERTIES TIMEOUT 600)
add_executable(test_own_gltf1_default test_own_gltf1_default.cpp)
target_link_libraries(test_own_gltf1_default PRIVATE okay::engine)
if(OKAY_OWN_GLTF1)
    target_compile_definitions(test_own_gltf1_default PRIVATE OKAY_EXPECT_OWN_GLTF1)
endif()
add_test(NAME own_gltf1_default COMMAND test_own_gltf1_default WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_own_gltf1_samples test_own_gltf1_samples.cpp)
target_link_libraries(test_own_gltf1_samples PRIVATE okay::engine)
target_compile_definitions(test_own_gltf1_samples PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME own_gltf1_samples COMMAND test_own_gltf1_samples WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Our own OpenGEX and MDL (Quake 1 / Half-Life 1) readers (docs/content/model_readers.md, sections OpenGEX and MDL): one test per
# reader on SYNTHETIC files built in memory (tests/e4_fixtures.hpp), one standalone hostile-input + budget + mutation-fuzz test for
# both (reader sources only, so it can also be built by hand under -fsanitize=address,undefined,float-cast-overflow;
# OKAY_READER_FUZZ_ITERS raises the sweep; with OKAY_MODEL_CORPUS set the real files are read and fuzzed too), the import seam
# routing, the build-default check and the sample files in examples/own_readers.
function(okay_e4_reader_test name src)
    add_executable(test_${name} test_${name}.cpp ${PROJECT_SOURCE_DIR}/engine/src/Render/${src})
    target_include_directories(test_${name} PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render ${PROJECT_SOURCE_DIR}/engine/src/Core)
    target_compile_definitions(test_${name} PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND test_${name} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endfunction()
okay_e4_reader_test(ogex_reader OgexReader.cpp)
okay_e4_reader_test(mdl_reader MdlReader.cpp)
# Our own SIB (Silo) reader (docs/content/model_readers.md, section SIB): synthetic files with hand-computed values, instances, every
# truncation, a mutation sweep and budgets (sib_reader), and the import seam plus, with OKAY_MODEL_CORPUS set, the one real file (sib_import).
okay_e4_reader_test(sib_reader SibReader.cpp)   # reader source only, so it can also be built by hand under the sanitizers
set_tests_properties(sib_reader PROPERTIES TIMEOUT 600)
add_executable(test_sib_import test_sib_import.cpp)
target_link_libraries(test_sib_import PRIVATE okay::engine)
if(OKAY_OWN_SIB)
    target_compile_definitions(test_sib_import PRIVATE OKAY_EXPECT_OWN_SIB)
endif()
add_test(NAME sib_import COMMAND test_sib_import WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_e4_hostile test_e4_hostile.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/OgexReader.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Render/MdlReader.cpp)
target_include_directories(test_e4_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/include ${PROJECT_SOURCE_DIR}/engine/src/Render ${PROJECT_SOURCE_DIR}/engine/src/Core)
target_compile_definitions(test_e4_hostile PRIVATE OKAY_STANDALONE_TEST OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME e4_hostile COMMAND test_e4_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(e4_hostile PROPERTIES TIMEOUT 600)
add_executable(test_own_dispatch_e4 test_own_dispatch_e4.cpp)
target_link_libraries(test_own_dispatch_e4 PRIVATE okay::engine)
add_executable(test_own_e4_default test_own_e4_default.cpp)
target_link_libraries(test_own_e4_default PRIVATE okay::engine)
foreach(_t test_own_dispatch_e4 test_own_e4_default)
    if(OKAY_OWN_OPENGEX)
        target_compile_definitions(${_t} PRIVATE OKAY_EXPECT_OWN_OPENGEX)
    endif()
    if(OKAY_OWN_MDL)
        target_compile_definitions(${_t} PRIVATE OKAY_EXPECT_OWN_MDL)
    endif()
endforeach()
add_test(NAME own_dispatch_e4 COMMAND test_own_dispatch_e4 WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME own_e4_default COMMAND test_own_e4_default WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# `test_own_e4_samples --write <dir>` rewrites the two .mdl sample files from the fixtures.
add_executable(test_own_e4_samples test_own_e4_samples.cpp)
target_link_libraries(test_own_e4_samples PRIVATE okay::engine)
target_compile_definitions(test_own_e4_samples PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME own_e4_samples COMMAND test_own_e4_samples WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Our own Quake III map reader (docs/content/model_readers.md, section Q3BSP): synthetic maps built in memory with hand-computed
# values, the hostile-input and budget test (with OKAY_MODEL_CORPUS set it also reads and fuzzes the corpus map), the import seam
# routing (slot 42) with the build-default check, and the sample maps in examples/own_readers (scripts/gen_q3bsp_samples.py).
add_executable(test_q3bsp_reader test_q3bsp_reader.cpp)
target_link_libraries(test_q3bsp_reader PRIVATE okay::engine)
add_test(NAME q3bsp_reader COMMAND test_q3bsp_reader WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_q3bsp_hostile test_q3bsp_hostile.cpp)
target_link_libraries(test_q3bsp_hostile PRIVATE okay::engine)
target_include_directories(test_q3bsp_hostile PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/Render ${PROJECT_SOURCE_DIR}/engine/src/Core)
add_test(NAME q3bsp_hostile COMMAND test_q3bsp_hostile WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(q3bsp_hostile PROPERTIES TIMEOUT 900)
add_executable(test_own_q3bsp_dispatch test_own_q3bsp_dispatch.cpp)
target_link_libraries(test_own_q3bsp_dispatch PRIVATE okay::engine)
if(OKAY_OWN_Q3BSP)
    target_compile_definitions(test_own_q3bsp_dispatch PRIVATE OKAY_EXPECT_OWN_Q3BSP)
endif()
add_test(NAME own_q3bsp_dispatch COMMAND test_own_q3bsp_dispatch WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(test_own_q3bsp_samples test_own_q3bsp_samples.cpp)
target_link_libraries(test_own_q3bsp_samples PRIVATE okay::engine)
target_compile_definitions(test_own_q3bsp_samples PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME own_q3bsp_samples COMMAND test_own_q3bsp_samples WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

add_executable(test_vs_editor_bugs test_vs_editor_bugs.cpp)
target_include_directories(test_vs_editor_bugs PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_editor_bugs PRIVATE okay::engine)
target_compile_definitions(test_vs_editor_bugs PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_editor_bugs COMMAND test_vs_editor_bugs)
# One hostile-input battery over all six late own readers (glTF 1.0, OpenGEX, MDL, Q3BSP, IQM, COB): every truncation, every 32-bit word set to lying
# values, bit flips, overlapping blocks, garbage with and without magic, deep nesting; time and counted-memory limits (tests/test_own_readers_sweep.cpp).
add_executable(test_own_readers_sweep test_own_readers_sweep.cpp)
target_link_libraries(test_own_readers_sweep PRIVATE okay::engine)
target_include_directories(test_own_readers_sweep PRIVATE ${PROJECT_SOURCE_DIR}/engine/src/Render ${PROJECT_SOURCE_DIR}/engine/src/Core)
add_test(NAME own_readers_sweep COMMAND test_own_readers_sweep WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(own_readers_sweep PROPERTIES TIMEOUT 900)

# Table-driven right-answer checks for Visual Script nodes that had only an "it does something" test.
add_executable(test_vs_node_values test_vs_node_values.cpp)
target_include_directories(test_vs_node_values PRIVATE ${CMAKE_SOURCE_DIR}/editor ${OKAY_UI_COMPAT_INCLUDE})
target_link_libraries(test_vs_node_values PRIVATE okay::engine)
target_compile_definitions(test_vs_node_values PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_node_values COMMAND test_vs_node_values)

# Nodes that use "the way this object faces" agree with Look At (-Z, the camera / controller convention).
add_executable(test_vs_facing test_vs_facing.cpp)
target_link_libraries(test_vs_facing PRIVATE okay::engine)
target_compile_definitions(test_vs_facing PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME vs_facing COMMAND test_vs_facing)

# grok/core-1: area 1 core gaps. Additive block so another branch can keep its own registration at the end.
add_executable(test_dataasset_file_appears test_dataasset_file_appears.cpp)
target_link_libraries(test_dataasset_file_appears PRIVATE okay::engine)
add_test(NAME dataasset_file_appears COMMAND test_dataasset_file_appears)

add_executable(test_asset_guid_stable test_asset_guid_stable.cpp)
target_link_libraries(test_asset_guid_stable PRIVATE okay::engine)
add_test(NAME asset_guid_stable COMMAND test_asset_guid_stable)

add_executable(test_model_deps test_model_deps.cpp)
target_link_libraries(test_model_deps PRIVATE okay::engine)
add_test(NAME model_deps COMMAND test_model_deps)

add_executable(test_dataasset_reload_changed test_dataasset_reload_changed.cpp)
target_link_libraries(test_dataasset_reload_changed PRIVATE okay::engine)
add_test(NAME dataasset_reload_changed COMMAND test_dataasset_reload_changed)

add_executable(test_save_export_legacy test_save_export_legacy.cpp)
target_link_libraries(test_save_export_legacy PRIVATE okay::engine)
add_test(NAME save_export_legacy COMMAND test_save_export_legacy)

add_executable(test_thumb_data test_thumb_data.cpp)
target_link_libraries(test_thumb_data PRIVATE okay::engine)
add_test(NAME thumb_data COMMAND test_thumb_data)

add_executable(test_profiler_jobs test_profiler_jobs.cpp)
target_link_libraries(test_profiler_jobs PRIVATE okay::engine)
target_compile_definitions(test_profiler_jobs PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME profiler_jobs COMMAND test_profiler_jobs)

add_executable(test_engine_bus test_engine_bus.cpp)
target_link_libraries(test_engine_bus PRIVATE okay::engine)
add_test(NAME engine_bus COMMAND test_engine_bus)

add_executable(test_job_steal test_job_steal.cpp)
target_link_libraries(test_job_steal PRIVATE okay::engine)
add_test(NAME job_steal COMMAND test_job_steal)

add_executable(test_dir_watch test_dir_watch.cpp)
target_link_libraries(test_dir_watch PRIVATE okay::engine)
add_test(NAME dir_watch COMMAND test_dir_watch)

# grok/core-2: scene files keep an asset GUID beside the path.
add_executable(test_scene_asset_guid test_scene_asset_guid.cpp)
target_link_libraries(test_scene_asset_guid PRIVATE okay::engine)
add_test(NAME scene_asset_guid COMMAND test_scene_asset_guid)

add_executable(test_text_shape test_text_shape.cpp)
target_link_libraries(test_text_shape PRIVATE okay::engine)
target_compile_definitions(test_text_shape PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME text_shape COMMAND test_text_shape)

# Grok physics: capsule character push-out, joints linked by object, shape casts that return every hit, closest point.
add_executable(test_physics_grok test_physics_grok.cpp)
target_link_libraries(test_physics_grok PRIVATE okay::engine)
add_test(NAME physics_grok COMMAND test_physics_grok)

# Grok input, on the ActionSet path: axial dead zone, per-set press buffer, Controls rows, smooth per controller.
add_executable(test_input_grok test_input_grok.cpp)
target_link_libraries(test_input_grok PRIVATE okay::engine)
target_include_directories(test_input_grok PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME input_grok COMMAND test_input_grok)

# The launcher's Command line page rules (launcher/CommandLine.cpp, no ImGui): words and the argument list (no shell), Tab
# completion from okay's own command table, history, streaming output from a running program, Stop, and the page layout.
add_executable(test_launcher_cli test_launcher_cli.cpp ${CMAKE_SOURCE_DIR}/launcher/CommandLine.cpp ${CMAKE_SOURCE_DIR}/launcher/Terminal.cpp
               ${CMAKE_SOURCE_DIR}/tools/okay-cli/CommandTable.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/CommandInput.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
target_compile_features(test_launcher_cli PRIVATE cxx_std_17)
target_include_directories(test_launcher_cli PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/tools/okay-cli
                           ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME launcher_cli COMMAND test_launcher_cli)
set_tests_properties(launcher_cli PROPERTIES TIMEOUT 120)
# The Command line page's terminal (launcher/Terminal.cpp, ShellSession in launcher/CommandLine.cpp, okaycli::Pty): the VT
# parser against byte streams, resizing, selection and copy, the key-to-sequence mapping, and a real /bin/sh on a pseudo
# terminal (printf, echo, the folder, Tools first on PATH, resize, Ctrl+C stopping sleep, exit). The pty part is POSIX only.
add_executable(test_launcher_terminal test_launcher_terminal.cpp ${CMAKE_SOURCE_DIR}/launcher/CommandLine.cpp ${CMAKE_SOURCE_DIR}/launcher/Terminal.cpp
               ${CMAKE_SOURCE_DIR}/tools/okay-cli/CommandTable.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/CommandInput.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
target_compile_features(test_launcher_terminal PRIVATE cxx_std_17)
target_include_directories(test_launcher_terminal PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/tools/okay-cli
                           ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME launcher_terminal COMMAND test_launcher_terminal)
set_tests_properties(launcher_terminal PROPERTIES TIMEOUT 120)

# The launcher's system tray (launcher/TrayLogic.hpp: X / minimize / tray menu / double-click / Explorer restart / the
# slower loop while hidden, through a fake shell) and where its chat is drawn (launcher/ChatPlacement.hpp: in, out,
# closed means in, remembered geometry, one chat view drawn in both places). Headless; no SDL or ImGui.
add_executable(test_launcher_tray test_launcher_tray.cpp)
target_compile_features(test_launcher_tray PRIVATE cxx_std_17)
target_include_directories(test_launcher_tray PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_launcher_tray PRIVATE OKAY_LAUNCHER_MAIN="${CMAKE_SOURCE_DIR}/launcher/main.cpp")
add_test(NAME launcher_tray COMMAND test_launcher_tray)
set_tests_properties(launcher_tray PROPERTIES TIMEOUT 60)

# The launcher's desktop notifications (launcher/DesktopNotify.hpp): pop-up, in-app or tab only (focus, the switches,
# Do not disturb, presence, blocked and muted senders), bursts, rate limits, the one-at-a-time queue, once per version,
# where a click goes, and the tray balloon's messages (launcher/TrayLogic.hpp). Headless; no SDL, ImGui or Win32.
add_executable(test_launcher_notify test_launcher_notify.cpp)
target_compile_features(test_launcher_notify PRIVATE cxx_std_17)
target_include_directories(test_launcher_notify PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
add_test(NAME launcher_notify COMMAND test_launcher_notify)
set_tests_properties(launcher_notify PROPERTIES TIMEOUT 60)
# The chat window's Friends list (launcher/FriendsList.hpp): grouping, the friend menu, status, layout. Headless.
add_executable(test_launcher_friends test_launcher_friends.cpp)
target_compile_features(test_launcher_friends PRIVATE cxx_std_17)
target_include_directories(test_launcher_friends PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_definitions(test_launcher_friends PRIVATE OKAY_LAUNCHER_MAIN="${CMAKE_SOURCE_DIR}/launcher/main.cpp")
add_test(NAME launcher_friends COMMAND test_launcher_friends)
set_tests_properties(launcher_friends PROPERTIES TIMEOUT 60)

# Browser (page engine, engine/include/okay/Browser/): the HTML reader's trees, the CSS cascade, layout positions and line
# breaks, addresses and a tab's navigation, hostile input, round 3's tables / gradients / margins / counters (browser_layout3),
# WOFF fonts (browser_webfont) and browser plugins (browser_plugins), step 2's game packs and launch rules (browser_game), and round 2's
# page JavaScript (browser_script: the DOM binding, events, timers, budget). They link only okay_browser (standard library
# and okay_js).
foreach(_bt browser_html browser_css browser_layout browser_layout2 browser_layout3 browser_style3 browser_webfont browser_plugins browser_url browser_hostile browser_game browser_profile browser_forms browser_script)
    add_executable(test_${_bt} test_${_bt}.cpp)
    target_include_directories(test_${_bt} PRIVATE ${CMAKE_SOURCE_DIR}/tests ${CMAKE_SOURCE_DIR}/launcher)   # launcher/BrowserPage.hpp: the link rule
    target_link_libraries(test_${_bt} PRIVATE okay::browser)
    add_test(NAME ${_bt} COMMAND test_${_bt})
endforeach()
# Brotli (RFC 7932, engine/include/okay/Core/Brotli.hpp): the decoder's tables against the RFC, the RFC's examples, hand-built
# streams (tests/brotli_writer.hpp) and hostile input. browser_webfont also builds WOFF2 files from assets/fonts/DejaVuSans.ttf.
add_executable(test_brotli test_brotli.cpp)
target_include_directories(test_brotli PRIVATE ${CMAKE_SOURCE_DIR}/tests)
target_link_libraries(test_brotli PRIVATE okay::brotli)
add_test(NAME brotli COMMAND test_brotli)
target_compile_definitions(test_browser_webfont PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
# Round 3: browser plugins also go through the shared plugin registry (editor/PluginRegistry.hpp; shared/BrowserPluginCommands.hpp).
target_sources(test_browser_plugins PRIVATE ${CMAKE_SOURCE_DIR}/editor/PluginRegistry.cpp ${CMAKE_SOURCE_DIR}/editor/ScriptIde.cpp)
target_include_directories(test_browser_plugins PRIVATE ${CMAKE_SOURCE_DIR}/editor ${CMAKE_SOURCE_DIR}/shared)
if(TARGET Threads::Threads)
    target_link_libraries(test_browser_plugins PRIVATE Threads::Threads)
endif()
add_executable(test_editor_preview_framing test_editor_preview_framing.cpp)   # editor/PreviewFraming.hpp: thumbnail and Animation preview framing
target_include_directories(test_editor_preview_framing PRIVATE ${CMAKE_SOURCE_DIR}/editor)
target_link_libraries(test_editor_preview_framing PRIVATE okay::engine)
add_test(NAME editor_preview_framing COMMAND test_editor_preview_framing)
# The device simulator's engine side (okay/Core/DeviceStatus.hpp, okay/Scene/SceneDeviceEvents.hpp): the status read by OkayScript through
# the shared script table, the accelerometer through Input, and on_application_pause / on_low_memory / on_device_button reaching scripts.
add_executable(test_device_events test_device_events.cpp)
target_link_libraries(test_device_events PRIVATE okay::engine)
add_test(NAME device_events COMMAND test_device_events)

# OkayShader's MSL emitter and the RHI's MSL checks (golden text + our structural check; Apple's compiler is not here).
add_executable(test_okayshader_msl test_okayshader_msl.cpp)
target_link_libraries(test_okayshader_msl PRIVATE okay::engine)
target_compile_definitions(test_okayshader_msl PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okayshader_msl COMMAND test_okayshader_msl)
# SPIR-V (Spirv.hpp): OkayShader's binary output and the RHI's hand-built stages against our own checker and hand-worked
# goldens (no GPU, no other project's tools). docs/rendering/rhi.md "Vulkan".
add_executable(test_okayshader_spirv test_okayshader_spirv.cpp)
target_link_libraries(test_okayshader_spirv PRIVATE okay::engine)
target_compile_definitions(test_okayshader_spirv PRIVATE OKAY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME okayshader_spirv COMMAND test_okayshader_spirv)
# The Metal RHI backend's Apple-free tables (MetalTables.hpp); MetalDevice.mm itself is written, not compiled (no Mac).
add_executable(test_rhi_metal_tables test_rhi_metal_tables.cpp)
target_link_libraries(test_rhi_metal_tables PRIVATE okay::engine)
add_test(NAME rhi_metal_tables COMMAND test_rhi_metal_tables)
add_executable(test_rhi_pixel_blit test_rhi_pixel_blit.cpp)
target_link_libraries(test_rhi_pixel_blit PRIVATE okay::engine)
add_test(NAME rhi_pixel_blit COMMAND test_rhi_pixel_blit)
# OkayLive round 1 (module:stream, docs/engine/okaylive_plan.md): the event model, the simulator, the command parser,
# cooldowns and moderation, the viewer table, the hub, and a 100k-message stress run. Pure logic: built from the stream
# sources alone (not okay::engine), so these tests build in seconds.
set(OKAY_STREAM_TEST_SOURCES
    ${PROJECT_SOURCE_DIR}/engine/src/Stream/StreamEvents.cpp ${PROJECT_SOURCE_DIR}/engine/src/Stream/StreamText.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Stream/StreamCommands.cpp ${PROJECT_SOURCE_DIR}/engine/src/Stream/StreamModeration.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Stream/ViewerTable.cpp ${PROJECT_SOURCE_DIR}/engine/src/Stream/SimProvider.cpp
    ${PROJECT_SOURCE_DIR}/engine/src/Stream/StreamHub.cpp)
add_library(okay_stream_testlib STATIC ${OKAY_STREAM_TEST_SOURCES})
target_compile_features(okay_stream_testlib PUBLIC cxx_std_17)
target_include_directories(okay_stream_testlib PUBLIC ${PROJECT_SOURCE_DIR}/engine/include)
foreach(_okl events sim parser rules viewers hub stress)
    add_executable(test_okaylive_${_okl} test_okaylive_${_okl}.cpp)
    target_link_libraries(test_okaylive_${_okl} PRIVATE okay_stream_testlib)
    add_test(NAME okaylive_${_okl} COMMAND test_okaylive_${_okl})
endforeach()

# The shared Mobile layer (feature map 37.10): app lifecycle and run state, platform events into DeviceStatus, the services seam and
# its desktop defaults, orientation / permission / vibration / safe-area rules, the phone tier in okay::hw, the Mobile settings and
# their checks, the battery rule, phone folders, the asset reader seam and the Device.* script calls.
add_executable(test_mobile test_mobile.cpp)
target_link_libraries(test_mobile PRIVATE okay::engine)
add_test(NAME mobile COMMAND test_mobile)

# OkayConsole's system services (console/system, docs/platform/okayconsole.md "System services"): power actions and
# their confirmation, battery state, the idle timer, start at sign-in through a fake registry, the boot-loop guard, the
# escape holds with fake time and pads, and the notifications (okay::feed::Feed, shared/NotificationFeed.hpp, also the
# launcher's bell). Headless; no Win32.
if(TARGET okayconsole_system AND NOT WIN32)
    add_executable(test_okayconsole_system test_okayconsole_system.cpp)
    # okay_input: the test reads okay/Input/Input.hpp, which moved to okayinput/ in OkayInput stage 4 (#1494).
    target_link_libraries(test_okayconsole_system PRIVATE okayconsole_system okay_input)
    add_test(NAME okayconsole_system COMMAND test_okayconsole_system)
    set_tests_properties(okayconsole_system PROPERTIES TIMEOUT 60)
endif()

# OkayConsole stage 2 (console/src/Pages.hpp, docs/platform/okayconsole.md): the Friends, Messages and Store pages and the install
# queue's rows, headless; the on-screen keyboard the console types with (shared/OnScreenKeyboard.hpp, also the editor's phone
# keyboard's rows); and the download queue the launcher and OkayConsole share (shared/DownloadQueue.cpp, a fake fetch, threads:
# not built for Windows).
add_executable(test_okayconsole_pages test_okayconsole_pages.cpp)
target_include_directories(test_okayconsole_pages PRIVATE ${CMAKE_SOURCE_DIR}/console/src ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/engine/include)
target_compile_features(test_okayconsole_pages PRIVATE cxx_std_17)
add_test(NAME okayconsole_pages COMMAND test_okayconsole_pages)
add_executable(test_onscreen_keyboard test_onscreen_keyboard.cpp)
target_include_directories(test_onscreen_keyboard PRIVATE ${CMAKE_SOURCE_DIR}/shared)
target_compile_features(test_onscreen_keyboard PRIVATE cxx_std_17)
add_test(NAME onscreen_keyboard COMMAND test_onscreen_keyboard)
# The launcher and OkayConsole as one experience (docs/platform/okayconsole.md "One experience"): the program link (one copy of each,
# the hand-off notes, Console mode / Return to desktop / Exit), the cross-program file lock (no lost update on launcher.cfg and
# playtime.txt), one download queue for both (two in-process queues on one folder, a fake fetch), a detached game outliving its
# starter, a sign-out seen by the other program, the shared notifications file and the news cards. Threads: not built for Windows.
if(TARGET okay::engine AND NOT WIN32)
    add_executable(test_program_link test_program_link.cpp ${CMAKE_SOURCE_DIR}/shared/ProgramLink.cpp ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp
        ${CMAKE_SOURCE_DIR}/shared/DownloadQueue.cpp ${CMAKE_SOURCE_DIR}/shared/GameLibrary.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
    target_include_directories(test_program_link PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/tools/okay-cli ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_program_link PRIVATE okay::engine)
    target_compile_features(test_program_link PRIVATE cxx_std_17)
    add_test(NAME program_link COMMAND test_program_link)
    set_tests_properties(program_link PROPERTIES TIMEOUT 120)
endif()
if(TARGET okay::engine AND NOT WIN32)
    add_executable(test_download_queue test_download_queue.cpp ${CMAKE_SOURCE_DIR}/shared/DownloadQueue.cpp ${CMAKE_SOURCE_DIR}/shared/FileLock.cpp ${CMAKE_SOURCE_DIR}/tools/okay-cli/Process.cpp)
    target_include_directories(test_download_queue PRIVATE ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/tools/okay-cli ${CMAKE_SOURCE_DIR}/engine/include)
    target_link_libraries(test_download_queue PRIVATE okay::engine)
    target_compile_features(test_download_queue PRIVATE cxx_std_17)
    add_test(NAME download_queue COMMAND test_download_queue)
    set_tests_properties(download_queue PROPERTIES TIMEOUT 60)
endif()

# The script debugger shared by every language (breakpoints, stepping by call depth, watches, error stops, the visual-script
# bridge) and script hot reload on a real OkayScript component (values kept, a broken save keeps the old version, the file watch).
add_executable(test_script_debug_reload test_script_debug_reload.cpp)
target_link_libraries(test_script_debug_reload PRIVATE okay::engine)
add_test(NAME script_debug_reload COMMAND test_script_debug_reload)

# The scripting example scenes (examples/scripting/<language>/) opened by the engine's loader alone, as an exported game opens
# them, run 150 frames, and the engine state each script changed is checked (tests/test_scripting_examples.cpp).
add_executable(test_scripting_examples test_scripting_examples.cpp)
target_link_libraries(test_scripting_examples PRIVATE okay::engine)
target_compile_definitions(test_scripting_examples PRIVATE OKAY_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
add_test(NAME scripting_examples COMMAND test_scripting_examples)

# Engine C interface (okay/CApi/okay.h, engine/src/CApi, feature map 41.17): every call through the C header, the header
# compiled as C, the engine headless, Automation by name with JSON, and the launcher's data on a temporary folder.
if(TARGET okay_c)
    add_executable(test_capi test_capi.cpp test_capi_profile.cpp test_capi_2d.cpp test_capi_header.c)
    target_link_libraries(test_capi PRIVATE okay_c)
    target_include_directories(test_capi PRIVATE ${CMAKE_SOURCE_DIR}/launcher ${CMAKE_SOURCE_DIR}/shared ${CMAKE_SOURCE_DIR}/tests)
    target_compile_definitions(test_capi PRIVATE OKAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    set_source_files_properties(test_capi_header.c PROPERTIES LANGUAGE C)
    set_property(TARGET test_capi PROPERTY C_STANDARD 11)
    add_test(NAME capi COMMAND test_capi)
endif()

# The editor's autosave model (editor/AutosaveModel.hpp, okay_editor_core): settings lines, a copy after N seconds of unsaved
# edits, a simulated crash offering it at the next start, Restore and Discard, saved work dropping the copies.
add_executable(test_autosave_model test_autosave_model.cpp)
target_link_libraries(test_autosave_model PRIVATE okay_editor_core okay::engine)
add_test(NAME autosave_model COMMAND test_autosave_model)

# The player as a function (player/PlayerRun.hpp, okay_player_run; the mobile app's in-app player): a template project run
# headless from its folder for N frames, the frame numbers and ms per system, a forced script error and a missing scene in the
# on-screen error list, the debug views without F keys.
if(TARGET okay_player_run)
    add_executable(test_player_run test_player_run.cpp)
    target_link_libraries(test_player_run PRIVATE okay_player_run okay_editor_core okay::engine)
    add_test(NAME player_run COMMAND test_player_run)
    set_tests_properties(player_run PROPERTIES TIMEOUT 120)
endif()

# Mesh safety (engine/include/okay/Render/Mesh.hpp, engine/src/Render/MeshShapes.cpp, engine/src/Modeling/PolyOps.cpp): a repeated
# face number and a bad vertex number in the face tools, the shared triangle budget (Mesh::kMaxTriangles) in Subdivide, Array,
# Icosphere, Catmull-Clark and loop cut, segment counts of 0 or huge, Box with three sizes, every closed shape facing outward.
add_executable(test_mesh_safety test_mesh_safety.cpp)
target_link_libraries(test_mesh_safety PRIVATE okay::engine)
add_test(NAME mesh_safety COMMAND test_mesh_safety)

# The one table of modeling operations (okay/Modeling/ModelOps.hpp): every row well formed and run on a cube, exact
# sizes for push out along a direction, the even-width inset, the circle and grid of copies, hostile input refused
# with the setting named and the mesh untouched, step lists all or nothing.
add_executable(test_model_ops test_model_ops.cpp)
target_link_libraries(test_model_ops PRIVATE okay::engine)
add_test(NAME model_ops COMMAND test_model_ops)

# The exact mesh boolean (okay/Modeling/Boolean.hpp, M-27): exact volumes on boxes, the volume identities on spheres,
# faces in one plane, touching boxes, a cube cut by many cylinders, random placements (always closed), surface data
# carried, slightly open inputs, self-crossing repair, and the time against the old voxel sampling.
add_executable(test_model_boolean test_model_boolean.cpp)
target_link_libraries(test_model_boolean PRIVATE okay::engine)
add_test(NAME model_boolean COMMAND test_model_boolean)

# Volume modeling (okay/Modeling/Volume.hpp, M-28, M-29) and hole filling that follows the surface (M-30): shapes and
# blends with their volumes, closed and two-manifold; offsets; rebuilt shells; hollowing with a measured wall.
add_executable(test_model_volume test_model_volume.cpp)
target_link_libraries(test_model_volume PRIVATE okay::engine)
add_test(NAME model_volume COMMAND test_model_volume)

# Reading a model back and checking it (okay/Modeling/MeshDescribe.hpp): faces as polygons a page at a time, faces
# picked by rule, the summary, the health report (holes, shared edges, no-area faces, inside-out parts, loose parts,
# budget, damaged vertex numbers) and the angle between two faces or edges.
add_executable(test_mesh_describe test_mesh_describe.cpp)
target_link_libraries(test_mesh_describe PRIVATE okay::engine)
add_test(NAME mesh_describe COMMAND test_mesh_describe)

# The mesh-only half of the model.* automation commands (editor/AutomationModeling.cpp, oked::automation::modelcmd):
# real sizes, faces read back and picked by rule, steps all or nothing, hostile input, the older ids, answers under
# the AI agent's cut-off, guided templates by seed. The commands on the editor's state are in test_automation.
add_executable(test_model_commands test_model_commands.cpp)
target_include_directories(test_model_commands PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_model_commands PRIVATE okay_editor_core okay::engine)
add_test(NAME model_commands COMMAND test_model_commands)

# The Modeling lane of the automation system (docs/design/automation_capabilities.md, M and MV): the modeling commands
# on the editor host with no window (repair, views, compare, bake, lod, collision, separate, rig, material, booleans)
# and the engine functions under them (the new ModelOps rows, the health check's new rows, RepairMesh, Bake, ModelViews,
# rigging), each checked on its result. With OKAY_SHOT_DIR set it also saves pictures of the props from several sides.
add_executable(test_automation_modeling test_automation_modeling.cpp)
target_include_directories(test_automation_modeling PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_automation_modeling PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_automation_modeling PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME automation_modeling COMMAND test_automation_modeling)
set_tests_properties(automation_modeling PROPERTIES TIMEOUT 300)

# Modeling recipes as data, parts and features (docs/design/automation_capabilities.md, rows M-32 to M-34): the recipe
# graph worked out with no editor (parameters, repeats, conditions, uses, seeds, overrides, errors with their path),
# then model.recipe.*, model.part.* and model.feature.* on the editor with no window. With OKAY_SHOT_DIR set it saves
# pictures of the recipe models.
add_executable(test_model_recipe test_model_recipe.cpp)
target_include_directories(test_model_recipe PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_model_recipe PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_model_recipe PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME model_recipe COMMAND test_model_recipe)
set_tests_properties(model_recipe PROPERTIES TIMEOUT 300)

# Curves, surfaces from curves and constraints through the command table (docs/design/automation_capabilities.md, rows
# M-36 to M-39): model.curve.*, model.shape's loft / sweep / revolve / patch / skin, curve shapes and deform steps in
# recipes, recipe constraints kept through an edit, model.constrain. With OKAY_SHOT_DIR set it saves pictures.
add_executable(test_model_curves test_model_curves.cpp)
target_include_directories(test_model_curves PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_model_curves PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_model_curves PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME model_curves COMMAND test_model_curves)
set_tests_properties(model_curves PROPERTIES TIMEOUT 300)

# Rigging and organic modeling (docs/design/automation_capabilities.md, rows M-40 to M-44): heat-diffusion skin weights
# and the deformation test (model.rig weights heat, model.rig.test), rigs for more body plans, base meshes with shape
# targets mixed by sliders, animals, grown trees and fitted clothing, through the engine functions and the commands on
# the editor with no window. With OKAY_SHOT_DIR set it saves pictures of the models and the bent joints.
foreach(_okay_rig_test test_model_rig test_model_morph)
    add_executable(${_okay_rig_test} ${_okay_rig_test}.cpp)
    target_include_directories(${_okay_rig_test} PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
    target_link_libraries(${_okay_rig_test} PRIVATE okay_editor_core okay::engine)
    if(WIN32)
        target_link_libraries(${_okay_rig_test} PRIVATE comdlg32 ole32 shell32 user32)
    endif()
endforeach()
add_test(NAME model_rig COMMAND test_model_rig)
set_tests_properties(model_rig PROPERTIES TIMEOUT 300)
add_test(NAME model_morph COMMAND test_model_morph)
set_tests_properties(model_morph PROPERTIES TIMEOUT 300)

# Low poly to high poly and back (docs/design/automation_capabilities.md, rows M-18 to M-23, MV-11, MV-12): creased subdivision,
# multiresolution levels, sculpt strokes on a million triangles with dynamic detail, detail generators, retopology and
# baking back to a game-ready model, and the high-detail checks, each checked on its result. With OKAY_SHOT_DIR set it
# saves the low block, the sculpt and the game model from several sides.
add_executable(test_automation_highpoly test_automation_highpoly.cpp)
target_include_directories(test_automation_highpoly PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_automation_highpoly PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_automation_highpoly PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME automation_highpoly COMMAND test_automation_highpoly)
set_tests_properties(automation_highpoly PROPERTIES TIMEOUT 600)

# How good the models made through the automation commands look (docs/design/automation_capabilities.md, rows M-24 to M-26,
# MV-13): model.views' picture look (smooth facings, the baked normal map applied), retopology measured against its source
# (gap both ways, quads, corner angles, slivers), and the sculpt recipes (a head, a layered rock, a tree stump) with their
# landmarks measured and their game models compared with the sculpts in pictures. With OKAY_SHOT_DIR set it saves the
# low block, the sculpt and the game model of each recipe.
add_executable(test_automation_model_quality test_automation_model_quality.cpp)
target_include_directories(test_automation_model_quality PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_automation_model_quality PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_automation_model_quality PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME automation_model_quality COMMAND test_automation_model_quality)
set_tests_properties(automation_model_quality PROPERTIES TIMEOUT 900)

# The modeling benchmark (docs/design/modeling_expansion.md section 3, MV-19): 45 models in nine categories built only
# through the commands (recipes in tests/model_bench/), each scored on integrity, proportions, outlines, UVs, game
# readiness, rigging and editability. A baseline: low scores are recorded, not failed; the test checks the harness
# (fixtures score as expected, every recipe builds). OKAY_BENCH_OUT writes the table as Markdown; OKAY_SHOT_DIR saves pictures.
add_executable(test_model_benchmark test_model_benchmark.cpp)
target_include_directories(test_model_benchmark PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_model_benchmark PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_model_benchmark PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME model_benchmark COMMAND test_model_benchmark)
set_tests_properties(model_benchmark PROPERTIES TIMEOUT 1200)

# model.inspect and model.fix (MV-14, MV-15), the health check's shape rows (MV-16), the surface distance between two
# versions, model.repair keeping the picture wrap and Mesh::Combine keeping four-sided faces. OKAY_SHOT_DIR saves
# pictures of the broken models before and after model.fix.
add_executable(test_model_inspect test_model_inspect.cpp)
target_include_directories(test_model_inspect PRIVATE ${PROJECT_SOURCE_DIR}/editor ${PROJECT_SOURCE_DIR}/shared)
target_link_libraries(test_model_inspect PRIVATE okay_editor_core okay::engine)
if(WIN32)
    target_link_libraries(test_model_inspect PRIVATE comdlg32 ole32 shell32 user32)
endif()
add_test(NAME model_inspect COMMAND test_model_inspect)
