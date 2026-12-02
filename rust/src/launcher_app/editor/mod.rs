//! The Editor section: a project opened with the editor's own state (okay_editor_open) and edited with a finger. The Scene
//! view is the editor's camera and the engine's software picture (okay_view_*), tapped to select and dragged by its handles;
//! the object list is `scene.hierarchy`; Object Settings is `object.inspect` with each Part's `component.describe` ([`fields`]);
//! adding is `object.create` over the Scene view's add catalogue (`object.kinds`) and `prefab.instantiate` for Object
//! Templates; Undo and Redo are the editor's history; Play is the editor's Play (`play.start` / `play.step` / `play.stop`, the
//! scene put back unchanged); Save is `scene.save`, and autosave is the desktop editor's recovery copies. Every action is one
//! command of the editor: no editing is written again here. The drawing is in `screen` (the editor), `settings` (Object
//! Settings) and `start` (the Projects page and New project), the touch rules in [`touch`], where things go in [`layout`], what
//! a beginner is told in [`guide`], the drawn pictures in [`glyph`]; 2D (pictures, tile maps painted by finger, layers, one-tap
//! physics, animation) in [`twod`], [`tilemap`] and `twod_screen`.

pub mod fields;
pub mod glyph;
pub mod guide;
pub mod layout;
pub mod logic;
pub mod perf;
mod screen;
mod settings;
mod start;
pub mod tilemap;
pub mod touch;
pub mod twod;
mod twod_screen;

use crate::{ffi, json_string, Engine, Icon, Result, TextBox};
use fields::{Inspected, Schema};
use layout::Panel;
use std::collections::HashMap;
use std::path::{Path, PathBuf};

/// One object in the list.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Row {
    pub id: String,
    pub name: String,
    /// How deep below the scene's top it is (0 = a root object).
    pub depth: usize,
    /// Its type icon in the list, from its components ([`kind_icon`]).
    pub icon: Icon,
}

/// An object's type icon from its components' names (the editor's Hierarchy picks the same way: the first match wins):
/// camera, light, sound, text, sprite, a mesh (a sphere when its mesh says so); an object with children and nothing else is a
/// folder; anything else is an empty object.
pub fn kind_icon(components: &[String], has_children: bool, name: &str) -> Icon {
    let has = |w: &str| components.iter().any(|c| c.to_ascii_lowercase().contains(w));
    if has("camera") {
        Icon::Camera
    } else if has("light") {
        Icon::Light
    } else if has("audio") || has("sound") {
        Icon::Audio
    } else if has("text") {
        Icon::Text
    } else if has("sprite") || has("tilemap") {
        Icon::Sprite
    } else if has("mesh") || has("renderer") {
        if name.to_ascii_lowercase().contains("sphere") {
            Icon::Sphere
        } else {
            Icon::Cube
        }
    } else if has_children {
        Icon::Folder
    } else {
        Icon::Empty
    }
}

/// The handle set on the selected object.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Tool {
    #[default]
    Move,
    Rotate,
    Size,
}

impl Tool {
    pub const ALL: [Tool; 3] = [Tool::Move, Tool::Rotate, Tool::Size];
    pub fn label(self) -> &'static str {
        match self {
            Tool::Move => "Move",
            Tool::Rotate => "Rotate",
            Tool::Size => "Size",
        }
    }
    fn code(self) -> i32 {
        match self {
            Tool::Move => ffi::OKAY_TOOL_MOVE,
            Tool::Rotate => ffi::OKAY_TOOL_ROTATE,
            Tool::Size => ffi::OKAY_TOOL_SIZE,
        }
    }
}

/// Something the Add menu makes (`object.kinds`): an id object.create takes, or an Object Template's file.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AddItem {
    pub id: String,
    pub label: String,
    pub group: String,
    /// An Object Template (a prefab file in the project), placed with prefab.instantiate.
    pub template: bool,
}

/// Objects' list as drawn: which rows show (indexes into the list) and their rows.
pub type ObjectRows = (Vec<usize>, Vec<crate::launcher_app::kit::Row>);
/// The Add sheet's groups: each group's title and items.
pub type AddGroups = Vec<(String, Vec<AddItem>)>;
/// The Projects page's cards: each project, its picture and its "Edited ..." line.
pub type ProjectCards = Vec<(crate::Project, String, String)>;

/// A Part type Add Part offers (`component.types`, the addable ones).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PartType {
    pub name: String,
    pub category: String,
}

/// The running game while Play is on.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct PlayState {
    /// The log's last line read (log.read's "after").
    pub log_after: f64,
    /// The newest errors, for the list on the screen.
    pub errors: Vec<String>,
    /// The person closed the error list.
    pub errors_hidden: usize,
}

/// The handles' length on the screen, in points: long enough to grab with a finger.
pub const HANDLE_PX: f32 = 84.0;

/// A picker list open over the editor (Sheet::EditorChoice): a Part's property with a few named values.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Choice {
    pub path: String,
    pub label: String,
    pub options: Vec<String>,
    pub now: String,
}

/// A number being changed by a finger dragged across it (Object Settings): which one, where the finger went down, its value then
/// and now.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Scrub {
    pub key: String,
    pub x0: f32,
    pub start: f64,
    pub value: f64,
    /// Moved past a tap's slop: a drag, not a tap.
    pub moved: bool,
}

/// The sides the view can be looked at from (the view menu).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Side {
    Front,
    Side,
    Top,
}

impl Side {
    /// The camera's yaw and pitch (degrees) for this side: straight on, a little from above so the ground shows; straight down.
    pub fn angles(self) -> (f32, f32) {
        match self {
            Side::Front => (0.0, 12.0),
            Side::Side => (90.0, 12.0),
            Side::Top => (0.0, 89.0),
        }
    }
}

/// The turn (yaw and pitch) that takes a camera at (`yaw`, `pitch`) to (`to_yaw`, `to_pitch`), the short way round.
pub fn turn_to(yaw: f32, pitch: f32, to_yaw: f32, to_pitch: f32) -> (f32, f32) {
    let mut dy = (to_yaw - yaw) % 360.0;
    if dy > 180.0 {
        dy -= 360.0;
    } else if dy < -180.0 {
        dy += 360.0;
    }
    (dy, to_pitch - pitch)
}

#[derive(Default)]
pub struct EditorView {
    engine: Option<Engine>,
    /// The open project's name and folder (None = an empty scene, no project).
    pub project: Option<(String, PathBuf)>,
    pub rows: Vec<Row>,
    pub selected: Option<String>,
    pub can_undo: bool,
    pub can_redo: bool,
    pub unsaved: bool,
    /// The last action's outcome in words.
    pub message: String,
    pub tool: Tool,
    /// The phone's open panel under the Scene view.
    pub panel: Panel,
    /// The selected object as Object Settings shows it.
    pub inspected: Option<std::rc::Rc<Inspected>>,
    /// The text of Object Settings' fields while they are typed in (by field key); emptied when the object changes some
    /// other way, so they show the new values.
    pub fields: HashMap<String, TextBox>,
    schemas: HashMap<String, Vec<Schema>>,
    /// The Add menu, read when it opens.
    pub add_items: Vec<AddItem>,
    /// The scene is 2D (sprites, no meshes): one finger slides the view instead of turning it.
    pub is_2d: bool,
    pub part_types: Vec<PartType>,
    /// Add Part's list is open, and its search box.
    pub adding_part: bool,
    pub part_search: Option<TextBox>,
    /// Play is on.
    pub play: Option<PlayState>,
    /// Recovered work from last time waiting for an answer (how many copies).
    pub recovered: usize,
    /// Close was asked with unsaved work: the question shows.
    pub confirm_close: bool,
    pub touch: touch::ViewTouch,
    /// The picture: its size in points and its screen scale, its pixels, its version (a new one when anything changed), and
    /// whether it must be drawn again.
    picture_size: (i32, i32),
    picture_scale: f32,
    picture_pixels: (i32, i32),
    pub picture_version: u32,
    picture_stale: bool,
    pub overlay: Vec<f32>,
    /// Keys held by the on-screen controls while playing.
    pub held_keys: Vec<&'static str>,
    /// The app's clock at the last frame (Play's and autosave's time step).
    pub last_now: f64,
    /// The New project sheet: the templates, the name typed, the template chosen, and whether all templates show.
    pub templates: Vec<crate::Template>,
    pub new_name: Option<TextBox>,
    pub new_template: usize,
    pub all_templates: bool,
    /// The first-time tips, and the note with Undo at the bottom.
    pub tips: guide::Tips,
    pub snack: Option<guide::Snack>,
    /// Objects' search box.
    pub search: Option<TextBox>,
    /// Object Settings shows everything (else the common things first).
    pub more_settings: bool,
    /// The picker list open, the number being dragged, the number being typed (its key).
    pub choice: Option<Choice>,
    pub scrub: Option<Scrub>,
    pub typing: Option<String>,
    /// Snap to grid is on (editor.tools' snap, the desktop toolbar's switch).
    pub snap: bool,
    /// The view menu (Front, Side, Top, Show everything) is open.
    pub view_menu: bool,
    /// Where the selected object's buttons, the view menu and the note were drawn last frame (a press there is not a tap on
    /// the scene).
    pub ctx_rect: Option<layout::R>,
    pub menu_rect: Option<layout::R>,
    pub snack_rect: Option<layout::R>,
    /// The editor's own time per frame and screen (OKAY_PERF_DUMP); kept when a project closes.
    pub perf: perf::Perf,
    perf_checked: bool,
    /// Bumped when the object list or the Add menu changes: what is built from them is built again.
    pub rows_version: u32,
    pub add_version: u32,
    /// Objects' rows as drawn (by list version, search and selection), the Add sheet's groups (by menu version and columns).
    pub objects_memo: perf::Memo<(u32, String, Option<String>), ObjectRows>,
    pub add_memo: perf::Memo<(u32, usize), AddGroups>,
    /// Autosave's clock (moved on only between drags), and Play's frame count (the log is read now and then).
    autosave_clock: perf::IdleClock,
    play_frames: u32,
    /// The Projects page's list (by its refresh and a time bucket).
    pub projects_memo: perf::Memo<(u32, i64), ProjectCards>,
    pub projects_version: u32,
    /// The Create page's menu of one project (Open, Rename, Duplicate, Delete), shown in the More sheet.
    pub project_menu: Option<ProjectMenu>,
    /// 2D: painting a tile map, the picture and animation panels, the layers list, the photo picker ([`twod`]).
    pub twod: twod::TwoD,
    /// The selected object's logic (its Visual Script) while it is open over the editor ([`logic`]).
    pub logic: Option<logic::Logic>,
}

/// A project's menu on the Create page: which one (its place in the launcher's list, its name and folder), the new name
/// being typed, and whether Delete was tapped once (a second tap deletes).
#[derive(Clone, Debug, Default)]
pub struct ProjectMenu {
    pub index: usize,
    pub name: String,
    pub dir: String,
    pub renaming: Option<TextBox>,
    pub confirm_delete: bool,
}

impl EditorView {
    pub fn is_open(&self) -> bool {
        self.engine.is_some()
    }

    /// Open a project (its own scene), or with None an empty scene. The one open before is closed.
    pub fn open(&mut self, project: Option<(&str, &Path)>) -> Result<()> {
        self.open_with(project, None)
    }

    /// [`EditorView::open`] with autosave into `recovery` (a folder): work a crashed or unsaved run left there is offered
    /// ([`EditorView::recovered`]).
    pub fn open_with(&mut self, project: Option<(&str, &Path)>, recovery: Option<&Path>) -> Result<()> {
        self.close();
        let mut e = Engine::editor(project.map(|(_, d)| d), None)?;
        self.recovered = match recovery {
            Some(dir) => e.autosave_start(dir, 30.0).unwrap_or(0),
            None => 0,
        };
        let _ = e.view_frame_selected();
        self.is_2d = e.automation("object.kinds", "{}").ok().and_then(|a| a.number("data.is2D")) == Some(1.0);
        self.snap = e.automation("editor.tools", "{}").ok().and_then(|a| a.number("data.snap")) == Some(1.0);
        self.engine = Some(e);
        self.project = project.map(|(n, d)| (n.to_string(), d.to_path_buf()));
        self.message.clear();
        self.reload()
    }

    pub fn close(&mut self) {
        let tool = self.tool;
        let perf = std::mem::take(&mut self.perf);
        let perf_checked = self.perf_checked;
        *self = EditorView { tool, perf, perf_checked, ..Default::default() };
    }

    fn run(&mut self, command: &str, args: &str) -> Result<crate::Answer> {
        match self.engine.as_mut() {
            Some(e) => e.automation(command, args)?.into_result(),
            None => Err(crate::Error { code: crate::ffi::OKAY_ERR_ARGUMENT, message: "No project is open.".into() }),
        }
    }

    /// Read the object list, the selection, the undo history and Object Settings again; the picture is drawn again.
    pub fn reload(&mut self) -> Result<()> {
        let tree = self.run("scene.hierarchy", "{}")?;
        let mut rows = Vec::new();
        flatten(&tree, "data.objects", 0, &mut rows);
        if rows != self.rows {
            self.rows = rows;
            self.rows_version = self.rows_version.wrapping_add(1); // Objects' list is built again
        }
        let sel = self.run("editor.selection", "{}")?;
        let selected = sel.text("data.primary").filter(|s| !s.is_empty() && s != "null");
        if selected != self.selected {
            self.fields.clear();
            self.adding_part = false;
        }
        self.selected = selected;
        let h = self.run("undo.history", "{}")?;
        self.can_undo = h.number("data.canUndo") == Some(1.0);
        self.can_redo = h.number("data.canRedo") == Some(1.0);
        self.unsaved = h.number("data.unsaved") == Some(1.0);
        self.inspect();
        self.picture_stale = true;
        Ok(())
    }

    /// Object Settings for the selection (`object.inspect`, each Part type's `component.describe` read once).
    fn inspect(&mut self) {
        let Some(id) = self.selected.clone() else {
            self.inspected = None;
            return;
        };
        let Ok(a) = self.run("object.inspect", &format!("{{\"object\":{}}}", json_string(&id))) else {
            self.inspected = None;
            return;
        };
        let mut wanted = Vec::new();
        while let Some(t) = a.text(&format!("data.components.{}.type", wanted.len())) {
            wanted.push(t);
        }
        for t in wanted {
            if !self.schemas.contains_key(&t) {
                let s = self.run("component.describe", &format!("{{\"type\":{}}}", json_string(&t))).map(|d| fields::read_schema(&d));
                self.schemas.insert(t, s.unwrap_or_default());
            }
        }
        let schemas = &self.schemas;
        self.inspected = fields::read_inspected(&a, |t| schemas.get(t).cloned().unwrap_or_default()).map(std::rc::Rc::new);
    }

    fn act(&mut self, command: &str, args: &str, done: &str) -> bool {
        let r = self.run(command, args);
        let ok = r.is_ok();
        self.message = match r {
            Ok(_) => done.to_string(),
            Err(e) => e.message,
        };
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
        ok
    }

    /// A change typed into Object Settings: the fields keep what was typed (the rest is read again).
    fn edit(&mut self, command: &str, args: &str) -> bool {
        let keep = std::mem::take(&mut self.fields);
        let ok = self.act(command, args, "");
        self.fields = keep;
        ok
    }

    /// Select an object by id (a tap on its row).
    pub fn select(&mut self, id: &str) -> bool {
        let args = format!("{{\"objects\":[{}]}}", json_string(id));
        let ok = self.act("editor.select", &args, "");
        self.message.clear();
        ok
    }
    /// Add what the Add menu offers: an object.create kind, or an Object Template's file. It is selected.
    pub fn add(&mut self, item: &AddItem) -> bool {
        if let Some(done) = self.add_2d(item) {
            return done; // a picture, a tile map (twod_screen.rs)
        }
        // both go where the camera looks, on clear ground (EditorState::SettleSpawn)
        let ok = if item.template {
            self.act("prefab.instantiate", &format!("{{\"path\":{}}}", json_string(&item.id)), "")
        } else {
            self.act("object.create", &format!("{{\"kind\":{}}}", json_string(&item.id)), "")
        };
        if ok {
            self.note(&guide::added_note(&item.label, self.is_2d), true);
        }
        ok
    }
    /// A note at the bottom (with Undo when `undo`), in place of a toast.
    fn note(&mut self, text: &str, undo: bool) {
        self.message.clear();
        self.snack = Some(guide::Snack::new(text, undo, self.last_now));
    }
    /// The note's Undo: the last step taken back, the note gone.
    pub fn undo_from_note(&mut self) {
        self.snack = None;
        self.undo();
    }
    /// The selected object's name, as Objects lists it.
    pub fn selected_name(&self) -> Option<String> {
        let id = self.selected.as_ref()?;
        self.rows.iter().find(|r| &r.id == id).map(|r| r.name.clone())
    }
    /// Read what the Add menu offers (object.kinds: the shapes, lights, camera, sprites, and the project's Object Templates).
    pub fn read_add_items(&mut self) {
        let Ok(a) = self.run("object.kinds", "{}") else { return };
        self.is_2d = a.number("data.is2D") == Some(1.0);
        let mut items = Vec::new();
        for i in 0.. {
            let at = format!("data.kinds.{}", i);
            let Some(id) = a.text(&format!("{}.id", at)) else { break };
            let label = a.text(&format!("{}.label", at)).unwrap_or_else(|| id.clone());
            let group = a.text(&format!("{}.group", at)).unwrap_or_default();
            items.push(AddItem { id, label, group, template: false });
        }
        for i in 0.. {
            let at = format!("data.prefabs.{}", i);
            let Some(path) = a.text(&format!("{}.path", at)) else { break };
            let label = a.text(&format!("{}.label", at)).unwrap_or_else(|| path.clone());
            items.push(AddItem { id: path, label, group: "Object Templates".into(), template: true });
        }
        if self.is_2d {
            items.extend(twod_screen::add_items_2d()); // a picture from the phone or the project, a tile map
        }
        if items != self.add_items {
            self.add_items = items;
            self.add_version = self.add_version.wrapping_add(1);
        }
    }
    /// Delete the selected object (and what is below it).
    pub fn delete_selected(&mut self) -> bool {
        let Some(id) = self.selected.clone() else {
            self.message = "Tap an object first.".into();
            return false;
        };
        let name = self.rows.iter().find(|r| r.id == id).map(|r| r.name.clone()).unwrap_or_default();
        let ok = self.act("object.delete", &format!("{{\"objects\":[{}]}}", json_string(&id)), "");
        if ok {
            self.note(&format!("Deleted {}.", name), true);
        }
        ok
    }
    /// Duplicate the selected object: the copy sits next to it and is selected.
    pub fn duplicate_selected(&mut self) -> bool {
        let Some(id) = self.selected.clone() else {
            self.message = "Tap an object first.".into();
            return false;
        };
        let ok = self.act("object.duplicate", &format!("{{\"object\":{}}}", json_string(&id)), "");
        if ok {
            let name = self.selected_name().unwrap_or_default();
            self.note(&format!("Made a copy: {}.", name), true);
        }
        ok
    }
    /// Drop to ground: the selected object rests on the ground or on what is under it.
    pub fn drop_selected(&mut self) -> bool {
        let r = match self.engine.as_mut() {
            Some(e) => e.view_drop(),
            None => return false,
        };
        let ok = r.is_ok();
        self.message = match r {
            Ok(()) => "Dropped to the ground.".into(),
            Err(e) => format!("Could not drop it: {}", e.message),
        };
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
        ok
    }
    /// Snap to grid on or off (editor.tools: the same switch as the desktop toolbar's).
    pub fn set_snap(&mut self, on: bool) {
        if self.run("editor.tools", &format!("{{\"snap\":{}}}", on)).is_ok() {
            self.snap = on;
            self.message = if on { "Snap to grid is on: moves land on the grid." } else { "Snap to grid is off." }.into();
        }
    }
    /// Look at the scene from one side (the view menu).
    pub fn look_from(&mut self, side: Side) {
        let Some(e) = self.engine.as_mut() else { return };
        if let Ok(c) = e.view_camera() {
            let (ty, tp) = side.angles();
            let (dy, dp) = turn_to(c[3], c[4], ty, tp);
            let _ = e.view_orbit(dy, dp);
            self.picture_stale = true;
        }
    }
    /// Show everything in the scene (the selection stays).
    pub fn show_everything(&mut self) {
        let keep = self.selected.clone();
        let _ = self.run("editor.select", "{\"objects\":[]}");
        self.frame_selected();
        if let Some(id) = keep {
            let _ = self.run("editor.select", &format!("{{\"objects\":[{}]}}", json_string(&id)));
        }
    }
    /// Physics on (the scene's rigid body Part added) or off (removed).
    pub fn set_physics(&mut self, on: bool) -> bool {
        let Some(o) = self.inspected.clone() else { return false };
        let (kind, has) = fields::physics(&o, self.is_2d);
        if on == has {
            return true;
        }
        if on {
            self.add_part(kind)
        } else {
            let p = o.parts.iter().find(|p| p.kind == "Rigidbody2D" || p.kind == "Rigidbody3D").map(|p| (p.kind.clone(), p.index));
            match p {
                Some((k, i)) => self.remove_part(&k, i),
                None => false,
            }
        }
    }
    pub fn undo(&mut self) -> bool {
        let ok = self.act("undo.undo", "{}", "Undone.");
        self.paint_refresh(); // a tile map being painted shows its cells as they are now
        ok
    }
    pub fn redo(&mut self) -> bool {
        let ok = self.act("undo.redo", "{}", "Redone.");
        self.paint_refresh();
        ok
    }
    /// Save the scene into the project.
    pub fn save(&mut self) -> bool {
        if self.project.is_none() {
            self.message = "This scene is not in a project, so it cannot be saved. Make one with New project.".into();
            return false;
        }
        self.act("scene.save", "{}", "Saved.")
    }

    // ---- Object Settings ----

    pub fn rename(&mut self, name: &str) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        if name.trim().is_empty() {
            return false;
        }
        self.edit("object.rename", &format!("{{\"object\":{},\"name\":{}}}", json_string(&id), json_string(name.trim())))
    }
    pub fn set_active(&mut self, on: bool) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        self.act("object.set_active", &format!("{{\"object\":{},\"active\":{}}}", json_string(&id), on), "")
    }
    /// Position (0), Rotation (1) or Size (2) of the selection, as three numbers.
    pub fn set_transform(&mut self, which: usize, v: [f64; 3]) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        let key = ["position", "rotation", "scale"][which.min(2)];
        let vals: Vec<String> = v.iter().map(|n| fields::fmt_num(*n)).collect();
        self.edit("transform.set", &format!("{{\"object\":{},\"{}\":[{}]}}", json_string(&id), key, vals.join(",")))
    }
    /// A Part's property through the property table (component.set: checked, clamped, one undo step). `value` is JSON.
    pub fn set_property(&mut self, path: &str, value: &str) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        self.edit("component.set", &format!("{{\"object\":{},\"path\":{},\"value\":{}}}", json_string(&id), json_string(path), value))
    }
    /// The Part types Add Part offers (read once).
    pub fn read_part_types(&mut self) {
        if !self.part_types.is_empty() {
            return;
        }
        let Ok(a) = self.run("component.types", "{}") else { return };
        let mut v = Vec::new();
        for i in 0.. {
            let at = format!("data.types.{}", i);
            let Some(name) = a.text(&format!("{}.name", at)) else { break };
            if a.number(&format!("{}.addable", at)) != Some(1.0) || name == "Transform" {
                continue;
            }
            v.push(PartType { name, category: a.text(&format!("{}.category", at)).unwrap_or_default() });
        }
        v.sort_by(|a, b| a.category.cmp(&b.category).then(a.name.cmp(&b.name)));
        self.part_types = v;
    }
    pub fn add_part(&mut self, kind: &str) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        let ok = self.act(
            "component.add",
            &format!("{{\"object\":{},\"type\":{}}}", json_string(&id), json_string(kind)),
            &format!("Added {}.", fields::spaced(kind)),
        );
        self.adding_part = false;
        ok
    }
    pub fn remove_part(&mut self, kind: &str, index: usize) -> bool {
        let Some(id) = self.selected.clone() else { return false };
        self.act(
            "component.remove",
            &format!("{{\"object\":{},\"type\":{},\"index\":{}}}", json_string(&id), json_string(kind), index),
            &format!("Removed {}.", fields::spaced(kind)),
        )
    }

    // ---- the Scene view ----

    /// The picture for a view of `w` x `h` points on a screen of `scale` pixels per point, drawn again when something
    /// changed (every frame while playing, and until it is sharp after the camera moved): its pixels when they are new
    /// (empty when the picture already shown is still right), their size, and its version. The overlay
    /// ([`EditorView::overlay`]) is worked out with it, in points.
    pub fn picture(&mut self, w: i32, h: i32, scale: f32) -> (&[u32], i32, i32, u32) {
        let playing = self.play.is_some();
        let fresh = self.picture_stale || playing || self.picture_size != (w, h) || self.picture_scale != scale;
        let tool = self.tool.code();
        let (pw, ph) = self.picture_pixels;
        let Some(e) = self.engine.as_mut() else { return (&[], pw, ph, self.picture_version) };
        if !fresh {
            return (&[], pw, ph, self.picture_version);
        }
        self.picture_stale = false;
        self.picture_size = (w, h);
        self.picture_scale = scale;
        let t0 = std::time::Instant::now();
        let (pixels, len, pw, ph, sharp, new) = match e.view_render_scaled(w, h, scale.clamp(0.25, 8.0), playing) {
            Ok(p) => (p.pixels.as_ptr(), p.pixels.len(), p.width, p.height, p.sharp, p.new),
            Err(_) => return (&[], pw, ph, self.picture_version),
        };
        // drawn with fewer pixels while the camera moves: ask again next frame, until the still view comes back sharp
        if !sharp && !playing {
            self.picture_stale = true;
        }
        // the overlay (in points) for the selection and tool as they are now; it does not draw, so the pixels stay put
        e.view_overlay(tool, HANDLE_PX, &mut self.overlay);
        self.perf.raster_ms += t0.elapsed().as_secs_f64() * 1000.0;
        if !new {
            return (&[], pw, ph, self.picture_version);
        }
        self.picture_pixels = (pw, ph);
        self.picture_version = self.picture_version.wrapping_add(1);
        (unsafe { std::slice::from_raw_parts(pixels, len) }, pw, ph, self.picture_version)
    }
    /// The timing (OKAY_PERF_DUMP read the first time).
    pub fn perf(&mut self) -> &mut perf::Perf {
        if !self.perf_checked {
            self.perf = perf::Perf::from_env();
            self.perf_checked = true;
        }
        &mut self.perf
    }
    /// The picture must be drawn again (the camera or the scene changed).
    pub fn stale(&mut self) {
        self.picture_stale = true;
    }

    pub fn orbit(&mut self, yaw: f32, pitch: f32) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.view_orbit(yaw, pitch);
            self.picture_stale = true;
        }
    }
    pub fn pan(&mut self, dx: f32, dy: f32) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.view_pan(dx, dy);
            self.picture_stale = true;
        }
    }
    pub fn zoom(&mut self, factor: f32) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.view_zoom(factor);
            self.picture_stale = true;
        }
    }
    /// Look at the selected object (nothing selected: everything).
    pub fn frame_selected(&mut self) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.view_frame_selected();
            self.picture_stale = true;
        }
    }
    /// A tap on the view at (x, y) (picture pixels): select what is there, or nothing.
    pub fn pick(&mut self, x: f32, y: f32) {
        let Some(e) = self.engine.as_mut() else { return };
        if let Err(err) = e.view_pick(x, y) {
            self.message = err.message;
        }
        if let Err(err) = self.reload() {
            self.message = err.message;
        }
    }
    pub fn handle_at(&mut self, x: f32, y: f32) -> bool {
        let tool = self.tool.code();
        self.engine.as_mut().is_some_and(|e| e.view_handle_at(tool, HANDLE_PX, x, y).is_some())
    }
    pub fn drag_begin(&mut self, x: f32, y: f32) -> bool {
        let tool = self.tool.code();
        let Some(e) = self.engine.as_mut() else { return false };
        let Some(axis) = e.view_handle_at(tool, HANDLE_PX, x, y) else { return false };
        match e.view_drag_begin(tool, axis, x, y) {
            Ok(()) => true,
            Err(err) => {
                self.message = err.message;
                false
            }
        }
    }
    pub fn drag_move(&mut self, x: f32, y: f32) {
        if let Some(e) = self.engine.as_mut() {
            if e.view_drag_move(x, y).is_ok() {
                self.picture_stale = true;
            }
        }
    }
    /// The finger lifted (`keep`: one undo step) or the drag was cancelled.
    pub fn drag_end(&mut self, keep: bool) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.view_drag_end(keep);
            self.fields.clear();
            if let Err(err) = self.reload() {
                self.message = err.message;
            }
        }
    }

    // ---- Play ----

    /// Start Play: the scene is put aside and runs as the game.
    pub fn play_start(&mut self) -> bool {
        if self.play.is_some() {
            return true;
        }
        let after = self.run("log.read", "{\"max\":1}").ok().and_then(|a| a.number("data.last")).unwrap_or(0.0);
        match self.run("play.start", "{}") {
            Ok(_) => {
                self.play = Some(PlayState { log_after: after, ..Default::default() });
                self.picture_stale = true;
                true
            }
            Err(e) => {
                self.message = format!("Play did not start: {}", e.message);
                false
            }
        }
    }
    /// One frame of the game (`dt` seconds), with the keys the on-screen controls hold and the finger as the mouse (game
    /// pixels and whether it is down; None = not on the game).
    pub fn play_frame(&mut self, dt: f32, finger: Option<(f32, f32, bool)>) {
        if self.play.is_none() {
            return;
        }
        let keys: Vec<String> = self.held_keys.iter().map(|k| json_string(k)).collect();
        let mut args = format!("{{\"frames\":1,\"dt\":{},\"keys\":[{}]", fields::fmt_num(dt.clamp(0.001, 0.1) as f64), keys.join(","));
        if let Some((x, y, down)) = finger {
            args += &format!(
                ",\"mouse\":{{\"x\":{},\"y\":{},\"buttons\":[{}]}}",
                fields::fmt_num(x as f64),
                fields::fmt_num(y as f64),
                if down { "0" } else { "" }
            );
        }
        args.push('}');
        let r = self.run("play.step", &args);
        let quit = r.as_ref().map(|a| a.number("data.quit") == Some(1.0)).unwrap_or(false);
        // the newest errors (scripts, missing files), read every few frames
        let after = self.play.as_ref().map(|p| p.log_after).unwrap_or(0.0);
        let n = self.play_frames;
        self.play_frames = n.wrapping_add(1);
        let log = if perf::reads_log(n) || quit {
            self.run("log.read", &format!("{{\"after\":{},\"level\":\"error\",\"max\":20}}", fields::fmt_num(after)))
        } else {
            Err(crate::Error { code: 0, message: String::new() })
        };
        if let Some(p) = self.play.as_mut() {
            if let Err(e) = &r {
                if !p.errors.contains(&e.message) {
                    p.errors.push(e.message.clone());
                }
            }
            if let Ok(a) = log {
                p.log_after = a.number("data.last").unwrap_or(p.log_after);
                for i in 0.. {
                    let Some(t) = a.text(&format!("data.lines.{}.text", i)) else { break };
                    if !p.errors.contains(&t) {
                        p.errors.push(t);
                    }
                }
                let n = p.errors.len();
                if n > 20 {
                    p.errors.drain(..n - 20);
                    p.errors_hidden = p.errors_hidden.min(20);
                }
            }
        }
        self.picture_stale = true;
        if quit {
            self.play_stop();
            self.message = "The game ended.".into();
        }
    }
    /// Stop Play: the scene comes back as it was before.
    pub fn play_stop(&mut self) {
        if self.play.take().is_none() {
            return;
        }
        self.held_keys.clear();
        let was = self.selected.clone();
        if let Err(e) = self.run("play.stop", "{}") {
            self.message = e.message;
        }
        if let Some(id) = was {
            // the scene came back as it was: so does the selection (when the object is still there)
            let _ = self.run("editor.select", &format!("{{\"objects\":[{}]}}", json_string(&id)));
        }
        self.fields.clear();
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
    }

    // ---- trying it without fingers ----

    /// Steps run once a project opens, for screenshots and tries on a desktop (the OKAY_APP_EDITOR variable, steps joined by
    /// ';'): `select:NAME` (an object by name or path), `panel:objects` / `panel:settings`, `tool:move|rotate|size`,
    /// `focus`, `orbit:YAW,PITCH`, `play`, `add:KIND` (an Add item by id or label), `delete`, `tips:N` (that tip card; any
    /// other value hides them), `more` (Object Settings' More settings open), `view` (the view menu open), `thumb` (the Projects page's picture written now), `choice:PART.PROPERTY` (its picker list open). A step that does
    /// not apply says why in [`EditorView::message`].
    pub fn try_steps(&mut self, steps: &str) {
        for step in steps.split(';').map(str::trim).filter(|s| !s.is_empty()) {
            let (what, arg) = step.split_once(':').unwrap_or((step, ""));
            match what {
                // the logic editor's steps (logic.rs) while it is open, and `logic` to open it
                _ if (what == "logic" || self.logic.is_some()) && self.logic_try_step(what, arg) => {}
                "select" => {
                    let id = self
                        .run("scene.find", &format!("{{\"name\":{}}}", json_string(arg)))
                        .ok()
                        .and_then(|a| a.text("data.objects.0.id"));
                    if !self.select(id.as_deref().unwrap_or(arg)) {
                        self.message = format!("OKAY_APP_EDITOR: no object called {}", arg);
                    }
                }
                "panel" => {
                    self.panel = match arg {
                        "objects" => Panel::Objects,
                        "settings" => Panel::Settings,
                        _ => Panel::None,
                    }
                }
                "tool" => {
                    self.tool = match arg {
                        "rotate" => Tool::Rotate,
                        "size" => Tool::Size,
                        _ => Tool::Move,
                    };
                    self.picture_stale = true;
                }
                "focus" => self.frame_selected(),
                "orbit" => {
                    let n: Vec<f32> = arg.split(',').filter_map(|v| v.trim().parse().ok()).collect();
                    if n.len() == 2 {
                        self.orbit(n[0], n[1]);
                    }
                }
                "play" => {
                    self.play_start();
                }
                "add" => {
                    self.read_add_items();
                    let item = self.add_items.iter().find(|i| i.id == arg || i.label.eq_ignore_ascii_case(arg)).cloned();
                    match item {
                        Some(i) => {
                            self.add(&i);
                        }
                        None => self.message = format!("OKAY_APP_EDITOR: nothing to add called {}", arg),
                    }
                }
                "delete" => {
                    self.delete_selected();
                }
                "tips" => self.tips.card = arg.parse().ok().filter(|i: &usize| *i < guide::TIPS.len()),
                "more" => self.more_settings = arg != "off",
                "view" => self.view_menu = true,
                "thumb" => {} // the app keeps the project's picture (App::open_in_editor)
                "choice" => {
                    // the picker list of a choice property of the selection ("Light.type"); the app opens it
                    let found = self.inspected.as_ref().and_then(|o| {
                        o.parts.iter().find_map(|part| {
                            part.props.iter().find_map(|p| match (&p.schema.kind, &p.value) {
                                (fields::Kind::Choice(opts), fields::Value::Text(now)) if part.path(&p.schema.name) == arg => {
                                    Some(Choice {
                                        path: arg.to_string(),
                                        label: p.schema.label.clone(),
                                        options: opts.clone(),
                                        now: fields::choice_now(opts, now),
                                    })
                                }
                                _ => None,
                            })
                        })
                    });
                    match found {
                        Some(c) => self.choice = Some(c),
                        None => self.message = format!("OKAY_APP_EDITOR: no choice called {}", arg),
                    }
                }
                _ if self.try_step_2d(what, arg) => {} // 2D steps (twod_screen.rs)
                _ => self.message = format!("OKAY_APP_EDITOR: unknown step {}", what),
            }
        }
    }

    // ---- autosave ----

    /// Once a frame: autosave's clock.
    pub fn tick(&mut self, dt: f32) {
        let busy = self.touch.busy() || self.scrub.is_some();
        if let (Some(e), Some(t)) = (self.engine.as_mut(), self.autosave_clock.step(dt, busy)) {
            let t0 = std::time::Instant::now();
            // a copy is written between drags, never in the middle of one
            if e.autosave_tick(t) && self.perf.on() {
                self.perf.add("autosave-write", t0.elapsed().as_secs_f64() * 1000.0);
            }
        }
    }
    /// The app goes to the background: a recovery copy now.
    pub fn autosave_now(&mut self) {
        if let Some(e) = self.engine.as_mut() {
            let _ = e.autosave_now();
        }
    }
    /// A picture of the editor's view into `path` (the Projects page's thumbnail).
    pub fn save_thumbnail(&mut self, path: &Path, w: i32, h: i32) -> Result<()> {
        match self.engine.as_mut() {
            Some(e) => {
                let r = e.view_save_png(path, w, h);
                self.picture_stale = true;
                r
            }
            None => Err(crate::Error { code: crate::ffi::OKAY_ERR_ARGUMENT, message: "No project is open.".into() }),
        }
    }
    /// Bring back (or delete) the work last time left.
    pub fn answer_recovered(&mut self, restore: bool) {
        let Some(e) = self.engine.as_mut() else { return };
        let r = e.autosave_answer(restore);
        self.recovered = self.recovered.saturating_sub(1);
        self.message = match r {
            Ok(()) if restore => "Your unsaved work is back. Save to keep it.".into(),
            Ok(()) => "Deleted the recovered copy.".into(),
            Err(err) => format!("Could not bring it back: {}", err.message),
        };
        if let Err(err) = self.reload() {
            self.message = err.message;
        }
    }
}

/// The tree under `path` (an array of {id, name, children}) as rows, depth first.
fn flatten(a: &crate::Answer, path: &str, depth: usize, out: &mut Vec<Row>) {
    for i in 0.. {
        let at = format!("{}.{}", path, i);
        let Some(id) = a.text(&format!("{}.id", at)) else { break };
        let name = a.text(&format!("{}.name", at)).unwrap_or_default();
        let mut components = Vec::new();
        while let Some(c) = a.text(&format!("{}.components.{}", at, components.len())) {
            // a component is a name, or an object with its type
            let c = a.text(&format!("{}.components.{}.type", at, components.len())).unwrap_or(c);
            components.push(c);
        }
        let has_children = a.text(&format!("{}.children.0.id", at)).is_some();
        let icon = kind_icon(&components, has_children, &name);
        out.push(Row { id, name, depth, icon });
        flatten(a, &format!("{}.children", at), depth + 1, out);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Answer;

    #[test]
    fn a_tree_becomes_indented_rows() {
        let a = Answer {
            json: r#"{"ok":true,"data":{"objects":[{"id":"a","name":"Root","children":[{"id":"b","name":"Child","children":[]}]},{"id":"c","name":"Other","children":[]}]}}"#.into(),
        };
        let mut rows = Vec::new();
        flatten(&a, "data.objects", 0, &mut rows);
        let got: Vec<(&str, usize)> = rows.iter().map(|r| (r.name.as_str(), r.depth)).collect();
        assert_eq!(got, [("Root", 0), ("Child", 1), ("Other", 0)]);
        assert_eq!(rows[0].icon, Icon::Folder);
        assert_eq!(rows[1].icon, Icon::Empty);
    }

    #[test]
    fn type_icons_from_components() {
        let a = Answer {
            json: r#"{"ok":true,"data":{"objects":[{"id":"a","name":"Main Camera","components":["Transform","Camera"],"children":[]},{"id":"b","name":"Ball","components":[{"type":"MeshRenderer"}],"children":[]}]}}"#.into(),
        };
        let mut rows = Vec::new();
        flatten(&a, "data.objects", 0, &mut rows);
        assert_eq!(rows[0].icon, Icon::Camera);
        assert_eq!(rows[1].icon, Icon::Cube);
        let c = |v: &[&str]| v.iter().map(|s| s.to_string()).collect::<Vec<_>>();
        assert_eq!(kind_icon(&c(&["Transform", "MeshRenderer"]), false, "Sphere"), Icon::Sphere);
        assert_eq!(kind_icon(&c(&["PointLight"]), false, "x"), Icon::Light);
        assert_eq!(kind_icon(&c(&["AudioSource"]), false, "x"), Icon::Audio);
        assert_eq!(kind_icon(&c(&["Transform"]), true, "x"), Icon::Folder);
        assert_eq!(kind_icon(&c(&["Transform"]), false, "x"), Icon::Empty);
    }

    #[test]
    fn the_view_turns_the_short_way_to_a_side() {
        assert_eq!(turn_to(10.0, 30.0, 0.0, 12.0), (-10.0, -18.0));
        assert_eq!(turn_to(350.0, 0.0, 10.0, 0.0), (20.0, 0.0));
        assert_eq!(turn_to(-170.0, 0.0, 170.0, 0.0), (-20.0, 0.0));
        assert_eq!(Side::Top.angles().1, 89.0);
        assert_eq!(Side::Side.angles().0 - Side::Front.angles().0, 90.0);
    }

    #[test]
    fn nothing_open_says_so() {
        let mut v = EditorView::default();
        assert!(!v.is_open());
        assert!(!v.undo());
        assert_eq!(v.message, "No project is open.");
        assert!(!v.delete_selected());
        assert_eq!(v.message, "Tap an object first.");
        assert_eq!(v.picture(10, 10, 3.0).0.len(), 0);
        assert!(!v.play_start());
    }
}
