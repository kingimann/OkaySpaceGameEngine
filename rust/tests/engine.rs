//! The `okay` library on the engine, headless: a repository scene loaded, objects and transforms through the engine's
//! Automation commands (the one route; no second copy), keys fed, the frame loop moving an object from Rust each frame, a
//! picture, and the editor's state (okay_editor_open) with the editor's commands, undo and save.
use okay::{Engine, ErrorKind};
use std::path::PathBuf;
use std::sync::Mutex;

/// The engine is one per process and its input and clock are global: these tests take turns (cargo runs tests on threads).
static ONE_AT_A_TIME: Mutex<()> = Mutex::new(());
fn turn() -> std::sync::MutexGuard<'static, ()> {
    ONE_AT_A_TIME.lock().unwrap_or_else(|p| p.into_inner())
}

fn repo() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("..")
}
fn playground() -> PathBuf {
    repo().join("examples/input/input_playground.okayscene")
}

#[test]
fn loads_a_scene_from_the_repository() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).expect("engine");
    e.load_scene(&playground()).expect("scene loads");
    let info = e.automation("scene.info", "{}").unwrap();
    assert!(info.number("data.objects").unwrap() > 1.0, "{}", info.json);
    let err = e.load_scene(&repo().join("no/such.okayscene")).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::Failed);
    assert!(err.message.contains("such.okayscene"), "{}", err.message);
}

#[test]
fn transforms_through_automation() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).unwrap();
    e.load_scene(&playground()).unwrap();
    e.set_position("Main Camera", [1.0, 2.0, 3.0]).unwrap();
    assert_eq!(e.position("Main Camera").unwrap(), [1.0, 2.0, 3.0]);
    e.set_rotation("Main Camera", [0.0, 45.0, 0.0]).unwrap();
    assert!((e.rotation("Main Camera").unwrap()[1] - 45.0).abs() < 1e-3);
    assert_eq!(e.position("Nobody").unwrap_err().kind(), ErrorKind::NotFound);
    // The editor's commands are not in a plain engine.
    assert_eq!(e.create_object("cube", "Made").unwrap_err().kind(), ErrorKind::Refused);
}

#[test]
fn keyboard_moves_an_object_each_frame() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).unwrap();
    e.load_scene(&playground()).unwrap();
    e.set_position("Main Camera", [0.0, 0.0, 0.0]).unwrap();
    e.set_keys(&["d"]).unwrap();
    let frames = e
        .run(10, |e, _dt| {
            let mut p = e.position("Main Camera").unwrap();
            if e.key_held("d") {
                p[0] += 0.5;
            }
            e.set_position("Main Camera", p).unwrap();
            true
        })
        .unwrap();
    assert_eq!(frames, 10);
    // The first frame runs before the first step has read the keys; the other nine move.
    assert_eq!(e.position("Main Camera").unwrap()[0], 4.5);
    assert!(e.key_held("d") && !e.key_pressed("d"));
    assert_eq!(e.set_keys(&["notakey"]).unwrap_err().kind(), ErrorKind::Argument);
    e.quit();
    assert!(!e.step(0.016).unwrap());
}

#[test]
fn a_panic_in_the_frame_function_stays_in_rust() {
    let _turn = turn();
    let mut e = Engine::headless(64, 64).unwrap();
    let r = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let _ = e.run(5, |_, _| panic!("from the frame"));
    }));
    assert!(r.is_err());
    assert!(e.step(0.016).unwrap()); // the engine is still fine
}

#[test]
fn picture_of_the_scene() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).unwrap();
    e.load_scene(&playground()).unwrap();
    let out = std::env::temp_dir().join(format!("okay_rust_scene_{}.png", std::process::id()));
    e.capture_png(&out, 80, 45).unwrap();
    let bytes = std::fs::read(&out).unwrap();
    assert_eq!(&bytes[..4], b"\x89PNG");
    let _ = std::fs::remove_file(&out);
}

#[test]
fn automation_answers() {
    let _turn = turn();
    let mut e = Engine::headless(64, 64).unwrap();
    e.empty_scene("Auto").unwrap();
    let h = e.automation("scene.hierarchy", "{}").unwrap();
    assert!(h.ok() && h.json.contains("Main Camera"), "{}", h.json);
    assert_eq!(e.automation("scene.hierarchy", "{oops").unwrap_err().kind(), ErrorKind::Argument);
    let list = Engine::automation_list("scene.");
    assert!(list.contains("\"scene.hierarchy\""), "{}", list);
}

#[test]
fn the_editor_creates_undoes_and_saves() {
    let _turn = turn();
    let proj = std::env::temp_dir().join(format!("okay_rust_editor_{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&proj);
    std::fs::create_dir_all(proj.join("Assets")).unwrap();
    std::fs::write(proj.join("project.okayproj"), "engine_version=2.900.0\n").unwrap();
    let mut ed = Engine::editor(Some(&proj), None).expect("editor");
    let h = ed.automation("scene.hierarchy", "{}").unwrap();
    assert!(h.ok(), "{}", h.json);
    let id = ed.create_object("cube", "Made").unwrap();
    assert!(!id.is_empty());
    ed.set_position(&id, [1.0, 2.0, 3.0]).unwrap();
    assert_eq!(ed.position("Made").unwrap(), [1.0, 2.0, 3.0]);
    assert!(ed.automation("undo.undo", "{}").unwrap().ok()); // the move
    assert!(ed.automation("undo.undo", "{}").unwrap().ok()); // the cube
    assert!(!ed.automation("scene.hierarchy", "{}").unwrap().json.contains("Made"));
    assert!(ed.automation("undo.redo", "{\"steps\":2}").unwrap().ok());
    assert_eq!(ed.position("Made").unwrap(), [1.0, 2.0, 3.0]);
    let saved = proj.join("Assets").join("Saved.okayscene");
    let args = format!("{{\"path\":{}}}", okay::json_string(&saved.to_string_lossy()));
    assert!(ed.automation("scene.save", &args).unwrap().ok());
    drop(ed);
    let mut again = Engine::editor(Some(&proj), Some(&saved)).unwrap();
    assert_eq!(again.position("Made").unwrap(), [1.0, 2.0, 3.0]);
    again.delete_object("Made").unwrap();
    assert_eq!(again.position("Made").unwrap_err().kind(), ErrorKind::NotFound);
    drop(again);
    let _ = std::fs::remove_dir_all(&proj);
}
