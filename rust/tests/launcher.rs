//! The `okay` library's launcher part and the okay-launcher program's --headless text, on a temporary data folder laid out
//! as the OkaySpace launcher's (an exported game, a project, an installed version, news, launcher.cfg).
use okay::{ErrorKind, Launcher};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn write(p: &Path, text: &str) {
    fs::create_dir_all(p.parent().unwrap()).unwrap();
    fs::write(p, text).unwrap();
}

fn fixture(tag: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("okay_rust_launcher_{}_{}", tag, std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    let game = dir.join("games").join("Starfall");
    write(&game.join("Starfall"), "MZ");
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(game.join("Starfall"), fs::Permissions::from_mode(0o755)).unwrap();
    }
    #[cfg(windows)]
    {
        fs::rename(game.join("Starfall"), game.join("Starfall.exe")).unwrap();
    }
    write(&game.join("Data").join("game.okayconfig"), "title=Starfall\n");
    write(&game.join("Data").join("Main.okayscene"), "{}");
    write(&dir.join("Projects/Moss/Assets/Moss.okayscene"), "{}");
    write(&dir.join("Projects/Moss/project.okayproj"), "engine_version=2.900.0\n");
    write(&dir.join("news.cfg"), "v\tv2.910.0\nl\t- Faster start\nl\tNew Versions page\n");
    write(&dir.join("launcher.cfg"), "theme=2\n");
    let editor = if cfg!(windows) { "OkayEngine.exe" } else { "OkayEngine" };
    write(&dir.join("Versions/2.899.0/Tools").join(editor), "editor");
    dir
}

#[test]
fn reads_the_launchers_data() {
    let dir = fixture("data");
    let mut l = Launcher::open(Some(&dir)).expect("open");
    assert_eq!(l.data_dir(), dir);
    let games = l.games();
    assert_eq!(games.len(), 1);
    assert_eq!(games[0].title, "Starfall");
    let projects = l.projects();
    assert_eq!(projects.len(), 1);
    assert_eq!((projects[0].name.as_str(), projects[0].version.as_str()), ("Moss", "2.900.0"));
    assert_eq!(l.open_project(0).unwrap_err().kind(), ErrorKind::NotFound); // no editor beside this launcher
    let versions = l.versions();
    assert_eq!(versions.len(), 1);
    assert_eq!(versions[0].version, "2.899.0");
    let e = l.verify(0).unwrap_err(); // put there by hand: no install record to check against
    assert_eq!(e.kind(), ErrorKind::NotFound);
    assert!(e.message.contains("2.899.0"), "{}", e.message);
    let news = l.news();
    assert_eq!(news.len(), 2);
    assert_eq!(news[0].title, "Faster start");
    assert_eq!(l.play(5).unwrap_err().kind(), ErrorKind::Argument);
    let _ = fs::remove_dir_all(&dir);
}

#[test]
fn settings_and_downloads() {
    let dir = fixture("settings");
    let mut l = Launcher::open(Some(&dir)).unwrap();
    assert_eq!(l.setting("theme").as_deref(), Some("2"));
    assert_eq!(l.setting("nothing"), None);
    l.set_setting("theme", "4").unwrap();
    l.set_setting("ui_scale", "1.25").unwrap();
    assert_eq!(fs::read_to_string(dir.join("launcher.cfg")).unwrap(), "theme=4\nui_scale=1.25\n");
    assert_eq!(l.set_setting("a=b", "1").unwrap_err().kind(), ErrorKind::Argument);
    let id = l.add_download("http://127.0.0.1:9/pack.zip", "Pack").unwrap();
    assert!(l.downloads().iter().any(|d| d.id == id && d.title == "Pack"));
    l.cancel_download(id).unwrap();
    assert!(Launcher::open(Some(&dir.join("missing"))).is_err());
    let _ = fs::remove_dir_all(&dir);
}

#[test]
fn headless_program_lists_everything() {
    let dir = fixture("program");
    let out = Command::new(env!("CARGO_BIN_EXE_okay-launcher")).arg("--headless").arg("--data").arg(&dir).output().unwrap();
    let text = String::from_utf8_lossy(&out.stdout);
    assert!(out.status.success(), "{}\n{}", text, String::from_utf8_lossy(&out.stderr));
    print!("{}", text);
    assert!(text.contains("Sections: Home, Games, Create, Messages, Profile"), "{}", text);
    assert!(text.contains("Games (1):\n  - Starfall [0 plays]"), "{}", text);
    assert!(text.contains("Projects (1):\n  - Moss (v2.900.0)"), "{}", text);
    assert!(text.contains("This device: versions (1):\n  - 2.899.0"), "{}", text);
    assert!(text.contains("Home: news (2):\n  - Faster start (What's new in v2.910.0)"), "{}", text);
    let bad = Command::new(env!("CARGO_BIN_EXE_okay-launcher")).arg("--page").arg("store").output().unwrap();
    assert_eq!(bad.status.code(), Some(2));
    let _ = fs::remove_dir_all(&dir);
}
