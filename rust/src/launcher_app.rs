//! The Rust launcher app (the okay-launcher program): a front end for the OkaySpace launcher. It is NOT a second launcher:
//! every list and every action is the C++ launcher's own code, reached through the Engine C interface, on the same data
//! folder, and the window is drawn by OkayUI. Pages in this first round: Home (sign-in, news, recently played), Library
//! (Play), Projects (Open) and Versions (Verify files). A tall (portrait) screen gets its pages as a top bar; touches are
//! clicks and a drag scrolls (the OkayUI host's touch feed). It lives in the library so a platform's glue can start it
//! through [`okay_rust_app_main`] and drive it one frame at a time ([`Running::frame`]), as a browser's frame loop does.
//! docs/feature_map/17-launcher-platform.md 17.1.15.
//!
//!   okay-launcher [--data DIR] [--page home|library|projects|versions] [--frames N] [--screenshot FILE.png] [--size WxH]
//!   okay-launcher --headless [--data DIR]     the library, projects, versions and news as text (tests)

use crate::{Frame, Launcher, Ui};
use std::ffi::CStr;
use std::os::raw::{c_char, c_int};
use std::path::PathBuf;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Page {
    Home,
    Library,
    Projects,
    Versions,
}

const PAGES: [(Page, &str); 4] =
    [(Page::Home, "Home"), (Page::Library, "Library"), (Page::Projects, "Projects"), (Page::Versions, "Versions")];

struct Args {
    headless: bool,
    data: Option<PathBuf>,
    frames: i32,
    screenshot: Option<PathBuf>,
    page: Page,
    size: (i32, i32),
}

pub fn usage() -> &'static str {
    "Usage: okay-launcher [--data DIR] [--page home|library|projects|versions] [--frames N] [--screenshot FILE.png] [--size WxH]\n\
     \x20      okay-launcher --headless [--data DIR]\n\
     A Rust front end for the OkaySpace launcher, on the launcher's own code (the Engine C interface).\n"
}

fn parse_args(mut it: impl Iterator<Item = String>) -> Result<Args, String> {
    let mut a = Args { headless: false, data: None, frames: 0, screenshot: None, page: Page::Home, size: (1100, 700) };
    while let Some(arg) = it.next() {
        match arg.as_str() {
            "--headless" => a.headless = true,
            "--data" => a.data = Some(PathBuf::from(it.next().ok_or("--data needs a folder")?)),
            "--frames" => a.frames = it.next().and_then(|n| n.parse().ok()).ok_or("--frames needs a number")?,
            "--screenshot" => a.screenshot = Some(PathBuf::from(it.next().ok_or("--screenshot needs a file")?)),
            "--page" => {
                let p = it.next().ok_or("--page needs a name")?;
                a.page =
                    PAGES.iter().find(|(_, n)| n.eq_ignore_ascii_case(&p)).map(|(pg, _)| *pg).ok_or(format!("no page called {}", p))?;
            }
            "--size" => {
                let v = it.next().ok_or("--size needs WIDTHxHEIGHT")?;
                let (w, h) = v.split_once('x').ok_or("--size needs WIDTHxHEIGHT")?;
                a.size = (w.parse().map_err(|_| "--size needs WIDTHxHEIGHT")?, h.parse().map_err(|_| "--size needs WIDTHxHEIGHT")?);
            }
            "-h" | "--help" => return Err(String::new()),
            other => return Err(format!("unknown argument: {}", other)),
        }
    }
    Ok(a)
}

/// "3 plays · 1 h 5 min" and the like.
fn play_line(g: &crate::Game) -> String {
    let mut s = if g.web { "Web game".to_string() } else { format!("{} play{}", g.plays, if g.plays == 1 { "" } else { "s" }) };
    if g.seconds >= 60 {
        let m = g.seconds / 60;
        s += &if m >= 60 { format!(" \u{b7} {} h {} min", m / 60, m % 60) } else { format!(" \u{b7} {} min", m) };
    }
    s
}

fn print_text(l: &Launcher) {
    println!("OkaySpace launcher (Rust front end)");
    println!("Data folder: {}", l.data_dir().display());
    match l.signed_in_as() {
        Some(u) => println!("Signed in as {}", u),
        None => println!("Not signed in"),
    }
    let news = l.news();
    println!("News ({}):", news.len());
    for n in &news {
        println!("  - {} ({})", n.title, n.line);
    }
    let games = l.games();
    println!("Library ({}):", games.len());
    for g in &games {
        println!("  - {} [{}] {}", g.title, play_line(g), g.path);
    }
    let projects = l.projects();
    println!("Projects ({}):", projects.len());
    for p in &projects {
        let v = if p.version.is_empty() { "version not recorded".to_string() } else { format!("v{}", p.version) };
        println!("  - {} ({}) {}", p.name, v, p.scene);
    }
    let versions = l.versions();
    println!("Versions ({}):", versions.len());
    for v in &versions {
        println!("  - {}{}", v.version, if v.source.is_empty() { String::new() } else { format!(" ({})", v.source) });
    }
    println!("Downloads ({})", l.downloads().len());
}

/// What the window keeps between frames.
pub struct App {
    page: Page,
    portrait: bool,
    launcher: Launcher,
    status: String,
}

impl App {
    fn draw(&mut self, f: &mut Frame) {
        let (w, h) = (f.width, f.height);
        let page = self.page;
        let mut go_to = None;
        let status_h = 30.0f32;
        // A tall screen (a phone held upright) gets the pages as a bar along the top; a wide one a sidebar.
        let portrait = h > w;
        self.portrait = portrait;
        let (px, py) = if portrait { (0.0, 96.0) } else { (210.0, 0.0) };
        if portrait {
            f.panel("##top", 0.0, 0.0, w, py, true, |f| {
                f.heading("OkaySpace");
                // Buttons, not full-width rows, so all four fit across a phone; the page's heading says which one is open.
                for (i, (p, name)) in PAGES.iter().enumerate() {
                    if i > 0 {
                        f.same_line();
                    }
                    if f.button(name) {
                        go_to = Some(*p);
                    }
                }
            });
        } else {
            f.panel("##side", 0.0, 0.0, px, h, true, |f| {
                f.heading("OkaySpace");
                f.text_dim("Rust front end");
                f.spacing(12.0);
                for (p, name) in PAGES {
                    if f.selectable(name, p == page) {
                        go_to = Some(p);
                    }
                }
            });
        }
        if let Some(p) = go_to {
            self.page = p;
        }
        f.panel("##page", px, py, w - px, h - py - status_h, false, |f| match self.page {
            Page::Home => self.home(f),
            Page::Library => self.library(f),
            Page::Projects => self.projects(f),
            Page::Versions => self.versions(f),
        });
        let status =
            if self.status.is_empty() { format!("Data folder: {}", self.launcher.data_dir().display()) } else { self.status.clone() };
        f.panel("##status", px, h - status_h, w - px, status_h, true, |f| f.text_dim(&status));
    }

    fn home(&mut self, f: &mut Frame) {
        f.heading("Home");
        match self.launcher.signed_in_as() {
            Some(u) => f.text(&format!("Signed in as {}", u)),
            None => f.text_dim("Not signed in. Sign in from the OkaySpace launcher; this front end shares its sign-in."),
        }
        f.spacing(10.0);
        f.text("What's new");
        f.separator();
        let news = self.launcher.news();
        if news.is_empty() {
            f.text_dim("No release notes yet. The launcher records them when it checks for updates.");
        }
        for n in news.iter().take(6) {
            f.text(&n.title);
            f.text_dim(&n.line);
            f.spacing(4.0);
        }
        f.spacing(10.0);
        f.text("Recently played");
        f.separator();
        let mut games = self.launcher.games();
        games.retain(|g| g.last_played > 0);
        games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
        if games.is_empty() {
            f.text_dim("Nothing played yet.");
        }
        for g in games.iter().take(3) {
            f.text(&format!("{}  \u{b7}  {}", g.title, play_line(g)));
        }
    }

    fn library(&mut self, f: &mut Frame) {
        f.heading("Library");
        let games = self.launcher.games();
        f.text_dim(&format!(
            "{} game{}: exported games and web games, as the launcher lists them",
            games.len(),
            if games.len() == 1 { "" } else { "s" }
        ));
        f.separator();
        let mut play = None;
        f.scroll("##games", 0.0, 0.0, |f| {
            for (i, g) in games.iter().enumerate() {
                f.with_id(i as i32, |f| {
                    f.text(&g.title);
                    f.text_dim(&if self.portrait { play_line(g) } else { format!("{}  \u{b7}  {}", play_line(g), g.path) });
                    if f.button("Play") {
                        play = Some(i);
                    }
                    f.spacing(6.0);
                });
            }
        });
        if let Some(i) = play {
            let r = self.launcher.play(i);
            self.status = match r {
                Ok(()) => self.launcher.message(),
                Err(e) => format!("Can't play {}: {}", games[i].title, e),
            };
        }
    }

    fn projects(&mut self, f: &mut Frame) {
        f.heading("Projects");
        let projects = self.launcher.projects();
        f.text_dim(&format!("{} project{} in the projects folder", projects.len(), if projects.len() == 1 { "" } else { "s" }));
        f.separator();
        let mut open = None;
        f.scroll("##projects", 0.0, 0.0, |f| {
            for (i, p) in projects.iter().enumerate() {
                f.with_id(i as i32, |f| {
                    f.text(&p.name);
                    let v =
                        if p.version.is_empty() { "editor version not recorded".to_string() } else { format!("made with v{}", p.version) };
                    f.text_dim(&if self.portrait { v } else { format!("{}  \u{b7}  {}", v, p.scene) });
                    if f.button("Open") {
                        open = Some(i);
                    }
                    f.spacing(6.0);
                });
            }
        });
        if let Some(i) = open {
            self.status = match self.launcher.open_project(i) {
                Ok(()) => self.launcher.message(),
                Err(e) => e.message,
            };
        }
    }

    fn versions(&mut self, f: &mut Frame) {
        f.heading("Versions");
        let versions = self.launcher.versions();
        f.text_dim("Editor versions installed beside the launcher. Verify files checks each file against the install's own record.");
        f.separator();
        if versions.is_empty() {
            f.text_dim("No other editor versions are installed. The launcher's Versions page installs them.");
        }
        let mut verify = None;
        f.scroll("##versions", 0.0, 0.0, |f| {
            for (i, v) in versions.iter().enumerate() {
                f.with_id(i as i32, |f| {
                    f.text(&format!("v{}", v.version));
                    let src = match v.source.as_str() {
                        "kept" => "kept when the launcher updated",
                        "installed" => "installed from the Versions page",
                        _ => "put there by hand",
                    };
                    f.text_dim(src);
                    if f.button("Verify files") {
                        verify = Some(i);
                    }
                    f.spacing(6.0);
                });
            }
        });
        if let Some(i) = verify {
            self.status = match self.launcher.verify(i) {
                Ok(s) => s,
                Err(e) => e.message,
            };
        }
    }
}

/// The window and the app, driven one frame at a time: a desktop loop calls [`Running::frame`] until it returns false; a
/// browser's frame loop (requestAnimationFrame) calls it once per animation frame instead of a blocking loop.
pub struct Running {
    app: App,
    ui: Ui,
    frames: i32,
    max_frames: i32,
    screenshot: Option<PathBuf>,
    /// The exit code once it ended.
    pub code: i32,
}

impl Running {
    /// One frame. False when the program should end (the window closed, --frames reached, an error).
    pub fn frame(&mut self) -> bool {
        self.app.launcher.pump_downloads();
        let app = &mut self.app;
        match self.ui.frame(|f| app.draw(f)) {
            Ok(true) => {}
            Ok(false) => return false,
            Err(e) => {
                eprintln!("okay-launcher: {}", e);
                self.code = 1;
                return false;
            }
        }
        self.frames += 1;
        if self.max_frames > 0 && self.frames >= self.max_frames {
            self.finish();
            return false;
        }
        true
    }

    fn finish(&mut self) {
        if let Some(shot) = self.screenshot.take() {
            match self.ui.save_png(&shot) {
                Ok(()) => println!("screenshot: {}", shot.display()),
                Err(e) => {
                    eprintln!("okay-launcher: screenshot: {}", e);
                    self.code = 1;
                }
            }
        }
    }
}

/// Start the program from its arguments (without the program name): `Ok(None)` when it already finished (--headless, --help,
/// another launcher running), `Ok(Some(running))` for the window to drive, `Err(code)` on a failure.
pub fn start(args: Vec<String>) -> Result<Option<Running>, i32> {
    let args = match parse_args(args.into_iter()) {
        Ok(a) => a,
        Err(why) => {
            if !why.is_empty() {
                eprintln!("okay-launcher: {}", why);
            }
            eprint!("{}", usage());
            return if why.is_empty() { Ok(None) } else { Err(2) };
        }
    };
    let mut launcher = match Launcher::open(args.data.as_deref()) {
        Ok(l) => l,
        Err(e) => {
            eprintln!("okay-launcher: {}", e);
            return Err(1);
        }
    };
    if args.headless {
        print_text(&launcher);
        return Ok(None);
    }
    // One launcher at a time: when the OkaySpace launcher (or another front end) runs, bring it forward instead.
    match launcher.hold_instance() {
        Ok(true) => {}
        Ok(false) => {
            let _ = launcher.ask_show();
            eprintln!("okay-launcher: the OkaySpace launcher is already running; it was asked to come to the front.");
            return Ok(None);
        }
        Err(e) => eprintln!("okay-launcher: could not take the single-instance lock ({}); carrying on.", e),
    }
    let ui = match Ui::open("OkaySpace (Rust)", args.size.0, args.size.1) {
        Ok(u) => u,
        Err(e) => {
            eprintln!("okay-launcher: {}", e);
            return Err(1);
        }
    };
    let app = App { page: args.page, portrait: false, launcher, status: String::new() };
    Ok(Some(Running { app, ui, frames: 0, max_frames: args.frames, screenshot: args.screenshot, code: 0 }))
}

/// The whole program on a desktop: start, then frames until it ends. Returns the exit code.
pub fn run(args: Vec<String>) -> i32 {
    match start(args) {
        Ok(None) => 0,
        Ok(Some(mut r)) => {
            while r.frame() {}
            r.code
        }
        Err(code) => code,
    }
}

#[cfg(target_os = "emscripten")]
extern "C" {
    // Emscripten's own browser frame loop (emscripten.h): calls `func(arg)` once per animation frame.
    fn emscripten_set_main_loop_arg(
        func: extern "C" fn(*mut std::os::raw::c_void),
        arg: *mut std::os::raw::c_void,
        fps: c_int,
        simulate_infinite_loop: c_int,
    );
    fn emscripten_cancel_main_loop();
}

/// The program as a C entry point (a platform's glue calls it instead of `main`): `argv[0]` is the program name. On a
/// desktop it runs to the end and returns the exit code; in a browser (Emscripten) the frames are handed to the browser's
/// frame loop and it returns 0 at once.
///
/// # Safety
/// `argv` holds `argc` NUL-terminated strings (or is null when `argc` is 0).
#[no_mangle]
pub unsafe extern "C" fn okay_rust_app_main(argc: c_int, argv: *const *const c_char) -> c_int {
    let mut args = Vec::new();
    for i in 1..argc.max(0) as isize {
        let p = *argv.offset(i);
        if !p.is_null() {
            args.push(CStr::from_ptr(p).to_string_lossy().into_owned());
        }
    }
    #[cfg(target_os = "emscripten")]
    {
        extern "C" fn one_frame(arg: *mut std::os::raw::c_void) {
            let r = unsafe { &mut *(arg as *mut Running) };
            if !r.frame() {
                unsafe { emscripten_cancel_main_loop() };
            }
        }
        return match start(args) {
            Ok(Some(r)) => {
                let p = Box::into_raw(Box::new(r));
                emscripten_set_main_loop_arg(one_frame, p as *mut std::os::raw::c_void, 0, 0);
                0
            }
            Ok(None) => 0,
            Err(code) => code,
        };
    }
    #[cfg(not(target_os = "emscripten"))]
    {
        run(args)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn parse(v: &[&str]) -> Result<Args, String> {
        parse_args(v.iter().map(|s| s.to_string()))
    }

    #[test]
    fn arguments() {
        let a = parse(&["--headless", "--data", "/x", "--page", "versions", "--frames", "3"]).unwrap();
        assert!(a.headless);
        assert_eq!(a.data, Some(PathBuf::from("/x")));
        assert_eq!(a.page, Page::Versions);
        assert_eq!(a.frames, 3);
        assert!(parse(&["--page", "store"]).is_err());
        assert!(parse(&["--frames"]).is_err());
        assert_eq!(parse(&["--size", "390x844"]).unwrap().size, (390, 844));
        assert!(parse(&["--size", "390"]).is_err());
        assert!(parse(&["--what"]).is_err());
        assert_eq!(parse(&["--help"]).err(), Some(String::new()));
    }

    #[test]
    fn play_lines() {
        let mut g = crate::Game {
            title: "A".into(),
            path: "p".into(),
            web: false,
            installed: false,
            favorite: false,
            plays: 1,
            last_played: 0,
            seconds: 0,
        };
        assert_eq!(play_line(&g), "1 play");
        g.plays = 3;
        g.seconds = 3900;
        assert_eq!(play_line(&g), "3 plays \u{b7} 1 h 5 min");
        g.web = true;
        g.seconds = 0;
        assert_eq!(play_line(&g), "Web game");
    }
}
