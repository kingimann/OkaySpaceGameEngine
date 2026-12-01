//! The OkaySpace app (the okay-launcher program): the phone-first front end for OkaySpace, in five sections along the bottom
//! of a phone (a sidebar on a PC): Home (the sign-in, continue playing, news), Games (the library), Projects, Editor (the
//! current project's objects, edited through the editor's own commands) and Profile (sign-in, the profile, friends and
//! requests, invites, notifications, settings, deleting the account, about). It is NOT a second launcher or editor: every list
//! and every action is the C++ launcher's, account service's or editor's own code, reached through the Engine C interface
//! on the same data folder, and the window is drawn by OkayUI. The same app runs as a desktop program, on a phone (the
//! platform's frame loop calls [`okay_rust_app_frame`]) and in a browser (the WebAssembly test version, web/app/).
//! Installed editor versions and Verify files are desktop only (Profile > Settings > This device); a phone and a browser do
//! not show them.
//! docs/feature_map/17-launcher-platform.md 17.1.15.
//!
//!   okay-launcher [--data DIR] [--config DIR] [--page NAME] [--project DIR] [--frames N] [--screenshot FILE.png] [--size WxH]
//!   okay-launcher --headless [--data DIR]     the sections as text (tests)

pub mod editor;
pub mod forms;
pub mod nav;
mod pages;

use crate::{Account, Frame, Launcher, Ui};
use editor::EditorView;
use forms::{DeleteForm, ProfileForm, SignInForm, Social};
use nav::{Device, Nav, ProfilePage, Section, SECTIONS};
use std::ffi::CStr;
use std::os::raw::{c_char, c_int, c_void};
use std::path::PathBuf;

/// `--page` names: a section, or a Profile page (the old page names still work: library, versions).
fn page_named(n: &str) -> Option<(Section, Option<ProfilePage>)> {
    let n = n.to_ascii_lowercase();
    Some(match n.as_str() {
        "home" => (Section::Home, None),
        "games" | "library" => (Section::Games, None),
        "projects" => (Section::Projects, None),
        "editor" => (Section::Editor, None),
        "profile" | "signin" => (Section::Profile, None),
        "edit" => (Section::Profile, Some(ProfilePage::Edit)),
        "friends" => (Section::Profile, Some(ProfilePage::Friends)),
        "notifications" => (Section::Profile, Some(ProfilePage::Notifications)),
        "settings" => (Section::Profile, Some(ProfilePage::Settings)),
        "device" | "versions" => (Section::Profile, Some(ProfilePage::Device)),
        "delete" => (Section::Profile, Some(ProfilePage::Delete)),
        "about" => (Section::Profile, Some(ProfilePage::About)),
        _ => return None,
    })
}

struct Args {
    headless: bool,
    data: Option<PathBuf>,
    config: Option<PathBuf>,
    project: Option<PathBuf>,
    frames: i32,
    screenshot: Option<PathBuf>,
    page: (Section, Option<ProfilePage>),
    size: (i32, i32),
}

pub fn usage() -> &'static str {
    "Usage: okay-launcher [--data DIR] [--config DIR] [--page NAME] [--project DIR] [--frames N] [--screenshot FILE.png] [--size WxH]\n\
     \x20      okay-launcher --headless [--data DIR]\n\
     The OkaySpace app (Home, Games, Projects, Editor, Profile) on the launcher's, account service's and editor's own code.\n\
     Pages: home, games, projects, editor, profile, edit, friends, notifications, settings, device, delete, about.\n"
}

fn parse_args(mut it: impl Iterator<Item = String>) -> Result<Args, String> {
    let mut a = Args {
        headless: false,
        data: None,
        config: None,
        project: None,
        frames: 0,
        screenshot: None,
        page: (Section::Home, None),
        size: (1100, 700),
    };
    while let Some(arg) = it.next() {
        match arg.as_str() {
            "--headless" => a.headless = true,
            "--data" => a.data = Some(PathBuf::from(it.next().ok_or("--data needs a folder")?)),
            "--config" => a.config = Some(PathBuf::from(it.next().ok_or("--config needs a folder")?)),
            "--project" => a.project = Some(PathBuf::from(it.next().ok_or("--project needs a folder")?)),
            "--frames" => a.frames = it.next().and_then(|n| n.parse().ok()).ok_or("--frames needs a number")?,
            "--screenshot" => a.screenshot = Some(PathBuf::from(it.next().ok_or("--screenshot needs a file")?)),
            "--page" => {
                let p = it.next().ok_or("--page needs a name")?;
                a.page = page_named(&p).ok_or(format!("no page called {}", p))?;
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

fn print_text(l: &Launcher, account: Option<&Account>) {
    println!("OkaySpace (Rust app)");
    println!("Data folder: {}", l.data_dir().display());
    let names: Vec<&str> = SECTIONS.iter().map(|(_, n)| *n).collect();
    println!("Sections: {}", names.join(", "));
    match account {
        Some(a) if a.signed_in() => println!("Signed in as {}", a.username()),
        Some(a) => println!("Not signed in ({})", if a.online() { "online accounts" } else { "accounts on this device only" }),
        None => println!("Not signed in"),
    }
    let news = l.news();
    println!("Home: news ({}):", news.len());
    for n in &news {
        println!("  - {} ({})", n.title, n.line);
    }
    let games = l.games();
    println!("Games ({}):", games.len());
    for g in &games {
        println!("  - {} [{}] {}", g.title, play_line(g), g.path);
    }
    let projects = l.projects();
    println!("Projects ({}):", projects.len());
    for p in &projects {
        let v = if p.version.is_empty() { "version not recorded".to_string() } else { format!("v{}", p.version) };
        println!("  - {} ({}) {}", p.name, v, p.scene);
    }
    if Device::current().has_installs() {
        let versions = l.versions();
        println!("Profile > Settings > This device: versions ({}):", versions.len());
        for v in &versions {
            println!("  - {}{}", v.version, if v.source.is_empty() { String::new() } else { format!(" ({})", v.source) });
        }
    }
    println!("Downloads ({})", l.downloads().len());
}

/// What the window keeps between frames.
pub struct App {
    nav: Nav,
    device: Device,
    phone: bool,
    launcher: Launcher,
    /// None when the account could not be opened (then Profile says why).
    account: Option<Account>,
    account_error: String,
    signin: SignInForm,
    profile: ProfileForm,
    social: Social,
    delete: DeleteForm,
    editor: EditorView,
    /// The add-object choices are shown.
    adding: bool,
    /// The width of the page's column this frame (buttons side by side are split from it).
    column: f32,
    status: String,
}

/// The side margin on a phone (the content never touches the screen's edge).
const MARGIN: f32 = 16.0;
/// A touch target's height.
const TOUCH: f32 = 48.0;

impl App {
    fn new(launcher: Launcher, account: Result<Account, String>) -> App {
        let (account, account_error) = match account {
            Ok(a) => (Some(a), String::new()),
            Err(e) => (None, e),
        };
        let mut app = App {
            nav: Nav::default(),
            device: Device::current(),
            phone: false,
            launcher,
            account,
            account_error,
            signin: SignInForm::default(),
            profile: ProfileForm::default(),
            social: Social::default(),
            delete: DeleteForm::default(),
            editor: EditorView::default(),
            adding: false,
            column: 358.0,
            status: String::new(),
        };
        if let Some(a) = app.account.as_mut() {
            if a.signed_in() {
                a.keep_alive();
            }
        }
        app
    }

    fn signed_in(&self) -> bool {
        self.account.as_ref().is_some_and(|a| a.signed_in())
    }

    /// Go somewhere (and leave what the last page said behind).
    fn go(&mut self, s: Section) {
        self.nav.go(s);
        self.status.clear();
    }
    fn open(&mut self, p: ProfilePage) {
        self.nav.open(p);
        self.status.clear();
        match p {
            ProfilePage::Friends | ProfilePage::Notifications => self.social.fresh = false,
            ProfilePage::Edit => self.profile.loaded = None,
            ProfilePage::Delete => self.delete = DeleteForm::default(),
            _ => {}
        }
    }

    /// The phone layout is the main design: a title bar (with Back inside Profile), one column of cards and the sections as a
    /// tab bar along the bottom. A wide window (a PC) gets a sidebar instead.
    fn draw(&mut self, f: &mut Frame) {
        let (w, h) = (f.width, f.height);
        self.phone = w < 700.0 || h > w;
        let names: Vec<&str> = SECTIONS.iter().map(|(_, n)| *n).collect();
        let current = self.nav.section_index();
        let mut go_to = None;
        if self.phone {
            let tabs_h = 72.0f32;
            self.column = w - 2.0 * MARGIN;
            f.panel("##page", 0.0, 0.0, w, h - tabs_h, false, |f| {
                f.indent(MARGIN);
                f.spacing(14.0);
                self.title_bar(f);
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
            self.column = (w - side - 48.0).min(760.0);
            f.panel("##side", 0.0, 0.0, side, h, true, |f| {
                f.indent(MARGIN);
                f.spacing(14.0);
                f.heading("OkaySpace");
                f.text_dim(if self.device == Device::Web { "Test version" } else { "Rust app" });
                f.spacing(12.0);
                f.unindent(MARGIN);
                for (i, name) in names.iter().enumerate() {
                    if f.row(name, i == current, 12.0, 40.0) {
                        go_to = Some(i);
                    }
                }
            });
            f.panel("##page", side, 0.0, w - side, h, false, |f| {
                f.indent(24.0);
                f.spacing(14.0);
                self.title_bar(f);
                f.spacing(6.0);
                f.scroll("##body", (w - side - 48.0).min(760.0), 0.0, |f| self.body(f));
                f.unindent(24.0);
            });
        }
        if let Some(i) = go_to {
            self.go(SECTIONS[i].0);
        }
    }

    fn title_bar(&mut self, f: &mut Frame) {
        if self.nav.can_go_back() {
            if f.button_sized("< Back", 96.0, 40.0) {
                self.nav.back();
                self.status.clear();
            }
            f.spacing(4.0);
        }
        f.heading(self.nav.title());
    }

    fn body(&mut self, f: &mut Frame) {
        if !self.status.is_empty() {
            let s = self.status.clone();
            f.card("##status", &s, None, None, 0.0, None);
        }
        match self.nav.section {
            Section::Home => self.home(f),
            Section::Games => self.games(f),
            Section::Projects => self.projects(f),
            Section::Editor => self.editor_page(f),
            Section::Profile => self.profile_page(f),
        }
        f.spacing(24.0);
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
    let account = Account::open(args.data.as_deref(), args.config.as_deref()).map_err(|e| e.message);
    if args.headless {
        print_text(&launcher, account.as_ref().ok());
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
    let mut app = App::new(launcher, account);
    match args.page {
        (s, None) => app.go(s),
        (_, Some(p)) => app.open(p),
    }
    if let Some(dir) = args.project.as_deref() {
        let name = dir.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
        if let Err(e) = app.editor.open(Some((&name, dir))) {
            app.editor.message = e.message;
        }
        if args.page.0 == Section::Home {
            app.go(Section::Editor);
        }
    }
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
        assert_eq!(a.page, (Section::Profile, Some(ProfilePage::Device)));
        assert_eq!(a.frames, 3);
        assert_eq!(parse(&["--page", "library"]).unwrap().page, (Section::Games, None));
        assert_eq!(parse(&["--page", "Editor"]).unwrap().page, (Section::Editor, None));
        assert_eq!(parse(&["--page", "delete"]).unwrap().page, (Section::Profile, Some(ProfilePage::Delete)));
        let b = parse(&["--project", "/p", "--config", "/c"]).unwrap();
        assert_eq!((b.project, b.config), (Some(PathBuf::from("/p")), Some(PathBuf::from("/c"))));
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
