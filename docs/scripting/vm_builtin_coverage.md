# Script VM built-ins against the OkayEngine API (coverage list)

> **What this is:** every hand-written built-in of the script VM (`b["name"]` in
> `engine/src/Scripting/OkayScriptVM_*.cpp`) mapped against the shared OkayEngine API (`scripts/okay_api.json`),
> the shared registry (`ScriptApiCore.cpp`) and the component bindings generated from the headers
> (`ScriptBindingsGenerated.cpp`). It is step 5 of the one-front-end plan
> (`docs/status/duplicates_script_render.md`, S6): each built-in the shared API covers becomes a thin alias, then a
> removed name. **Nothing is deleted yet.**
>
> **Generated** by `python3 scripts/vm_builtin_coverage.py` (`--check` says whether it is current). The marks come
> from names and engine calls read from the source, not from running the code. A "same" row is a strong hint,
> checked when it is turned into an alias: arguments and edge cases (a missing or destroyed object, an empty name)
> can differ. "missing" rows are where the OkayEngine API has to grow before the built-in can go.

## Summary

| Mark | Built-ins | Meaning |
|---|---|---|
| same | 0 | the OkayEngine API (or the shared registry) already does this: becomes an alias, then a removed name |
| differs | 84 | looked the same, but reading or running it showed another job or answer: needs its own entry first |
| component | 61 | the same engine call as a generated component binding: becomes an alias of it |
| language | 37 | calls nothing of the engine (text, maths, lists): belongs in the OkayScript standard library |
| missing | 838 | an engine feature the OkayEngine API lacks: add the entry to okay_api.json first, then alias |
| remove | 23 | a second copy: a name okay_api.json already retired, or the same body as another built-in |
| **all** | **1043** | |

Read against 348 OkayEngine API entries (and 205 names it retired), 50 shared-registry entries and 254 generated component classes. Plus 309 `alias(...)` second names (listed at the end): each is **remove** once scripts use one name.

**Already aliases of the OkayEngine API: 184.** A built-in turned into `alias("name", "Okay.X.y")` calls the shared function itself; `tests/test_script_vm_aliases.cpp` runs each old name next to its `Okay.*` name.

| Name | Now calls | Where |
|---|---|---|
| `anim_set_float` | `Okay.Animation.set_number` | `OkayScriptVM_Animation.cpp:173` |
| `anim_set_bool` | `Okay.Animation.set_flag` | `OkayScriptVM_Animation.cpp:174` |
| `anim_trigger` | `Okay.Animation.fire` | `OkayScriptVM_Animation.cpp:175` |
| `anim_get_float` | `Okay.Animation.number` | `OkayScriptVM_Animation.cpp:176` |
| `anim_state` | `Okay.Animation.state` | `OkayScriptVM_Animation.cpp:450` |
| `set_text` | `Okay.UI.set_text` | `OkayScriptVM_Camera.cpp:239` |
| `hit_stop` | `Okay.Time.hit_stop` | `OkayScriptVM_Gameplay.cpp:127` |
| `mouse_wheel` | `Okay.Input.mouse_wheel` | `OkayScriptVM_Gameplay.cpp:137` |
| `tag_of` | `Okay.Objects.tag` | `OkayScriptVM_Gameplay.cpp:302` |
| `spawner_start` | `Okay.Spawners.start` | `OkayScriptVM_Gameplay.cpp:486` |
| `spawner_stop` | `Okay.Spawners.stop` | `OkayScriptVM_Gameplay.cpp:487` |
| `spawner_alive` | `Okay.Spawners.alive` | `OkayScriptVM_Gameplay.cpp:488` |
| `logic_press` | `Okay.Logic.press` | `OkayScriptVM_Gameplay.cpp:572` |
| `logic_state` | `Okay.Logic.state` | `OkayScriptVM_Gameplay.cpp:573` |
| `mouse` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:254` |
| `mouse_held` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:255` |
| `mouse_down` | `Okay.Input.mouse_pressed` | `OkayScriptVM_Input.cpp:269` |
| `inv_add` | `Okay.Inventory.add_some` | `OkayScriptVM_Inventory.cpp:15` |
| `inv_remove` | `Okay.Inventory.take` | `OkayScriptVM_Inventory.cpp:18` |
| `inv_count` | `Okay.Inventory.count` | `OkayScriptVM_Inventory.cpp:19` |
| `inv_has` | `Okay.Inventory.has` | `OkayScriptVM_Inventory.cpp:20` |
| `inv_clear` | `Okay.Inventory.empty_out` | `OkayScriptVM_Inventory.cpp:21` |
| `inv_slot` | `Okay.Inventory.slot` | `OkayScriptVM_Inventory.cpp:22` |
| `inv_set_slot` | `Okay.Inventory.set_slot` | `OkayScriptVM_Inventory.cpp:23` |
| `inv_capacity` | `Okay.Inventory.capacity` | `OkayScriptVM_Inventory.cpp:24` |
| `inv_selected` | `Okay.Inventory.selected_item` | `OkayScriptVM_Inventory.cpp:25` |
| `inv_select` | `Okay.Inventory.select_slot` | `OkayScriptVM_Inventory.cpp:26` |
| `inv_move` | `Okay.Inventory.move_stack` | `OkayScriptVM_Inventory.cpp:27` |
| `inv_transfer` | `Okay.Inventory.give` | `OkayScriptVM_Inventory.cpp:28` |
| `item_def` | `Okay.Inventory.item_info` | `OkayScriptVM_Inventory.cpp:29` |
| `equip` | `Okay.Inventory.equip` | `OkayScriptVM_Inventory.cpp:30` |
| `unequip` | `Okay.Inventory.unequip` | `OkayScriptVM_Inventory.cpp:31` |
| `equipped` | `Okay.Inventory.equipped` | `OkayScriptVM_Inventory.cpp:32` |
| `craft` | `Okay.Inventory.craft` | `OkayScriptVM_Inventory.cpp:33` |
| `can_craft` | `Okay.Inventory.can_craft` | `OkayScriptVM_Inventory.cpp:34` |
| `drop_item` | `Okay.Inventory.drop` | `OkayScriptVM_Inventory.cpp:35` |
| `spawn_pickup` | `Okay.Inventory.spawn_pickup` | `OkayScriptVM_Inventory.cpp:36` |
| `loot_roll` | `Okay.Inventory.roll_loot` | `OkayScriptVM_Inventory.cpp:37` |
| `grid_add` | `Okay.Inventory.grid_add` | `OkayScriptVM_Inventory.cpp:39` |
| `grid_fits` | `Okay.Inventory.grid_fits` | `OkayScriptVM_Inventory.cpp:40` |
| `grid_weight` | `Okay.Inventory.grid_weight` | `OkayScriptVM_Inventory.cpp:41` |
| `nav_move_to` | `Okay.Navigation.move_to` | `OkayScriptVM_Navigation.cpp:11` |
| `nav_stop` | `Okay.Navigation.stop` | `OkayScriptVM_Navigation.cpp:12` |
| `nav_arrived` | `Okay.Navigation.arrived` | `OkayScriptVM_Navigation.cpp:13` |
| `nav_remaining` | `Okay.Navigation.remaining` | `OkayScriptVM_Navigation.cpp:14` |
| `grid_move_to` | `Okay.Navigation.grid_move_to` | `OkayScriptVM_Navigation.cpp:24` |
| `grid_move_cell` | `Okay.Navigation.grid_move_cell` | `OkayScriptVM_Navigation.cpp:25` |
| `grid_stop` | `Okay.Navigation.grid_stop` | `OkayScriptVM_Navigation.cpp:26` |
| `grid_arrived` | `Okay.Navigation.grid_arrived` | `OkayScriptVM_Navigation.cpp:27` |
| `grid_set_tile_cost` | `Okay.Navigation.set_tile_cost` | `OkayScriptVM_Navigation.cpp:28` |
| `grid_set_cell_cost` | `Okay.Navigation.set_cell_cost` | `OkayScriptVM_Navigation.cpp:29` |
| `grid_block` | `Okay.Navigation.block_cells` | `OkayScriptVM_Navigation.cpp:30` |
| `grid_clear` | `Okay.Navigation.unblock_cells` | `OkayScriptVM_Navigation.cpp:31` |
| `bt_set` | `Okay.Behavior.set_value` | `OkayScriptVM_Navigation.cpp:95` |
| `bt_get` | `Okay.Behavior.value` | `OkayScriptVM_Navigation.cpp:96` |
| `bt_run` | `Okay.Behavior.run` | `OkayScriptVM_Navigation.cpp:97` |
| `bt_stop` | `Okay.Behavior.stop` | `OkayScriptVM_Navigation.cpp:98` |
| `move3` | `Okay.Transform.move_local_by` | `OkayScriptVM_Physics.cpp:16` |
| `set_pos3` | `Okay.Transform.set_local_position` | `OkayScriptVM_Physics.cpp:17` |
| `rotate3` | `Okay.Transform.turn_by` | `OkayScriptVM_Physics.cpp:18` |
| `set_rot3` | `Okay.Transform.set_local_rotation` | `OkayScriptVM_Physics.cpp:20` |
| `rotation_euler` | `Okay.Transform.local_rotation` | `OkayScriptVM_Physics.cpp:22` |
| `set_velocity3` | `Okay.Physics.set_velocity` | `OkayScriptVM_Physics.cpp:90` |
| `add_force3` | `Okay.Physics.push` | `OkayScriptVM_Physics.cpp:96` |
| `add_impulse3` | `Okay.Physics.kick` | `OkayScriptVM_Physics.cpp:97` |
| `name` | `Okay.Objects.name` | `OkayScriptVM_Physics.cpp:158` |
| `set_name` | `Okay.Objects.set_name` | `OkayScriptVM_Physics.cpp:159` |
| `tag` | `Okay.Objects.tag` | `OkayScriptVM_Physics.cpp:160` |
| `set_tag` | `Okay.Objects.set_tag` | `OkayScriptVM_Physics.cpp:161` |
| `has_tag` | `Okay.Objects.has_tag` | `OkayScriptVM_Physics.cpp:162` |
| `mouse_up` | `Okay.Input.mouse_released` | `OkayScriptVM_Physics.cpp:195` |
| `send_message` | `Okay.Logic.send_message` | `OkayScriptVM_Physics.cpp:587` |
| `fire_output` | `Okay.Logic.fire_output` | `OkayScriptVM_Physics.cpp:588` |
| `run_action` | `Okay.Logic.run_action` | `OkayScriptVM_Physics.cpp:628` |
| `actions_load` | `Okay.Logic.load_actions` | `OkayScriptVM_Physics.cpp:629` |
| `move` | `Okay.Transform.move_local_by` | `OkayScriptVM_Ui.cpp:83` |
| `set_pos` | `Okay.Transform.set_local_position` | `OkayScriptVM_Ui.cpp:84` |
| `ui_get_text` | `Okay.UI.text` | `OkayScriptVM_Ui.cpp:113` |
| `ui_clicked` | `Okay.UI.was_clicked` | `OkayScriptVM_Ui.cpp:121` |
| `ui_slider_value` | `Okay.UI.slider_value` | `OkayScriptVM_Ui.cpp:127` |
| `ui_set_slider` | `Okay.UI.set_slider` | `OkayScriptVM_Ui.cpp:128` |
| `ui_toggle_value` | `Okay.UI.toggle_value` | `OkayScriptVM_Ui.cpp:129` |
| `ui_set_toggle` | `Okay.UI.set_toggle` | `OkayScriptVM_Ui.cpp:130` |
| `ui_dropdown_value` | `Okay.UI.dropdown_value` | `OkayScriptVM_Ui.cpp:131` |
| `ui_dropdown_text` | `Okay.UI.dropdown_text` | `OkayScriptVM_Ui.cpp:132` |
| `ui_set_dropdown` | `Okay.UI.set_dropdown` | `OkayScriptVM_Ui.cpp:133` |
| `ui_tab_value` | `Okay.UI.tab` | `OkayScriptVM_Ui.cpp:136` |
| `ui_tab_text` | `Okay.UI.tab_text` | `OkayScriptVM_Ui.cpp:137` |
| `ui_set_tab` | `Okay.UI.select_tab` | `OkayScriptVM_Ui.cpp:138` |
| `ui_set_tab_badge` | `Okay.UI.set_tab_badge` | `OkayScriptVM_Ui.cpp:139` |
| `ui_set_tab_enabled` | `Okay.UI.set_tab_enabled` | `OkayScriptVM_Ui.cpp:140` |
| `ui_search_query` | `Okay.UI.search_text` | `OkayScriptVM_Ui.cpp:147` |
| `ui_set_search` | `Okay.UI.set_search_text` | `OkayScriptVM_Ui.cpp:148` |
| `ui_search_count` | `Okay.UI.search_matches` | `OkayScriptVM_Ui.cpp:149` |
| `ui_set_date` | `Okay.UI.set_date` | `OkayScriptVM_Ui.cpp:150` |
| `ui_set_time` | `Okay.UI.set_time` | `OkayScriptVM_Ui.cpp:151` |
| `ui_date_text` | `Okay.UI.date_text` | `OkayScriptVM_Ui.cpp:152` |
| `ui_accordion_toggle` | `Okay.UI.toggle_section` | `OkayScriptVM_Ui.cpp:168` |
| `ui_accordion_open` | `Okay.UI.section_open` | `OkayScriptVM_Ui.cpp:169` |
| `ui_breadcrumb_select` | `Okay.UI.select_crumb` | `OkayScriptVM_Ui.cpp:170` |
| `ui_breadcrumb_path` | `Okay.UI.crumb_path` | `OkayScriptVM_Ui.cpp:171` |
| `ui_page` | `Okay.UI.page` | `OkayScriptVM_Ui.cpp:172` |
| `ui_page_count` | `Okay.UI.page_count` | `OkayScriptVM_Ui.cpp:173` |
| `ui_set_page` | `Okay.UI.set_page` | `OkayScriptVM_Ui.cpp:174` |
| `ui_set_loading` | `Okay.UI.set_loading` | `OkayScriptVM_Ui.cpp:175` |
| `ui_sheet_open` | `Okay.UI.open_sheet` | `OkayScriptVM_Ui.cpp:176` |
| `ui_sheet_close` | `Okay.UI.close_sheet` | `OkayScriptVM_Ui.cpp:177` |
| `ui_sheet_open_state` | `Okay.UI.sheet_is_open` | `OkayScriptVM_Ui.cpp:178` |
| `ui_damage_number` | `Okay.UI.damage_number` | `OkayScriptVM_Ui.cpp:317` |
| `ui_dialogue_open` | `Okay.UI.dialogue_open` | `OkayScriptVM_Ui.cpp:335` |
| `kick_spread` | `Okay.UI.kick_spread` | `OkayScriptVM_Ui.cpp:348` |
| `set_spread` | `Okay.UI.set_spread` | `OkayScriptVM_Ui.cpp:349` |
| `set_spread_recover` | `Okay.UI.set_spread_recover` | `OkayScriptVM_Ui.cpp:350` |
| `set_radial` | `Okay.UI.set_radial` | `OkayScriptVM_Ui.cpp:351` |
| `set_radial_thickness` | `Okay.UI.set_radial_thickness` | `OkayScriptVM_Ui.cpp:352` |
| `set_radial_start` | `Okay.UI.set_radial_start` | `OkayScriptVM_Ui.cpp:353` |
| `set_radial_spin` | `Okay.UI.set_radial_spin` | `OkayScriptVM_Ui.cpp:354` |
| `set_radial_clockwise` | `Okay.UI.set_radial_clockwise` | `OkayScriptVM_Ui.cpp:355` |
| `set_radial_percent` | `Okay.UI.set_radial_percent` | `OkayScriptVM_Ui.cpp:356` |
| `set_dropdown_search` | `Okay.UI.set_dropdown_search` | `OkayScriptVM_Ui.cpp:368` |
| `set_dropdown_max` | `Okay.UI.set_dropdown_max` | `OkayScriptVM_Ui.cpp:369` |
| `set_dropdown_icon` | `Okay.UI.set_dropdown_icon` | `OkayScriptVM_Ui.cpp:370` |
| `set_scroll_inertia` | `Okay.UI.set_scroll_inertia` | `OkayScriptVM_Ui.cpp:371` |
| `set_scroll_elastic` | `Okay.UI.set_scroll_elastic` | `OkayScriptVM_Ui.cpp:372` |
| `set_scroll_bar` | `Okay.UI.set_scroll_bar` | `OkayScriptVM_Ui.cpp:373` |
| `set_tabs_closable` | `Okay.UI.set_tabs_closable` | `OkayScriptVM_Ui.cpp:374` |
| `close_tab` | `Okay.UI.close_tab` | `OkayScriptVM_Ui.cpp:375` |
| `set_tooltip_rich` | `Okay.UI.set_tooltip_rich` | `OkayScriptVM_Ui.cpp:376` |
| `set_tooltip_offset` | `Okay.UI.set_tooltip_offset` | `OkayScriptVM_Ui.cpp:377` |
| `set_tooltip_delay` | `Okay.UI.set_tooltip_delay` | `OkayScriptVM_Ui.cpp:378` |
| `set_input_multiline` | `Okay.UI.set_input_multiline` | `OkayScriptVM_Ui.cpp:379` |
| `set_input_limit` | `Okay.UI.set_input_limit` | `OkayScriptVM_Ui.cpp:380` |
| `set_input_type` | `Okay.UI.set_input_type` | `OkayScriptVM_Ui.cpp:381` |
| `toast_push` | `Okay.UI.show_toast` | `OkayScriptVM_Ui.cpp:390` |
| `set_toast_duration` | `Okay.UI.set_toast_duration` | `OkayScriptVM_Ui.cpp:391` |
| `set_toast_corner` | `Okay.UI.set_toast_corner` | `OkayScriptVM_Ui.cpp:392` |
| `set_toast_max` | `Okay.UI.set_toast_max` | `OkayScriptVM_Ui.cpp:393` |
| `toast_count` | `Okay.UI.toast_count` | `OkayScriptVM_Ui.cpp:394` |
| `modal_open` | `Okay.UI.open_modal` | `OkayScriptVM_Ui.cpp:395` |
| `modal_close` | `Okay.UI.close_modal` | `OkayScriptVM_Ui.cpp:396` |
| `set_modal_style` | `Okay.UI.set_modal_card` | `OkayScriptVM_Ui.cpp:397` |
| `set_modal_title` | `Okay.UI.set_modal_title` | `OkayScriptVM_Ui.cpp:398` |
| `set_modal_message` | `Okay.UI.set_modal_message` | `OkayScriptVM_Ui.cpp:399` |
| `set_modal_confirm` | `Okay.UI.set_modal_confirm` | `OkayScriptVM_Ui.cpp:400` |
| `set_modal_cancel` | `Okay.UI.set_modal_cancel` | `OkayScriptVM_Ui.cpp:401` |
| `slider_value` | `Okay.UI.slider_value` | `OkayScriptVM_Ui.cpp:468` |
| `toggle_on` | `Okay.UI.toggle_value` | `OkayScriptVM_Ui.cpp:548` |
| `set_toggle` | `Okay.UI.set_toggle` | `OkayScriptVM_Ui.cpp:549` |
| `tab_value` | `Okay.UI.tab` | `OkayScriptVM_Ui.cpp:551` |
| `set_tab` | `Okay.UI.select_tab` | `OkayScriptVM_Ui.cpp:552` |
| `set_tab_badge` | `Okay.UI.set_tab_badge` | `OkayScriptVM_Ui.cpp:553` |
| `set_tab_enabled` | `Okay.UI.set_tab_enabled` | `OkayScriptVM_Ui.cpp:554` |
| `set_image` | `Okay.UI.set_image` | `OkayScriptVM_World.cpp:93` |
| `emit` | `Okay.Particles.emit` | `OkayScriptVM_World.cpp:101` |
| `particles_on` | `Okay.Particles.set_playing` | `OkayScriptVM_World.cpp:102` |
| `particles_alive` | `Okay.Particles.alive` | `OkayScriptVM_World.cpp:129` |
| `set_volume` | `Okay.Audio.set_master_volume` | `OkayScriptVM_World.cpp:170` |
| `volume` | `Okay.Audio.master_volume` | `OkayScriptVM_World.cpp:171` |
| `mute` | `Okay.Audio.set_muted` | `OkayScriptVM_World.cpp:172` |
| `start_dialogue` | `Okay.Story.start_dialogue` | `OkayScriptVM_World.cpp:363` |
| `stop_dialogue` | `Okay.Story.stop_dialogue` | `OkayScriptVM_World.cpp:364` |
| `dialogue_active` | `Okay.Story.dialogue_active` | `OkayScriptVM_World.cpp:365` |
| `set_story` | `Okay.Story.set_value` | `OkayScriptVM_World.cpp:366` |
| `get_story` | `Okay.Story.value` | `OkayScriptVM_World.cpp:367` |
| `has_story` | `Okay.Story.has_value` | `OkayScriptVM_World.cpp:368` |
| `set_story_flag` | `Okay.Story.set_flag` | `OkayScriptVM_World.cpp:369` |
| `story_flag` | `Okay.Story.flag` | `OkayScriptVM_World.cpp:370` |
| `start_quest` | `Okay.Story.start_quest` | `OkayScriptVM_World.cpp:371` |
| `complete_objective` | `Okay.Story.complete_objective` | `OkayScriptVM_World.cpp:372` |
| `add_quest_progress` | `Okay.Story.add_quest_progress` | `OkayScriptVM_World.cpp:373` |
| `complete_quest` | `Okay.Story.complete_quest` | `OkayScriptVM_World.cpp:374` |
| `fail_quest` | `Okay.Story.fail_quest` | `OkayScriptVM_World.cpp:375` |
| `quest_state` | `Okay.Story.quest_state` | `OkayScriptVM_World.cpp:376` |
| `quest_active` | `Okay.Story.quest_active` | `OkayScriptVM_World.cpp:377` |
| `quest_completed` | `Okay.Story.quest_completed` | `OkayScriptVM_World.cpp:378` |
| `toggle_journal` | `Okay.Story.toggle_journal` | `OkayScriptVM_World.cpp:379` |
| `music_play` | `Okay.Audio.music_play` | `OkayScriptVM_World.cpp:527` |
| `music_next` | `Okay.Audio.music_next` | `OkayScriptVM_World.cpp:528` |
| `music_previous` | `Okay.Audio.music_previous` | `OkayScriptVM_World.cpp:529` |
| `music_stop` | `Okay.Audio.music_stop` | `OkayScriptVM_World.cpp:530` |
| `music_pause` | `Okay.Audio.music_pause` | `OkayScriptVM_World.cpp:531` |
| `music_resume` | `Okay.Audio.music_resume` | `OkayScriptVM_World.cpp:532` |
| `set_ducking` | `Okay.Audio.set_ducking` | `OkayScriptVM_World.cpp:533` |
| `mute_group` | `Okay.Audio.mute_group` | `OkayScriptVM_World.cpp:534` |

## By file

| File | same | differs | component | language | missing | remove |
|---|---|---|---|---|---|---|
| `OkayScriptVM_Alias.cpp` | 0 | 0 | 0 | 19 | 8 | 3 |
| `OkayScriptVM_Animation.cpp` | 0 | 0 | 36 | 0 | 53 | 0 |
| `OkayScriptVM_Camera.cpp` | 0 | 1 | 2 | 0 | 28 | 0 |
| `OkayScriptVM_Gameplay.cpp` | 0 | 28 | 5 | 1 | 94 | 7 |
| `OkayScriptVM_Input.cpp` | 0 | 7 | 1 | 3 | 85 | 1 |
| `OkayScriptVM_Inventory.cpp` | 0 | 0 | 5 | 0 | 3 | 0 |
| `OkayScriptVM_Math.cpp` | 0 | 0 | 0 | 7 | 4 | 0 |
| `OkayScriptVM_Navigation.cpp` | 0 | 0 | 0 | 0 | 4 | 0 |
| `OkayScriptVM_Network.cpp` | 0 | 11 | 0 | 0 | 236 | 2 |
| `OkayScriptVM_Physics.cpp` | 0 | 17 | 0 | 2 | 78 | 0 |
| `OkayScriptVM_Scene.cpp` | 0 | 2 | 0 | 5 | 7 | 10 |
| `OkayScriptVM_Tween.cpp` | 0 | 0 | 0 | 0 | 83 | 0 |
| `OkayScriptVM_Ui.cpp` | 0 | 8 | 3 | 0 | 73 | 0 |
| `OkayScriptVM_World.cpp` | 0 | 10 | 9 | 0 | 82 | 0 |

## Every built-in

### `OkayScriptVM_Alias.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `Vector3` | 38 | remove | `Quaternion.Euler` | the same body as this built-in |
| `Vector2` | 43 | language |  | calls nothing of the engine: standard library |
| `Color` | 48 | language |  | calls nothing of the engine: standard library |
| `vec3` | 56 | remove | `Quaternion.Euler` | the same body as this built-in |
| `vec2` | 61 | remove | `Vector2` | the same body as this built-in |
| `vec_cross` | 64 | language |  | calls nothing of the engine: standard library |
| `vec_reflect` | 69 | language |  | calls nothing of the engine: standard library |
| `vec_clamp_len` | 76 | language |  | calls nothing of the engine: standard library |
| `vec_add` | 84 | language |  | calls nothing of the engine: standard library |
| `vec_sub` | 85 | language |  | calls nothing of the engine: standard library |
| `vec_scale` | 86 | language |  | calls nothing of the engine: standard library |
| `vec_length` | 87 | language |  | calls nothing of the engine: standard library |
| `vec_dot` | 88 | language |  | calls nothing of the engine: standard library |
| `vec_distance` | 93 | language |  | calls nothing of the engine: standard library |
| `vec_normalize` | 97 | language |  | calls nothing of the engine: standard library |
| `vec_angle` | 103 | missing |  | no OkayEngine API entry does this yet |
| `vec_lerp` | 111 | missing |  | no OkayEngine API entry does this yet |
| `vec_x` | 117 | language |  | calls nothing of the engine: standard library |
| `vec_y` | 118 | language |  | calls nothing of the engine: standard library |
| `vec_z` | 119 | language |  | calls nothing of the engine: standard library |
| `vec_move_towards` | 120 | missing |  | no OkayEngine API entry does this yet |
| `noise` | 128 | missing |  | no OkayEngine API entry does this yet |
| `__new_list` | 280 | missing |  | no OkayEngine API entry does this yet |
| `__new_array` | 281 | missing |  | no OkayEngine API entry does this yet |
| `__new_map` | 282 | missing |  | no OkayEngine API entry does this yet |
| `string.IsNullOrEmpty` | 287 | language |  | calls nothing of the engine: standard library |
| `string.IsNullOrWhiteSpace` | 288 | language |  | calls nothing of the engine: standard library |
| `string.Join` | 293 | missing |  | no OkayEngine API entry does this yet |
| `int.Parse` | 307 | language |  | calls nothing of the engine: standard library |
| `float.Parse` | 308 | language |  | calls nothing of the engine: standard library |

### `OkayScriptVM_Animation.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `play_clip` | 19 | missing |  | no OkayEngine API entry does this yet |
| `stop_clip` | 23 | missing |  | no OkayEngine API entry does this yet |
| `playing_clip` | 24 | component | `Character.PlayingClip` | same engine call as the generated binding |
| `is_playing_clip` | 30 | component | `Character.IsPlayingClip` | same engine call as the generated binding |
| `load_clips` | 33 | missing |  | no OkayEngine API entry does this yet |
| `play_layer` | 38 | component | `Character.PlayLayer` | same engine call as the generated binding |
| `stop_layer` | 48 | component | `Character.StopLayer` | same engine call as the generated binding |
| `blend_tree` | 50 | missing |  | no OkayEngine API entry does this yet |
| `blend_param` | 59 | component | `Character.SetBlendParam` | same engine call as the generated binding |
| `clear_blend_tree` | 63 | component | `Character.ClearBlendTree` | same engine call as the generated binding |
| `clip_speed` | 64 | missing |  | no OkayEngine API entry does this yet |
| `set_anim` | 69 | missing |  | no OkayEngine API entry does this yet |
| `get_anim` | 73 | missing |  | no OkayEngine API entry does this yet |
| `set_view` | 78 | component | `PlayerView.SetView` | same engine call as the generated binding |
| `get_view` | 85 | component | `PlayerController.CurrentView` | same engine call as the generated binding |
| `SetView` | 91 | missing |  | no OkayEngine API entry does this yet |
| `GetView` | 92 | missing |  | no OkayEngine API entry does this yet |
| `apply_ui_theme` | 96 | component | `UITheme.ApplyTo` | same engine call as the generated binding |
| `ApplyUITheme` | 110 | missing |  | no OkayEngine API entry does this yet |
| `set_ui_theme` | 113 | missing |  | no OkayEngine API entry does this yet |
| `SetUITheme` | 124 | missing |  | no OkayEngine API entry does this yet |
| `clip_time` | 126 | component | `Character.ClipTime` | same engine call as the generated binding |
| `clip_normalized` | 132 | missing |  | no OkayEngine API entry does this yet |
| `clip_finished` | 133 | component | `Character.ClipFinished` | same engine call as the generated binding |
| `clip_duration` | 139 | component | `Character.ClipDuration` | same engine call as the generated binding |
| `has_clip` | 146 | component | `Character.HasClip` | same engine call as the generated binding |
| `play_clip_once` | 156 | component | `Character.PlayClip` | same engine call as the generated binding |
| `anim_get_bool` | 177 | component | `AnimStateMachine.GetBool` | same engine call as the generated binding |
| `anim_get_int` | 182 | component | `AnimStateMachine.GetInt` | same engine call as the generated binding |
| `anim_set_layer_weight` | 193 | missing |  | no OkayEngine API entry does this yet |
| `anim_get_layer_weight` | 200 | missing |  | no OkayEngine API entry does this yet |
| `set_root_motion` | 205 | missing |  | no OkayEngine API entry does this yet |
| `set_character_model` | 209 | missing |  | no OkayEngine API entry does this yet |
| `play_action` | 215 | missing |  | no OkayEngine API entry does this yet |
| `is_in_action` | 220 | missing |  | no OkayEngine API entry does this yet |
| `action_time` | 223 | missing |  | no OkayEngine API entry does this yet |
| `die` | 226 | missing |  | no OkayEngine API entry does this yet |
| `revive` | 242 | missing |  | no OkayEngine API entry does this yet |
| `is_dead` | 247 | component | `Stats.IsDead` | same engine call as the generated binding |
| `ragdoll` | 262 | component | `Ragdoll.Activate` | same engine call as the generated binding |
| `ragdoll_push` | 268 | component | `Ragdoll.Push` | same engine call as the generated binding |
| `is_ragdoll` | 276 | component | `Ragdoll.IsActive` | same engine call as the generated binding |
| `active_ragdoll` | 284 | component | `Ragdoll.Trigger` | same engine call as the generated binding |
| `active_ragdoll_push` | 289 | component | `Ragdoll.Push` | same engine call as the generated binding |
| `active_ragdoll_shoot` | 297 | component | `Ragdoll.Shoot` | same engine call as the generated binding |
| `active_ragdoll_explode` | 304 | component | `Ragdoll.Explode` | same engine call as the generated binding |
| `active_ragdoll_state` | 310 | component | `Ragdoll.Ready` | same engine call as the generated binding |
| `dive` | 314 | missing |  | no OkayEngine API entry does this yet |
| `can_dive` | 318 | missing |  | no OkayEngine API entry does this yet |
| `sit` | 323 | missing |  | no OkayEngine API entry does this yet |
| `stand_up` | 343 | missing |  | no OkayEngine API entry does this yet |
| `is_sitting` | 347 | missing |  | no OkayEngine API entry does this yet |
| `interact` | 350 | missing |  | no OkayEngine API entry does this yet |
| `seat_prompt` | 354 | missing |  | no OkayEngine API entry does this yet |
| `hit_react` | 358 | missing |  | no OkayEngine API entry does this yet |
| `roll` | 379 | missing |  | no OkayEngine API entry does this yet |
| `weapon_set` | 385 | missing |  | no OkayEngine API entry does this yet |
| `dodge` | 395 | missing |  | no OkayEngine API entry does this yet |
| `vault` | 400 | missing |  | no OkayEngine API entry does this yet |
| `mantle` | 403 | missing |  | no OkayEngine API entry does this yet |
| `ledge_grab` | 406 | missing |  | no OkayEngine API entry does this yet |
| `climb_up` | 409 | missing |  | no OkayEngine API entry does this yet |
| `let_go` | 412 | missing |  | no OkayEngine API entry does this yet |
| `is_hanging` | 416 | missing |  | no OkayEngine API entry does this yet |
| `shimmy` | 419 | missing |  | no OkayEngine API entry does this yet |
| `blend_shape` | 437 | component | `BlendShapes.SetWeight` | same engine call as the generated binding |
| `blend_shape_get` | 444 | component | `BlendShapes.Weight` | same engine call as the generated binding |
| `ik_enable` | 479 | missing |  | no OkayEngine API entry does this yet |
| `ik_set_weight` | 485 | missing |  | no OkayEngine API entry does this yet |
| `ik_set_target` | 495 | missing |  | no OkayEngine API entry does this yet |
| `ik_clear_target` | 511 | missing |  | no OkayEngine API entry does this yet |
| `ik_hand` | 537 | missing |  | no OkayEngine API entry does this yet |
| `ik_foot` | 538 | missing |  | no OkayEngine API entry does this yet |
| `ik_look_at` | 542 | missing |  | no OkayEngine API entry does this yet |
| `recoil` | 563 | component | `AimOffset.Recoil` | same engine call as the generated binding |
| `capture_pose` | 574 | component | `PoseCapture.CaptureFrame` | same engine call as the generated binding |
| `set_stance` | 602 | missing |  | no OkayEngine API entry does this yet |
| `crouch` | 605 | missing |  | no OkayEngine API entry does this yet |
| `prone` | 606 | missing |  | no OkayEngine API entry does this yet |
| `stand` | 607 | missing |  | no OkayEngine API entry does this yet |
| `ik_look` | 608 | missing |  | no OkayEngine API entry does this yet |
| `ik_reached` | 627 | component | `FullBodyIK.Reached` | same engine call as the generated binding |
| `ik_release` | 637 | missing |  | no OkayEngine API entry does this yet |
| `hold_pickup` | 652 | component | `ProceduralObjectHolding.Pickup` | same engine call as the generated binding |
| `hold_nearest` | 658 | component | `ProceduralObjectHolding.PickupNearest` | same engine call as the generated binding |
| `hold_drop` | 662 | component | `ProceduralObjectHolding.Drop` | same engine call as the generated binding |
| `hold_throw` | 666 | component | `ProceduralObjectHolding.Throw` | same engine call as the generated binding |
| `hold_charge` | 671 | component | `ProceduralObjectHolding.ThrowCharge` | same engine call as the generated binding |
| `hold_object` | 675 | component | `ProceduralObjectHolding.Held` | same engine call as the generated binding |

### `OkayScriptVM_Camera.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `cam_x` | 9 | missing |  | no OkayEngine API entry does this yet |
| `cam_y` | 13 | missing |  | no OkayEngine API entry does this yet |
| `set_cam` | 17 | missing |  | no OkayEngine API entry does this yet |
| `move_cam` | 25 | missing |  | no OkayEngine API entry does this yet |
| `cam_zoom` | 33 | missing |  | no OkayEngine API entry does this yet |
| `set_cam_zoom` | 37 | missing |  | no OkayEngine API entry does this yet |
| `camera_shake` | 43 | missing |  | no OkayEngine API entry does this yet |
| `camera_zoom_to` | 47 | missing |  | no OkayEngine API entry does this yet |
| `camera_dutch` | 52 | missing |  | no OkayEngine API entry does this yet |
| `camera_fov` | 56 | missing |  | no OkayEngine API entry does this yet |
| `camera_follow` | 65 | missing |  | no OkayEngine API entry does this yet |
| `Camera.Shake` | 96 | missing |  | no OkayEngine API entry does this yet |
| `Camera.BlendTo` | 115 | missing |  | no OkayEngine API entry does this yet |
| `Camera.SetTarget` | 130 | missing |  | no OkayEngine API entry does this yet |
| `Camera.AddToGroup` | 145 | component | `VirtualCamera.AddGroupTarget` | same engine call as the generated binding |
| `Camera.RemoveFromGroup` | 149 | component | `VirtualCamera.ClearGroup` | same engine call as the generated binding |
| `Camera.FovKick` | 154 | missing |  | no OkayEngine API entry does this yet |
| `Camera.SetFovOffset` | 160 | missing |  | no OkayEngine API entry does this yet |
| `Camera.HitPulse` | 166 | missing |  | no OkayEngine API entry does this yet |
| `Camera.SetHandheld` | 171 | missing |  | no OkayEngine API entry does this yet |
| `set_bg` | 176 | missing |  | no OkayEngine API entry does this yet |
| `set_light` | 186 | missing |  | no OkayEngine API entry does this yet |
| `set_ambient` | 192 | missing |  | no OkayEngine API entry does this yet |
| `ambient` | 196 | missing |  | no OkayEngine API entry does this yet |
| `set_light_intensity` | 204 | missing |  | no OkayEngine API entry does this yet |
| `set_light_range` | 205 | missing |  | no OkayEngine API entry does this yet |
| `set_light_angle` | 206 | missing |  | no OkayEngine API entry does this yet |
| `set_light_color` | 207 | missing |  | no OkayEngine API entry does this yet |
| `count_tag` | 216 | missing |  | no OkayEngine API entry does this yet |
| `nearest_tag` | 224 | missing |  | no OkayEngine API entry does this yet |
| `set_color` | 240 | differs |  | takes r, g, b (and alpha); the API takes a colour and keeps alpha |

### `OkayScriptVM_Gameplay.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `print` | 14 | remove | `Okay.log` | okay_api.json retired this name |
| `debug_log` | 15 | differs |  | writes [script] and joins every argument; Okay.log writes one text alone (the owner decides) |
| `log_info` | 16 | remove | `debug_log` | the same body as this built-in |
| `log_warn` | 17 | differs |  | writes [script] and joins every argument; Okay.warn writes one text alone (the owner decides) |
| `log_error` | 18 | differs |  | writes [script] and joins every argument; Okay.error writes one text alone (the owner decides) |
| `trace` | 19 | missing |  | no OkayEngine API entry does this yet |
| `watch` | 21 | missing |  | no OkayEngine API entry does this yet |
| `assert` | 27 | missing |  | no OkayEngine API entry does this yet |
| `concat` | 34 | missing |  | no OkayEngine API entry does this yet |
| `walk` | 44 | missing |  | no OkayEngine API entry does this yet |
| `spin` | 52 | differs |  | turns the object by degrees a second; Okay.Physics.spin reads a body's spin |
| `move_to` | 60 | differs |  | walks toward a 2D point at a speed this frame; Okay.Transform.move_local_by moves by an offset |
| `bob` | 71 | missing |  | no OkayEngine API entry does this yet |
| `pulse` | 82 | missing |  | no OkayEngine API entry does this yet |
| `wander` | 90 | missing |  | no OkayEngine API entry does this yet |
| `pos_x` | 104 | missing |  | no OkayEngine API entry does this yet |
| `pos_y` | 105 | missing |  | no OkayEngine API entry does this yet |
| `set_timescale` | 107 | missing |  | no OkayEngine API entry does this yet |
| `timescale` | 108 | missing |  | no OkayEngine API entry does this yet |
| `has_var` | 110 | missing |  | no OkayEngine API entry does this yet |
| `session_time` | 112 | missing |  | no OkayEngine API entry does this yet |
| `session_unscaled_time` | 113 | missing |  | no OkayEngine API entry does this yet |
| `session_frame_count` | 114 | missing |  | no OkayEngine API entry does this yet |
| `unscaled_dt` | 115 | missing |  | no OkayEngine API entry does this yet |
| `is_paused` | 116 | missing |  | no OkayEngine API entry does this yet |
| `push_pause` | 119 | missing |  | no OkayEngine API entry does this yet |
| `pop_pause` | 120 | missing |  | no OkayEngine API entry does this yet |
| `is_paused_by` | 121 | missing |  | no OkayEngine API entry does this yet |
| `hitch_count` | 122 | missing |  | no OkayEngine API entry does this yet |
| `slow_motion` | 128 | missing |  | no OkayEngine API entry does this yet |
| `ramp_timescale` | 133 | missing |  | no OkayEngine API entry does this yet |
| `dt` | 138 | missing |  | no OkayEngine API entry does this yet |
| `after` | 142 | differs |  | the VM's own timers (no id back); Okay.Timer.after schedules an engine timer and returns its id |
| `every` | 149 | differs |  | the VM's own timers (no id back); Okay.Timer.every schedules an engine timer and returns its id |
| `cancel_timers` | 156 | missing |  | no OkayEngine API entry does this yet |
| `timer` | 160 | missing |  | no OkayEngine API entry does this yet |
| `axis_x` | 170 | missing |  | no OkayEngine API entry does this yet |
| `axis_y` | 171 | missing |  | no OkayEngine API entry does this yet |
| `score` | 179 | missing |  | no OkayEngine API entry does this yet |
| `add_score` | 184 | missing |  | no OkayEngine API entry does this yet |
| `set_score` | 192 | missing |  | no OkayEngine API entry does this yet |
| `spawn` | 198 | differs |  | instantiates a prefab file here; Okay.Net.spawn spawns over the network |
| `spawn3` | 211 | missing |  | no OkayEngine API entry does this yet |
| `pool_get` | 236 | missing |  | no OkayEngine API entry does this yet |
| `pool_release` | 250 | missing |  | no OkayEngine API entry does this yet |
| `pool_prewarm` | 255 | missing |  | no OkayEngine API entry does this yet |
| `pool_idle` | 264 | missing |  | no OkayEngine API entry does this yet |
| `destroy` | 271 | missing |  | no OkayEngine API entry does this yet |
| `activate` | 277 | missing |  | no OkayEngine API entry does this yet |
| `deactivate` | 281 | missing |  | no OkayEngine API entry does this yet |
| `exists` | 285 | differs |  | whether an object exists; Okay.Save.exists is about a save slot |
| `position_of` | 298 | missing |  | no OkayEngine API entry does this yet |
| `set_active_of` | 303 | missing |  | no OkayEngine API entry does this yet |
| `set_text_of` | 310 | differs |  | the object's name comes first; the API takes the text first |
| `move_toward_object` | 315 | missing |  | no OkayEngine API entry does this yet |
| `face` | 324 | differs |  | turns toward a named object on Y or Z; Okay.Transform.face takes a point |
| `is_active` | 333 | missing |  | no OkayEngine API entry does this yet |
| `set_parent` | 340 | differs |  | an unknown parent's name leaves the object where it is; the API moves it to the root |
| `detach` | 347 | missing |  | no OkayEngine API entry does this yet |
| `has_parent` | 352 | missing |  | no OkayEngine API entry does this yet |
| `child_count` | 358 | missing |  | no OkayEngine API entry does this yet |
| `get_child` | 363 | missing |  | no OkayEngine API entry does this yet |
| `parent_of` | 371 | differs |  | the parent's name; the API gives the object |
| `hurt` | 380 | missing |  | no OkayEngine API entry does this yet |
| `heal` | 393 | component | `Stats.Heal` | same engine call as the generated binding |
| `add_xp` | 402 | component | `Stats.AddXP` | same engine call as the generated binding |
| `get_hp` | 407 | missing |  | no OkayEngine API entry does this yet |
| `get_max_hp` | 416 | missing |  | no OkayEngine API entry does this yet |
| `obj_x` | 427 | missing |  | no OkayEngine API entry does this yet |
| `obj_y` | 432 | missing |  | no OkayEngine API entry does this yet |
| `obj_z` | 437 | missing |  | no OkayEngine API entry does this yet |
| `npc_goto` | 458 | missing |  | no OkayEngine API entry does this yet |
| `npc_stop` | 464 | missing |  | no OkayEngine API entry does this yet |
| `npc_busy` | 470 | missing |  | no OkayEngine API entry does this yet |
| `npc_state` | 476 | missing |  | no OkayEngine API entry does this yet |
| `build_enter` | 502 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_exit` | 506 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_toggle` | 510 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_active` | 514 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_link_mode` | 518 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_palette_clear` | 522 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_palette_add` | 527 | differs |  | -1 and quiet without BuildMode, three texts; the API reports a missing BuildMode and checks the prefab path |
| `build_palette_select` | 531 | differs |  | answers yes / no and is quiet without BuildMode; the API answers nothing and reports it |
| `build_selected` | 535 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_save` | 540 | missing |  | no OkayEngine API entry does this yet |
| `build_load` | 547 | missing |  | no OkayEngine API entry does this yet |
| `build_exists` | 554 | missing |  | no OkayEngine API entry does this yet |
| `build_clear` | 560 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_undo` | 565 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_redo` | 566 | differs |  | drives the scene's first BuildMode (the player's) and is quiet without one; the Okay.Inventory build entries act on the target object's BuildMode, so old scripts keep this name |
| `build_count` | 568 | missing |  | no OkayEngine API entry does this yet |
| `dist_to` | 575 | missing |  | no OkayEngine API entry does this yet |
| `vel_toward` | 586 | missing |  | no OkayEngine API entry does this yet |
| `look_at` | 601 | missing |  | no OkayEngine API entry does this yet |
| `aim` | 614 | missing |  | no OkayEngine API entry does this yet |
| `grid_snap` | 624 | missing |  | no OkayEngine API entry does this yet |
| `follow` | 644 | differs |  | this object chases a named one; Okay.Camera.follow points the camera |
| `follow3` | 661 | missing |  | no OkayEngine API entry does this yet |
| `flee` | 677 | missing |  | no OkayEngine API entry does this yet |
| `platformer` | 697 | missing |  | no OkayEngine API entry does this yet |
| `on_key` | 716 | missing |  | no OkayEngine API entry does this yet |
| `smooth_follow` | 727 | missing |  | no OkayEngine API entry does this yet |
| `spring_to` | 740 | missing |  | no OkayEngine API entry does this yet |
| `patrol` | 749 | missing |  | no OkayEngine API entry does this yet |
| `orbit` | 769 | missing |  | no OkayEngine API entry does this yet |
| `on_key_move` | 782 | differs |  | reads WASD and moves on the XY plane (or drives a 2D body); no API entry does that |
| `on_key_move3` | 797 | differs |  | reads WASD and moves on the XZ ground (or drives a 3D body); no API entry does that |
| `shoot_at` | 812 | missing |  | no OkayEngine API entry does this yet |
| `spawn_wave` | 832 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetSetting` | 866 | component | `VehicleController.SetSetting` | same engine call as the generated binding |
| `Vehicle.GetSetting` | 870 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.ApplyPreset` | 874 | component | `VehicleController.ApplyPreset` | same engine call as the generated binding |
| `Vehicle.SetThrottle` | 877 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetBrake` | 878 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetSteer` | 879 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetHandbrake` | 880 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Boost` | 881 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Horn` | 882 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Lights` | 883 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.ClearInput` | 884 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Recover` | 885 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Eject` | 886 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Enter` | 887 | component | `VehicleSeat.Enter` | same engine call as the generated binding |
| `Vehicle.Speed` | 894 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Gear` | 895 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Rpm` | 896 | missing |  | no OkayEngine API entry does this yet |
| `Quaternion.Euler` | 897 | remove | `Okay.Transform.set_rotation (degrees)` | okay_api.json retired this name |
| `AddComponent` | 903 | remove | `Okay.Objects.add_component` | okay_api.json retired this name |
| `Input.GetAxis` | 926 | remove | `Okay.Input.action_direction` | okay_api.json retired this name |
| `gameObject.SetActive` | 931 | remove | `Okay.Objects.set_on` | okay_api.json retired this name |
| `GetComponent` | 936 | remove | `Okay.Objects.component` | okay_api.json retired this name |
| `math_repeat` | 949 | missing |  | no OkayEngine API entry does this yet |
| `inverse_lerp` | 956 | missing |  | no OkayEngine API entry does this yet |
| `approximately` | 963 | language |  | calls nothing of the engine: standard library |
| `delta_angle` | 967 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_Input.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `action_x` | 13 | differs |  | one number (x); Okay.Input.action_direction gives the vector |
| `action_y` | 14 | differs |  | one number (y); Okay.Input.action_direction gives the vector |
| `action_buffered` | 17 | missing |  | no OkayEngine API entry does this yet |
| `action_consume` | 18 | missing |  | no OkayEngine API entry does this yet |
| `action_double_tap` | 19 | missing |  | no OkayEngine API entry does this yet |
| `action_held` | 20 | differs |  | seconds held; the API answers yes / no |
| `action_hold` | 21 | missing |  | no OkayEngine API entry does this yet |
| `action_hold_done` | 22 | missing |  | no OkayEngine API entry does this yet |
| `input_device` | 25 | missing |  | no OkayEngine API entry does this yet |
| `action_label` | 33 | missing |  | no OkayEngine API entry does this yet |
| `action_conflicts` | 41 | missing |  | no OkayEngine API entry does this yet |
| `rebind_swap` | 46 | missing |  | no OkayEngine API entry does this yet |
| `reset_bindings` | 47 | missing |  | no OkayEngine API entry does this yet |
| `input_preset` | 48 | missing |  | no OkayEngine API entry does this yet |
| `set_response` | 49 | missing |  | no OkayEngine API entry does this yet |
| `response_curve` | 59 | missing |  | no OkayEngine API entry does this yet |
| `haptic` | 64 | missing |  | no OkayEngine API entry does this yet |
| `haptic_strength` | 65 | missing |  | no OkayEngine API entry does this yet |
| `key_positions` | 67 | missing |  | no OkayEngine API entry does this yet |
| `pad_name` | 74 | missing |  | no OkayEngine API entry does this yet |
| `pad_family` | 75 | missing |  | no OkayEngine API entry does this yet |
| `pad_ids` | 76 | missing |  | no OkayEngine API entry does this yet |
| `pad_mapping` | 77 | missing |  | no OkayEngine API entry does this yet |
| `pad_info` | 78 | missing |  | no OkayEngine API entry does this yet |
| `pad_raw` | 79 | missing |  | no OkayEngine API entry does this yet |
| `pad_battery` | 80 | missing |  | no OkayEngine API entry does this yet |
| `pad_button_name` | 81 | missing |  | no OkayEngine API entry does this yet |
| `input_button_name` | 85 | missing |  | no OkayEngine API entry does this yet |
| `pad_event` | 98 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_start` | 101 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_active` | 102 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_prompt` | 103 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_skip` | 111 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_back` | 112 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_cancel` | 113 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_save` | 114 | missing |  | no OkayEngine API entry does this yet |
| `pad_setup_clear` | 115 | missing |  | no OkayEngine API entry does this yet |
| `pad_lightbar` | 116 | missing |  | no OkayEngine API entry does this yet |
| `pad_trigger_rumble` | 120 | missing |  | no OkayEngine API entry does this yet |
| `pad_swap` | 124 | missing |  | no OkayEngine API entry does this yet |
| `pad_touch` | 125 | missing |  | no OkayEngine API entry does this yet |
| `pad_gyro` | 131 | missing |  | no OkayEngine API entry does this yet |
| `ia_use_default` | 146 | missing |  | no OkayEngine API entry does this yet |
| `ia_load` | 147 | missing |  | no OkayEngine API entry does this yet |
| `ia_join` | 148 | missing |  | no OkayEngine API entry does this yet |
| `ia_poll_join` | 149 | missing |  | no OkayEngine API entry does this yet |
| `ia_leave` | 150 | missing |  | no OkayEngine API entry does this yet |
| `ia_my_player` | 152 | component | `LocalPlayerInput.GetPlayerIndex` | same engine call as the generated binding |
| `ia_players` | 157 | missing |  | no OkayEngine API entry does this yet |
| `ia_value` | 159 | missing |  | no OkayEngine API entry does this yet |
| `ia_x` | 160 | remove | `ia_value` | the same body as this built-in |
| `ia_y` | 161 | missing |  | no OkayEngine API entry does this yet |
| `ia_z` | 162 | missing |  | no OkayEngine API entry does this yet |
| `ia_down` | 166 | missing |  | no OkayEngine API entry does this yet |
| `ia_pressed` | 167 | missing |  | no OkayEngine API entry does this yet |
| `ia_released` | 168 | missing |  | no OkayEngine API entry does this yet |
| `ia_started` | 169 | missing |  | no OkayEngine API entry does this yet |
| `ia_performed` | 170 | missing |  | no OkayEngine API entry does this yet |
| `ia_canceled` | 171 | missing |  | no OkayEngine API entry does this yet |
| `ia_progress` | 172 | missing |  | no OkayEngine API entry does this yet |
| `ia_phase` | 173 | missing |  | no OkayEngine API entry does this yet |
| `ia_event` | 174 | missing |  | no OkayEngine API entry does this yet |
| `ia_map` | 175 | missing |  | no OkayEngine API entry does this yet |
| `ia_map_enabled` | 176 | missing |  | no OkayEngine API entry does this yet |
| `ia_scheme` | 177 | missing |  | no OkayEngine API entry does this yet |
| `ia_set_scheme` | 178 | missing |  | no OkayEngine API entry does this yet |
| `ia_rebind` | 179 | missing |  | no OkayEngine API entry does this yet |
| `ia_conflicts` | 183 | missing |  | no OkayEngine API entry does this yet |
| `ia_reset_bindings` | 189 | missing |  | no OkayEngine API entry does this yet |
| `ia_save` | 190 | missing |  | no OkayEngine API entry does this yet |
| `ia_label` | 191 | missing |  | no OkayEngine API entry does this yet |
| `gamepad_count` | 203 | missing |  | no OkayEngine API entry does this yet |
| `gamepad_connected` | 204 | missing |  | no OkayEngine API entry does this yet |
| `set_per_player` | 205 | missing |  | no OkayEngine API entry does this yet |
| `input_record` | 209 | missing |  | no OkayEngine API entry does this yet |
| `gesture` | 225 | missing |  | no OkayEngine API entry does this yet |
| `swipe_direction` | 228 | missing |  | no OkayEngine API entry does this yet |
| `pinch_scale` | 229 | missing |  | no OkayEngine API entry does this yet |
| `twist_degrees` | 230 | missing |  | no OkayEngine API entry does this yet |
| `is_touch_screen` | 231 | missing |  | no OkayEngine API entry does this yet |
| `rumble` | 232 | missing |  | no OkayEngine API entry does this yet |
| `define_action` | 245 | missing |  | no OkayEngine API entry does this yet |
| `define_direction` | 246 | missing |  | no OkayEngine API entry does this yet |
| `reset_controls` | 247 | missing |  | no OkayEngine API entry does this yet |
| `rebind` | 248 | missing |  | no OkayEngine API entry does this yet |
| `mouse_x` | 251 | differs |  | one number; the API gives the position as a vector |
| `mouse_y` | 252 | differs |  | one number; the API gives the position as a vector |
| `move_towards` | 256 | language |  | calls nothing of the engine: standard library |
| `dot` | 260 | language |  | calls nothing of the engine: standard library |
| `to_fixed` | 264 | missing |  | no OkayEngine API entry does this yet |
| `gamepad_x` | 270 | missing |  | no OkayEngine API entry does this yet |
| `gamepad_y` | 271 | missing |  | no OkayEngine API entry does this yet |
| `gamepad` | 272 | missing |  | no OkayEngine API entry does this yet |
| `gamepad_down` | 275 | missing |  | no OkayEngine API entry does this yet |
| `dist` | 284 | language |  | calls nothing of the engine: standard library |
| `get` | 289 | differs |  | this script's own variable, none when unknown; Okay.Scripts.get reads any object's scripts and reports an unknown one |
| `set` | 294 | differs |  | this script's own variable; Okay.Scripts.set writes any object's scripts and reports an unknown name |

### `OkayScriptVM_Inventory.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `ik_set_pole` | 43 | missing |  | no OkayEngine API entry does this yet |
| `anim_prev_state` | 51 | component | `AnimStateMachine.Previous` | same engine call as the generated binding |
| `anim_state_time` | 54 | component | `AnimStateMachine.StateTime` | same engine call as the generated binding |
| `anim_normalized_time` | 57 | component | `AnimStateMachine.NormalizedTime` | same engine call as the generated binding |
| `anim_goto` | 60 | component | `AnimStateMachine.GoTo` | same engine call as the generated binding |
| `anim_event` | 64 | component | `Character.NextAnimEvent` | same engine call as the generated binding |
| `net_host` | 73 | missing |  | no OkayEngine API entry does this yet |
| `net_join` | 78 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_Math.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `ease_in` | 12 | language |  | calls nothing of the engine: standard library |
| `ease_out` | 13 | language |  | calls nothing of the engine: standard library |
| `ease_in_out` | 14 | missing |  | no OkayEngine API entry does this yet |
| `ease_in_cubic` | 18 | language |  | calls nothing of the engine: standard library |
| `ease_out_cubic` | 19 | language |  | calls nothing of the engine: standard library |
| `ease_in_out_cubic` | 20 | missing |  | no OkayEngine API entry does this yet |
| `ease_back` | 26 | language |  | calls nothing of the engine: standard library |
| `ease_elastic` | 31 | language |  | calls nothing of the engine: standard library |
| `ease_bounce` | 37 | missing |  | no OkayEngine API entry does this yet |
| `ease_curve` | 46 | missing |  | no OkayEngine API entry does this yet |
| `lerp_color` | 53 | language |  | calls nothing of the engine: standard library |

### `OkayScriptVM_Navigation.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `nav_path_exists` | 58 | missing |  | no OkayEngine API entry does this yet |
| `nav_path_length` | 62 | missing |  | no OkayEngine API entry does this yet |
| `nav_point_walkable` | 75 | missing |  | no OkayEngine API entry does this yet |
| `nav_nearest_point` | 79 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_Network.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `net_host_relay` | 11 | missing |  | no OkayEngine API entry does this yet |
| `net_join_relay` | 17 | missing |  | no OkayEngine API entry does this yet |
| `net_launch_join` | 25 | missing |  | no OkayEngine API entry does this yet |
| `net_join_link` | 29 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_open` | 37 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_close` | 38 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_is_open` | 39 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_refresh` | 40 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_busy` | 45 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_count` | 46 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_name` | 53 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_map` | 54 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_address` | 55 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_players` | 56 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_max` | 57 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_ping` | 58 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_locked` | 59 | missing |  | no OkayEngine API entry does this yet |
| `net_browser_join` | 60 | missing |  | no OkayEngine API entry does this yet |
| `net_set_score` | 71 | missing |  | no OkayEngine API entry does this yet |
| `net_score` | 77 | missing |  | no OkayEngine API entry does this yet |
| `net_peer_name` | 81 | missing |  | no OkayEngine API entry does this yet |
| `net_roster_count` | 85 | missing |  | no OkayEngine API entry does this yet |
| `net_roster_id` | 89 | missing |  | no OkayEngine API entry does this yet |
| `net.host` | 106 | missing |  | no OkayEngine API entry does this yet |
| `net.join` | 110 | missing |  | no OkayEngine API entry does this yet |
| `net.host_or_join` | 122 | missing |  | no OkayEngine API entry does this yet |
| `net.join_lan` | 126 | missing |  | no OkayEngine API entry does this yet |
| `net.host_online` | 135 | missing |  | no OkayEngine API entry does this yet |
| `net.join_code` | 140 | missing |  | no OkayEngine API entry does this yet |
| `net.relay` | 144 | missing |  | no OkayEngine API entry does this yet |
| `net.room_code` | 150 | missing |  | no OkayEngine API entry does this yet |
| `net.path` | 152 | missing |  | no OkayEngine API entry does this yet |
| `net.leave` | 153 | missing |  | no OkayEngine API entry does this yet |
| `net.is_host` | 154 | missing |  | no OkayEngine API entry does this yet |
| `net.connected` | 155 | missing |  | no OkayEngine API entry does this yet |
| `net.id` | 158 | missing |  | no OkayEngine API entry does this yet |
| `net.players` | 159 | differs |  | a list of player ids; Okay.Net.player_count is a number |
| `net.player_count` | 165 | differs |  | the NetworkManager's count; the API counts through Net |
| `net.player_name` | 166 | differs |  | a player's name; Okay.Net.player_count is a number |
| `net.send` | 173 | missing |  | no OkayEngine API entry does this yet |
| `net.send_to` | 178 | missing |  | no OkayEngine API entry does this yet |
| `net.on` | 193 | missing |  | no OkayEngine API entry does this yet |
| `net.off` | 203 | missing |  | no OkayEngine API entry does this yet |
| `net.spawn` | 211 | missing |  | no OkayEngine API entry does this yet |
| `net.set` | 212 | missing |  | no OkayEngine API entry does this yet |
| `net.get` | 213 | missing |  | no OkayEngine API entry does this yet |
| `net.time` | 214 | missing |  | no OkayEngine API entry does this yet |
| `net.ping` | 215 | missing |  | no OkayEngine API entry does this yet |
| `net.error` | 216 | missing |  | no OkayEngine API entry does this yet |
| `net.is_mine` | 224 | missing |  | no OkayEngine API entry does this yet |
| `net.is_predicted` | 228 | missing |  | no OkayEngine API entry does this yet |
| `net.give` | 229 | missing |  | no OkayEngine API entry does this yet |
| `net.request` | 233 | missing |  | no OkayEngine API entry does this yet |
| `net.owner` | 234 | missing |  | no OkayEngine API entry does this yet |
| `net.simulate` | 235 | missing |  | no OkayEngine API entry does this yet |
| `net.loss` | 243 | missing |  | no OkayEngine API entry does this yet |
| `net.bytes_in` | 244 | missing |  | no OkayEngine API entry does this yet |
| `net.bytes_out` | 245 | missing |  | no OkayEngine API entry does this yet |
| `net.show_stats` | 247 | missing |  | no OkayEngine API entry does this yet |
| `net.stats_text` | 252 | missing |  | no OkayEngine API entry does this yet |
| `net.migration` | 259 | missing |  | no OkayEngine API entry does this yet |
| `net.migrations` | 272 | missing |  | no OkayEngine API entry does this yet |
| `net.migrating` | 273 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_start` | 278 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_stop` | 306 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_frame` | 307 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_confirmed` | 308 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_resimulating` | 309 | missing |  | no OkayEngine API entry does this yet |
| `net.rollback_players` | 310 | differs |  | the rollback session's players; Okay.Net.player_count is a number |
| `net.rollback_running` | 315 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_join` | 325 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_cancel` | 334 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_state` | 336 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_time` | 339 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_count` | 340 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_error` | 341 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_is_host` | 342 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_auto` | 344 | missing |  | no OkayEngine API entry does this yet |
| `net_queue_accept` | 348 | missing |  | no OkayEngine API entry does this yet |
| `net_match_start` | 362 | missing |  | no OkayEngine API entry does this yet |
| `net_match_end` | 368 | missing |  | no OkayEngine API entry does this yet |
| `net_match_seconds` | 379 | missing |  | no OkayEngine API entry does this yet |
| `net_match_status` | 384 | missing |  | no OkayEngine API entry does this yet |
| `net_stats_top` | 387 | missing |  | no OkayEngine API entry does this yet |
| `net_stats_mine` | 402 | missing |  | no OkayEngine API entry does this yet |
| `net_teleport` | 415 | missing |  | no OkayEngine API entry does this yet |
| `net_max_speed` | 423 | missing |  | no OkayEngine API entry does this yet |
| `net_rate_limit` | 427 | missing |  | no OkayEngine API entry does this yet |
| `net_anticheat` | 435 | missing |  | no OkayEngine API entry does this yet |
| `net_anticheat_load` | 439 | missing |  | no OkayEngine API entry does this yet |
| `net_violations` | 447 | missing |  | no OkayEngine API entry does this yet |
| `net_hit` | 454 | missing |  | no OkayEngine API entry does this yet |
| `net_budget` | 464 | missing |  | no OkayEngine API entry does this yet |
| `net_invite_friends` | 473 | missing |  | no OkayEngine API entry does this yet |
| `net_tick` | 483 | missing |  | no OkayEngine API entry does this yet |
| `net_tick_rate` | 484 | missing |  | no OkayEngine API entry does this yet |
| `net_set_pawn` | 492 | missing |  | no OkayEngine API entry does this yet |
| `net_authoritative` | 500 | missing |  | no OkayEngine API entry does this yet |
| `net_relay_ready` | 506 | missing |  | no OkayEngine API entry does this yet |
| `net_disconnect` | 509 | remove | `net.leave` | the same body as this built-in |
| `net_connected` | 513 | differs |  | 1 / 0 from the NetworkManager; the API answers yes / no from Net |
| `net_is_server` | 514 | missing |  | no OkayEngine API entry does this yet |
| `net_is_client` | 515 | missing |  | no OkayEngine API entry does this yet |
| `net_id` | 516 | remove | `net.id` | the same body as this built-in |
| `net_peers` | 517 | missing |  | no OkayEngine API entry does this yet |
| `net_ping` | 518 | missing |  | no OkayEngine API entry does this yet |
| `net_room` | 520 | missing |  | no OkayEngine API entry does this yet |
| `net_ready` | 526 | missing |  | no OkayEngine API entry does this yet |
| `net_ready_count` | 530 | missing |  | no OkayEngine API entry does this yet |
| `net_all_ready` | 531 | missing |  | no OkayEngine API entry does this yet |
| `net_start_match` | 532 | missing |  | no OkayEngine API entry does this yet |
| `net_match_started` | 533 | missing |  | no OkayEngine API entry does this yet |
| `net_name` | 534 | missing |  | no OkayEngine API entry does this yet |
| `net_auth_token` | 540 | missing |  | no OkayEngine API entry does this yet |
| `net_user_id` | 545 | missing |  | no OkayEngine API entry does this yet |
| `net_encrypt` | 550 | missing |  | no OkayEngine API entry does this yet |
| `net_pin_host` | 557 | missing |  | no OkayEngine API entry does this yet |
| `net_encrypted` | 567 | missing |  | no OkayEngine API entry does this yet |
| `mm_host` | 578 | missing |  | no OkayEngine API entry does this yet |
| `mm_heartbeat` | 586 | missing |  | no OkayEngine API entry does this yet |
| `mm_unregister` | 590 | missing |  | no OkayEngine API entry does this yet |
| `mm_refresh` | 594 | missing |  | no OkayEngine API entry does this yet |
| `mm_count` | 598 | missing |  | no OkayEngine API entry does this yet |
| `mm_name` | 605 | missing |  | no OkayEngine API entry does this yet |
| `mm_addr` | 606 | missing |  | no OkayEngine API entry does this yet |
| `mm_port` | 607 | missing |  | no OkayEngine API entry does this yet |
| `mm_players` | 608 | missing |  | no OkayEngine API entry does this yet |
| `mm_max` | 609 | missing |  | no OkayEngine API entry does this yet |
| `mm_room` | 610 | missing |  | no OkayEngine API entry does this yet |
| `mm_join` | 612 | missing |  | no OkayEngine API entry does this yet |
| `net_send` | 620 | differs |  | the NetworkManager; the API sends through Net and answers whether it went |
| `net_send_to` | 624 | differs |  | the NetworkManager and no answer; the API sends through Net and answers whether it went |
| `net_chat` | 629 | missing |  | no OkayEngine API entry does this yet |
| `net_rpc` | 634 | missing |  | no OkayEngine API entry does this yet |
| `net_send_reliable` | 639 | missing |  | no OkayEngine API entry does this yet |
| `net_send_reliable_to` | 643 | missing |  | no OkayEngine API entry does this yet |
| `net_kick` | 648 | missing |  | no OkayEngine API entry does this yet |
| `net_was_kicked` | 652 | missing |  | no OkayEngine API entry does this yet |
| `net_server_name` | 653 | missing |  | no OkayEngine API entry does this yet |
| `net_poll` | 656 | missing |  | no OkayEngine API entry does this yet |
| `net_msg_channel` | 666 | missing |  | no OkayEngine API entry does this yet |
| `net_msg_data` | 667 | missing |  | no OkayEngine API entry does this yet |
| `net_msg_from` | 668 | missing |  | no OkayEngine API entry does this yet |
| `net_set` | 671 | missing |  | no OkayEngine API entry does this yet |
| `net_spawn` | 676 | differs |  | x, y, z numbers through the NetworkManager; the API takes a vector through Net |
| `net_spawn_owned` | 685 | missing |  | no OkayEngine API entry does this yet |
| `net_despawn` | 696 | missing |  | no OkayEngine API entry does this yet |
| `net_get` | 700 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_id` | 714 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_owned` | 717 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc` | 720 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_to` | 725 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_reliable` | 730 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_poll` | 735 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_name` | 745 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_data` | 746 | missing |  | no OkayEngine API entry does this yet |
| `net_obj_rpc_from` | 747 | missing |  | no OkayEngine API entry does this yet |
| `net_syncvar_set` | 748 | missing |  | no OkayEngine API entry does this yet |
| `net_syncvar_get` | 762 | missing |  | no OkayEngine API entry does this yet |
| `steam_name` | 777 | missing |  | no OkayEngine API entry does this yet |
| `steam_unlock` | 778 | missing |  | no OkayEngine API entry does this yet |
| `steam_is_unlocked` | 784 | missing |  | no OkayEngine API entry does this yet |
| `steam_clear` | 787 | missing |  | no OkayEngine API entry does this yet |
| `steam_set_stat` | 791 | missing |  | no OkayEngine API entry does this yet |
| `steam_get_stat` | 795 | missing |  | no OkayEngine API entry does this yet |
| `steam_inc_stat` | 798 | missing |  | no OkayEngine API entry does this yet |
| `steam_store` | 801 | missing |  | no OkayEngine API entry does this yet |
| `steam_leaderboard` | 802 | missing |  | no OkayEngine API entry does this yet |
| `steam_cloud_write` | 806 | missing |  | no OkayEngine API entry does this yet |
| `steam_cloud_read` | 809 | missing |  | no OkayEngine API entry does this yet |
| `steam_progress` | 812 | missing |  | no OkayEngine API entry does this yet |
| `steam_presence` | 816 | missing |  | no OkayEngine API entry does this yet |
| `steam_friends` | 820 | missing |  | no OkayEngine API entry does this yet |
| `steam_owns` | 821 | missing |  | no OkayEngine API entry does this yet |
| `steam_owns_dlc` | 822 | missing |  | no OkayEngine API entry does this yet |
| `steam_achievement_count` | 823 | missing |  | no OkayEngine API entry does this yet |
| `steam_language` | 824 | missing |  | no OkayEngine API entry does this yet |
| `steam_leaderboard_top` | 826 | missing |  | no OkayEngine API entry does this yet |
| `steam_overlay` | 836 | missing |  | no OkayEngine API entry does this yet |
| `steam_cloud_has` | 841 | missing |  | no OkayEngine API entry does this yet |
| `steam_cloud_delete` | 844 | missing |  | no OkayEngine API entry does this yet |
| `steam_cloud_count` | 847 | missing |  | no OkayEngine API entry does this yet |
| `steam_workshop_publish` | 870 | missing |  | no OkayEngine API entry does this yet |
| `steam_workshop_subscribe` | 878 | missing |  | no OkayEngine API entry does this yet |
| `steam_workshop_unsubscribe` | 882 | missing |  | no OkayEngine API entry does this yet |
| `steam_workshop_count` | 886 | missing |  | no OkayEngine API entry does this yet |
| `steam_workshop_path` | 889 | missing |  | no OkayEngine API entry does this yet |
| `steam_set_stat_int` | 895 | missing |  | no OkayEngine API entry does this yet |
| `steam_get_stat_int` | 899 | missing |  | no OkayEngine API entry does this yet |
| `steam_inc_stat_int` | 902 | missing |  | no OkayEngine API entry does this yet |
| `steam_achievement_name` | 906 | missing |  | no OkayEngine API entry does this yet |
| `steam_get_presence` | 910 | missing |  | no OkayEngine API entry does this yet |
| `steam_friend_name` | 920 | missing |  | no OkayEngine API entry does this yet |
| `steam_friend_id` | 923 | missing |  | no OkayEngine API entry does this yet |
| `steam_invite` | 926 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_create` | 936 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_join` | 941 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_leave` | 946 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_current` | 947 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_set_data` | 948 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_get_data` | 952 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_list` | 958 | missing |  | no OkayEngine API entry does this yet |
| `steam_lobby_members` | 967 | missing |  | no OkayEngine API entry does this yet |
| `pf_login` | 982 | missing |  | no OkayEngine API entry does this yet |
| `pf_login_password` | 987 | missing |  | no OkayEngine API entry does this yet |
| `pf_register` | 992 | missing |  | no OkayEngine API entry does this yet |
| `pf_logged_in` | 997 | missing |  | no OkayEngine API entry does this yet |
| `pf_id` | 998 | missing |  | no OkayEngine API entry does this yet |
| `pf_error` | 999 | missing |  | no OkayEngine API entry does this yet |
| `pf_name` | 1000 | missing |  | no OkayEngine API entry does this yet |
| `pf_set_stat` | 1003 | missing |  | no OkayEngine API entry does this yet |
| `pf_leaderboard_top` | 1008 | missing |  | no OkayEngine API entry does this yet |
| `pf_save` | 1021 | missing |  | no OkayEngine API entry does this yet |
| `pf_load` | 1025 | missing |  | no OkayEngine API entry does this yet |
| `pf_delete` | 1030 | missing |  | no OkayEngine API entry does this yet |
| `account_register` | 1040 | missing |  | no OkayEngine API entry does this yet |
| `account_login` | 1044 | missing |  | no OkayEngine API entry does this yet |
| `account_logout` | 1048 | missing |  | no OkayEngine API entry does this yet |
| `account_is_logged_in` | 1049 | missing |  | no OkayEngine API entry does this yet |
| `account_is_online` | 1050 | missing |  | no OkayEngine API entry does this yet |
| `account_username` | 1051 | missing |  | no OkayEngine API entry does this yet |
| `account_token` | 1052 | missing |  | no OkayEngine API entry does this yet |
| `account_error` | 1053 | missing |  | no OkayEngine API entry does this yet |
| `account_verify` | 1055 | missing |  | no OkayEngine API entry does this yet |
| `account_get` | 1059 | missing |  | no OkayEngine API entry does this yet |
| `account_post` | 1064 | missing |  | no OkayEngine API entry does this yet |
| `cloud_save` | 1071 | missing |  | no OkayEngine API entry does this yet |
| `cloud_load` | 1074 | missing |  | no OkayEngine API entry does this yet |
| `cloud_has` | 1077 | missing |  | no OkayEngine API entry does this yet |
| `cloud_delete` | 1080 | missing |  | no OkayEngine API entry does this yet |
| `cloud_list` | 1083 | missing |  | no OkayEngine API entry does this yet |
| `leaderboard_submit` | 1092 | missing |  | no OkayEngine API entry does this yet |
| `leaderboard_top` | 1095 | missing |  | no OkayEngine API entry does this yet |
| `data_num` | 1107 | missing |  | no OkayEngine API entry does this yet |
| `data_str` | 1113 | missing |  | no OkayEngine API entry does this yet |
| `data_has` | 1119 | missing |  | no OkayEngine API entry does this yet |
| `data_set` | 1125 | missing |  | no OkayEngine API entry does this yet |
| `data_save` | 1130 | missing |  | no OkayEngine API entry does this yet |
| `prefs_set` | 1135 | missing |  | no OkayEngine API entry does this yet |
| `prefs_get` | 1142 | missing |  | no OkayEngine API entry does this yet |
| `prefs_get_str` | 1146 | missing |  | no OkayEngine API entry does this yet |
| `prefs_save` | 1151 | differs |  | takes a file name; the API always writes game.okayprefs |
| `prefs_load` | 1156 | missing |  | no OkayEngine API entry does this yet |
| `save` | 1172 | differs |  | a key in a save file; Okay.Save.save writes a whole-game slot |
| `load` | 1181 | differs |  | a key from a save file; Okay.Save.load loads a whole-game slot |
| `save_has` | 1190 | missing |  | no OkayEngine API entry does this yet |
| `save_delete` | 1195 | missing |  | no OkayEngine API entry does this yet |
| `save_clear` | 1201 | missing |  | no OkayEngine API entry does this yet |
| `save_delete_file` | 1208 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_Physics.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `set_x` | 11 | missing |  | no OkayEngine API entry does this yet |
| `set_y` | 12 | missing |  | no OkayEngine API entry does this yet |
| `set_z` | 13 | missing |  | no OkayEngine API entry does this yet |
| `pos_z` | 14 | missing |  | no OkayEngine API entry does this yet |
| `set_scale3` | 24 | differs |  | x, y, z numbers; the API takes a vector |
| `set_scale` | 30 | differs |  | one number for all three axes; the API takes a vector |
| `scale_x` | 34 | differs |  | one number; the API gives the scale as a vector |
| `scale_y` | 35 | differs |  | one number; the API gives the scale as a vector |
| `scale_z` | 36 | differs |  | one number; the API gives the scale as a vector |
| `dist3_to` | 38 | missing |  | no OkayEngine API entry does this yet |
| `move_toward3` | 47 | missing |  | no OkayEngine API entry does this yet |
| `look_at3` | 62 | missing |  | no OkayEngine API entry does this yet |
| `set_mesh` | 76 | missing |  | no OkayEngine API entry does this yet |
| `velocity_z` | 86 | differs |  | one number; the API gives the velocity as a vector |
| `set_vz` | 91 | missing |  | no OkayEngine API entry does this yet |
| `jump` | 99 | missing |  | no OkayEngine API entry does this yet |
| `stop` | 108 | differs |  | stops the body; Okay.Audio.stop stops a sound |
| `is_moving` | 116 | missing |  | no OkayEngine API entry does this yet |
| `face_velocity` | 123 | differs |  | turns the object along its velocity; no API entry does that |
| `cooldown` | 135 | missing |  | no OkayEngine API entry does this yet |
| `once` | 146 | missing |  | no OkayEngine API entry does this yet |
| `set_active` | 163 | missing |  | no OkayEngine API entry does this yet |
| `self_active` | 167 | missing |  | no OkayEngine API entry does this yet |
| `destroy_obj` | 171 | missing |  | no OkayEngine API entry does this yet |
| `forward_x` | 178 | differs |  | one number; the API gives the direction as a vector |
| `forward_y` | 179 | differs |  | one number; the API gives the direction as a vector |
| `forward_z` | 180 | differs |  | one number; the API gives the direction as a vector |
| `right_x` | 181 | differs |  | one number; the API gives the direction as a vector |
| `right_y` | 182 | differs |  | one number; the API gives the direction as a vector |
| `right_z` | 183 | differs |  | one number; the API gives the direction as a vector |
| `move_forward` | 185 | differs |  | moves along its forward by a distance; no API entry does that |
| `move_right` | 189 | differs |  | moves along its right by a distance; no API entry does that |
| `clamp01` | 198 | language |  | calls nothing of the engine: standard library |
| `dist3` | 199 | language |  | calls nothing of the engine: standard library |
| `fps` | 207 | missing |  | no OkayEngine API entry does this yet |
| `raycast_hit3` | 213 | missing |  | no OkayEngine API entry does this yet |
| `raycast3` | 246 | missing |  | no OkayEngine API entry does this yet |
| `raycast_all3` | 262 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_count` | 282 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_object` | 283 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_dist` | 284 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_point` | 285 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_normal` | 286 | missing |  | no OkayEngine API entry does this yet |
| `sphere_cast3` | 289 | missing |  | no OkayEngine API entry does this yet |
| `box_cast3` | 302 | missing |  | no OkayEngine API entry does this yet |
| `capsule_cast3` | 317 | missing |  | no OkayEngine API entry does this yet |
| `box_cast` | 359 | missing |  | no OkayEngine API entry does this yet |
| `capsule_cast` | 378 | missing |  | no OkayEngine API entry does this yet |
| `overlap_box` | 403 | missing |  | no OkayEngine API entry does this yet |
| `overlap_capsule` | 412 | missing |  | no OkayEngine API entry does this yet |
| `overlap_sphere3` | 426 | missing |  | no OkayEngine API entry does this yet |
| `overlap_box3` | 433 | missing |  | no OkayEngine API entry does this yet |
| `overlap_capsule3` | 441 | missing |  | no OkayEngine API entry does this yet |
| `layer_mask` | 449 | missing |  | no OkayEngine API entry does this yet |
| `ray3_cast` | 459 | missing |  | no OkayEngine API entry does this yet |
| `overlap3` | 489 | missing |  | no OkayEngine API entry does this yet |
| `ray3_point` | 505 | missing |  | no OkayEngine API entry does this yet |
| `ray3_normal` | 506 | missing |  | no OkayEngine API entry does this yet |
| `ray3_hit` | 507 | missing |  | no OkayEngine API entry does this yet |
| `ray3_object` | 508 | missing |  | no OkayEngine API entry does this yet |
| `ray3_x` | 509 | missing |  | no OkayEngine API entry does this yet |
| `ray3_y` | 510 | missing |  | no OkayEngine API entry does this yet |
| `ray3_z` | 511 | missing |  | no OkayEngine API entry does this yet |
| `ray3_nx` | 512 | missing |  | no OkayEngine API entry does this yet |
| `ray3_ny` | 513 | missing |  | no OkayEngine API entry does this yet |
| `ray3_nz` | 514 | missing |  | no OkayEngine API entry does this yet |
| `ray3_dist` | 515 | missing |  | no OkayEngine API entry does this yet |
| `physics_steps` | 516 | missing |  | no OkayEngine API entry does this yet |
| `set_physics_steps` | 520 | missing |  | no OkayEngine API entry does this yet |
| `physics_smooth` | 525 | missing |  | no OkayEngine API entry does this yet |
| `set_physics_smooth` | 529 | missing |  | no OkayEngine API entry does this yet |
| `set_gravity3` | 534 | missing |  | no OkayEngine API entry does this yet |
| `set_emissive` | 549 | missing |  | no OkayEngine API entry does this yet |
| `set_unlit` | 556 | missing |  | no OkayEngine API entry does this yet |
| `set_specular` | 561 | missing |  | no OkayEngine API entry does this yet |
| `set_mesh_texture` | 566 | missing |  | no OkayEngine API entry does this yet |
| `set_tiling` | 571 | missing |  | no OkayEngine API entry does this yet |
| `gc_set` | 578 | missing |  | no OkayEngine API entry does this yet |
| `gc_get` | 582 | missing |  | no OkayEngine API entry does this yet |
| `send_event` | 608 | missing |  | no OkayEngine API entry does this yet |
| `raise` | 615 | missing |  | no OkayEngine API entry does this yet |
| `check_action` | 631 | missing |  | no OkayEngine API entry does this yet |
| `broadcast_event` | 638 | missing |  | no OkayEngine API entry does this yet |
| `set_object_var` | 648 | missing |  | no OkayEngine API entry does this yet |
| `get_object_var` | 656 | missing |  | no OkayEngine API entry does this yet |
| `set_object_position` | 665 | missing |  | no OkayEngine API entry does this yet |
| `ui_show` | 679 | missing |  | no OkayEngine API entry does this yet |
| `ui_hide` | 686 | missing |  | no OkayEngine API entry does this yet |
| `ui_play` | 693 | missing |  | no OkayEngine API entry does this yet |
| `pause_game` | 698 | missing |  | no OkayEngine API entry does this yet |
| `quit` | 699 | missing |  | no OkayEngine API entry does this yet |
| `show_cursor` | 700 | missing |  | no OkayEngine API entry does this yet |
| `cursor_lock` | 703 | missing |  | no OkayEngine API entry does this yet |
| `cursor_lock_mode` | 717 | missing |  | no OkayEngine API entry does this yet |
| `set_glyph` | 724 | missing |  | no OkayEngine API entry does this yet |
| `sprite_size` | 731 | missing |  | no OkayEngine API entry does this yet |
| `call` | 740 | differs |  | also calls built-ins and answers none when missing; Okay.Scripts.call reports a missing function |

### `OkayScriptVM_Scene.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `wait_seconds` | 8 | language |  | calls nothing of the engine: standard library |
| `wait_real_seconds` | 11 | language |  | calls nothing of the engine: standard library |
| `wait_until` | 15 | language |  | calls nothing of the engine: standard library |
| `wait_while` | 18 | language |  | calls nothing of the engine: standard library |
| `wait_frame` | 21 | language |  | calls nothing of the engine: standard library |
| `start_routine` | 23 | missing |  | no OkayEngine API entry does this yet |
| `stop_routine` | 32 | missing |  | no OkayEngine API entry does this yet |
| `stop_all_routines` | 42 | missing |  | no OkayEngine API entry does this yet |
| `Destroy` | 54 | remove | `Okay.Objects.remove` | okay_api.json retired this name |
| `Instantiate` | 67 | remove | `Okay.Objects.from_prefab or Okay.Objects.copy` | okay_api.json retired this name |
| `GameObject.Find` | 79 | remove | `Okay.Objects.find` | okay_api.json retired this name |
| `GameObject.FindIncludingInactive` | 89 | remove | `Okay.Objects.find_any` | okay_api.json retired this name |
| `GameObject.FindWithTag` | 94 | remove | `Okay.Objects.find_tagged` | okay_api.json retired this name |
| `GameObject.FindGameObjectsWithTag` | 99 | remove | `Okay.Objects.all_tagged` | okay_api.json retired this name |
| `CompareTag` | 105 | remove | `Okay.Objects.has_tag` | okay_api.json retired this name |
| `__object_CompareTag` | 108 | differs |  | the object comes first (C# CompareTag); the API takes the tag first |
| `__object_SetActive` | 112 | differs |  | switches an object on or off (C# SetActive); matched by mistake to Okay.Objects.name |
| `transform.LookAt` | 123 | remove | `Okay.Transform.face` | okay_api.json retired this name |
| `GetComponent` | 183 | remove | `Okay.Objects.component` | okay_api.json retired this name |
| `__object_GetComponent` | 191 | missing |  | no OkayEngine API entry does this yet |
| `__get_component` | 213 | missing |  | no OkayEngine API entry does this yet |
| `__set_component` | 296 | missing |  | no OkayEngine API entry does this yet |
| `__call_component` | 392 | missing |  | no OkayEngine API entry does this yet |
| `ForceMode2D.Impulse` | 562 | remove | `Okay.Physics.kick` | okay_api.json retired this name |

### `OkayScriptVM_Tween.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `tween_move` | 74 | missing |  | no OkayEngine API entry does this yet |
| `tween_move3` | 79 | missing |  | no OkayEngine API entry does this yet |
| `tween_move_by` | 84 | missing |  | no OkayEngine API entry does this yet |
| `tween_move_world` | 91 | missing |  | no OkayEngine API entry does this yet |
| `tween_scale` | 95 | missing |  | no OkayEngine API entry does this yet |
| `tween_scale_xy` | 99 | missing |  | no OkayEngine API entry does this yet |
| `tween_rotate` | 104 | missing |  | no OkayEngine API entry does this yet |
| `tween_rotate_to` | 111 | missing |  | no OkayEngine API entry does this yet |
| `tween_rotate3` | 116 | missing |  | no OkayEngine API entry does this yet |
| `tween_loop_move` | 121 | missing |  | no OkayEngine API entry does this yet |
| `tween_loop_scale` | 127 | missing |  | no OkayEngine API entry does this yet |
| `tween_loop_rotate` | 134 | missing |  | no OkayEngine API entry does this yet |
| `tween_punch_scale` | 142 | missing |  | no OkayEngine API entry does this yet |
| `tween_punch_pos` | 147 | missing |  | no OkayEngine API entry does this yet |
| `tween_punch_rotate` | 151 | missing |  | no OkayEngine API entry does this yet |
| `tween_shake` | 156 | missing |  | no OkayEngine API entry does this yet |
| `tween_shake_rotate` | 161 | missing |  | no OkayEngine API entry does this yet |
| `tween_shake_scale` | 165 | missing |  | no OkayEngine API entry does this yet |
| `tween_jump` | 171 | missing |  | no OkayEngine API entry does this yet |
| `tween_path` | 187 | missing |  | no OkayEngine API entry does this yet |
| `tween_path_smooth` | 188 | missing |  | no OkayEngine API entry does this yet |
| `tween_number` | 190 | missing |  | no OkayEngine API entry does this yet |
| `tween_text` | 198 | missing |  | no OkayEngine API entry does this yet |
| `tween_ui_move` | 203 | missing |  | no OkayEngine API entry does this yet |
| `tween_ui_size` | 207 | missing |  | no OkayEngine API entry does this yet |
| `tween_color` | 212 | missing |  | no OkayEngine API entry does this yet |
| `tween_fade` | 217 | missing |  | no OkayEngine API entry does this yet |
| `flash` | 222 | missing |  | no OkayEngine API entry does this yet |
| `tween_var` | 232 | missing |  | no OkayEngine API entry does this yet |
| `tween_prop` | 247 | missing |  | no OkayEngine API entry does this yet |
| `tween_call` | 257 | missing |  | no OkayEngine API entry does this yet |
| `tween_delay` | 272 | missing |  | no OkayEngine API entry does this yet |
| `tween_ease` | 273 | missing |  | no OkayEngine API entry does this yet |
| `tween_speed` | 274 | missing |  | no OkayEngine API entry does this yet |
| `tween_unscaled` | 275 | missing |  | no OkayEngine API entry does this yet |
| `tween_clock` | 277 | missing |  | no OkayEngine API entry does this yet |
| `tween_tag` | 279 | missing |  | no OkayEngine API entry does this yet |
| `tween_speed_based` | 281 | missing |  | no OkayEngine API entry does this yet |
| `tween_decay` | 283 | missing |  | no OkayEngine API entry does this yet |
| `tween_set_id` | 284 | missing |  | no OkayEngine API entry does this yet |
| `tween_from` | 285 | missing |  | no OkayEngine API entry does this yet |
| `tween_relative` | 286 | missing |  | no OkayEngine API entry does this yet |
| `tween_keep` | 287 | missing |  | no OkayEngine API entry does this yet |
| `tween_loops` | 289 | missing |  | no OkayEngine API entry does this yet |
| `tween_on_complete` | 295 | missing |  | no OkayEngine API entry does this yet |
| `tween_on_step` | 296 | missing |  | no OkayEngine API entry does this yet |
| `tween_on_start` | 297 | missing |  | no OkayEngine API entry does this yet |
| `tween_on_update` | 298 | missing |  | no OkayEngine API entry does this yet |
| `tween_kill` | 301 | missing |  | no OkayEngine API entry does this yet |
| `tween_pause` | 302 | missing |  | no OkayEngine API entry does this yet |
| `tween_play` | 303 | missing |  | no OkayEngine API entry does this yet |
| `tween_toggle` | 304 | missing |  | no OkayEngine API entry does this yet |
| `tween_restart` | 305 | missing |  | no OkayEngine API entry does this yet |
| `tween_rewind` | 306 | missing |  | no OkayEngine API entry does this yet |
| `tween_complete` | 307 | missing |  | no OkayEngine API entry does this yet |
| `tween_backwards` | 308 | missing |  | no OkayEngine API entry does this yet |
| `tween_goto` | 309 | missing |  | no OkayEngine API entry does this yet |
| `tween_playing` | 310 | missing |  | no OkayEngine API entry does this yet |
| `tween_active` | 311 | missing |  | no OkayEngine API entry does this yet |
| `tween_progress` | 312 | missing |  | no OkayEngine API entry does this yet |
| `tween_kill_all` | 314 | missing |  | no OkayEngine API entry does this yet |
| `tween_pause_all` | 315 | missing |  | no OkayEngine API entry does this yet |
| `tween_play_all` | 316 | missing |  | no OkayEngine API entry does this yet |
| `is_tweening` | 317 | missing |  | no OkayEngine API entry does this yet |
| `tween_kill_tag` | 342 | missing |  | no OkayEngine API entry does this yet |
| `tween_pause_tag` | 343 | missing |  | no OkayEngine API entry does this yet |
| `tween_play_tag` | 344 | missing |  | no OkayEngine API entry does this yet |
| `tween_complete_tag` | 345 | missing |  | no OkayEngine API entry does this yet |
| `tween_rewind_id` | 346 | missing |  | no OkayEngine API entry does this yet |
| `tween_kill_id` | 350 | missing |  | no OkayEngine API entry does this yet |
| `tween_pause_id` | 351 | missing |  | no OkayEngine API entry does this yet |
| `tween_play_id` | 352 | missing |  | no OkayEngine API entry does this yet |
| `tween_restart_id` | 353 | missing |  | no OkayEngine API entry does this yet |
| `seq_new` | 356 | missing |  | no OkayEngine API entry does this yet |
| `seq_append` | 369 | missing |  | no OkayEngine API entry does this yet |
| `seq_join` | 370 | missing |  | no OkayEngine API entry does this yet |
| `seq_prepend` | 371 | missing |  | no OkayEngine API entry does this yet |
| `seq_join_callback` | 372 | missing |  | no OkayEngine API entry does this yet |
| `seq_insert` | 373 | missing |  | no OkayEngine API entry does this yet |
| `seq_interval` | 374 | missing |  | no OkayEngine API entry does this yet |
| `seq_prepend_interval` | 375 | missing |  | no OkayEngine API entry does this yet |
| `seq_callback` | 376 | missing |  | no OkayEngine API entry does this yet |
| `seq_insert_callback` | 377 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_Ui.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `ui_begin` | 12 | missing |  | no OkayEngine API entry does this yet |
| `ui_end` | 19 | missing |  | no OkayEngine API entry does this yet |
| `ui_text` | 20 | missing |  | no OkayEngine API entry does this yet |
| `ui_sameline` | 21 | missing |  | no OkayEngine API entry does this yet |
| `ui_separator` | 22 | missing |  | no OkayEngine API entry does this yet |
| `ui_progress` | 23 | missing |  | no OkayEngine API entry does this yet |
| `ui_button` | 24 | missing |  | no OkayEngine API entry does this yet |
| `ui_checkbox` | 25 | missing |  | no OkayEngine API entry does this yet |
| `ui_switch` | 30 | missing |  | no OkayEngine API entry does this yet |
| `ui_heading` | 44 | missing |  | no OkayEngine API entry does this yet |
| `ui_caption` | 45 | missing |  | no OkayEngine API entry does this yet |
| `ui_text_dim` | 49 | missing |  | no OkayEngine API entry does this yet |
| `ui_text_wrapped` | 50 | missing |  | no OkayEngine API entry does this yet |
| `ui_primary_button` | 51 | missing |  | no OkayEngine API entry does this yet |
| `ui_badge` | 52 | missing |  | no OkayEngine API entry does this yet |
| `ui_avatar` | 56 | missing |  | no OkayEngine API entry does this yet |
| `ui_card_begin` | 57 | missing |  | no OkayEngine API entry does this yet |
| `ui_card_end` | 58 | missing |  | no OkayEngine API entry does this yet |
| `ui_list_item` | 59 | missing |  | no OkayEngine API entry does this yet |
| `ui_key_value` | 64 | missing |  | no OkayEngine API entry does this yet |
| `ui_spinner` | 65 | missing |  | no OkayEngine API entry does this yet |
| `ui_toast` | 66 | missing |  | no OkayEngine API entry does this yet |
| `ui_tabs` | 67 | missing |  | no OkayEngine API entry does this yet |
| `ui_input` | 71 | missing |  | no OkayEngine API entry does this yet |
| `ui_spacing` | 75 | missing |  | no OkayEngine API entry does this yet |
| `ui_style` | 76 | missing |  | no OkayEngine API entry does this yet |
| `ui_slider` | 77 | missing |  | no OkayEngine API entry does this yet |
| `rotate` | 85 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_text` | 97 | differs |  | the object's name comes first; the API takes the text first |
| `ui_set_focus` | 106 | missing |  | no OkayEngine API entry does this yet |
| `get_clipboard_text` | 116 | missing |  | no OkayEngine API entry does this yet |
| `set_clipboard_text` | 117 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_interactable` | 122 | differs |  | the object's name comes first; the API takes yes / no first |
| `ui_set_progress` | 141 | differs |  | the object's name comes first; the API takes the value first |
| `ui_file_set_root` | 153 | missing |  | no OkayEngine API entry does this yet |
| `ui_file_open` | 158 | missing |  | no OkayEngine API entry does this yet |
| `ui_file_selected` | 163 | missing |  | no OkayEngine API entry does this yet |
| `ui_get_rotation` | 188 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_rotation` | 193 | missing |  | no OkayEngine API entry does this yet |
| `ui_get_scale` | 197 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_scale` | 202 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_variant` | 217 | missing |  | no OkayEngine API entry does this yet |
| `ui_theme_preset` | 232 | component | `UITheme.ApplyPreset` | same engine call as the generated binding |
| `ui_set_look` | 247 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_theme` | 256 | missing |  | no OkayEngine API entry does this yet |
| `ui_look_sound` | 262 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_style` | 268 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_rich` | 281 | missing |  | no OkayEngine API entry does this yet |
| `ui_load_theme` | 287 | missing |  | no OkayEngine API entry does this yet |
| `ui_radio_value` | 298 | differs |  | the chosen toggle of a radio group by group name; Okay.UI.toggle_value reads one toggle |
| `ui_set_radio` | 310 | missing |  | no OkayEngine API entry does this yet |
| `ui_dialogue_show` | 320 | missing |  | no OkayEngine API entry does this yet |
| `ui_dialogue_choice` | 330 | component | `UIDialogueBox.LastChoice` | same engine call as the generated binding |
| `set_swatch` | 337 | missing |  | no OkayEngine API entry does this yet |
| `swatch_value` | 342 | missing |  | no OkayEngine API entry does this yet |
| `set_slot` | 357 | differs |  | chooses a UI Slot Grid's value by the widget's name; Okay.Inventory.set_slot fills an Inventory slot |
| `slot_value` | 362 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_fill` | 402 | missing |  | no OkayEngine API entry does this yet |
| `ui_pointer_over` | 413 | missing |  | no OkayEngine API entry does this yet |
| `ui_selected` | 417 | component | `EventSystem.SelectedName` | same engine call as the generated binding |
| `ui_hovered` | 422 | missing |  | no OkayEngine API entry does this yet |
| `ui_is_hovered` | 425 | missing |  | no OkayEngine API entry does this yet |
| `ui_drop_source` | 429 | missing |  | no OkayEngine API entry does this yet |
| `ui_drop_target` | 430 | missing |  | no OkayEngine API entry does this yet |
| `drop_source` | 431 | missing |  | no OkayEngine API entry does this yet |
| `drop_target` | 432 | missing |  | no OkayEngine API entry does this yet |
| `set_texture` | 433 | missing |  | no OkayEngine API entry does this yet |
| `flip_x` | 439 | missing |  | no OkayEngine API entry does this yet |
| `flip_y` | 445 | missing |  | no OkayEngine API entry does this yet |
| `play_sound` | 451 | differs |  | play_sound(volume) plays a one-shot; the API's argument is a file |
| `set_progress` | 461 | differs |  | the bar's own SetValue; the API clamps to 0-1 and also fills a slider |
| `set_slider` | 469 | differs |  | UISlider::SetValue (snaps and fires on_change); Okay.UI.set_slider sets the value as ui_set_slider does |
| `set_slider_step` | 477 | missing |  | no OkayEngine API entry does this yet |
| `set_slider_format` | 483 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_slider_step` | 489 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_slider_format` | 494 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_segments` | 499 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_trail` | 505 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_format` | 511 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_segments` | 517 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_trail` | 522 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_format` | 527 | missing |  | no OkayEngine API entry does this yet |
| `set_button_ease` | 532 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_button_ease` | 540 | missing |  | no OkayEngine API entry does this yet |

### `OkayScriptVM_World.cpp`

| Built-in | Line | Mark | Same as / use | Why |
|---|---|---|---|---|
| `velocity_x` | 12 | differs |  | one number, a 2D body first; the API gives the velocity as a vector |
| `velocity_y` | 19 | differs |  | one number, a 2D body first; the API gives the velocity as a vector |
| `set_velocity` | 26 | differs |  | x, y, z numbers, a 2D body first; the API takes a vector, a 3D body first |
| `set_vx` | 33 | missing |  | no OkayEngine API entry does this yet |
| `set_vy` | 40 | missing |  | no OkayEngine API entry does this yet |
| `keep_in_box` | 50 | missing |  | no OkayEngine API entry does this yet |
| `wrap_in_box` | 58 | missing |  | no OkayEngine API entry does this yet |
| `bounce_in_box` | 67 | missing |  | no OkayEngine API entry does this yet |
| `add_explosion_force` | 80 | component | `Rigidbody2D.AddExplosionForce` | same engine call as the generated binding |
| `set_interactable` | 95 | missing |  | no OkayEngine API entry does this yet |
| `explode` | 105 | missing |  | no OkayEngine API entry does this yet |
| `set_visible` | 121 | missing |  | no OkayEngine API entry does this yet |
| `show` | 122 | differs |  | shows the renderer; Okay.UI.show switches the object on |
| `hide` | 123 | differs |  | hides the renderer; Okay.UI.hide switches the object off |
| `blink` | 124 | missing |  | no OkayEngine API entry does this yet |
| `play_anim` | 131 | missing |  | no OkayEngine API entry does this yet |
| `stop_anim` | 137 | missing |  | no OkayEngine API entry does this yet |
| `tile_resize` | 143 | component | `Tilemap.Resize` | same engine call as the generated binding |
| `set_tile` | 149 | component | `Tilemap.SetTile` | same engine call as the generated binding |
| `get_tile` | 155 | component | `Tilemap.GetTile` | same engine call as the generated binding |
| `tile_w` | 161 | missing |  | no OkayEngine API entry does this yet |
| `tile_h` | 162 | missing |  | no OkayEngine API entry does this yet |
| `save_slots` | 179 | missing |  | no OkayEngine API entry does this yet |
| `save_valid` | 184 | missing |  | no OkayEngine API entry does this yet |
| `save_scene` | 185 | differs |  | the slot's scene; Okay.Save.label is the slot's label |
| `save_play_time` | 186 | differs |  | the slot's play time; Okay.Save.label is the slot's label |
| `save_play_text` | 187 | differs |  | the slot's play time as text; Okay.Save.label is the slot's label |
| `save_date` | 191 | differs |  | the slot's date; Okay.Save.label is the slot's label |
| `save_ago` | 195 | differs |  | how long ago the slot was saved; Okay.Save.label is the slot's label |
| `game_save` | 205 | missing |  | no OkayEngine API entry does this yet |
| `game_load` | 209 | missing |  | no OkayEngine API entry does this yet |
| `game_continue` | 213 | missing |  | no OkayEngine API entry does this yet |
| `game_autosave` | 217 | missing |  | no OkayEngine API entry does this yet |
| `game_delete_slot` | 221 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_exists` | 222 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_age` | 223 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_text` | 224 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_label` | 225 | missing |  | no OkayEngine API entry does this yet |
| `game_can_continue` | 226 | missing |  | no OkayEngine API entry does this yet |
| `get_monitor` | 235 | missing |  | no OkayEngine API entry does this yet |
| `get_monitors` | 236 | missing |  | no OkayEngine API entry does this yet |
| `set_monitor` | 241 | missing |  | no OkayEngine API entry does this yet |
| `get_display_mode` | 255 | missing |  | no OkayEngine API entry does this yet |
| `set_display_mode` | 256 | missing |  | no OkayEngine API entry does this yet |
| `get_display_width` | 266 | missing |  | no OkayEngine API entry does this yet |
| `get_display_height` | 267 | missing |  | no OkayEngine API entry does this yet |
| `set_display_resolution` | 268 | missing |  | no OkayEngine API entry does this yet |
| `get_refresh_rate` | 273 | missing |  | no OkayEngine API entry does this yet |
| `set_refresh_rate` | 274 | missing |  | no OkayEngine API entry does this yet |
| `get_display_resolutions` | 279 | missing |  | no OkayEngine API entry does this yet |
| `get_refresh_rates` | 284 | missing |  | no OkayEngine API entry does this yet |
| `begin_display_confirm` | 291 | missing |  | no OkayEngine API entry does this yet |
| `keep_display_settings` | 292 | missing |  | no OkayEngine API entry does this yet |
| `revert_display_settings` | 297 | missing |  | no OkayEngine API entry does this yet |
| `get_display_confirm_seconds` | 302 | missing |  | no OkayEngine API entry does this yet |
| `loc` | 314 | missing |  | no OkayEngine API entry does this yet |
| `set_language` | 324 | missing |  | no OkayEngine API entry does this yet |
| `get_language` | 331 | missing |  | no OkayEngine API entry does this yet |
| `languages` | 332 | missing |  | no OkayEngine API entry does this yet |
| `language_name` | 337 | missing |  | no OkayEngine API entry does this yet |
| `play_sequence` | 343 | missing |  | no OkayEngine API entry does this yet |
| `stop_sequence` | 348 | missing |  | no OkayEngine API entry does this yet |
| `sequence_playing` | 349 | missing |  | no OkayEngine API entry does this yet |
| `sequence_time` | 353 | component | `SequencePlayer.Time` | same engine call as the generated binding |
| `post_set` | 383 | missing |  | no OkayEngine API entry does this yet |
| `fog_set` | 392 | missing |  | no OkayEngine API entry does this yet |
| `weather_set` | 412 | missing |  | no OkayEngine API entry does this yet |
| `wind_speed` | 429 | missing |  | no OkayEngine API entry does this yet |
| `wind_x` | 430 | missing |  | no OkayEngine API entry does this yet |
| `wind_y` | 431 | missing |  | no OkayEngine API entry does this yet |
| `wind_z` | 432 | missing |  | no OkayEngine API entry does this yet |
| `wind_set` | 433 | component | `WindZone.Aim` | same engine call as the generated binding |
| `wind_gust` | 443 | missing |  | no OkayEngine API entry does this yet |
| `time_of_day` | 451 | component | `DayNightCycle.Hour` | same engine call as the generated binding |
| `save_audio_settings` | 459 | missing |  | no OkayEngine API entry does this yet |
| `spline_point` | 481 | component | `Spline.Length` | same engine call as the generated binding |
| `spline_length` | 488 | component | `Spline.Length` | same engine call as the generated binding |
| `follower_set_speed` | 493 | missing |  | no OkayEngine API entry does this yet |
| `line_set_points` | 500 | missing |  | no OkayEngine API entry does this yet |
| `trail_clear` | 512 | missing |  | no OkayEngine API entry does this yet |
| `raycast_hit` | 542 | missing |  | no OkayEngine API entry does this yet |
| `raycast` | 554 | missing |  | no OkayEngine API entry does this yet |
| `ray_hit` | 578 | missing |  | no OkayEngine API entry does this yet |
| `ray_object` | 579 | missing |  | no OkayEngine API entry does this yet |
| `ray_x` | 580 | missing |  | no OkayEngine API entry does this yet |
| `ray_y` | 581 | missing |  | no OkayEngine API entry does this yet |
| `ray_nx` | 582 | missing |  | no OkayEngine API entry does this yet |
| `ray_ny` | 583 | missing |  | no OkayEngine API entry does this yet |
| `ray_dist` | 584 | missing |  | no OkayEngine API entry does this yet |
| `raycast_all` | 587 | missing |  | no OkayEngine API entry does this yet |
| `overlap` | 612 | missing |  | no OkayEngine API entry does this yet |
| `set_gravity` | 618 | missing |  | no OkayEngine API entry does this yet |
| `load_scene` | 629 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_index` | 636 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_name` | 641 | missing |  | no OkayEngine API entry does this yet |
| `load_next_scene` | 651 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_additive` | 659 | missing |  | no OkayEngine API entry does this yet |
| `reload_scene` | 674 | missing |  | no OkayEngine API entry does this yet |
| `scene_count` | 678 | missing |  | no OkayEngine API entry does this yet |
| `scene_index` | 679 | missing |  | no OkayEngine API entry does this yet |
| `scene_name` | 680 | missing |  | no OkayEngine API entry does this yet |

## Second names (`alias`)

| Name | Built-in it calls | Where |
|---|---|---|
| `is_key_down` | `key` | `OkayScriptVM_Alias.cpp:9` |
| `random` | `rand` | `OkayScriptVM_Alias.cpp:10` |
| `random_int` | `randi` | `OkayScriptVM_Alias.cpp:11` |
| `pick` | `choose` | `OkayScriptVM_Alias.cpp:12` |
| `distance` | `dist` | `OkayScriptVM_Alias.cpp:13` |
| `distance_to` | `dist_to` | `OkayScriptVM_Alias.cpp:14` |
| `destroy_self` | `destroy` | `OkayScriptVM_Alias.cpp:15` |
| `translate` | `move` | `OkayScriptVM_Alias.cpp:16` |
| `rotate_z` | `rotate` | `OkayScriptVM_Alias.cpp:17` |
| `set_position` | `set_pos` | `OkayScriptVM_Alias.cpp:18` |
| `set_rotation` | `set_rot3` | `OkayScriptVM_Alias.cpp:19` |
| `play_audio` | `play_sound` | `OkayScriptVM_Alias.cpp:20` |
| `to_string` | `to_str` | `OkayScriptVM_Alias.cpp:21` |
| `to_number` | `to_num` | `OkayScriptVM_Alias.cpp:22` |
| `str` | `to_str` | `OkayScriptVM_Alias.cpp:23` |
| `num` | `to_num` | `OkayScriptVM_Alias.cpp:24` |
| `string_length` | `str_len` | `OkayScriptVM_Alias.cpp:25` |
| `get_x` | `pos_x` | `OkayScriptVM_Alias.cpp:26` |
| `get_y` | `pos_y` | `OkayScriptVM_Alias.cpp:27` |
| `get_z` | `pos_z` | `OkayScriptVM_Alias.cpp:28` |
| `velocity` | `set_velocity` | `OkayScriptVM_Alias.cpp:29` |
| `debug` | `debug_log` | `OkayScriptVM_Alias.cpp:30` |
| `vec3` | `Vector3` | `OkayScriptVM_Alias.cpp:154` |
| `vec2` | `Vector2` | `OkayScriptVM_Alias.cpp:155` |
| `string.Format` | `format` | `OkayScriptVM_Alias.cpp:156` |
| `String.Format` | `format` | `OkayScriptVM_Alias.cpp:157` |
| `is_key_held` | `key` | `OkayScriptVM_Alias.cpp:167` |
| `key_pressed` | `key_down` | `OkayScriptVM_Alias.cpp:168` |
| `key_released` | `key_up` | `OkayScriptVM_Alias.cpp:169` |
| `input_horizontal` | `axis_x` | `OkayScriptVM_Alias.cpp:170` |
| `input_vertical` | `axis_y` | `OkayScriptVM_Alias.cpp:171` |
| `move_input_x` | `axis_x` | `OkayScriptVM_Alias.cpp:172` |
| `move_input_y` | `axis_y` | `OkayScriptVM_Alias.cpp:173` |
| `is_mouse_held` | `mouse` | `OkayScriptVM_Alias.cpp:174` |
| `mouse_pressed` | `mouse_down` | `OkayScriptVM_Alias.cpp:175` |
| `mouse_released` | `mouse_up` | `OkayScriptVM_Alias.cpp:176` |
| `mouse_position_x` | `mouse_x` | `OkayScriptVM_Alias.cpp:177` |
| `mouse_position_y` | `mouse_y` | `OkayScriptVM_Alias.cpp:178` |
| `move_by` | `move` | `OkayScriptVM_Alias.cpp:180` |
| `shake` | `tween_shake` | `OkayScriptVM_Alias.cpp:181` |
| `face` | `look_at` | `OkayScriptVM_Alias.cpp:182` |
| `place_at` | `set_pos` | `OkayScriptVM_Alias.cpp:183` |
| `set_position_x` | `set_x` | `OkayScriptVM_Alias.cpp:184` |
| `set_position_y` | `set_y` | `OkayScriptVM_Alias.cpp:185` |
| `position_x` | `pos_x` | `OkayScriptVM_Alias.cpp:186` |
| `position_y` | `pos_y` | `OkayScriptVM_Alias.cpp:187` |
| `position_z` | `pos_z` | `OkayScriptVM_Alias.cpp:188` |
| `turn` | `rotate` | `OkayScriptVM_Alias.cpp:189` |
| `face` | `look_at` | `OkayScriptVM_Alias.cpp:190` |
| `chase` | `follow` | `OkayScriptVM_Alias.cpp:191` |
| `run_from` | `flee` | `OkayScriptVM_Alias.cpp:192` |
| `wasd_move` | `on_key_move` | `OkayScriptVM_Alias.cpp:193` |
| `wasd_move3` | `on_key_move3` | `OkayScriptVM_Alias.cpp:194` |
| `face_3d` | `look_at3` | `OkayScriptVM_Alias.cpp:195` |
| `set_size` | `set_scale` | `OkayScriptVM_Alias.cpp:196` |
| `move_towards_object` | `move_toward3` | `OkayScriptVM_Alias.cpp:197` |
| `frame_time` | `dt` | `OkayScriptVM_Alias.cpp:199` |
| `time_elapsed` | `time` | `OkayScriptVM_Alias.cpp:200` |
| `game_time` | `time` | `OkayScriptVM_Alias.cpp:201` |
| `call_later` | `after` | `OkayScriptVM_Alias.cpp:202` |
| `invoke_after` | `after` | `OkayScriptVM_Alias.cpp:203` |
| `repeat_every` | `every` | `OkayScriptVM_Alias.cpp:204` |
| `set_time_scale` | `set_timescale` | `OkayScriptVM_Alias.cpp:205` |
| `time_scale` | `timescale` | `OkayScriptVM_Alias.cpp:206` |
| `ramp_time_scale` | `ramp_timescale` | `OkayScriptVM_Alias.cpp:207` |
| `create_object` | `spawn` | `OkayScriptVM_Alias.cpp:209` |
| `create_object_3d` | `spawn3` | `OkayScriptVM_Alias.cpp:210` |
| `remove_object` | `destroy` | `OkayScriptVM_Alias.cpp:211` |
| `show_object` | `activate` | `OkayScriptVM_Alias.cpp:212` |
| `hide_object` | `deactivate` | `OkayScriptVM_Alias.cpp:213` |
| `object_exists` | `exists` | `OkayScriptVM_Alias.cpp:214` |
| `is_object_active` | `is_active` | `OkayScriptVM_Alias.cpp:215` |
| `object_x` | `obj_x` | `OkayScriptVM_Alias.cpp:216` |
| `object_y` | `obj_y` | `OkayScriptVM_Alias.cpp:217` |
| `object_z` | `obj_z` | `OkayScriptVM_Alias.cpp:218` |
| `nearest_with_tag` | `nearest_tag` | `OkayScriptVM_Alias.cpp:219` |
| `count_with_tag` | `count_tag` | `OkayScriptVM_Alias.cpp:220` |
| `set_tint` | `set_color` | `OkayScriptVM_Alias.cpp:222` |
| `set_sprite` | `set_texture` | `OkayScriptVM_Alias.cpp:223` |
| `set_background_color` | `set_bg` | `OkayScriptVM_Alias.cpp:224` |
| `set_background` | `set_bg` | `OkayScriptVM_Alias.cpp:225` |
| `set_light_direction` | `set_light` | `OkayScriptVM_Alias.cpp:226` |
| `set_ui_image` | `set_image` | `OkayScriptVM_Alias.cpp:227` |
| `set_button_enabled` | `set_interactable` | `OkayScriptVM_Alias.cpp:228` |
| `set_progress_bar` | `set_progress` | `OkayScriptVM_Alias.cpp:229` |
| `emit_particles` | `emit` | `OkayScriptVM_Alias.cpp:230` |
| `play_sfx` | `play_sound` | `OkayScriptVM_Alias.cpp:231` |
| `set_flip_x` | `flip_x` | `OkayScriptVM_Alias.cpp:232` |
| `set_flip_y` | `flip_y` | `OkayScriptVM_Alias.cpp:233` |
| `camera_x` | `cam_x` | `OkayScriptVM_Alias.cpp:235` |
| `camera_y` | `cam_y` | `OkayScriptVM_Alias.cpp:236` |
| `set_camera` | `set_cam` | `OkayScriptVM_Alias.cpp:237` |
| `move_camera` | `move_cam` | `OkayScriptVM_Alias.cpp:238` |
| `camera_zoom` | `cam_zoom` | `OkayScriptVM_Alias.cpp:239` |
| `set_camera_zoom` | `set_cam_zoom` | `OkayScriptVM_Alias.cpp:240` |
| `set_zoom` | `set_cam_zoom` | `OkayScriptVM_Alias.cpp:241` |
| `shake_camera` | `camera_shake` | `OkayScriptVM_Alias.cpp:242` |
| `cam_shake` | `camera_shake` | `OkayScriptVM_Alias.cpp:243` |
| `zoom_camera` | `camera_zoom_to` | `OkayScriptVM_Alias.cpp:244` |
| `is_overlapping` | `overlap` | `OkayScriptVM_Alias.cpp:246` |
| `point_overlaps` | `overlap` | `OkayScriptVM_Alias.cpp:247` |
| `cast_ray` | `raycast` | `OkayScriptVM_Alias.cpp:248` |
| `apply_force` | `add_force` | `OkayScriptVM_Alias.cpp:249` |
| `apply_impulse` | `add_impulse` | `OkayScriptVM_Alias.cpp:250` |
| `get_velocity_x` | `velocity_x` | `OkayScriptVM_Alias.cpp:251` |
| `get_velocity_y` | `velocity_y` | `OkayScriptVM_Alias.cpp:252` |
| `save_value` | `prefs_set` | `OkayScriptVM_Alias.cpp:254` |
| `load_number` | `prefs_get` | `OkayScriptVM_Alias.cpp:255` |
| `load_value` | `prefs_get` | `OkayScriptVM_Alias.cpp:256` |
| `load_text` | `prefs_get_str` | `OkayScriptVM_Alias.cpp:257` |
| `write_save` | `prefs_save` | `OkayScriptVM_Alias.cpp:258` |
| `read_save` | `prefs_load` | `OkayScriptVM_Alias.cpp:259` |
| `set_master_volume` | `set_volume` | `OkayScriptVM_Alias.cpp:260` |
| `random_float` | `rand` | `OkayScriptVM_Alias.cpp:262` |
| `random_chance` | `chance` | `OkayScriptVM_Alias.cpp:263` |
| `roll_chance` | `chance` | `OkayScriptVM_Alias.cpp:264` |
| `blend` | `lerp` | `OkayScriptVM_Alias.cpp:265` |
| `log` | `print` | `OkayScriptVM_Alias.cpp:267` |
| `log_message` | `print` | `OkayScriptVM_Alias.cpp:268` |
| `String.IsNullOrEmpty` | `string.IsNullOrEmpty` | `OkayScriptVM_Alias.cpp:300` |
| `String.Join` | `string.Join` | `OkayScriptVM_Alias.cpp:301` |
| `double.Parse` | `float.Parse` | `OkayScriptVM_Alias.cpp:309` |
| `Convert.ToInt32` | `int.Parse` | `OkayScriptVM_Alias.cpp:310` |
| `Convert.ToSingle` | `float.Parse` | `OkayScriptVM_Alias.cpp:311` |
| `anim_set_float` | `Okay.Animation.set_number` | `OkayScriptVM_Animation.cpp:173` |
| `anim_set_bool` | `Okay.Animation.set_flag` | `OkayScriptVM_Animation.cpp:174` |
| `anim_trigger` | `Okay.Animation.fire` | `OkayScriptVM_Animation.cpp:175` |
| `anim_get_float` | `Okay.Animation.number` | `OkayScriptVM_Animation.cpp:176` |
| `anim_state` | `Okay.Animation.state` | `OkayScriptVM_Animation.cpp:450` |
| `set_text` | `Okay.UI.set_text` | `OkayScriptVM_Camera.cpp:239` |
| `hit_stop` | `Okay.Time.hit_stop` | `OkayScriptVM_Gameplay.cpp:127` |
| `mouse_wheel` | `Okay.Input.mouse_wheel` | `OkayScriptVM_Gameplay.cpp:137` |
| `tag_of` | `Okay.Objects.tag` | `OkayScriptVM_Gameplay.cpp:302` |
| `spawner_start` | `Okay.Spawners.start` | `OkayScriptVM_Gameplay.cpp:486` |
| `spawner_stop` | `Okay.Spawners.stop` | `OkayScriptVM_Gameplay.cpp:487` |
| `spawner_alive` | `Okay.Spawners.alive` | `OkayScriptVM_Gameplay.cpp:488` |
| `logic_press` | `Okay.Logic.press` | `OkayScriptVM_Gameplay.cpp:572` |
| `logic_state` | `Okay.Logic.state` | `OkayScriptVM_Gameplay.cpp:573` |
| `inverse_lerp_value` | `inverse_lerp` | `OkayScriptVM_Gameplay.cpp:973` |
| `mouse` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:254` |
| `mouse_held` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:255` |
| `mouse_down` | `Okay.Input.mouse_pressed` | `OkayScriptVM_Input.cpp:269` |
| `inv_add` | `Okay.Inventory.add_some` | `OkayScriptVM_Inventory.cpp:15` |
| `inv_remove` | `Okay.Inventory.take` | `OkayScriptVM_Inventory.cpp:18` |
| `inv_count` | `Okay.Inventory.count` | `OkayScriptVM_Inventory.cpp:19` |
| `inv_has` | `Okay.Inventory.has` | `OkayScriptVM_Inventory.cpp:20` |
| `inv_clear` | `Okay.Inventory.empty_out` | `OkayScriptVM_Inventory.cpp:21` |
| `inv_slot` | `Okay.Inventory.slot` | `OkayScriptVM_Inventory.cpp:22` |
| `inv_set_slot` | `Okay.Inventory.set_slot` | `OkayScriptVM_Inventory.cpp:23` |
| `inv_capacity` | `Okay.Inventory.capacity` | `OkayScriptVM_Inventory.cpp:24` |
| `inv_selected` | `Okay.Inventory.selected_item` | `OkayScriptVM_Inventory.cpp:25` |
| `inv_select` | `Okay.Inventory.select_slot` | `OkayScriptVM_Inventory.cpp:26` |
| `inv_move` | `Okay.Inventory.move_stack` | `OkayScriptVM_Inventory.cpp:27` |
| `inv_transfer` | `Okay.Inventory.give` | `OkayScriptVM_Inventory.cpp:28` |
| `item_def` | `Okay.Inventory.item_info` | `OkayScriptVM_Inventory.cpp:29` |
| `equip` | `Okay.Inventory.equip` | `OkayScriptVM_Inventory.cpp:30` |
| `unequip` | `Okay.Inventory.unequip` | `OkayScriptVM_Inventory.cpp:31` |
| `equipped` | `Okay.Inventory.equipped` | `OkayScriptVM_Inventory.cpp:32` |
| `craft` | `Okay.Inventory.craft` | `OkayScriptVM_Inventory.cpp:33` |
| `can_craft` | `Okay.Inventory.can_craft` | `OkayScriptVM_Inventory.cpp:34` |
| `drop_item` | `Okay.Inventory.drop` | `OkayScriptVM_Inventory.cpp:35` |
| `spawn_pickup` | `Okay.Inventory.spawn_pickup` | `OkayScriptVM_Inventory.cpp:36` |
| `loot_roll` | `Okay.Inventory.roll_loot` | `OkayScriptVM_Inventory.cpp:37` |
| `grid_add` | `Okay.Inventory.grid_add` | `OkayScriptVM_Inventory.cpp:39` |
| `grid_fits` | `Okay.Inventory.grid_fits` | `OkayScriptVM_Inventory.cpp:40` |
| `grid_weight` | `Okay.Inventory.grid_weight` | `OkayScriptVM_Inventory.cpp:41` |
| `nav_move_to` | `Okay.Navigation.move_to` | `OkayScriptVM_Navigation.cpp:11` |
| `nav_stop` | `Okay.Navigation.stop` | `OkayScriptVM_Navigation.cpp:12` |
| `nav_arrived` | `Okay.Navigation.arrived` | `OkayScriptVM_Navigation.cpp:13` |
| `nav_remaining` | `Okay.Navigation.remaining` | `OkayScriptVM_Navigation.cpp:14` |
| `grid_move_to` | `Okay.Navigation.grid_move_to` | `OkayScriptVM_Navigation.cpp:24` |
| `grid_move_cell` | `Okay.Navigation.grid_move_cell` | `OkayScriptVM_Navigation.cpp:25` |
| `grid_stop` | `Okay.Navigation.grid_stop` | `OkayScriptVM_Navigation.cpp:26` |
| `grid_arrived` | `Okay.Navigation.grid_arrived` | `OkayScriptVM_Navigation.cpp:27` |
| `grid_set_tile_cost` | `Okay.Navigation.set_tile_cost` | `OkayScriptVM_Navigation.cpp:28` |
| `grid_set_cell_cost` | `Okay.Navigation.set_cell_cost` | `OkayScriptVM_Navigation.cpp:29` |
| `grid_block` | `Okay.Navigation.block_cells` | `OkayScriptVM_Navigation.cpp:30` |
| `grid_clear` | `Okay.Navigation.unblock_cells` | `OkayScriptVM_Navigation.cpp:31` |
| `bt_set` | `Okay.Behavior.set_value` | `OkayScriptVM_Navigation.cpp:95` |
| `bt_get` | `Okay.Behavior.value` | `OkayScriptVM_Navigation.cpp:96` |
| `bt_run` | `Okay.Behavior.run` | `OkayScriptVM_Navigation.cpp:97` |
| `bt_stop` | `Okay.Behavior.stop` | `OkayScriptVM_Navigation.cpp:98` |
| `move3` | `Okay.Transform.move_local_by` | `OkayScriptVM_Physics.cpp:16` |
| `set_pos3` | `Okay.Transform.set_local_position` | `OkayScriptVM_Physics.cpp:17` |
| `rotate3` | `Okay.Transform.turn_by` | `OkayScriptVM_Physics.cpp:18` |
| `set_rot3` | `Okay.Transform.set_local_rotation` | `OkayScriptVM_Physics.cpp:20` |
| `rotation_euler` | `Okay.Transform.local_rotation` | `OkayScriptVM_Physics.cpp:22` |
| `set_velocity3` | `Okay.Physics.set_velocity` | `OkayScriptVM_Physics.cpp:90` |
| `add_force3` | `Okay.Physics.push` | `OkayScriptVM_Physics.cpp:96` |
| `add_impulse3` | `Okay.Physics.kick` | `OkayScriptVM_Physics.cpp:97` |
| `name` | `Okay.Objects.name` | `OkayScriptVM_Physics.cpp:158` |
| `set_name` | `Okay.Objects.set_name` | `OkayScriptVM_Physics.cpp:159` |
| `tag` | `Okay.Objects.tag` | `OkayScriptVM_Physics.cpp:160` |
| `set_tag` | `Okay.Objects.set_tag` | `OkayScriptVM_Physics.cpp:161` |
| `has_tag` | `Okay.Objects.has_tag` | `OkayScriptVM_Physics.cpp:162` |
| `mouse_up` | `Okay.Input.mouse_released` | `OkayScriptVM_Physics.cpp:195` |
| `send_message` | `Okay.Logic.send_message` | `OkayScriptVM_Physics.cpp:587` |
| `fire_output` | `Okay.Logic.fire_output` | `OkayScriptVM_Physics.cpp:588` |
| `run_action` | `Okay.Logic.run_action` | `OkayScriptVM_Physics.cpp:628` |
| `actions_load` | `Okay.Logic.load_actions` | `OkayScriptVM_Physics.cpp:629` |
| `move` | `Okay.Transform.move_local_by` | `OkayScriptVM_Ui.cpp:83` |
| `set_pos` | `Okay.Transform.set_local_position` | `OkayScriptVM_Ui.cpp:84` |
| `ui_get_text` | `Okay.UI.text` | `OkayScriptVM_Ui.cpp:113` |
| `ui_clicked` | `Okay.UI.was_clicked` | `OkayScriptVM_Ui.cpp:121` |
| `ui_slider_value` | `Okay.UI.slider_value` | `OkayScriptVM_Ui.cpp:127` |
| `ui_set_slider` | `Okay.UI.set_slider` | `OkayScriptVM_Ui.cpp:128` |
| `ui_toggle_value` | `Okay.UI.toggle_value` | `OkayScriptVM_Ui.cpp:129` |
| `ui_set_toggle` | `Okay.UI.set_toggle` | `OkayScriptVM_Ui.cpp:130` |
| `ui_dropdown_value` | `Okay.UI.dropdown_value` | `OkayScriptVM_Ui.cpp:131` |
| `ui_dropdown_text` | `Okay.UI.dropdown_text` | `OkayScriptVM_Ui.cpp:132` |
| `ui_set_dropdown` | `Okay.UI.set_dropdown` | `OkayScriptVM_Ui.cpp:133` |
| `ui_tab_value` | `Okay.UI.tab` | `OkayScriptVM_Ui.cpp:136` |
| `ui_tab_text` | `Okay.UI.tab_text` | `OkayScriptVM_Ui.cpp:137` |
| `ui_set_tab` | `Okay.UI.select_tab` | `OkayScriptVM_Ui.cpp:138` |
| `ui_set_tab_badge` | `Okay.UI.set_tab_badge` | `OkayScriptVM_Ui.cpp:139` |
| `ui_set_tab_enabled` | `Okay.UI.set_tab_enabled` | `OkayScriptVM_Ui.cpp:140` |
| `ui_search_query` | `Okay.UI.search_text` | `OkayScriptVM_Ui.cpp:147` |
| `ui_set_search` | `Okay.UI.set_search_text` | `OkayScriptVM_Ui.cpp:148` |
| `ui_search_count` | `Okay.UI.search_matches` | `OkayScriptVM_Ui.cpp:149` |
| `ui_set_date` | `Okay.UI.set_date` | `OkayScriptVM_Ui.cpp:150` |
| `ui_set_time` | `Okay.UI.set_time` | `OkayScriptVM_Ui.cpp:151` |
| `ui_date_text` | `Okay.UI.date_text` | `OkayScriptVM_Ui.cpp:152` |
| `ui_accordion_toggle` | `Okay.UI.toggle_section` | `OkayScriptVM_Ui.cpp:168` |
| `ui_accordion_open` | `Okay.UI.section_open` | `OkayScriptVM_Ui.cpp:169` |
| `ui_breadcrumb_select` | `Okay.UI.select_crumb` | `OkayScriptVM_Ui.cpp:170` |
| `ui_breadcrumb_path` | `Okay.UI.crumb_path` | `OkayScriptVM_Ui.cpp:171` |
| `ui_page` | `Okay.UI.page` | `OkayScriptVM_Ui.cpp:172` |
| `ui_page_count` | `Okay.UI.page_count` | `OkayScriptVM_Ui.cpp:173` |
| `ui_set_page` | `Okay.UI.set_page` | `OkayScriptVM_Ui.cpp:174` |
| `ui_set_loading` | `Okay.UI.set_loading` | `OkayScriptVM_Ui.cpp:175` |
| `ui_sheet_open` | `Okay.UI.open_sheet` | `OkayScriptVM_Ui.cpp:176` |
| `ui_sheet_close` | `Okay.UI.close_sheet` | `OkayScriptVM_Ui.cpp:177` |
| `ui_sheet_open_state` | `Okay.UI.sheet_is_open` | `OkayScriptVM_Ui.cpp:178` |
| `ui_damage_number` | `Okay.UI.damage_number` | `OkayScriptVM_Ui.cpp:317` |
| `ui_dialogue_open` | `Okay.UI.dialogue_open` | `OkayScriptVM_Ui.cpp:335` |
| `kick_spread` | `Okay.UI.kick_spread` | `OkayScriptVM_Ui.cpp:348` |
| `set_spread` | `Okay.UI.set_spread` | `OkayScriptVM_Ui.cpp:349` |
| `set_spread_recover` | `Okay.UI.set_spread_recover` | `OkayScriptVM_Ui.cpp:350` |
| `set_radial` | `Okay.UI.set_radial` | `OkayScriptVM_Ui.cpp:351` |
| `set_radial_thickness` | `Okay.UI.set_radial_thickness` | `OkayScriptVM_Ui.cpp:352` |
| `set_radial_start` | `Okay.UI.set_radial_start` | `OkayScriptVM_Ui.cpp:353` |
| `set_radial_spin` | `Okay.UI.set_radial_spin` | `OkayScriptVM_Ui.cpp:354` |
| `set_radial_clockwise` | `Okay.UI.set_radial_clockwise` | `OkayScriptVM_Ui.cpp:355` |
| `set_radial_percent` | `Okay.UI.set_radial_percent` | `OkayScriptVM_Ui.cpp:356` |
| `set_dropdown_search` | `Okay.UI.set_dropdown_search` | `OkayScriptVM_Ui.cpp:368` |
| `set_dropdown_max` | `Okay.UI.set_dropdown_max` | `OkayScriptVM_Ui.cpp:369` |
| `set_dropdown_icon` | `Okay.UI.set_dropdown_icon` | `OkayScriptVM_Ui.cpp:370` |
| `set_scroll_inertia` | `Okay.UI.set_scroll_inertia` | `OkayScriptVM_Ui.cpp:371` |
| `set_scroll_elastic` | `Okay.UI.set_scroll_elastic` | `OkayScriptVM_Ui.cpp:372` |
| `set_scroll_bar` | `Okay.UI.set_scroll_bar` | `OkayScriptVM_Ui.cpp:373` |
| `set_tabs_closable` | `Okay.UI.set_tabs_closable` | `OkayScriptVM_Ui.cpp:374` |
| `close_tab` | `Okay.UI.close_tab` | `OkayScriptVM_Ui.cpp:375` |
| `set_tooltip_rich` | `Okay.UI.set_tooltip_rich` | `OkayScriptVM_Ui.cpp:376` |
| `set_tooltip_offset` | `Okay.UI.set_tooltip_offset` | `OkayScriptVM_Ui.cpp:377` |
| `set_tooltip_delay` | `Okay.UI.set_tooltip_delay` | `OkayScriptVM_Ui.cpp:378` |
| `set_input_multiline` | `Okay.UI.set_input_multiline` | `OkayScriptVM_Ui.cpp:379` |
| `set_input_limit` | `Okay.UI.set_input_limit` | `OkayScriptVM_Ui.cpp:380` |
| `set_input_type` | `Okay.UI.set_input_type` | `OkayScriptVM_Ui.cpp:381` |
| `toast_push` | `Okay.UI.show_toast` | `OkayScriptVM_Ui.cpp:390` |
| `set_toast_duration` | `Okay.UI.set_toast_duration` | `OkayScriptVM_Ui.cpp:391` |
| `set_toast_corner` | `Okay.UI.set_toast_corner` | `OkayScriptVM_Ui.cpp:392` |
| `set_toast_max` | `Okay.UI.set_toast_max` | `OkayScriptVM_Ui.cpp:393` |
| `toast_count` | `Okay.UI.toast_count` | `OkayScriptVM_Ui.cpp:394` |
| `modal_open` | `Okay.UI.open_modal` | `OkayScriptVM_Ui.cpp:395` |
| `modal_close` | `Okay.UI.close_modal` | `OkayScriptVM_Ui.cpp:396` |
| `set_modal_style` | `Okay.UI.set_modal_card` | `OkayScriptVM_Ui.cpp:397` |
| `set_modal_title` | `Okay.UI.set_modal_title` | `OkayScriptVM_Ui.cpp:398` |
| `set_modal_message` | `Okay.UI.set_modal_message` | `OkayScriptVM_Ui.cpp:399` |
| `set_modal_confirm` | `Okay.UI.set_modal_confirm` | `OkayScriptVM_Ui.cpp:400` |
| `set_modal_cancel` | `Okay.UI.set_modal_cancel` | `OkayScriptVM_Ui.cpp:401` |
| `slider_value` | `Okay.UI.slider_value` | `OkayScriptVM_Ui.cpp:468` |
| `toggle_on` | `Okay.UI.toggle_value` | `OkayScriptVM_Ui.cpp:548` |
| `set_toggle` | `Okay.UI.set_toggle` | `OkayScriptVM_Ui.cpp:549` |
| `tab_value` | `Okay.UI.tab` | `OkayScriptVM_Ui.cpp:551` |
| `set_tab` | `Okay.UI.select_tab` | `OkayScriptVM_Ui.cpp:552` |
| `set_tab_badge` | `Okay.UI.set_tab_badge` | `OkayScriptVM_Ui.cpp:553` |
| `set_tab_enabled` | `Okay.UI.set_tab_enabled` | `OkayScriptVM_Ui.cpp:554` |
| `set_image` | `Okay.UI.set_image` | `OkayScriptVM_World.cpp:93` |
| `emit` | `Okay.Particles.emit` | `OkayScriptVM_World.cpp:101` |
| `particles_on` | `Okay.Particles.set_playing` | `OkayScriptVM_World.cpp:102` |
| `particles_alive` | `Okay.Particles.alive` | `OkayScriptVM_World.cpp:129` |
| `set_volume` | `Okay.Audio.set_master_volume` | `OkayScriptVM_World.cpp:170` |
| `volume` | `Okay.Audio.master_volume` | `OkayScriptVM_World.cpp:171` |
| `mute` | `Okay.Audio.set_muted` | `OkayScriptVM_World.cpp:172` |
| `start_dialogue` | `Okay.Story.start_dialogue` | `OkayScriptVM_World.cpp:363` |
| `stop_dialogue` | `Okay.Story.stop_dialogue` | `OkayScriptVM_World.cpp:364` |
| `dialogue_active` | `Okay.Story.dialogue_active` | `OkayScriptVM_World.cpp:365` |
| `set_story` | `Okay.Story.set_value` | `OkayScriptVM_World.cpp:366` |
| `get_story` | `Okay.Story.value` | `OkayScriptVM_World.cpp:367` |
| `has_story` | `Okay.Story.has_value` | `OkayScriptVM_World.cpp:368` |
| `set_story_flag` | `Okay.Story.set_flag` | `OkayScriptVM_World.cpp:369` |
| `story_flag` | `Okay.Story.flag` | `OkayScriptVM_World.cpp:370` |
| `start_quest` | `Okay.Story.start_quest` | `OkayScriptVM_World.cpp:371` |
| `complete_objective` | `Okay.Story.complete_objective` | `OkayScriptVM_World.cpp:372` |
| `add_quest_progress` | `Okay.Story.add_quest_progress` | `OkayScriptVM_World.cpp:373` |
| `complete_quest` | `Okay.Story.complete_quest` | `OkayScriptVM_World.cpp:374` |
| `fail_quest` | `Okay.Story.fail_quest` | `OkayScriptVM_World.cpp:375` |
| `quest_state` | `Okay.Story.quest_state` | `OkayScriptVM_World.cpp:376` |
| `quest_active` | `Okay.Story.quest_active` | `OkayScriptVM_World.cpp:377` |
| `quest_completed` | `Okay.Story.quest_completed` | `OkayScriptVM_World.cpp:378` |
| `toggle_journal` | `Okay.Story.toggle_journal` | `OkayScriptVM_World.cpp:379` |
| `music_play` | `Okay.Audio.music_play` | `OkayScriptVM_World.cpp:527` |
| `music_next` | `Okay.Audio.music_next` | `OkayScriptVM_World.cpp:528` |
| `music_previous` | `Okay.Audio.music_previous` | `OkayScriptVM_World.cpp:529` |
| `music_stop` | `Okay.Audio.music_stop` | `OkayScriptVM_World.cpp:530` |
| `music_pause` | `Okay.Audio.music_pause` | `OkayScriptVM_World.cpp:531` |
| `music_resume` | `Okay.Audio.music_resume` | `OkayScriptVM_World.cpp:532` |
| `set_ducking` | `Okay.Audio.set_ducking` | `OkayScriptVM_World.cpp:533` |
| `mute_group` | `Okay.Audio.mute_group` | `OkayScriptVM_World.cpp:534` |
