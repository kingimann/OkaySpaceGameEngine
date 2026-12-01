//! The `okay` library on the engine, headless: a repository scene loaded, objects made and moved, keys fed, the frame loop
//! moving an object from Rust each frame, a picture, and Automation commands by name with JSON (round 2's route into the
//! editor: scene.hierarchy runs here; object.create is the editor's command and answers "not here" until the editor library
//! hands its host over).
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

#[test]
fn loads_a_scene_from_the_repository() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).expect("engine");
    e.load_scene(&repo().join("examples/input/input_playground.okayscene")).expect("scene loads");
    assert!(e.object_count() > 1);
    let err = e.load_scene(&repo().join("no/such.okayscene")).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::Failed);
    assert!(err.message.contains("such.okayscene"), "{}", err.message);
}

#[test]
fn objects_and_transforms() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).unwrap();
    e.empty_scene("Rust").unwrap();
    let cube = e.create_object("Cube").unwrap();
    assert_eq!(e.find("Cube"), Some(cube));
    assert_eq!(e.find("Nobody"), None);
    assert_eq!(e.name(cube).unwrap(), "Cube");
    let long = "x".repeat(300);
    let o = e.create_object(&long).unwrap();
    assert_eq!(e.name(o).unwrap(), long); // longer than the first buffer: asked again with room
    e.set_position(cube, [1.0, 2.0, 3.0]).unwrap();
    assert_eq!(e.position(cube).unwrap(), [1.0, 2.0, 3.0]);
    e.set_rotation(cube, [0.0, 45.0, 0.0]).unwrap();
    assert!((e.rotation(cube).unwrap()[1] - 45.0).abs() < 1e-3);
    e.set_scale(cube, [2.0, 1.0, 0.5]).unwrap();
    assert_eq!(e.scale(cube).unwrap(), [2.0, 1.0, 0.5]);
    e.destroy(cube).unwrap();
    assert!(e.step(1.0 / 60.0).unwrap());
    assert_eq!(e.find("Cube"), None);
    assert_eq!(e.position(cube).unwrap_err().kind(), ErrorKind::NotFound);
}

#[test]
fn keyboard_moves_an_object_each_frame() {
    let _turn = turn();
    let mut e = Engine::headless(160, 90).unwrap();
    e.empty_scene("Rust").unwrap();
    let player = e.create_object("Player").unwrap();
    e.set_keys(&["d"]).unwrap();
    let frames = e
        .run(10, |e, _dt| {
            let mut p = e.position(player).unwrap();
            if e.key_held("d") {
                p[0] += 0.5;
            }
            e.set_position(player, p).unwrap();
            true
        })
        .unwrap();
    assert_eq!(frames, 10);
    // The first frame runs before the first step has read the keys; the other nine move.
    assert_eq!(e.position(player).unwrap()[0], 4.5);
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
    e.load_scene(&repo().join("examples/input/input_playground.okayscene")).unwrap();
    let out = std::env::temp_dir().join(format!("okay_rust_scene_{}.png", std::process::id()));
    e.capture_png(&out, 80, 45).unwrap();
    let bytes = std::fs::read(&out).unwrap();
    assert_eq!(&bytes[..4], b"\x89PNG");
    let _ = std::fs::remove_file(&out);
}

#[test]
fn automation_commands_by_name() {
    let _turn = turn();
    let mut e = Engine::headless(64, 64).unwrap();
    e.empty_scene("Auto").unwrap();
    e.create_object("Lamp").unwrap();
    let h = e.automation("scene.hierarchy", "{}").unwrap();
    assert!(h.starts_with("{\"ok\":true") && h.contains("Lamp"), "{}", h);
    let c = e.automation("object.create", "{\"kind\":\"cube\",\"name\":\"Made\"}").unwrap();
    assert!(c.starts_with("{\"ok\":false"), "{}", c); // the editor's command (round 2 plugs the editor's host in)
    assert_eq!(e.automation("scene.hierarchy", "{oops").unwrap_err().kind(), ErrorKind::Argument);
    let list = Engine::automation_list("scene.");
    assert!(list.contains("\"scene.hierarchy\""), "{}", list);
}
