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
| differs | 75 | looked the same, but reading or running it showed another job or answer: needs its own entry first |
| component | 162 | the same engine call as a generated component binding: becomes an alias of it |
| language | 37 | calls nothing of the engine (text, maths, lists): belongs in the OkayScript standard library |
| missing | 909 | an engine feature the OkayEngine API lacks: add the entry to okay_api.json first, then alias |
| remove | 23 | a second copy: a name okay_api.json already retired, or the same body as another built-in |
| **all** | **1206** | |

Read against 204 OkayEngine API entries (and 205 names it retired), 50 shared-registry entries and 254 generated component classes. Plus 146 `alias(...)` second names (listed at the end): each is **remove** once scripts use one name.

**Already aliases of the OkayEngine API: 21.** A built-in turned into `alias("name", "Okay.X.y")` calls the shared function itself; `tests/test_script_vm_aliases.cpp` runs each old name next to its `Okay.*` name.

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
| `mouse` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:254` |
| `mouse_held` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:255` |
| `mouse_down` | `Okay.Input.mouse_pressed` | `OkayScriptVM_Input.cpp:269` |
| `name` | `Okay.Objects.name` | `OkayScriptVM_Physics.cpp:198` |
| `set_name` | `Okay.Objects.set_name` | `OkayScriptVM_Physics.cpp:199` |
| `tag` | `Okay.Objects.tag` | `OkayScriptVM_Physics.cpp:200` |
| `set_tag` | `Okay.Objects.set_tag` | `OkayScriptVM_Physics.cpp:201` |
| `has_tag` | `Okay.Objects.has_tag` | `OkayScriptVM_Physics.cpp:202` |
| `mouse_up` | `Okay.Input.mouse_released` | `OkayScriptVM_Physics.cpp:235` |
| `ui_get_text` | `Okay.UI.text` | `OkayScriptVM_Ui.cpp:123` |
| `ui_clicked` | `Okay.UI.was_clicked` | `OkayScriptVM_Ui.cpp:131` |
| `set_image` | `Okay.UI.set_image` | `OkayScriptVM_World.cpp:93` |

## By file

| File | same | differs | component | language | missing | remove |
|---|---|---|---|---|---|---|
| `OkayScriptVM_Alias.cpp` | 0 | 0 | 0 | 19 | 8 | 3 |
| `OkayScriptVM_Animation.cpp` | 0 | 0 | 36 | 0 | 53 | 0 |
| `OkayScriptVM_Camera.cpp` | 0 | 1 | 2 | 0 | 28 | 0 |
| `OkayScriptVM_Gameplay.cpp` | 0 | 15 | 20 | 1 | 97 | 7 |
| `OkayScriptVM_Input.cpp` | 0 | 7 | 1 | 3 | 85 | 1 |
| `OkayScriptVM_Inventory.cpp` | 0 | 3 | 10 | 0 | 19 | 0 |
| `OkayScriptVM_Math.cpp` | 0 | 0 | 0 | 7 | 4 | 0 |
| `OkayScriptVM_Navigation.cpp` | 0 | 0 | 10 | 0 | 10 | 0 |
| `OkayScriptVM_Network.cpp` | 0 | 11 | 0 | 0 | 236 | 2 |
| `OkayScriptVM_Physics.cpp` | 0 | 18 | 6 | 2 | 83 | 0 |
| `OkayScriptVM_Scene.cpp` | 0 | 2 | 0 | 5 | 7 | 10 |
| `OkayScriptVM_Tween.cpp` | 0 | 0 | 0 | 0 | 83 | 0 |
| `OkayScriptVM_Ui.cpp` | 0 | 7 | 50 | 0 | 102 | 0 |
| `OkayScriptVM_World.cpp` | 0 | 11 | 27 | 0 | 94 | 0 |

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
| `move_to` | 60 | missing |  | no OkayEngine API entry does this yet |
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
| `spawner_start` | 494 | component | `Spawner.StartWaves` | same engine call as the generated binding |
| `spawner_stop` | 499 | component | `Spawner.StopWaves` | same engine call as the generated binding |
| `spawner_alive` | 505 | component | `Spawner.AliveCount` | same engine call as the generated binding |
| `build_enter` | 522 | component | `BuildMode.SetActive` | same engine call as the generated binding |
| `build_exit` | 526 | component | `BuildMode.SetActive` | same engine call as the generated binding |
| `build_toggle` | 530 | component | `BuildMode.Active` | same engine call as the generated binding |
| `build_active` | 534 | component | `BuildMode.Active` | same engine call as the generated binding |
| `build_link_mode` | 538 | component | `BuildMode.LinkMode` | same engine call as the generated binding |
| `build_palette_clear` | 542 | component | `BuildMode.ClearPalette` | same engine call as the generated binding |
| `build_palette_add` | 547 | differs |  | -1 and quiet without BuildMode, three texts; the API reports a missing BuildMode and checks the prefab path |
| `build_palette_select` | 551 | differs |  | answers yes / no and is quiet without BuildMode; the API answers nothing and reports it |
| `build_selected` | 555 | component | `BuildMode.SelectedSlot` | same engine call as the generated binding |
| `build_save` | 560 | missing |  | no OkayEngine API entry does this yet |
| `build_load` | 567 | missing |  | no OkayEngine API entry does this yet |
| `build_exists` | 574 | missing |  | no OkayEngine API entry does this yet |
| `build_clear` | 580 | component | `BuildMode.ClearCreation` | same engine call as the generated binding |
| `build_undo` | 585 | component | `BuildMode.Undo` | same engine call as the generated binding |
| `build_redo` | 586 | component | `BuildMode.Redo` | same engine call as the generated binding |
| `build_count` | 588 | missing |  | no OkayEngine API entry does this yet |
| `logic_press` | 592 | component | `LogicSource.Output` | same engine call as the generated binding |
| `logic_state` | 602 | component | `LogicSource.Output` | same engine call as the generated binding |
| `dist_to` | 612 | missing |  | no OkayEngine API entry does this yet |
| `vel_toward` | 623 | missing |  | no OkayEngine API entry does this yet |
| `look_at` | 638 | missing |  | no OkayEngine API entry does this yet |
| `aim` | 651 | missing |  | no OkayEngine API entry does this yet |
| `grid_snap` | 661 | missing |  | no OkayEngine API entry does this yet |
| `follow` | 681 | differs |  | this object chases a named one; Okay.Camera.follow points the camera |
| `follow3` | 698 | missing |  | no OkayEngine API entry does this yet |
| `flee` | 714 | missing |  | no OkayEngine API entry does this yet |
| `platformer` | 734 | missing |  | no OkayEngine API entry does this yet |
| `on_key` | 753 | missing |  | no OkayEngine API entry does this yet |
| `smooth_follow` | 764 | missing |  | no OkayEngine API entry does this yet |
| `spring_to` | 777 | missing |  | no OkayEngine API entry does this yet |
| `patrol` | 786 | missing |  | no OkayEngine API entry does this yet |
| `orbit` | 806 | missing |  | no OkayEngine API entry does this yet |
| `on_key_move` | 819 | missing |  | no OkayEngine API entry does this yet |
| `on_key_move3` | 834 | missing |  | no OkayEngine API entry does this yet |
| `shoot_at` | 849 | missing |  | no OkayEngine API entry does this yet |
| `spawn_wave` | 869 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetSetting` | 903 | component | `VehicleController.SetSetting` | same engine call as the generated binding |
| `Vehicle.GetSetting` | 907 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.ApplyPreset` | 911 | component | `VehicleController.ApplyPreset` | same engine call as the generated binding |
| `Vehicle.SetThrottle` | 914 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetBrake` | 915 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetSteer` | 916 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.SetHandbrake` | 917 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Boost` | 918 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Horn` | 919 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Lights` | 920 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.ClearInput` | 921 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Recover` | 922 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Eject` | 923 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Enter` | 924 | component | `VehicleSeat.Enter` | same engine call as the generated binding |
| `Vehicle.Speed` | 931 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Gear` | 932 | missing |  | no OkayEngine API entry does this yet |
| `Vehicle.Rpm` | 933 | missing |  | no OkayEngine API entry does this yet |
| `Quaternion.Euler` | 934 | remove | `Okay.Transform.set_rotation (degrees)` | okay_api.json retired this name |
| `AddComponent` | 940 | remove | `Okay.Objects.add_component` | okay_api.json retired this name |
| `Input.GetAxis` | 963 | remove | `Okay.Input.action_direction` | okay_api.json retired this name |
| `gameObject.SetActive` | 968 | remove | `Okay.Objects.set_on` | okay_api.json retired this name |
| `GetComponent` | 973 | remove | `Okay.Objects.component` | okay_api.json retired this name |
| `math_repeat` | 986 | missing |  | no OkayEngine API entry does this yet |
| `inverse_lerp` | 993 | missing |  | no OkayEngine API entry does this yet |
| `approximately` | 1000 | language |  | calls nothing of the engine: standard library |
| `delta_angle` | 1004 | missing |  | no OkayEngine API entry does this yet |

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
| `inv_add` | 27 | component | `Inventory.AddPartial` | same engine call as the generated binding |
| `inv_remove` | 32 | missing |  | no OkayEngine API entry does this yet |
| `inv_count` | 38 | differs |  | 0 without an Inventory; the API reports a missing Inventory |
| `inv_has` | 42 | missing |  | no OkayEngine API entry does this yet |
| `inv_clear` | 46 | missing |  | no OkayEngine API entry does this yet |
| `inv_slot` | 47 | missing |  | no OkayEngine API entry does this yet |
| `inv_set_slot` | 56 | missing |  | no OkayEngine API entry does this yet |
| `inv_capacity` | 67 | missing |  | no OkayEngine API entry does this yet |
| `inv_selected` | 77 | component | `InventoryUI.SelectedItem` | same engine call as the generated binding |
| `inv_select` | 78 | missing |  | no OkayEngine API entry does this yet |
| `inv_move` | 84 | missing |  | no OkayEngine API entry does this yet |
| `inv_transfer` | 89 | missing |  | no OkayEngine API entry does this yet |
| `item_def` | 110 | missing |  | no OkayEngine API entry does this yet |
| `equip` | 128 | missing |  | no OkayEngine API entry does this yet |
| `unequip` | 140 | missing |  | no OkayEngine API entry does this yet |
| `equipped` | 147 | missing |  | no OkayEngine API entry does this yet |
| `craft` | 151 | differs |  | 1 / 0 and quiet without Crafting; the API answers yes / no and reports a missing Crafting |
| `can_craft` | 156 | differs |  | 1 / 0 and quiet without Crafting; the API answers yes / no and reports a missing Crafting |
| `drop_item` | 161 | missing |  | no OkayEngine API entry does this yet |
| `spawn_pickup` | 179 | missing |  | no OkayEngine API entry does this yet |
| `loot_roll` | 186 | missing |  | no OkayEngine API entry does this yet |
| `grid_add` | 205 | component | `GridInventory.AddDefined` | same engine call as the generated binding |
| `grid_fits` | 209 | component | `GridInventory.WeightAllows` | same engine call as the generated binding |
| `grid_weight` | 217 | component | `GridInventory.TotalWeight` | same engine call as the generated binding |
| `ik_set_pole` | 219 | missing |  | no OkayEngine API entry does this yet |
| `anim_prev_state` | 227 | component | `AnimStateMachine.Previous` | same engine call as the generated binding |
| `anim_state_time` | 230 | component | `AnimStateMachine.StateTime` | same engine call as the generated binding |
| `anim_normalized_time` | 233 | component | `AnimStateMachine.NormalizedTime` | same engine call as the generated binding |
| `anim_goto` | 236 | component | `AnimStateMachine.GoTo` | same engine call as the generated binding |
| `anim_event` | 240 | component | `Character.NextAnimEvent` | same engine call as the generated binding |
| `net_host` | 249 | missing |  | no OkayEngine API entry does this yet |
| `net_join` | 254 | missing |  | no OkayEngine API entry does this yet |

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
| `nav_move_to` | 22 | component | `NavMeshAgent.SetDestination` | same engine call as the generated binding |
| `nav_stop` | 28 | missing |  | no OkayEngine API entry does this yet |
| `nav_arrived` | 33 | component | `NavMeshAgent.Arrived` | same engine call as the generated binding |
| `nav_remaining` | 37 | component | `NavMeshAgent.RemainingDistance` | same engine call as the generated binding |
| `grid_move_to` | 69 | component | `GridPathAgent2D.SetDestination` | same engine call as the generated binding |
| `grid_move_cell` | 75 | component | `GridPathAgent2D.SetCell` | same engine call as the generated binding |
| `grid_stop` | 81 | missing |  | no OkayEngine API entry does this yet |
| `grid_arrived` | 86 | component | `GridPathAgent2D.Arrived` | same engine call as the generated binding |
| `grid_set_tile_cost` | 90 | component | `GridCostLayer.SetTileCost` | same engine call as the generated binding |
| `grid_set_cell_cost` | 98 | component | `GridCostLayer.SetCellCost` | same engine call as the generated binding |
| `grid_block` | 106 | component | `GridObstacle2D.Place` | same engine call as the generated binding |
| `grid_clear` | 114 | missing |  | no OkayEngine API entry does this yet |
| `nav_path_exists` | 148 | missing |  | no OkayEngine API entry does this yet |
| `nav_path_length` | 152 | missing |  | no OkayEngine API entry does this yet |
| `nav_point_walkable` | 165 | missing |  | no OkayEngine API entry does this yet |
| `nav_nearest_point` | 169 | missing |  | no OkayEngine API entry does this yet |
| `bt_set` | 197 | missing |  | no OkayEngine API entry does this yet |
| `bt_get` | 203 | missing |  | no OkayEngine API entry does this yet |
| `bt_run` | 209 | component | `BehaviorTreeRunner.Run` | same engine call as the generated binding |
| `bt_stop` | 221 | missing |  | no OkayEngine API entry does this yet |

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
| `move3` | 16 | missing |  | no OkayEngine API entry does this yet |
| `set_pos3` | 22 | missing |  | no OkayEngine API entry does this yet |
| `rotate3` | 28 | missing |  | no OkayEngine API entry does this yet |
| `set_rot3` | 35 | missing |  | no OkayEngine API entry does this yet |
| `rotation_euler` | 43 | missing |  | no OkayEngine API entry does this yet |
| `set_scale3` | 48 | differs |  | x, y, z numbers; the API takes a vector |
| `set_scale` | 54 | differs |  | one number for all three axes; the API takes a vector |
| `scale_x` | 58 | differs |  | one number; the API gives the scale as a vector |
| `scale_y` | 59 | differs |  | one number; the API gives the scale as a vector |
| `scale_z` | 60 | differs |  | one number; the API gives the scale as a vector |
| `dist3_to` | 62 | missing |  | no OkayEngine API entry does this yet |
| `move_toward3` | 71 | missing |  | no OkayEngine API entry does this yet |
| `look_at3` | 86 | missing |  | no OkayEngine API entry does this yet |
| `set_mesh` | 100 | missing |  | no OkayEngine API entry does this yet |
| `velocity_z` | 110 | differs |  | one number; the API gives the velocity as a vector |
| `set_velocity3` | 114 | differs |  | x, y, z numbers, 3D only and no wake-up; the API takes a vector |
| `set_vz` | 121 | missing |  | no OkayEngine API entry does this yet |
| `add_force3` | 126 | component | `Rigidbody3D.AddForce` | same engine call as the generated binding |
| `add_impulse3` | 132 | component | `Rigidbody3D.AddImpulse` | same engine call as the generated binding |
| `jump` | 139 | missing |  | no OkayEngine API entry does this yet |
| `stop` | 148 | differs |  | stops the body; Okay.Audio.stop stops a sound |
| `is_moving` | 156 | missing |  | no OkayEngine API entry does this yet |
| `face_velocity` | 163 | differs |  | turns the object along its velocity; no API entry does that |
| `cooldown` | 175 | missing |  | no OkayEngine API entry does this yet |
| `once` | 186 | missing |  | no OkayEngine API entry does this yet |
| `set_active` | 203 | missing |  | no OkayEngine API entry does this yet |
| `self_active` | 207 | missing |  | no OkayEngine API entry does this yet |
| `destroy_obj` | 211 | missing |  | no OkayEngine API entry does this yet |
| `forward_x` | 218 | differs |  | one number; the API gives the direction as a vector |
| `forward_y` | 219 | differs |  | one number; the API gives the direction as a vector |
| `forward_z` | 220 | differs |  | one number; the API gives the direction as a vector |
| `right_x` | 221 | differs |  | one number; the API gives the direction as a vector |
| `right_y` | 222 | differs |  | one number; the API gives the direction as a vector |
| `right_z` | 223 | differs |  | one number; the API gives the direction as a vector |
| `move_forward` | 225 | differs |  | moves along its forward by a distance; no API entry does that |
| `move_right` | 229 | differs |  | moves along its right by a distance; no API entry does that |
| `clamp01` | 238 | language |  | calls nothing of the engine: standard library |
| `dist3` | 239 | language |  | calls nothing of the engine: standard library |
| `fps` | 247 | missing |  | no OkayEngine API entry does this yet |
| `raycast_hit3` | 253 | missing |  | no OkayEngine API entry does this yet |
| `raycast3` | 286 | missing |  | no OkayEngine API entry does this yet |
| `raycast_all3` | 302 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_count` | 322 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_object` | 323 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_dist` | 324 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_point` | 325 | missing |  | no OkayEngine API entry does this yet |
| `ray_all_normal` | 326 | missing |  | no OkayEngine API entry does this yet |
| `sphere_cast3` | 329 | missing |  | no OkayEngine API entry does this yet |
| `box_cast3` | 342 | missing |  | no OkayEngine API entry does this yet |
| `capsule_cast3` | 357 | missing |  | no OkayEngine API entry does this yet |
| `box_cast` | 399 | missing |  | no OkayEngine API entry does this yet |
| `capsule_cast` | 418 | missing |  | no OkayEngine API entry does this yet |
| `overlap_box` | 443 | missing |  | no OkayEngine API entry does this yet |
| `overlap_capsule` | 452 | missing |  | no OkayEngine API entry does this yet |
| `overlap_sphere3` | 466 | missing |  | no OkayEngine API entry does this yet |
| `overlap_box3` | 473 | missing |  | no OkayEngine API entry does this yet |
| `overlap_capsule3` | 481 | missing |  | no OkayEngine API entry does this yet |
| `layer_mask` | 489 | missing |  | no OkayEngine API entry does this yet |
| `ray3_cast` | 499 | missing |  | no OkayEngine API entry does this yet |
| `overlap3` | 529 | missing |  | no OkayEngine API entry does this yet |
| `ray3_point` | 545 | missing |  | no OkayEngine API entry does this yet |
| `ray3_normal` | 546 | missing |  | no OkayEngine API entry does this yet |
| `ray3_hit` | 547 | missing |  | no OkayEngine API entry does this yet |
| `ray3_object` | 548 | missing |  | no OkayEngine API entry does this yet |
| `ray3_x` | 549 | missing |  | no OkayEngine API entry does this yet |
| `ray3_y` | 550 | missing |  | no OkayEngine API entry does this yet |
| `ray3_z` | 551 | missing |  | no OkayEngine API entry does this yet |
| `ray3_nx` | 552 | missing |  | no OkayEngine API entry does this yet |
| `ray3_ny` | 553 | missing |  | no OkayEngine API entry does this yet |
| `ray3_nz` | 554 | missing |  | no OkayEngine API entry does this yet |
| `ray3_dist` | 555 | missing |  | no OkayEngine API entry does this yet |
| `physics_steps` | 556 | missing |  | no OkayEngine API entry does this yet |
| `set_physics_steps` | 560 | missing |  | no OkayEngine API entry does this yet |
| `physics_smooth` | 565 | missing |  | no OkayEngine API entry does this yet |
| `set_physics_smooth` | 569 | missing |  | no OkayEngine API entry does this yet |
| `set_gravity3` | 574 | missing |  | no OkayEngine API entry does this yet |
| `set_emissive` | 589 | missing |  | no OkayEngine API entry does this yet |
| `set_unlit` | 596 | missing |  | no OkayEngine API entry does this yet |
| `set_specular` | 601 | missing |  | no OkayEngine API entry does this yet |
| `set_mesh_texture` | 606 | missing |  | no OkayEngine API entry does this yet |
| `set_tiling` | 611 | missing |  | no OkayEngine API entry does this yet |
| `gc_set` | 618 | missing |  | no OkayEngine API entry does this yet |
| `gc_get` | 622 | missing |  | no OkayEngine API entry does this yet |
| `send_message` | 627 | component | `ActionList.ReceiveMessage` | same engine call as the generated binding |
| `fire_output` | 637 | component | `LogicSource.FireOutput` | same engine call as the generated binding |
| `send_event` | 663 | missing |  | no OkayEngine API entry does this yet |
| `raise` | 670 | missing |  | no OkayEngine API entry does this yet |
| `run_action` | 684 | component | `ActionList.BeginRun` | same engine call as the generated binding |
| `actions_load` | 696 | component | `ActionList.FromText` | same engine call as the generated binding |
| `check_action` | 706 | missing |  | no OkayEngine API entry does this yet |
| `broadcast_event` | 713 | missing |  | no OkayEngine API entry does this yet |
| `set_object_var` | 723 | missing |  | no OkayEngine API entry does this yet |
| `get_object_var` | 731 | missing |  | no OkayEngine API entry does this yet |
| `set_object_position` | 740 | missing |  | no OkayEngine API entry does this yet |
| `ui_show` | 754 | missing |  | no OkayEngine API entry does this yet |
| `ui_hide` | 761 | missing |  | no OkayEngine API entry does this yet |
| `ui_play` | 768 | missing |  | no OkayEngine API entry does this yet |
| `pause_game` | 773 | missing |  | no OkayEngine API entry does this yet |
| `quit` | 774 | missing |  | no OkayEngine API entry does this yet |
| `show_cursor` | 775 | missing |  | no OkayEngine API entry does this yet |
| `cursor_lock` | 778 | missing |  | no OkayEngine API entry does this yet |
| `cursor_lock_mode` | 792 | missing |  | no OkayEngine API entry does this yet |
| `set_glyph` | 799 | missing |  | no OkayEngine API entry does this yet |
| `sprite_size` | 806 | missing |  | no OkayEngine API entry does this yet |
| `call` | 815 | differs |  | also calls built-ins and answers none when missing; Okay.Scripts.call reports a missing function |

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
| `move` | 83 | missing |  | no OkayEngine API entry does this yet |
| `set_pos` | 89 | missing |  | no OkayEngine API entry does this yet |
| `rotate` | 95 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_text` | 107 | differs |  | the object's name comes first; the API takes the text first |
| `ui_set_focus` | 116 | missing |  | no OkayEngine API entry does this yet |
| `get_clipboard_text` | 126 | missing |  | no OkayEngine API entry does this yet |
| `set_clipboard_text` | 127 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_interactable` | 132 | differs |  | the object's name comes first; the API takes yes / no first |
| `ui_slider_value` | 137 | differs |  | a slider's raw value; Okay.UI.progress answers 0 to 1 |
| `ui_set_slider` | 142 | differs |  | the object's name comes first and the raw value; the API takes 0 to 1 first |
| `ui_toggle_value` | 147 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_toggle` | 152 | missing |  | no OkayEngine API entry does this yet |
| `ui_dropdown_value` | 157 | missing |  | no OkayEngine API entry does this yet |
| `ui_dropdown_text` | 162 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_dropdown` | 167 | missing |  | no OkayEngine API entry does this yet |
| `ui_tab_value` | 174 | missing |  | no OkayEngine API entry does this yet |
| `ui_tab_text` | 179 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_tab` | 184 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_tab_badge` | 189 | component | `UITabs.SetBadge` | same engine call as the generated binding |
| `ui_set_tab_enabled` | 194 | component | `UITabs.SetTabEnabled` | same engine call as the generated binding |
| `ui_set_progress` | 199 | differs |  | the object's name comes first; the API takes the value first |
| `ui_search_query` | 205 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_search` | 210 | missing |  | no OkayEngine API entry does this yet |
| `ui_search_count` | 215 | component | `UISearchBar.MatchCount` | same engine call as the generated binding |
| `ui_set_date` | 220 | component | `UIDateTimePicker.SetDate` | same engine call as the generated binding |
| `ui_set_time` | 226 | component | `UIDateTimePicker.SetTime` | same engine call as the generated binding |
| `ui_date_text` | 232 | component | `UIDateTimePicker.Text` | same engine call as the generated binding |
| `ui_file_set_root` | 237 | missing |  | no OkayEngine API entry does this yet |
| `ui_file_open` | 242 | missing |  | no OkayEngine API entry does this yet |
| `ui_file_selected` | 247 | missing |  | no OkayEngine API entry does this yet |
| `ui_accordion_toggle` | 252 | component | `UIAccordion.Toggle` | same engine call as the generated binding |
| `ui_accordion_open` | 257 | missing |  | no OkayEngine API entry does this yet |
| `ui_breadcrumb_select` | 262 | component | `UIBreadcrumbs.Select` | same engine call as the generated binding |
| `ui_breadcrumb_path` | 267 | component | `UIBreadcrumbs.Path` | same engine call as the generated binding |
| `ui_page` | 272 | component | `UIPagination.Page` | same engine call as the generated binding |
| `ui_page_count` | 277 | component | `UIPagination.PageCount` | same engine call as the generated binding |
| `ui_set_page` | 282 | component | `UIPagination.SetPage` | same engine call as the generated binding |
| `ui_set_loading` | 287 | component | `UISkeleton.SetLoading` | same engine call as the generated binding |
| `ui_sheet_open` | 292 | missing |  | no OkayEngine API entry does this yet |
| `ui_sheet_close` | 297 | missing |  | no OkayEngine API entry does this yet |
| `ui_sheet_open_state` | 302 | component | `UIBottomSheet.IsOpen` | same engine call as the generated binding |
| `ui_get_rotation` | 316 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_rotation` | 321 | missing |  | no OkayEngine API entry does this yet |
| `ui_get_scale` | 325 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_scale` | 330 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_variant` | 345 | missing |  | no OkayEngine API entry does this yet |
| `ui_theme_preset` | 360 | component | `UITheme.ApplyPreset` | same engine call as the generated binding |
| `ui_set_look` | 375 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_theme` | 384 | missing |  | no OkayEngine API entry does this yet |
| `ui_look_sound` | 390 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_style` | 396 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_rich` | 409 | missing |  | no OkayEngine API entry does this yet |
| `ui_load_theme` | 415 | missing |  | no OkayEngine API entry does this yet |
| `ui_radio_value` | 426 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_radio` | 438 | missing |  | no OkayEngine API entry does this yet |
| `ui_damage_number` | 445 | component | `UIDamageNumbers.Spawn` | same engine call as the generated binding |
| `ui_dialogue_show` | 455 | missing |  | no OkayEngine API entry does this yet |
| `ui_dialogue_choice` | 465 | component | `UIDialogueBox.LastChoice` | same engine call as the generated binding |
| `ui_dialogue_open` | 470 | component | `UIDialogueBox.IsOpen` | same engine call as the generated binding |
| `set_swatch` | 476 | missing |  | no OkayEngine API entry does this yet |
| `swatch_value` | 481 | missing |  | no OkayEngine API entry does this yet |
| `kick_spread` | 487 | component | `Crosshair.KickSpread` | same engine call as the generated binding |
| `set_spread` | 492 | component | `Crosshair.SetSpread` | same engine call as the generated binding |
| `set_spread_recover` | 497 | component | `Crosshair.SetSpreadRecover` | same engine call as the generated binding |
| `set_radial` | 502 | missing |  | no OkayEngine API entry does this yet |
| `set_radial_thickness` | 507 | component | `UIRadialProgress.SetThickness` | same engine call as the generated binding |
| `set_radial_start` | 512 | component | `UIRadialProgress.SetStartAngle` | same engine call as the generated binding |
| `set_radial_spin` | 517 | component | `UIRadialProgress.SetSpin` | same engine call as the generated binding |
| `set_radial_clockwise` | 522 | component | `UIRadialProgress.SetClockwise` | same engine call as the generated binding |
| `set_radial_percent` | 527 | component | `UIRadialProgress.SetShowPercent` | same engine call as the generated binding |
| `set_slot` | 532 | missing |  | no OkayEngine API entry does this yet |
| `slot_value` | 537 | missing |  | no OkayEngine API entry does this yet |
| `set_dropdown_search` | 543 | missing |  | no OkayEngine API entry does this yet |
| `set_dropdown_max` | 548 | component | `UIDropdown.SetMaxVisible` | same engine call as the generated binding |
| `set_dropdown_icon` | 553 | component | `UIDropdown.SetOptionIcon` | same engine call as the generated binding |
| `set_scroll_inertia` | 558 | component | `UIScrollView.SetInertia` | same engine call as the generated binding |
| `set_scroll_elastic` | 563 | component | `UIScrollView.SetElastic` | same engine call as the generated binding |
| `set_scroll_bar` | 568 | component | `UIScrollView.SetBarStyle` | same engine call as the generated binding |
| `set_tabs_closable` | 573 | component | `UITabs.SetClosable` | same engine call as the generated binding |
| `close_tab` | 578 | component | `UITabs.CloseTab` | same engine call as the generated binding |
| `set_tooltip_rich` | 583 | component | `UITooltip.SetRichText` | same engine call as the generated binding |
| `set_tooltip_offset` | 588 | component | `UITooltip.SetOffset` | same engine call as the generated binding |
| `set_tooltip_delay` | 593 | component | `UITooltip.SetDelay` | same engine call as the generated binding |
| `set_input_multiline` | 598 | component | `UIInputField.SetMultiline` | same engine call as the generated binding |
| `set_input_limit` | 603 | missing |  | no OkayEngine API entry does this yet |
| `set_input_type` | 608 | component | `UIInputField.SetContentType` | same engine call as the generated binding |
| `toast_push` | 628 | component | `UIToast.Push` | same engine call as the generated binding |
| `set_toast_duration` | 635 | component | `UIToast.SetDuration` | same engine call as the generated binding |
| `set_toast_corner` | 639 | component | `UIToast.SetCorner` | same engine call as the generated binding |
| `set_toast_max` | 643 | component | `UIToast.SetMaxStack` | same engine call as the generated binding |
| `toast_count` | 647 | missing |  | no OkayEngine API entry does this yet |
| `modal_open` | 650 | missing |  | no OkayEngine API entry does this yet |
| `modal_close` | 654 | missing |  | no OkayEngine API entry does this yet |
| `set_modal_style` | 658 | component | `UIModal.SetStyleCard` | same engine call as the generated binding |
| `set_modal_title` | 662 | component | `UIModal.SetTitle` | same engine call as the generated binding |
| `set_modal_message` | 666 | component | `UIModal.SetMessage` | same engine call as the generated binding |
| `set_modal_confirm` | 670 | component | `UIModal.SetConfirmText` | same engine call as the generated binding |
| `set_modal_cancel` | 674 | component | `UIModal.SetCancelText` | same engine call as the generated binding |
| `ui_set_fill` | 678 | missing |  | no OkayEngine API entry does this yet |
| `ui_pointer_over` | 689 | missing |  | no OkayEngine API entry does this yet |
| `ui_selected` | 693 | component | `EventSystem.SelectedName` | same engine call as the generated binding |
| `ui_hovered` | 698 | missing |  | no OkayEngine API entry does this yet |
| `ui_is_hovered` | 701 | missing |  | no OkayEngine API entry does this yet |
| `ui_drop_source` | 705 | missing |  | no OkayEngine API entry does this yet |
| `ui_drop_target` | 706 | missing |  | no OkayEngine API entry does this yet |
| `drop_source` | 707 | missing |  | no OkayEngine API entry does this yet |
| `drop_target` | 708 | missing |  | no OkayEngine API entry does this yet |
| `set_texture` | 709 | missing |  | no OkayEngine API entry does this yet |
| `flip_x` | 715 | missing |  | no OkayEngine API entry does this yet |
| `flip_y` | 721 | missing |  | no OkayEngine API entry does this yet |
| `play_sound` | 727 | differs |  | play_sound(volume) plays a one-shot; the API's argument is a file |
| `set_progress` | 737 | differs |  | the bar's own SetValue; the API clamps to 0-1 and also fills a slider |
| `slider_value` | 744 | missing |  | no OkayEngine API entry does this yet |
| `set_slider` | 749 | missing |  | no OkayEngine API entry does this yet |
| `set_slider_step` | 757 | missing |  | no OkayEngine API entry does this yet |
| `set_slider_format` | 763 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_slider_step` | 769 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_slider_format` | 774 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_segments` | 779 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_trail` | 785 | missing |  | no OkayEngine API entry does this yet |
| `set_bar_format` | 791 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_segments` | 797 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_trail` | 802 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_bar_format` | 807 | missing |  | no OkayEngine API entry does this yet |
| `set_button_ease` | 812 | missing |  | no OkayEngine API entry does this yet |
| `ui_set_button_ease` | 820 | missing |  | no OkayEngine API entry does this yet |
| `toggle_on` | 828 | missing |  | no OkayEngine API entry does this yet |
| `set_toggle` | 833 | missing |  | no OkayEngine API entry does this yet |
| `tab_value` | 839 | missing |  | no OkayEngine API entry does this yet |
| `set_tab` | 844 | missing |  | no OkayEngine API entry does this yet |
| `set_tab_badge` | 849 | component | `UITabs.SetBadge` | same engine call as the generated binding |
| `set_tab_enabled` | 854 | component | `UITabs.SetTabEnabled` | same engine call as the generated binding |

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
| `emit` | 101 | component | `ParticleSystem.Emit` | same engine call as the generated binding |
| `particles_on` | 106 | missing |  | no OkayEngine API entry does this yet |
| `explode` | 116 | missing |  | no OkayEngine API entry does this yet |
| `set_visible` | 132 | missing |  | no OkayEngine API entry does this yet |
| `show` | 133 | differs |  | shows the renderer; Okay.UI.show switches the object on |
| `hide` | 134 | differs |  | hides the renderer; Okay.UI.hide switches the object off |
| `blink` | 135 | missing |  | no OkayEngine API entry does this yet |
| `particles_alive` | 140 | component | `ParticleSystem.AliveCount` | same engine call as the generated binding |
| `play_anim` | 146 | missing |  | no OkayEngine API entry does this yet |
| `stop_anim` | 152 | missing |  | no OkayEngine API entry does this yet |
| `tile_resize` | 158 | component | `Tilemap.Resize` | same engine call as the generated binding |
| `set_tile` | 164 | component | `Tilemap.SetTile` | same engine call as the generated binding |
| `get_tile` | 170 | component | `Tilemap.GetTile` | same engine call as the generated binding |
| `tile_w` | 176 | missing |  | no OkayEngine API entry does this yet |
| `tile_h` | 177 | missing |  | no OkayEngine API entry does this yet |
| `set_volume` | 185 | differs |  | the master volume; Okay.Audio.set_volume is one source's |
| `volume` | 190 | missing |  | no OkayEngine API entry does this yet |
| `mute` | 191 | missing |  | no OkayEngine API entry does this yet |
| `save_slots` | 198 | missing |  | no OkayEngine API entry does this yet |
| `save_valid` | 203 | missing |  | no OkayEngine API entry does this yet |
| `save_scene` | 204 | differs |  | the slot's scene; Okay.Save.label is the slot's label |
| `save_play_time` | 205 | differs |  | the slot's play time; Okay.Save.label is the slot's label |
| `save_play_text` | 206 | differs |  | the slot's play time as text; Okay.Save.label is the slot's label |
| `save_date` | 210 | differs |  | the slot's date; Okay.Save.label is the slot's label |
| `save_ago` | 214 | differs |  | how long ago the slot was saved; Okay.Save.label is the slot's label |
| `game_save` | 224 | missing |  | no OkayEngine API entry does this yet |
| `game_load` | 228 | missing |  | no OkayEngine API entry does this yet |
| `game_continue` | 232 | missing |  | no OkayEngine API entry does this yet |
| `game_autosave` | 236 | missing |  | no OkayEngine API entry does this yet |
| `game_delete_slot` | 240 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_exists` | 241 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_age` | 242 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_text` | 243 | missing |  | no OkayEngine API entry does this yet |
| `game_slot_label` | 244 | missing |  | no OkayEngine API entry does this yet |
| `game_can_continue` | 245 | missing |  | no OkayEngine API entry does this yet |
| `get_monitor` | 254 | missing |  | no OkayEngine API entry does this yet |
| `get_monitors` | 255 | missing |  | no OkayEngine API entry does this yet |
| `set_monitor` | 260 | missing |  | no OkayEngine API entry does this yet |
| `get_display_mode` | 274 | missing |  | no OkayEngine API entry does this yet |
| `set_display_mode` | 275 | missing |  | no OkayEngine API entry does this yet |
| `get_display_width` | 285 | missing |  | no OkayEngine API entry does this yet |
| `get_display_height` | 286 | missing |  | no OkayEngine API entry does this yet |
| `set_display_resolution` | 287 | missing |  | no OkayEngine API entry does this yet |
| `get_refresh_rate` | 292 | missing |  | no OkayEngine API entry does this yet |
| `set_refresh_rate` | 293 | missing |  | no OkayEngine API entry does this yet |
| `get_display_resolutions` | 298 | missing |  | no OkayEngine API entry does this yet |
| `get_refresh_rates` | 303 | missing |  | no OkayEngine API entry does this yet |
| `begin_display_confirm` | 310 | missing |  | no OkayEngine API entry does this yet |
| `keep_display_settings` | 311 | missing |  | no OkayEngine API entry does this yet |
| `revert_display_settings` | 316 | missing |  | no OkayEngine API entry does this yet |
| `get_display_confirm_seconds` | 321 | missing |  | no OkayEngine API entry does this yet |
| `loc` | 333 | missing |  | no OkayEngine API entry does this yet |
| `set_language` | 343 | missing |  | no OkayEngine API entry does this yet |
| `get_language` | 350 | missing |  | no OkayEngine API entry does this yet |
| `languages` | 351 | missing |  | no OkayEngine API entry does this yet |
| `language_name` | 356 | missing |  | no OkayEngine API entry does this yet |
| `play_sequence` | 362 | missing |  | no OkayEngine API entry does this yet |
| `stop_sequence` | 367 | missing |  | no OkayEngine API entry does this yet |
| `sequence_playing` | 368 | missing |  | no OkayEngine API entry does this yet |
| `sequence_time` | 372 | component | `SequencePlayer.Time` | same engine call as the generated binding |
| `start_dialogue` | 382 | component | `DialogueRunner.StartDialogue` | same engine call as the generated binding |
| `stop_dialogue` | 389 | missing |  | no OkayEngine API entry does this yet |
| `dialogue_active` | 390 | missing |  | no OkayEngine API entry does this yet |
| `set_story` | 391 | missing |  | no OkayEngine API entry does this yet |
| `get_story` | 395 | missing |  | no OkayEngine API entry does this yet |
| `has_story` | 399 | missing |  | no OkayEngine API entry does this yet |
| `set_story_flag` | 403 | component | `StoryState.SetFlag` | same engine call as the generated binding |
| `story_flag` | 407 | component | `StoryState.HasFlag` | same engine call as the generated binding |
| `start_quest` | 411 | component | `QuestLog.StartQuest` | same engine call as the generated binding |
| `complete_objective` | 415 | component | `QuestLog.CompleteObjective` | same engine call as the generated binding |
| `add_quest_progress` | 419 | component | `QuestLog.AddProgress` | same engine call as the generated binding |
| `complete_quest` | 423 | component | `QuestLog.CompleteQuest` | same engine call as the generated binding |
| `fail_quest` | 427 | component | `QuestLog.FailQuest` | same engine call as the generated binding |
| `quest_state` | 431 | missing |  | no OkayEngine API entry does this yet |
| `quest_active` | 435 | component | `QuestLog.IsActive` | same engine call as the generated binding |
| `quest_completed` | 439 | component | `QuestLog.IsCompleted` | same engine call as the generated binding |
| `toggle_journal` | 443 | component | `QuestLog.ToggleJournal` | same engine call as the generated binding |
| `post_set` | 447 | missing |  | no OkayEngine API entry does this yet |
| `fog_set` | 456 | missing |  | no OkayEngine API entry does this yet |
| `weather_set` | 476 | missing |  | no OkayEngine API entry does this yet |
| `wind_speed` | 493 | missing |  | no OkayEngine API entry does this yet |
| `wind_x` | 494 | missing |  | no OkayEngine API entry does this yet |
| `wind_y` | 495 | missing |  | no OkayEngine API entry does this yet |
| `wind_z` | 496 | missing |  | no OkayEngine API entry does this yet |
| `wind_set` | 497 | component | `WindZone.Aim` | same engine call as the generated binding |
| `wind_gust` | 507 | missing |  | no OkayEngine API entry does this yet |
| `time_of_day` | 515 | component | `DayNightCycle.Hour` | same engine call as the generated binding |
| `save_audio_settings` | 523 | missing |  | no OkayEngine API entry does this yet |
| `spline_point` | 545 | component | `Spline.Length` | same engine call as the generated binding |
| `spline_length` | 552 | component | `Spline.Length` | same engine call as the generated binding |
| `follower_set_speed` | 557 | missing |  | no OkayEngine API entry does this yet |
| `line_set_points` | 564 | missing |  | no OkayEngine API entry does this yet |
| `trail_clear` | 576 | missing |  | no OkayEngine API entry does this yet |
| `music_play` | 595 | component | `MusicPlayer.CurrentIndex` | same engine call as the generated binding |
| `music_next` | 602 | component | `MusicPlayer.Next` | same engine call as the generated binding |
| `music_previous` | 603 | component | `MusicPlayer.Previous` | same engine call as the generated binding |
| `music_stop` | 604 | missing |  | no OkayEngine API entry does this yet |
| `music_pause` | 605 | component | `MusicPlayer.Pause` | same engine call as the generated binding |
| `music_resume` | 606 | component | `MusicPlayer.Resume` | same engine call as the generated binding |
| `set_ducking` | 608 | missing |  | no OkayEngine API entry does this yet |
| `mute_group` | 613 | missing |  | no OkayEngine API entry does this yet |
| `raycast_hit` | 626 | missing |  | no OkayEngine API entry does this yet |
| `raycast` | 638 | missing |  | no OkayEngine API entry does this yet |
| `ray_hit` | 662 | missing |  | no OkayEngine API entry does this yet |
| `ray_object` | 663 | missing |  | no OkayEngine API entry does this yet |
| `ray_x` | 664 | missing |  | no OkayEngine API entry does this yet |
| `ray_y` | 665 | missing |  | no OkayEngine API entry does this yet |
| `ray_nx` | 666 | missing |  | no OkayEngine API entry does this yet |
| `ray_ny` | 667 | missing |  | no OkayEngine API entry does this yet |
| `ray_dist` | 668 | missing |  | no OkayEngine API entry does this yet |
| `raycast_all` | 671 | missing |  | no OkayEngine API entry does this yet |
| `overlap` | 696 | missing |  | no OkayEngine API entry does this yet |
| `set_gravity` | 702 | missing |  | no OkayEngine API entry does this yet |
| `load_scene` | 713 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_index` | 720 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_name` | 725 | missing |  | no OkayEngine API entry does this yet |
| `load_next_scene` | 735 | missing |  | no OkayEngine API entry does this yet |
| `load_scene_additive` | 743 | missing |  | no OkayEngine API entry does this yet |
| `reload_scene` | 758 | missing |  | no OkayEngine API entry does this yet |
| `scene_count` | 762 | missing |  | no OkayEngine API entry does this yet |
| `scene_index` | 763 | missing |  | no OkayEngine API entry does this yet |
| `scene_name` | 764 | missing |  | no OkayEngine API entry does this yet |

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
| `inverse_lerp_value` | `inverse_lerp` | `OkayScriptVM_Gameplay.cpp:1010` |
| `mouse` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:254` |
| `mouse_held` | `Okay.Input.mouse_held` | `OkayScriptVM_Input.cpp:255` |
| `mouse_down` | `Okay.Input.mouse_pressed` | `OkayScriptVM_Input.cpp:269` |
| `name` | `Okay.Objects.name` | `OkayScriptVM_Physics.cpp:198` |
| `set_name` | `Okay.Objects.set_name` | `OkayScriptVM_Physics.cpp:199` |
| `tag` | `Okay.Objects.tag` | `OkayScriptVM_Physics.cpp:200` |
| `set_tag` | `Okay.Objects.set_tag` | `OkayScriptVM_Physics.cpp:201` |
| `has_tag` | `Okay.Objects.has_tag` | `OkayScriptVM_Physics.cpp:202` |
| `mouse_up` | `Okay.Input.mouse_released` | `OkayScriptVM_Physics.cpp:235` |
| `ui_get_text` | `Okay.UI.text` | `OkayScriptVM_Ui.cpp:123` |
| `ui_clicked` | `Okay.UI.was_clicked` | `OkayScriptVM_Ui.cpp:131` |
| `set_image` | `Okay.UI.set_image` | `OkayScriptVM_World.cpp:93` |
