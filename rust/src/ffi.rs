//! The Engine C interface, declared by hand from engine/include/okay/CApi/okay.h (no bindgen: rule 19a). Keep this file in
//! step with the header; OKAY_CAPI_VERSION says which one it matches. Written from the Rust Reference ("External blocks",
//! "Type layout": `#[repr(C)]`) and the C standard's types.
#![allow(non_camel_case_types)]

use std::os::raw::{c_char, c_float, c_int, c_void};

/// The header version these declarations match.
pub const OKAY_CAPI_VERSION: c_int = 1;

pub const OKAY_OK: c_int = 0;
pub const OKAY_ERR: c_int = 1;
pub const OKAY_ERR_NOT_FOUND: c_int = 2;
pub const OKAY_ERR_ARGUMENT: c_int = 3;
pub const OKAY_ERR_REFUSED: c_int = 4;

#[repr(C)]
pub struct okay_engine {
    _private: [u8; 0],
}
#[repr(C)]
pub struct okay_ui {
    _private: [u8; 0],
}
#[repr(C)]
pub struct okay_launcher {
    _private: [u8; 0],
}

pub type okay_object = u64;

#[repr(C)]
pub struct okay_engine_desc {
    pub title: *const c_char,
    pub width: c_int,
    pub height: c_int,
    pub headless: c_int,
}

#[repr(C)]
pub struct okay_game_info {
    pub title: *const c_char,
    pub path: *const c_char,
    pub web: c_int,
    pub installed: c_int,
    pub favorite: c_int,
    pub plays: c_int,
    pub last_played: i64,
    pub seconds: i64,
}

#[repr(C)]
pub struct okay_project_info {
    pub name: *const c_char,
    pub scene: *const c_char,
    pub version: *const c_char,
}

#[repr(C)]
pub struct okay_version_info {
    pub version: *const c_char,
    pub source: *const c_char,
    pub last_used: i64,
}

#[repr(C)]
pub struct okay_news_info {
    pub title: *const c_char,
    pub line: *const c_char,
}

#[repr(C)]
pub struct okay_download_info {
    pub id: c_int,
    pub title: *const c_char,
    pub status: *const c_char,
    pub fraction: c_float,
}

pub type okay_frame_fn = Option<unsafe extern "C" fn(e: *mut okay_engine, dt: c_float, user: *mut c_void) -> c_int>;
pub type okay_ui_draw_fn = Option<unsafe extern "C" fn(ui: *mut okay_ui, width: c_float, height: c_float, user: *mut c_void)>;

extern "C" {
    pub fn okay_capi_version() -> c_int;
    pub fn okay_last_error() -> *const c_char;
    pub fn okay_string_free(s: *mut c_char);

    pub fn okay_engine_create(desc: *const okay_engine_desc) -> *mut okay_engine;
    pub fn okay_engine_destroy(e: *mut okay_engine);
    pub fn okay_engine_load_scene(e: *mut okay_engine, path: *const c_char) -> c_int;
    pub fn okay_engine_empty_scene(e: *mut okay_engine, name: *const c_char) -> c_int;
    pub fn okay_object_count(e: *mut okay_engine) -> c_int;
    pub fn okay_object_find(e: *mut okay_engine, name_or_path: *const c_char) -> okay_object;
    pub fn okay_object_create(e: *mut okay_engine, name: *const c_char) -> okay_object;
    pub fn okay_object_destroy(e: *mut okay_engine, obj: okay_object) -> c_int;
    pub fn okay_object_name(e: *mut okay_engine, obj: okay_object, buf: *mut c_char, cap: usize) -> c_int;
    pub fn okay_object_get_position(e: *mut okay_engine, obj: okay_object, out: *mut c_float) -> c_int;
    pub fn okay_object_set_position(e: *mut okay_engine, obj: okay_object, xyz: *const c_float) -> c_int;
    pub fn okay_object_get_rotation(e: *mut okay_engine, obj: okay_object, out: *mut c_float) -> c_int;
    pub fn okay_object_set_rotation(e: *mut okay_engine, obj: okay_object, xyz: *const c_float) -> c_int;
    pub fn okay_object_get_scale(e: *mut okay_engine, obj: okay_object, out: *mut c_float) -> c_int;
    pub fn okay_object_set_scale(e: *mut okay_engine, obj: okay_object, xyz: *const c_float) -> c_int;
    pub fn okay_key_held(e: *mut okay_engine, key: *const c_char) -> c_int;
    pub fn okay_key_pressed(e: *mut okay_engine, key: *const c_char) -> c_int;
    pub fn okay_key_released(e: *mut okay_engine, key: *const c_char) -> c_int;
    pub fn okay_mouse_position(e: *mut okay_engine, x: *mut c_float, y: *mut c_float) -> c_int;
    pub fn okay_mouse_button(e: *mut okay_engine, button: c_int) -> c_int;
    pub fn okay_input_set_keys(e: *mut okay_engine, keys: *const c_char) -> c_int;
    pub fn okay_engine_step(e: *mut okay_engine, dt: c_float) -> c_int;
    pub fn okay_engine_run(e: *mut okay_engine, frame: okay_frame_fn, user: *mut c_void, max_frames: c_int) -> c_int;
    pub fn okay_engine_quit(e: *mut okay_engine);
    pub fn okay_engine_capture_png(e: *mut okay_engine, path: *const c_char, width: c_int, height: c_int) -> c_int;

    pub fn okay_automation_run(e: *mut okay_engine, command: *const c_char, args_json: *const c_char) -> *mut c_char;
    pub fn okay_automation_list(prefix: *const c_char) -> *mut c_char;

    pub fn okay_ui_open(title: *const c_char, width: c_int, height: c_int) -> *mut okay_ui;
    pub fn okay_ui_close(ui: *mut okay_ui);
    pub fn okay_ui_frame(ui: *mut okay_ui, draw: okay_ui_draw_fn, user: *mut c_void) -> c_int;
    pub fn okay_ui_save_png(ui: *mut okay_ui, path: *const c_char) -> c_int;
    pub fn okay_ui_set_title(ui: *mut okay_ui, title: *const c_char);
    pub fn okay_ui_panel_begin(id: *const c_char, x: c_float, y: c_float, w: c_float, h: c_float, raised: c_int) -> c_int;
    pub fn okay_ui_panel_end();
    pub fn okay_ui_text(text: *const c_char);
    pub fn okay_ui_text_dim(text: *const c_char);
    pub fn okay_ui_text_wrapped(text: *const c_char);
    pub fn okay_ui_heading(text: *const c_char);
    pub fn okay_ui_button(label: *const c_char) -> c_int;
    pub fn okay_ui_selectable(label: *const c_char, selected: c_int) -> c_int;
    pub fn okay_ui_same_line();
    pub fn okay_ui_separator();
    pub fn okay_ui_spacing(h: c_float);
    pub fn okay_ui_push_id(id: c_int);
    pub fn okay_ui_pop_id();
    pub fn okay_ui_child_begin(id: *const c_char, w: c_float, h: c_float) -> c_int;
    pub fn okay_ui_child_end();

    pub fn okay_launcher_open(data_dir: *const c_char) -> *mut okay_launcher;
    pub fn okay_launcher_close(l: *mut okay_launcher);
    pub fn okay_launcher_data_dir(l: *mut okay_launcher) -> *const c_char;
    pub fn okay_launcher_refresh(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_message(l: *mut okay_launcher) -> *const c_char;
    pub fn okay_launcher_game_count(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_game(l: *mut okay_launcher, index: c_int, out: *mut okay_game_info) -> c_int;
    pub fn okay_launcher_play(l: *mut okay_launcher, index: c_int) -> c_int;
    pub fn okay_launcher_project_count(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_project(l: *mut okay_launcher, index: c_int, out: *mut okay_project_info) -> c_int;
    pub fn okay_launcher_open_project(l: *mut okay_launcher, index: c_int) -> c_int;
    pub fn okay_launcher_version_count(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_version(l: *mut okay_launcher, index: c_int, out: *mut okay_version_info) -> c_int;
    pub fn okay_launcher_verify_version(l: *mut okay_launcher, index: c_int) -> c_int;
    pub fn okay_launcher_news_count(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_news(l: *mut okay_launcher, index: c_int, out: *mut okay_news_info) -> c_int;
    pub fn okay_launcher_signed_in(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_username(l: *mut okay_launcher) -> *const c_char;
    pub fn okay_launcher_setting_get(l: *mut okay_launcher, key: *const c_char) -> *mut c_char;
    pub fn okay_launcher_setting_set(l: *mut okay_launcher, key: *const c_char, value: *const c_char) -> c_int;
    pub fn okay_launcher_download_add(l: *mut okay_launcher, url: *const c_char, title: *const c_char) -> c_int;
    pub fn okay_launcher_download_count(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_download(l: *mut okay_launcher, index: c_int, out: *mut okay_download_info) -> c_int;
    pub fn okay_launcher_download_cancel(l: *mut okay_launcher, id: c_int) -> c_int;
    pub fn okay_launcher_download_pump(l: *mut okay_launcher);
    pub fn okay_launcher_hold_instance(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_ask_show(l: *mut okay_launcher) -> c_int;
}
