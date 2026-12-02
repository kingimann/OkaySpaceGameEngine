//! The Editor section's model ([`okay::launcher_app::editor::EditorView`]) on the editor's own commands, through the Engine C
//! interface: objects added, selected, deleted, undone and redone; and a whole round of touch editing on a project made from a
//! template (the Scene view's picture, a tap, a handle's drag as one undo step, Object Settings, Parts, Play and Stop, Save,
//! and autosave's recovery copy brought back).
mod common;
use common::turn;
use okay::launcher_app::editor::{AddItem, EditorView};
use std::fs;

fn kind(id: &str) -> AddItem {
    AddItem { id: id.into(), label: id.into(), group: String::new(), template: false }
}

#[test]
fn the_editor_section_edits_through_the_editors_commands() {
    let _t = turn();
    let dir = std::env::temp_dir().join(format!("okay_rust_editor_view_{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    let mut v = EditorView::default();
    v.open(None).expect("an empty scene");
    assert!(v.is_open());
    let start = v.rows.len();
    assert!(!v.can_undo);
    assert!(v.add(&kind("cube")), "{}", v.message);
    // the note at the bottom says it, with Undo (not a toast)
    assert!(v.message.is_empty());
    let note = v.snack.clone().expect("a note after an add");
    assert!(note.text.starts_with("Added cube.") && note.undo, "{:?}", note);
    assert_eq!(v.rows.len(), start + 1);
    let cube = v.rows.iter().find(|r| r.name == "Cube").expect("a Cube row").id.clone();
    assert_eq!(v.selected.as_deref(), Some(cube.as_str()), "a new object is selected");
    assert!(v.can_undo);
    assert!(v.add(&kind("empty")));
    let empty = v.rows.iter().find(|r| r.name == "GameObject").unwrap().id.clone();
    assert!(v.select(&cube));
    assert_eq!(v.selected.as_deref(), Some(cube.as_str()));
    assert!(v.delete_selected(), "{}", v.message);
    assert!(v.rows.iter().all(|r| r.id != cube));
    assert_eq!(v.snack.as_ref().map(|s| s.text.as_str()), Some("Deleted Cube."));
    // the list is built again only after a change: the version moved with the delete, and not with a selection alone
    let ver = v.rows_version;
    assert!(v.select(&empty));
    assert_eq!(v.rows_version, ver);
    v.undo_from_note(); // the note's Undo
    assert!(v.snack.is_none());
    assert_ne!(v.rows_version, ver);
    assert!(v.rows.iter().any(|r| r.id == cube), "the note's Undo brings it back");
    assert!(v.redo());
    assert!(v.undo());
    assert!(v.rows.iter().any(|r| r.id == cube), "undo brings it back");
    assert!(v.can_redo);
    assert!(v.redo());
    assert!(v.rows.iter().all(|r| r.id != cube));
    assert!(v.rows.iter().any(|r| r.id == empty));
    assert!(!v.select("no-such-id"));
    v.close();
    assert!(!v.is_open());
    let _ = fs::remove_dir_all(&dir);
}

/// The whole round on the engine: a project made from a template, opened, a shape added, tapped in the picture, moved by
/// its handle (one undo step), its Parts changed through Object Settings, played and stopped, saved, and the work an
/// unsaved close left brought back by autosave.
#[test]
fn edit_a_project_like_a_finger_would() {
    let _t = turn();
    let base = std::env::temp_dir().join(format!("okay_app_editor_{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&base);
    std::fs::create_dir_all(&base).unwrap();
    let mut launcher = okay::Launcher::open(Some(&base)).unwrap();
    let dir = launcher.create_project("Touch Game", Some("Empty")).unwrap();
    assert!(dir.join("Assets").is_dir());
    assert!(launcher.projects().iter().any(|p| p.name == "Touch Game"));
    let rec = base.join("Recovery");
    let mut v = EditorView::default();
    v.open_with(Some(("Touch Game", &dir)), Some(&rec)).unwrap();
    assert_eq!(v.recovered, 0);
    v.read_add_items();
    let cube = v.add_items.iter().find(|i| i.id == "mesh:Cube").cloned().expect("the add menu offers a cube");
    assert!(v.add_items.iter().any(|i| i.group == "Lights"));
    assert!(v.add(&cube));
    let id = v.selected.clone().unwrap();
    assert!(v.unsaved && v.can_undo);
    // the picture with the cube in the middle; a tap on empty space clears the selection, a tap on the cube selects it
    v.frame_selected();
    // the camera just moved: drawn at 1 pixel per point first, then sharp (2 per point here) once it has been still a moment
    let (px, w, h, ver) = v.picture(120, 90, 2.0);
    assert_eq!((px.len(), w, h), (120 * 90, 120, 90));
    assert!(ver > 0);
    assert!(!v.overlay.is_empty());
    // until it is sharp, a call gives nothing new (still settling, nothing changed) or the sharp picture (on a busy
    // machine the first picture can take longer than the settle time itself)
    let start = std::time::Instant::now();
    let ver2 = loop {
        let (px, w, h, ver2) = v.picture(120, 90, 2.0);
        if !px.is_empty() {
            assert_eq!((px.len(), w, h), (240 * 180, 240, 180));
            break ver2;
        }
        assert_eq!((w, h), (120, 90));
        assert!(start.elapsed().as_secs() < 5, "never came back sharp");
        std::thread::sleep(std::time::Duration::from_millis(20));
    };
    assert!(ver2 > ver);
    assert_eq!(v.picture(120, 90, 2.0).0.len(), 0); // sharp and nothing changed: no new pixels
    v.pick(2.0, 2.0);
    assert_eq!(v.selected, None);
    assert!(v.inspected.is_none());
    v.pick(60.0, 45.0);
    assert_eq!(v.selected.as_deref(), Some(id.as_str()));
    // drag the X handle's end to the right
    v.picture(120, 90, 1.0);
    let tip =
        v.overlay.chunks(okay::ffi::OKAY_VIEW_RECORD).find(|r| r[0] as i32 == okay::ffi::OKAY_VIEW_TIP_X).map(|r| (r[1], r[2])).unwrap();
    assert!(v.handle_at(tip.0, tip.1));
    assert!(v.drag_begin(tip.0, tip.1));
    v.drag_move(tip.0 + 20.0, tip.1);
    v.drag_end(true);
    let moved = v.inspected.as_ref().unwrap().position[0];
    assert!(moved > 0.01);
    assert!(v.undo());
    assert!(v.inspected.as_ref().unwrap().position[0].abs() < 1e-4);
    assert!(v.redo());
    // Object Settings: rename, size, a Part's value, add and remove a Part
    assert!(v.rename("Crate"));
    assert_eq!(v.inspected.as_ref().unwrap().name, "Crate");
    assert!(v.set_transform(2, [2.0, 1.0, 1.0]));
    assert_eq!(v.inspected.as_ref().unwrap().size, [2.0, 1.0, 1.0]);
    v.read_part_types();
    assert!(v.part_types.iter().any(|t| t.name == "Light"));
    assert!(v.add_part("Light"));
    let light = v.inspected.as_ref().unwrap().parts.iter().find(|p| p.kind == "Light").cloned().unwrap();
    let intensity = light.props.iter().find(|p| p.schema.name == "intensity").unwrap();
    assert!(matches!(intensity.value, okay::launcher_app::editor::fields::Value::Numbers(_)));
    assert!(v.set_property(&light.path("intensity"), "2.5"));
    let parts = &v.inspected.as_ref().unwrap().parts;
    let now = parts.iter().find(|p| p.kind == "Light").unwrap().props.iter().find(|p| p.schema.name == "intensity").unwrap();
    assert_eq!(now.value, okay::launcher_app::editor::fields::Value::Numbers(vec![2.5]));
    assert!(v.remove_part("Light", 0));
    assert!(!v.inspected.as_ref().unwrap().parts.iter().any(|p| p.kind == "Light"));
    // Play and Stop: the scene comes back as it was
    let before = v.rows.clone();
    assert!(v.play_start());
    v.held_keys = vec!["w"];
    v.play_frame(1.0 / 60.0, Some((10.0, 10.0, true)));
    let (px, w, h, _) = v.picture(80, 60, 1.0);
    assert!(w > 0 && h > 0 && w <= 80 && px.len() == (w * h) as usize); // playing: drawn every frame, at most 1 per point here
    v.play_stop();
    assert!(v.play.is_none() && v.held_keys.is_empty());
    assert_eq!(v.rows, before);
    // Save, then an unsaved change closed away comes back from the recovery copy
    assert!(v.save());
    assert!(!v.unsaved);
    assert!(v.duplicate_selected());
    v.autosave_now();
    v.close();
    let mut w = EditorView::default();
    w.open_with(Some(("Touch Game", &dir)), Some(&rec)).unwrap();
    assert_eq!(w.recovered, 1);
    let n = w.rows.len();
    w.answer_recovered(true);
    assert_eq!(w.rows.len(), n + 1);
    assert!(w.unsaved);
    drop(w);
    let _ = std::fs::remove_dir_all(&base);
}

/// Logic by touch on the engine: the selected object gets its Visual Script (Logic), a recipe goes on it, a block is added
/// and joined, a wire made and taken away, a value typed, Undo, and Play runs it (held right arrow moves the object).
#[test]
fn logic_on_an_object_like_a_finger_would() {
    let _t = turn();
    let base = std::env::temp_dir().join(format!("okay_app_logic_{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&base);
    std::fs::create_dir_all(&base).unwrap();
    let mut launcher = okay::Launcher::open(Some(&base)).unwrap();
    let dir = launcher.create_project("Logic Game", Some("Empty")).unwrap();
    let mut v = EditorView::default();
    v.open(Some(("Logic Game", &dir))).unwrap();
    assert!(!v.logic_open(), "nothing selected");
    assert!(v.add(&kind("mesh:Cube")));
    assert!(v.logic_open(), "{}", v.message);
    let path = v.logic.as_ref().unwrap().path.clone();
    assert!(path.ends_with(".okayvs") && std::path::Path::new(&path).is_file());
    assert!(v.logic.as_ref().unwrap().graph.blocks.is_empty());
    // the recipes, the first four for a phone game first
    v.logic_recipes();
    let names: Vec<String> = v.logic.as_ref().unwrap().recipes.iter().map(|r| r.name.clone()).collect();
    assert_eq!(names[0], "Move with arrow keys");
    assert_eq!(names[3], "Restart when falling");
    // the fourth in the phone's order is not the fourth of the model's list: it goes by name
    assert!(v.logic_add_recipe(3), "{}", v.message);
    assert_eq!(v.logic.as_ref().unwrap().graph.blocks.len(), 1);
    assert_eq!(v.logic.as_ref().unwrap().graph.blocks[0].kind, "QbRule");
    assert!(v.logic_undo());
    assert!(v.logic.as_ref().unwrap().graph.blocks.is_empty());
    assert!(v.logic_add_recipe(3), "{}", v.message);
    assert!(v.logic_add_recipe(1), "{}", v.message);
    let g = &v.logic.as_ref().unwrap().graph;
    assert_eq!(g.blocks.len(), 2);
    assert!(g.blocks[1].y >= g.blocks[0].y + g.blocks[0].size().1, "the second recipe goes under the first as drawn");
    assert!(v.logic_undo() && v.logic_undo());
    assert!(v.logic_add_recipe(0), "{}", v.message);
    assert_eq!(v.logic.as_ref().unwrap().graph.blocks.len(), 1);
    let qb = &v.logic.as_ref().unwrap().graph.blocks[0];
    assert_eq!(qb.kind, "QbMoveWithKeys");
    assert!(qb.inputs.iter().any(|p| !p.choices.is_empty()), "the Keys field is a choice");
    // On Start, then Print joined to it (the selected block)
    v.logic_try_step("palette", "");
    v.logic_palette();
    assert!(v.logic.as_ref().unwrap().topics.len() > 10);
    assert!(!v.logic.as_ref().unwrap().rows.is_empty());
    v.logic.as_mut().unwrap().selected = None;
    assert!(v.logic_add_block("OnStart", "On Start"));
    let start = v.logic.as_ref().unwrap().selected.unwrap();
    assert!(v.logic_add_block("Print", "Print"), "{}", v.message);
    let g = &v.logic.as_ref().unwrap().graph;
    assert_eq!(g.blocks.len(), 3);
    assert_eq!(g.wires.len(), 1, "joined to On Start");
    let print = v.logic.as_ref().unwrap().selected.unwrap();
    let w = g.wires[0];
    assert_eq!((w.from, w.to), (start, print));
    // a tap on the wire takes it away; Undo brings it back
    assert!(v.logic_cut_wire(w));
    assert!(v.logic.as_ref().unwrap().graph.wires.is_empty());
    assert!(v.logic_undo());
    assert_eq!(v.logic.as_ref().unwrap().graph.wires.len(), 1);
    // a value typed on Print's input, a copy, a delete
    assert!(v.logic_set_value(print, 0, "Hello"));
    let p = v.logic.as_ref().unwrap().graph.block(print).unwrap().clone();
    assert_eq!(p.inputs[0].value, "Hello");
    assert!(v.logic_duplicate(print));
    assert_eq!(v.logic.as_ref().unwrap().graph.blocks.len(), 4);
    let copy = v.logic.as_ref().unwrap().selected.unwrap();
    assert!(v.logic_delete(copy));
    assert_eq!(v.logic.as_ref().unwrap().graph.blocks.len(), 3);
    // a block moved by a finger stays where it was let go
    assert!(v.logic_place(print, 500.0, 300.0));
    let p = v.logic.as_ref().unwrap().graph.block(print).unwrap().clone();
    assert_eq!((p.x, p.y), (500.0, 300.0));
    // Play: the held right arrow moves the cube
    assert!(v.play_start());
    v.held_keys = vec!["d", "right"];
    for _ in 0..20 {
        v.play_frame(1.0 / 60.0, None);
    }
    let x = v.logic_object_position().unwrap()[0];
    assert!(x > 0.5, "moved {}", x);
    v.play_stop();
    v.logic_close();
    assert!(v.logic.is_none());
    drop(v);
    let _ = std::fs::remove_dir_all(&base);
}
