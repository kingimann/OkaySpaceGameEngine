/* Engine C interface: the engine, its Automation commands, OkayUI and the launcher's data, as plain C, so programs in other
 * languages run ON the engine (the Rust library in rust/ is the first user). One header, one library (okay_c,
 * engine/src/CApi/CMakeLists.txt). Every call goes to existing engine, OkayUI and launcher code; nothing here is a second copy
 * of it (rules 19c / 19d). docs/feature_map/41-build-tools-infra.md 41.17.
 *
 * Rules of the interface (written from the C standard, ISO/IEC 9899:2011, and the platform C calling convention):
 *   - Opaque handles (okay_engine, okay_ui, okay_launcher) made by *_create / *_open and freed by *_destroy / *_close.
 *   - Plain C types only: int, float, double, uint64_t, const char* (UTF-8, NUL-terminated).
 *   - No C++ exception ever leaves a call: a failure returns OKAY_ERR_* (or 0 / NULL) and okay_last_error() says why in
 *     plain words.
 *   - Strings a call returns as `char*` are the caller's: free them with okay_string_free. Strings in an info struct
 *     (okay_game_info, ...) belong to the handle and stay valid until its next refresh or close: copy them.
 *   - One thread: call everything from the thread that made the handle (the engine and OkayUI are main-thread APIs).
 * Our own code. */
#ifndef OKAY_CAPI_OKAY_H
#define OKAY_CAPI_OKAY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- results, errors, strings ------------------------------------------------------------------------------------- */

enum {
    OKAY_OK = 0,
    OKAY_ERR = 1,           /* failed; okay_last_error() says why */
    OKAY_ERR_NOT_FOUND = 2, /* no such object, game, project, version or command */
    OKAY_ERR_ARGUMENT = 3,  /* a null handle, a bad index or a malformed argument */
    OKAY_ERR_REFUSED = 4    /* the launcher's rules said no (not an exported game, anti-cheat) */
};

/* The interface's version: bumped when a call changes. */
#define OKAY_CAPI_VERSION 2
int okay_capi_version(void);
/* Why the last failing call failed ("" when nothing failed yet). Valid until the next call. */
const char* okay_last_error(void);
/* Free a string a call returned as char*. NULL is ignored. */
void okay_string_free(char* s);

/* ---- the engine: a scene that runs, in a window or headless -------------------------------------------------------- */

typedef struct okay_engine okay_engine;

typedef struct okay_engine_desc {
    const char* title; /* the window's title (NULL = "OkaySpace") */
    int width, height; /* the window (and the picture okay_engine_step draws) in pixels; <= 0 = 960 x 600 */
    int headless;      /* 1 = no window: the scene runs and okay_engine_capture_png still draws it */
} okay_engine_desc;

okay_engine* okay_engine_create(const okay_engine_desc* desc);
void okay_engine_destroy(okay_engine* e);

/* Replace the scene with a .okayscene file (SceneSerializer::LoadFromFile) and start it; a scene with no camera gets one
 * (EnsureSceneCamera, as the player does). On failure the scene is left empty. */
int okay_engine_load_scene(okay_engine* e, const char* path);
/* Replace the scene with an empty one called `name`. */
int okay_engine_empty_scene(okay_engine* e, const char* name);

/* The editor's state with no window, as `okay mcp --headless` opens it: the project in `project_dir` (NULL = none) and
 * `scene` (a .okayscene file, absolute or inside the project; NULL = the project's own scene, else an empty scene).
 * okay_automation_run on it runs the editor's commands too (object.create / delete, undo.undo / redo, scene.save,
 * prefab.*, vs.*...), each edit one step of the editor's undo history. Steps read input and draw; they do not play the
 * scene (play.start does). Free it with okay_engine_destroy. */
okay_engine* okay_editor_open(const char* project_dir, const char* scene);

/* Objects, transforms and components are read and changed through Automation commands (okay_automation_run below):
 * scene.hierarchy, scene.find, transform.get / transform.set, component.get / component.set / component.add, ... An object
 * is named by its id (the "id" those commands answer), its path ("Parent/Child") or its name. There is no second copy of
 * them here (rule 19d). */

/* Input, as the game sees it this frame (okay::Input). Keys by name: "w", "space", "escape", "up", "shift", "f1"...
 * (Input::KeyFromName). Buttons: 0 left, 1 right, 2 middle. */
int okay_key_held(okay_engine* e, const char* key);
int okay_key_pressed(okay_engine* e, const char* key);  /* first frame down */
int okay_key_released(okay_engine* e, const char* key); /* first frame up */
int okay_mouse_position(okay_engine* e, float* x, float* y);
int okay_mouse_button(okay_engine* e, int button);
/* Headless (or a test): the keys held for the next step, as names separated by spaces ("w shift"). In a window the real
 * keyboard is read instead; this is ignored there. */
int okay_input_set_keys(okay_engine* e, const char* keys);

/* One frame: the window's events and input, the game loop's step (GameLoop: Time, fixed steps, Scene::Update) and, in a
 * window, the scene drawn and shown. `dt` is the real frame time in seconds (<= 0 = measured). Returns 1 while running,
 * 0 once the window closed or the game asked to quit, or an OKAY_ERR_* value below 0 negated (-OKAY_ERR...). */
int okay_engine_step(okay_engine* e, float dt);
/* Run until quit: each frame calls `frame(e, dt, user)` before the step; it returns 0 to stop. `max_frames` > 0 stops after
 * that many. Returns the frames run, or -1 on an error. */
typedef int (*okay_frame_fn)(okay_engine* e, float dt, void* user);
int okay_engine_run(okay_engine* e, okay_frame_fn frame, void* user, int max_frames);
void okay_engine_quit(okay_engine* e);
/* Draw the scene from its camera with the software renderer (okay::testing::RenderSceneToImage) and write a PNG. */
int okay_engine_capture_png(okay_engine* e, const char* path, int width, int height);

/* ---- Automation: the engine's (and, in round 2, the editor's) commands by name ------------------------------------- */

/* Run an Automation command (okay::automation::Registry::Run, the same table MCP and `okay automation` use) on the
 * engine's scene: with okay_engine_create the engine's commands (scene.*, transform.*, component.*, material.*, terrain.*,
 * light.bake...), with okay_editor_open the editor's as well. `args_json` is a JSON object or NULL. Returns the result as JSON text, always an object:
 * {"ok":true,"data":{...}} or {"ok":false,"error":{"code":"...","message":"..."}}; free it with okay_string_free.
 * NULL only when the arguments are not JSON or the handle is null (okay_last_error says so). */
char* okay_automation_run(okay_engine* e, const char* command, const char* args_json);
/* The commands this program knows, as a JSON array of names (`prefix` "scene." keeps those that start with it; NULL = all). */
char* okay_automation_list(const char* prefix);

/* Read one value out of JSON text (an answer of okay_automation_run) with the engine's own JSON reader, so a caller needs
 * no JSON parser of its own. `path` is keys and array indexes joined by '.' ("data.position.x", "data.objects.0.id").
 * okay_json_number: OKAY_OK with the number (true is 1, false 0), OKAY_ERR_NOT_FOUND when the path is not there or not a
 * number or boolean, OKAY_ERR_ARGUMENT when the text is not JSON. okay_json_text: a string's text, or any other value as
 * compact JSON; NULL when the path is not there (free it with okay_string_free). */
int okay_json_number(const char* json, const char* path, double* out);
char* okay_json_text(const char* json, const char* path);

/* ---- OkayUI: a window drawn by our own UI toolkit -------------------------------------------------------------------- */

typedef struct okay_ui okay_ui;
/* Open a window with OkayUI over it (the okay::platform backend and the program painter, as the Script Editor program
 * opens its window: shared/OkayUIFrameLoop.hpp). NULL when there is no display. */
okay_ui* okay_ui_open(const char* title, int width, int height);
void okay_ui_close(okay_ui* ui);
/* One frame: events in, `draw(ui, width, height, user)` makes the OkayUI calls below, then the frame is drawn and shown.
 * Returns 1 while the window is open, 0 once it was closed. */
typedef void (*okay_ui_draw_fn)(okay_ui* ui, float width, float height, void* user);
int okay_ui_frame(okay_ui* ui, okay_ui_draw_fn draw, void* user);
/* The last frame's pixels as a PNG (Painter::ReadPixels, our own PNG writer). */
int okay_ui_save_png(okay_ui* ui, const char* path);
void okay_ui_set_title(okay_ui* ui, const char* title);

/* The calls a draw function makes (OkayUI's own names; text is UTF-8). A panel is a bare window filled with the design's
 * colour; okay_ui_panel_end must follow every okay_ui_panel_begin, whatever it returned. */
int okay_ui_panel_begin(const char* id, float x, float y, float w, float h, int raised);
void okay_ui_panel_end(void);
void okay_ui_text(const char* text);
void okay_ui_text_dim(const char* text);
void okay_ui_text_wrapped(const char* text);
void okay_ui_heading(const char* text); /* the text, bigger */
int okay_ui_button(const char* label);  /* 1 when clicked */
int okay_ui_selectable(const char* label, int selected);
void okay_ui_same_line(void);
void okay_ui_separator(void);
void okay_ui_spacing(float h);
void okay_ui_push_id(int id);
void okay_ui_pop_id(void);
/* A scrolling area w x h (w 0 = the panel's width, h 0 = the rest of the panel); okay_ui_child_end must follow. */
int okay_ui_child_begin(const char* id, float w, float h);
void okay_ui_child_end(void);
void okay_ui_indent(float w);   /* move the left edge right (a side margin); okay_ui_unindent puts it back */
void okay_ui_unindent(float w);
/* A button `w` x `h` (w < 0 = the whole width, 0 = fit the label). For touch, h >= 44. */
int okay_ui_button_sized(const char* label, float w, float h);
/* A card the width of the column: a picture `art_h` high (art = a game's scene path: its cover, else the launcher's no-cover
 * art in the game's colour; NULL = none), the title (wrapped), a small dimmed line (NULL = none) and a full-width button 48 px
 * high (NULL = none). Returns 1 when the button was pressed. `id` keeps cards apart. */
int okay_ui_card(const char* id, const char* title, const char* line, const char* art, float art_h, const char* button);
/* A row of `count` tabs across the column, 56 px high, the `selected` one marked. Returns the tab pressed, or -1. */
int okay_ui_tab_bar(const char* const* labels, int count, int selected);
/* A text box the width of the column (OkayUI::InputTextWithHint) editing the caller's buffer `buf` (capacity `cap` bytes, always
 * NUL-terminated), with `hint` shown dimmed while it is empty and `label` (hidden; "##name" keeps boxes apart) as its id.
 * OKAY_UI_INPUT_PASSWORD shows one dot per byte. Returns 1 on a frame the text changed. */
#define OKAY_UI_INPUT_PASSWORD 1
int okay_ui_input(const char* label, const char* hint, char* buf, int cap, int flags);
/* A row that can be selected, the width of the column and `h` high (for touch, h >= 44), its text moved `indent` px right
 * (a tree's depth). Returns 1 when it was pressed. */
int okay_ui_row(const char* label, int selected, float indent, float h);
/* A tick box; `*value` is 0 or 1 and changes when it is pressed. Returns 1 on that frame. */
int okay_ui_checkbox(const char* label, int* value);

/* ---- the launcher's data: the same files and rules as the OkaySpace launcher and OkayConsole ------------------------- */

typedef struct okay_launcher okay_launcher;

/* Open the launcher's data folder (launcher.cfg, news.cfg, Projects/, Versions/, downloads/, the account session).
 * `data_dir` NULL = the folder the launcher and OkayConsole share, found from this program's folder
 * (okaylink::SharedDataFolder). Reads everything once (okay_launcher_refresh). */
okay_launcher* okay_launcher_open(const char* data_dir);
void okay_launcher_close(okay_launcher* l);
const char* okay_launcher_data_dir(okay_launcher* l);
/* Read the library, projects, installed versions, news, the sign-in and the download queue again. */
int okay_launcher_refresh(okay_launcher* l);
/* What the last action said in plain words (a refusal, an anti-cheat warning, a Verify files summary), "" for nothing. */
const char* okay_launcher_message(okay_launcher* l);

/* The games library (okaygames::FindScenes / FindWebGames / CollectLibrary, the launcher's own list). */
typedef struct okay_game_info {
    const char* title;
    const char* path;     /* the scene (or the web game's page) */
    int web;              /* 1 = a web game */
    int installed;        /* 1 = from the community folder */
    int favorite;
    int plays;
    int64_t last_played;  /* unix seconds, 0 = never */
    int64_t seconds;      /* play time */
} okay_game_info;
int okay_launcher_game_count(okay_launcher* l);
int okay_launcher_game(okay_launcher* l, int index, okay_game_info* out);
/* Play it as the launcher does: okaygames::CheckGameLaunch (only exported games; anti-cheat as Settings > Behavior has it),
 * the player started on its own (okaycli::Child::StartDetached), and the play recorded in launcher.cfg
 * (okaygames::RecordPlayInFile). OKAY_ERR_REFUSED with the reason in okay_launcher_message when the rules say no. */
int okay_launcher_play(okay_launcher* l, int index);

/* Projects (okayproj::ScanProjects over the projects folder, launcher.cfg's projects_dir or <data>/Projects). */
typedef struct okay_project_info {
    const char* name;
    const char* scene;
    const char* version; /* the editor version the project was saved with ("" = not recorded) */
    const char* dir;     /* the project's folder (okayproj::SceneRoot: what okay_editor_open takes). Since version 2 */
} okay_project_info;
int okay_launcher_project_count(okay_launcher* l);
int okay_launcher_project(okay_launcher* l, int index, okay_project_info* out);
/* Open it in the editor beside the launcher (--launcher <pid> --open <scene>, as the launcher starts it). */
int okay_launcher_open_project(okay_launcher* l, int index);

/* Installed editor versions (okayversions::ListInstalled) and Verify files (okayverify: the install's own record checked
 * file by file, okayverify::ScanSummary in okay_launcher_message). */
typedef struct okay_version_info {
    const char* version;
    const char* source;   /* "kept", "installed" or "" */
    int64_t last_used;    /* unix seconds, 0 = not recorded */
} okay_version_info;
int okay_launcher_version_count(okay_launcher* l);
int okay_launcher_version(okay_launcher* l, int index, okay_version_info* out);
/* OKAY_OK when every file is as it should be; OKAY_ERR when files are missing or changed (the summary says which). */
int okay_launcher_verify_version(okay_launcher* l, int index);

/* News: the release notes the launcher has seen (news.cfg, okaynews::Cards). */
typedef struct okay_news_info {
    const char* title;
    const char* line; /* "What's new in v2.910.0" */
} okay_news_info;
int okay_launcher_news_count(okay_launcher* l);
int okay_launcher_news(okay_launcher* l, int index, okay_news_info* out);

/* The sign-in the launcher, the editor and OkayConsole share (session.txt, read only here). */
int okay_launcher_signed_in(okay_launcher* l);
const char* okay_launcher_username(okay_launcher* l);

/* launcher.cfg settings: a key's value (NULL when it is not set; free it), and a write that takes the file's lock shared
 * with the launcher and OkayConsole (okayfile::RewriteLocked) and keeps every other line as it was. */
char* okay_launcher_setting_get(okay_launcher* l, const char* key);
int okay_launcher_setting_set(okay_launcher* l, const char* key, const char* value);

/* The download queue the launcher and OkayConsole share (okaydl::Queue over <data>/downloads). */
typedef struct okay_download_info {
    int id;
    const char* title;
    const char* status;  /* "Queued", "Downloading", "Completed", "Failed", "Canceled", "Paused" */
    float fraction;      /* 0..1 */
} okay_download_info;
int okay_launcher_download_add(okay_launcher* l, const char* url, const char* title); /* the new id, or -1 */
int okay_launcher_download_count(okay_launcher* l);
int okay_launcher_download(okay_launcher* l, int index, okay_download_info* out);
int okay_launcher_download_cancel(okay_launcher* l, int id);
void okay_launcher_download_pump(okay_launcher* l); /* call once a frame */

/* One launcher at a time (okaylink::Instance, the launcher's own single-instance lock): 1 = this program now holds it,
 * 0 = another launcher (the C++ one or another front end) is running; then okay_launcher_ask_show brings it forward. */
int okay_launcher_hold_instance(okay_launcher* l);
int okay_launcher_ask_show(okay_launcher* l);


/* ---- the account: sign-in, the profile, friends, invites, notifications, deleting the account ----------------------- */

/* The OkaySpace account through the account service the launcher, the editor and OkayConsole use (okay::account::
 * AccountService: Supabase's email and password sign-in, refresh tokens), the profile and friends through okay::Friends, game
 * invites through okay::Invites, the bell's feed through okay::feed::Feed (notifications.cfg, the launcher's file) and the
 * account's deletion through okay::account::data (the delete-account server function, as Apple's rule 5.1.1(v) asks). Nothing
 * here is a second copy of them. A call that talks to the server blocks until it answers. */
typedef struct okay_account okay_account;

/* Open the account for the data folder `data_dir` (NULL = the shared one, as okay_launcher_open): its server is the
 * launcher's (account_server.txt / account_apikey.txt there, else the one built in). `config_dir` is where the saved
 * sign-in lives (NULL = the one the launcher shares, okay::account::DefaultConfigDir). In the browser the sign-in is also
 * kept in the page's storage, so it survives a reload. */
okay_account* okay_account_open(const char* data_dir, const char* config_dir);
void okay_account_close(okay_account* a);
/* What the last call said in plain words ("" for nothing). Valid until the next call. */
const char* okay_account_message(okay_account* a);
/* 1 = a real account server; 0 = accounts kept on this device only (no server is set up). */
int okay_account_online(okay_account* a);
int okay_account_signed_in(okay_account* a);
const char* okay_account_username(okay_account* a); /* "" when signed out */

/* Sign in with an email (or a username) and password. OKAY_ERR with the server's reason in okay_account_message. */
int okay_account_sign_in(okay_account* a, const char* email, const char* password);
/* Sign out (the saved sign-in is forgotten). */
int okay_account_sign_out(okay_account* a);
/* Renew the session when it is near its end (AccountService::RefreshIfExpiring), and when the server says it is no longer
 * valid, sign out. Returns 1 while signed in, 0 when signed out. */
int okay_account_keep_alive(okay_account* a);

/* The profile others see (okay::Friends::MyProfile). Strings belong to the account until its next call. */
typedef struct okay_profile_info {
    const char* display_name;
    const char* bio;
    const char* avatar_url;
    const char* friend_code;
} okay_profile_info;
int okay_account_profile(okay_account* a, okay_profile_info* out);
/* Change the profile: each non-NULL field is saved (Friends::SetDisplayName / SetBio / SetAvatar). */
int okay_account_set_profile(okay_account* a, const char* display_name, const char* bio, const char* avatar_url);

/* Friends and friend requests (okay::Friends::List; Accept / Remove / Request). */
typedef struct okay_friend_info {
    const char* name;     /* the name to show */
    const char* username;
    const char* line;     /* "Online", "Playing ...", "Wants to be your friend", "Request sent" */
    int64_t row;          /* the friendship's id, for accept and decline */
    int pending;          /* 1 = a request, not a friend yet */
    int incoming;         /* 1 = a request sent to me (I can accept or decline) */
    int online;
} okay_friend_info;
int okay_account_friends_refresh(okay_account* a);
int okay_account_friend_count(okay_account* a);
int okay_account_friend(okay_account* a, int index, okay_friend_info* out);
int okay_account_friend_accept(okay_account* a, int64_t row);
int okay_account_friend_decline(okay_account* a, int64_t row); /* also removes a friend */
int okay_account_friend_request(okay_account* a, const char* username_or_code);

/* Game invites sent to me (okay::Invites::Incoming, worded by ViewInvite). */
typedef struct okay_invite_info {
    int64_t id;
    const char* text;  /* "maya invited you to play Star Arena" */
    const char* sub;   /* "Expires in 20 min" */
    int can_accept;
} okay_invite_info;
int okay_account_invites_refresh(okay_account* a);
int okay_account_invite_count(okay_account* a);
int okay_account_invite(okay_account* a, int index, okay_invite_info* out);
int okay_account_invite_respond(okay_account* a, int64_t id, int accept);

/* The notification feed (the launcher's bell: notifications.cfg in the data folder), with the friend requests and invites
 * just read added to it (okay_account_notifications_refresh reads the file, adds them and saves it). */
typedef struct okay_notification_info {
    const char* key;
    const char* title;
    const char* body;
    int read;
    int64_t time; /* unix seconds */
} okay_notification_info;
int okay_account_notifications_refresh(okay_account* a);
int okay_account_notification_count(okay_account* a);
int okay_account_notification(okay_account* a, int index, okay_notification_info* out);
int okay_account_notification_read(okay_account* a, const char* key);  /* NULL = all */
int okay_account_notification_clear(okay_account* a, const char* key); /* NULL = all */

/* Delete the account and its data. `typed_username` must be the account's username (any case), `password` its password and
 * `understood` 1 (okay::account::data::DeleteConfirmed); okay_account_delete_ready says whether the button may be enabled.
 * The request goes to the delete-account server function; okay_account_message says what happened, honestly (nothing is
 * claimed deleted unless the server said so), and a deleted account is signed out. */
int okay_account_delete_ready(okay_account* a, const char* typed_username, const char* password, int understood);
int okay_account_delete(okay_account* a, const char* typed_username, const char* password, int understood);

/* Where the account's requests go. By default the network (the HTTP seam, okay::http::Send; in the browser, the page's own
 * fetch). With `fn` set, every request goes to it instead: tests answer as a fake server, and a platform whose HTTP is its own
 * can carry them. `headers` are "Name: value" lines joined by '\n'. The function answers with okay_http_reply_set (no call =
 * no answer: the server was not reached). NULL = the default again. */
typedef struct okay_http_reply okay_http_reply;
typedef void (*okay_http_fn)(void* user, const char* method, const char* url, const char* headers, const char* body,
                             okay_http_reply* reply);
int okay_account_set_http(okay_account* a, okay_http_fn fn, void* user);
/* `status` is the HTTP status (> 0); `body` holds `len` bytes. */
void okay_http_reply_set(okay_http_reply* reply, int status, const char* body, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* OKAY_CAPI_OKAY_H */
