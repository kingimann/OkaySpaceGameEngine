//! The Rust launcher app (the okay-launcher program): a front end for the OkaySpace launcher. It is NOT a second launcher:
//! every list and every action is the C++ launcher's own code, reached through the Engine C interface, on the same data
//! folder, and the window is drawn by OkayUI. Pages in this first round: Home (sign-in, continue playing, news), Library
//! (cards with covers, Play), Projects (Open), Versions (Verify files) and About (the data folder, the account). The phone
//! layout is the main design (the owner wants it as a native phone app): one column of cards with a 16 px side margin,
//! buttons at least 48 px high and the pages as a tab bar along the bottom; touches are clicks and a drag scrolls (the OkayUI
//! host's touch feed). A wide window (a PC) gets a sidebar. It lives in the library so a platform's glue can start it
//! through [`okay_rust_app_main`], or [`okay_rust_app_start`] and one [`okay_rust_app_frame`] per display frame (a phone's
//! own frame loop).
//! docs/feature_map/17-launcher-platform.md 17.1.15.
//!
//!   okay-launcher [--data DIR] [--page home|library|projects|versions|about] [--frames N] [--screenshot FILE.png] [--size WxH]
//!   okay-launcher --headless [--data DIR]     the library, projects, versions and news as text (tests)

use crate::{Frame, Launcher, Ui};
use std::ffi::CStr;
use std::os::raw::{c_char, c_int, c_void};
use std::path::PathBuf;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Page {
    Home,
    Library,
    Projects,
    Versions,
    About,
}

const PAGES: [(Page, &str); 5] =
    [(Page::Home, "Home"), (Page::Library, "Library"), (Page::Projects, "Projects"), (Page::Versions, "Versions"), (Page::About, "About")];

struct Args {
    headless: bool,
    data: Option<PathBuf>,
    frames: i32,
    screenshot: Option<PathBuf>,
    page: Page,
    size: (i32, i32),
}

pub fn usage() -> &'static str {
    "Usage: okay-launcher [--data DIR] [--page home|library|projects|versions|about] [--frames N] [--screenshot FILE.png] [--size WxH]\n\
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

/// A long path (no spaces to wrap at) in lines of at most about `per_line` characters, broken after a folder separator.
fn break_path(path: &str, per_line: usize) -> String {
    let mut out = String::new();
    let mut line = 0usize;
    for part in path.split_inclusive(['/', '\\']) {
        let n = part.chars().count();
        if line > 0 && line + n > per_line {
            out.push('\n');
            line = 0;
        }
        out.push_str(part);
        line += n;
    }
    out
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
    phone: bool,
    launcher: Launcher,
    status: String,
}

/// The side margin on a phone (the content never touches the screen's edge).
const MARGIN: f32 = 16.0;

impl App {
    /// The phone layout is the main design (the owner wants it as a native phone app): one column, cards, big touch
    /// targets and the pages as a tab bar along the bottom. A wide window (a PC) gets a sidebar instead.
    fn draw(&mut self, f: &mut Frame) {
        let (w, h) = (f.width, f.height);
        self.phone = w < 700.0 || h > w;
        let page = self.page;
        let names: Vec<&str> = PAGES.iter().map(|(_, n)| *n).collect();
        let current = PAGES.iter().position(|(p, _)| *p == page).unwrap_or(0);
        let mut go_to = None;
        if self.phone {
            let tabs_h = 72.0f32;
            f.panel("##page", 0.0, 0.0, w, h - tabs_h, false, |f| {
                f.indent(MARGIN);
                f.spacing(14.0);
                f.heading(names[current]);
                f.spacing(6.0);
                f.scroll("##body", w - 2.0 * MARGIN, 0.0, |f| self.body(f));
                f.unindent(MARGIN);
            });
            f.panel("##tabs", 0.0, h - tabs_h, w, tabs_h, true, |f| {
                f.spacing(4.0);
                go_to = f.tab_bar(&names, current);
            });
        } else {
            let side = 220.0f32;
            f.panel("##side", 0.0, 0.0, side, h, true, |f| {
                f.indent(MARGIN);
                f.spacing(14.0);
                f.heading("OkaySpace");
                f.text_dim("Rust front end");
                f.spacing(12.0);
                f.unindent(MARGIN);
                for (i, name) in names.iter().enumerate() {
                    if f.selectable(name, i == current) {
                        go_to = Some(i);
                    }
                }
            });
            f.panel("##page", side, 0.0, w - side, h, false, |f| {
                f.indent(24.0);
                f.spacing(14.0);
                f.heading(names[current]);
                f.spacing(6.0);
                f.scroll("##body", (w - side - 48.0).min(760.0), 0.0, |f| self.body(f));
                f.unindent(24.0);
            });
        }
        if let Some(i) = go_to {
            self.page = PAGES[i].0;
            self.status.clear();
        }
    }

    fn body(&mut self, f: &mut Frame) {
        if !self.status.is_empty() {
            let s = self.status.clone();
            f.card("##status", &s, None, None, 0.0, None);
        }
        match self.page {
            Page::Home => self.home(f),
            Page::Library => self.library(f),
            Page::Projects => self.projects(f),
            Page::Versions => self.versions(f),
            Page::About => self.about(f),
        }
    }

    /// The height of a game's picture: wide and short on a phone, a fixed band on a PC.
    fn art_height(&self, f: &Frame) -> f32 {
        if self.phone {
            ((f.width - 2.0 * MARGIN - 28.0) * 0.45).clamp(120.0, 220.0)
        } else {
            180.0
        }
    }

    fn home(&mut self, f: &mut Frame) {
        let who = match self.launcher.signed_in_as() {
            Some(u) => format!("Signed in as {}", u),
            None => "Not signed in".to_string(),
        };
        f.card("##who", &who, Some("Sign in from the OkaySpace launcher: this app shares its sign-in."), None, 0.0, None);
        let mut games = self.launcher.games();
        games.retain(|g| g.last_played > 0);
        games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
        if let Some(g) = games.first() {
            f.text("Continue playing");
            f.spacing(6.0);
            let art_h = self.art_height(f);
            if f.card("##recent", &g.title, Some(&play_line(g)), Some(&g.path), art_h, Some("Play")) {
                let all = self.launcher.games();
                if let Some(i) = all.iter().position(|x| x.path == g.path) {
                    self.play(i, &g.title);
                }
            }
        }
        f.text("What's new");
        f.spacing(6.0);
        let news = self.launcher.news();
        if news.is_empty() {
            f.card("##nonews", "No release notes yet", Some("The launcher records them when it checks for updates."), None, 0.0, None);
        }
        for (i, n) in news.iter().take(8).enumerate() {
            let version = n.line.strip_prefix("What's new in ").unwrap_or(&n.line);
            f.card(&format!("##news{}", i), &n.title, Some(version), None, 0.0, None);
        }
    }

    fn play(&mut self, i: usize, title: &str) {
        self.status = match self.launcher.play(i) {
            Ok(()) => self.launcher.message(),
            Err(e) => format!("Can't play {}: {}", title, e),
        };
    }

    fn library(&mut self, f: &mut Frame) {
        let games = self.launcher.games();
        if games.is_empty() {
            f.card(
                "##none",
                "No games yet",
                Some("Exported games and web games show here, as in the launcher's Library."),
                None,
                0.0,
                None,
            );
        }
        let art_h = self.art_height(f);
        let mut play = None;
        for (i, g) in games.iter().enumerate() {
            let label = if g.web { "Open" } else { "Play" };
            if f.card(&format!("##game{}", i), &g.title, Some(&play_line(g)), Some(&g.path), art_h, Some(label)) {
                play = Some(i);
            }
        }
        if let Some(i) = play {
            self.play(i, &games[i].title);
        }
    }

    fn projects(&mut self, f: &mut Frame) {
        let projects = self.launcher.projects();
        if projects.is_empty() {
            f.card("##none", "No projects yet", Some("Projects in the launcher's projects folder show here."), None, 0.0, None);
        }
        let mut open = None;
        for (i, p) in projects.iter().enumerate() {
            let v = if p.version.is_empty() { "Editor version not recorded".to_string() } else { format!("Made with v{}", p.version) };
            if f.card(&format!("##project{}", i), &p.name, Some(&v), None, 0.0, Some("Open in the editor")) {
                open = Some(i);
            }
        }
        if let Some(i) = open {
            self.status = match self.launcher.open_project(i) {
                Ok(()) => self.launcher.message(),
                Err(e) => e.message,
            };
        }
    }

    fn versions(&mut self, f: &mut Frame) {
        let versions = self.launcher.versions();
        if versions.is_empty() {
            f.card("##none", "No other editor versions", Some("The launcher's Versions page installs them."), None, 0.0, None);
        }
        let mut verify = None;
        for (i, v) in versions.iter().enumerate() {
            let src = match v.source.as_str() {
                "kept" => "Kept when the launcher updated",
                "installed" => "Installed from the Versions page",
                _ => "Put there by hand",
            };
            if f.card(&format!("##version{}", i), &format!("v{}", v.version), Some(src), None, 0.0, Some("Verify files")) {
                verify = Some(i);
            }
        }
        if let Some(i) = verify {
            self.status = match self.launcher.verify(i) {
                Ok(s) => s,
                Err(e) => e.message,
            };
        }
    }

    fn about(&mut self, f: &mut Frame) {
        let dir = self.launcher.data_dir().display().to_string();
        let per_line = (((f.width.min(760.0) - 2.0 * MARGIN - 40.0) / 7.5) as usize).max(20);
        f.card("##data", "Data folder", Some(&break_path(&dir, per_line)), None, 0.0, None);
        let who = self.launcher.signed_in_as().unwrap_or_else(|| "Not signed in".to_string());
        f.card("##account", "Account", Some(&who), None, 0.0, None);
        f.card(
            "##app",
            "OkaySpace launcher, Rust front end",
            Some("The same library, projects and versions as the OkaySpace launcher, through its own code."),
            None,
            0.0,
            None,
        );
    }
}

/// The window and the app, driven one frame at a time: a desktop loop calls [`Running::frame`] until it returns false; a
/// phone's own frame loop calls it once per display frame instead (okay_rust_app_start / _frame / _stop).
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
    let app = App { page: args.page, phone: false, launcher, status: String::new() };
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

fn args_of(argc: c_int, argv: *const *const c_char) -> Vec<String> {
    let mut args = Vec::new();
    if argv.is_null() {
        return args;
    }
    for i in 1..argc.max(0) as isize {
        let p = unsafe { *argv.offset(i) };
        if !p.is_null() {
            args.push(unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned());
        }
    }
    args
}

/// The whole program as a C entry point (a desktop shell calls it instead of `main`): `argv[0]` is the program name. Runs to
/// the end and returns the exit code.
///
/// # Safety
/// `argv` holds `argc` NUL-terminated strings (or is null).
#[no_mangle]
pub unsafe extern "C" fn okay_rust_app_main(argc: c_int, argv: *const *const c_char) -> c_int {
    run(args_of(argc, argv))
}

/// For a platform whose own frame loop drives the app (a phone's display link or choreographer): start it. Returns a handle
/// to pass to [`okay_rust_app_frame`] and [`okay_rust_app_stop`], or null when it already finished or failed (then
/// `*code` holds the exit code, when `code` is not null).
///
/// # Safety
/// `argv` holds `argc` NUL-terminated strings (or is null); `code` is null or writable.
#[no_mangle]
pub unsafe extern "C" fn okay_rust_app_start(argc: c_int, argv: *const *const c_char, code: *mut c_int) -> *mut c_void {
    let (handle, c) = match start(args_of(argc, argv)) {
        Ok(Some(r)) => (Box::into_raw(Box::new(r)) as *mut c_void, 0),
        Ok(None) => (std::ptr::null_mut(), 0),
        Err(c) => (std::ptr::null_mut(), c),
    };
    if !code.is_null() {
        *code = c;
    }
    handle
}

/// One frame of an app [`okay_rust_app_start`] made: 1 while it goes on, 0 when it wants to end.
///
/// # Safety
/// `handle` came from okay_rust_app_start and was not stopped.
#[no_mangle]
pub unsafe extern "C" fn okay_rust_app_frame(handle: *mut c_void) -> c_int {
    if handle.is_null() {
        return 0;
    }
    (*(handle as *mut Running)).frame() as c_int
}

/// End an app [`okay_rust_app_start`] made (its window closes); returns its exit code.
///
/// # Safety
/// `handle` came from okay_rust_app_start and is not used again.
#[no_mangle]
pub unsafe extern "C" fn okay_rust_app_stop(handle: *mut c_void) -> c_int {
    if handle.is_null() {
        return 0;
    }
    let r = Box::from_raw(handle as *mut Running);
    r.code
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
    fn c_entry_points() {
        let prog = std::ffi::CString::new("okay-launcher").unwrap();
        let help = std::ffi::CString::new("--help").unwrap();
        let bad = std::ffi::CString::new("--bogus").unwrap();
        let mut code = -1;
        let argv = [prog.as_ptr(), help.as_ptr()];
        assert!(unsafe { okay_rust_app_start(2, argv.as_ptr(), &mut code) }.is_null());
        assert_eq!(code, 0);
        let argv = [prog.as_ptr(), bad.as_ptr()];
        assert!(unsafe { okay_rust_app_start(2, argv.as_ptr(), &mut code) }.is_null());
        assert_eq!(code, 2);
        assert_eq!(unsafe { okay_rust_app_main(2, argv.as_ptr()) }, 2);
        assert_eq!(unsafe { okay_rust_app_frame(std::ptr::null_mut()) }, 0);
        assert_eq!(unsafe { okay_rust_app_stop(std::ptr::null_mut()) }, 0);
    }

    #[test]
    fn long_paths_break_at_separators() {
        assert_eq!(break_path("/a/bb/ccc/dddd", 6), "/a/bb/\nccc/\ndddd");
        assert_eq!(break_path("short", 40), "short");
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
