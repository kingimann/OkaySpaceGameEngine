//! A Rust program running a scene on the engine: it loads a scene, moves one object with the keyboard every frame (W A S D or
//! the arrows; the move is the engine's transform.set command) and quits on Escape.
//!   cargo run --example move_object -- [SCENE.okayscene] [OBJECT] [--headless --frames N]
use okay::Engine;
use std::path::PathBuf;

fn main() {
    let mut scene = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../examples/input/input_playground.okayscene");
    let mut object = String::new();
    let (mut headless, mut frames) = (false, 0);
    let mut args = std::env::args().skip(1);
    while let Some(a) = args.next() {
        match a.as_str() {
            "--headless" => headless = true,
            "--frames" => frames = args.next().and_then(|n| n.parse().ok()).unwrap_or(0),
            s if s.ends_with(".okayscene") => scene = PathBuf::from(s),
            s => object = s.to_string(),
        }
    }
    let mut e =
        if headless { Engine::headless(640, 360) } else { Engine::window("OkaySpace: a Rust program", 960, 540) }.unwrap_or_else(|err| {
            eprintln!("move_object: {}", err);
            std::process::exit(1)
        });
    if let Err(err) = e.load_scene(&scene) {
        eprintln!("move_object: {}", err);
        std::process::exit(1);
    }
    // The object to move (its name, path or id): the one named on the command line, else the scene's camera.
    let target = if object.is_empty() { "Main Camera".to_string() } else { object };
    if let Err(err) = e.position(&target) {
        eprintln!("move_object: {}", err);
        std::process::exit(1);
    }
    if headless {
        e.set_keys(&["d"]).unwrap();
    }
    let speed = 3.0f32;
    let ran = e
        .run(frames, |e, dt| {
            if e.key_pressed("escape") {
                return false;
            }
            let mut p = e.position(&target).unwrap_or([0.0; 3]);
            let axis = |pos: &str, neg: &str| (e.key_held(pos) as i32 - e.key_held(neg) as i32) as f32;
            p[0] += axis("d", "a") * speed * dt;
            p[2] += axis("s", "w") * speed * dt;
            let _ = e.set_position(&target, p);
            true
        })
        .unwrap();
    let p = e.position(&target).unwrap_or([0.0; 3]);
    println!("ran {} frames; {} is at ({:.2}, {:.2}, {:.2})", ran, target, p[0], p[1], p[2]);
}
