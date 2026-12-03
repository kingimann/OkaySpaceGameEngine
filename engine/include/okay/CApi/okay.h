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
#define OKAY_CAPI_VERSION 7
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

/* The editor's Scene view, for a touch screen (okay_editor_open's engines only; since version 3). The camera is the editor's
 * orbit camera (EditorState's), the picture the engine's software renderer (editor/SceneViewCore.hpp), and a handle drag ends
 * as one transform.set (one undo step). Points are the picture's pixels, (0, 0) its top-left.
 * okay_view_render: the scene drawn `width` x `height` (RGBA bytes, row 0 at the top, opaque: the editor's sky or, while
 * playing, the game camera's colour behind the meshes; sprites as flat quads in their colour; with the editor's camera the
 * ground grid, hidden where a mesh is nearer), from the editor's camera (OKAY_VIEW_EDITOR) or the game's
 * (OKAY_VIEW_GAME; while the game plays it is always the game's). The pixels belong to the engine until the next render or
 * okay_engine_destroy; NULL on an error. The other calls use the size of the last render. A 2D scene opens looked at
 * straight on (the camera on +Z). */
#define OKAY_VIEW_EDITOR 0
#define OKAY_VIEW_GAME 1
const uint32_t* okay_view_render(okay_engine* e, int width, int height, int mode);
/* The same picture drawn sharp for a phone or tablet's screen: `width` x `height` are POINTS (what every other okay_view_*
 * call measures in, as above) and `scale` is the screen's pixels per point (okay_ui_pixel_scale: 3 on most iPhones), so the
 * picture is about width * scale x height * scale pixels and shows one picture pixel per screen pixel. While the camera
 * moves (okay_view_orbit / pan / zoom / frame_selected, a handle drag) and for a moment after, and while the game plays, it is
 * drawn with fewer pixels so it keeps up (okay_view_quality); once the camera is still the next call draws it at `scale`
 * (OKAY_VIEW_SHARP). A call with nothing changed since the last (the same camera, size and scale, no command run, nothing
 * moved, the game not playing) draws nothing and gives the last picture again without OKAY_VIEW_NEW. `out` gets the pixels
 * (the engine's, as above), their size and scale and the flags. Since version 7. */
#define OKAY_VIEW_SHARP 1   /* drawn at the full scale: it stays as it is until something changes */
#define OKAY_VIEW_NEW 2     /* new pixels (without it: the same picture as the last call) */
typedef struct okay_view_picture {
    const uint32_t* pixels;
    int width, height; /* the picture's pixels */
    float scale;       /* its pixels per point */
    int flags;         /* OKAY_VIEW_SHARP, OKAY_VIEW_NEW */
} okay_view_picture;
int okay_view_render_scaled(okay_engine* e, int width, int height, float scale, int mode, okay_view_picture* out);
/* How okay_view_render_scaled draws a moving view: `moving_scale` pixels per point (0 = automatic: as many as fit
 * `budget_ms` per picture, from what the last pictures cost), sharp again after `settle_seconds` without a move (0 to 5;
 * 0 = always sharp). The defaults are 0, 0.15 and 20. While the game plays, the automatic budget is at most 8 ms, so the
 * rest of a 60-a-second frame fits. Since version 7. */
int okay_view_quality(okay_engine* e, float moving_scale, float settle_seconds, float budget_ms);
int okay_view_orbit(okay_engine* e, float yaw_degrees, float pitch_degrees); /* turn the camera around what it looks at */
int okay_view_pan(okay_engine* e, float dx, float dy);                       /* slide it: the scene follows (dx, dy) pixels */
int okay_view_zoom(okay_engine* e, float factor);                            /* > 1 closer, < 1 further */
int okay_view_frame_selected(okay_engine* e); /* look at the selected object (nothing selected: everything) */
/* Select the object under (x, y) (meshes, then sprites, topmost); OKAY_ERR_NOT_FOUND when there is none (the selection is
 * cleared). OKAY_ERR_REFUSED while the game plays. */
int okay_view_pick(okay_engine* e, float x, float y);
/* The handles: OKAY_TOOL_MOVE (arrows), OKAY_TOOL_ROTATE (rings), OKAY_TOOL_SIZE (stretch along an axis); `handle_px` is
 * how long they are on the screen (a finger needs about 90). */
#define OKAY_TOOL_MOVE 0
#define OKAY_TOOL_ROTATE 1
#define OKAY_TOOL_SIZE 2
/* What to draw over the picture, as records of OKAY_VIEW_RECORD floats: [kind, ...] (x0, y0, x1, y1 for a line; x, y for a
 * point; the rest of a record is 0).
 * Writes at most `cap` floats (whole records) and returns how many there are (more than `cap`: call again with room), -1 on an
 * error. Nothing is listed while the game plays. */
#define OKAY_VIEW_RECORD 6
#define OKAY_VIEW_OUTLINE 4      /* the selected object's box */
#define OKAY_VIEW_HANDLE_X 5     /* a handle's line on the X axis (red) */
#define OKAY_VIEW_HANDLE_Y 6     /* ... the Y axis (green) */
#define OKAY_VIEW_HANDLE_Z 7     /* ... the Z axis (blue) */
#define OKAY_VIEW_TIP_X 8        /* the end of the X handle a finger grabs (a point) */
#define OKAY_VIEW_TIP_Y 9
#define OKAY_VIEW_TIP_Z 10
#define OKAY_VIEW_CENTRE 11      /* the selected object's centre (a point) */
int okay_view_overlay(okay_engine* e, int tool, float handle_px, float* out, int cap);
/* The handle axis (0 X, 1 Y, 2 Z) under (x, y), within a finger's reach; -1 for none. */
int okay_view_handle_at(okay_engine* e, int tool, float handle_px, float x, float y);
/* Drag a handle: begin where the finger went down, move as it moves (the object follows), end when it lifts: `keep` 1 makes
 * the change one undo step (transform.set), 0 puts the object back. */
int okay_view_drag_begin(okay_engine* e, int tool, int axis, float x, float y);
int okay_view_drag_move(okay_engine* e, float x, float y);
int okay_view_drag_end(okay_engine* e, int keep);
/* While editor.tools' snap is on (the desktop toolbar's Snap switch, one setting for both), a handle drag lands on steps: a
 * move on the grid step (editor.tools' snapSize), a turn on 15 degrees, a size on quarters. */

/* The touch editor's helpers (since version 3). A new object goes where the camera looks already: object.create and (with no
 * position) prefab.instantiate put it on clear ground there (EditorState::SettleSpawn).
 * okay_view_camera: the editor camera now: out[0..2] the point it looks at, out[3] its yaw and out[4] its pitch in degrees,
 * out[5] its distance from that point.
 * okay_view_drop: "Drop to ground": the selected object moves straight down (or up out of the ground) until its lowest point
 * rests on the ground (y = 0) or on the highest object under it, as one undo step (none when it already rests there).
 * OKAY_ERR_NOT_FOUND with nothing selected, OKAY_ERR_REFUSED in a 2D scene or while the game plays.
 * okay_view_save_png: the editor's view drawn `width` x `height` into a PNG file (a project's thumbnail; folders are made);
 * the other calls keep the size of the last okay_view_render. */
int okay_view_camera(okay_engine* e, float out[6]);
int okay_view_drop(okay_engine* e);
int okay_view_save_png(okay_engine* e, const char* path, int width, int height);

/* ---- 2D in the touch editor (engine/src/CApi/Editor2D.cpp; since version 7) ------------------------------------------------------------
 * okay_view_render draws the tile maps (behind) and the sprites (back to front by sorting layer and order) with their
 * pictures: a sprite sheet's region, flips and the tint; "Pixel" sprites and tiles crisp (nearest), the rest smooth. In the
 * editor it also draws the snap grid (snap on, a 2D scene) and the selected tile map's cells. Every change below is one
 * step of the editor's undo; `object` is an id, a path or a name, NULL for the selection. A picture is a file in the project
 * (written into the scene relative to the project folder) or a full path. */
/* A picture file's size in pixels from its header (any format the engine reads, no window needed): 1 when known, else 0. */
int okay_picture_size(const char* path, int* w, int* h);
/* `width` x `height` RGBA pixels (rows top to bottom) written as a PNG file by the engine's own writer; folders are made. */
int okay_picture_write_png(const char* path, int width, int height, const unsigned char* rgba);
/* A new sprite showing `picture` where the camera looks (on the grid when snapping): 16 picture pixels to a world unit,
 * its longer side kept between 1 and 4 units; a picture up to 256 pixels is pixel art (crisp). It is selected. */
int okay_sprite_add_picture(okay_engine* e, const char* picture);
/* Give a sprite another picture (the whole picture, its shape at the sprite's height; an animation of the old one goes). */
int okay_sprite_set_picture(okay_engine* e, const char* object, const char* picture);
/* Drawing order inside the sprite's sorting layer: to the very back, one behind the next sprite behind it, one in front of
 * the next in front of it, to the very front. Already there: OKAY_OK and no step. */
#define OKAY_ORDER_BACK 0
#define OKAY_ORDER_BACKWARD 1
#define OKAY_ORDER_FORWARD 2
#define OKAY_ORDER_FRONT 3
int okay_sprite_order(okay_engine* e, const char* object, int how);
/* Physics in one tap: SOLID gives a sprite a box the size of its picture (nothing passes through; a tile map gets solid
 * tiles), FALL also a body that gravity pulls down, NOT_SOLID takes both away, STILL keeps it solid and stops it falling. */
#define OKAY_MAKE_SOLID 1
#define OKAY_MAKE_FALL 2
#define OKAY_MAKE_NOT_SOLID 3
#define OKAY_MAKE_STILL 4
int okay_sprite_make(okay_engine* e, const char* object, int what);
/* Play the sprite's picture as a sprite sheet: `columns` x `rows` frames read row by row from the top-left, the first
 * `count` of them (0 = all), `fps` frames a second, looping or not. The sprite takes one frame's shape at its height.
 * `columns` 0 stops animating (the whole picture again). */
int okay_sprite_animate(okay_engine* e, const char* object, int columns, int rows, int count, float fps, int loop);
/* The animation preview: sprites with an animation show their frame `seconds` after it starts (< 0: off). Not saved. */
int okay_view_preview(okay_engine* e, float seconds);
/* A sorting layer's switches in the editor (not saved, the game shows every layer): OKAY_LAYER_HIDDEN is not drawn,
 * OKAY_LAYER_LOCKED cannot be tapped; both leave its objects unselected. `flags` < 0 only reads. Returns the flags (-1 on an
 * error). Tile maps are the layer OKAY_LAYER_TILE_MAPS. */
#define OKAY_LAYER_HIDDEN 1
#define OKAY_LAYER_LOCKED 2
#define OKAY_LAYER_TILE_MAPS 1000000
int okay_view_layer(okay_engine* e, int layer, int flags);
/* A tile map `width` x `height` tiles of one world unit, its middle where the camera looks, its tiles cut from `tileset`
 * (`columns` x `rows` cells, tile 1 the top-left one, row by row; NULL or "": coloured tiles). It is selected. */
int okay_tilemap_add(okay_engine* e, const char* tileset, int columns, int rows, int width, int height);
/* out: width, height, the tile set's columns and rows; *tile_size (may be NULL) one tile's size in the world. */
int okay_tilemap_info(okay_engine* e, const char* object, int out[4], float* tile_size);
/* A tile as the editor reads and paints it: the tile set cell (0 = empty) in the low 28 bits, how the tile is turned in the
 * three bits above (OKAY_TILE_FLIP_H, OKAY_TILE_FLIP_V, OKAY_TILE_TRANSPOSE; a quarter turn to the right is TRANSPOSE |
 * FLIP_V, to the left TRANSPOSE | FLIP_H). Kept in the scene file with the tile map. */
#define OKAY_TILE_ID_MASK 0x0FFFFFFF
#define OKAY_TILE_TURN_SHIFT 28
#define OKAY_TILE_FLIP_H (1 << 28)
#define OKAY_TILE_FLIP_V (1 << 29)
#define OKAY_TILE_TRANSPOSE (1 << 30)
/* The tiles (0 = empty, each with its turn above), row 0 at the bottom, into `out` (up to `cap`); returns how many there are
 * (-1 on an error). */
int okay_tilemap_tiles(okay_engine* e, const char* object, int* out, int cap);
/* The cell under picture point (x, y) of the last okay_view_render (it may be outside the map); and the screen quad of the
 * cells from (x0, y0) to (x1, y1): its bottom-left, bottom-right, top-right and top-left corners as x, y pairs. */
int okay_tilemap_cell_at(okay_engine* e, const char* object, float x, float y, int out[2]);
int okay_tilemap_cell_quad(okay_engine* e, const char* object, int x0, int y0, int x1, int y1, float out[8]);
/* A stroke: begin, paint `count` x, y, id triples as often as the finger moves (cells off the map are left out; returns
 * how many changed, -1 on an error), end: `keep` 1 makes the whole stroke one undo step, 0 puts the cells back. */
int okay_tilemap_paint_begin(okay_engine* e, const char* object);
int okay_tilemap_paint(okay_engine* e, const int* cells, int count);
int okay_tilemap_paint_end(okay_engine* e, int keep);
/* A new size in tiles; the tiles stay where they are (those off the new edge go). */
int okay_tilemap_resize(okay_engine* e, const char* object, int width, int height);
/* Grow a tile map by `left`, `down`, `right` and `up` tiles (0 or more, up to 1024 in all each way): every tile stays where it is
 * in the world (the object moves when it grows left or down; cell numbers shift by `left` and `down`). Inside a stroke it is
 * part of the stroke's one undo step (and a cancelled stroke shrinks it back); on its own it is one step. */
int okay_tilemap_grow(okay_engine* e, const char* object, int left, int down, int right, int up);
/* The scene's tile maps in drawing order (the first is drawn first, at the back) as text, a line each: the object's id, its
 * name and 1 if the editor hides it, tab apart. Writes up to `cap` bytes (with the end 0); returns the full length (-1 on an
 * error). */
int okay_tilemap_list(okay_engine* e, char* out, int cap);
/* Draw a tile map one place further back (dir -1) or front (dir 1) among the tile maps; one undo step. Refused when it is
 * already last that way. */
int okay_tilemap_order(okay_engine* e, const char* object, int dir);
/* Hide (1) or show (0) one tile map in the editor, or only read (< 0); not saved, the game draws every tile map. Returns 1 when it
 * is hidden, 0 when shown, -1 on an error. A hidden map cannot be tapped. */
int okay_tilemap_hidden(okay_engine* e, const char* object, int hidden);
/* A sprite's named animation clips (on its sprite sheet, set up by okay_sprite_animate), as text: the first line is the clip
 * that plays when the game starts (empty: none), then a line for each clip: name, row of the sheet, first frame in the row,
 * how many frames (0 = to the end of the row), frames a second and loop (0 or 1), tab apart. okay_sprite_clips writes up to
 * `cap` bytes and returns the full length (-1 on an error); okay_sprite_set_clips replaces them as one undo step (names are
 * 1 to 40 characters, not repeated). Scripts and Logic play one by name. */
int okay_sprite_clips(okay_engine* e, const char* object, char* out, int cap);
int okay_sprite_set_clips(okay_engine* e, const char* object, const char* text);
/* The game camera keeps its picture inside the level (every tile map and every sprite that does not move by physics), or
 * goes free again (on 0). A camera with no Camera Follow gets one that follows the Player. */
int okay_camera2d_bounds(okay_engine* e, int on);

/* Autosave and recovery, the desktop editor's (editor/AutosaveModel.hpp: rotating copies of the unsaved scene in `dir`, the
 * copies a crashed or closed-unsaved run left offered at the next start; since version 3). okay_editor_autosave_start returns
 * how many recovered copies wait (-1 on an error); okay_editor_autosave_tick once a frame (`dt` seconds) returns 1 when it
 * wrote a copy; okay_editor_autosave_now writes one at once (the app going to the background); okay_editor_autosave_answer
 * answers the oldest waiting copy: `restore` 1 brings its scene back into the editor (unsaved), 0 deletes it. */
int okay_editor_autosave_start(okay_engine* e, const char* dir, float interval_seconds);
int okay_editor_autosave_tick(okay_engine* e, float dt);
int okay_editor_autosave_now(okay_engine* e);
int okay_editor_autosave_answer(okay_engine* e, int restore);

/* The templates a new project starts from (okayproj::Templates: the launcher's and the editor's list; since version 3).
 * `starter` 1 = one of the few the Create page shows first. The strings are the program's own: they stay valid. */
typedef struct okay_template_info {
    const char* title;
    const char* blurb;
    int starter;
} okay_template_info;
int okay_project_template_count(void);
int okay_project_template(int index, okay_template_info* out);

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
/* A panel over the ones drawn before it, filled with `color` (any alpha: the dim behind a sheet), ended by okay_ui_panel_end. */
int okay_ui_layer_begin(const char* id, float x, float y, float w, float h, unsigned color);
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
/* A text box the width of the column, about 46 px high (OkayUI::InputTextWithHint) editing the caller's buffer `buf` (capacity `cap` bytes, always
 * NUL-terminated), with `hint` shown dimmed while it is empty and `label` (hidden; "##name" keeps boxes apart) as its id.
 * OKAY_UI_INPUT_PASSWORD shows one dot per byte; OKAY_UI_INPUT_EMAIL asks a phone for its email keyboard. Returns 1 on a frame
 * the text changed. */
#define OKAY_UI_INPUT_PASSWORD 1
#define OKAY_UI_INPUT_EMAIL 2
/* OKAY_UI_INPUT_SUBMIT: the call returns 2 on the frame Return (a phone keyboard's Go / Next key) is pressed in the field, and
 * still 1 on a frame the text changed. */
#define OKAY_UI_INPUT_SUBMIT 4
/* The next okay_ui_input drawn takes the keyboard (Return in one field moves on to the next). */
void okay_ui_focus_next_input(void);
/* The next okay_ui_input's width in points (once; 0 = the rest of the column, as without it). */
void okay_ui_next_width(float w);
int okay_ui_input(const char* label, const char* hint, char* buf, int cap, int flags);
/* A row that can be selected, the width of the column and `h` high (for touch, h >= 44), its text moved `indent` px right
 * (a tree's depth). Returns 1 when it was pressed. */
int okay_ui_row(const char* label, int selected, float indent, float h);
/* A tick box; `*value` is 0 or 1 and changes when it is pressed. Returns 1 on that frame. */
int okay_ui_checkbox(const char* label, int* value);

/* Drawing your own widgets (the OkaySpace app's design system is made of these): screen points, the window's draw list (clipped
 * to the panel or scrolling area being drawn), colours packed 0xAABBGGRR (bytes R, G, B, A in memory, OkayUI's Color32). */
/* The design in force's colours (the person's appearance.json, as the launcher and the editor): */
#define OKAY_UI_COLOR_PAGE 0             /* the page behind everything */
#define OKAY_UI_COLOR_SURFACE 1          /* cards and raised panels */
#define OKAY_UI_COLOR_ELEVATED 2         /* sheets, menus, dialogs */
#define OKAY_UI_COLOR_SUNKEN 3           /* grooves, tracks */
#define OKAY_UI_COLOR_CONTROL 4          /* buttons */
#define OKAY_UI_COLOR_CONTROL_HOVER 5
#define OKAY_UI_COLOR_CONTROL_PRESSED 6
#define OKAY_UI_COLOR_FIELD 7            /* text fields */
#define OKAY_UI_COLOR_LINE 8             /* hairlines (see-through) */
#define OKAY_UI_COLOR_TEXT 9
#define OKAY_UI_COLOR_TEXT_DIM 10        /* secondary text */
#define OKAY_UI_COLOR_TEXT_FAINT 11      /* hints */
#define OKAY_UI_COLOR_ACCENT 12
#define OKAY_UI_COLOR_ACCENT_HOVER 13
#define OKAY_UI_COLOR_ON_ACCENT 14       /* text and icons on the accent */
#define OKAY_UI_COLOR_SUCCESS 15
#define OKAY_UI_COLOR_WARNING 16
#define OKAY_UI_COLOR_DANGER 17
#define OKAY_UI_COLOR_SELECTION 18
#define OKAY_UI_COLOR_INK 19             /* light on a dark design, dark on a light one (soft fills) */
unsigned okay_ui_color(int which);       /* 0 for an unknown number */
void okay_ui_cursor(float* x, float* y); /* where the next item goes (screen points) */
void okay_ui_set_cursor(float x, float y);
void okay_ui_avail(float* w, float* h);  /* the room left in the panel or scrolling area */
void okay_ui_reserve(float w, float h);  /* an empty w x h item at the cursor: the layout (and the scroll height) moves past it */
/* A touch target over (x, y, w, h) that does not move the layout: OKAY_UI_HIT_PRESSED on the frame it was tapped or clicked (a
 * drag that scrolls is not a tap), OKAY_UI_HIT_HOVERED while the pointer is over it, OKAY_UI_HIT_HELD while it is held down. */
#define OKAY_UI_HIT_PRESSED 1
#define OKAY_UI_HIT_HOVERED 2
#define OKAY_UI_HIT_HELD 4
int okay_ui_hit(const char* id, float x, float y, float w, float h);
void okay_ui_rect(float x, float y, float w, float h, unsigned color, float radius, float thickness);   /* thickness <= 0: filled */
void okay_ui_gradient(float x, float y, float w, float h, unsigned top, unsigned bottom);               /* square corners */
void okay_ui_circle(float cx, float cy, float r, unsigned color, float thickness);                    /* thickness <= 0: filled */
void okay_ui_line(float x0, float y0, float x1, float y1, unsigned color, float thickness);
void okay_ui_draw_text(float x, float y, const char* text, unsigned color, float size);   /* one line; size in points, 0 = body */
void okay_ui_measure(const char* text, float size, float* w, float* h);
float okay_ui_font_size(void);            /* the body text's size */
/* An icon of the shared drawn set (shared/HierarchyPanelModel.hpp: the editor's and the app's), `size` across, centred on (cx, cy): */
#define OKAY_UI_ICON_HOME 0
#define OKAY_UI_ICON_GAMEPAD 1
#define OKAY_UI_ICON_FOLDER 2
#define OKAY_UI_ICON_PENCIL 3
#define OKAY_UI_ICON_PERSON 4
#define OKAY_UI_ICON_FRIENDS 5
#define OKAY_UI_ICON_PLUS 6
#define OKAY_UI_ICON_PLAY 7
#define OKAY_UI_ICON_GEAR 8
#define OKAY_UI_ICON_BELL 9
#define OKAY_UI_ICON_SEARCH 10
#define OKAY_UI_ICON_CHEVRON_LEFT 11
#define OKAY_UI_ICON_CHEVRON_RIGHT 12
#define OKAY_UI_ICON_UNDO 13
#define OKAY_UI_ICON_REDO 14
#define OKAY_UI_ICON_TRASH 15
#define OKAY_UI_ICON_SAVE 16
#define OKAY_UI_ICON_INFO 17
#define OKAY_UI_ICON_SIGN_OUT 18
#define OKAY_UI_ICON_DEVICE 19
#define OKAY_UI_ICON_CHECK 20
#define OKAY_UI_ICON_CLOSE 21
#define OKAY_UI_ICON_SPARKLE 22
#define OKAY_UI_ICON_ARROW_UP 23
#define OKAY_UI_ICON_CUBE 24
#define OKAY_UI_ICON_SPHERE 25
#define OKAY_UI_ICON_CAMERA 26
#define OKAY_UI_ICON_EMPTY 27
#define OKAY_UI_ICON_SPRITE 28
#define OKAY_UI_ICON_LIGHT 29
#define OKAY_UI_ICON_AUDIO 30
#define OKAY_UI_ICON_TEXT 31
#define OKAY_UI_ICON_REFRESH 32
#define OKAY_UI_ICON_MORE 33
#define OKAY_UI_ICON_EXTERNAL 34
#define OKAY_UI_ICON_CHAT 35    /* a speech bubble (Messages) */
#define OKAY_UI_ICON_SERVER 36  /* two stacked server boxes (game servers) */
#define OKAY_UI_ICON_FORUM 37   /* two speech bubbles (forums) */
#define OKAY_UI_ICON_FLAG 38    /* a flag (report) */
#define OKAY_UI_ICON_BLOCK 39   /* a circle with a slash (block) */
#define OKAY_UI_ICON_MENU 40     /* three lines (the side menu) */
#define OKAY_UI_ICON_EYE 41      /* an eye (show a password) */
#define OKAY_UI_ICON_EYE_OFF 42  /* an eye struck through (hide it) */
#define OKAY_UI_ICON_ARROW_DOWN 43 /* an arrow pointing down (a down vote) */
#define OKAY_UI_ICON_STAR 44     /* a star outline (a favourite) */
#define OKAY_UI_ICON_PIN 45      /* a push pin (pinned) */
#define OKAY_UI_ICON_LOCK 46     /* a padlock (locked) */
#define OKAY_UI_ICON_LINK 47     /* two chain links (copy a link) */
#define OKAY_UI_ICON_SHARE 48    /* an arrow rising out of a box (share) */
#define OKAY_UI_ICON_COUNT 49
void okay_ui_icon(int icon, float cx, float cy, float size, unsigned color);
void okay_ui_mark(float cx, float cy, float size);   /* the OkaySpace app icon (the ringed planet on its navy tile), size across */
/* A game's cover (art = its scene path) or, without one, the launcher's no-cover art in the game's colour, over (x, y, w, h). */
void okay_ui_cover(const char* art, const char* title, float x, float y, float w, float h, float radius);
/* A picture drawn over (x, y, w, h) with corners `radius` (0 = square); 1 when drawn, 0 when there is nothing to draw (draw a
 * placeholder then). Two kinds, one call:
 *  - the caller's pixels (`width` and `height` > 0): `width` x `height` RGBA bytes, stretched over the box. They are kept as a
 *    texture under `key` and uploaded again only when `version` changes (or the size does), so an unchanged picture costs
 *    nothing: `rgba` may then be NULL (the Editor's scene view);
 *  - a picture file (`width` or `height` 0, `rgba` NULL): `key` is its path (PNG, JPEG, ...), decoded once and kept (at most
 *    1024 pixels on its long side), cropped to fill the box keeping its shape (a chat photo); `version` is not used.
 * okay_ui_image_size gives a picture file's size in pixels (1 when known). Since version 5. */
int okay_ui_image(const char* key, const void* rgba, int width, int height, unsigned version, float x, float y, float w, float h,
                  float radius);
/* This frame's fingers and the gestures OkayUI saw (okay/UI/OkayUI.hpp: touch, GetPinch): with two fingers down `pinch` is 1,
 * `pinch_delta` their spread now over the last frame's and (center_x, center_y) the point between them (it moves when they
 * slide together). A desktop's stand-ins: the mouse wheel, and the right or middle button held (`alt_held`). Since version 3. */
typedef struct okay_ui_gesture {
    int fingers;
    int pinch;
    float pinch_delta;
    float center_x, center_y;
    int double_tap; /* a second tap (or click) on the same place this frame */
    float wheel;
    int alt_held;
} okay_ui_gesture;
void okay_ui_gesture_read(okay_ui_gesture* out);
void okay_ui_clip_push(float x, float y, float w, float h);   /* drawing is cut to this rectangle until okay_ui_clip_pop */
void okay_ui_clip_pop(void);
double okay_ui_time(void);                       /* seconds (OkayUI's clock, for motion) */
float okay_ui_pixel_scale(void);                 /* the screen's pixels per point this frame (3 on most iPhones, 1 on a desktop; since version 7) */
int okay_ui_pointer(float* x, float* y);         /* the mouse or the first finger; 1 while it is down */
float okay_ui_scroll_y(void);                    /* the scrolling area being drawn: how far it is scrolled */
void okay_ui_set_scroll_y(float y);
/* 1 on the frame the person asked to go back: the Escape key, or a phone's back button or gesture (Android sends it as
 * Escape). 0 while a text field is being typed in (Escape then leaves the field) and on every other frame. */
int okay_ui_back_pressed(void);
/* The safe area (points): how far the notch, the rounded corners and the home bar reach into each side. Set by the platform
 * (iOS, Android) or by okay_ui_set_safe_area (a phone's layout tried on a desktop: it wins over the platform's from then on). */
void okay_ui_safe_area(float* left, float* top, float* right, float* bottom);
void okay_ui_set_safe_area(float left, float top, float right, float bottom);
/* How many points the on-screen keyboard covers at the bottom of the display (0 while it is down): the platform's (iOS,
 * Android), or okay_ui_set_keyboard_inset's (a phone's keyboard tried on a desktop, for tests and screenshots). A page keeps its
 * text fields, buttons and pinned boxes above it. */
float okay_ui_keyboard_inset(void);
void okay_ui_set_keyboard_inset(float bottom);
/* Pull to refresh with a finger (OkayUI::GetTouchPull): `distance` is how far (points) a finger has dragged a scrolling area down
 * past its top (the area stays put), `held` 1 while the finger is down, `released` 1 on the one frame the finger lifts after a
 * pull (distance is then how far it went). All 0 when no finger pulls. Any out may be NULL. An area with nothing to scroll does
 * not pull this way: its drag is the pointer's (okay_ui_pointer). */
void okay_ui_touch_pull(float* distance, int* held, int* released);
/* The scroll bars of okay_ui_child_begin's areas: OKAY_UI_SCROLL_BARS_SLIM (the default: a slim bar while the content is taller)
 * or OKAY_UI_SCROLL_BARS_PHONE (no bar at rest; a thin one only while a finger scrolls or the content glides, as phones show). */
#define OKAY_UI_SCROLL_BARS_SLIM 0
#define OKAY_UI_SCROLL_BARS_PHONE 1
void okay_ui_set_scroll_bars(int style);
int okay_ui_scroll_bars(void);
/* A short buzz on a phone (okay::mobile::Vibrate); 0 where there is none (a desktop, the browser). */
#define OKAY_UI_HAPTIC_LIGHT 0
#define OKAY_UI_HAPTIC_SUCCESS 1
#define OKAY_UI_HAPTIC_WARNING 2
int okay_ui_haptic(int kind);
/* A picture file's size in pixels, decoded once as okay_ui_image draws it: 1 when known, 0 when it does not decode. */
int okay_ui_image_size(const char* path, int* w, int* h);
/* One of the chat's own emoji drawings (the font has none), centred at cx, cy in a box `size` wide: "smile", "grin", "sad",
 * "heart", "fire", "star", "laugh", "wow", "cool", "thumbsup" (the reaction keys); anything else a plain tile. */
void okay_ui_emoji(const char* key, float cx, float cy, float size);
/* Copy text to the clipboard (OkayUI's, mirrored to the system's when a window system runs). */
void okay_ui_copy_text(const char* text);
/* Open a web or mail link in the system's browser or mail app (okay::mobile::OpenUrl: http, https and mailto only): 1 when
 * something opened it, 0 when it was refused or this device opens no links this way (a desktop). */
int okay_ui_open_url(const char* url);
/* Ask for a photo from the phone's library (okay::mobile::PickPhoto): 1 when a picker was shown, 0 when this device has none
 * the app can reach. The answer comes later: okay_ui_picked_photo sets *ready to 1 once, with the photo's file ("" when the
 * person cancelled); *ready 0 while none came. */
int okay_ui_pick_photo(void);
const char* okay_ui_picked_photo(int* ready);
/* The system's share sheet with `text` (okay::mobile::ShareText): 1 when it was shown, 0 when the platform has none. */
int okay_ui_share_text(const char* text, const char* subject);
/* The OkaySpace app icon (icon 1: the ringed planet, square and opaque, width == height, up to 4096; the window icon's drawing,
 * shared/AppIcon.hpp AppIconRgba) or the launch screen (icon 0: the app's page colour with the icon centred, up to 8192) as a
 * width x height PNG, for the iOS and Android packers. OKAY_OK or an error. */
int okay_ui_write_app_icon_png(const char* path, int width, int height, int icon);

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
/* Join a game server from its join link (okay://join, okay/Net/JoinLink.hpp): the game with that title in the library is
 * started in the player with --join (shared/JoinPlan.hpp, the launcher's rules). OKAY_ERR_NOT_FOUND when the game is not in
 * the library, OKAY_ERR_REFUSED with the reason in words when the rules say no; a phone or a browser starts no programs. */
int okay_launcher_join(okay_launcher* l, const char* link);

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
/* Make a new project called `name` in the projects folder from the template titled `template_title` (NULL or "" = "3D Scene";
 * okay_project_template lists them), in this program, as the launcher's Create and the editor's New Project make one (the same
 * checks, folders, settings and template scene; nothing is left behind on a failure). Returns its folder (free it with
 * okay_string_free; open it with okay_editor_open) and reads the projects again, or NULL: OKAY_ERR_REFUSED with the reason in
 * words in okay_last_error and okay_launcher_message (a name that cannot be a folder, no room). Since version 3. */
char* okay_launcher_create_project(okay_launcher* l, const char* name, const char* template_title);
/* The app's project actions on the project list's `index` (since version 3), each followed by the list read again:
 * okay_launcher_rename_project: the project's folder renamed to `name` (okayproj::CheckName's rules; refused, OKAY_ERR_REFUSED
 * with the words in okay_last_error, when the name is bad or another folder has it); the new folder (okay_string_free).
 * okay_launcher_duplicate_project: a copy of the whole folder beside it, "<name> copy" (a free name); the new folder.
 * okay_launcher_delete_project: the folder deleted for good, after the launcher's own check (okayproj::DeleteRefusal: a
 * project folder, not the data folder, the projects folder or the home folder). OKAY_ERR_REFUSED with the reason. */
char* okay_launcher_rename_project(okay_launcher* l, int index, const char* name);
char* okay_launcher_duplicate_project(okay_launcher* l, int index);
int okay_launcher_delete_project(okay_launcher* l, int index);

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
/* Bytes so far and in all for one entry (total 0 = the server has not said), for "12 MB of 40 MB". */
int okay_launcher_download_size(okay_launcher* l, int index, int64_t* received, int64_t* total);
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
/* Make a new account (okay::account::AccountService::Register): the email, a password (6 characters or more) and the username
 * others see (2 to 32 characters; NULL or "" = none yet). Signed in when the server allows it at once; when it asks to confirm
 * the email first, OKAY_ERR with that in okay_account_message ("check your email to confirm ..."). */
int okay_account_sign_up(okay_account* a, const char* email, const char* password, const char* username);
/* Forgot password: ask the server to email a reset code (and link) to `email` (AccountService::RequestPasswordReset; online
 * accounts only). Then okay_account_reset_password with the code from that email sets a new password; the person signs in
 * with it afterwards (the reset keeps no session). */
int okay_account_request_password_reset(okay_account* a, const char* email);
int okay_account_reset_password(okay_account* a, const char* email, const char* code, const char* new_password);
/* Renew the session when it is near its end (AccountService::RefreshIfExpiring), and when the server says it is no longer
 * valid, sign out. Returns 1 while signed in, 0 when signed out. */
int okay_account_keep_alive(okay_account* a);

/* Your profile (okay::Friends::MyProfile), with every field the launcher's Account page edits. Strings belong to the account
 * until its next call. More about profiles, other people's and your settings is below (okay_account_person_open ...). */
typedef struct okay_profile_info {
    const char* display_name;
    const char* bio;
    const char* avatar_url;
    const char* friend_code;   /* read only */
    const char* status;        /* the one-line status under the name */
    const char* favorite_game;
    const char* location;
    int accent;                /* the profile colour: an index for okay_profile_color (-1 in okay_account_set_profile = keep it) */
} okay_profile_info;
int okay_account_profile(okay_account* a, okay_profile_info* out);
/* Change the profile: each non-NULL string is saved and `accent` when it is 0 or more (friend_code is ignored); Friends::
 * SetDisplayName / SetBio / SetAvatar / SetStatus / SetFavoriteGame / SetLocation / SetAccent. The text filter may refuse a field:
 * OKAY_ERR, and okay_account_message names it. */
int okay_account_set_profile(okay_account* a, const okay_profile_info* changes);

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

/* ---- profiles, account settings and achievements (Profile.cpp, Settings.cpp, Achievements.cpp) ---------------------------- */

/* This build's engine version ("2.847.0", okay::BuildInfo::Version): what Settings > About shows. */
const char* okay_engine_version(void);

/* The profile colours (shared/ProfileColours.hpp, the launcher's): how many, a name ("Teal") and the colour as OkayUI's packed
 * RGBA (red in the low byte, as okay_ui_color). An index out of range gives the default's. */
int okay_profile_color_count(void);
const char* okay_profile_color_name(int index);
unsigned okay_profile_color(int index);

/* Your own status for friends (launcher/FriendsList.hpp okayfriends: 0 Online, 1 Away, 2 Invisible, 3 Do not disturb):
 * Invisible goes offline for everyone (Friends::GoOffline), the others tell friends (Friends::MarkPresence) as the launcher does.
 * The choice itself is kept in launcher.cfg (online_status) by the caller (okay_launcher_setting_set). */
int okay_account_set_online_status(okay_account* a, int status);
const char* okay_online_status_label(int status); /* "Online", "Away", "Invisible", "Do not disturb" */

/* Somebody's public profile (okay::Profiles::Load: the profile row through the privacy view, their public achievements, time
 * played, staff badges, friend and follow counts, recent activity when you may see it, and how you two are linked). Read by
 * account id, or by username when `by_username` is 1 (a forum author). OKAY_ERR_NOT_FOUND when there is no such player. The
 * page stays read until the next okay_account_person_open; the calls below read it. Your own id opens your own profile. */
typedef struct okay_person_info {
    const char* id;
    const char* username;
    const char* display_name;
    const char* avatar_url;
    const char* bio;
    const char* status;
    const char* favorite_game;
    const char* location;
    const char* playing;        /* what they are doing now ("" = nothing said) */
    const char* friend_status;  /* "" (not friends), "pending" or "accepted" */
    int64_t friend_row;         /* the friendship's id (0 = none) */
    int64_t last_seen;          /* unix seconds (0 = hidden or never) */
    int64_t member_since;
    int64_t seconds_played;     /* over every game they show (0 when they hide it) */
    int accent;                 /* their profile colour (okay_profile_color) */
    int banner_accent;          /* -1 = the same as accent */
    int online;
    int verified;
    int is_me;
    int incoming;               /* a pending request they sent me */
    int friends;                /* -1 = unknown */
    int followers;              /* -1 = unknown (follows not set up) */
    int following;
    int i_follow;
    int follows_me;
    int achievements_shown;     /* 1 = the server keeps public achievements (profile_showcase.sql) */
    int achievement_points;
    int games_played;           /* games with time played */
} okay_person_info;
int okay_account_person_open(okay_account* a, const char* id_or_username, int by_username);
int okay_account_person(okay_account* a, okay_person_info* out);

/* An achievement: yours (okay_achievement) or someone's public one (okay_account_person_achievement). */
typedef struct okay_achievement_info {
    const char* id;
    const char* label;
    int64_t when;   /* unix seconds it was unlocked */
    int points;     /* 5 to 100 */
    int pinned;     /* shown on the profile's showcase */
} okay_achievement_info;
int okay_account_person_achievement_count(okay_account* a);   /* newest first, the pinned ones marked */
int okay_account_person_achievement(okay_account* a, int index, okay_achievement_info* out);
typedef struct okay_playtime_info {
    const char* key;
    const char* title;
    int64_t seconds;
    int64_t last_played;
} okay_playtime_info;
int okay_account_person_playtime_count(okay_account* a);       /* most played first */
int okay_account_person_playtime(okay_account* a, int index, okay_playtime_info* out);
typedef struct okay_activity_info {
    const char* kind;   /* "online", "playing", "achievement" or "publish" */
    const char* detail; /* the game, the achievement or what was published */
    int64_t when;
} okay_activity_info;
int okay_account_person_activity_count(okay_account* a);       /* newest first; only when you may see it (friends) */
int okay_account_person_activity(okay_account* a, int index, okay_activity_info* out);
int okay_account_person_badge_count(okay_account* a);
const char* okay_account_person_badge(okay_account* a, int index); /* "staff", "developer", "moderator", "beta", "partner" */
/* What you can do on the profile open (okay::Profiles): ask to be friends, accept their request, remove the friendship (or take
 * back a request), follow or stop following. The profile is read again after each. Message, block and report use
 * okay_account_chat_open ("d:" + id), okay_account_block and okay_account_report ("user"). */
int okay_account_person_add_friend(okay_account* a);
int okay_account_person_accept(okay_account* a);
int okay_account_person_unfriend(okay_account* a);
int okay_account_person_follow(okay_account* a, int follow);
/* Pin achievements (their ids, at most 6) to your profile's showcase (Profiles::SaveShowcase; profile_showcase.sql). Your
 * published games and banner stay as the last read of your own profile had them. */
int okay_account_set_showcase(okay_account* a, const char* const* achievement_ids, int count);
/* Copy your achievements on this device to your public profile (Profiles::SyncAchievements, user_achievements). */
/* The links on the profile open (key "x", "youtube", "twitch", "tiktok", "instagram", "discord" or "website", and the handle or
 * address) and saving yours (at most 12; an empty value is left out; needs docs/sql/profile_extras.sql). The caller tidies what
 * people type. */
int okay_account_person_social_count(okay_account* a);
int okay_account_person_social(okay_account* a, int index, const char** key, const char** value);
int okay_account_set_social_links(okay_account* a, const char* const* keys, const char* const* values, int count);
/* The games on the profile open: Marketplace listing ids in display order, and saving yours (at most 4; the pinned
 * achievements and the banner stay as they are; needs docs/sql/profile_showcase.sql). The banner colour is an
 * okay_profile_color index, -1 = follow the profile colour. Both read your own profile first when another is open. */
int okay_account_person_showcase_game_count(okay_account* a);
int64_t okay_account_person_showcase_game(okay_account* a, int index);
int okay_account_set_showcase_games(okay_account* a, const int64_t* ids, int count);
int okay_account_set_banner(okay_account* a, int colour);
int okay_account_achievements_sync(okay_account* a);

/* Who can reach you and what others see (okay::BlockList::FetchSettings / SaveSettings, the privacy_settings table of
 * blocks.sql, the launcher's Settings > Privacy & Safety): each 0 everyone, 1 friends only, 2 nobody (friend_requests: 0 or 2). */
typedef struct okay_privacy_info {
    int dm_from;
    int profile_visibility;
    int online_visibility;
    int friend_requests;
    int calls_from;
    int support; /* okay_account_privacy fills it: 1 kept on the account, 2 not set up on the server (blocks.sql), 0 not known */
} okay_privacy_info;
int okay_account_privacy(okay_account* a, okay_privacy_info* out);
int okay_account_set_privacy(okay_account* a, const okay_privacy_info* in);
/* The people you blocked (okay::BlockList::Fetch, read once per sign-in), for Unblock (okay_account_unblock). */
typedef struct okay_blocked_info {
    const char* id;
    const char* name; /* the name saved with the block ("" when none) */
} okay_blocked_info;
int okay_account_blocked_count(okay_account* a);
int okay_account_blocked(okay_account* a, int index, okay_blocked_info* out);
/* Sign-in and security (AccountService::ChangePassword / ChangeEmail / ChangeUsername, as the launcher's Account page): a new
 * email gets a confirmation link first. */
int okay_account_change_password(okay_account* a, const char* new_password);
int okay_account_change_email(okay_account* a, const char* new_email);
int okay_account_change_username(okay_account* a, const char* new_username);
/* Download my data (okay::account::data::BuildExport, the launcher's): one JSON file of every row your account may read, saved
 * in `folder` (NULL = <data folder>/exports) as okayspace-data-<username>-<date>.json. okay_account_message says where, and
 * what could not be read. */
int okay_account_export_data(okay_account* a, const char* folder);

/* Your achievements on this device (okay::Achievements: achievements.txt in the per-user folder that games and the launcher
 * share), read again by okay_achievements_refresh, newest first. Points add up to a level (Achievements::Level, shown as
 * level + 1 like the launcher) and the way to the next (0..1). */
int okay_achievements_refresh(void); /* how many */
int okay_achievement_count(void);
int okay_achievement(int index, okay_achievement_info* out); /* pinned: from the last okay_account_person_open of yourself */
int okay_achievement_points(void);
int okay_achievement_level(void);
float okay_achievement_level_progress(void);
/* Record an unlock, as a game does (Achievements::Unlock): 1 the first time, 0 when it was already unlocked. */
int okay_achievement_unlock(const char* id, const char* label, int points);

/* Appearance (OkayUI's design, appearance.json: the launcher's Settings > Appearance and the editor's): the designs by name,
 * light or dark, text size and reduced motion. A change applies at once and is saved for every program. */
typedef struct okay_appearance_info {
    const char* design;   /* a name from okay_ui_design_name */
    int scheme;           /* 0 like the device, 1 dark, 2 light */
    float text_size;      /* 0.85 to 1.3 */
    int reduce_motion;    /* 1 = no motion */
} okay_appearance_info;
int okay_ui_design_count(void);
const char* okay_ui_design_name(int index);
int okay_ui_appearance(okay_appearance_info* out);
int okay_ui_set_appearance(const okay_appearance_info* in);
/* A phone's notification permission (okay::mobile): 0 not asked yet, 1 allowed, 2 refused, 3 refused for good, 4 restricted.
 * Asking shows the system's question (1 asked, 0 it cannot be asked here; a desktop asks nobody and answers allowed at once);
 * refused for good is changed in the phone's settings (okay_ui_open_app_settings: 0 when there is no such page). */
int okay_ui_notification_permission(void);
int okay_ui_request_notification_permission(void);
int okay_ui_open_app_settings(void);

/* ---- the account's social side: messages, forums, game servers, reports and blocks ----------------------------------- */

/* Every call is the launcher's own code (engine/src/CApi/Social.cpp): okay::Messages for direct and group chats with
 * okay::chat::CountUnread over the launcher's chat_seen_<account>.cfg marks, okay::Forums, okay::Matchmaking (the server list
 * of the launcher's Multiplayer > Internet tab) with okay::JoinLink, okayrep (the reports table) and okay::BlockList. The
 * people you blocked are left out of every list. A call that talks to the server blocks until it answers. Strings belong to
 * the account until its next call of the same family. */

/* Messages: the conversation list, newest first. */
typedef struct okay_chat_info {
    const char* key;   /* "d:<their account id>" (a direct chat) or "g:<group id>": for okay_account_chat_open and _send */
    const char* title; /* the person's name, or the group's title ("Group of 3" when it has none) */
    const char* line;  /* the last message ("You: ..." when I sent it; "sam: ..." in a group) */
    const char* peer;  /* a direct chat: the other person's account id (for report and block); "" for a group */
    int64_t when;      /* unix seconds of the last message */
    int unread;        /* a direct chat: their messages I have not seen; a group: 1 when something is new */
    int group;         /* 1 = a group chat */
    int members;       /* a group's member count */
    int online;        /* a direct chat with a friend who is online now */
    int pinned;        /* kept at the top of the list (okay_account_chat_set_flag OKAY_CHAT_PINNED) */
    int muted;         /* its unread messages do not count in okay_account_chat_unread (OKAY_CHAT_MUTED) */
    int marked_unread; /* marked unread by hand (OKAY_CHAT_MARKED_UNREAD): shown as unread until it is opened */
    int owner;         /* a group I made (I may rename it and add or remove people) */
    int archived;      /* moved out of the list by hand (OKAY_CHAT_ARCHIVED); its unread messages do not count */
} okay_chat_info;
int okay_account_chats_refresh(okay_account* a);
int okay_account_chat_count(okay_account* a);
int okay_account_chat(okay_account* a, int index, okay_chat_info* out);
int okay_account_chat_unread(okay_account* a); /* the unread count over every conversation (muted ones left out) */
/* Pin, mute or mark unread a conversation (`flag` one of these, `on` 1 or 0). Kept on this device (chat_flags_<account>.cfg
 * beside chat_seen_<account>.cfg); the list is sorted again (pinned first). */
#define OKAY_CHAT_PINNED 1
#define OKAY_CHAT_MUTED 2
#define OKAY_CHAT_MARKED_UNREAD 4
#define OKAY_CHAT_ARCHIVED 8
int okay_account_chat_set_flag(okay_account* a, const char* key, int flag, int on);
/* Read a conversation (the newest 100 messages, oldest first) and mark it seen: in chat_seen_<account>.cfg (the launcher's and
 * OkayConsole's file) and on the server (the other side's "Seen"). */
int okay_account_chat_open(okay_account* a, const char* key);
const char* okay_account_chat_current(okay_account* a); /* the key okay_account_chat_open read ("" for none) */
typedef struct okay_message_info {
    int64_t id;
    const char* sender;    /* the name to show */
    const char* sender_id; /* their account id (for report and block) */
    const char* body;
    int64_t when;
    int mine;
    int edited;
    int kind;                /* OKAY_MESSAGE_TEXT, or OKAY_MESSAGE_PARTY_INVITE (body is then "Party invite", never the raw party id) */
    const char* invite_from; /* a party invite: the inviter's name as the invite carries it ("" when it has none); "" otherwise */
    int64_t reply_to;         /* the message this one answers (0 = none) */
    const char* reply_sender; /* that message's sender ("" when it is not among the messages read) */
    const char* reply_body;   /* and its words, as the bubble's quote shows them ("" when it is not read) */
    const char* reactions;    /* the reactions, "heart:2,laugh:1" (key:count, the most first); "" for none */
    const char* my_reactions; /* the ones I left, "heart,laugh" */
    const char* media_url;    /* OKAY_MESSAGE_IMAGE or _FILE: the file's address */
    const char* media_path;   /* OKAY_MESSAGE_IMAGE: the picture on this device ("" until it is downloaded) */
    const char* file_name;    /* OKAY_MESSAGE_FILE: its name and size ("2.5 MB") */
    const char* file_size;
    int receipt;              /* a message of mine in a direct chat: OKAY_RECEIPT_SENT, _DELIVERED or _SEEN; else 0 */
    int pinned;               /* pinned in this chat, for everyone in it (docs/sql/chat_extras.sql message_pins) */
    int starred;              /* saved on this device (okay_account_chat_star) */
} okay_message_info;
enum { OKAY_MESSAGE_TEXT = 0, OKAY_MESSAGE_PARTY_INVITE = 1, OKAY_MESSAGE_IMAGE = 2, OKAY_MESSAGE_FILE = 3 };
/* Sent: the server has it. Delivered: the other person's app was online after it. Seen: they read up to it
 * (docs/sql/chat_receipts.sql; without it on the server every message stays at Sent). */
enum { OKAY_RECEIPT_NONE = 0, OKAY_RECEIPT_SENT = 1, OKAY_RECEIPT_DELIVERED = 2, OKAY_RECEIPT_SEEN = 3 };
int okay_account_chat_message_count(okay_account* a);
int okay_account_chat_message(okay_account* a, int index, okay_message_info* out);
/* Send a message (refused in words by the text filter or a privacy rule); the open conversation is read again. */
int okay_account_chat_send(okay_account* a, const char* key, const char* body);
/* The same, as an answer to the message `reply_to` (its id; 0 = a plain message). */
int okay_account_chat_reply(okay_account* a, const char* key, const char* body, int64_t reply_to);
/* Change the words of one of my messages in the open conversation (the old words are kept in its edit history when the
 * server has docs/sql/chat_extras.sql), or take one of mine back for everyone. */
int okay_account_chat_edit(okay_account* a, int64_t id, const char* body);
int okay_account_chat_delete(okay_account* a, int64_t id);
/* Add (on 1) or take back (on 0) my reaction `emoji` (a key of the reaction palette: heart, thumbsup, laugh, wow, sad, fire)
 * on a message of the open conversation. */
int okay_account_chat_react(okay_account* a, int64_t id, const char* emoji, int on);
/* The open conversation reads its newest 50 messages; this reads the 50 before the oldest held (the list grows at the
 * front). okay_account_chat_has_older: 1 while there are more. */
int okay_account_chat_older(okay_account* a);
int okay_account_chat_has_older(okay_account* a);
/* Look for what changed in the open conversation (new messages, edits, reactions, Seen, typing): 1 when something did, 0
 * when nothing did, below 0 on a failure. It waits for the server (a few short requests): call it every few seconds while a
 * conversation is shown. New messages are marked seen. */
int okay_account_chat_poll(okay_account* a);
/* A direct chat: tell the other person I am typing (call it now and then while the box has words), and whether they are
 * typing to me now (as the last open or poll read it). */
int okay_account_chat_typing(okay_account* a);
int okay_account_chat_peer_typing(okay_account* a);
/* Send a picture or another file from this device (`path`): uploaded to the server's chat files (docs/sql/chat_media.sql),
 * then a picture is sent as its address (shown as the picture) and any other file as "[File] name (size) address". */
int okay_account_chat_send_file(okay_account* a, const char* key, const char* path);
/* Pin a message of the open conversation for everyone in it (on 1) or unpin it (on 0): the server's message_pins. */
int okay_account_chat_pin(okay_account* a, int64_t id, int on);
/* Save a message of the open conversation on this device (on 1) or forget it (on 0); the saved ones, newest saved first. */
int okay_account_chat_star(okay_account* a, int64_t id, int on);
typedef struct okay_starred_info {
    const char* key;    /* the conversation it is in */
    int64_t id;
    int64_t when;
    const char* chat;   /* the conversation's name when it was saved */
    const char* sender;
    const char* body;   /* its words on one line ("Photo", "File: name") */
} okay_starred_info;
int okay_account_starred_count(okay_account* a);   /* reads the saved list */
int okay_account_starred(okay_account* a, int index, okay_starred_info* out);
/* An edited message's earlier versions (okay_message_info.edited; the server's message_edits, docs/sql/chat_extras.sql): reads
 * them for message `id` of the open conversation and returns how many (oldest first; 0 when none were kept or the server has no
 * such table, and okay_account_message says which). okay_account_chat_edit_version gives one by index. */
typedef struct okay_message_edit_info {
    const char* body;   /* its words before that edit */
    int64_t when;       /* when that edit replaced them (unix seconds) */
} okay_message_edit_info;
int okay_account_chat_edit_history(okay_account* a, int64_t id);
int okay_account_chat_edit_version(okay_account* a, int index, okay_message_edit_info* out);
/* Search every conversation (my direct chats and my groups) for messages with `query` in their words (any case), newest first;
 * returns how many were found (at most 40). Each hit names the conversation (`key`, for okay_account_chat_open) and the message
 * (`id`) to jump to once it is open. */
typedef struct okay_search_hit_info {
    const char* key;     /* the conversation: "d:<account id>" or "g:<group id>" */
    int64_t id;          /* the message */
    int64_t when;
    const char* chat;    /* the conversation's name */
    const char* sender;  /* who wrote it ("You" for me) */
    const char* body;    /* its words on one line ("Photo", "File: name") */
} okay_search_hit_info;
int okay_account_chat_search(okay_account* a, const char* query);
int okay_account_chat_search_hit(okay_account* a, int index, okay_search_hit_info* out);
/* Send a message of the open conversation again, as it is, to another conversation (`to_key`). */
int okay_account_chat_forward(okay_account* a, int64_t id, const char* to_key);
/* Open the direct chat with a friend (their friendship row, as okay_friend_info gives it). */
int okay_account_chat_start(okay_account* a, int64_t friend_row);
/* Make a group chat with friends (their friendship rows) and open it. */
int okay_account_group_create(okay_account* a, const char* title, const int64_t* friend_rows, int count);
/* A group's people (`key` "g:<id>"), the owner first. */
typedef struct okay_member_info {
    const char* id;   /* their account id */
    const char* name;
    int owner;        /* made the group */
    int me;
    int64_t last_read;   /* the newest message they have read in the group (a message is Seen by them when its id is at most this) */
} okay_member_info;
int okay_account_group_members_refresh(okay_account* a, const char* key);
int okay_account_group_member_count(okay_account* a);
int okay_account_group_member(okay_account* a, int index, okay_member_info* out);
/* The group's owner: rename it, add a friend (their friendship row), take someone out. Anyone: leave it. */
int okay_account_group_rename(okay_account* a, const char* key, const char* title);
int okay_account_group_add(okay_account* a, const char* key, int64_t friend_row);
int okay_account_group_remove(okay_account* a, const char* key, const char* member_id);
int okay_account_group_leave(okay_account* a, const char* key);

/* Report something to the moderators (the reports table): `kind` "user" (an account id), "message", "group_message",
 * "forum_thread", "forum_post", "server" or "market_item" (a number); `reason` one of okay_report_reason_key. okay_account_message says what
 * happened, honestly ("Report sent ..." only when the server took it). */
int okay_report_reason_count(void);
const char* okay_report_reason_key(int index);
const char* okay_report_reason_label(int index); /* "Spam or advertising" */
int okay_account_report(okay_account* a, const char* kind, const char* id, const char* reason, const char* note);
/* Block a player by account id, or by name when `account_id` is NULL or "" (a forum author): they are left out of every list
 * from then on. */
int okay_account_block(okay_account* a, const char* account_id, const char* name);
int okay_account_unblock(okay_account* a, const char* account_id);
int okay_account_is_blocked(okay_account* a, const char* account_id);

/* Forums (engine/src/CApi/Forums.cpp, okay::Forums): the sections (the first is the general board, id 0), each section's
 * threads, a thread's replies, votes (forum_votes), joining a section, editing and removing your own posts, and the
 * moderators' pin, lock and remove (docs/sql/forum_sections.sql: a section's moderators and admin, and staff). The votes,
 * joining, edits and moderation: since version 7. */
typedef struct okay_forum_section_info {
    int64_t id;
    const char* name;
    const char* description;
    int64_t threads;
    int64_t members;
    int joined;
    int banned;       /* I may not post here */
    int role;         /* OKAY_FORUM_ROLE_*: what I am in it */
    int can_moderate; /* I may pin, lock and remove posts here (its moderators, its admin, staff) */
    int64_t latest;   /* the newest post or reply in it (unix seconds; 0 = none) */
    int color;        /* the section's colour number (0..31, forum_sections.color) */
} okay_forum_section_info;
enum { OKAY_FORUM_ROLE_NONE = 0, OKAY_FORUM_ROLE_MEMBER = 1, OKAY_FORUM_ROLE_MODERATOR = 2, OKAY_FORUM_ROLE_ADMIN = 3 };
typedef struct okay_forum_thread_info {
    int64_t id;
    int64_t section;
    const char* title;
    const char* author;
    const char* body;
    int64_t when;
    int replies;
    int pinned;
    int locked;          /* no new replies */
    const char* author_id; /* the author's account id ("" when the server did not say) */
    int64_t score;       /* up votes minus down votes */
    int my_vote;         /* -1, 0 or 1 */
    int64_t latest;      /* the newest reply, or the post itself when it has none (unix seconds) */
    int mine;            /* I wrote it (I may edit and remove it) */
    int edited;          /* its author changed it (docs/sql/forum_edits.sql) */
    int can_moderate;    /* I may pin, lock and remove it */
} okay_forum_thread_info;
typedef struct okay_forum_post_info {
    int64_t id;
    const char* author;
    const char* body;
    int64_t when;
    const char* author_id;
    int64_t score;
    int my_vote;
    int mine;
    int edited;
    int can_remove;      /* mine, or I moderate its section */
} okay_forum_post_info;
int okay_account_forums_refresh(okay_account* a); /* the sections, every thread, the votes and reply counts */
int okay_account_forum_section_count(okay_account* a);
int okay_account_forum_section(okay_account* a, int index, okay_forum_section_info* out);
/* Pick a section's threads (pinned first, then the newest; OKAY_FORUM_ALL_SECTIONS = every section's); returns how many,
 * for okay_account_forum_thread. */
#define OKAY_FORUM_ALL_SECTIONS (-1)
int okay_account_forum_threads_in(okay_account* a, int64_t section);
int okay_account_forum_thread(okay_account* a, int index, okay_forum_thread_info* out);
/* One thread by id as the last refresh read it (its score and vote kept up to date by okay_account_forum_vote). */
int okay_account_forum_thread_get(okay_account* a, int64_t thread, okay_forum_thread_info* out);
int okay_account_forum_posts_refresh(okay_account* a, int64_t thread);
int okay_account_forum_post_count(okay_account* a);
int okay_account_forum_post(okay_account* a, int index, okay_forum_post_info* out);
int okay_account_forum_start_thread(okay_account* a, int64_t section, const char* title, const char* body);
int okay_account_forum_reply(okay_account* a, int64_t thread, const char* body);
/* Vote on a thread (post = 0) or on one of the open thread's replies: value 1 up, -1 down, 0 takes my vote back
 * (okay::Forums::Vote). The score and my vote change here when the server took it. */
int okay_account_forum_vote(okay_account* a, int64_t thread, int64_t post, int value);
/* Join (1) or leave (0) a section (okay::Forums::Join / Leave). */
int okay_account_forum_join(okay_account* a, int64_t section, int join);
/* Change my post's title and text, or my reply's text. OKAY_ERR_REFUSED with the reason in words when the server did not
 * let it change (a server without docs/sql/forum_edits.sql, or not mine). */
int okay_account_forum_edit_thread(okay_account* a, int64_t thread, const char* title, const char* body);
int okay_account_forum_edit_post(okay_account* a, int64_t post, const char* body);
/* Remove a thread or a reply: mine, or as a moderator. OKAY_ERR_REFUSED when the server removed nothing. */
int okay_account_forum_remove_thread(okay_account* a, int64_t thread);
int okay_account_forum_remove_post(okay_account* a, int64_t post);
/* Moderators: pin (on top of the section) or lock (no new replies) a thread, or undo it. OKAY_ERR_REFUSED when not allowed. */
int okay_account_forum_pin(okay_account* a, int64_t thread, int on);
int okay_account_forum_lock(okay_account* a, int64_t thread, int on);

/* Game servers (engine/src/CApi/Servers.cpp): the public listing (servers heartbeated in the last few minutes, busiest first)
 * for one game (NULL or "" = every game), then the favourites and servers played before that are not listed now (the
 * launcher's servers.cfg, shared/SavedServers.hpp). Join one with okay_launcher_join and its join_link. Pings, favourites,
 * history and who is playing: since version 7. */
typedef struct okay_game_server_info {
    const char* name;
    const char* game;
    const char* map;
    const char* region;
    const char* address;   /* "host:port" */
    const char* join_link; /* okay://join?... */
    const char* host_id;   /* the hosting account's id (for report and block; "" when the server did not say) */
    int players;
    int max_players;
    int password; /* it asks for a password */
    int dedicated;
    int ping_ms;           /* the round trip of the last ping (-1 = none yet) */
    int ping_state;        /* OKAY_PING_* */
    int favorite;          /* in my favourites (servers.cfg) */
    int64_t last_played;   /* when I last joined it from here or the launcher (unix seconds; 0 = never) */
    int listed;            /* 1 = in the public listing now; 0 = saved only (a favourite or played before) */
    int auth;              /* only signed-in OkaySpace accounts may join (its answer to the ping says) */
} okay_game_server_info;
enum { OKAY_PING_NONE = 0, OKAY_PING_WAITING = 1, OKAY_PING_ANSWERED = 2, OKAY_PING_NO_ANSWER = 3 };
int okay_account_servers_refresh(okay_account* a, const char* game);
int okay_account_server_count(okay_account* a);
int okay_account_server(okay_account* a, int index, okay_game_server_info* out);
/* Ping every server in the list over UDP (okay::ServerQueryRound, the launcher's server query: a round trip and the server's
 * own name, map and player count). It never waits: call okay_account_servers_ping_poll once a frame; it returns 1 while
 * answers are still awaited (about 1.5 seconds at most), 0 when done. OKAY_ERR_REFUSED in the browser (no UDP there). */
int okay_account_servers_ping(okay_account* a);
int okay_account_servers_ping_poll(okay_account* a);
/* Add a server to my favourites (on = 1) or take it off; servers.cfg, the launcher's list too. */
int okay_account_server_favorite(okay_account* a, int index, int on);
/* Put a server at the top of the servers played before (call it when joining). */
int okay_account_server_remember(okay_account* a, int index);
/* Who is playing on a server (okay::PlayerQueryRound): start it, then okay_account_server_players_poll once a frame (1 while
 * waiting); okay_account_server_players_state says OKAY_PING_ANSWERED once the list is there. */
typedef struct okay_server_player_info {
    const char* name;
    int score;
    float seconds; /* how long they have played this session */
} okay_server_player_info;
int okay_account_server_players(okay_account* a, int index);
int okay_account_server_players_poll(okay_account* a);
int okay_account_server_players_state(okay_account* a);
int okay_account_server_player_count(okay_account* a);
int okay_account_server_player(okay_account* a, int index, okay_server_player_info* out);

/* ---- the Marketplace and the Community showcase (engine/src/CApi/Marketplace.cpp) ------------------------------------ */

/* The launcher's Marketplace and Community showcase: okay::Workshop (the workshop_items and workshop_reviews tables, the
 * 'workshop' file bucket), the launcher's own filter, sort and showcase rules (launcher/PageLayout.hpp MarketMatches,
 * MarketSort, ShowcaseOrder, TopCreators) and its saved items (launcher.cfg's wish= lines); a seller's page is
 * okay_account_person_open (above). Browsing needs no account; Get, Save to the server, reviews,
 * reports and publishing need one. Listings by people you blocked are left out. Everything is free (the launcher sells
 * nothing). Strings belong to the account until its next call of this family. */
int okay_market_kind_count(void);
const char* okay_market_kind_key(int index);    /* "game", "template", "model", "texture", "sprite", "audio", "script", "tool", "scene" */
const char* okay_market_kind_label(int index);  /* one: "Full game", "3D model" */
const char* okay_market_kind_plural(int index); /* the category's name: "Games", "3D models" */
typedef struct okay_market_item_info {
    int64_t id;
    const char* title;
    const char* author;      /* the seller's name */
    const char* author_id;   /* their account id ("" when the server did not say): message, profile, block */
    const char* description;
    const char* kind;        /* a kind key; kind_index is its okay_market_kind_* index */
    int kind_index;
    const char* file_name;   /* the file Get downloads ("" = no file) */
    const char* status;      /* "approved", "pending" (in review), "rejected" */
    const char* review_note; /* why it was not approved */
    int64_t downloads;
    int64_t created;         /* unix seconds */
    float rating;            /* the average, 0 with no ratings */
    int rating_count;
    int featured;
    int mine;
    int saved;               /* in Saved (launcher.cfg) */
    int got;                 /* already downloaded into <data>/downloads */
    int can_get;             /* Get works on this device */
    const char* get_note;    /* why it does not, in plain words ("" when it does) */
} okay_market_item_info;
/* Read the listings and the ratings. OKAY_ERR when the server could not be reached (the last list is kept). */
int okay_account_market_refresh(okay_account* a);
/* 1 = a list has been read at least once. */
int okay_account_market_loaded(okay_account* a);
/* Which device Get is checked for: "windows" (a computer), "android", "ios" or "web"; NULL = this one. Tests and screenshots. */
int okay_account_market_set_platform(okay_account* a, const char* platform);
/* Pick listings for okay_account_market_item: `view` 0 Browse, 1 Your listings, 2 Saved; `kind` -1 every kind or an index;
 * `min_rating` 0 for any; `search` (title, description and seller; NULL or "" for none); `sort` 0 newest, 1 popular, 2 top
 * rated. Returns how many. */
int okay_account_market_query(okay_account* a, int view, int kind, float min_rating, const char* search, int sort);
/* The Community showcase: `view` 0 Featured, 1 New, 2 Popular, 3 Following (your friends' creations), 4 Your creations.
 * Returns how many, for okay_account_market_item. */
int okay_account_market_showcase(okay_account* a, int view);
/* One person's listings (by account id, else by name), for their profile. Returns how many. */
int okay_account_market_by(okay_account* a, const char* author_id, const char* author);
int okay_account_market_item(okay_account* a, int index, okay_market_item_info* out);
/* One listing by id (the item page). OKAY_ERR_NOT_FOUND when it is not listed (or not for you to see). */
int okay_account_market_find(okay_account* a, int64_t id, okay_market_item_info* out);
/* How many listings of a kind (-1: all) this person may see: the category chips' counts. */
int okay_account_market_kind_total(okay_account* a, int kind);
/* Save for later / take out of Saved (launcher.cfg's wish= lines, the launcher's list). */
int okay_account_market_save(okay_account* a, int64_t id, int on);
/* Get: download the listing's file into <data>/downloads (with the .okayasset note the editor's Files list reads) and count
 * the download. Blocks until the file is in. Refused in words when this device cannot use it. */
int okay_account_market_get(okay_account* a, int64_t id);
/* Where okay_account_market_get put the file ("" before one). */
const char* okay_account_market_got_path(okay_account* a);
/* Take one of your own listings off the Marketplace. */
int okay_account_market_remove(okay_account* a, int64_t id);
/* List something: upload `file` to OkaySpace and add the listing (`kind` a kind key). It goes live once a moderator approves it
 * on a server with reviews (okay_account_message says which). */
int okay_account_market_publish(okay_account* a, const char* title, const char* description, const char* kind, const char* file);
/* Top creators: everyone who listed something, by downloads, at most `max`. */
typedef struct okay_creator_info { const char* name; int64_t downloads; int creations; } okay_creator_info;
/* List a game for the devices named in `platforms` ("windows,android,ios,web", comma between): `package_kind` "windows_exe" (an
 * exported Windows program: Windows only) or "data" (a data-folder game, the only kind phones and the web run; NULL = "data").
 * The same check the server makes (okay::Workshop::PlatformFields) is made before anything is uploaded. */
int okay_account_market_publish_game(okay_account* a, const char* title, const char* description, const char* file,
                                     const char* platforms, const char* package_kind);
int okay_account_market_creators(okay_account* a, int max);
int okay_account_market_creator(okay_account* a, int index, okay_creator_info* out);
/* Reviews of one listing (newest first), and writing or deleting yours (1 to 5 stars). */
typedef struct okay_market_review_info { const char* reviewer; int rating; const char* body; int64_t when; int mine; } okay_market_review_info;
int okay_account_market_reviews_refresh(okay_account* a, int64_t id);
int okay_account_market_review_count(okay_account* a);
int okay_account_market_review(okay_account* a, int index, okay_market_review_info* out);
int okay_account_market_review_send(okay_account* a, int64_t id, int stars, const char* body);
int okay_account_market_review_delete(okay_account* a, int64_t id);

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
/* The request's body length in bytes (inside the function: an upload's body is the file's bytes and can hold NUL bytes, so
 * `body` is read for this many bytes, not up to the first NUL). */
size_t okay_http_request_body_size(const okay_http_reply* reply);

/* ---- the cloud: projects backed up to the account, and games shared to test ------------------------------------------ */
/* Since version 7 (okay_cloud_*, okay_share_*, okay_http_request_body_size). */

/* Project cloud sync through okay::projectsync::ProjectSync (okay/Platform/ProjectSync.hpp, docs/sql/project_sync.sql): a
 * project folder kept the same on every device of the person signed in, offline first. Only changed files go up or come
 * down (each file's SHA-256 against the last agreed list); a file changed on two devices keeps both copies (this device's
 * as "name.conflict-<device>.ext"); nothing is ever deleted (files the server removed go to .okaysync/trash/). Every call is
 * that code's; this part only carries its answers across (engine/src/CApi/Cloud.cpp). A call that talks to the server
 * blocks until it is done; `progress` (may be NULL) is called after each file with (user, done, total, path). */
typedef void (*okay_cloud_progress_fn)(void* user, int done, int total, const char* path);

enum {
    OKAY_CLOUD_NOT_BACKED_UP = 0, /* the folder is not linked to a cloud project */
    OKAY_CLOUD_SYNCED = 1,        /* nothing changed here since the last sync */
    OKAY_CLOUD_CHANGES = 2,       /* changes here wait to go up (or an offline queue waits) */
    OKAY_CLOUD_CONFLICT = 3       /* conflict copies are in the folder: the person chooses which version to keep */
};
/* What the folder says about its sync, without asking the server. */
typedef struct okay_cloud_status_info {
    int state;              /* OKAY_CLOUD_* */
    const char* project_id; /* the cloud project's id ("" when not backed up) */
    int64_t revision;       /* the revision the last sync agreed on (0 = never synced) */
    int changes;            /* files changed here since then (new, edited or deleted) */
    int conflicts;          /* conflict copies in the folder */
    int queued;             /* 1 = a sync was cut off or the device was offline: the changes wait in the queue */
} okay_cloud_status_info;
int okay_cloud_status(okay_account* a, const char* project_dir, okay_cloud_status_info* out);

/* What one sync did. */
typedef struct okay_cloud_sync_info {
    int ok;
    int offline;        /* no answer from the server: nothing was lost, the changes wait for the next sync */
    int64_t revision;   /* the project's revision afterwards */
    int uploaded, downloaded, deleted, trashed, merged;
    int conflicts;      /* conflict copies made by this sync */
    int skipped;        /* files left out (too big, a name the server cannot store, changed while syncing) */
} okay_cloud_sync_info;
/* Back up now: a folder not backed up yet gets a new cloud project called `name` (NULL or "" = the folder's name), then the
 * folder and the server are brought to the same files. OKAY_ERR with the reason in okay_account_message (offline:
 * okay_cloud_sync_info.offline is 1 and nothing is lost); OKAY_ERR_REFUSED when signed out. */
int okay_cloud_sync(okay_account* a, const char* project_dir, const char* name, okay_cloud_progress_fn progress, void* user,
                    okay_cloud_sync_info* out);

/* My cloud projects, most recently changed first (cloud_projects), for "Get from cloud". */
typedef struct okay_cloud_project_info {
    const char* id;
    const char* name;
    int64_t revision;
    int64_t updated; /* unix seconds */
} okay_cloud_project_info;
int okay_cloud_projects_refresh(okay_account* a);
int okay_cloud_project_count(okay_account* a);
int okay_cloud_project(okay_account* a, int index, okay_cloud_project_info* out);
/* Get from cloud: a new folder for the project in `parent_dir` (its name, made unique), linked to it and filled with its
 * files. Returns the folder (free it), or NULL with the reason in okay_account_message (nothing half-made is left behind). */
char* okay_cloud_download(okay_account* a, const char* project_id, const char* parent_dir, okay_cloud_progress_fn progress,
                          void* user);
/* The storage used: bytes in my cloud projects' files (each project's latest revision), and the server's limits. */
typedef struct okay_cloud_usage_info {
    int64_t bytes;           /* used */
    int64_t project_bytes;   /* the limit for one project (2 GB) */
    int64_t file_bytes;      /* the limit for one file (50 MB) */
    int projects;            /* cloud projects I have */
    int project_limit;       /* 50 */
} okay_cloud_usage_info;
int okay_cloud_usage(okay_account* a, okay_cloud_usage_info* out);
/* The conflict copies in a folder, one path per line ("" for none; free it). Then okay_cloud_resolve settles one:
 * OKAY_CLOUD_KEEP_OTHER keeps the version under the real name, OKAY_CLOUD_KEEP_MINE puts this copy under the real name,
 * OKAY_CLOUD_KEEP_BOTH keeps both (the copy becomes "name-<device>.ext"). What goes is moved to .okaysync/trash/, never
 * deleted; the next sync sends the result. */
enum { OKAY_CLOUD_KEEP_OTHER = 0, OKAY_CLOUD_KEEP_MINE = 1, OKAY_CLOUD_KEEP_BOTH = 2 };
char* okay_cloud_conflicts(okay_account* a, const char* project_dir);
int okay_cloud_resolve(okay_account* a, const char* project_dir, const char* copy_path, int keep);

/* Share to test (okay::TestSessions, okay/Platform/TestSessions.hpp, docs/sql/test_sessions.sql): a private 8-character code
 * (and its okay://play?code=... link) for one synced revision of a project. Friends who enter the code download that
 * snapshot (every file checked against its SHA-256) and play it in the app. The owner can stop sharing at any time; the
 * people they blocked never see it. */
typedef struct okay_share_info {
    int64_t id;
    const char* code;       /* "ABCD2345" */
    const char* link;       /* "okay://play?code=ABCD2345" */
    const char* title;
    const char* access;     /* "friends" (friends and people invited) or "code" (anyone with the code) */
    const char* owner_id;   /* the sharing account (for report and block) */
    const char* owner_name; /* filled by okay_share_join */
    int64_t revision;
    int64_t expires;        /* unix seconds */
    int live;               /* 1 = neither stopped nor expired */
    int mine;               /* 1 = I shared it */
} okay_share_info;
/* Share a project: it is backed up first (okay_cloud_sync), then that revision is shared. `access` "friends" or "code";
 * `hours` 1..720. A project holding program files (.dll .so .dylib .exe .apk .jar ..., or a PE / ELF / Mach-O / DEX file by its
 * first bytes: okay::projectsync::IsNativeCode) is refused with OKAY_ERR_REFUSED: shared games are data and our own scripts. */
int okay_share_create(okay_account* a, const char* project_dir, const char* title, const char* access, int hours,
                      okay_share_info* out);
/* Mine and those shared with me, newest first (people I blocked left out). */
int okay_share_refresh(okay_account* a);
int okay_share_count(okay_account* a);
int okay_share(okay_account* a, int index, okay_share_info* out);
/* Stop sharing now: the testers lose access to the files at once. */
int okay_share_stop(okay_account* a, int64_t id);
/* The code in what a person typed or tapped (a code, "abcd-2345", or an okay://play link): a string to free, NULL when
 * there is none. Needs no account. */
char* okay_share_code_of(const char* text);
/* Join with a code or link and download the game into a new folder in `parent_dir` (program files are never written: they
 * are left out and okay_account_message says so; a phone's cloud sync skips them too). Returns the folder (free it; play it with
 * okay_editor_open and play.start, in this process), or NULL with the reason in okay_account_message. `out` (may be NULL)
 * gets the session. */
char* okay_share_join(okay_account* a, const char* code_or_link, const char* parent_dir, okay_cloud_progress_fn progress,
                      void* user, okay_share_info* out);
/* Report a shared game to the moderators (the reports table: the person who shared it, with the code and title in the note),
 * `reason` one of okay_report_reason_key; and block the person who shared it (their shares leave the list). */
int okay_share_report(okay_account* a, int64_t id, const char* reason, const char* note);
int okay_share_block(okay_account* a, int64_t id);

/* ---- the app's own updates over the internet (engine/src/CApi/Updates.cpp; since version 7) ------------------------------ */

/* Everything comes from our own server, the Supabase project the account uses (never GitHub):
 *  - the app versions list, releases/app/versions.json with its signature (checked with the update key built in, exactly as
 *    the launcher checks its own list): per platform ("ios-test", "android", "web") the newest build, its notes, its file with
 *    size and SHA-256, and the oldest build still supported;
 *  - the app's content through Live Updates (game id "okayspace-app" in the game-content bucket): text, pictures, templates
 *    and a live config of switches and messages, signed and checked file by file, downloaded in the background, shown at the
 *    next start or a safe moment, rolled back when the app does not start twice with it.
 * The program itself is replaced only by the platform: iOS never lets an app download and run new program code (Apple's
 * rules), so the app opens the new .ipa's link; on Android the downloaded and checked .apk goes to the system installer,
 * which asks the person. In the browser ("web") everything is off: the page updates itself.
 * `version` and `build` are the running app's ("1.0.0", 42). The server: OKAY_APP_UPDATE_SERVER or app_update_server.txt
 * in the data folder (a "file://" folder for tests), else the account's server. */
typedef struct okay_updates okay_updates;
enum {
    OKAY_UPDATE_NONE = 0,        /* not checked yet */
    OKAY_UPDATE_CHECKING = 1,
    OKAY_UPDATE_UP_TO_DATE = 2,
    OKAY_UPDATE_AVAILABLE = 3,   /* a newer build is listed */
    OKAY_UPDATE_REQUIRED = 4,    /* this build is older than the oldest one still supported */
    OKAY_UPDATE_DOWNLOADING = 5,
    OKAY_UPDATE_READY = 6,       /* downloaded and its size and SHA-256 checked (Android) */
    OKAY_UPDATE_FAILED = 7,      /* `message` says why, in plain words */
    OKAY_UPDATE_OFF = 8          /* the browser version, or a build with no update server */
};
okay_updates* okay_updates_open(const char* data_dir, const char* platform, const char* version, int build);
void okay_updates_close(okay_updates* u);
/* Answer the requests with `fn` instead of the network (tests: a fake server), as okay_account_set_http. With wait = 0 the
 * function is called on the background thread that does the work. NULL = the network again. */
int okay_updates_set_http(okay_updates* u, okay_http_fn fn, void* user);
/* Another server ("https://..." or "file:///folder"; NULL keeps it) and update keys (hex, comma-separated; NULL keeps the
 * built-in ones, "" = none). Before the first check. */
int okay_updates_set_server(okay_updates* u, const char* server_url, const char* trusted_keys);
/* Read the app versions list: in the background (wait = 0; okay_updates_poll once a frame takes the answer) or now. */
int okay_updates_check(okay_updates* u, int wait);
int okay_updates_poll(okay_updates* u); /* 1 when a check or a download finished since the last call */
typedef struct okay_app_update_info {
    int state;          /* OKAY_UPDATE_* */
    int listed;         /* the list has a build for this platform (the fields below are about it) */
    const char* version;
    int build;
    const char* date;
    const char* notes;  /* what is new, plain text */
    const char* url;    /* the download (or its page) on our server */
    const char* sha256;
    int64_t size;
    const char* minimum;
    int minimum_build;
    float progress;     /* 0..1 while downloading */
    const char* message;
    const char* file;   /* the downloaded, checked package (READY) */
    int can_install;    /* 1 = the app downloads and installs it (Android); 0 = open the link (iOS and the rest) */
} okay_app_update_info;
int okay_updates_info(okay_updates* u, okay_app_update_info* out); /* strings stay until the next okay_updates_info */
/* Android: download the listed package into the data folder and check its size and SHA-256 (READY), or refuse it (FAILED). */
int okay_updates_download(okay_updates* u, int wait);
/* Android: hand the checked package to the system installer (the person confirms there). Elsewhere: open the download link
 * in the browser (iOS: Safari downloads the .ipa; it is installed with Sideloadly until the app is on TestFlight). */
int okay_updates_install(okay_updates* u);

/* The app's content (Live Updates). Start once when the app starts (the start-up guard, a waiting version applied, the
 * downloaded files and the live config read); tick once a frame (a background check every 30 minutes, the start marked good
 * after 5 seconds); check now (a pull to refresh); apply at a safe moment. */
int okay_updates_content_start(okay_updates* u);
int okay_updates_content_tick(okay_updates* u, float dt); /* 1 when a new content version was just applied */
int okay_updates_content_check(okay_updates* u, int wait);
int okay_updates_content_apply(okay_updates* u);          /* 1 when a waiting version was applied now */
int okay_updates_content_mark_good(okay_updates* u);
typedef struct okay_content_info {
    int state;          /* 0 off, 1 up to date, 2 checking, 3 downloading, 4 ready (waiting to apply), 5 offline, 6 failed */
    int64_t version;    /* the content version shown (0 = none downloaded) */
    int64_t pending;    /* a version downloaded and checked, waiting to be applied (0 = none) */
    float progress;
    int rolled_back;    /* this start rolled a version back (the app did not start with it twice) */
    const char* message;
} okay_content_info;
int okay_updates_content_info(okay_updates* u, okay_content_info* out);
/* The downloaded file for a content name ("home/whats-new.txt"), or NULL when the shown version has none. Free it. */
char* okay_updates_content_file(okay_updates* u, const char* name);
/* A live config value now ("app.message"), or NULL when it is not set. Free it. */
char* okay_updates_config(okay_updates* u, const char* key);

/* ---- Messages extras (ChatExtras.cpp): the list's typing and Sent / Delivered / Seen, and playing a voice message ---- */
typedef struct okay_chat_status {
    int typing;    /* the other person is typing to me now */
    int receipt;   /* Sent / Delivered / Seen of my newest message (OKAY_RECEIPT_*); 0 when it is theirs or there is none */
} okay_chat_status;
/* The newest message of a conversation in the list read last (okay_account_chats_refresh): its id and time, and whether I sent
   it. 1 when there is one. */
int okay_account_chat_last(okay_account* a, const char* key, int64_t* id, int64_t* when, int* mine);
/* A direct chat's other person (their account id): typing now, and my newest message's receipt when `last_id` is not 0 (the id
   and time okay_account_chat_last gave). Asks the server (a few requests): not for every frame. */
int okay_account_chat_status(okay_account* a, const char* peer_id, int64_t last_id, int64_t last_when, okay_chat_status* out);
/* A voice message's sound ("[Voice] m:ss <address>"): fetched once from this server's chat files into the account's folder; its
   path goes into `path_out` (cap bytes). Asks the server: not for every frame. */
int okay_account_voice_fetch(okay_account* a, const char* url, char* path_out, int cap);
/* Play a WAV clip from the start (one clip at a time: it replaces the one playing), pause or continue it, stop it. */
int okay_voice_play(const char* path);
int okay_voice_pause(int paused);
void okay_voice_stop(void);
/* This device's time zone: seconds east of UTC now ("tonight" and "tomorrow morning" in Send later). */
int okay_utc_offset_seconds(void);
/* Whether `path` is the clip playing (1), paused (2) or not (0), and how far it has played (0 to 1; 1 once it ended). */
int okay_voice_state(const char* path, float* position);

#ifdef __cplusplus
}
#endif

#endif /* OKAY_CAPI_OKAY_H */
