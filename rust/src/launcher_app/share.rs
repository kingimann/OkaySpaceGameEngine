//! Share to test: a private code (and an okay://play link to send in Messages) for a project's backed-up version, the games
//! shared with me, entering a code, and playing a shared game in the app (it downloads, then opens with the editor's own Play
//! in this process: no other program is started). The owner can stop sharing at any time; a shared game can be reported and
//! its sharer blocked (the app's Report sheet and block). Every action is the engine's test sessions (okay_share_*:
//! okay::TestSessions); this file only shows their answers. docs/feature_map/17-launcher-platform.md 17.2.11.

use super::chrome::Sheet;
use super::cloud::{shared_folder, CloudSheet, Pending, DURATIONS};
use super::forms::ReportTarget;
use super::kit::{Row, Variant};
use super::style::{space, text};
use super::App;
use crate::{Icon, ReportKind, SharedGame, TextBox};

/// "Ends in 3 days", "Ends in 5 hours", "Ended" (pure). `now` and `expires` are unix seconds.
pub fn ends_line(s: &SharedGame, now: i64) -> String {
    if !s.live || (s.expires > 0 && s.expires <= now) {
        return "Ended".into();
    }
    if s.expires == 0 {
        return String::new();
    }
    let left = s.expires - now;
    let (n, one, many) = if left >= 2 * 86400 {
        (left / 86400, "day", "days")
    } else if left >= 2 * 3600 {
        (left / 3600, "hour", "hours")
    } else {
        ((left / 60).max(1), "minute", "minutes")
    };
    format!("Ends in {} {}", n, if n == 1 { one } else { many })
}

/// Who may join, in words (pure).
pub fn access_words(access: &str) -> &'static str {
    if access == "code" {
        "Anyone with the code"
    } else {
        "Your friends with the code"
    }
}

/// The text to send in Messages (pure): the code, and the link that opens it in the app.
pub fn invite_text(s: &SharedGame) -> String {
    let title = if s.title.is_empty() { "my game" } else { s.title.as_str() };
    format!("Try {} in OkaySpace: open {} or enter the code {} in Projects > Shared with me.", title, s.link, s.code)
}

/// A shared game's row line (pure): who shared it and when it ends ("maya \u{b7} Ends in 2 days").
pub fn shared_line(s: &SharedGame, now: i64) -> String {
    let who = if s.owner_name.is_empty() { String::new() } else { format!("From {}", s.owner_name) };
    let ends = ends_line(s, now);
    match (who.is_empty(), ends.is_empty()) {
        (false, false) => format!("{} \u{b7} {}", who, ends),
        (false, true) => who,
        _ => ends,
    }
}

fn unix_now() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

impl App {
    /// Projects' shared part: Shared by me (live codes), Shared with me, and Enter a code.
    pub(super) fn shared_sections(&mut self, f: &mut crate::Frame) {
        let k = self.k;
        let now = unix_now();
        let mine: Vec<SharedGame> = self.cloud.shares.iter().filter(|s| s.mine && s.live).cloned().collect();
        if !mine.is_empty() {
            k.section(f, "Shared by me", None);
            let rows: Vec<Row> = mine
                .iter()
                .map(|s| {
                    Row::new(if s.title.is_empty() { "Untitled test".to_string() } else { s.title.clone() })
                        .icon(Icon::Friends, k.l.success)
                        .sub(format!("Code {} \u{b7} {}", s.code, ends_line(s, now)))
                        .chevron()
                })
                .collect();
            if let Some(i) = k.group(f, "##sharedbyme", &rows) {
                self.cloud.share = Some(mine[i].clone());
                self.open_cloud(CloudSheet::Share);
            }
        }
        let theirs: Vec<SharedGame> = self.cloud.shares.iter().filter(|s| !s.mine).cloned().collect();
        if k.section(f, "Shared with me", Some("Enter a code")) {
            self.cloud.code = Some(TextBox::new(64));
            self.open_cloud(CloudSheet::Join);
        }
        if theirs.is_empty() {
            k.para(f, "Games friends share to test show here. Enter the code they sent you, or tap their link.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
            return;
        }
        let rows: Vec<Row> = theirs
            .iter()
            .map(|s| {
                let mut r = Row::new(if s.title.is_empty() { "Shared game".to_string() } else { s.title.clone() })
                    .icon(Icon::Gamepad, k.l.accent)
                    .sub(shared_line(s, now))
                    .chevron();
                if !s.live {
                    r = r.badge("Ended", k.l.dim);
                }
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##sharedwithme", &rows) {
            self.cloud.share = Some(theirs[i].clone());
            self.open_cloud(CloudSheet::Shared);
        }
    }

    /// The editor's Share button: the open project's Share to test sheet.
    pub(super) fn share_from_editor(&mut self) {
        if !self.signed_in() {
            self.status = "Sign in to share a game to test.".into();
            return;
        }
        let Some((name, dir)) = self.editor.project.clone() else { return };
        if self.editor.unsaved {
            self.editor.save();
        }
        self.cloud.project = Some((name, dir));
        self.cloud.share = None;
        self.open_cloud(CloudSheet::Share);
    }

    /// Make the share (the project is backed up first).
    pub(super) fn share_now(&mut self) {
        let Some((name, dir)) = self.cloud.project.clone() else { return };
        let title = self.cloud.title.as_ref().map(|t| t.text()).filter(|t| !t.trim().is_empty()).unwrap_or(name);
        let hours = if self.cloud.hours > 0 { self.cloud.hours } else { DURATIONS[1].0 };
        let access = if self.cloud.anyone { "code" } else { "friends" };
        let Some(a) = self.account.as_mut() else { return };
        match a.share_create(&dir, title.trim(), access, hours) {
            Ok(s) => {
                self.cloud.message = a.message();
                self.cloud.share = Some(s);
            }
            Err(e) => self.cloud.message = e.message,
        }
        self.cloud.read_at = None;
        self.cloud.fresh = false;
    }

    pub(super) fn stop_sharing(&mut self, id: i64) {
        let Some(a) = self.account.as_mut() else { return };
        self.cloud.message = match a.share_stop(id) {
            Ok(()) => a.message(),
            Err(e) => e.message,
        };
        if let Some(s) = self.cloud.share.as_mut() {
            s.live = false;
        }
        self.status = self.cloud.message.clone();
        self.cloud.fresh = false;
    }

    /// Join with a code or link, download the game and play it with the editor's Play, in this process.
    pub(super) fn join_now(&mut self, code: &str) {
        let parent = shared_folder(&self.launcher.data_dir());
        let Some(a) = self.account.as_mut() else { return };
        match a.share_join(code, &parent, None) {
            Ok((dir, game)) => {
                self.status = a.message();
                self.cloud.fresh = false;
                self.close_sheet();
                let title = if game.title.is_empty() { "Shared game".to_string() } else { game.title.clone() };
                self.open_in_editor(Some((title, dir)));
                if self.editor.is_open() {
                    self.editor.play_start();
                }
            }
            Err(e) => self.cloud.message = e.message,
        }
    }

    /// An okay://play link tapped in Messages (or anywhere the app is handed one): the Join face with it filled in.
    pub fn open_share_link(&mut self, link: &str) {
        if crate::share_code_of(link).is_none() {
            return;
        }
        self.cloud.code = Some(TextBox::with(256, link));
        self.open_cloud(CloudSheet::Join);
    }

    /// Share to test: before sharing, the choices; after, the code, the link and Stop sharing.
    pub(super) fn share_sheet(&mut self, f: &mut crate::Frame) -> bool {
        let k = self.k;
        self.sheet_message(f);
        if let Some(s) = self.cloud.share.clone() {
            // the code, big, in a card
            let (x, y) = f.cursor();
            let h = 96.0;
            k.card(f, x, y, k.col, h, false);
            let cw = k.width(f, &s.code, text::LARGE_TITLE);
            k.strong(f, x + (k.col - cw) * 0.5, y + 18.0, &s.code, if s.live { k.l.text } else { k.l.faint }, text::LARGE_TITLE);
            let line = format!("{} \u{b7} {}", access_words(&s.access), ends_line(&s, unix_now()));
            let lw = k.width(f, &line, text::CAPTION + 0.5);
            f.draw_text(x + (k.col - lw) * 0.5, y + 66.0, &line, k.l.dim, text::CAPTION + 0.5);
            f.reserve(k.col, h + space::M);
            if s.live {
                k.para(f, &format!("Send this in Messages: {}", invite_text(&s)), text::BODY, k.l.dim, 0.0);
                f.reserve(k.col, space::M);
                if k.button(f, "##copyinvite", "Copy the invite", Some(Icon::Chat), Variant::Primary) {
                    f.copy_text(&invite_text(&s));
                    self.status = "Copied. Paste it in Messages.".into();
                }
                let stopping = self.cloud.pending == Some(Pending::Stop(s.id));
                if k.button_ex(
                    f,
                    "##stopshare",
                    if stopping { "Stopping\u{2026}" } else { "Stop sharing" },
                    None,
                    Variant::Destructive,
                    !stopping,
                ) {
                    self.ask(Pending::Stop(s.id));
                }
            } else {
                k.note(f, Icon::Info, k.l.dim, "This share has ended. Testers can't download it any more.");
            }
            return k.button(f, "##sharedone", "Done", None, Variant::Plain);
        }
        let Some((name, _)) = self.cloud.project.clone() else { return true };
        k.para(
            f,
            "Make a private code for the version backed up now. Friends enter it (or tap the link you send) and play it in their \
             app. You can stop sharing at any time.",
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        k.label(f, "Title");
        let t = self.cloud.title.get_or_insert_with(|| TextBox::with(120, &name));
        f.next_width(k.col);
        f.input("##sharetitle", "Title", t, false);
        f.reserve(k.col, space::M);
        k.label(f, "Who can join");
        let chosen = |r: Row, on: bool| if on { r.badge("Chosen", k.l.accent) } else { r };
        let rows = [
            chosen(Row::new("Friends").sub("Your friends who have the code"), !self.cloud.anyone),
            chosen(Row::new("Anyone with the code").sub("Whoever you send it to"), self.cloud.anyone),
        ];
        if let Some(i) = k.group(f, "##shareaccess", &rows) {
            self.cloud.anyone = i == 1;
        }
        k.label(f, "For how long");
        let hours = if self.cloud.hours > 0 { self.cloud.hours } else { DURATIONS[1].0 };
        let rows: Vec<Row> = DURATIONS
            .iter()
            .map(|(h, w)| {
                let r = Row::new(*w);
                if *h == hours {
                    r.badge("Chosen", k.l.accent)
                } else {
                    r
                }
            })
            .collect();
        if let Some(i) = k.group(f, "##sharehours", &rows) {
            self.cloud.hours = DURATIONS[i].0;
        }
        let working = self.cloud.pending == Some(Pending::Share);
        if k.button_ex(
            f,
            "##makeshare",
            if working { "Backing up and sharing\u{2026}" } else { "Make a code" },
            Some(Icon::Friends),
            Variant::Primary,
            !working,
        ) {
            self.ask(Pending::Share);
        }
        k.button(f, "##sharecancel", "Cancel", None, Variant::Plain)
    }

    /// Enter a code (or paste a link) to play a shared game.
    pub(super) fn join_sheet(&mut self, f: &mut crate::Frame) -> bool {
        let k = self.k;
        k.para(f, "Enter the 8-letter code a friend sent you, or paste their okay://play link.", text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        let b = self.cloud.code.get_or_insert_with(|| TextBox::new(256));
        f.next_width(k.col);
        f.input("##joincode", "ABCD 2345", b, false);
        f.reserve(k.col, space::M);
        let typed = b.text();
        let code = crate::share_code_of(&typed);
        self.sheet_message(f);
        let working = matches!(self.cloud.pending, Some(Pending::Join(_)));
        let ready = code.is_some() && !working;
        if k.button_ex(
            f,
            "##join",
            if working { "Downloading\u{2026}" } else { "Download and play" },
            Some(Icon::Play),
            Variant::Primary,
            ready,
        ) {
            if let Some(c) = code.clone() {
                self.ask(Pending::Join(c));
            }
        }
        if !typed.trim().is_empty() && code.is_none() {
            k.para(f, "A code has 8 letters and digits, like ABCD2345.", text::CAPTION + 0.5, k.l.warning, 0.0);
            f.reserve(k.col, space::S);
        }
        k.para(
            f,
            "Shared games are made with OkaySpace and run inside this app. Report anything that breaks the rules.",
            text::CAPTION + 0.5,
            k.l.faint,
            0.0,
        );
        f.reserve(k.col, space::S);
        k.button(f, "##joincancel", "Cancel", None, Variant::Plain)
    }

    /// A game shared with me: Play, Report, Block.
    pub(super) fn shared_sheet(&mut self, f: &mut crate::Frame) -> bool {
        let k = self.k;
        let Some(s) = self.cloud.share.clone() else { return true };
        let title = if s.title.is_empty() { "Shared game".to_string() } else { s.title.clone() };
        let (x, y) = f.cursor();
        k.strong(f, x, y, &title, k.l.text, text::HEADLINE);
        f.reserve(k.col, text::HEADLINE * 1.4);
        k.para(f, &shared_line(&s, unix_now()), text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        self.sheet_message(f);
        let working = matches!(self.cloud.pending, Some(Pending::Join(_)));
        if k.button_ex(
            f,
            "##playshared",
            if working { "Downloading\u{2026}" } else { "Play" },
            Some(Icon::Play),
            Variant::Primary,
            s.live && !working,
        ) {
            self.ask(Pending::Join(s.code.clone()));
        }
        let who = if s.owner_name.is_empty() { "the person who shared it".to_string() } else { s.owner_name.clone() };
        match k.button_pair(
            f,
            "##sharedmod",
            ("Report", Some(Icon::Flag), Variant::Secondary),
            ("Block", Some(Icon::Block), Variant::Destructive),
        ) {
            Some(0) if !s.owner_id.is_empty() => {
                // the app's Report sheet: the person who shared it, with the game named in its first line
                self.report = Some(ReportTarget {
                    kind: ReportKind::Player,
                    id: s.owner_id.clone(),
                    what: format!("{}'s shared game {}", who, title),
                });
                self.sheet = Some(Sheet::Report);
            }
            Some(1) => {
                if let Some(a) = self.account.as_mut() {
                    self.status = match a.share_block(s.id) {
                        Ok(()) => a.message(),
                        Err(e) => e.message,
                    };
                }
                self.cloud.fresh = false;
                return true;
            }
            _ => {}
        }
        k.button(f, "##shareddone", "Done", None, Variant::Plain)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn game(expires: i64, live: bool) -> SharedGame {
        SharedGame {
            id: 7,
            code: "QWER2347".into(),
            link: "okay://play?code=QWER2347".into(),
            title: "Moss Run beta".into(),
            access: "friends".into(),
            owner_name: "maya".into(),
            expires,
            live,
            ..Default::default()
        }
    }

    #[test]
    fn end_times_in_words() {
        let now = 1_000_000;
        assert_eq!(ends_line(&game(now + 3 * 86400 + 5, true), now), "Ends in 3 days");
        assert_eq!(ends_line(&game(now + 5 * 3600, true), now), "Ends in 5 hours");
        assert_eq!(ends_line(&game(now + 90, true), now), "Ends in 1 minute");
        assert_eq!(ends_line(&game(now + 600, true), now), "Ends in 10 minutes");
        assert_eq!(ends_line(&game(now - 1, true), now), "Ended");
        assert_eq!(ends_line(&game(now + 99999, false), now), "Ended");
        assert_eq!(ends_line(&game(0, true), now), "");
    }

    #[test]
    fn lines_and_invites() {
        let now = 1_000_000;
        assert_eq!(shared_line(&game(now + 3 * 86400, true), now), "From maya \u{b7} Ends in 3 days");
        let mut g = game(now + 3 * 86400, true);
        g.owner_name.clear();
        assert_eq!(shared_line(&g, now), "Ends in 3 days");
        let t = invite_text(&game(0, true));
        assert!(t.contains("okay://play?code=QWER2347") && t.contains("QWER2347") && t.contains("Moss Run beta"));
        assert!(!t.contains("github"));
        assert_eq!(access_words("code"), "Anyone with the code");
        assert_eq!(access_words("friends"), "Your friends with the code");
    }
}
