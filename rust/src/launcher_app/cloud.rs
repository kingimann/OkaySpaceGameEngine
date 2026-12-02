//! Projects in the cloud: each project's cloud badge in Projects (backed up, changes waiting, a conflict, syncing), "Back up
//! now", "Get from cloud" for a project that is not on this device, the storage used, and the conflict sheet where the person
//! chooses which version of a file to keep. Every action is the engine's project sync (okay_cloud_*: ProjectSync, only
//! changed files move, a file changed on two devices keeps both copies, nothing is ever deleted); this file only shows its
//! answers. Shared games are in [`super::share`]. docs/feature_map/17-launcher-platform.md 17.2.10.

use super::chrome::Sheet;
use super::kit::{Row, Variant};
use super::style::{space, text, Look};
use super::App;
use crate::{CloudProject, CloudState, CloudStatus, CloudUsage, Icon, Keep, Rgba, SharedGame, TextBox};
use std::collections::HashMap;
use std::path::PathBuf;

/// What the cloud sheet shows (one sheet, several faces; its title follows).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CloudSheet {
    /// One project: its state, Back up now, Share to test.
    Project,
    /// A project's conflict copies: which version to keep.
    Conflicts,
    /// Share to test: the code and link (made, or being made), Stop sharing.
    Share,
    /// Enter a code (or paste a link) to play a shared game.
    Join,
    /// A game shared with me: Play, Report, Block.
    Shared,
}

impl CloudSheet {
    pub fn title(self) -> &'static str {
        match self {
            CloudSheet::Project => "Cloud backup",
            CloudSheet::Conflicts => "Choose a version",
            CloudSheet::Share => "Share to test",
            CloudSheet::Join => "Enter a code",
            CloudSheet::Shared => "Shared game",
        }
    }
}

/// A badge's meaning (its colour comes from the design's colours).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tone {
    Good,
    Waiting,
    Problem,
    Busy,
}

impl Tone {
    pub fn color(self, l: &Look) -> Rgba {
        match self {
            Tone::Good => l.success,
            Tone::Waiting => l.warning,
            Tone::Problem => l.danger,
            Tone::Busy => l.accent,
        }
    }
}

/// A project row's cloud badge (pure): None when it is not backed up and nothing is happening to it.
pub fn badge(state: CloudState, busy: bool) -> Option<(&'static str, Tone)> {
    if busy {
        return Some(("Syncing", Tone::Busy));
    }
    match state {
        CloudState::NotBackedUp => None,
        CloudState::Synced => Some(("Backed up", Tone::Good)),
        CloudState::Changes => Some(("Changes waiting", Tone::Waiting)),
        CloudState::Conflict => Some(("Conflict", Tone::Problem)),
    }
}

fn plural(n: i64, one: &str, many: &str) -> String {
    format!("{} {}", n, if n == 1 { one } else { many })
}

/// A project's state in words, under its name in Cloud backup (pure).
pub fn status_line(s: &CloudStatus) -> String {
    match s.state {
        CloudState::NotBackedUp => "Only on this device. Back it up to open it on your other devices.".into(),
        CloudState::Synced => "Backed up. The same on all your devices.".into(),
        CloudState::Changes if s.queued && s.changes == 0 => "A backup was cut off; it finishes next time.".into(),
        CloudState::Changes if s.revision == 0 => "Linked, not backed up yet.".into(),
        CloudState::Changes => format!("{} waiting to back up.", plural(s.changes as i64, "change", "changes")),
        CloudState::Conflict => format!(
            "{} changed on two devices. Both copies are kept: choose which to keep.",
            plural(s.conflicts as i64, "file was", "files were")
        ),
    }
}

/// A size in bytes as people read it: "820 KB", "12.3 MB", "2 GB" (pure; 1 KB = 1024 bytes, as the limits are counted).
pub fn size_words(bytes: i64) -> String {
    let b = bytes.max(0) as f64;
    let (v, unit) = if b >= 1024.0 * 1024.0 * 1024.0 {
        (b / (1024.0 * 1024.0 * 1024.0), "GB")
    } else if b >= 1024.0 * 1024.0 {
        (b / (1024.0 * 1024.0), "MB")
    } else if b >= 1024.0 {
        (b / 1024.0, "KB")
    } else {
        return plural(bytes.max(0), "byte", "bytes");
    };
    if v >= 100.0 || (v - v.round()).abs() < 0.05 {
        format!("{:.0} {}", v, unit)
    } else {
        format!("{:.1} {}", v, unit)
    }
}

/// The storage line under Cloud backup (pure).
pub fn usage_line(u: &CloudUsage) -> String {
    format!(
        "{} used \u{b7} {} of {} projects \u{b7} up to {} a project, {} a file",
        size_words(u.bytes),
        u.projects,
        u.project_limit,
        size_words(u.project_bytes),
        size_words(u.file_bytes)
    )
}

/// What a sync did, for the sheet and the toast (pure).
pub fn sync_words(r: &crate::SyncReport, message: &str) -> String {
    if r.offline {
        return "You're offline. Nothing is lost: your changes back up next time.".into();
    }
    message.to_string()
}

/// The cloud's part of the app: what was read, what the sheet is about, and what waits to run.
#[derive(Default)]
pub struct CloudView {
    /// Each project folder's state (by folder), and when they were read (the app's clock).
    pub statuses: HashMap<String, CloudStatus>,
    pub read_at: Option<f64>,
    /// My cloud projects, the storage used, and the shared games (mine and with me), read once per visit.
    pub remote: Vec<CloudProject>,
    pub usage: Option<CloudUsage>,
    pub shares: Vec<SharedGame>,
    /// Why the last read of the cloud projects or the shared games failed ("" when it worked); the old rows stay.
    pub read_error: String,
    pub fresh: bool,
    /// The project the sheet is about (its name and folder), its conflict copies, and the shared game it is about.
    pub project: Option<(String, PathBuf)>,
    pub conflicts: Vec<String>,
    pub share: Option<SharedGame>,
    /// The face the cloud sheet shows.
    pub face: Option<CloudSheet>,
    /// Share to test's choices: the title, anyone with the code (else friends only), how long (hours).
    pub title: Option<TextBox>,
    pub anyone: bool,
    pub hours: i32,
    /// Enter a code's box.
    pub code: Option<TextBox>,
    /// What the last action said (shown in the sheet), and the action that waits one frame so "Working" shows first.
    pub message: String,
    pub pending: Option<Pending>,
    pub pending_frame: u64,
    /// The folder a sync is running for (its badge says Syncing).
    pub busy_dir: Option<String>,
    /// Steps for screenshots and tries on a desktop (OKAY_APP_CLOUD), done once.
    pub steps_done: bool,
}

/// An action that runs on the next frame (the frame between shows that it is working).
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Pending {
    Backup,
    Download(String),
    Share,
    Join(String),
    Stop(i64),
}

/// The choices for how long a share lasts (hours) and their words.
pub const DURATIONS: [(i32, &str); 3] = [(24, "1 day"), (168, "1 week"), (720, "30 days")];

/// Where shared games are downloaded (beside the projects folder, so they never mix with the person's own projects).
pub fn shared_folder(data: &std::path::Path) -> PathBuf {
    data.join("Shared games")
}

impl App {
    /// The projects folder (launcher.cfg's projects_dir, else <data>/Projects: the launcher's rule).
    fn projects_folder(&self) -> PathBuf {
        match self.launcher.setting("projects_dir") {
            Some(d) if !d.trim().is_empty() => PathBuf::from(d.trim()),
            _ => self.launcher.data_dir().join("Projects"),
        }
    }

    /// Read every project folder's state again when it is older than a few seconds (no network: hashes are cached).
    fn read_statuses(&mut self) {
        if !self.signed_in() {
            self.cloud.statuses.clear();
            return;
        }
        if self.cloud.read_at.is_some_and(|t| self.now - t < 5.0) {
            return;
        }
        self.cloud.read_at = Some(self.now);
        let dirs: Vec<String> = self.launcher.projects().into_iter().map(|p| p.dir).collect();
        if let Some(a) = self.account.as_mut() {
            self.cloud.statuses = dirs.into_iter().filter_map(|d| a.cloud_status(std::path::Path::new(&d)).ok().map(|s| (d, s))).collect();
        }
    }

    /// A project row's cloud badge (Projects' list).
    pub(super) fn cloud_badge(&mut self, dir: &str) -> Option<(String, Rgba)> {
        self.read_statuses();
        let busy = self.cloud.busy_dir.as_deref() == Some(dir);
        let state = self.cloud.statuses.get(dir).map(|s| s.state).unwrap_or_default();
        badge(state, busy).map(|(w, t)| (w.to_string(), t.color(&self.k.l)))
    }

    /// Read the cloud projects, the storage used and the shared games (once per visit to Projects, and after an action).
    fn read_cloud(&mut self) {
        if self.cloud.fresh {
            return;
        }
        // three reads of the server, on the reading thread (work.rs): the lists fill in when they are there
        self.read_ready(|a| &mut a.cloud, |c, a| {
            c.fresh = true;
            let mut why = Vec::new();
            match a.cloud_projects() {
                Ok(v) => c.remote = v,
                Err(e) => why.push(e.message),
            }
            if let Ok(u) = a.cloud_usage() {
                c.usage = Some(u);
            }
            match a.shares() {
                Ok(v) => c.shares = v,
                Err(e) => why.push(e.message),
            }
            why.dedup();
            c.read_error = why.join(" ");
        });
    }

    /// Open the cloud sheet on one face.
    pub(super) fn open_cloud(&mut self, face: CloudSheet) {
        self.cloud.face = Some(face);
        self.cloud.message.clear();
        self.open_sheet(Sheet::Cloud(face));
    }

    /// Projects' cloud part, under the list: Cloud backup (each project's state), In the cloud (Get from cloud), the storage
    /// used, and the shared games ([`super::share`]).
    pub(super) fn cloud_sections(&mut self, f: &mut crate::Frame) {
        let k = self.k;
        if !self.signed_in() {
            // what was read for the last person is forgotten
            self.cloud.fresh = false;
            self.cloud.remote.clear();
            self.cloud.shares.clear();
            self.cloud.read_error.clear();
            self.cloud.usage = None;
            k.section(f, "Cloud", None);
            k.note(f, Icon::Info, k.l.info, "Sign in to back up your projects, open them on your other devices and share games to test.");
            return;
        }
        self.cloud_steps();
        self.run_pending();
        self.read_statuses();
        self.read_cloud();
        k.section(f, "Cloud backup", None);
        k.para(
            f,
            "Each project's badge shows whether it is backed up. Tap \u{22ef} on a project to back it up, share it to test, or choose a version.",
            text::CAPTION + 0.5,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::XS);
        if !self.cloud.read_error.is_empty() {
            // the cloud could not be read: said here, under the projects of this device (they are still there), with Try again
            let why = format!("Couldn't refresh your cloud projects. {}", self.cloud.read_error.trim());
            k.note(f, Icon::Info, k.l.warning, &why);
            if k.button_ex(f, "##cloudretry", "Try again", Some(Icon::Refresh), Variant::Secondary, true) {
                self.cloud.fresh = false;
            }
        }
        if let Some(u) = self.cloud.usage {
            k.para(f, &usage_line(&u), text::CAPTION + 0.5, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        }
        // In the cloud, not on this device: Get from cloud.
        let here: Vec<String> = self.cloud.statuses.values().map(|s| s.project_id.clone()).filter(|id| !id.is_empty()).collect();
        let away: Vec<CloudProject> = self.cloud.remote.iter().filter(|p| !here.contains(&p.id)).cloned().collect();
        if !away.is_empty() {
            k.section(f, "In the cloud", None);
            let rows: Vec<Row> = away
                .iter()
                .map(|p| {
                    let busy = self.cloud.pending == Some(Pending::Download(p.id.clone()));
                    Row::new(p.name.clone()).icon(Icon::Folder, k.l.accent).sub("Not on this device yet").value(if busy {
                        "Getting\u{2026}"
                    } else {
                        "Get"
                    })
                })
                .collect();
            if let Some(i) = k.group(f, "##cloudaway", &rows) {
                self.ask(Pending::Download(away[i].id.clone()));
            }
        }
        self.shared_sections(f);
    }

    /// Ask for an action: it runs on a later frame, after one frame has shown it as working.
    pub(super) fn ask(&mut self, p: Pending) {
        self.cloud.pending = Some(p);
        self.cloud.pending_frame = self.frames;
    }

    /// A project card's cloud badge, drawn at (x, y) over its picture (the Create page, editor/start.rs).
    pub(super) fn cloud_card_badge(&mut self, f: &mut crate::Frame, dir: &str, x: f32, y: f32) {
        if let Some((w, c)) = self.cloud_badge(dir) {
            self.k.badge(f, x, y, &w, c);
        }
    }

    /// A project's cloud actions in its \u{22ef} menu (editor/start.rs): its state, Choose a version (when files clash), Back up
    /// now, Share to test. True when one was tapped: the cloud sheet then takes the menu's place.
    pub(super) fn cloud_menu_buttons(&mut self, f: &mut crate::Frame, name: &str, dir: &str) -> bool {
        let k = self.k;
        if !self.signed_in() {
            return false;
        }
        self.read_statuses();
        let s = self.cloud.statuses.get(dir).cloned().unwrap_or_default();
        k.para(f, &status_line(&s), text::CAPTION + 0.5, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        self.cloud.project = Some((name.to_string(), PathBuf::from(dir)));
        if s.state == CloudState::Conflict && k.button(f, "##pmconflicts", "Choose a version", Some(Icon::Info), Variant::Tonal) {
            self.cloud.conflicts.clear();
            self.open_cloud(CloudSheet::Conflicts);
            return true;
        }
        let pair = k.button_pair(
            f,
            "##pmcloud",
            ("Back up now", Some(Icon::ArrowUp), Variant::Secondary),
            ("Share to test", Some(Icon::Friends), Variant::Secondary),
        );
        match pair {
            Some(0) => {
                self.open_cloud(CloudSheet::Project);
                self.cloud.busy_dir = Some(dir.to_string());
                self.ask(Pending::Backup);
                true
            }
            Some(_) => {
                self.cloud.share = None;
                self.open_cloud(CloudSheet::Share);
                true
            }
            None => false,
        }
    }

    /// Run the action that waited a frame (so its "working" state showed first).
    fn run_pending(&mut self) {
        if self.cloud.pending.is_none() || self.frames <= self.cloud.pending_frame {
            return;
        }
        let Some(p) = self.cloud.pending.take() else { return };
        match p {
            Pending::Backup => self.back_up_now(),
            Pending::Download(id) => self.get_from_cloud(&id),
            Pending::Share => self.share_now(),
            Pending::Join(code) => self.join_now(&code),
            Pending::Stop(id) => self.stop_sharing(id),
        }
    }

    /// Back up now: the sheet's project.
    pub(super) fn back_up_now(&mut self) {
        let Some((name, dir)) = self.cloud.project.clone() else { return };
        let Some(a) = self.account.as_mut() else { return };
        self.cloud.busy_dir = None;
        let (r, report) = a.cloud_sync(&dir, &name, None);
        self.cloud.message = match r {
            Ok(()) => a.message(),
            Err(e) => sync_words(&report, &e.message),
        };
        self.status = self.cloud.message.clone();
        self.cloud.read_at = None;
        self.cloud.fresh = false;
        if report.conflicts > 0 {
            self.cloud.conflicts = a.cloud_conflicts(&dir);
            self.cloud.face = Some(CloudSheet::Conflicts);
            self.sheet = Some(Sheet::Cloud(CloudSheet::Conflicts));
        }
    }

    /// Get from cloud: the project's files into a new folder in the projects folder, then the list shows it.
    fn get_from_cloud(&mut self, id: &str) {
        let parent = self.projects_folder();
        let Some(a) = self.account.as_mut() else { return };
        self.status = match a.cloud_download(id, &parent, None) {
            Ok(_) => a.message(),
            Err(e) => e.message,
        };
        let _ = self.launcher.refresh();
        self.editor.projects_version = self.editor.projects_version.wrapping_add(1); // the Create page reads its list again
        self.cloud.read_at = None;
        self.cloud.fresh = false;
    }

    /// The cloud sheet's body (one face). True when it should close.
    pub(super) fn cloud_sheet(&mut self, f: &mut crate::Frame, face: CloudSheet) -> bool {
        self.run_pending();
        match face {
            CloudSheet::Project => self.project_sheet(f),
            CloudSheet::Conflicts => self.conflict_sheet(f),
            CloudSheet::Share => self.share_sheet(f),
            CloudSheet::Join => self.join_sheet(f),
            CloudSheet::Shared => self.shared_sheet(f),
        }
    }

    pub(super) fn sheet_message(&self, f: &mut crate::Frame) {
        let k = self.k;
        let m = &self.cloud.message;
        if m.is_empty() {
            return;
        }
        let bad = super::chrome::ToastKind::of(m) == super::chrome::ToastKind::Problem;
        k.note(f, if bad { Icon::Info } else { Icon::Check }, if bad { k.l.danger } else { k.l.success }, m);
    }

    fn project_sheet(&mut self, f: &mut crate::Frame) -> bool {
        let k = self.k;
        let Some((name, dir)) = self.cloud.project.clone() else { return true };
        let d = dir.to_string_lossy().into_owned();
        let s = self.cloud.statuses.get(&d).cloned().unwrap_or_default();
        k.strong(f, f.cursor().0, f.cursor().1, &name, k.l.text, text::HEADLINE);
        f.reserve(k.col, text::HEADLINE * 1.4);
        k.para(f, &status_line(&s), text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        self.sheet_message(f);
        let working = self.cloud.pending == Some(Pending::Backup);
        let label = if working { "Backing up\u{2026}" } else { "Back up now" };
        if k.button_ex(f, "##backup", label, Some(Icon::ArrowUp), Variant::Primary, !working) {
            self.cloud.busy_dir = Some(d.clone());
            self.ask(Pending::Backup);
        }
        if k.button(f, "##toshare", "Share to test", Some(Icon::Friends), Variant::Secondary) {
            self.cloud.share = None;
            self.cloud.face = Some(CloudSheet::Share);
            self.sheet = Some(Sheet::Cloud(CloudSheet::Share));
            self.cloud.message.clear();
        }
        k.para(
            f,
            "Only files that changed are sent. If a file changed on two devices, both copies are kept and you choose. Nothing is \
             deleted: files removed elsewhere go to the project's trash folder.",
            text::CAPTION + 0.5,
            k.l.faint,
            0.0,
        );
        f.reserve(k.col, space::S);
        k.button(f, "##cloudclose", "Done", None, Variant::Plain)
    }

    /// The conflict dialog: each conflict copy, with Keep mine / Keep the other / Keep both.
    fn conflict_sheet(&mut self, f: &mut crate::Frame) -> bool {
        let k = self.k;
        let Some((_, dir)) = self.cloud.project.clone() else { return true };
        if self.cloud.conflicts.is_empty() && self.cloud.message.is_empty() {
            if let Some(a) = self.account.as_mut() {
                self.cloud.conflicts = a.cloud_conflicts(&dir);
            }
        }
        self.sheet_message(f);
        if self.cloud.conflicts.is_empty() {
            k.note(f, Icon::Check, k.l.success, "No conflicts left. Back up to send your choices.");
            if k.button(f, "##cfbackup", "Back up now", Some(Icon::ArrowUp), Variant::Primary) {
                self.ask(Pending::Backup);
                self.cloud.face = Some(CloudSheet::Project);
                self.sheet = Some(Sheet::Cloud(CloudSheet::Project));
            }
            return k.button(f, "##cfdone", "Done", None, Variant::Plain);
        }
        k.para(
            f,
            "These files were changed on this device and on another one. Both versions are kept until you choose. What you \
             don't keep goes to the project's trash folder.",
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        let list = self.cloud.conflicts.clone();
        for (i, copy) in list.iter().enumerate() {
            let original = conflict_original(copy);
            let rows = [Row::new(original.clone()).icon(Icon::Info, k.l.danger).sub(format!("Your copy: {}", copy))];
            k.group(f, &format!("##cf{}", i), &rows);
            let choice =
                k.button_pair(f, &format!("##cfk{}", i), ("Keep mine", None, Variant::Tonal), ("Keep the other", None, Variant::Secondary));
            let both = k.button(f, &format!("##cfb{}", i), "Keep both", None, Variant::Plain);
            let keep = match (choice, both) {
                (Some(0), _) => Some(Keep::Mine),
                (Some(_), _) => Some(Keep::Other),
                (None, true) => Some(Keep::Both),
                _ => None,
            };
            if let (Some(keep), Some(a)) = (keep, self.account.as_mut()) {
                self.cloud.message = match a.cloud_resolve(&dir, copy, keep) {
                    Ok(()) => a.message(),
                    Err(e) => e.message,
                };
                self.cloud.conflicts = a.cloud_conflicts(&dir);
                self.cloud.read_at = None;
            }
            f.reserve(k.col, space::S);
        }
        k.button(f, "##cflater", "Decide later", None, Variant::Plain)
    }

    /// OKAY_APP_CLOUD: steps for screenshots and tries on a desktop, done once ("sheet=project:0", "sheet=conflicts:0",
    /// "sheet=share:0", "sheet=join", "sheet=shared:0", "menu:0" (a project's ... menu); the number is the project or shared game in its list; "share=1" makes
    /// a share of project 0 first). Joined by ';'.
    fn cloud_steps(&mut self) {
        if self.cloud.steps_done {
            return;
        }
        self.cloud.steps_done = true;
        let Ok(steps) = std::env::var("OKAY_APP_CLOUD") else { return };
        let projects = self.launcher.projects();
        for step in steps.split(';').map(str::trim).filter(|s| !s.is_empty()) {
            let (what, n) = step.split_once(':').map(|(a, b)| (a, b.parse::<usize>().unwrap_or(0))).unwrap_or((step, 0));
            let pick = |i: usize| projects.get(i).map(|p| (p.name.clone(), PathBuf::from(&p.dir)));
            match what {
                "sheet=project" => {
                    self.cloud.project = pick(n);
                    self.open_cloud(CloudSheet::Project);
                }
                "sheet=conflicts" => {
                    self.cloud.project = pick(n);
                    self.open_cloud(CloudSheet::Conflicts);
                }
                "share=1" | "sheet=share" => {
                    self.cloud.project = pick(n);
                    if what == "share=1" {
                        self.share_now();
                    }
                    self.open_cloud(CloudSheet::Share);
                }
                "sheet=join" => {
                    self.cloud.code = Some(TextBox::with(64, "QWER 2347"));
                    self.open_cloud(CloudSheet::Join);
                }
                "sheet=shared" => {
                    self.read_cloud();
                    self.cloud.share = self.cloud.shares.iter().filter(|s| !s.mine).nth(n).cloned();
                    self.open_cloud(CloudSheet::Shared);
                }
                "menu" => {
                    // a project's ... menu on the Create page, with its cloud actions
                    if let Some(p) = projects.get(n) {
                        self.editor.project_menu =
                            Some(super::editor::ProjectMenu { index: n, name: p.name.clone(), dir: p.dir.clone(), ..Default::default() });
                        self.open_sheet(Sheet::EditorMore);
                    }
                }
                "backup" => {
                    self.cloud.project = pick(n);
                    self.back_up_now();
                }
                _ => {}
            }
        }
        self.sheet_t0 = self.now - 10.0; // shown at once (no motion in a picture)
    }
}

/// The file a conflict copy was made from: "Assets/notes.conflict-phone-3fa2.txt" -> "Assets/notes.txt" (pure; the engine's
/// okay::projectsync::OriginalOfConflict says the same).
pub fn conflict_original(copy: &str) -> String {
    let name_at = copy.rfind('/').map_or(0, |i| i + 1);
    let Some(mark) = copy[name_at..].find(".conflict-").map(|i| i + name_at) else { return copy.to_string() };
    let rest = &copy[mark + ".conflict-".len()..];
    match rest.find('.') {
        Some(dot) => format!("{}{}", &copy[..mark], &rest[dot..]),
        None => copy[..mark].to_string(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn badges_follow_the_state() {
        assert_eq!(badge(CloudState::NotBackedUp, false), None);
        assert_eq!(badge(CloudState::Synced, false), Some(("Backed up", Tone::Good)));
        assert_eq!(badge(CloudState::Changes, false), Some(("Changes waiting", Tone::Waiting)));
        assert_eq!(badge(CloudState::Conflict, false), Some(("Conflict", Tone::Problem)));
        assert_eq!(badge(CloudState::Conflict, true), Some(("Syncing", Tone::Busy)));
        assert_eq!(badge(CloudState::NotBackedUp, true), Some(("Syncing", Tone::Busy)));
    }

    #[test]
    fn status_lines() {
        let mut s = CloudStatus::default();
        assert!(status_line(&s).starts_with("Only on this device"));
        s.state = CloudState::Changes;
        s.revision = 3;
        s.changes = 1;
        assert_eq!(status_line(&s), "1 change waiting to back up.");
        s.changes = 4;
        assert_eq!(status_line(&s), "4 changes waiting to back up.");
        s.changes = 0;
        s.queued = true;
        assert!(status_line(&s).contains("cut off"));
        s.queued = false;
        s.revision = 0;
        assert_eq!(status_line(&s), "Linked, not backed up yet.");
        s.state = CloudState::Conflict;
        s.conflicts = 2;
        assert!(status_line(&s).starts_with("2 files were changed on two devices"));
        s.state = CloudState::Synced;
        assert!(status_line(&s).starts_with("Backed up"));
    }

    #[test]
    fn sizes_in_words() {
        assert_eq!(size_words(0), "0 bytes");
        assert_eq!(size_words(1), "1 byte");
        assert_eq!(size_words(1536), "1.5 KB");
        assert_eq!(size_words(820 * 1024), "820 KB");
        assert_eq!(size_words(12 * 1024 * 1024 + 300 * 1024), "12.3 MB");
        assert_eq!(size_words(50 * 1024 * 1024), "50 MB");
        assert_eq!(size_words(2048 * 1024 * 1024), "2 GB");
        assert_eq!(size_words(-5), "0 bytes");
        let u = CloudUsage {
            bytes: 3 * 1024 * 1024,
            project_bytes: 2048 * 1024 * 1024,
            file_bytes: 50 * 1024 * 1024,
            projects: 1,
            project_limit: 50,
        };
        assert_eq!(usage_line(&u), "3 MB used \u{b7} 1 of 50 projects \u{b7} up to 2 GB a project, 50 MB a file");
    }

    #[test]
    fn conflict_names() {
        assert_eq!(conflict_original("Assets/notes.conflict-phone-3fa2.txt"), "Assets/notes.txt");
        assert_eq!(conflict_original("Main.conflict-pc.okayscene"), "Main.okayscene");
        assert_eq!(conflict_original("README.conflict-pc"), "README");
        assert_eq!(conflict_original("a.b/plain.txt"), "a.b/plain.txt");
    }

    #[test]
    fn offline_words_promise_nothing_lost() {
        let r = crate::SyncReport { offline: true, ..Default::default() };
        assert!(sync_words(&r, "x").contains("Nothing is lost"));
        let r = crate::SyncReport::default();
        assert_eq!(sync_words(&r, "The server refused the sync."), "The server refused the sync.");
    }

    #[test]
    fn sheet_titles() {
        assert_eq!(CloudSheet::Conflicts.title(), "Choose a version");
        assert_eq!(CloudSheet::Join.title(), "Enter a code");
    }
}
