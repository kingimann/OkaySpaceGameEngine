//! Messages: their pages, and the Options sheet (report, block, join, a post's own choices) and the Report sheet that the
//! forums ([`super::forums`]) and the servers ([`super::servers`]) use too, made of the same widgets as every other page
//! ([`super::kit`]). What a button does is one call of the account ([`super::forms::Chats`]: the launcher's own social code
//! in the engine). Report and block are on every message, post, reply and server (App Store guideline
//! 1.2: an app with things people post lets others report them and block who posted them).

use super::chrome::Sheet;
use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{report_reasons, Frame, Friend, Icon, ReportKind};
use std::time::{SystemTime, UNIX_EPOCH};

fn now_secs() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

/// "5 min ago" for a unix time ("" for none).
fn ago_of(when: i64) -> String {
    if when <= 0 {
        String::new()
    } else {
        style::ago(now_secs() - when)
    }
}

/// A run of messages is broken by a time line when this many seconds passed since the one before.
pub const TIME_GAP: i64 = 15 * 60;

/// The height of the message box pinned under a conversation (its field, 8 points above and below).
pub const COMPOSER_H: f32 = 62.0;

/// Where a time line goes in a conversation: before the first message and after every gap of [`TIME_GAP`] or more.
pub fn time_breaks(times: &[i64]) -> Vec<bool> {
    times.iter().enumerate().map(|(i, t)| i == 0 || t - times[i - 1] >= TIME_GAP).collect()
}

/// A group's messages show the sender's name over the first of a run by the same person (never over mine).
pub fn name_shown(group: bool, mine: bool, sender: &str, previous_sender: Option<&str>, after_break: bool) -> bool {
    group && !mine && (after_break || previous_sender != Some(sender))
}

impl App {
    /// The heading of a page: a conversation's person or group, a section's name; the page's own title otherwise.
    pub(super) fn page_title(&self, p: Page) -> String {
        match p {
            Page::Chat if !self.chats.open.title.is_empty() => self.chats.open.title.clone(),
            Page::ForumSection => self.forums.section.as_ref().map(|s| s.name.clone()).unwrap_or_else(|| p.title().into()),
            Page::NewThread if self.forums.writing != super::forums::Writing::New => "Edit".into(),
            Page::Player => self.forums.player.as_ref().map(|x| x.display_name.clone()).unwrap_or_else(|| p.title().into()),
            _ => self.nav.title_of(p).into(),
        }
    }

    /// The action at the right of a page's heading: a new group, a new post, or the Options of a conversation or a post.
    pub(super) fn page_action(&mut self, f: &mut Frame, right: f32, cy: f32) {
        let k = self.k;
        match self.nav.page() {
            Page::Messages => {
                if k.icon_button(f, "##newgroup", right, cy, 44.0, Icon::Plus, k.l.text, None, true) {
                    self.chats.picked.clear();
                    self.open(Page::NewGroup);
                }
            }
            Page::Chat if !self.chats.open.group && !self.chats.open.peer.is_empty() => {
                if k.icon_button(f, "##chatmore", right, cy, 44.0, Icon::More, k.l.text, None, true) {
                    let (peer, name) = (self.chats.open.peer.clone(), self.chats.open.title.clone());
                    let target = ReportTarget { kind: ReportKind::Player, id: peer.clone(), what: name.clone() };
                    self.open_actions(&name, vec![Act::Report(target), Act::Block { id: peer, name: name.clone(), shown: name.clone() }]);
                }
            }
            Page::ForumSection | Page::ForumThread => self.forum_action(f, right, cy),
            Page::Servers | Page::ServerInfo => self.server_action(f, right, cy),
            _ => {}
        }
    }

    /// The choices for something someone posted: report it, and block who posted it (not yourself).
    pub(super) fn acts_for(&self, target: ReportTarget, author_id: &str, author: &str) -> Vec<Act> {
        let me = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        let mut v = vec![Act::Report(target)];
        if !author.is_empty() && !author.eq_ignore_ascii_case(&me) {
            v.push(Act::Block { id: author_id.to_string(), name: author.to_string(), shown: author.to_string() });
        }
        v
    }

    pub(super) fn open_actions(&mut self, about: &str, acts: Vec<Act>) {
        self.actions = acts;
        self.actions_about = about.to_string();
        self.open_sheet(Sheet::Actions);
    }

    /// Wait so the page's placeholders show, and the page has finished sliding in, before a read that waits for the server
    /// (the read holds the frame until the server answers: started half way through the slide, the page stayed half way in
    /// until then): true when it is time to read.
    pub(super) fn read_now(&mut self) -> bool {
        if self.motion.is_some() {
            return false;
        }
        if !self.loading_shown {
            self.loading_shown = true;
            false
        } else {
            self.loading_shown = false;
            true
        }
    }

    /// Draw Messages, a conversation, a new group, the servers or the forums when one is shown; false for any other page.
    pub(super) fn community_page(&mut self, f: &mut Frame) -> bool {
        let p = self.nav.page();
        if !matches!(
            p,
            Page::Messages
                | Page::Chat
                | Page::NewGroup
                | Page::Servers
                | Page::ServerInfo
                | Page::Forums
                | Page::ForumSection
                | Page::ForumThread
                | Page::NewThread
                | Page::Player
        ) {
            return false;
        }
        if p.needs_account() && !self.signed_in() {
            self.nav.signed_out();
            return false;
        }
        match p {
            Page::Messages => self.messages_page(f),
            Page::Chat => self.chat_page(f),
            Page::NewGroup => self.new_group_page(f),
            _ => return self.forum_pages(f) || self.server_pages(f),
        }
        true
    }

    /// Home's Messages and Forums rows.
    pub(super) fn community_rows(&mut self, f: &mut Frame) {
        let k = self.k;
        k.section(f, "Community", None);
        let forums = Row::new("Forums").icon(Icon::Forum, k.l.accent).sub("Talk about games and making them").chevron();
        let servers = Row::new("Servers").icon(Icon::Server, k.l.success).sub("Join a game someone is hosting").chevron();
        match k.group(f, "##community", &[forums, servers]) {
            Some(0) => self.open(Page::Forums),
            Some(_) => {
                self.go(super::nav::Section::Games);
                self.open(Page::Servers);
            }
            None => {}
        }
    }

    /// Friends > a friend: your chat with them.
    pub(super) fn message_friend(&mut self, fr: &Friend) {
        if let Some(a) = self.account.as_mut() {
            if self.chats.start_with(a, fr) {
                self.open(Page::Chat);
                self.chats.open_fresh = true; // just read
            } else {
                self.status = self.chats.message.clone();
            }
        }
    }

    pub(super) fn note_if(&mut self, f: &mut Frame, m: &str) {
        if !m.is_empty() {
            let k = self.k;
            let ok = super::chrome::ToastKind::of(m) == super::chrome::ToastKind::Done;
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.warning }, m);
        }
    }

    // ---- Messages ------------------------------------------------------------------------------------------------------

    fn load_chats(&mut self) -> bool {
        if self.chats.fresh {
            return true;
        }
        if !self.read_now() {
            return false;
        }
        if let Some(a) = self.account.as_mut() {
            self.chats.refresh(a);
        }
        true
    }

    fn messages_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_chats() {
            k.skeleton_rows(f, 5);
            return;
        }
        let m = self.chats.message.clone();
        self.note_if(f, &m);
        let list = self.chats.list.clone();
        if list.is_empty() {
            match k.empty(
                f,
                "##nochats",
                Icon::Chat,
                "No messages yet",
                "Message a friend from your friends list, or make a group with a few of them.",
                Some(("Message a friend", Icon::Friends)),
                Some("Make a group"),
            ) {
                Some(0) => self.open(Page::Friends),
                Some(_) => self.open(Page::NewGroup),
                None => {}
            }
            return;
        }
        let rows: Vec<Row> = list
            .iter()
            .map(|c| {
                let mut r = Row::new(c.title.clone()).sub(if c.line.is_empty() { "No messages yet".to_string() } else { c.line.clone() });
                r = if c.group { r.icon(Icon::Friends, k.l.accent) } else { r.avatar(c.title.clone(), Some(c.online)) };
                if c.unread > 0 {
                    r = r.badge(if c.group { "New".to_string() } else { c.unread.to_string() }, k.l.danger);
                    r.dot = true;
                } else {
                    r = r.value(ago_of(c.when));
                }
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##chats", &rows) {
            self.chats.choose(&list[i]);
            self.open(Page::Chat);
        }
    }

    fn chat_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.chats.open.key.is_empty() {
            // no conversation chosen (`--page chat`): the newest one
            if !self.load_chats() {
                k.skeleton_rows(f, 3);
                return;
            }
            match self.chats.list.first().cloned() {
                Some(c) => self.chats.choose(&c),
                None => {
                    k.empty(f, "##nochat", Icon::Chat, "No conversation", "Pick someone to message from Messages.", None, None);
                    return;
                }
            }
        }
        if !self.chats.open_fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 4);
                return;
            }
            if let Some(a) = self.account.as_mut() {
                self.chats.load_open(a);
            }
        }
        if self.chats.to_end > 0 {
            f.set_scroll_y(1.0e7);
            self.chats.to_end -= 1;
        }
        let m = self.chats.message.clone();
        self.note_if(f, &m);
        let msgs = self.chats.messages.clone();
        let group = self.chats.open.group;
        if msgs.is_empty() {
            let line = if group { "Say hello to the group." } else { "Say hello." };
            k.para(f, line, text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::L);
        }
        let breaks = time_breaks(&msgs.iter().map(|m| m.when).collect::<Vec<_>>());
        let maxw = (k.col * 0.78).round();
        let pad = 12.0;
        let mut tapped = None;
        for (i, m) in msgs.iter().enumerate() {
            let (x, y) = f.cursor();
            let mut top = y;
            if breaks[i] {
                let t = ago_of(m.when);
                let tw = k.width(f, &t, text::CAPTION);
                f.draw_text(x + (k.col - tw) * 0.5, top + 6.0, &t, k.l.faint, text::CAPTION);
                top += 28.0;
            }
            let prev = if i > 0 { Some(msgs[i - 1].sender.as_str()) } else { None };
            if name_shown(group, m.mine, &m.sender, prev, breaks[i]) {
                f.draw_text(x + pad, top, &m.sender, k.l.dim, text::CAPTION);
                top += 18.0;
            }
            let inner = maxw - 2.0 * pad;
            if m.party_invite {
                // a party invite from the launcher: a card saying who invited, never the party's id
                let (bw, bh) = (maxw, 64.0);
                let bx = if m.mine { x + k.col - bw } else { x };
                k.card(f, bx, top, bw, bh, false);
                k.tile(f, bx + 12.0, top + 12.0, 40.0, Icon::Friends, k.l.accent);
                let from = if !m.invite_from.is_empty() { m.invite_from.clone() } else { m.sender.clone() };
                let title = if m.mine { "You sent a party invite".to_string() } else { format!("Party invite from {}", from) };
                let t = style::fit(&title, bw - 76.0, |s| f.measure(s, text::BODY).0);
                k.strong(f, bx + 64.0, top + 13.0, &t, k.l.text, text::BODY);
                let line =
                    if m.mine { "Parties are joined in the launcher on a computer" } else { "Join it from the launcher on a computer" };
                let l = style::fit(line, bw - 76.0, |s| f.measure(s, text::CAPTION).0);
                f.draw_text(bx + 64.0, top + 36.0, &l, k.l.dim, text::CAPTION);
                f.reserve(k.col, top - y + bh + space::XS);
                continue;
            }
            let body = if m.edited { format!("{} (edited)", m.body) } else { m.body.clone() };
            // the bubble is sized from the same wrap that draws its text, so long and multi-line messages always fit inside
            let (tw, th) = k.para_size(f, &body, text::BODY, inner);
            let (bw, bh) = (tw.max(12.0) + 2.0 * pad, th + 2.0 * 9.0);
            let bx = if m.mine { x + k.col - bw } else { x };
            let hit = if m.mine { Default::default() } else { k.hit(f, &format!("##msg{}", m.id), bx, top, bw, bh) };
            let fill = if m.mine {
                k.l.accent
            } else if hit.held {
                k.l.fill_pressed
            } else {
                k.l.fill
            };
            f.fill_rect(bx, top, bw, bh, fill, radius::LARGE);
            let tc = if m.mine { k.l.on_accent } else { k.l.text };
            k.para_at(f, bx + pad, top + 9.0, &body, text::BODY, tc, inner, false);
            f.reserve(k.col, top - y + bh + space::XS);
            if hit.pressed {
                tapped = Some(m.clone());
            }
        }
        f.reserve(k.col, space::S);
        if let Some(m) = tapped {
            let kind = if group { ReportKind::GroupMessage } else { ReportKind::Message };
            let target = ReportTarget { kind, id: m.id.to_string(), what: format!("{}\u{2019}s message", m.sender) };
            let about = format!("{}: \u{201c}{}\u{201d}", m.sender, style::fit(&m.body, k.col - 80.0, |t| f.measure(t, text::BODY).0));
            let acts = self.acts_for(target, &m.sender_id, &m.sender);
            self.open_actions(&about, acts);
        }
    }

    /// The box to write in and Send, pinned under a conversation (above the home bar, or above the keyboard while it is up):
    /// `x`, `y` its top left, `w` wide. Its height is [`COMPOSER_H`].
    pub(super) fn chat_composer(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) {
        let k = self.k;
        f.set_cursor(x, y + 8.0);
        f.next_width(w - 56.0);
        f.input("##compose", "Message", &mut self.chats.compose, false);
        let ready = !self.chats.compose.text().trim().is_empty();
        if k.icon_button(
            f,
            "##send",
            x + w - 22.0,
            y + 8.0 + 23.0,
            44.0,
            Icon::ArrowUp,
            k.l.on_accent,
            Some(if ready { k.l.accent } else { k.l.fill }),
            ready,
        ) {
            if let Some(a) = self.account.as_mut() {
                if self.chats.send(a) {
                    self.haptic(0);
                } else {
                    self.status = self.chats.message.clone();
                }
            }
        }
    }

    fn new_group_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.social.fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 4);
                return;
            }
            if let Some(a) = self.account.as_mut() {
                self.social.refresh(a);
            }
        }
        k.label(f, "Group name (you can leave it empty)");
        f.next_width(k.col);
        f.input("##groupname", "Weekend crew", &mut self.chats.group_name, false);
        f.reserve(k.col, space::S);
        k.section(f, "Friends in the group", None);
        let friends: Vec<Friend> = self.social.friends.iter().filter(|x| !x.pending).cloned().collect();
        if friends.is_empty() {
            k.note(f, Icon::Friends, k.l.accent, "Groups are made with friends. Add a friend first.");
            return;
        }
        let rows: Vec<Row> = friends
            .iter()
            .map(|fr| {
                let on = self.chats.picked.contains(&fr.row);
                let mut r = Row::new(fr.name.clone()).avatar(fr.name.clone(), Some(fr.online)).value(if on { "Added" } else { "Add" });
                r.selected = on;
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##pick", &rows) {
            self.chats.toggle_pick(friends[i].row);
            self.haptic(0);
        }
        let n = self.chats.picked.len();
        let label = if n == 0 { "Pick at least one friend".to_string() } else { format!("Make the group ({} + you)", n) };
        if k.button_ex(f, "##makegroup", &label, Some(Icon::Check), Variant::Primary, n > 0) {
            if let Some(a) = self.account.as_mut() {
                if self.chats.create_group(a) {
                    self.chats.fresh = false;
                    self.nav.back();
                    self.open(Page::Chat);
                    self.chats.open_fresh = true;
                } else {
                    self.status = self.chats.message.clone();
                }
            }
        }
    }

    // ---- the Options and Report sheets ---------------------------------------------------------------------------------

    pub(super) fn actions_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if !self.actions_about.is_empty() {
            k.para(f, &self.actions_about.clone(), text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::M);
        }
        let acts = self.actions.clone();
        let rows: Vec<Row> = acts
            .iter()
            .map(|a| match a {
                Act::Forum(fa) => self.forum_act_row(fa),
                Act::Join(_) => Row::new(a.label()).icon(Icon::Play, k.l.success),
                Act::Report(_) => Row::new(a.label()).icon(Icon::Flag, k.l.warning).tint(k.l.danger).chevron(),
                Act::Block { .. } => Row::new(a.label()).icon(Icon::Block, k.l.danger).tint(k.l.danger),
            })
            .collect();
        let mut close = false;
        if let Some(i) = k.group(f, "##acts", &rows) {
            match acts[i].clone() {
                Act::Report(t) => {
                    self.report = Some(t);
                    self.sheet = Some(Sheet::Report); // the same sheet, now the reasons
                }
                Act::Block { id, name, .. } => {
                    if let Some(a) = self.account.as_mut() {
                        self.status = match a.block(&id, &name) {
                            Ok(()) => a.message(),
                            Err(e) => e.message,
                        };
                    }
                    // their messages, posts and servers leave every list
                    self.chats.fresh = false;
                    self.forums.fresh = false;
                    self.forums.posts_fresh = false;
                    self.servers.fresh = false;
                    if self.nav.page() == Page::Chat && !self.chats.open.group && self.chats.open.peer == id {
                        self.nav.back();
                    }
                    close = true;
                }
                Act::Forum(fa) => {
                    self.forum_act(fa);
                    close = true;
                }
                Act::Join(link) => {
                    self.haptic(0);
                    self.status = match self.launcher.join(&link) {
                        Ok(()) => self.launcher.message(),
                        Err(e) => e.message,
                    };
                    close = true;
                }
            }
        }
        close || k.button(f, "##actscancel", "Cancel", None, Variant::Plain)
    }

    pub(super) fn report_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let Some(t) = self.report.clone() else { return true };
        k.para(f, &format!("Why are you reporting {}? A moderator will look at it.", t.what), text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        let reasons = report_reasons();
        let rows: Vec<Row> = reasons.iter().map(|(_, label)| Row::new(label.clone()).chevron()).collect();
        if let Some(i) = k.group(f, "##reasons", &rows) {
            if let Some(a) = self.account.as_mut() {
                self.status = match a.report(t.kind, &t.id, &reasons[i].0, "") {
                    Ok(()) => a.message(),
                    Err(e) => e.message,
                };
            }
            self.report = None;
            return true;
        }
        k.button(f, "##reportcancel", "Cancel", None, Variant::Plain)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn time_lines_between_runs() {
        assert_eq!(time_breaks(&[]), Vec::<bool>::new());
        assert_eq!(time_breaks(&[100, 160, 100 + TIME_GAP + 60, 100 + TIME_GAP + 70]), [true, false, true, false]);
    }

    #[test]
    fn names_over_group_runs() {
        assert!(name_shown(true, false, "sam", None, true));
        assert!(!name_shown(true, false, "sam", Some("sam"), false));
        assert!(name_shown(true, false, "lee", Some("sam"), false));
        assert!(name_shown(true, false, "sam", Some("sam"), true)); // after a time line, again
        assert!(!name_shown(true, true, "maya", Some("sam"), false)); // never over mine
        assert!(!name_shown(false, false, "sam", Some("lee"), false)); // a direct chat has one other person
    }
}
