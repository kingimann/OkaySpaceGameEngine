//! The Engine C interface, declared by hand from engine/include/okay/CApi/okay.h (no bindgen: rule 19a). Keep this file in
//! step with the header; OKAY_CAPI_VERSION says which one it matches. Written from the Rust Reference ("External blocks",
//! "Type layout": `#[repr(C)]`) and the C standard's types.
#![allow(non_camel_case_types)]

use std::os::raw::{c_char, c_float, c_int, c_void};

/// The header version these declarations match.
pub const OKAY_CAPI_VERSION: c_int = 7;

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
    pub dir: *const c_char,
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

#[repr(C)]
pub struct okay_account {
    _private: [u8; 0],
}
#[repr(C)]
pub struct okay_http_reply {
    _private: [u8; 0],
}

pub const OKAY_UI_HIT_PRESSED: c_int = 1;
pub const OKAY_UI_HIT_HOVERED: c_int = 2;
pub const OKAY_UI_HIT_HELD: c_int = 4;
pub const OKAY_UI_INPUT_PASSWORD: c_int = 1;
pub const OKAY_UI_INPUT_EMAIL: c_int = 2;
pub const OKAY_UI_INPUT_SUBMIT: c_int = 4;
pub const OKAY_UI_SCROLL_BARS_SLIM: c_int = 0;
pub const OKAY_UI_SCROLL_BARS_PHONE: c_int = 1;

#[repr(C)]
pub struct okay_profile_info {
    pub display_name: *const c_char,
    pub bio: *const c_char,
    pub avatar_url: *const c_char,
    pub friend_code: *const c_char,
    pub status: *const c_char,
    pub favorite_game: *const c_char,
    pub location: *const c_char,
    pub accent: c_int,
}

#[repr(C)]
pub struct okay_friend_info {
    pub name: *const c_char,
    pub username: *const c_char,
    pub line: *const c_char,
    pub row: i64,
    pub pending: c_int,
    pub incoming: c_int,
    pub online: c_int,
}

#[repr(C)]
pub struct okay_invite_info {
    pub id: i64,
    pub text: *const c_char,
    pub sub: *const c_char,
    pub can_accept: c_int,
}

#[repr(C)]
pub struct okay_notification_info {
    pub key: *const c_char,
    pub title: *const c_char,
    pub body: *const c_char,
    pub read: c_int,
    pub time: i64,
}

pub type okay_http_fn = Option<
    unsafe extern "C" fn(
        user: *mut c_void,
        method: *const c_char,
        url: *const c_char,
        headers: *const c_char,
        body: *const c_char,
        reply: *mut okay_http_reply,
    ),
>;

/// Messages, forums and game servers (okay.h's social part, engine/src/CApi/Social.cpp).
#[repr(C)]
pub struct okay_chat_info {
    pub key: *const c_char,
    pub title: *const c_char,
    pub line: *const c_char,
    pub peer: *const c_char,
    pub when: i64,
    pub unread: c_int,
    pub group: c_int,
    pub members: c_int,
    pub online: c_int,
    pub pinned: c_int,
    pub muted: c_int,
    pub marked_unread: c_int,
    pub owner: c_int,
    pub archived: c_int,
}

/// okay_account_chat_status (ChatExtras.cpp).
#[repr(C)]
#[derive(Default)]
pub struct okay_chat_status {
    pub typing: c_int,
    pub receipt: c_int,
}

/// okay_account_chat_set_flag's marks.
pub const OKAY_CHAT_PINNED: c_int = 1;
pub const OKAY_CHAT_MUTED: c_int = 2;
pub const OKAY_CHAT_MARKED_UNREAD: c_int = 4;
pub const OKAY_CHAT_ARCHIVED: c_int = 8;

#[repr(C)]
pub struct okay_message_info {
    pub id: i64,
    pub sender: *const c_char,
    pub sender_id: *const c_char,
    pub body: *const c_char,
    pub when: i64,
    pub mine: c_int,
    pub edited: c_int,
    pub kind: c_int,
    pub invite_from: *const c_char,
    pub reply_to: i64,
    pub reply_sender: *const c_char,
    pub reply_body: *const c_char,
    pub reactions: *const c_char,
    pub my_reactions: *const c_char,
    pub media_url: *const c_char,
    pub media_path: *const c_char,
    pub file_name: *const c_char,
    pub file_size: *const c_char,
    pub receipt: c_int,
    pub pinned: c_int,
    pub starred: c_int,
}

/// okay_message_info::kind
pub const OKAY_MESSAGE_PARTY_INVITE: c_int = 1;
pub const OKAY_MESSAGE_IMAGE: c_int = 2;
pub const OKAY_MESSAGE_FILE: c_int = 3;

/// okay_message_info::receipt
pub const OKAY_RECEIPT_SENT: c_int = 1;
pub const OKAY_RECEIPT_DELIVERED: c_int = 2;
pub const OKAY_RECEIPT_SEEN: c_int = 3;

#[repr(C)]
pub struct okay_member_info {
    pub id: *const c_char,
    pub name: *const c_char,
    pub owner: c_int,
    pub me: c_int,
    pub last_read: i64,
}

#[repr(C)]
pub struct okay_starred_info {
    pub key: *const c_char,
    pub id: i64,
    pub when: i64,
    pub chat: *const c_char,
    pub sender: *const c_char,
    pub body: *const c_char,
}

#[repr(C)]
pub struct okay_message_edit_info {
    pub body: *const c_char,
    pub when: i64,
}

#[repr(C)]
pub struct okay_search_hit_info {
    pub key: *const c_char,
    pub id: i64,
    pub when: i64,
    pub chat: *const c_char,
    pub sender: *const c_char,
    pub body: *const c_char,
}

#[repr(C)]
pub struct okay_forum_section_info {
    pub id: i64,
    pub name: *const c_char,
    pub description: *const c_char,
    pub threads: i64,
    pub members: i64,
    pub joined: c_int,
    pub banned: c_int,
    pub role: c_int,
    pub can_moderate: c_int,
    pub latest: i64,
    pub color: c_int,
}

/// okay_forum_section_info::role
pub const OKAY_FORUM_ROLE_MODERATOR: c_int = 2;
/// okay_account_forum_threads_in: every section's threads.
pub const OKAY_FORUM_ALL_SECTIONS: i64 = -1;
/// okay_game_server_info::ping_state
pub const OKAY_PING_WAITING: c_int = 1;
pub const OKAY_PING_ANSWERED: c_int = 2;
pub const OKAY_PING_NO_ANSWER: c_int = 3;

#[repr(C)]
pub struct okay_forum_thread_info {
    pub id: i64,
    pub section: i64,
    pub title: *const c_char,
    pub author: *const c_char,
    pub body: *const c_char,
    pub when: i64,
    pub replies: c_int,
    pub pinned: c_int,
    pub locked: c_int,
    pub author_id: *const c_char,
    pub score: i64,
    pub my_vote: c_int,
    pub latest: i64,
    pub mine: c_int,
    pub edited: c_int,
    pub can_moderate: c_int,
}

#[repr(C)]
pub struct okay_forum_post_info {
    pub id: i64,
    pub author: *const c_char,
    pub body: *const c_char,
    pub when: i64,
    pub author_id: *const c_char,
    pub score: i64,
    pub my_vote: c_int,
    pub mine: c_int,
    pub edited: c_int,
    pub can_remove: c_int,
}

#[repr(C)]
pub struct okay_server_player_info {
    pub name: *const c_char,
    pub score: c_int,
    pub seconds: c_float,
}

#[repr(C)]
pub struct okay_game_server_info {
    pub name: *const c_char,
    pub game: *const c_char,
    pub map: *const c_char,
    pub region: *const c_char,
    pub address: *const c_char,
    pub join_link: *const c_char,
    pub host_id: *const c_char,
    pub players: c_int,
    pub max_players: c_int,
    pub password: c_int,
    pub dedicated: c_int,
    pub ping_ms: c_int,
    pub ping_state: c_int,
    pub favorite: c_int,
    pub last_played: i64,
    pub listed: c_int,
    pub auth: c_int,
}

#[repr(C)]
pub struct okay_template_info {
    pub title: *const c_char,
    pub blurb: *const c_char,
    pub starter: c_int,
}

#[repr(C)]
#[derive(Default)]
pub struct okay_ui_gesture {
    pub fingers: c_int,
    pub pinch: c_int,
    pub pinch_delta: c_float,
    pub center_x: c_float,
    pub center_y: c_float,
    pub double_tap: c_int,
    pub wheel: c_float,
    pub alt_held: c_int,
}

pub const OKAY_VIEW_EDITOR: c_int = 0;
pub const OKAY_VIEW_GAME: c_int = 1;
pub const OKAY_TOOL_MOVE: c_int = 0;
pub const OKAY_TOOL_ROTATE: c_int = 1;
pub const OKAY_TOOL_SIZE: c_int = 2;
pub const OKAY_VIEW_RECORD: usize = 6;
pub const OKAY_VIEW_OUTLINE: i32 = 4;
pub const OKAY_VIEW_HANDLE_X: i32 = 5;
pub const OKAY_VIEW_TIP_X: i32 = 8;
pub const OKAY_VIEW_CENTRE: i32 = 11;
pub const OKAY_VIEW_SHARP: c_int = 1;
pub const OKAY_VIEW_NEW: c_int = 2;

#[repr(C)]
pub struct okay_view_picture {
    pub pixels: *const u32,
    pub width: c_int,
    pub height: c_int,
    pub scale: c_float,
    pub flags: c_int,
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
    pub fn okay_editor_open(project_dir: *const c_char, scene: *const c_char) -> *mut okay_engine;
    pub fn okay_view_render(e: *mut okay_engine, width: c_int, height: c_int, mode: c_int) -> *const u32;
    pub fn okay_view_render_scaled(
        e: *mut okay_engine,
        width: c_int,
        height: c_int,
        scale: c_float,
        mode: c_int,
        out: *mut okay_view_picture,
    ) -> c_int;
    pub fn okay_view_quality(e: *mut okay_engine, moving_scale: c_float, settle_seconds: c_float, budget_ms: c_float) -> c_int;
    pub fn okay_view_orbit(e: *mut okay_engine, yaw_degrees: c_float, pitch_degrees: c_float) -> c_int;
    pub fn okay_view_pan(e: *mut okay_engine, dx: c_float, dy: c_float) -> c_int;
    pub fn okay_view_zoom(e: *mut okay_engine, factor: c_float) -> c_int;
    pub fn okay_view_frame_selected(e: *mut okay_engine) -> c_int;
    pub fn okay_view_pick(e: *mut okay_engine, x: c_float, y: c_float) -> c_int;
    pub fn okay_view_overlay(e: *mut okay_engine, tool: c_int, handle_px: c_float, out: *mut c_float, cap: c_int) -> c_int;
    pub fn okay_view_handle_at(e: *mut okay_engine, tool: c_int, handle_px: c_float, x: c_float, y: c_float) -> c_int;
    pub fn okay_view_drag_begin(e: *mut okay_engine, tool: c_int, axis: c_int, x: c_float, y: c_float) -> c_int;
    pub fn okay_view_drag_move(e: *mut okay_engine, x: c_float, y: c_float) -> c_int;
    pub fn okay_view_drag_end(e: *mut okay_engine, keep: c_int) -> c_int;
    pub fn okay_view_camera(e: *mut okay_engine, out: *mut c_float) -> c_int;
    pub fn okay_view_drop(e: *mut okay_engine) -> c_int;
    pub fn okay_view_save_png(e: *mut okay_engine, path: *const c_char, width: c_int, height: c_int) -> c_int;
    pub fn okay_editor_autosave_start(e: *mut okay_engine, dir: *const c_char, interval_seconds: c_float) -> c_int;
    pub fn okay_editor_autosave_tick(e: *mut okay_engine, dt: c_float) -> c_int;
    pub fn okay_editor_autosave_now(e: *mut okay_engine) -> c_int;
    pub fn okay_editor_autosave_answer(e: *mut okay_engine, restore: c_int) -> c_int;
    pub fn okay_project_template_count() -> c_int;
    pub fn okay_project_template(index: c_int, out: *mut okay_template_info) -> c_int;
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
    pub fn okay_json_number(json: *const c_char, path: *const c_char, out: *mut f64) -> c_int;
    pub fn okay_json_text(json: *const c_char, path: *const c_char) -> *mut c_char;

    pub fn okay_ui_open(title: *const c_char, width: c_int, height: c_int) -> *mut okay_ui;
    pub fn okay_ui_close(ui: *mut okay_ui);
    pub fn okay_ui_frame(ui: *mut okay_ui, draw: okay_ui_draw_fn, user: *mut c_void) -> c_int;
    pub fn okay_ui_save_png(ui: *mut okay_ui, path: *const c_char) -> c_int;
    pub fn okay_ui_set_title(ui: *mut okay_ui, title: *const c_char);
    pub fn okay_ui_panel_begin(id: *const c_char, x: c_float, y: c_float, w: c_float, h: c_float, raised: c_int) -> c_int;
    pub fn okay_ui_panel_end();
    pub fn okay_ui_layer_begin(id: *const c_char, x: c_float, y: c_float, w: c_float, h: c_float, color: u32) -> c_int;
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
    pub fn okay_ui_indent(w: c_float);
    pub fn okay_ui_unindent(w: c_float);
    pub fn okay_ui_button_sized(label: *const c_char, w: c_float, h: c_float) -> c_int;
    pub fn okay_ui_card(
        id: *const c_char,
        title: *const c_char,
        line: *const c_char,
        art: *const c_char,
        art_h: c_float,
        button: *const c_char,
    ) -> c_int;
    pub fn okay_ui_tab_bar(labels: *const *const c_char, count: c_int, selected: c_int) -> c_int;
    pub fn okay_ui_next_width(w: c_float);
    pub fn okay_ui_input(label: *const c_char, hint: *const c_char, buf: *mut c_char, cap: c_int, flags: c_int) -> c_int;
    pub fn okay_ui_row(label: *const c_char, selected: c_int, indent: c_float, h: c_float) -> c_int;
    pub fn okay_ui_checkbox(label: *const c_char, value: *mut c_int) -> c_int;
    pub fn okay_ui_color(which: c_int) -> u32;
    pub fn okay_ui_cursor(x: *mut c_float, y: *mut c_float);
    pub fn okay_ui_set_cursor(x: c_float, y: c_float);
    pub fn okay_ui_avail(w: *mut c_float, h: *mut c_float);
    pub fn okay_ui_reserve(w: c_float, h: c_float);
    pub fn okay_ui_hit(id: *const c_char, x: c_float, y: c_float, w: c_float, h: c_float) -> c_int;
    pub fn okay_ui_rect(x: c_float, y: c_float, w: c_float, h: c_float, color: u32, radius: c_float, thickness: c_float);
    pub fn okay_ui_gradient(x: c_float, y: c_float, w: c_float, h: c_float, top: u32, bottom: u32);
    pub fn okay_ui_circle(cx: c_float, cy: c_float, r: c_float, color: u32, thickness: c_float);
    pub fn okay_ui_line(x0: c_float, y0: c_float, x1: c_float, y1: c_float, color: u32, thickness: c_float);
    pub fn okay_ui_draw_text(x: c_float, y: c_float, text: *const c_char, color: u32, size: c_float);
    pub fn okay_ui_measure(text: *const c_char, size: c_float, w: *mut c_float, h: *mut c_float);
    pub fn okay_ui_font_size() -> c_float;
    pub fn okay_ui_icon(icon: c_int, cx: c_float, cy: c_float, size: c_float, color: u32);
    pub fn okay_ui_mark(cx: c_float, cy: c_float, size: c_float);
    pub fn okay_ui_cover(art: *const c_char, title: *const c_char, x: c_float, y: c_float, w: c_float, h: c_float, radius: c_float);
    #[allow(clippy::too_many_arguments)]
    pub fn okay_ui_image(
        key: *const c_char,
        rgba: *const c_void,
        width: c_int,
        height: c_int,
        version: u32,
        x: c_float,
        y: c_float,
        w: c_float,
        h: c_float,
        radius: c_float,
    ) -> c_int;
    pub fn okay_ui_gesture_read(out: *mut okay_ui_gesture);
    pub fn okay_ui_clip_push(x: c_float, y: c_float, w: c_float, h: c_float);
    pub fn okay_ui_clip_pop();
    pub fn okay_ui_time() -> f64;
    pub fn okay_ui_pixel_scale() -> c_float;
    pub fn okay_ui_pointer(x: *mut c_float, y: *mut c_float) -> c_int;
    pub fn okay_ui_scroll_y() -> c_float;
    pub fn okay_ui_set_scroll_y(y: c_float);
    pub fn okay_ui_back_pressed() -> c_int;
    pub fn okay_ui_safe_area(left: *mut c_float, top: *mut c_float, right: *mut c_float, bottom: *mut c_float);
    pub fn okay_ui_set_safe_area(left: c_float, top: c_float, right: c_float, bottom: c_float);
    pub fn okay_ui_keyboard_inset() -> c_float;
    pub fn okay_ui_set_keyboard_inset(bottom: c_float);
    pub fn okay_ui_touch_pull(distance: *mut c_float, held: *mut c_int, released: *mut c_int);
    pub fn okay_ui_set_scroll_bars(style: c_int);
    pub fn okay_ui_scroll_bars() -> c_int;
    pub fn okay_ui_focus_next_input();
    pub fn okay_ui_haptic(kind: c_int) -> c_int;
    pub fn okay_ui_image_size(path: *const c_char, w: *mut c_int, h: *mut c_int) -> c_int;
    pub fn okay_ui_emoji(key: *const c_char, cx: f32, cy: f32, size: f32);
    pub fn okay_ui_copy_text(text: *const c_char);
    pub fn okay_ui_open_url(url: *const c_char) -> c_int;
    pub fn okay_ui_share_text(text: *const c_char, subject: *const c_char) -> c_int;
    pub fn okay_ui_pick_photo() -> c_int;
    pub fn okay_ui_picked_photo(ready: *mut c_int) -> *const c_char;
    pub fn okay_ui_write_app_icon_png(path: *const c_char, width: c_int, height: c_int, icon: c_int) -> c_int;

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
    pub fn okay_launcher_create_project(l: *mut okay_launcher, name: *const c_char, template_title: *const c_char) -> *mut c_char;
    pub fn okay_launcher_rename_project(l: *mut okay_launcher, index: c_int, name: *const c_char) -> *mut c_char;
    pub fn okay_launcher_duplicate_project(l: *mut okay_launcher, index: c_int) -> *mut c_char;
    pub fn okay_launcher_delete_project(l: *mut okay_launcher, index: c_int) -> c_int;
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
    pub fn okay_launcher_download_size(l: *mut okay_launcher, index: c_int, received: *mut i64, total: *mut i64) -> c_int;
    pub fn okay_launcher_download_cancel(l: *mut okay_launcher, id: c_int) -> c_int;
    pub fn okay_launcher_download_pump(l: *mut okay_launcher);
    pub fn okay_launcher_hold_instance(l: *mut okay_launcher) -> c_int;
    pub fn okay_launcher_ask_show(l: *mut okay_launcher) -> c_int;

    pub fn okay_account_open(data_dir: *const c_char, config_dir: *const c_char) -> *mut okay_account;
    pub fn okay_account_close(a: *mut okay_account);
    pub fn okay_account_message(a: *mut okay_account) -> *const c_char;
    pub fn okay_account_online(a: *mut okay_account) -> c_int;
    pub fn okay_account_signed_in(a: *mut okay_account) -> c_int;
    pub fn okay_account_username(a: *mut okay_account) -> *const c_char;
    pub fn okay_account_sign_in(a: *mut okay_account, email: *const c_char, password: *const c_char) -> c_int;
    pub fn okay_account_sign_out(a: *mut okay_account) -> c_int;
    pub fn okay_account_sign_up(a: *mut okay_account, email: *const c_char, password: *const c_char, username: *const c_char) -> c_int;
    pub fn okay_account_request_password_reset(a: *mut okay_account, email: *const c_char) -> c_int;
    pub fn okay_account_reset_password(
        a: *mut okay_account,
        email: *const c_char,
        code: *const c_char,
        new_password: *const c_char,
    ) -> c_int;
    pub fn okay_account_keep_alive(a: *mut okay_account) -> c_int;
    pub fn okay_account_profile(a: *mut okay_account, out: *mut okay_profile_info) -> c_int;
    pub fn okay_account_set_profile(a: *mut okay_account, changes: *const okay_profile_info) -> c_int;
    pub fn okay_account_friends_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_friend_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_friend(a: *mut okay_account, index: c_int, out: *mut okay_friend_info) -> c_int;
    pub fn okay_account_friend_accept(a: *mut okay_account, row: i64) -> c_int;
    pub fn okay_account_friend_decline(a: *mut okay_account, row: i64) -> c_int;
    pub fn okay_account_friend_request(a: *mut okay_account, who: *const c_char) -> c_int;
    pub fn okay_account_invites_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_invite_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_invite(a: *mut okay_account, index: c_int, out: *mut okay_invite_info) -> c_int;
    pub fn okay_account_invite_respond(a: *mut okay_account, id: i64, accept: c_int) -> c_int;
    pub fn okay_account_notifications_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_notification_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_notification(a: *mut okay_account, index: c_int, out: *mut okay_notification_info) -> c_int;
    pub fn okay_account_notification_read(a: *mut okay_account, key: *const c_char) -> c_int;
    pub fn okay_account_notification_clear(a: *mut okay_account, key: *const c_char) -> c_int;
    pub fn okay_account_delete_ready(a: *mut okay_account, typed: *const c_char, password: *const c_char, understood: c_int) -> c_int;
    pub fn okay_account_delete(a: *mut okay_account, typed: *const c_char, password: *const c_char, understood: c_int) -> c_int;
    pub fn okay_account_set_http(a: *mut okay_account, f: okay_http_fn, user: *mut c_void) -> c_int;
    pub fn okay_launcher_join(l: *mut okay_launcher, link: *const c_char) -> c_int;

    pub fn okay_account_chats_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat(a: *mut okay_account, index: c_int, out: *mut okay_chat_info) -> c_int;
    pub fn okay_account_chat_unread(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_open(a: *mut okay_account, key: *const c_char) -> c_int;
    pub fn okay_account_chat_current(a: *mut okay_account) -> *const c_char;
    pub fn okay_account_chat_message_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_message(a: *mut okay_account, index: c_int, out: *mut okay_message_info) -> c_int;
    pub fn okay_account_chat_send(a: *mut okay_account, key: *const c_char, body: *const c_char) -> c_int;
    pub fn okay_account_chat_start(a: *mut okay_account, friend_row: i64) -> c_int;
    pub fn okay_account_group_create(a: *mut okay_account, title: *const c_char, friend_rows: *const i64, count: c_int) -> c_int;
    pub fn okay_account_chat_set_flag(a: *mut okay_account, key: *const c_char, flag: c_int, on: c_int) -> c_int;
    pub fn okay_account_chat_reply(a: *mut okay_account, key: *const c_char, body: *const c_char, reply_to: i64) -> c_int;
    pub fn okay_account_chat_edit(a: *mut okay_account, id: i64, body: *const c_char) -> c_int;
    pub fn okay_account_chat_delete(a: *mut okay_account, id: i64) -> c_int;
    pub fn okay_account_chat_react(a: *mut okay_account, id: i64, emoji: *const c_char, on: c_int) -> c_int;
    pub fn okay_account_chat_older(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_has_older(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_poll(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_typing(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_peer_typing(a: *mut okay_account) -> c_int;
    pub fn okay_account_chat_send_file(a: *mut okay_account, key: *const c_char, path: *const c_char) -> c_int;
    pub fn okay_account_chat_pin(a: *mut okay_account, id: i64, on: c_int) -> c_int;
    pub fn okay_account_chat_star(a: *mut okay_account, id: i64, on: c_int) -> c_int;
    pub fn okay_account_starred_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_starred(a: *mut okay_account, index: c_int, out: *mut okay_starred_info) -> c_int;
    pub fn okay_account_chat_edit_history(a: *mut okay_account, id: i64) -> c_int;
    pub fn okay_account_chat_edit_version(a: *mut okay_account, index: c_int, out: *mut okay_message_edit_info) -> c_int;
    pub fn okay_account_chat_search(a: *mut okay_account, query: *const c_char) -> c_int;
    pub fn okay_account_chat_search_hit(a: *mut okay_account, index: c_int, out: *mut okay_search_hit_info) -> c_int;
    pub fn okay_account_chat_forward(a: *mut okay_account, id: i64, to_key: *const c_char) -> c_int;
    pub fn okay_account_chat_last(a: *mut okay_account, key: *const c_char, id: *mut i64, when: *mut i64, mine: *mut c_int) -> c_int;
    pub fn okay_account_chat_status(a: *mut okay_account, peer_id: *const c_char, last_id: i64, last_when: i64, out: *mut okay_chat_status) -> c_int;
    pub fn okay_account_voice_fetch(a: *mut okay_account, url: *const c_char, path_out: *mut c_char, cap: c_int) -> c_int;
    pub fn okay_voice_play(path: *const c_char) -> c_int;
    pub fn okay_voice_pause(paused: c_int) -> c_int;
    pub fn okay_voice_stop();
    pub fn okay_utc_offset_seconds() -> c_int;
    pub fn okay_voice_state(path: *const c_char, position: *mut f32) -> c_int;
    pub fn okay_account_group_members_refresh(a: *mut okay_account, key: *const c_char) -> c_int;
    pub fn okay_account_group_member_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_group_member(a: *mut okay_account, index: c_int, out: *mut okay_member_info) -> c_int;
    pub fn okay_account_group_rename(a: *mut okay_account, key: *const c_char, title: *const c_char) -> c_int;
    pub fn okay_account_group_add(a: *mut okay_account, key: *const c_char, friend_row: i64) -> c_int;
    pub fn okay_account_group_remove(a: *mut okay_account, key: *const c_char, member_id: *const c_char) -> c_int;
    pub fn okay_account_group_leave(a: *mut okay_account, key: *const c_char) -> c_int;
    pub fn okay_report_reason_count() -> c_int;
    pub fn okay_report_reason_key(index: c_int) -> *const c_char;
    pub fn okay_report_reason_label(index: c_int) -> *const c_char;
    pub fn okay_account_report(
        a: *mut okay_account,
        kind: *const c_char,
        id: *const c_char,
        reason: *const c_char,
        note: *const c_char,
    ) -> c_int;
    pub fn okay_account_block(a: *mut okay_account, account_id: *const c_char, name: *const c_char) -> c_int;
    pub fn okay_account_unblock(a: *mut okay_account, account_id: *const c_char) -> c_int;
    pub fn okay_account_is_blocked(a: *mut okay_account, account_id: *const c_char) -> c_int;
    pub fn okay_account_forums_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_forum_section_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_forum_section(a: *mut okay_account, index: c_int, out: *mut okay_forum_section_info) -> c_int;
    pub fn okay_account_forum_threads_in(a: *mut okay_account, section: i64) -> c_int;
    pub fn okay_account_forum_thread(a: *mut okay_account, index: c_int, out: *mut okay_forum_thread_info) -> c_int;
    pub fn okay_account_forum_posts_refresh(a: *mut okay_account, thread: i64) -> c_int;
    pub fn okay_account_forum_post_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_forum_post(a: *mut okay_account, index: c_int, out: *mut okay_forum_post_info) -> c_int;
    pub fn okay_account_forum_start_thread(a: *mut okay_account, section: i64, title: *const c_char, body: *const c_char) -> c_int;
    pub fn okay_account_forum_reply(a: *mut okay_account, thread: i64, body: *const c_char) -> c_int;
    pub fn okay_account_forum_thread_get(a: *mut okay_account, thread: i64, out: *mut okay_forum_thread_info) -> c_int;
    pub fn okay_account_forum_vote(a: *mut okay_account, thread: i64, post: i64, value: c_int) -> c_int;
    pub fn okay_account_forum_join(a: *mut okay_account, section: i64, join: c_int) -> c_int;
    pub fn okay_account_forum_edit_thread(a: *mut okay_account, thread: i64, title: *const c_char, body: *const c_char) -> c_int;
    pub fn okay_account_forum_edit_post(a: *mut okay_account, post: i64, body: *const c_char) -> c_int;
    pub fn okay_account_forum_remove_thread(a: *mut okay_account, thread: i64) -> c_int;
    pub fn okay_account_forum_remove_post(a: *mut okay_account, post: i64) -> c_int;
    pub fn okay_account_forum_pin(a: *mut okay_account, thread: i64, on: c_int) -> c_int;
    pub fn okay_account_forum_lock(a: *mut okay_account, thread: i64, on: c_int) -> c_int;
    pub fn okay_account_servers_refresh(a: *mut okay_account, game: *const c_char) -> c_int;
    pub fn okay_account_server_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_server(a: *mut okay_account, index: c_int, out: *mut okay_game_server_info) -> c_int;
    pub fn okay_account_servers_ping(a: *mut okay_account) -> c_int;
    pub fn okay_account_servers_ping_poll(a: *mut okay_account) -> c_int;
    pub fn okay_account_server_favorite(a: *mut okay_account, index: c_int, on: c_int) -> c_int;
    pub fn okay_account_server_remember(a: *mut okay_account, index: c_int) -> c_int;
    pub fn okay_account_server_players(a: *mut okay_account, index: c_int) -> c_int;
    pub fn okay_account_server_players_poll(a: *mut okay_account) -> c_int;
    pub fn okay_account_server_players_state(a: *mut okay_account) -> c_int;
    pub fn okay_account_server_player_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_server_player(a: *mut okay_account, index: c_int, out: *mut okay_server_player_info) -> c_int;
    pub fn okay_http_reply_set(reply: *mut okay_http_reply, status: c_int, body: *const c_char, len: usize);
    pub fn okay_http_request_body_size(reply: *const okay_http_reply) -> usize;
}

// ---- the Marketplace and the Community showcase (okay.h okay_market_*, okay_account_market_*) ----

#[repr(C)]
pub struct okay_market_item_info {
    pub id: i64,
    pub title: *const c_char,
    pub author: *const c_char,
    pub author_id: *const c_char,
    pub description: *const c_char,
    pub kind: *const c_char,
    pub kind_index: c_int,
    pub file_name: *const c_char,
    pub status: *const c_char,
    pub review_note: *const c_char,
    pub downloads: i64,
    pub created: i64,
    pub rating: c_float,
    pub rating_count: c_int,
    pub featured: c_int,
    pub mine: c_int,
    pub saved: c_int,
    pub got: c_int,
    pub can_get: c_int,
    pub get_note: *const c_char,
}

#[repr(C)]
pub struct okay_creator_info {
    pub name: *const c_char,
    pub downloads: i64,
    pub creations: c_int,
}

#[repr(C)]
pub struct okay_market_review_info {
    pub reviewer: *const c_char,
    pub rating: c_int,
    pub body: *const c_char,
    pub when: i64,
    pub mine: c_int,
}

extern "C" {
    pub fn okay_market_kind_count() -> c_int;
    pub fn okay_market_kind_key(index: c_int) -> *const c_char;
    pub fn okay_market_kind_label(index: c_int) -> *const c_char;
    pub fn okay_market_kind_plural(index: c_int) -> *const c_char;
    pub fn okay_account_market_refresh(a: *mut okay_account) -> c_int;
    pub fn okay_account_market_loaded(a: *mut okay_account) -> c_int;
    pub fn okay_account_market_set_platform(a: *mut okay_account, platform: *const c_char) -> c_int;
    pub fn okay_account_market_query(
        a: *mut okay_account,
        view: c_int,
        kind: c_int,
        min_rating: c_float,
        search: *const c_char,
        sort: c_int,
    ) -> c_int;
    pub fn okay_account_market_showcase(a: *mut okay_account, view: c_int) -> c_int;
    pub fn okay_account_market_by(a: *mut okay_account, author_id: *const c_char, author: *const c_char) -> c_int;
    pub fn okay_account_market_item(a: *mut okay_account, index: c_int, out: *mut okay_market_item_info) -> c_int;
    pub fn okay_account_market_find(a: *mut okay_account, id: i64, out: *mut okay_market_item_info) -> c_int;
    pub fn okay_account_market_kind_total(a: *mut okay_account, kind: c_int) -> c_int;
    pub fn okay_account_market_save(a: *mut okay_account, id: i64, on: c_int) -> c_int;
    pub fn okay_account_market_get(a: *mut okay_account, id: i64) -> c_int;
    pub fn okay_account_market_got_path(a: *mut okay_account) -> *const c_char;
    pub fn okay_account_market_remove(a: *mut okay_account, id: i64) -> c_int;
    pub fn okay_account_market_publish(
        a: *mut okay_account,
        title: *const c_char,
        description: *const c_char,
        kind: *const c_char,
        file: *const c_char,
    ) -> c_int;
    pub fn okay_account_market_publish_game(
        a: *mut okay_account,
        title: *const c_char,
        description: *const c_char,
        file: *const c_char,
        platforms: *const c_char,
        package_kind: *const c_char,
    ) -> c_int;
    pub fn okay_account_market_creators(a: *mut okay_account, max: c_int) -> c_int;
    pub fn okay_account_market_creator(a: *mut okay_account, index: c_int, out: *mut okay_creator_info) -> c_int;
    pub fn okay_account_market_reviews_refresh(a: *mut okay_account, id: i64) -> c_int;
    pub fn okay_account_market_review_count(a: *mut okay_account) -> c_int;
    pub fn okay_account_market_review(a: *mut okay_account, index: c_int, out: *mut okay_market_review_info) -> c_int;
    pub fn okay_account_market_review_send(a: *mut okay_account, id: i64, stars: c_int, body: *const c_char) -> c_int;
    pub fn okay_account_market_review_delete(a: *mut okay_account, id: i64) -> c_int;
}

// ---- 2D in the touch editor (okay.h "2D in the touch editor", engine/src/CApi/Editor2D.cpp) ----
pub const OKAY_ORDER_BACK: c_int = 0;
pub const OKAY_ORDER_BACKWARD: c_int = 1;
pub const OKAY_ORDER_FORWARD: c_int = 2;
pub const OKAY_ORDER_FRONT: c_int = 3;
pub const OKAY_MAKE_SOLID: c_int = 1;
pub const OKAY_MAKE_FALL: c_int = 2;
pub const OKAY_MAKE_NOT_SOLID: c_int = 3;
pub const OKAY_MAKE_STILL: c_int = 4;
pub const OKAY_LAYER_HIDDEN: c_int = 1;
pub const OKAY_LAYER_LOCKED: c_int = 2;
pub const OKAY_LAYER_TILE_MAPS: c_int = 1000000;

extern "C" {
    pub fn okay_picture_size(path: *const c_char, w: *mut c_int, h: *mut c_int) -> c_int;
    pub fn okay_picture_write_png(path: *const c_char, width: c_int, height: c_int, rgba: *const u8) -> c_int;
    pub fn okay_sprite_add_picture(e: *mut okay_engine, picture: *const c_char) -> c_int;
    pub fn okay_sprite_set_picture(e: *mut okay_engine, object: *const c_char, picture: *const c_char) -> c_int;
    pub fn okay_sprite_order(e: *mut okay_engine, object: *const c_char, how: c_int) -> c_int;
    pub fn okay_sprite_make(e: *mut okay_engine, object: *const c_char, what: c_int) -> c_int;
    pub fn okay_sprite_animate(
        e: *mut okay_engine,
        object: *const c_char,
        columns: c_int,
        rows: c_int,
        count: c_int,
        fps: c_float,
        looped: c_int,
    ) -> c_int;
    pub fn okay_view_preview(e: *mut okay_engine, seconds: c_float) -> c_int;
    pub fn okay_view_layer(e: *mut okay_engine, layer: c_int, flags: c_int) -> c_int;
    pub fn okay_tilemap_add(e: *mut okay_engine, tileset: *const c_char, columns: c_int, rows: c_int, width: c_int, height: c_int)
        -> c_int;
    pub fn okay_tilemap_info(e: *mut okay_engine, object: *const c_char, out: *mut c_int, tile_size: *mut c_float) -> c_int;
    pub fn okay_tilemap_tiles(e: *mut okay_engine, object: *const c_char, out: *mut c_int, cap: c_int) -> c_int;
    pub fn okay_tilemap_cell_at(e: *mut okay_engine, object: *const c_char, x: c_float, y: c_float, out: *mut c_int) -> c_int;
    pub fn okay_tilemap_cell_quad(
        e: *mut okay_engine,
        object: *const c_char,
        x0: c_int,
        y0: c_int,
        x1: c_int,
        y1: c_int,
        out: *mut c_float,
    ) -> c_int;
    pub fn okay_tilemap_paint_begin(e: *mut okay_engine, object: *const c_char) -> c_int;
    pub fn okay_tilemap_paint(e: *mut okay_engine, cells: *const c_int, count: c_int) -> c_int;
    pub fn okay_tilemap_paint_end(e: *mut okay_engine, keep: c_int) -> c_int;
    pub fn okay_tilemap_resize(e: *mut okay_engine, object: *const c_char, width: c_int, height: c_int) -> c_int;
    pub fn okay_tilemap_grow(e: *mut okay_engine, object: *const c_char, left: c_int, down: c_int, right: c_int, up: c_int) -> c_int;
    pub fn okay_tilemap_list(e: *mut okay_engine, out: *mut c_char, cap: c_int) -> c_int;
    pub fn okay_tilemap_order(e: *mut okay_engine, object: *const c_char, dir: c_int) -> c_int;
    pub fn okay_tilemap_hidden(e: *mut okay_engine, object: *const c_char, hidden: c_int) -> c_int;
    pub fn okay_sprite_clips(e: *mut okay_engine, object: *const c_char, out: *mut c_char, cap: c_int) -> c_int;
    pub fn okay_sprite_set_clips(e: *mut okay_engine, object: *const c_char, text: *const c_char) -> c_int;
    pub fn okay_camera2d_bounds(e: *mut okay_engine, on: c_int) -> c_int;
}
