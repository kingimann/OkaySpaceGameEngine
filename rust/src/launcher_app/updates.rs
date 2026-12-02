//! The app's own updates over the internet: a notice on Home when a newer app build is published, the "Update required" screen
//! when this build is older than the oldest one still supported, and the Updates part of Profile > Settings > About (what runs,
//! what is newest, its notes, the button that gets it, and the app's content version). Every rule is the engine's
//! (engine/src/CApi/Updates.cpp, okay_updates_*): the signed app versions list on our own server, the size and SHA-256 check of
//! a download, and the app's content through Live Updates. This file only carries values across and draws them.
//!
//! What can be updated where (Apple and Google's rules, not a choice of ours):
//!   * iOS: the program is never replaced by the app itself (Apple's App Review guideline 2.5.2: an app may not download and
//!     run new code, and iOS's code signing refuses it anyway). The app shows the notes and opens the new .ipa's link in Safari;
//!     it is installed with Sideloadly until the app is on TestFlight, which then updates it by itself.
//!   * Android (outside Google Play): the app downloads the new .apk from our server, checks its size and SHA-256, and hands it
//!     to Android's installer, which asks the person.
//!   * The browser version updates by itself (the page is replaced), so nothing here runs there.
//!   * Everywhere but the browser: the app's content (text, pictures, templates, a live config of switches and messages)
//!     comes through Live Updates and is checked file by file.
//!
//! docs/feature_map/17-launcher-platform.md 17.1.15, docs/feature_map/18-*.md 18.11.

use super::kit::{Row, Variant};
use super::nav::Device;
use super::style::{space, text};
use super::App;
use crate::account::http_tramp;
use crate::{cstr, ffi, text as c_text, Frame, HttpFn, Icon};
use std::os::raw::{c_char, c_float, c_int, c_void};
use std::path::Path;
use std::time::Instant;

// ---- the C interface (engine/include/okay/CApi/okay.h, "the app's own updates") ----------------------------------------------

#[allow(non_camel_case_types)]
#[repr(C)]
pub struct okay_updates {
    _private: [u8; 0],
}

#[allow(non_camel_case_types)]
#[repr(C)]
pub struct okay_app_update_info {
    pub state: c_int,
    pub listed: c_int,
    pub version: *const c_char,
    pub build: c_int,
    pub date: *const c_char,
    pub notes: *const c_char,
    pub url: *const c_char,
    pub sha256: *const c_char,
    pub size: i64,
    pub minimum: *const c_char,
    pub minimum_build: c_int,
    pub progress: c_float,
    pub message: *const c_char,
    pub file: *const c_char,
    pub can_install: c_int,
}

#[allow(non_camel_case_types)]
#[repr(C)]
pub struct okay_content_info {
    pub state: c_int,
    pub version: i64,
    pub pending: i64,
    pub progress: c_float,
    pub rolled_back: c_int,
    pub message: *const c_char,
}

extern "C" {
    fn okay_updates_open(data_dir: *const c_char, platform: *const c_char, version: *const c_char, build: c_int) -> *mut okay_updates;
    fn okay_updates_close(u: *mut okay_updates);
    fn okay_updates_set_http(u: *mut okay_updates, f: ffi::okay_http_fn, user: *mut c_void) -> c_int;
    fn okay_updates_set_server(u: *mut okay_updates, server_url: *const c_char, trusted_keys: *const c_char) -> c_int;
    fn okay_updates_check(u: *mut okay_updates, wait: c_int) -> c_int;
    fn okay_updates_poll(u: *mut okay_updates) -> c_int;
    fn okay_updates_info(u: *mut okay_updates, out: *mut okay_app_update_info) -> c_int;
    fn okay_updates_download(u: *mut okay_updates, wait: c_int) -> c_int;
    fn okay_updates_install(u: *mut okay_updates) -> c_int;
    fn okay_updates_content_start(u: *mut okay_updates) -> c_int;
    fn okay_updates_content_tick(u: *mut okay_updates, dt: c_float) -> c_int;
    fn okay_updates_content_check(u: *mut okay_updates, wait: c_int) -> c_int;
    fn okay_updates_content_apply(u: *mut okay_updates) -> c_int;
    fn okay_updates_content_info(u: *mut okay_updates, out: *mut okay_content_info) -> c_int;
    fn okay_updates_content_file(u: *mut okay_updates, name: *const c_char) -> *mut c_char;
    fn okay_updates_config(u: *mut okay_updates, key: *const c_char) -> *mut c_char;
}

// ---- what this build is -----------------------------------------------------------------------------------------------------

/// This app's version: OKAY_APP_VERSION when cargo built it (the iOS and Android build scripts set it), else 1.0.0.
pub const APP_VERSION: &str = match option_env!("OKAY_APP_VERSION") {
    Some(v) => v,
    None => "1.0.0",
};

/// This app's build number: OKAY_APP_BUILD when cargo built it (CI's run number), else 0 (a build made by hand).
pub fn app_build() -> i32 {
    option_env!("OKAY_APP_BUILD").and_then(|b| b.trim().parse().ok()).unwrap_or(0)
}

/// The app versions list's platform name for this program: "ios-test" (the sideloaded iPhone app), "android", "web", or
/// "desktop" (the PC program, which the launcher updates: no app updates there). `forced` (OKAY_APP_PLATFORM) tries another
/// platform's notices on a desktop.
pub fn platform_name(device: Device, forced: Option<&str>) -> String {
    if let Some(p) = forced.map(str::trim).filter(|p| !p.is_empty()) {
        return p.to_ascii_lowercase();
    }
    match device {
        Device::Web => "web".into(),
        Device::Phone if cfg!(target_os = "android") => "android".into(),
        Device::Phone => "ios-test".into(),
        Device::Desktop => "desktop".into(),
    }
}

// ---- the answers, as Rust values ----------------------------------------------------------------------------------------------

/// Where the app's own update stands (OKAY_UPDATE_*).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum State {
    #[default]
    NotChecked,
    Checking,
    UpToDate,
    Available,
    Required,
    Downloading,
    Ready,
    Failed,
    Off,
}

impl State {
    fn of(n: c_int) -> State {
        match n {
            1 => State::Checking,
            2 => State::UpToDate,
            3 => State::Available,
            4 => State::Required,
            5 => State::Downloading,
            6 => State::Ready,
            7 => State::Failed,
            8 => State::Off,
            _ => State::NotChecked,
        }
    }
}

/// The newest build the list names for this platform, and what the check said.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct AppUpdate {
    pub state: State,
    /// The list has a build for this platform (the fields below are about it).
    pub listed: bool,
    pub version: String,
    pub build: i32,
    pub date: String,
    pub notes: String,
    pub url: String,
    pub size: i64,
    pub minimum: String,
    pub minimum_build: i32,
    pub progress: f32,
    pub message: String,
    /// The app downloads and installs it itself (Android); otherwise it opens the link.
    pub can_install: bool,
}

/// The app's content (Live Updates).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Content {
    /// 0 off, 1 up to date, 2 checking, 3 downloading, 4 waiting to apply, 5 offline, 6 failed.
    pub state: i32,
    pub version: i64,
    pub pending: i64,
    pub rolled_back: bool,
    pub message: String,
}

/// What the person can do about an update.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    /// Android: download it and check it, then install.
    Download,
    /// Android: it is downloaded and checked; hand it to the installer.
    Install,
    /// iOS and the rest: open its link (Safari downloads it).
    OpenLink,
}

/// A notice to show: on Home (a row that opens the Updates part of About) and as the required-update screen.
#[derive(Clone, Debug, PartialEq)]
pub struct Notice {
    pub title: String,
    pub body: String,
    /// The button's words and what it does (None while downloading).
    pub action: Option<(String, Action)>,
    /// The old build can no longer be used.
    pub required: bool,
}

/// "12.4 MB", "830 KB" (0 or less: "").
pub fn size_text(bytes: i64) -> String {
    if bytes <= 0 {
        String::new()
    } else if bytes >= 1024 * 1024 {
        format!("{:.1} MB", bytes as f64 / (1024.0 * 1024.0))
    } else {
        format!("{} KB", (bytes + 1023) / 1024)
    }
}

/// "1.0.0 (build 42)", or just the version when the build is not known (0).
pub fn version_text(version: &str, build: i32) -> String {
    match (version.is_empty(), build > 0) {
        (false, true) => format!("{} (build {})", version, build),
        (false, false) => version.to_string(),
        (true, true) => format!("build {}", build),
        (true, false) => "not known".to_string(),
    }
}

/// What the person can do now on `platform`.
pub fn action_for(platform: &str, u: &AppUpdate) -> Option<(String, Action)> {
    if !u.listed {
        return None;
    }
    match (u.state, u.can_install) {
        (State::Available | State::Required | State::Failed, true) => {
            let size = size_text(u.size);
            let label = if size.is_empty() { "Download and install".to_string() } else { format!("Download and install ({})", size) };
            Some((label, Action::Download))
        }
        (State::Ready, true) => Some(("Install".to_string(), Action::Install)),
        (State::Available | State::Required, false) if platform.starts_with("ios") => {
            Some(("Get the new version in Safari".to_string(), Action::OpenLink))
        }
        (State::Available | State::Required, false) => Some(("Open the download".to_string(), Action::OpenLink)),
        _ => None,
    }
}

/// The words under the notes: what happens on this platform.
pub fn how_text(platform: &str, u: &AppUpdate) -> &'static str {
    if u.can_install {
        "The new version downloads from OkaySpace's own server and is checked before Android's installer asks you to confirm."
    } else if platform.starts_with("ios") {
        "iPhone apps cannot replace themselves. Safari downloads the new version; install it with Sideloadly from your computer, \
         as before. Once the app is on TestFlight it updates by itself."
    } else {
        "Open the download to get the new version."
    }
}

/// The notice for `u` (None when there is nothing to say).
pub fn notice(platform: &str, u: &AppUpdate) -> Option<Notice> {
    if !u.listed {
        return None;
    }
    let v = version_text(&u.version, u.build);
    let first_note = u.notes.lines().map(str::trim).find(|l| !l.is_empty()).unwrap_or("").to_string();
    let (title, body, required) = match u.state {
        State::Available => {
            ("Update available".to_string(), if first_note.is_empty() { format!("Version {} is ready.", v) } else { first_note }, false)
        }
        State::Required => (
            "Update required".to_string(),
            format!("This version of OkaySpace is no longer supported. Install version {} to keep using the app.", v),
            true,
        ),
        State::Downloading => ("Downloading the update".to_string(), format!("Version {}", v), false),
        State::Ready => ("Ready to install".to_string(), format!("Version {} is downloaded and checked.", v), false),
        _ => return None,
    };
    Some(Notice { title, body, action: action_for(platform, u), required })
}

// ---- the updater --------------------------------------------------------------------------------------------------------------

/// The engine's updater for this app (None where there are no app updates: the PC program, a build with no server).
pub struct Updates {
    ptr: *mut okay_updates,
    pub platform: String,
    pub info: AppUpdate,
    pub content: Content,
    http: Option<Box<HttpFn>>,
    last: Option<Instant>,
    /// Install as soon as the download is checked (the person pressed "Download and install").
    install_after_download: bool,
    /// What the last action said (the app shows it as a toast).
    pub said: String,
}

impl Drop for Updates {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe { okay_updates_close(self.ptr) }
        }
    }
}

impl Updates {
    /// Nothing to update (the PC program).
    pub fn off(platform: &str) -> Updates {
        Updates {
            ptr: std::ptr::null_mut(),
            platform: platform.to_string(),
            info: AppUpdate { state: State::Off, ..Default::default() },
            content: Content::default(),
            http: None,
            last: None,
            install_after_download: false,
            said: String::new(),
        }
    }

    /// Open the updater on the app's data folder for `platform` ("desktop" = off).
    pub fn open(data: &Path, platform: &str, version: &str, build: i32) -> Updates {
        if platform == "desktop" {
            return Updates::off(platform);
        }
        let (d, p, v) = (cstr(&data.to_string_lossy()), cstr(platform), cstr(version));
        let ptr = unsafe { okay_updates_open(d.as_ptr(), p.as_ptr(), v.as_ptr(), build) };
        let mut u = Updates::off(platform);
        u.ptr = ptr;
        u.read();
        u
    }

    /// The app at start: the content's start-up step and a check in the background.
    pub fn start(data: &Path, device: Device) -> Updates {
        let forced = std::env::var("OKAY_APP_PLATFORM").ok();
        let platform = platform_name(device, forced.as_deref());
        let mut u = Updates::open(data, &platform, APP_VERSION, app_build());
        u.content_start();
        u.check(false);
        u
    }

    pub fn active(&self) -> bool {
        !self.ptr.is_null() && self.info.state != State::Off
    }

    /// Tests: another server and update key ("" = none).
    pub fn set_server(&mut self, server: &str, keys: &str) -> bool {
        if self.ptr.is_null() {
            return false;
        }
        let (s, k) = (cstr(server), cstr(keys));
        let ok = unsafe { okay_updates_set_server(self.ptr, s.as_ptr(), k.as_ptr()) } == ffi::OKAY_OK;
        self.read();
        ok
    }

    /// Tests: answer the requests with `f` (a fake server). Every check and download then runs on the caller's thread.
    pub fn set_http(&mut self, f: Option<HttpFn>) -> bool {
        if self.ptr.is_null() {
            return false;
        }
        match f {
            None => {
                let ok = unsafe { okay_updates_set_http(self.ptr, None, std::ptr::null_mut()) } == ffi::OKAY_OK;
                self.http = None;
                ok
            }
            Some(f) => {
                let mut boxed: Box<HttpFn> = Box::new(f);
                let user = &mut *boxed as *mut HttpFn as *mut c_void;
                let ok = unsafe { okay_updates_set_http(self.ptr, Some(http_tramp), user) } == ffi::OKAY_OK;
                self.http = Some(boxed);
                ok
            }
        }
    }

    fn wait(&self, wait: bool) -> c_int {
        (wait || self.http.is_some()) as c_int
    }

    fn read(&mut self) {
        if self.ptr.is_null() {
            return;
        }
        let mut i: okay_app_update_info = unsafe { std::mem::zeroed() };
        if unsafe { okay_updates_info(self.ptr, &mut i) } == ffi::OKAY_OK {
            self.info = AppUpdate {
                state: State::of(i.state),
                listed: i.listed != 0,
                version: c_text(i.version),
                build: i.build,
                date: c_text(i.date),
                notes: c_text(i.notes),
                url: c_text(i.url),
                size: i.size,
                minimum: c_text(i.minimum),
                minimum_build: i.minimum_build,
                progress: i.progress,
                message: c_text(i.message),
                can_install: i.can_install != 0,
            };
        }
        let mut c: okay_content_info = unsafe { std::mem::zeroed() };
        if unsafe { okay_updates_content_info(self.ptr, &mut c) } == ffi::OKAY_OK {
            self.content = Content {
                state: c.state,
                version: c.version,
                pending: c.pending,
                rolled_back: c.rolled_back != 0,
                message: c_text(c.message),
            };
        }
    }

    /// Read the app versions list (in the background unless `wait`).
    pub fn check(&mut self, wait: bool) {
        if self.active() {
            unsafe { okay_updates_check(self.ptr, self.wait(wait)) };
            self.read();
        }
    }

    /// Once a frame: take a finished check or download, and run the content's clock. True when something changed.
    pub fn frame(&mut self) -> bool {
        if self.ptr.is_null() {
            return false;
        }
        let now = Instant::now();
        let dt = self.last.map(|t| now.duration_since(t).as_secs_f32()).unwrap_or(0.0).min(1.0);
        self.last = Some(now);
        let finished = unsafe { okay_updates_poll(self.ptr) } == 1;
        let applied = unsafe { okay_updates_content_tick(self.ptr, dt) } == 1;
        let before = (self.info.state, self.content.clone());
        self.read();
        if finished && self.install_after_download && self.info.state == State::Ready {
            self.install_after_download = false;
            self.install();
        }
        finished || applied || before != (self.info.state, self.content.clone())
    }

    /// A pull to refresh: the list and the content are checked again.
    pub fn refresh(&mut self) {
        if self.ptr.is_null() || self.info.state == State::Off {
            return;
        }
        if !matches!(self.info.state, State::Checking | State::Downloading) {
            self.check(false);
        }
        unsafe { okay_updates_content_check(self.ptr, self.wait(false)) };
        self.read();
    }

    /// Do `a` (the notice's button).
    pub fn act(&mut self, a: Action) {
        match a {
            Action::Download => {
                self.install_after_download = true;
                if unsafe { okay_updates_download(self.ptr, self.wait(false)) } != ffi::OKAY_OK {
                    self.said = crate::Error::last(ffi::OKAY_ERR).message;
                }
                self.read();
                if self.info.state == State::Ready && self.install_after_download {
                    self.install_after_download = false;
                    self.install();
                }
            }
            Action::Install | Action::OpenLink => self.install(),
        }
    }

    fn install(&mut self) {
        let ok = unsafe { okay_updates_install(self.ptr) } == ffi::OKAY_OK;
        self.read();
        self.said = if ok { self.info.message.clone() } else { crate::Error::last(ffi::OKAY_ERR).message };
    }

    pub fn content_start(&mut self) {
        if !self.ptr.is_null() {
            unsafe { okay_updates_content_start(self.ptr) };
            self.read();
        }
    }
    /// Tests and a pull: check the content now (and wait for it).
    pub fn content_check(&mut self, wait: bool) {
        if !self.ptr.is_null() {
            unsafe { okay_updates_content_check(self.ptr, self.wait(wait)) };
            self.read();
        }
    }
    /// A safe moment (Home was pulled to refresh): a waiting content version is shown now. True when it was.
    pub fn content_apply(&mut self) -> bool {
        let r = !self.ptr.is_null() && unsafe { okay_updates_content_apply(self.ptr) } == 1;
        self.read();
        r
    }
    /// The downloaded file for a content name ("home/whats-new.txt"), when the shown content has it.
    pub fn content_file(&self, name: &str) -> Option<String> {
        if self.ptr.is_null() {
            return None;
        }
        let n = cstr(name);
        crate::take(unsafe { okay_updates_content_file(self.ptr, n.as_ptr()) })
    }
    /// A live config value ("app.message"), when it is set.
    pub fn config(&self, key: &str) -> Option<String> {
        if self.ptr.is_null() {
            return None;
        }
        let k = cstr(key);
        crate::take(unsafe { okay_updates_config(self.ptr, k.as_ptr()) })
    }
    /// A switch of the live config ("forums" reads app.feature.forums: on/off, true/false, 1/0); `default` when unset.
    pub fn feature(&self, name: &str, default: bool) -> bool {
        match self.config(&format!("app.feature.{}", name)).as_deref().map(str::trim) {
            Some("on" | "true" | "1" | "yes") => true,
            Some("off" | "false" | "0" | "no") => false,
            _ => default,
        }
    }
}

// ---- drawing ------------------------------------------------------------------------------------------------------------------

impl App {
    /// Home's top: the update notice (a row that opens Profile > Settings > About) and the live config's message.
    pub(super) fn update_notice(&mut self, f: &mut Frame) {
        let k = self.k;
        if let Some(msg) = self.updates.config("app.message").filter(|m| !m.trim().is_empty()) {
            let warn = self.updates.config("app.message.kind").as_deref() == Some("warning");
            k.note(f, if warn { Icon::Flag } else { Icon::Info }, if warn { k.l.warning } else { k.l.info }, msg.trim());
        }
        if let Some(n) = notice(&self.updates.platform, &self.updates.info) {
            let row = Row::new(n.title.clone())
                .icon(Icon::ArrowUp, k.l.accent)
                .sub(n.body.clone())
                .badge(if n.required { "Required" } else { "New" }, if n.required { k.l.danger } else { k.l.accent })
                .chevron();
            if k.group(f, "##appupdate", &[row]).is_some() {
                self.go(super::nav::Section::Profile);
                self.open(super::nav::Page::About);
            }
        }
    }

    /// Home's "What's new" lines that came with the app's content (home/whats-new.txt: one line each).
    pub(super) fn content_news(&mut self, f: &mut Frame) {
        let Some(path) = self.updates.content_file("home/whats-new.txt") else { return };
        let Ok(t) = std::fs::read_to_string(path) else { return };
        let k = self.k;
        let rows: Vec<Row> = t
            .lines()
            .map(str::trim)
            .filter(|l| !l.is_empty() && !l.starts_with('#'))
            .take(4)
            .map(|l| Row::new(l.to_string()).icon(Icon::Sparkle, k.l.accent))
            .collect();
        if !rows.is_empty() {
            k.group(f, "##contentnews", &rows);
        }
    }

    /// The whole page when this build is no longer supported (true: drawn, nothing else is).
    pub(super) fn update_required_screen(&mut self, f: &mut Frame) -> bool {
        if self.updates.info.state != State::Required {
            return false;
        }
        let Some(n) = notice(&self.updates.platform, &self.updates.info) else { return false };
        let k = self.k;
        let button = n.action.as_ref().map(|(l, _)| (l.as_str(), Icon::ArrowUp));
        let tapped = k.empty(f, "##required", Icon::ArrowUp, &n.title, &n.body, button, None);
        if tapped == Some(0) {
            if let Some((_, a)) = n.action {
                self.updates.act(a);
            }
        }
        self.update_notes(f);
        k.para(f, how_text(&self.updates.platform, &self.updates.info), text::CAPTION + 1.0, k.l.dim, 0.0);
        true
    }

    fn update_notes(&mut self, f: &mut Frame) {
        let u = &self.updates.info;
        if u.notes.trim().is_empty() {
            return;
        }
        let k = self.k;
        k.section(f, &format!("What's new in {}", version_text(&u.version, u.build)), None);
        let (x, y) = f.cursor();
        let notes = u.notes.trim().to_string();
        let h = k.para_height(f, &notes, text::BODY, k.col - 32.0);
        k.card(f, x, y, k.col, h + 28.0, false);
        k.para_at(f, x + 16.0, y + 14.0, &notes, text::BODY, k.l.text, k.col - 32.0, false);
        f.reserve(k.col, h + 28.0 + space::M);
    }

    /// Profile > Settings > About: the Updates part (pull to refresh checks again).
    pub(super) fn updates_section(&mut self, f: &mut Frame) {
        let k = self.k;
        k.section(f, "Updates", None);
        let u = self.updates.info.clone();
        if u.state == State::Off || !self.updates.active() {
            let why = if self.device == Device::Web {
                "The browser version updates by itself when changes are made."
            } else if self.updates.platform == "desktop" {
                "On a computer the OkaySpace launcher keeps this program up to date."
            } else if u.message.is_empty() {
                "Updates are off in this build."
            } else {
                u.message.as_str()
            };
            k.note(f, Icon::Info, k.l.info, why);
            return;
        }
        let mine = version_text(APP_VERSION, app_build());
        let (status, colour) = match u.state {
            State::NotChecked | State::Checking => ("Checking…".to_string(), k.l.dim),
            State::UpToDate => ("Up to date".to_string(), k.l.success),
            State::Available => ("Update available".to_string(), k.l.accent),
            State::Required => ("Update required".to_string(), k.l.danger),
            State::Downloading => ("Downloading…".to_string(), k.l.accent),
            State::Ready => ("Downloaded and checked".to_string(), k.l.success),
            State::Failed => ("Did not work".to_string(), k.l.danger),
            State::Off => ("Off".to_string(), k.l.dim),
        };
        let mut rows = vec![
            Row::new("This app").icon(Icon::Device, k.l.info).value(mine),
            Row::new("Status").icon(Icon::Refresh, k.l.accent).badge(status, colour),
        ];
        if u.listed {
            let mut sub = Vec::new();
            if !u.date.is_empty() {
                sub.push(u.date.clone());
            }
            let s = size_text(u.size);
            if !s.is_empty() {
                sub.push(s);
            }
            let mut r = Row::new("Newest").icon(Icon::ArrowUp, k.l.accent).value(version_text(&u.version, u.build));
            if !sub.is_empty() {
                r = r.sub(sub.join(" \u{b7} "));
            }
            rows.push(r);
        }
        let content = &self.updates.content;
        let content_line = match (content.version, content.pending) {
            (_, p) if p > 0 => format!("Version {} is downloaded; it shows next time", p),
            (0, _) => "Nothing downloaded yet".to_string(),
            (v, _) => format!("Version {}", v),
        };
        rows.push(Row::new("App content").icon(Icon::Sparkle, k.l.info).sub(content_line));
        k.group(f, "##updates", &rows);
        if content.rolled_back {
            k.note(
                f,
                Icon::Flag,
                k.l.warning,
                "The newest app content did not start twice, so the app went back to the version before it.",
            );
        }
        if !u.message.is_empty() && u.state != State::UpToDate {
            k.para(f, &u.message, text::CAPTION + 1.0, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        }
        if let Some((label, a)) = action_for(&self.updates.platform, &u) {
            if k.button(f, "##updateact", &label, Some(Icon::ArrowUp), Variant::Primary) {
                self.updates.act(a);
            }
        }
        if u.listed && matches!(u.state, State::Available | State::Required | State::Ready) {
            k.para(f, how_text(&self.updates.platform, &u), text::CAPTION + 1.0, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
            self.update_notes(f);
        }
        let busy = matches!(u.state, State::Checking | State::Downloading);
        if k.button_ex(f, "##updatecheck", "Check for updates", Some(Icon::Refresh), Variant::Secondary, !busy) {
            self.updates.refresh();
        }
        if !self.updates.said.is_empty() {
            self.status = std::mem::take(&mut self.updates.said);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::HttpRequest;

    fn listed(state: State, can_install: bool) -> AppUpdate {
        AppUpdate {
            state,
            listed: true,
            version: "1.0.0".into(),
            build: 42,
            notes: "\n  Faster start\nNew icons".into(),
            size: 13_000_000,
            can_install,
            ..Default::default()
        }
    }

    #[test]
    fn words() {
        assert_eq!(size_text(0), "");
        assert_eq!(size_text(1000), "1 KB");
        assert_eq!(size_text(13_000_000), "12.4 MB");
        assert_eq!(version_text("1.0.0", 42), "1.0.0 (build 42)");
        assert_eq!(version_text("1.0.0", 0), "1.0.0");
        assert_eq!(version_text("", 7), "build 7");
        assert_eq!(version_text("", 0), "not known");
    }

    #[test]
    fn platforms() {
        assert_eq!(platform_name(Device::Web, None), "web");
        assert_eq!(platform_name(Device::Desktop, None), "desktop");
        assert_eq!(platform_name(Device::Desktop, Some(" Android ")), "android");
        assert_eq!(platform_name(Device::Desktop, Some("")), "desktop");
        let phone = platform_name(Device::Phone, None);
        assert!(phone == "android" || phone == "ios-test");
        assert!(!Updates::open(Path::new("/nonexistent"), "desktop", "1.0.0", 1).active());
    }

    #[test]
    fn notices() {
        // nothing listed, nothing to say
        assert_eq!(notice("android", &AppUpdate::default()), None);
        assert_eq!(notice("android", &listed(State::UpToDate, true)), None);
        // Android: download and install, with the size; then install
        let n = notice("android", &listed(State::Available, true)).unwrap();
        assert_eq!(n.title, "Update available");
        assert_eq!(n.body, "Faster start"); // the first line of the notes
        assert_eq!(n.action, Some(("Download and install (12.4 MB)".to_string(), Action::Download)));
        assert!(!n.required);
        let r = notice("android", &listed(State::Ready, true)).unwrap();
        assert_eq!(r.action, Some(("Install".to_string(), Action::Install)));
        assert_eq!(notice("android", &listed(State::Downloading, true)).unwrap().action, None);
        // a failed download can be tried again, but a failure says nothing on Home
        assert_eq!(action_for("android", &listed(State::Failed, true)).map(|a| a.1), Some(Action::Download));
        assert_eq!(notice("android", &listed(State::Failed, true)), None);
        // iPhone: Safari, and the words say Sideloadly
        let i = notice("ios-test", &listed(State::Required, false)).unwrap();
        assert!(i.required && i.title == "Update required" && i.body.contains("1.0.0 (build 42)"));
        assert_eq!(i.action, Some(("Get the new version in Safari".to_string(), Action::OpenLink)));
        assert!(how_text("ios-test", &listed(State::Required, false)).contains("Sideloadly"));
        assert!(how_text("android", &listed(State::Available, true)).contains("checked"));
        // no notes: the version
        let mut bare = listed(State::Available, false);
        bare.notes.clear();
        assert_eq!(notice("web", &bare).unwrap().body, "Version 1.0.0 (build 42) is ready.");
        assert_eq!(notice("web", &bare).unwrap().action.unwrap().1, Action::OpenLink);
    }

    // The engine's check against a fake server: the version compare (newer, the same, required) and a refused list.
    fn server(list: &'static str) -> HttpFn {
        Box::new(move |r: &HttpRequest| {
            if r.url.ends_with("/storage/v1/object/public/releases/app/versions.json") {
                Some((200, list.to_string()))
            } else if r.url.ends_with(".apk") {
                Some((200, "not the apk".to_string())) // 11 bytes, not the listed 10 or its SHA-256
            } else {
                Some((404, String::new()))
            }
        })
    }
    const LIST: &str = r#"{"schema":1,"app":{"android":{"version":"1.0.0","build":40,"notes":"New look","date":"2026-12-02",
        "url":"https://example.supabase.co/storage/v1/object/public/releases/app/android/40/OkaySpace.apk","size":10,
        "sha256":"0000000000000000000000000000000000000000000000000000000000000000","minimum":"1.0.0","minimumBuild":30}}}"#;

    fn updater(build: i32) -> Updates {
        let dir = std::env::temp_dir().join(format!("okay_app_updates_{}_{}", std::process::id(), build));
        let mut u = Updates::open(&dir, "android", "1.0.0", build);
        assert!(u.set_server("https://example.supabase.co", ""));
        assert!(u.set_http(Some(server(LIST))));
        u
    }

    #[test]
    fn checks_against_a_fake_server() {
        let mut u = updater(35);
        u.check(true);
        assert_eq!(u.info.state, State::Available, "{}", u.info.message);
        assert!(u.info.listed && u.info.build == 40 && u.info.notes == "New look" && u.info.can_install);
        let mut same = updater(40);
        same.check(true);
        assert_eq!(same.info.state, State::UpToDate);
        let mut old = updater(20);
        old.check(true);
        assert_eq!(old.info.state, State::Required);
        // a damaged list is refused in words
        let mut bad = updater(1);
        bad.set_http(Some(Box::new(|_r: &HttpRequest| Some((200, "{oops".to_string())))));
        bad.check(true);
        assert_eq!(bad.info.state, State::Failed);
        assert!(bad.info.message.contains("not JSON"), "{}", bad.info.message);
        // the download: the fake file is not the listed one (size and SHA-256), so it is refused and nothing is installed
        u.act(Action::Download);
        assert_eq!(u.info.state, State::Failed);
        assert!(u.said.contains("not the published one") || u.info.message.contains("not the published one"), "{}", u.info.message);
    }
}
