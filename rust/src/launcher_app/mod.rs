//! The OkaySpace app (the okay-launcher program): the phone-first front end for OkaySpace, in five sections along the bottom
//! of a phone (a sidebar on a PC): Home (the sign-in, Messages, the forums, continue playing, news), Games (the library and
//! the game server list), Projects, Editor (the current project's objects, edited through the editor's own commands) and
//! Profile (sign-in, the profile, friends and requests, invites, Messages, notifications, settings, deleting the account,
//! about). It is NOT a second launcher or editor: every list
//! and every action is the C++ launcher's, account service's or editor's own code, reached through the Engine C interface
//! on the same data folder, and the window is drawn by OkayUI. The same app runs as a desktop program, on a phone (the
//! platform's frame loop calls [`okay_rust_app_frame`]) and in a browser (the WebAssembly test version, web/app/).
//! Installed editor versions and Verify files are desktop only (Profile > Settings > This device); a phone and a browser do
//! not show them.
//! docs/feature_map/17-launcher-platform.md 17.1.15.
//!
//!   okay-launcher [--data DIR] [--config DIR] [--page NAME] [--project DIR] [--frames N] [--screenshot FILE.png] [--size WxH]
//!   okay-launcher --headless [--data DIR]     the sections as text (tests)

pub mod achievements;
mod chat;
mod chatextras;
pub mod chatkinds;
pub mod chatlive;
pub mod chatsticker;
pub mod chattext;
mod chrome;
pub mod cloud;
mod community;
mod community_hub;
pub mod editor;
pub mod forms;
pub mod forums;
pub mod gesture;
pub mod kit;
mod login;
mod marketplace;
pub mod motion;
pub mod nav;
mod pages;
pub mod profile;
pub mod servers;
pub mod settings;
pub mod share;
pub mod style;
pub mod updates;
mod work;

use crate::{Account, Launcher, TextBox, Ui};
use chrome::{Motion, Sheet, Toast};
use editor::EditorView;
use forms::{Act, Chats, DeleteForm, ReportTarget, SignInForm, Social};
use forums::Forums;
use kit::Kit;
use nav::{BackKey, Device, Nav, Page, Section, Tap, SECTIONS};
use profile::{People, ProfileForm};
use servers::Servers;
use settings::SettingsState;
use std::ffi::CStr;
use std::os::raw::{c_char, c_int, c_void};
use std::path::PathBuf;

/// `--page` names: a section, or a Profile page (the old page names still work: library, versions).
fn page_named(n: &str) -> Option<(Section, Option<Page>)> {
    let n = n.to_ascii_lowercase();
    Some(match n.as_str() {
        "home" => (Section::Home, None),
        "games" | "library" => (Section::Games, None),
        "create" | "projects" | "editor" => (Section::Create, None),
        "profile" => (Section::Profile, None),
        "edit" => (Section::Profile, Some(Page::Edit)),
        "friends" => (Section::Profile, Some(Page::Friends)),
        "notifications" => (Section::Profile, Some(Page::Notifications)),
        "settings" => (Section::Profile, Some(Page::Settings)),
        "device" | "versions" => (Section::Profile, Some(Page::Device)),
        "delete" => (Section::Profile, Some(Page::Delete)),
        "about" => (Section::Profile, Some(Page::About)),
        "messages" => (Section::Messages, None),
        "chat" => (Section::Messages, Some(Page::Chat)),
        "newgroup" => (Section::Messages, Some(Page::NewGroup)),
        "servers" => (Section::Games, Some(Page::Servers)),
        "forums" => (Section::Home, Some(Page::Forums)),
        "section" => (Section::Home, Some(Page::ForumSection)),
        "thread" | "post" => (Section::Home, Some(Page::ForumThread)),
        "newpost" => (Section::Home, Some(Page::NewThread)),
        "server" => (Section::Games, Some(Page::ServerInfo)),
        "signin" | "login" => (Section::Profile, Some(Page::SignIn)),
        "saved" => (Section::Home, Some(Page::Saved)),
        "person" => (Section::Profile, Some(Page::Person)),
        "achievements" => (Section::Profile, Some(Page::Achievements)),
        "security" | "account" => (Section::Profile, Some(Page::Security)),
        "privacy" => (Section::Profile, Some(Page::Privacy)),
        "alerts" => (Section::Profile, Some(Page::Alerts)),
        "appearance" => (Section::Profile, Some(Page::Appearance)),
        "storage" => (Section::Profile, Some(Page::Storage)),
        "licences" => (Section::Profile, Some(Page::Notices)),
        "marketplace" | "market" => (Section::Games, Some(Page::Marketplace)),
        "item" | "listing" => (Section::Games, Some(Page::MarketItem)),
        "community" => (Section::Home, Some(Page::Community)),
        "listing-new" | "list" => (Section::Games, Some(Page::NewListing)),
        "downloads" => (Section::Games, Some(Page::Downloads)),
        _ => return None,
    })
}

struct Args {
    headless: bool,
    /// A sheet open at the start (`--page newscene`, `--page add`).
    sheet: Option<Sheet>,
    /// Lay the window out with these safe-area insets (a phone's notch and home bar tried on a desktop).
    safe_area: Option<[f32; 4]>,
    /// Lay it out as if the on-screen keyboard covered this many points (a phone's keyboard tried on a desktop).
    keyboard: Option<f32>,
    /// Open the side menu at the start (screenshots).
    menu: bool,
    /// Once the conversation is read: its menu, a reply, its options, its search, a photo full screen (screenshots).
    chat: Option<String>,
    /// A fixed clock step per frame in seconds (screenshots of motion: the same frames every run).
    frame_time: Option<f64>,
    /// After the first frame, go to this page (with its motion): a transition for screenshots.
    go: Option<(Section, Option<Page>)>,
    /// Save a picture at each of these frames too (FILE-N.png beside --screenshot's FILE.png).
    shots: Vec<i32>,
    /// A scripted finger drag (pictures of a gesture half way), and a scroll position forced on the page.
    drag: Option<([f32; 6], bool)>,
    scroll: Option<f32>,
    /// The Person page opens this player's profile (a username; screenshots).
    person: Option<String>,
    /// Write the app icon (`--icon-size` square) or the launch screen (`--size`) as a PNG and stop.
    write_icon: Option<PathBuf>,
    write_launch: Option<PathBuf>,
    icon_size: i32,
    data: Option<PathBuf>,
    config: Option<PathBuf>,
    project: Option<PathBuf>,
    frames: i32,
    screenshot: Option<PathBuf>,
    page: (Section, Option<Page>),
    /// --page was given (otherwise the app opens where it was left, kept in launcher.cfg).
    page_set: bool,
    size: (i32, i32),
}

pub fn usage() -> &'static str {
    "Usage: okay-launcher [--data DIR] [--config DIR] [--page NAME] [--project DIR] [--frames N] [--screenshot FILE.png] [--size WxH]\n\
     \x20      okay-launcher --headless [--data DIR]\n\
     The OkaySpace app (Home, Games, Projects, Editor, Profile) on the launcher's, account service's and editor's own code.\n\
     Pages: home, games, projects, editor, profile, edit, friends, notifications, settings, device, delete, about,\n\
     \x20      messages, chat, newgroup, servers, forums, section, post, newpost (chat, section and post: the first one),\n\
     \x20      server, signin, person (your own, as others see it), achievements, security, privacy, alerts, appearance,\n\
     \x20      storage, licences, saved, marketplace, item (the first listing), community,\n\
     \x20      newscene, add, newchat (a sheet over its page).\n\
     Phone tries: --safe-area L,T,R,B  --keyboard POINTS  --menu  --person USERNAME  --frame-time MS  --go PAGE  --shots N,N,...\n\
     \x20      --chat menu|reply|options|search|photo|groupoptions|groupmenu|people|select|forward|info|groupinfo (with --page chat)\n\
     \x20      --drag X0,Y0,X1,Y1,FIRST,LAST (a finger dragged over those frames; --drag-hold keeps it down)  --scroll POINTS\n\
     Icons: --write-icon FILE.png [--icon-size N]   --write-launch FILE.png [--size WxH]\n"
}

fn parse_args(mut it: impl Iterator<Item = String>) -> Result<Args, String> {
    let mut a = Args {
        headless: false,
        sheet: None,
        safe_area: None,
        keyboard: None,
        menu: false,
        chat: None,
        frame_time: None,
        go: None,
        shots: Vec::new(),
        drag: None,
        scroll: None,
        person: None,
        write_icon: None,
        write_launch: None,
        icon_size: 1024,
        data: None,
        config: None,
        project: None,
        frames: 0,
        screenshot: None,
        page: (Section::Home, None),
        page_set: false,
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
                a.page_set = true;
                match p.to_ascii_lowercase().as_str() {
                    "newscene" => {
                        a.sheet = Some(Sheet::NewScene);
                        a.page = (Section::Create, None);
                        continue;
                    }
                    "add" => {
                        a.sheet = Some(Sheet::AddObject);
                        a.page = (Section::Create, None);
                        continue;
                    }
                    "newchat" => {
                        a.sheet = Some(Sheet::NewChat);
                        a.page = (Section::Home, Some(Page::Messages));
                        continue;
                    }
                    _ => {}
                }
                a.page = page_named(&p).ok_or(format!("no page called {}", p))?;
            }
            "--go" => {
                let p = it.next().ok_or("--go needs a page")?;
                a.go = Some(page_named(&p).ok_or(format!("no page called {}", p))?);
            }
            "--safe-area" => {
                let v = it.next().ok_or("--safe-area needs L,T,R,B")?;
                let n: Vec<f32> = v.split(',').filter_map(|x| x.trim().parse().ok()).collect();
                if n.len() != 4 {
                    return Err("--safe-area needs L,T,R,B".into());
                }
                a.safe_area = Some([n[0], n[1], n[2], n[3]]);
            }
            "--keyboard" => {
                a.keyboard = Some(it.next().and_then(|n| n.parse().ok()).ok_or("--keyboard needs points")?);
            }
            "--menu" => a.menu = true,
            "--chat" => {
                let d = it.next().ok_or("--chat needs what to show")?;
                if !chat::chat_demo_names().contains(&d.as_str()) {
                    return Err(format!("--chat: nothing called {}", d));
                }
                a.chat = Some(d);
            }
            "--person" => {
                a.person = Some(it.next().ok_or("--person needs a username")?);
                a.page = (Section::Profile, Some(Page::Person));
                a.page_set = true;
            }
            "--frame-time" => {
                let ms: f64 = it.next().and_then(|n| n.parse().ok()).ok_or("--frame-time needs milliseconds")?;
                a.frame_time = Some(ms / 1000.0);
            }
            "--shots" => {
                let v = it.next().ok_or("--shots needs frame numbers")?;
                a.shots = v.split(',').filter_map(|x| x.trim().parse().ok()).collect();
            }
            "--drag" | "--drag-hold" => {
                let v = it.next().ok_or("--drag needs X0,Y0,X1,Y1,FIRST,LAST")?;
                let n: Vec<f32> = v.split(',').filter_map(|x| x.trim().parse().ok()).collect();
                if n.len() != 6 {
                    return Err("--drag needs X0,Y0,X1,Y1,FIRST,LAST".into());
                }
                a.drag = Some(([n[0], n[1], n[2], n[3], n[4], n[5]], arg == "--drag-hold"));
            }
            "--scroll" => a.scroll = Some(it.next().and_then(|n| n.parse().ok()).ok_or("--scroll needs points")?),
            "--write-icon" => a.write_icon = Some(PathBuf::from(it.next().ok_or("--write-icon needs a file")?)),
            "--write-launch" => a.write_launch = Some(PathBuf::from(it.next().ok_or("--write-launch needs a file")?)),
            "--icon-size" => a.icon_size = it.next().and_then(|n| n.parse().ok()).ok_or("--icon-size needs a number")?,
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
    /// Public profiles (yours and the one open), Settings' pages and the watch for new achievements (profile.rs,
    /// settings.rs, achievements.rs).
    people: People,
    settings: SettingsState,
    ach_watch: achievements::Watch,
    social: Social,
    /// Messages, the forums and the game server list.
    chats: Chats,
    forums: Forums,
    servers: Servers,
    /// The Marketplace and the Community showcase (marketplace.rs, community_hub.rs).
    market: marketplace::Market,
    /// The Options sheet's choices (a message, a post, a server or a person tapped) and what they are about.
    actions: Vec<Act>,
    actions_about: String,
    /// What the Report sheet reports.
    report: Option<ReportTarget>,
    delete: DeleteForm,
    editor: EditorView,
    /// Projects in the cloud and shared games (cloud.rs, share.rs).
    cloud: cloud::CloudView,
    /// What the last action said; shown as a toast on the next frame.
    status: String,
    /// The design system this frame (colours, the column, the clock).
    k: Kit,
    /// The clock (seconds): OkayUI's, or frames times a fixed step (--frame-time).
    now: f64,
    frame_time: Option<f64>,
    frames: u64,
    /// The motion of the page now coming in, and when it started.
    motion: Option<(Motion, f64)>,
    /// A sheet over the page, when it opened, and when it started closing.
    sheet: Option<Sheet>,
    sheet_t0: f64,
    sheet_closing: Option<f64>,
    /// The sheet's content height last frame (its height this frame).
    sheet_h: f32,
    toast: Option<Toast>,
    /// The pointer was down last frame (a gesture starts on a new press).
    was_down: bool,
    /// What moves on a phone: the two pages of a slide, the fingers' drags, each page's scroll position (chrome.rs).
    stage: chrome::Stage,
    /// Reduce motion (the person's appearance, OkayUI's `reduceMotion`, the one switch the launcher and the editor share):
    /// slides become short fades, the rest happens at once. Read from `crate::appearance()` each frame (Settings > Appearance
    /// changes it).
    reduce_motion: bool,
    /// The side menu's search box.
    menu_search: TextBox,
    /// Screenshots of a gesture half way: a scripted drag (x0, y0, x1, y1, first frame, last frame) and whether the finger
    /// stays down after it (--drag).
    drag_script: Option<([f32; 6], bool)>,
    /// Pull to refresh: the gesture (the finger's, or the pointer's from where it was pressed at the top of the page).
    pull: gesture::Pull,
    pull_start: Option<f32>,
    /// The side menu (a phone).
    drawer: gesture::Drawer,
    /// The page's content is scrolled down (the header then shows its bottom line over it).
    scrolled: bool,
    /// How many points the on-screen keyboard covers this frame.
    keyboard: f32,
    /// The sign-in page: sending (2 the frame that shows it, 1 the frame that waits for the server), and the box to give the
    /// keyboard to next (Return in the one before it).
    login_busy: u8,
    login_focus: Option<forms::AuthField>,
    /// Friends and notifications load on the frame after their placeholders were shown.
    loading_shown: bool,
    /// The read that holds the account away from the frame, and what the frame knew of it (work.rs).
    work: work::Work,
    /// Games: the search box.
    search: TextBox,
    /// Home: how far "Continue playing" is scrolled sideways, and the drag that scrolls it.
    shelf_x: f32,
    shelf_drag: Option<(f32, f32)>,
    /// The safe area this frame (left, top, right, bottom).
    safe: [f32; 4],
    /// A scrolling area's own inner margin (measured on the first frame) and where the page's was put this frame.
    child_pad: f32,
    child_at: f32,
    /// A buzz to make at the start of the next frame (a phone only).
    pending_haptic: Option<i32>,
    /// The tab shown was tapped again: scroll its page to the top.
    pending_top: bool,
    /// The pointer was down on the frame before this one (a press starts this frame when it is down now and was not).
    prev_down: bool,
    /// "Continue playing" moved under the finger since the press (its cards do not open).
    shelf_moved: bool,
    /// Where the app was left (launcher.cfg's app_place), written when it changes; not kept on runs with --frames.
    place: String,
    remember_place: bool,
    /// The app's own updates: its versions list and its content (updates.rs).
    updates: updates::Updates,
    /// `--chat`: what to show once the conversation is read (screenshots).
    chat_demo: Option<String>,
}

/// The launcher.cfg key that keeps where the app was left (nav::Nav::place).
const PLACE_KEY: &str = "app_place";

/// The side margin on a phone (the content never touches the screen's edge).
const MARGIN: f32 = 16.0;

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
            people: People::default(),
            settings: SettingsState::default(),
            ach_watch: Default::default(),
            social: Social::default(),
            chats: Chats::default(),
            forums: Forums::default(),
            servers: Servers::default(),
            market: marketplace::Market::default(),
            actions: Vec::new(),
            actions_about: String::new(),
            report: None,
            delete: DeleteForm::default(),
            editor: EditorView::default(),
            cloud: cloud::CloudView::default(),
            status: String::new(),
            k: Kit { l: style::Look::from_design(|_| crate::Rgba(0)), phone: true, now: 0.0, col: 358.0, blocked: false, still: false },
            now: 0.0,
            frame_time: None,
            frames: 0,
            motion: None,
            sheet: None,
            sheet_t0: 0.0,
            sheet_closing: None,
            sheet_h: 360.0,
            toast: None,
            was_down: false,
            stage: chrome::Stage::default(),
            reduce_motion: false,
            menu_search: TextBox::new(48),
            drag_script: None,
            pull: gesture::Pull::default(),
            pull_start: None,
            drawer: gesture::Drawer::default(),
            scrolled: false,
            keyboard: 0.0,
            login_busy: 0,
            login_focus: None,
            loading_shown: false,
            work: Default::default(),
            search: TextBox::new(64),
            shelf_x: 0.0,
            shelf_drag: None,
            safe: [0.0; 4],
            child_pad: 6.0, // OkayUI's own inner margin of a scrolling area (measured again every frame)
            child_at: 0.0,
            pending_haptic: None,
            pending_top: false,
            prev_down: false,
            shelf_moved: false,
            place: String::new(),
            remember_place: false,
            updates: updates::Updates::off("desktop"),
            chat_demo: None,
        };
        app.updates = updates::Updates::start(&app.launcher.data_dir(), app.device);
        if app.account.as_ref().is_some_and(|a| a.signed_in()) {
            app.work_frame(); // what the first frame knows of the account (work.rs)
            app.keep_alive_away(); // renewed on a thread: the first frame does not wait for the server
        }
        app
    }

    fn signed_in(&self) -> bool {
        self.is_signed_in()
    }

    /// Go to a section, on the page it was left on (and leave what the last page said behind): a short fade between sections.
    fn go(&mut self, s: Section) {
        let before = (self.nav.section, self.nav.page());
        self.nav.go(s);
        if (self.nav.section, self.nav.page()) != before {
            if s == Section::Messages {
                self.chats.fresh = false; // the conversations are read again, as opening the list does
            }
            self.motion = Some((Motion::Tab, self.now));
            self.pull_start = None;
        }
    }
    /// A tab or a sidebar row was tapped: another section fades in; the section shown goes back to its first page, or on its
    /// first page scrolls to the top.
    fn tap(&mut self, s: Section) {
        match self.nav.tap(s) {
            Tap::Switched => {
                if s == Section::Messages {
                    self.chats.fresh = false;
                }
                self.motion = Some((Motion::Tab, self.now));
                self.pull_start = None;
            }
            Tap::ToFirstPage => self.motion = Some((Motion::Pop, self.now)),
            Tap::ToTop => self.pending_top = true,
        }
    }
    /// Escape or a phone's back button: a sheet closes; else back one page, or from a section's first page to Home.
    pub(super) fn back_key(&mut self) {
        if self.chats.viewer.take().is_some() {
            return;
        }
        if self.active_sheet().is_some() {
            self.close_sheet();
            return;
        }
        if self.drawer.open {
            self.drawer.hide(self.now);
            return;
        }
        match self.nav.back_key() {
            BackKey::Popped => self.motion = Some((Motion::Pop, self.now)),
            BackKey::WentHome => self.motion = Some((Motion::Tab, self.now)),
            BackKey::Nothing => {}
        }
    }
    /// Open a page in the section shown: it slides in from the right (Delete account opens as a sheet over Settings).
    fn open(&mut self, p: Page) {
        let before = self.nav.clone();
        self.nav.open(p);
        if p == Page::Delete {
            self.sheet_t0 = self.now;
            self.sheet_closing = None;
        } else if self.nav != before {
            let pushed = self.nav.depth() > before.depth();
            self.motion = Some((if pushed { Motion::Push } else { Motion::Pop }, self.now));
        }
        self.opened(p);
    }
    /// A page was opened: what it shows is read again.
    fn opened(&mut self, p: Page) {
        match p {
            Page::Friends | Page::Notifications => self.social.fresh = false,
            Page::Messages => self.chats.fresh = false,
            Page::Saved => {
                if let Some(a) = self.account.as_mut() {
                    self.chats.load_starred(a);
                }
            }
            Page::Servers => self.servers.fresh = false,
            Page::Marketplace | Page::Community => self.market.fresh = false,
            Page::MarketItem => self.market.reviews_for = -1,
            Page::NewListing => self.market.listing = None,
            Page::Downloads => self.market.files = None,
            Page::Forums => self.forums.fresh = false,
            Page::Chat => self.chats.open_fresh = false,
            Page::ForumThread => self.forums.posts_fresh = false,
            Page::ServerInfo => self.servers.players_asked = false,
            Page::Edit => self.profile.loaded = None,
            Page::Main => self.people.mine_read = false,
            Page::Person => self.people.fresh = false,
            Page::Privacy => self.settings.privacy = None,
            Page::Storage => self.settings.storage = None,
            Page::Delete => self.delete = DeleteForm::default(),
            Page::SignIn => {
                self.login_busy = 0;
                self.login_focus = None;
            }
            _ => {}
        }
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
    /// Pictures at these frames too, and the page to go to after the first frame.
    shots: Vec<i32>,
    go: Option<(Section, Option<Page>)>,
    /// The exit code once it ended.
    pub code: i32,
}

impl Running {
    /// One frame. False when the program should end (the window closed, --frames reached, an error).
    pub fn frame(&mut self) -> bool {
        self.app.launcher.pump_downloads();
        self.app.updates.frame();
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
        self.app.frames = self.frames as u64;
        if self.frames == 1 {
            if let Some((sec, page)) = self.go.take() {
                self.app.go(sec);
                if let Some(p) = page {
                    self.app.open(p);
                }
            }
        }
        // where the app is, kept for the next run (only when it changed)
        if self.app.remember_place {
            let place = self.app.nav.place();
            if place != self.app.place {
                let _ = self.app.launcher.set_setting(PLACE_KEY, &place);
                self.app.place = place;
            }
        }
        if self.shots.contains(&self.frames) {
            if let Some(base) = self.screenshot.as_ref() {
                let stem = base.with_extension("");
                let shot = PathBuf::from(format!("{}-{}.png", stem.display(), self.frames));
                match self.ui.save_png(&shot) {
                    Ok(()) => println!("screenshot: {}", shot.display()),
                    Err(e) => eprintln!("okay-launcher: screenshot: {}", e),
                }
            }
        }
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
    start_with(args, None)
}

/// [`start`] with an account already opened: tests and screenshots answer its requests as a fake server
/// ([`Account::set_http`]), so no request leaves the process.
pub fn start_with_account(args: Vec<String>, account: Account) -> Result<Option<Running>, i32> {
    start_with(args, Some(account))
}

fn start_with(args: Vec<String>, given: Option<Account>) -> Result<Option<Running>, i32> {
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
    if args.write_icon.is_some() || args.write_launch.is_some() {
        let mut code = 0;
        if let Some(p) = args.write_icon.as_deref() {
            if let Err(e) = crate::write_app_icon_png(p, args.icon_size, args.icon_size, true) {
                eprintln!("okay-launcher: {}", e);
                code = 1;
            }
        }
        if let Some(p) = args.write_launch.as_deref() {
            if let Err(e) = crate::write_app_icon_png(p, args.size.0, args.size.1, false) {
                eprintln!("okay-launcher: {}", e);
                code = 1;
            }
        }
        return if code == 0 { Ok(None) } else { Err(code) };
    }
    let mut launcher = match Launcher::open(args.data.as_deref()) {
        Ok(l) => l,
        Err(e) => {
            eprintln!("okay-launcher: {}", e);
            return Err(1);
        }
    };
    // an account of the app's own (not one a test gave, which answers as a fake server) lets Messages look at the server
    // from a thread of its own, on the same folders
    let own_account = given.is_none();
    let account = match given {
        Some(a) => Ok(a),
        None => Account::open(args.data.as_deref(), args.config.as_deref()).map_err(|e| e.message),
    };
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
    let mut ui = match Ui::open("OkaySpace (Rust)", args.size.0, args.size.1) {
        Ok(u) => u,
        Err(e) => {
            eprintln!("okay-launcher: {}", e);
            return Err(1);
        }
    };
    if let Some(sa) = args.safe_area {
        ui.set_safe_area(sa);
    }
    // no keyboard at the start (the inset is OkayUI's, kept between windows of one process), or the one --keyboard tries
    ui.set_keyboard_inset(args.keyboard.unwrap_or(0.0));
    let saved = launcher.setting(PLACE_KEY).unwrap_or_default();
    let mut app = App::new(launcher, account);
    app.drag_script = args.drag;
    if own_account {
        app.chats.live.paths = Some((args.data.clone(), args.config.clone()));
    }
    app.stage.forced_scroll = args.scroll;
    app.frame_time = args.frame_time;
    app.chat_demo = args.chat;
    app.remember_place = args.frames == 0;
    app.place = saved.clone();
    app.go(args.page.0);
    if let Some(p) = args.page.1 {
        app.open(p);
    }
    if !args.page_set && args.project.is_none() && args.sheet.is_none() {
        // where the app was left last time (a page that needs an account closes on the first frame when signed out)
        if let Some(n) = Nav::from_place(&saved) {
            app.nav = n;
        }
    }
    app.motion = None; // the first page is simply there
    if args.menu {
        app.drawer.show(-10.0); // already open
    }
    if let Some(who) = args.person.as_deref() {
        app.people.target = Some((who.to_string(), true));
    }
    if let Some(sh) = args.sheet {
        app.open_sheet(sh);
        app.sheet_t0 = -10.0; // already open
    }
    if args.page.1 == Some(Page::Delete) {
        app.sheet_t0 = -10.0;
    }
    if let Some(dir) = args.project.as_deref() {
        let name = dir.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
        let page = app.nav.section;
        app.open_in_editor(Some((name, dir.to_path_buf()))); // with autosave, and OKAY_APP_EDITOR's steps (editor/screen.rs)
        if args.page.0 != Section::Home {
            app.go(page);
        }
        app.motion = None;
    }
    Ok(Some(Running { app, ui, frames: 0, max_frames: args.frames, screenshot: args.screenshot, shots: args.shots, go: args.go, code: 0 }))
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
        assert_eq!(a.page, (Section::Profile, Some(Page::Device)));
        assert_eq!(a.frames, 3);
        assert_eq!(parse(&["--page", "library"]).unwrap().page, (Section::Games, None));
        assert_eq!(parse(&["--page", "Editor"]).unwrap().page, (Section::Create, None)); // older names still work
        assert_eq!(parse(&["--page", "projects"]).unwrap().page, (Section::Create, None));
        assert_eq!(parse(&["--page", "create"]).unwrap().page, (Section::Create, None));
        assert_eq!(parse(&["--page", "messages"]).unwrap().page, (Section::Messages, None));
        assert_eq!(parse(&["--page", "delete"]).unwrap().page, (Section::Profile, Some(Page::Delete)));
        let b = parse(&["--project", "/p", "--config", "/c"]).unwrap();
        assert_eq!((b.project, b.config), (Some(PathBuf::from("/p")), Some(PathBuf::from("/c"))));
        assert!(parse(&["--page", "store"]).is_err());
        assert!(parse(&["--frames"]).is_err());
        assert_eq!(parse(&["--size", "390x844"]).unwrap().size, (390, 844));
        assert!(parse(&["--size", "390"]).is_err());
        assert!(parse(&["--what"]).is_err());
        let c =
            parse(&["--page", "signin", "--safe-area", "0,47,0,34", "--frame-time", "16", "--go", "friends", "--shots", "2,4"]).unwrap();
        assert_eq!((c.page, c.sheet), ((Section::Profile, Some(Page::SignIn)), None));
        assert_eq!(c.safe_area, Some([0.0, 47.0, 0.0, 34.0]));
        assert_eq!(c.frame_time, Some(0.016));
        assert_eq!(c.go, Some((Section::Profile, Some(Page::Friends))));
        assert_eq!(c.shots, [2, 4]);
        assert_eq!(parse(&["--page", "newscene"]).unwrap().page, (Section::Create, None));
        assert_eq!(parse(&["--page", "add"]).unwrap().sheet, Some(Sheet::AddObject));
        assert!(parse(&["--safe-area", "1,2"]).is_err());
        let k = parse(&["--keyboard", "336", "--menu"]).unwrap();
        assert_eq!((k.keyboard, k.menu), (Some(336.0), true));
        assert!(parse(&["--keyboard", "x"]).is_err());
        let d = parse(&["--write-icon", "/t/i.png", "--icon-size", "180"]).unwrap();
        assert_eq!((d.write_icon, d.icon_size), (Some(PathBuf::from("/t/i.png")), 180));
        assert_eq!(parse(&["--help"]).err(), Some(String::new()));
    }

    #[test]
    fn c_entry_points() {
        let prog = std::ffi::CString::new("okay-launcher").unwrap();
        let help = std::ffi::CString::new("--help").unwrap();
        let bad = std::ffi::CString::new("--bogus").unwrap();
        let mut code = -1;
        // writing the icon and the launch screen ends the program
        let dir = std::env::temp_dir().join(format!("okay_icon_{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        let icon = std::ffi::CString::new(dir.join("i.png").to_string_lossy().into_owned()).unwrap();
        let (wi, sz) = (std::ffi::CString::new("--write-icon").unwrap(), std::ffi::CString::new("--icon-size").unwrap());
        let n = std::ffi::CString::new("120").unwrap();
        let argv = [prog.as_ptr(), wi.as_ptr(), icon.as_ptr(), sz.as_ptr(), n.as_ptr()];
        assert!(unsafe { okay_rust_app_start(5, argv.as_ptr(), &mut code) }.is_null());
        assert_eq!(code, 0);
        let png = std::fs::read(dir.join("i.png")).unwrap();
        assert_eq!(&png[..8], b"\x89PNG\r\n\x1a\n");
        let _ = std::fs::remove_dir_all(&dir);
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
