//! The forums: the sections (with their colour, post count, members and latest activity, Join and Leave), a section's posts
//! (sorted New, Top, Most replies or Active, searched, shown 20 at a time with Show more, unread marks), a post with its votes
//! and replies (mentions and links picked out, quotes, Reply to a reply), writing and editing a post or a reply, the
//! moderators' pin, lock and remove (only where the server says I moderate), and a forum author's profile with Add friend and
//! Message. What a button does is one call of the account ([`crate::Account`]'s forum calls: the launcher's own okay::Forums
//! and okay::Profiles in the engine). Moved out of community.rs and forms.rs (no copy left there). The unread marks are this
//! device's (launcher.cfg `app_forum_seen`): the server keeps no read marks for forums.

use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{Account, ForumPost, ForumSection, ForumThread, Frame, FriendState, Icon, Player, ReportKind, Rgba, TextBox};
use std::collections::HashMap;

/// How many posts a section shows before Show more.
pub const PAGE: usize = 20;
/// The launcher.cfg key that keeps which posts were read on this device.
pub const SEEN_KEY: &str = "app_forum_seen";
/// How many read marks are kept (the newest).
const SEEN_MAX: usize = 400;

/// The order of a section's posts (pinned posts stay on top in every order).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum ThreadSort {
    /// The newest first.
    #[default]
    New,
    /// The most votes first.
    Top,
    /// The most replies first.
    Replies,
    /// The newest reply (or post) first.
    Active,
}

impl ThreadSort {
    pub const ALL: [ThreadSort; 4] = [ThreadSort::New, ThreadSort::Top, ThreadSort::Replies, ThreadSort::Active];
    pub fn label(self) -> &'static str {
        match self {
            ThreadSort::New => "New",
            ThreadSort::Top => "Top",
            ThreadSort::Replies => "Most replies",
            ThreadSort::Active => "Active",
        }
    }
}

/// Sort posts: pinned first, then by `sort`, newest first among equals.
pub fn sort_threads(list: &mut [ForumThread], sort: ThreadSort) {
    list.sort_by(|a, b| {
        b.pinned.cmp(&a.pinned).then_with(|| match sort {
            ThreadSort::New => b.when.cmp(&a.when),
            ThreadSort::Top => b.score.cmp(&a.score).then(b.when.cmp(&a.when)),
            ThreadSort::Replies => b.replies.cmp(&a.replies).then(b.when.cmp(&a.when)),
            ThreadSort::Active => b.latest.max(b.when).cmp(&a.latest.max(a.when)),
        })
    });
}

/// A post matches a search when its title, text or author has every word of it (any case).
pub fn thread_matches(t: &ForumThread, query: &str) -> bool {
    let hay = format!("{} {} {}", t.title, t.body, t.author).to_lowercase();
    query.to_lowercase().split_whitespace().all(|w| hay.contains(w))
}

/// What is new about a post since I last looked on this device.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Unread {
    None,
    /// Posted after I first opened the forums here, never opened.
    New,
    /// Opened before; replies came since.
    NewReplies,
}

/// Which posts were read on this device: the newest activity seen in each, and when the forums were first opened here.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Seen {
    pub since: i64,
    pub threads: HashMap<i64, i64>,
}

impl Seen {
    /// launcher.cfg's value: "since;id:time,id:time".
    pub fn parse(s: &str) -> Seen {
        let mut out = Seen::default();
        let (since, rest) = s.split_once(';').unwrap_or((s, ""));
        out.since = since.trim().parse().unwrap_or(0);
        for pair in rest.split(',') {
            if let Some((id, t)) = pair.split_once(':') {
                if let (Ok(id), Ok(t)) = (id.trim().parse(), t.trim().parse()) {
                    out.threads.insert(id, t);
                }
            }
        }
        out
    }
    /// The value to keep (the newest SEEN_MAX marks).
    pub fn format(&self) -> String {
        let mut v: Vec<(i64, i64)> = self.threads.iter().map(|(a, b)| (*a, *b)).collect();
        v.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
        v.truncate(SEEN_MAX);
        let pairs: Vec<String> = v.iter().map(|(id, t)| format!("{}:{}", id, t)).collect();
        format!("{};{}", self.since, pairs.join(","))
    }
    pub fn unread(&self, t: &ForumThread) -> Unread {
        if t.mine {
            return Unread::None;
        }
        match self.threads.get(&t.id) {
            Some(seen) if t.latest.max(t.when) > *seen => Unread::NewReplies,
            Some(_) => Unread::None,
            None if self.since > 0 && t.when > self.since => Unread::New,
            None => Unread::None,
        }
    }
    /// The post was opened: everything in it until now is read.
    pub fn read(&mut self, t: &ForumThread) {
        self.threads.insert(t.id, t.latest.max(t.when));
    }
}

/// A word of a post's text: plain, a mention (@name) or a web link.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Word {
    Plain,
    Mention,
    Link,
}

/// What kind of word `w` is ("@sam," is a mention; "https://..." a link; a link's closing punctuation stays out of it).
pub fn word_kind(w: &str) -> Word {
    let lower = w.to_ascii_lowercase();
    if lower.starts_with("https://") || lower.starts_with("http://") {
        Word::Link
    } else if w.len() > 1 && w.starts_with('@') && w[1..].chars().next().is_some_and(|c| c.is_alphanumeric() || c == '_') {
        Word::Mention
    } else {
        Word::Plain
    }
}

/// The link in a word without the punctuation that ends a sentence after it ("https://x.org)." -> "https://x.org").
pub fn link_of(w: &str) -> &str {
    w.trim_end_matches(['.', ',', ')', '!', '?', ';', ':', '"', '\''])
}

/// A post's text in paragraphs: (is it a quote ("> ..."), its words without the quote mark).
pub fn paragraphs(body: &str) -> Vec<(bool, String)> {
    body.split('\n')
        .map(|p| match p.strip_prefix("> ").or_else(|| p.strip_prefix('>')) {
            Some(q) => (true, q.to_string()),
            None => (false, p.to_string()),
        })
        .collect()
}

/// A quote of `author`'s `body` for a reply: its first line, cut to 120 characters.
pub fn quote_line(author: &str, body: &str) -> String {
    let first = body.lines().find(|l| !l.starts_with('>') && !l.trim().is_empty()).unwrap_or("").trim();
    let cut: String = first.chars().take(120).collect();
    let more = if first.chars().count() > 120 { "\u{2026}" } else { "" };
    format!("> {}: {}{}", author, cut, more)
}

/// A score as a vote shows it ("1.2k" over a thousand).
pub fn score_text(s: i64) -> String {
    if s.abs() >= 1000 {
        format!("{:.1}k", s as f64 / 1000.0)
    } else {
        s.to_string()
    }
}

/// A colour for a section's colour number (forum_sections.color, 0..31): the avatar hues, in turn.
pub fn section_color(n: i32, l: &style::Look) -> Rgba {
    if n <= 0 {
        return l.info;
    }
    style::avatar_color(&format!("section{}", n))
}

/// What the post page's box writes: a new post, an edit of mine, or an edit of my reply.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Writing {
    New,
    Thread(i64),
    Reply(i64),
}

/// The forums: the sections, the open section's threads, the open thread's replies and the boxes to write in.
pub struct Forums {
    pub sections: Vec<ForumSection>,
    pub fresh: bool,
    pub section: Option<ForumSection>,
    pub threads: Vec<ForumThread>,
    pub thread: Option<ForumThread>,
    pub posts: Vec<ForumPost>,
    pub posts_fresh: bool,
    pub reply: TextBox,
    pub new_title: TextBox,
    pub new_body: TextBox,
    pub message: String,
    pub sort: ThreadSort,
    /// The search over every section (Forums) or the open one's posts (a section).
    pub search: TextBox,
    /// How many of the section's posts are shown.
    pub shown: usize,
    pub seen: Seen,
    /// The read marks changed (written to launcher.cfg).
    pub seen_dirty: bool,
    /// Replying to a reply: its quote line.
    pub quoting: Option<String>,
    pub writing: Writing,
    /// The profile shown (a forum author tapped) and who was asked for.
    pub player: Option<Player>,
    pub player_ask: (String, String),
    pub player_fresh: bool,
}

impl Default for Forums {
    fn default() -> Self {
        Forums {
            sections: Vec::new(),
            fresh: false,
            section: None,
            threads: Vec::new(),
            thread: None,
            posts: Vec::new(),
            posts_fresh: false,
            reply: TextBox::new(4000),
            new_title: TextBox::new(200),
            new_body: TextBox::new(4000),
            message: String::new(),
            sort: ThreadSort::New,
            search: TextBox::new(80),
            shown: PAGE,
            seen: Seen::default(),
            seen_dirty: false,
            quoting: None,
            writing: Writing::New,
            player: None,
            player_ask: (String::new(), String::new()),
            player_fresh: false,
        }
    }
}

impl Forums {
    fn said(&mut self, r: crate::Result<()>, account: &Account) -> bool {
        match r {
            Ok(()) => {
                self.message = account.message();
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
    /// The open section's threads again, in the chosen order.
    fn reread_threads(&mut self, account: &mut Account) {
        if let Some(s) = self.section.as_ref() {
            self.threads = account.forum_threads(Some(s.id));
            sort_threads(&mut self.threads, self.sort);
        }
    }
    /// Read the sections and every thread (the open section's threads again too).
    pub fn refresh(&mut self, account: &mut Account) {
        self.message = match account.refresh_forums() {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.sections = account.forum_sections();
        if let Some(s) = self.section.as_ref() {
            let id = s.id;
            self.section = self.sections.iter().find(|x| x.id == id).cloned();
        }
        self.reread_threads(account);
        if let Some(t) = self.thread.as_ref() {
            if let Some(n) = account.forum_thread(t.id) {
                self.thread = Some(n);
            }
        }
        self.fresh = true;
    }
    pub fn open_section(&mut self, account: &mut Account, s: &ForumSection) {
        if self.section.as_ref().map(|x| x.id) != Some(s.id) {
            self.shown = PAGE;
            self.search.clear();
        }
        self.section = Some(s.clone());
        self.reread_threads(account);
    }
    pub fn set_sort(&mut self, sort: ThreadSort) {
        self.sort = sort;
        sort_threads(&mut self.threads, sort);
        self.shown = PAGE;
    }
    /// The open section's posts the search lets through.
    pub fn shown_threads(&self) -> Vec<&ForumThread> {
        let q = self.search.text();
        self.threads.iter().filter(|t| thread_matches(t, &q)).collect()
    }
    /// Every section's posts that match the Forums search (in the chosen order).
    pub fn search_all(&self, account: &mut Account) -> Vec<ForumThread> {
        let q = self.search.text();
        let mut v: Vec<ForumThread> = account.forum_threads(None).into_iter().filter(|t| thread_matches(t, &q)).collect();
        sort_threads(&mut v, self.sort);
        v
    }
    pub fn open_thread(&mut self, t: &ForumThread) {
        if self.thread.as_ref().map(|x| x.id) != Some(t.id) {
            self.reply.clear();
            self.quoting = None;
        }
        self.seen.read(t);
        self.seen_dirty = true;
        self.thread = Some(t.clone());
        self.posts_fresh = false;
    }
    /// Read the open thread's replies.
    pub fn load_posts(&mut self, account: &mut Account) {
        let Some(t) = self.thread.as_ref() else { return };
        self.message = match account.refresh_posts(t.id) {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.posts = account.forum_posts();
        self.posts_fresh = true;
    }
    /// Post the reply box's text in the open thread (after the quote of the reply it answers).
    pub fn send_reply(&mut self, account: &mut Account) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        let text = self.reply.text().trim().to_string();
        let body = match &self.quoting {
            Some(q) if !text.is_empty() => format!("{}\n{}", q, text),
            _ => text,
        };
        let r = account.reply(t.id, &body);
        if !self.said(r, account) {
            return false;
        }
        self.reply.clear();
        self.quoting = None;
        self.posts = account.forum_posts();
        if let Some(n) = account.forum_thread(t.id) {
            self.seen.read(&n);
            self.seen_dirty = true;
            self.thread = Some(n);
        }
        true
    }
    /// Post a new thread in the open section, or save the edit of my post or reply ([`Forums::writing`]).
    pub fn post_thread(&mut self, account: &mut Account) -> bool {
        let (title, body) = (self.new_title.text().trim().to_string(), self.new_body.text().trim().to_string());
        let ok = match self.writing.clone() {
            Writing::New => {
                let Some(s) = self.section.clone() else { return false };
                let r = account.start_thread(s.id, &title, &body);
                let ok = self.said(r, account);
                if ok {
                    self.sections = account.forum_sections();
                    self.section = self.sections.iter().find(|x| x.id == s.id).cloned();
                    self.reread_threads(account);
                }
                ok
            }
            Writing::Thread(id) => {
                let r = account.edit_thread(id, &title, &body);
                let ok = self.said(r, account);
                if ok {
                    self.thread = account.forum_thread(id);
                    self.reread_threads(account);
                }
                ok
            }
            Writing::Reply(id) => {
                let r = account.edit_post(id, &body);
                let ok = self.said(r, account);
                if ok {
                    self.posts = account.forum_posts();
                }
                ok
            }
        };
        if ok {
            self.new_title.clear();
            self.new_body.clear();
            self.writing = Writing::New;
        }
        ok
    }
    /// Start editing my post or reply on the writing page.
    pub fn start_edit(&mut self, w: Writing) {
        match &w {
            Writing::Thread(id) => {
                if let Some(t) = self.thread.as_ref().filter(|t| t.id == *id) {
                    self.new_title.set(&t.title);
                    self.new_body.set(&t.body);
                }
            }
            Writing::Reply(id) => {
                if let Some(p) = self.posts.iter().find(|p| p.id == *id) {
                    self.new_title.clear();
                    self.new_body.set(&p.body);
                }
            }
            Writing::New => {
                self.new_title.clear();
                self.new_body.clear();
            }
        }
        self.writing = w;
    }
    /// Vote on the open thread (`post` 0) or a reply: tapping my vote again takes it back.
    pub fn vote(&mut self, account: &mut Account, post: i64, up: bool) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        let now = if post > 0 { self.posts.iter().find(|p| p.id == post).map(|p| p.my_vote).unwrap_or(0) } else { t.my_vote };
        let want = if up { 1 } else { -1 };
        let value = if now == want { 0 } else { want };
        let r = account.vote(t.id, post, value);
        let ok = self.said(r, account);
        if ok {
            if post > 0 {
                self.posts = account.forum_posts();
            } else {
                self.thread = account.forum_thread(t.id);
                self.reread_threads(account);
            }
            self.message.clear(); // a vote shows itself; no toast
        }
        ok
    }
    pub fn join(&mut self, account: &mut Account, join: bool) -> bool {
        let Some(s) = self.section.clone() else { return false };
        let r = account.join_section(s.id, join);
        let ok = self.said(r, account);
        if ok {
            self.sections = account.forum_sections();
            self.section = self.sections.iter().find(|x| x.id == s.id).cloned();
        }
        ok
    }
    /// Remove the open thread (`post` 0) or one of its replies.
    pub fn remove(&mut self, account: &mut Account, post: i64) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        let r = if post > 0 { account.remove_post(post) } else { account.remove_thread(t.id) };
        let ok = self.said(r, account);
        if ok {
            if post > 0 {
                self.posts = account.forum_posts();
                self.thread = account.forum_thread(t.id);
            } else {
                self.thread = None;
                self.sections = account.forum_sections();
                self.reread_threads(account);
            }
        }
        ok
    }
    pub fn pin(&mut self, account: &mut Account, on: bool) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        let r = account.pin_thread(t.id, on);
        self.after_flag(account, t.id, r)
    }
    pub fn lock(&mut self, account: &mut Account, on: bool) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        let r = account.lock_thread(t.id, on);
        self.after_flag(account, t.id, r)
    }
    fn after_flag(&mut self, account: &mut Account, id: i64, r: crate::Result<()>) -> bool {
        let ok = self.said(r, account);
        if ok {
            self.thread = account.forum_thread(id);
            self.reread_threads(account);
        }
        ok
    }
    /// Read a player's profile (a forum author tapped): by account id, or by name.
    pub fn load_player(&mut self, account: &mut Account) {
        let (id, name) = self.player_ask.clone();
        self.player = match account.open_player(&id, &name) {
            Ok(p) => {
                self.message.clear();
                Some(p)
            }
            Err(e) => {
                self.message = e.message;
                None
            }
        };
        self.player_fresh = true;
    }
}

/// A moderator's or an author's choice in a post's Options (the sheet's rows).
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum ForumAct {
    /// Edit my post (0) or reply.
    Edit(i64),
    /// Remove a post (0) or reply.
    Remove(i64),
    Pin(bool),
    Lock(bool),
    /// See the author's profile: (account id, name).
    Profile(String, String),
}

impl ForumAct {
    pub fn label(&self) -> String {
        match self {
            ForumAct::Edit(0) => "Edit your post".into(),
            ForumAct::Edit(_) => "Edit your reply".into(),
            ForumAct::Remove(0) => "Remove this post".into(),
            ForumAct::Remove(_) => "Remove this reply".into(),
            ForumAct::Pin(true) => "Pin to the top of the section".into(),
            ForumAct::Pin(false) => "Unpin".into(),
            ForumAct::Lock(true) => "Lock (no new replies)".into(),
            ForumAct::Lock(false) => "Unlock (allow replies again)".into(),
            ForumAct::Profile(_, n) => format!("See {}\u{2019}s profile", n),
        }
    }
    pub fn icon(&self) -> Icon {
        match self {
            ForumAct::Edit(_) => Icon::Pencil,
            ForumAct::Remove(_) => Icon::Trash,
            ForumAct::Pin(_) => Icon::Pin,
            ForumAct::Lock(_) => Icon::Lock,
            ForumAct::Profile(..) => Icon::Person,
        }
    }
    pub fn destructive(&self) -> bool {
        matches!(self, ForumAct::Remove(_))
    }
}

fn ago(when: i64, now: i64) -> String {
    if when <= 0 {
        String::new()
    } else {
        style::ago(now - when)
    }
}

fn now_secs() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

impl App {
    /// The read marks from launcher.cfg (once), with the first visit set on the first time.
    fn load_seen(&mut self) {
        if self.forums.seen.since > 0 {
            return;
        }
        self.forums.seen = Seen::parse(&self.launcher.setting(SEEN_KEY).unwrap_or_default());
        if self.forums.seen.since == 0 {
            self.forums.seen.since = now_secs();
            self.forums.seen_dirty = true;
        }
    }
    fn save_seen(&mut self) {
        if self.forums.seen_dirty {
            self.forums.seen_dirty = false;
            let v = self.forums.seen.format();
            let _ = self.launcher.set_setting(SEEN_KEY, &v);
        }
    }

    pub(super) fn load_forums(&mut self) -> bool {
        self.load_seen();
        if self.forums.fresh {
            return true;
        }
        if !self.read_now() {
            return false;
        }
        if let Some(a) = self.account.as_mut() {
            self.forums.refresh(a);
        }
        true
    }

    /// Draw a forum page (Forums, a section, a post, writing, a player); false for any other page.
    pub(super) fn forum_pages(&mut self, f: &mut Frame) -> bool {
        match self.nav.page() {
            Page::Forums => self.forums_page(f),
            Page::ForumSection => self.section_page(f),
            Page::ForumThread => self.thread_page(f),
            Page::NewThread => self.new_thread_page(f),
            Page::Player => self.player_page(f),
            _ => return false,
        }
        self.save_seen();
        true
    }

    /// The + of a section (a new post) and the ... of a post (its Options).
    pub(super) fn forum_action(&mut self, f: &mut Frame, right: f32, cy: f32) {
        let k = self.k;
        match self.nav.page() {
            Page::ForumSection => {
                let can = self.forums.section.as_ref().is_some_and(|s| !s.banned);
                if k.icon_button(f, "##newpost", right, cy, 44.0, Icon::Plus, k.l.text, None, can) {
                    self.forums.start_edit(Writing::New);
                    if self.signed_in() {
                        self.open(Page::NewThread);
                    } else {
                        self.open(Page::SignIn);
                    }
                }
            }
            Page::ForumThread => {
                if let Some(t) = self.forums.thread.clone() {
                    if k.icon_button(f, "##threadmore", right, cy, 44.0, Icon::More, k.l.text, None, true) {
                        let mut acts = Vec::new();
                        if t.mine {
                            acts.push(Act::Forum(ForumAct::Edit(0)));
                        }
                        if t.can_moderate {
                            acts.push(Act::Forum(ForumAct::Pin(!t.pinned)));
                            acts.push(Act::Forum(ForumAct::Lock(!t.locked)));
                        }
                        if t.mine || t.can_moderate {
                            acts.push(Act::Forum(ForumAct::Remove(0)));
                        }
                        if !t.mine {
                            acts.push(Act::Forum(ForumAct::Profile(t.author_id.clone(), t.author.clone())));
                            let target = ReportTarget {
                                kind: ReportKind::ForumThread,
                                id: t.id.to_string(),
                                what: format!("the post \u{201c}{}\u{201d}", t.title),
                            };
                            acts.extend(self.acts_for(target, &t.author_id, &t.author));
                        }
                        self.open_actions(&format!("\u{201c}{}\u{201d} by {}", t.title, t.author), acts);
                    }
                }
            }
            _ => {}
        }
    }

    /// A tap on a post's Options row: edit, remove, pin, lock or see the author.
    pub(super) fn forum_act(&mut self, act: ForumAct) {
        let Some(a) = self.account.as_mut() else { return };
        match act {
            ForumAct::Edit(post) => {
                self.forums.start_edit(if post == 0 {
                    Writing::Thread(self.forums.thread.as_ref().map(|t| t.id).unwrap_or(0))
                } else {
                    Writing::Reply(post)
                });
                self.open(Page::NewThread);
                return;
            }
            ForumAct::Remove(post) => {
                let ok = self.forums.remove(a, post);
                if ok && post == 0 && self.nav.page() == Page::ForumThread {
                    self.back();
                }
            }
            ForumAct::Pin(on) => {
                self.forums.pin(a, on);
            }
            ForumAct::Lock(on) => {
                self.forums.lock(a, on);
            }
            ForumAct::Profile(id, name) => {
                self.open_player(&id, &name);
                return;
            }
        }
        self.status = std::mem::take(&mut self.forums.message);
    }

    /// Open a player's profile (a forum author).
    pub(super) fn open_player(&mut self, id: &str, name: &str) {
        self.forums.player_ask = (id.to_string(), name.to_string());
        self.forums.player = None;
        self.forums.player_fresh = false;
        if self.signed_in() {
            self.open(Page::Player);
        } else {
            self.open(Page::SignIn);
        }
    }

    // ---- the forums' first page ------------------------------------------------------------------------------------------

    fn forums_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_forums() {
            k.skeleton_rows(f, 4);
            return;
        }
        let m = self.forums.message.clone();
        self.note_if(f, &m);
        let sections = self.forums.sections.clone();
        if sections.is_empty() {
            if k.empty(
                f,
                "##noforums",
                Icon::Forum,
                "The forums could not be read",
                "Check the connection, then look again.",
                Some(("Look again", Icon::Refresh)),
                None,
            ) == Some(0)
            {
                self.forums.fresh = false;
            }
            return;
        }
        self.search_box(f, "##forumsearch", "Search every section");
        let q = self.forums.search.text().trim().to_string();
        if !q.is_empty() {
            let found = match self.account.as_mut() {
                Some(a) => self.forums.search_all(a),
                None => Vec::new(),
            };
            if found.is_empty() {
                let line = format!("No post matches \u{201c}{}\u{201d}.", q);
                if k.empty(f, "##noforummatch", Icon::Search, "No matches", &line, None, Some("Clear the search")) == Some(1) {
                    self.forums.search.clear();
                }
                return;
            }
            k.section(f, &format!("{} post{} found", found.len(), if found.len() == 1 { "" } else { "s" }), None);
            if let Some(t) = self.thread_cards(f, "##found", &found, found.len(), true) {
                if let Some(s) = sections.iter().find(|s| s.id == t.section).cloned() {
                    if let Some(a) = self.account.as_mut() {
                        self.forums.open_section(a, &s);
                    }
                }
                self.forums.open_thread(&t);
                self.open(Page::ForumThread);
            }
            return;
        }
        k.section(f, "Sections", None);
        let now = now_secs();
        let seen = self.forums.seen.clone();
        let all = match self.account.as_mut() {
            Some(a) => a.forum_threads(None),
            None => Vec::new(),
        };
        let rows: Vec<Row> = sections
            .iter()
            .map(|s| {
                let c = if s.id == 0 { k.l.accent } else { section_color(s.color, &k.l) };
                let mut r = Row::new(s.name.clone()).icon(Icon::Forum, c).chevron();
                let mut parts = vec![format!("{} post{}", s.threads, if s.threads == 1 { "" } else { "s" })];
                if s.id > 0 {
                    parts.push(format!("{} member{}", s.members, if s.members == 1 { "" } else { "s" }));
                }
                if s.latest > 0 {
                    parts.push(format!("active {}", ago(s.latest, now)));
                }
                r = r.sub(parts.join(" \u{b7} "));
                if s.can_moderate && s.id > 0 {
                    r = r.badge("Moderator", k.l.warning);
                } else if s.joined {
                    r = r.badge("Joined", k.l.success);
                }
                r.dot = all.iter().any(|t| t.section == s.id && seen.unread(t) != Unread::None);
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##sections", &rows) {
            if let Some(a) = self.account.as_mut() {
                self.forums.open_section(a, &sections[i]);
            }
            self.open(Page::ForumSection);
        }
    }

    /// A search box at the cursor with the magnifier at its right.
    pub(super) fn search_box(&mut self, f: &mut Frame, id: &str, hint: &str) {
        let k = self.k;
        let (x, y) = f.cursor();
        f.next_width(k.col);
        let tb = if id == "##serversearch" { &mut self.servers.search } else { &mut self.forums.search };
        f.input(id, hint, tb, false);
        if tb.is_empty() {
            f.icon(Icon::Search, x + k.col - 22.0, y + 23.0, 18.0, k.l.faint);
        }
        f.reserve(k.col, space::S);
    }

    /// The open section, or (`--page section`) the first one that has posts.
    fn ensure_section(&mut self) -> bool {
        if self.forums.section.is_some() {
            return true;
        }
        let pick = self.forums.sections.iter().find(|s| s.threads > 0).or(self.forums.sections.first()).cloned();
        match (pick, self.account.as_mut()) {
            (Some(s), Some(a)) => {
                self.forums.open_section(a, &s);
                true
            }
            _ => false,
        }
    }

    /// Posts as cards: the title, the first lines of the text, who and when, replies and votes, Pinned / Locked, and a dot
    /// for what is new. The one tapped.
    fn thread_cards(&mut self, f: &mut Frame, id: &str, list: &[ForumThread], n: usize, show_section: bool) -> Option<ForumThread> {
        let k = self.k;
        let now = now_secs();
        let mut tapped = None;
        let pad = 14.0;
        let inner = k.col - 2.0 * pad;
        for t in list.iter().take(n) {
            let (x, y) = f.cursor();
            let unread = self.forums.seen.unread(t);
            let title = t.title.clone();
            let th = k.para_height(f, &title, text::HEADLINE, inner - if unread != Unread::None { 14.0 } else { 0.0 }).min(46.0);
            let excerpt: String = t.body.split('\n').filter(|l| !l.trim().is_empty() && !l.starts_with('>')).collect::<Vec<_>>().join(" ");
            let excerpt = if excerpt.is_empty() { String::new() } else { clip_lines(f, &excerpt, text::BODY - 1.0, inner, 2) };
            let eh = if excerpt.is_empty() { 0.0 } else { k.para_height(f, &excerpt, text::BODY - 1.0, inner) + 4.0 };
            let badges = t.pinned || t.locked || unread == Unread::NewReplies || (show_section && t.section != 0);
            let bh = if badges { 26.0 } else { 0.0 };
            let h = pad + bh + th + 4.0 + eh + 26.0 + pad;
            let hit = k.hit(f, &format!("{}{}", id, t.id), x, y, k.col, h);
            k.card(f, x, y, k.col, h, hit.held);
            let mut cy = y + pad;
            if badges {
                let mut bx = x + pad;
                if t.pinned {
                    bx += k.badge(f, bx, cy, "Pinned", k.l.accent) + 6.0;
                }
                if t.locked {
                    bx += k.badge(f, bx, cy, "Locked", Rgba::rgb(120, 128, 146)) + 6.0;
                }
                if unread == Unread::NewReplies {
                    bx += k.badge(f, bx, cy, "New replies", k.l.success) + 6.0;
                }
                if show_section && t.section != 0 {
                    if let Some(s) = self.forums.sections.iter().find(|s| s.id == t.section) {
                        k.badge(f, bx, cy, &s.name, section_color(s.color, &k.l));
                    }
                }
                cy += bh;
            }
            let mut tx = x + pad;
            if unread != Unread::None {
                f.fill_circle(tx + 4.0, cy + 11.0, 4.0, k.l.accent);
                tx += 14.0;
            }
            let title_clip = clip_lines(f, &title, text::HEADLINE, inner - (tx - x - pad), 2);
            let lines = style::wrap(&title_clip, inner - (tx - x - pad), |s| f.measure(s, text::HEADLINE).0);
            for (i, line) in lines.iter().enumerate() {
                k.strong(f, tx, cy + i as f32 * 23.0, line, k.l.text, text::HEADLINE);
            }
            cy += th + 4.0;
            if !excerpt.is_empty() {
                k.para_at(f, x + pad, cy, &excerpt, text::BODY - 1.0, k.l.dim, inner, false);
                cy += eh;
            }
            // who and when at the left, replies and the score at the right
            k.avatar(f, x + pad + 9.0, cy + 11.0, 9.0, &t.author);
            let replies = format!("{}", t.replies);
            let score = score_text(t.score);
            let rw = k.width(f, &replies, text::CAPTION + 0.5);
            let sw = k.width(f, &score, text::CAPTION + 0.5);
            let right_w = 18.0 + rw + 14.0 + 16.0 + sw;
            let who = style::fit(&format!("{} \u{b7} {}", t.author, ago(t.when, now)), inner - 26.0 - right_w - 8.0, |s| {
                f.measure(s, text::CAPTION + 0.5).0
            });
            f.draw_text(x + pad + 24.0, cy + 3.0, &who, k.l.dim, text::CAPTION + 0.5);
            let mut rx = x + k.col - pad - right_w;
            f.icon(Icon::Chat, rx + 7.0, cy + 11.0, 14.0, k.l.faint);
            f.draw_text(rx + 18.0, cy + 3.0, &replies, k.l.dim, text::CAPTION + 0.5);
            rx += 18.0 + rw + 14.0;
            let vc = if t.my_vote > 0 {
                k.l.accent
            } else if t.my_vote < 0 {
                k.l.danger
            } else {
                k.l.faint
            };
            f.icon(if t.my_vote < 0 { Icon::ArrowDown } else { Icon::ArrowUp }, rx + 6.0, cy + 11.0, 14.0, vc);
            f.draw_text(rx + 16.0, cy + 3.0, &score, if t.my_vote != 0 { vc } else { k.l.dim }, text::CAPTION + 0.5);
            f.reserve(k.col, h + space::S);
            if hit.pressed {
                tapped = Some(t.clone());
            }
        }
        tapped
    }

    // ---- a section ---------------------------------------------------------------------------------------------------------

    fn section_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_forums() {
            k.skeleton_rows(f, 4);
            return;
        }
        if !self.ensure_section() {
            k.empty(f, "##nosection", Icon::Forum, "No section", "Pick a section in Forums.", None, None);
            return;
        }
        let sec = self.forums.section.clone().unwrap_or_else(|| self.forums.sections[0].clone());
        if !sec.description.is_empty() {
            k.para(f, &sec.description, text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        }
        let mut facts = vec![format!("{} post{}", sec.threads, if sec.threads == 1 { "" } else { "s" })];
        if sec.id > 0 {
            facts.push(format!("{} member{}", sec.members, if sec.members == 1 { "" } else { "s" }));
        }
        if sec.can_moderate {
            facts.push("you moderate it".into());
        }
        k.para(f, &facts.join(" \u{b7} "), text::CAPTION + 0.5, k.l.faint, 0.0);
        f.reserve(k.col, space::S);
        if sec.id > 0 && self.signed_in() && !sec.banned {
            let (label, v, icon) =
                if sec.joined { ("Leave", Variant::Secondary, Icon::Check) } else { ("Join", Variant::Tonal, Icon::Plus) };
            if k.button(f, "##joinsection", label, Some(icon), v) {
                if let Some(a) = self.account.as_mut() {
                    self.forums.join(a, !sec.joined);
                    self.status = std::mem::take(&mut self.forums.message);
                    self.haptic(0);
                }
            }
        }
        if sec.banned {
            k.note(f, Icon::Block, k.l.warning, "You can't post in this section: its moderators stopped you posting here.");
        }
        let m = self.forums.message.clone();
        self.note_if(f, &m);
        if self.forums.threads.is_empty() {
            if k.empty(
                f,
                "##nothreads",
                Icon::Forum,
                "No posts yet",
                "Be the first to post in this section.",
                Some(("Write a post", Icon::Pencil)),
                None,
            ) == Some(0)
            {
                self.forums.start_edit(Writing::New);
                if self.signed_in() {
                    self.open(Page::NewThread);
                } else {
                    self.open(Page::SignIn);
                }
            }
            return;
        }
        self.search_box(f, "##sectionsearch", "Search this section");
        let labels: Vec<(&str, bool)> = ThreadSort::ALL.iter().map(|s| (s.label(), *s == self.forums.sort)).collect();
        if let Some(i) = k.chips(f, "##sort", &labels) {
            self.forums.set_sort(ThreadSort::ALL[i]);
            self.haptic(0);
        }
        let shown: Vec<ForumThread> = self.forums.shown_threads().into_iter().cloned().collect();
        if shown.is_empty() {
            let line = format!("No post here matches \u{201c}{}\u{201d}.", self.forums.search.text().trim());
            if k.empty(f, "##nothreadmatch", Icon::Search, "No matches", &line, None, Some("Clear the search")) == Some(1) {
                self.forums.search.clear();
            }
            return;
        }
        let n = self.forums.shown.min(shown.len());
        if let Some(t) = self.thread_cards(f, "##thread", &shown, n, false) {
            self.forums.open_thread(&t);
            self.open(Page::ForumThread);
        }
        if shown.len() > n {
            let more = format!("Show more ({} more)", shown.len() - n);
            if k.button(f, "##moreposts", &more, None, Variant::Secondary) {
                self.forums.shown += PAGE;
            }
        }
    }

    // ---- a post and its replies --------------------------------------------------------------------------------------------

    /// Up, the score and down, from (x, y) across 40 points: which arrow was tapped (true = up).
    fn vote_column(&self, f: &mut Frame, id: &str, x: f32, y: f32, score: i64, mine: i32) -> Option<bool> {
        let k = self.k;
        let up = k.hit(f, &format!("{}u", id), x, y, 40.0, 34.0);
        let down = k.hit(f, &format!("{}d", id), x, y + 52.0, 40.0, 34.0);
        let upc = if mine > 0 {
            k.l.accent
        } else if up.held {
            k.l.text
        } else {
            k.l.dim
        };
        let dnc = if mine < 0 {
            k.l.danger
        } else if down.held {
            k.l.text
        } else {
            k.l.dim
        };
        if mine > 0 {
            f.fill_circle(x + 20.0, y + 17.0, 15.0, k.l.accent.alpha(0.16));
        }
        if mine < 0 {
            f.fill_circle(x + 20.0, y + 69.0, 15.0, k.l.danger.alpha(0.16));
        }
        f.icon(Icon::ArrowUp, x + 20.0, y + 17.0, 18.0, upc);
        let s = score_text(score);
        let sw = k.width(f, &s, text::BODY);
        let sc = if mine > 0 {
            k.l.accent
        } else if mine < 0 {
            k.l.danger
        } else {
            k.l.text
        };
        k.strong(f, x + 20.0 - sw * 0.5, y + 34.0, &s, sc, text::BODY);
        f.icon(Icon::ArrowDown, x + 20.0, y + 69.0, 18.0, dnc);
        if up.pressed {
            Some(true)
        } else if down.pressed {
            Some(false)
        } else {
            None
        }
    }

    fn thread_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.forums.thread.is_none() {
            // no post chosen (`--page post`): the first post of the open section
            if !self.load_forums() {
                k.skeleton_rows(f, 4);
                return;
            }
            self.ensure_section();
            match self.forums.threads.first().cloned() {
                Some(t) => self.forums.open_thread(&t),
                None => {
                    k.empty(f, "##nothread", Icon::Forum, "No post", "Pick a post in a section.", None, None);
                    return;
                }
            }
        }
        if !self.forums.posts_fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 4);
                return;
            }
            if let Some(a) = self.account.as_mut() {
                self.forums.load_posts(a);
            }
        }
        let Some(t) = self.forums.thread.clone() else { return };
        let now = now_secs();
        // the post: votes at the left; its title, who and when, badges and its text
        let (x, y) = f.cursor();
        let tx = x + 48.0;
        let tw = k.col - 48.0;
        let mut cy = y;
        if t.pinned || t.locked {
            let mut bx = tx;
            if t.pinned {
                bx += k.badge(f, bx, cy, "Pinned", k.l.accent) + 6.0;
            }
            if t.locked {
                k.badge(f, bx, cy, "Locked", Rgba::rgb(120, 128, 146));
            }
            cy += 28.0;
        }
        let th = k.para_at(f, tx, cy, &t.title, text::TITLE, k.l.text, tw, false);
        cy += th + space::XS;
        let author_hit = k.hit(f, "##threadauthor", tx, cy - 2.0, tw * 0.7, 26.0);
        k.avatar(f, tx + 10.0, cy + 10.0, 10.0, &t.author);
        k.strong(f, tx + 26.0, cy + 2.0, &t.author, if author_hit.held { k.l.accent_pressed } else { k.l.accent }, text::CAPTION + 1.0);
        let aw = k.width(f, &t.author, text::CAPTION + 1.0);
        let mut when = format!(" \u{b7} {}", ago(t.when, now));
        if t.edited {
            when += " \u{b7} edited";
        }
        f.draw_text(tx + 26.0 + aw, cy + 2.0, &when, k.l.dim, text::CAPTION + 1.0);
        cy += 28.0;
        let link = if t.body.is_empty() { None } else { self.rich_text(f, "##tb", tx, cy, &t.body, tw, k.l.text, &mut cy) };
        let vote = self.vote_column(f, "##tvote", x, y, t.score, t.my_vote);
        let total = (cy - y).max(90.0);
        f.reserve(k.col, total + space::S);
        if author_hit.pressed && !t.mine {
            self.open_player(&t.author_id, &t.author);
            return;
        }
        if let Some(url) = link {
            self.open_link(f, &url);
        }
        if let Some(up) = vote {
            self.cast_vote(0, up);
        }
        let m = self.forums.message.clone();
        if !m.is_empty() {
            f.reserve(k.col, space::S);
            self.note_if(f, &m);
        }
        let posts = self.forums.posts.clone();
        k.section(f, &format!("{} repl{}", posts.len(), if posts.len() == 1 { "y" } else { "ies" }), None);
        for p in &posts {
            self.reply_card(f, p, &t, now);
        }
        f.reserve(k.col, space::S);
        self.reply_box(f, &t);
    }

    fn cast_vote(&mut self, post: i64, up: bool) {
        if !self.signed_in() {
            self.open(Page::SignIn);
            return;
        }
        if let Some(a) = self.account.as_mut() {
            if !self.forums.vote(a, post, up) {
                self.status = std::mem::take(&mut self.forums.message);
            }
        }
        self.haptic(0);
    }

    /// A tapped link: the system's browser on a phone; copied where nothing can open it.
    fn open_link(&mut self, f: &mut Frame, url: &str) {
        self.status = if f.open_url(url) {
            String::new()
        } else {
            f.copy_text(url);
            "Link copied.".into()
        };
    }

    fn reply_card(&mut self, f: &mut Frame, p: &ForumPost, t: &ForumThread, now: i64) {
        let k = self.k;
        let (x, y) = f.cursor();
        let pad = 14.0;
        let inner = k.col - 2.0 * pad;
        // measure first: the text's height with its quotes
        let body_h = self.rich_height(f, &p.body, inner);
        let h = pad + 24.0 + body_h + 8.0 + 30.0 + pad - 6.0;
        k.card(f, x, y, k.col, h, false);
        let author_hit = k.hit(f, &format!("##pa{}", p.id), x + pad, y + pad - 4.0, inner * 0.6, 26.0);
        k.avatar(f, x + pad + 9.0, y + pad + 9.0, 9.0, &p.author);
        let ac = if p.author == t.author { k.l.accent } else { k.l.text };
        k.strong(f, x + pad + 24.0, y + pad + 1.0, &p.author, if author_hit.held { k.l.accent_pressed } else { ac }, text::CAPTION + 0.5);
        let mut when = ago(p.when, now);
        if p.edited {
            when += " \u{b7} edited";
        }
        let ww = k.width(f, &when, text::CAPTION);
        f.draw_text(x + k.col - pad - ww, y + pad + 1.0, &when, k.l.faint, text::CAPTION);
        let mut cy = y + pad + 24.0;
        let link = self.rich_text(f, &format!("##pb{}", p.id), x + pad, cy, &p.body, inner, k.l.text, &mut cy);
        // the bar under it: votes, Reply, more
        let by = y + h - pad - 26.0;
        let up = k.hit(f, &format!("##pu{}", p.id), x + pad - 6.0, by - 4.0, 34.0, 34.0);
        let vc = |v: i32, on: bool| {
            if on {
                if v > 0 {
                    k.l.accent
                } else {
                    k.l.danger
                }
            } else {
                k.l.dim
            }
        };
        f.icon(Icon::ArrowUp, x + pad + 11.0, by + 13.0, 16.0, vc(1, p.my_vote > 0));
        let s = score_text(p.score);
        let sw = k.width(f, &s, text::CAPTION + 0.5);
        f.draw_text(x + pad + 30.0, by + 5.0, &s, if p.my_vote != 0 { vc(p.my_vote, true) } else { k.l.dim }, text::CAPTION + 0.5);
        let dx = x + pad + 36.0 + sw;
        let down = k.hit(f, &format!("##pd{}", p.id), dx - 4.0, by - 4.0, 34.0, 34.0);
        f.icon(Icon::ArrowDown, dx + 12.0, by + 13.0, 16.0, vc(-1, p.my_vote < 0));
        let can_reply = !t.locked && self.signed_in();
        let rx = dx + 44.0;
        let reply = if can_reply {
            let hh = k.hit(f, &format!("##pr{}", p.id), rx - 6.0, by - 4.0, 70.0, 34.0);
            f.icon(Icon::Chat, rx + 7.0, by + 13.0, 15.0, if hh.held { k.l.accent_pressed } else { k.l.accent });
            f.draw_text(rx + 20.0, by + 5.0, "Reply", if hh.held { k.l.accent_pressed } else { k.l.accent }, text::CAPTION + 0.5);
            hh.pressed
        } else {
            false
        };
        let more = k.icon_button(f, &format!("##pm{}", p.id), x + k.col - pad - 14.0, by + 13.0, 36.0, Icon::More, k.l.dim, None, true);
        f.reserve(k.col, h + space::S);
        if up.pressed {
            self.cast_vote(p.id, true);
        } else if down.pressed {
            self.cast_vote(p.id, false);
        }
        if reply {
            self.forums.quoting = Some(quote_line(&p.author, &p.body));
            if self.forums.reply.is_empty() {
                self.forums.reply.set(&format!("@{} ", p.author));
            }
        }
        if author_hit.pressed && !p.mine {
            self.open_player(&p.author_id, &p.author);
        }
        if let Some(url) = link {
            self.open_link(f, &url);
        }
        if more {
            let mut acts = Vec::new();
            if p.mine {
                acts.push(Act::Forum(ForumAct::Edit(p.id)));
            }
            if p.can_remove {
                acts.push(Act::Forum(ForumAct::Remove(p.id)));
            }
            if !p.mine {
                acts.push(Act::Forum(ForumAct::Profile(p.author_id.clone(), p.author.clone())));
                let target =
                    ReportTarget { kind: ReportKind::ForumPost, id: p.id.to_string(), what: format!("{}\u{2019}s reply", p.author) };
                acts.extend(self.acts_for(target, &p.author_id, &p.author));
            }
            let about = format!("{}: \u{201c}{}\u{201d}", p.author, style::fit(&p.body, k.col - 80.0, |s| f.measure(s, text::BODY).0));
            self.open_actions(&about, acts);
        }
    }

    fn reply_box(&mut self, f: &mut Frame, t: &ForumThread) {
        let k = self.k;
        let banned = self.forums.section.as_ref().is_some_and(|s| s.banned);
        if !self.signed_in() {
            if k.button(f, "##replysignin", "Sign in to reply", Some(Icon::Person), Variant::Secondary) {
                self.open(Page::SignIn);
            }
        } else if t.locked {
            k.note(f, Icon::Lock, k.l.info, "This post is locked: its section's moderators closed it to new replies.");
        } else if banned {
            k.note(f, Icon::Block, k.l.warning, "You can't reply in this section.");
        } else {
            k.label(f, "Your reply");
            if let Some(q) = self.forums.quoting.clone() {
                let (x, y) = f.cursor();
                let qh = k.para_height(f, &q[2..], text::CAPTION + 0.5, k.col - 60.0).min(40.0);
                f.fill_rect(x, y, k.col, qh + 16.0, k.l.fill, radius::MEDIUM);
                f.fill_rect(x + 8.0, y + 8.0, 3.0, qh, k.l.accent, 1.5);
                let q = clip_lines(f, &q[2..], text::CAPTION + 0.5, k.col - 60.0, 2);
                k.para_at(f, x + 20.0, y + 8.0, &q, text::CAPTION + 0.5, k.l.dim, k.col - 60.0, false);
                if k.icon_button(f, "##noquote", x + k.col - 20.0, y + 8.0 + qh * 0.5, 36.0, Icon::Close, k.l.dim, None, true) {
                    self.forums.quoting = None;
                }
                f.reserve(k.col, qh + 16.0 + space::XS);
            }
            f.next_width(k.col);
            f.input("##reply", "Write a reply (@name to mention someone)", &mut self.forums.reply, false);
            f.reserve(k.col, space::S);
            let ready = !self.forums.reply.text().trim().is_empty();
            if k.button_ex(f, "##sendreply", "Reply", Some(Icon::ArrowUp), Variant::Primary, ready) {
                if let Some(a) = self.account.as_mut() {
                    let ok = self.forums.send_reply(a);
                    self.status = std::mem::take(&mut self.forums.message);
                    if ok {
                        self.forums.fresh = false; // the section's reply counts
                        self.forums.posts_fresh = true;
                        self.haptic(1);
                    }
                }
            }
        }
    }

    /// The height [`App::rich_text`] takes for `body` in `w`.
    fn rich_height(&self, f: &Frame, body: &str, w: f32) -> f32 {
        let k = self.k;
        let lh = (text::BODY * 1.36).round();
        let mut h = 0.0;
        for (quote, p) in paragraphs(body) {
            let ww = if quote { w - 14.0 } else { w };
            let size = if quote { text::BODY - 1.0 } else { text::BODY };
            let n = style::wrap(&p, ww, |s| f.measure(s, size).0).len().max(1) as f32;
            h += n * if quote { (size * 1.36).round() } else { lh } + if quote { 4.0 } else { 0.0 };
        }
        let _ = k;
        h
    }

    /// A post's text at (x, y) `w` wide: quotes ("> ...") dim with a bar, @mentions and links in the accent colour, links
    /// tappable (the one tapped is returned). `cy` ends under it.
    #[allow(clippy::too_many_arguments)]
    fn rich_text(&self, f: &mut Frame, id: &str, x: f32, y: f32, body: &str, w: f32, c: Rgba, cy: &mut f32) -> Option<String> {
        let k = self.k;
        let mut ty = y;
        let mut tapped = None;
        let mut n = 0;
        for (quote, p) in paragraphs(body) {
            let (px, ww, size, col) = if quote { (x + 14.0, w - 14.0, text::BODY - 1.0, k.l.dim) } else { (x, w, text::BODY, c) };
            let lh = (size * 1.36).round();
            let lines = style::wrap(&p, ww, |s| f.measure(s, size).0);
            let top = ty;
            for line in &lines {
                let mut lx = px;
                let space_w = f.measure(" ", size).0.max(size * 0.28);
                for word in line.split(' ') {
                    if word.is_empty() {
                        lx += space_w;
                        continue;
                    }
                    let ww2 = f.measure(word, size).0;
                    match word_kind(word) {
                        Word::Plain => f.draw_text(lx, ty, word, col, size),
                        Word::Mention => k.strong(f, lx, ty, word, k.l.accent, size),
                        Word::Link => {
                            n += 1;
                            let hit = k.hit(f, &format!("{}l{}", id, n), lx, ty - 2.0, ww2, lh + 2.0);
                            let lc = if hit.held { k.l.accent_pressed } else { k.l.accent };
                            f.draw_text(lx, ty, word, lc, size);
                            f.line(lx, ty + size + 2.0, lx + ww2, ty + size + 2.0, lc, 1.0);
                            if hit.pressed {
                                tapped = Some(link_of(word).to_string());
                            }
                        }
                    }
                    lx += ww2 + space_w;
                }
                ty += lh;
            }
            if lines.is_empty() {
                ty += lh;
            }
            if quote {
                f.fill_rect(x + 2.0, top + 1.0, 3.0, ty - top - 2.0, k.l.accent.alpha(0.6), 1.5);
                ty += 4.0;
            }
        }
        *cy = ty;
        tapped
    }

    // ---- writing and editing -----------------------------------------------------------------------------------------------

    fn new_thread_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_forums() {
            k.skeleton_rows(f, 2);
            return;
        }
        if !self.ensure_section() {
            return;
        }
        let writing = self.forums.writing.clone();
        let name = self.forums.section.as_ref().map(|s| s.name.clone()).unwrap_or_default();
        let lead = match writing {
            Writing::New => format!("A new post in {}. Others can reply, vote and mention you with @{}.", name, self.my_name()),
            Writing::Thread(_) => "Change your post. It will say \u{201c}edited\u{201d}.".into(),
            Writing::Reply(_) => "Change your reply. It will say \u{201c}edited\u{201d}.".into(),
        };
        k.para(f, &lead, text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        if !matches!(writing, Writing::Reply(_)) {
            k.label(f, "Title");
            f.next_width(k.col);
            f.input("##newtitle", "What is it about?", &mut self.forums.new_title, false);
            f.reserve(k.col, space::M);
        }
        k.label(f, if matches!(writing, Writing::Reply(_)) { "Text" } else { "Text (you can leave it empty)" });
        f.next_width(k.col);
        f.input("##newbody", "Say more; links and @names work", &mut self.forums.new_body, false);
        f.reserve(k.col, space::L);
        let ready = match writing {
            Writing::Reply(_) => !self.forums.new_body.text().trim().is_empty(),
            _ => !self.forums.new_title.text().trim().is_empty(),
        };
        let label = if writing == Writing::New { "Post" } else { "Save" };
        if k.button_ex(
            f,
            "##postthread",
            label,
            Some(if writing == Writing::New { Icon::ArrowUp } else { Icon::Check }),
            Variant::Primary,
            ready,
        ) {
            if let Some(a) = self.account.as_mut() {
                let ok = self.forums.post_thread(a);
                self.status = std::mem::take(&mut self.forums.message);
                if ok {
                    self.back();
                    self.haptic(1);
                }
            }
        }
    }

    fn my_name(&self) -> String {
        self.account.as_ref().map(|a| a.username()).unwrap_or_default()
    }

    // ---- a player's profile ------------------------------------------------------------------------------------------------

    fn player_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.forums.player_fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 3);
                return;
            }
            if let Some(a) = self.account.as_mut() {
                self.forums.load_player(a);
            }
        }
        let Some(p) = self.forums.player.clone() else {
            let m = if self.forums.message.is_empty() {
                "Pick a name in a post to see their profile.".to_string()
            } else {
                self.forums.message.clone()
            };
            if k.empty(f, "##noplayer", Icon::Person, "No profile", &m, Some(("Look again", Icon::Refresh)), None) == Some(0) {
                self.forums.player_fresh = false;
            }
            return;
        };
        let now = now_secs();
        let (x, y) = f.cursor();
        let h = 132.0;
        k.card(f, x, y, k.col, h, false);
        k.avatar(f, x + 52.0, y + 52.0, 34.0, &p.display_name);
        if p.online {
            f.fill_circle(x + 78.0, y + 78.0, 9.0, k.l.card);
            f.fill_circle(x + 78.0, y + 78.0, 6.5, k.l.success);
        }
        let tx = x + 102.0;
        let tw = k.col - 116.0;
        k.strong(f, tx, y + 24.0, &style::fit(&p.display_name, tw, |s| f.measure(s, text::TITLE).0), k.l.text, text::TITLE);
        if p.verified {
            let w = k.width(f, &p.display_name, text::TITLE).min(tw);
            f.icon(Icon::Check, tx + w + 14.0, y + 37.0, 16.0, k.l.accent);
        }
        f.draw_text(tx, y + 56.0, &format!("@{}", p.username), k.l.dim, text::BODY);
        let state = if p.online {
            if p.playing.is_empty() {
                "Online".to_string()
            } else {
                format!("Playing {}", p.playing)
            }
        } else if p.last_seen > 0 {
            format!("Last seen {}", ago(p.last_seen, now))
        } else {
            "Offline".into()
        };
        f.draw_text(
            tx,
            y + 80.0,
            &style::fit(&state, tw, |s| f.measure(s, text::CAPTION + 0.5).0),
            if p.online { k.l.success } else { k.l.faint },
            text::CAPTION + 0.5,
        );
        let mut facts = Vec::new();
        if p.member_since > 0 {
            facts.push(format!("Joined {}", ago(p.member_since, now)));
        }
        if p.friends >= 0 {
            facts.push(format!("{} friend{}", p.friends, if p.friends == 1 { "" } else { "s" }));
        }
        f.draw_text(tx, y + 102.0, &facts.join(" \u{b7} "), k.l.faint, text::CAPTION + 0.5);
        f.reserve(k.col, h + space::M);
        if !p.status.is_empty() {
            k.note(f, Icon::Info, k.l.info, &p.status);
        }
        if !p.bio.is_empty() {
            k.section(f, "About", None);
            k.para(f, &p.bio, text::BODY, k.l.text, 0.0);
            f.reserve(k.col, space::M);
        }
        if p.is_me {
            k.note(f, Icon::Person, k.l.info, "This is you. Change your profile in Profile > Edit profile.");
            return;
        }
        let friend = match p.friend {
            FriendState::Stranger => ("Add friend", Icon::Plus, Variant::Primary, true),
            FriendState::RequestSent => ("Request sent", Icon::Check, Variant::Secondary, false),
            FriendState::RequestGot => ("Accept friend request", Icon::Check, Variant::Primary, true),
            FriendState::Friend => ("Friends", Icon::Friends, Variant::Secondary, false),
        };
        if k.button_ex(f, "##pfriend", friend.0, Some(friend.1), friend.2, friend.3) {
            if let Some(a) = self.account.as_mut() {
                let r = if p.friend == FriendState::RequestGot { a.accept_friend(p.friend_row) } else { a.request_friend(&p.username) };
                self.status = match r {
                    Ok(()) => {
                        let m = a.message();
                        if m.is_empty() {
                            "Friend request sent.".into()
                        } else {
                            m
                        }
                    }
                    Err(e) => e.message,
                };
                self.forums.player_fresh = false;
                self.social.fresh = false;
                self.haptic(1);
            }
        }
        if k.button(f, "##pmessage", "Message", Some(Icon::Chat), Variant::Secondary) {
            self.message_player(&p.id, &p.display_name);
        }
        let target = ReportTarget { kind: ReportKind::Player, id: p.id.clone(), what: p.display_name.clone() };
        if k.button(f, "##pmore", "Report or block", Some(Icon::Flag), Variant::Plain) {
            let acts = vec![Act::Report(target), Act::Block { id: p.id.clone(), name: p.username.clone(), shown: p.display_name.clone() }];
            self.open_actions(&p.display_name.clone(), acts);
        }
    }

    /// The Options sheet's rows for a post (its icon and colours).
    pub(super) fn forum_act_row(&self, a: &ForumAct) -> Row {
        let k = self.k;
        let r = Row::new(a.label()).icon(a.icon(), if a.destructive() { k.l.danger } else { k.l.info });
        if a.destructive() {
            r.tint(k.l.danger)
        } else {
            r
        }
    }

    /// Message a player (a forum author): their direct chat, read when the page opens.
    fn message_player(&mut self, id: &str, name: &str) {
        let chat = crate::Chat {
            key: format!("d:{}", id),
            title: name.to_string(),
            line: String::new(),
            peer: id.to_string(),
            when: 0,
            unread: 0,
            group: false,
            members: 0,
            online: false,
        };
        self.chats.choose(&chat);
        self.open(Page::Chat);
    }
}

/// `s` cut to at most `lines` wrapped lines at `size` in `w` (the last one ends with an ellipsis when cut).
fn clip_lines(f: &Frame, s: &str, size: f32, w: f32, lines: usize) -> String {
    let wrapped = style::wrap(s, w, |t| f.measure(t, size).0);
    if wrapped.len() <= lines {
        return s.to_string();
    }
    let mut out: Vec<String> = wrapped[..lines].to_vec();
    let last = out.pop().unwrap_or_default();
    out.push(style::fit(&format!("{} \u{2026}\u{2026}", last), w, |t| f.measure(t, size).0));
    out.join(" ")
}

#[cfg(test)]
mod tests {
    use super::*;

    fn t(id: i64, when: i64, score: i64, replies: i32, latest: i64, pinned: bool) -> ForumThread {
        ForumThread { id, when, score, replies, latest, pinned, title: format!("post {}", id), ..Default::default() }
    }

    #[test]
    fn sorting_keeps_pinned_on_top() {
        let mut v = vec![t(1, 100, 5, 0, 0, false), t(2, 300, 1, 9, 310, false), t(3, 50, 0, 1, 900, true), t(4, 200, 9, 2, 250, false)];
        let ids = |v: &[ForumThread]| v.iter().map(|x| x.id).collect::<Vec<_>>();
        sort_threads(&mut v, ThreadSort::New);
        assert_eq!(ids(&v), [3, 2, 4, 1]);
        sort_threads(&mut v, ThreadSort::Top);
        assert_eq!(ids(&v), [3, 4, 1, 2]);
        sort_threads(&mut v, ThreadSort::Replies);
        assert_eq!(ids(&v), [3, 2, 4, 1]);
        sort_threads(&mut v, ThreadSort::Active);
        assert_eq!(ids(&v), [3, 2, 4, 1]);
        v[3].latest = 5000; // a new reply on the oldest post moves it up in Active
        sort_threads(&mut v, ThreadSort::Active);
        assert_eq!(ids(&v), [3, 1, 2, 4]);
    }

    #[test]
    fn search_needs_every_word() {
        let mut x = t(1, 1, 0, 0, 0, false);
        x.title = "Desert map for Star Arena".into();
        x.body = "Feedback welcome".into();
        x.author = "sam".into();
        assert!(thread_matches(&x, "") && thread_matches(&x, "DESERT sam") && thread_matches(&x, "feedback"));
        assert!(!thread_matches(&x, "desert snow"));
    }

    #[test]
    fn unread_marks() {
        let mut s = Seen { since: 1000, ..Default::default() };
        let old = t(1, 500, 0, 0, 0, false);
        let new = t(2, 1500, 0, 0, 0, false);
        let mut mine = t(3, 1600, 0, 0, 0, false);
        mine.mine = true;
        assert_eq!((s.unread(&old), s.unread(&new), s.unread(&mine)), (Unread::None, Unread::New, Unread::None));
        s.read(&new);
        assert_eq!(s.unread(&new), Unread::None);
        let replied = t(2, 1500, 0, 1, 1800, false);
        assert_eq!(s.unread(&replied), Unread::NewReplies);
        s.read(&replied);
        assert_eq!(s.unread(&replied), Unread::None);
        // kept in launcher.cfg and read back
        let back = Seen::parse(&s.format());
        assert_eq!(back, s);
        assert_eq!(Seen::parse("garbage"), Seen::default());
        assert_eq!(Seen::parse("77;1:2,x:y,3:4").threads.len(), 2);
    }

    #[test]
    fn words_mentions_links_and_quotes() {
        assert_eq!(word_kind("@sam,"), Word::Mention);
        assert_eq!(word_kind("@"), Word::Plain);
        assert_eq!(word_kind("me@home"), Word::Plain);
        assert_eq!(word_kind("https://example.com/a"), Word::Link);
        assert_eq!(word_kind("HTTP://x.org"), Word::Link);
        assert_eq!(word_kind("www.example.com"), Word::Plain);
        assert_eq!(link_of("https://example.com/map)."), "https://example.com/map");
        assert_eq!(paragraphs("> sam: hi\nthanks"), [(true, "sam: hi".to_string()), (false, "thanks".to_string())]);
        assert_eq!(quote_line("sam", "> old quote\nBake the lights\nmore"), "> sam: Bake the lights");
        assert!(quote_line("sam", &"x".repeat(200)).ends_with('\u{2026}'));
        assert_eq!((score_text(-3), score_text(1260)), ("-3".to_string(), "1.3k".to_string()));
    }

    #[test]
    fn act_words() {
        assert_eq!(ForumAct::Edit(0).label(), "Edit your post");
        assert_eq!(ForumAct::Remove(4).label(), "Remove this reply");
        assert_eq!(ForumAct::Lock(true).label(), "Lock (no new replies)");
        assert!(ForumAct::Remove(0).destructive() && !ForumAct::Pin(true).destructive());
    }
}
