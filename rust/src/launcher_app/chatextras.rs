//! Messages' later features, the state and the sheets: "typing..." and the receipt in the conversation list, playing a voice
//! message, messages scheduled for later (kept on this device), the sticker grid, the menu of a conversation row, and the
//! @mention bar over the box. The rules are pure and tested in chatkinds.rs; this file is the part that talks to the account
//! (through the worker where a request waits for the server) and draws. Our own layout; no code from anywhere else.

use super::chatkinds::{self, Scheduled, Sticker};
use super::chatlive::StatusAsk;
use super::chrome::Sheet;
use super::forms::Chats;
use super::kit::{Row, Variant};
use super::style::{radius, space, text};
use super::App;
use crate::{voice, Account, Chat, ChatMark, Frame, Icon, Receipt};
use std::path::{Path, PathBuf};

/// How often the list asks who is typing and how far my last messages got (seconds), and how many conversations it asks about.
pub const STATUS_SECS: f64 = 5.0;
pub const STATUS_MAX: usize = 8;
/// The room the strip of @mention names takes over the box, and the line saying messages wait for their time.
pub const MENTION_H: f32 = 40.0;
pub const SCHED_H: f32 = 34.0;

impl Chats {
    // ---- the list's typing and receipts -------------------------------------------------------------------------------------

    /// Every [`STATUS_SECS`] while the list is shown: ask (through the worker) about the first few direct chats. The answers
    /// come back through `take_answer` on a later frame.
    pub fn poll_status(&mut self, account: &mut Account, now: f64) {
        self.take_answer();
        // (a time of 0 means not asked yet: the first ask is at once)
        if self.live.status_wait || (self.live.status_at != 0.0 && now - self.live.status_at < STATUS_SECS) {
            return;
        }
        let worker = self.worker_ready(account);
        self.live.status_at = now.max(f64::MIN_POSITIVE);
        let asks: Vec<StatusAsk> = chatkinds::ordered(&self.list, |c| !c.archived && !c.group && !c.peer.is_empty())
            .into_iter()
            .take(STATUS_MAX)
            .map(|c| {
                let last = account.chat_last(&c.key).filter(|l| l.2).map(|l| (l.0, l.1));
                StatusAsk { key: c.key, peer: c.peer, last }
            })
            .collect();
        if asks.is_empty() {
            return;
        }
        if !worker {
            // no worker (a test, the browser): asked here, like every look at the server then
            self.live.status = asks.into_iter().filter_map(|a| account.chat_status(&a.peer, a.last).map(|(t, r)| (a.key, t, r))).collect();
            return;
        }
        self.live.status_wait = self.live.worker.as_mut().is_some_and(|w| w.status(asks));
    }
    /// Typing now, and how far my newest message got, for a direct chat in the list (what the last look found).
    pub fn status_of(&self, key: &str) -> (bool, Receipt) {
        self.live.status.iter().find(|s| s.0 == key).map(|s| (s.1, s.2)).unwrap_or((false, Receipt::None))
    }

    // ---- voice messages -----------------------------------------------------------------------------------------------------

    pub fn voice_path(&self, url: &str) -> Option<&str> {
        self.live.voice_files.iter().find(|v| v.0 == url).map(|v| v.1.as_str())
    }
    /// The worker brought a voice message's sound (or could not): remember it and, when it was asked for, play it.
    pub(super) fn voice_arrived(&mut self, url: String, path: Result<String, String>) {
        if self.live.voice_wait.as_deref() == Some(url.as_str()) {
            self.live.voice_wait = None;
        }
        match path {
            Ok(p) => {
                self.live.voice_files.push((url, p.clone()));
                self.live.voice_error = voice::play(&p).err().map(|e| e.message);
            }
            Err(why) => self.live.voice_error = Some(why),
        }
    }
    /// A tap on a voice message: fetch it the first time (then it plays), later play, pause or play again from the start.
    pub fn voice_tap(&mut self, account: &mut Account, url: &str) {
        self.live.voice_error = None;
        if let Some(path) = self.voice_path(url).map(str::to_string) {
            match voice::state(&path) {
                voice::State::Playing(_) => voice::pause(true),
                voice::State::Paused(_) => voice::pause(false),
                voice::State::Idle => self.live.voice_error = voice::play(&path).err().map(|e| e.message),
            }
            return;
        }
        if self.live.voice_wait.is_some() {
            return;
        }
        self.live.voice_wait = Some(url.to_string());
        if self.worker_ready(account) && self.live.worker.as_mut().is_some_and(|w| w.voice(url)) {
            return;
        }
        // no worker: fetched here (a short wait for a short clip)
        let got = account.voice_fetch(url).map_err(|e| e.message);
        self.voice_arrived(url.to_string(), got);
    }

    // ---- sending a sticker, and what is read about the people ------------------------------------------------------------------

    /// Send `body` to the open conversation (a sticker): true when it went.
    pub fn send_body(&mut self, account: &mut Account, body: &str) -> bool {
        let to = self.reply.as_ref().map(|m| m.id).unwrap_or(0);
        match account.send_reply(&self.open.key, body, to) {
            Ok(()) => {
                self.reply = None;
                self.message.clear();
                self.messages = account.chat_messages();
                self.fresh = false;
                self.live.stale = false;
                self.to_end = 3;
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
    /// The names a mention can pick in the open conversation: the group's people (read once for the group), or the other person.
    pub fn mention_names(&mut self, account: &mut Account) -> Vec<String> {
        if self.open.key.is_empty() {
            return Vec::new();
        }
        if !self.open.group {
            return vec![self.open.title.clone()];
        }
        if self.members_for != self.open.key {
            self.members_for = self.open.key.clone();
            self.load_members(account);
        }
        self.members.iter().map(|m| m.name.clone()).collect()
    }

    // ---- messages for later -------------------------------------------------------------------------------------------------

    fn sched_file(dir: &Path, user: &str) -> PathBuf {
        let safe: String = user.chars().map(|c| if c.is_alphanumeric() || c == '_' || c == '-' { c } else { '_' }).collect();
        dir.join(format!("chat_scheduled_{}.cfg", safe))
    }
    /// Read this account's scheduled messages once (and again after another person signs in).
    pub fn load_scheduled(&mut self, dir: &Path, user: &str) {
        if self.sched_user == user {
            return;
        }
        self.sched_user = user.to_string();
        self.scheduled = std::fs::read_to_string(Self::sched_file(dir, user)).map(|t| chatkinds::scheduled_from_text(&t)).unwrap_or_default();
    }
    fn save_scheduled(&self, dir: &Path, user: &str) {
        let _ = std::fs::write(Self::sched_file(dir, user), chatkinds::scheduled_to_text(&self.scheduled));
    }
    /// Keep `body` for `key` to be sent at `at` (unix seconds).
    pub fn schedule_message(&mut self, dir: &Path, user: &str, chat: &Chat, body: &str, at: i64) {
        self.load_scheduled(dir, user);
        chatkinds::schedule(&mut self.scheduled, &chat.key, &chat.title, body, at);
        self.save_scheduled(dir, user);
    }
    pub fn cancel_scheduled(&mut self, dir: &Path, user: &str, id: i64) {
        self.scheduled.retain(|m| m.id != id);
        self.save_scheduled(dir, user);
    }
    /// The waiting messages of the open conversation.
    pub fn scheduled_here(&self) -> Vec<Scheduled> {
        self.scheduled.iter().filter(|m| m.key == self.open.key).cloned().collect()
    }
    /// Send what is due (once a second at most). A message that cannot go yet (no connection) stays and is tried again.
    pub fn send_due(&mut self, account: &mut Account, dir: &Path, user: &str, now: i64) -> Vec<String> {
        self.load_scheduled(dir, user);
        if self.scheduled.is_empty() || now == self.sched_checked {
            return Vec::new();
        }
        self.sched_checked = now;
        let mut sent = Vec::new();
        let due = chatkinds::take_due(&mut self.scheduled, now);
        for m in due {
            if account.send(&m.key, &m.body).is_ok() {
                sent.push(format!("Sent your scheduled message to {}", m.name));
                self.fresh = false;
            } else {
                self.scheduled.push(m); // not sent: tried again
            }
        }
        if !sent.is_empty() || !self.scheduled.is_empty() {
            self.scheduled.sort_by_key(|m| (m.at, m.id));
        }
        if !sent.is_empty() {
            self.save_scheduled(dir, user);
        }
        sent
    }
}

fn unix_now() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

impl App {
    /// The seconds the clock is east of UTC on this device.
    fn utc_offset(&self) -> i64 {
        crate::utc_offset_seconds()
    }
    /// Once a frame: send the messages whose time has come (the app has to be open then; the list says so).
    pub(super) fn pump_scheduled(&mut self) {
        let Some(a) = self.account.as_mut() else { return };
        if !a.signed_in() {
            return;
        }
        let (dir, user) = (self.launcher.data_dir(), a.username());
        let sent = self.chats.send_due(a, &dir, &user, unix_now());
        if let Some(words) = sent.into_iter().next() {
            self.status = words;
        }
    }

    // ---- the strip over the box: waiting messages and @mention names --------------------------------------------------------

    /// The names the box's last word (a "@...") can be finished with, for the strip over the box.
    pub(super) fn mention_choices(&self) -> Vec<String> {
        let t = self.chats.compose.text();
        let Some((_, q)) = chatkinds::mention_query(&t) else { return Vec::new() };
        let names = self.chats.mention_cache.clone();
        chatkinds::mention_suggestions(&q, &names, "", 5)
    }
    /// How much room the strips over the box take.
    pub(super) fn strips_height(&self) -> f32 {
        let mut h = 0.0;
        if !self.chats.scheduled_here().is_empty() {
            h += SCHED_H;
        }
        if !self.mention_choices().is_empty() {
            h += MENTION_H;
        }
        h
    }
    /// Draw the strips over the box at (x, y) and return the room they took.
    pub(super) fn draw_strips(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) -> f32 {
        let k = self.k;
        let mut y = y;
        let here = self.chats.scheduled_here();
        if !here.is_empty() {
            let line = if here.len() == 1 {
                format!("1 message to send {}", chatkinds::when_words(here[0].at, unix_now(), self.utc_offset()))
            } else {
                format!("{} messages to send later \u{b7} next {}", here.len(), chatkinds::when_words(here[0].at, unix_now(), self.utc_offset()))
            };
            let hit = k.hit(f, "##schedbar", x, y + 2.0, w, SCHED_H - 4.0);
            f.fill_rect(x, y + 2.0, w, SCHED_H - 4.0, if hit.held { k.l.fill_pressed } else { k.l.fill }, radius::PILL);
            f.icon(Icon::Refresh, x + 16.0, y + SCHED_H * 0.5, 14.0, k.l.accent);
            f.draw_text(x + 32.0, y + 8.0, &line, k.l.dim, text::CAPTION);
            if hit.pressed {
                self.open_sheet(Sheet::Scheduled);
            }
            y += SCHED_H;
        }
        let names = self.mention_choices();
        if !names.is_empty() {
            let mut cx = x;
            let mut pick = None;
            for n in &names {
                let w = k.width(f, n, text::CAPTION + 1.0) + 24.0;
                let hit = k.hit(f, &format!("##mention{}", n), cx, y + 4.0, w, 32.0);
                f.fill_rect(cx, y + 4.0, w, 32.0, if hit.held { k.l.fill_pressed } else { k.l.tonal }, radius::PILL);
                f.draw_text(cx + 12.0, y + 12.0, n, k.l.accent_text, text::CAPTION + 1.0);
                if hit.pressed {
                    pick = Some(n.clone());
                }
                cx += w + 6.0;
                if cx > x + w {
                    break;
                }
            }
            if let Some(n) = pick {
                let t = self.chats.compose.text();
                if let Some((at, _)) = chatkinds::mention_query(&t) {
                    self.chats.compose.set(&chatkinds::complete_mention(&t, at, &n));
                }
            }
            y += MENTION_H;
        }
        y
    }

    // ---- stickers -------------------------------------------------------------------------------------------------------------

    pub(super) fn sticker_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        k.para(f, "Tap one to send it.", text::CAPTION, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        let cols = 4usize;
        let gap = 8.0;
        let cell = ((k.col - gap * (cols as f32 - 1.0)) / cols as f32).floor();
        let (x0, y0) = f.cursor();
        let mut chosen = None;
        for (i, s) in Sticker::ALL.iter().enumerate() {
            let (cx, cy) = (x0 + (i % cols) as f32 * (cell + gap), y0 + (i / cols) as f32 * (cell + gap));
            let hit = k.hit(f, &format!("##sticker{}", s.key()), cx, cy, cell, cell);
            f.fill_rect(cx, cy, cell, cell, if hit.held { k.l.fill_pressed } else { k.l.fill }, radius::LARGE);
            super::chatsticker::draw(f, *s, cx + 6.0, cy + 6.0, cell - 12.0);
            if hit.pressed {
                chosen = Some(*s);
            }
        }
        let rows = Sticker::ALL.len().div_ceil(cols) as f32;
        f.reserve(k.col, rows * (cell + gap) + space::S);
        if let Some(s) = chosen {
            if let Some(a) = self.account.as_mut() {
                if self.chats.send_body(a, &chatkinds::sticker_body(s)) {
                    self.haptic(0);
                } else {
                    self.status = self.chats.message.clone();
                }
            }
            return true;
        }
        k.button(f, "##stickerscancel", "Close", None, Variant::Plain)
    }

    // ---- Send later -------------------------------------------------------------------------------------------------------------

    pub(super) fn send_later_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let body = self.chats.compose.text();
        let body = body.trim().to_string();
        if body.is_empty() || self.chats.open.key.is_empty() {
            k.para(f, "Write the message in the box first, then choose when to send it.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::M);
            return k.button(f, "##latercancel", "Close", None, Variant::Plain);
        }
        let (now, off) = (unix_now(), self.utc_offset());
        let preview: String = body.chars().take(90).collect();
        k.para(f, &format!("To {}: {}", self.chats.open.title, preview.replace('\n', " ")), text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        let choices = chatkinds::send_later_choices(now, off);
        let rows: Vec<Row> = choices.iter().map(|(l, t)| Row::new(*l).icon(Icon::Refresh, k.l.accent).sub(chatkinds::when_words(*t, now, off))).collect();
        let mut at = k.group(f, "##laterchoices", &rows).map(|i| choices[i].1);
        k.label(f, "Or a date and time (year-month-day hour:minute)");
        f.next_width(k.col);
        if self.chats.later_at.is_empty() {
            let (y, mo, d) = chatkinds::civil_from_days((now + 3600 + off).div_euclid(chatkinds::DAY));
            let secs = (now + 3600 + off).rem_euclid(chatkinds::DAY);
            self.chats.later_at.set(&format!("{:04}-{:02}-{:02} {:02}:{:02}", y, mo, d, secs / 3600, secs % 3600 / 60));
        }
        f.input("##laterat", "2026-12-05 18:30", &mut self.chats.later_at, false);
        f.reserve(k.col, space::S);
        let typed = chatkinds::parse_when(&self.chats.later_at.text(), off).filter(|t| *t > now);
        if self.chats.later_at.text().trim().len() >= 10 && typed.is_none() {
            k.para(f, "That is not a time in the future. Write it like 2026-12-05 18:30.", text::CAPTION, k.l.danger, 0.0);
            f.reserve(k.col, space::S);
        }
        if k.button_ex(f, "##latergo", "Send at that time", Some(Icon::Check), Variant::Primary, typed.is_some()) {
            at = typed;
        }
        k.para(
            f,
            "Kept on this device and sent from it, so the app has to be open at that time. A message that is late goes out when the app is opened.",
            text::CAPTION,
            k.l.faint,
            0.0,
        );
        f.reserve(k.col, space::M);
        if let Some(t) = at {
            let (dir, user) = (self.launcher.data_dir(), self.account.as_ref().map(|a| a.username()).unwrap_or_default());
            let chat = self.chats.open.clone();
            self.chats.schedule_message(&dir, &user, &chat, &body, t);
            self.chats.compose.clear();
            self.chats.later_at.clear();
            self.status = format!("Will send {}", chatkinds::when_words(t, now, off));
            return true;
        }
        k.button(f, "##latercancel", "Cancel", None, Variant::Plain)
    }

    /// The messages waiting in this conversation, each with Cancel.
    pub(super) fn scheduled_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let here = self.chats.scheduled_here();
        if here.is_empty() {
            k.para(f, "No message is waiting to be sent in this conversation.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::M);
            return k.button(f, "##schedclose", "Close", None, Variant::Plain);
        }
        let (now, off) = (unix_now(), self.utc_offset());
        k.para(f, "Tap Cancel on one to keep it from being sent. They are kept on this device.", text::CAPTION, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        let rows: Vec<Row> = here
            .iter()
            .map(|m| Row::new(m.body.replace('\n', " ")).sub(chatkinds::when_words(m.at, now, off)).badge("Cancel", k.l.danger))
            .collect();
        if let Some(i) = k.group(f, "##schedlist", &rows) {
            let (dir, user) = (self.launcher.data_dir(), self.account.as_ref().map(|a| a.username()).unwrap_or_default());
            self.chats.cancel_scheduled(&dir, &user, here[i].id);
            self.status = "Cancelled".into();
            return here.len() == 1;
        }
        k.button(f, "##schedclose", "Close", None, Variant::Plain)
    }

    // ---- a conversation row held down in the list ------------------------------------------------------------------------------

    pub(super) fn chat_row_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let Some(c) = self.chats.row_menu.clone() else { return true };
        k.para(f, &format!("{}. These marks are kept on this device.", c.title), text::CAPTION, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        let acts: Vec<(&str, Row)> = vec![
            ("pin", Row::new(if c.pinned { "Unpin" } else { "Pin to top" }).icon(Icon::ArrowUp, k.l.accent)),
            ("mute", Row::new(if c.muted { "Unmute" } else { "Mute" }).icon(Icon::Bell, k.l.warning)),
            ("archive", Row::new(if c.archived { "Move back to your chats" } else { "Archive" }).icon(Icon::Folder, k.l.info)),
            ("unread", Row::new("Mark as unread").icon(Icon::Chat, k.l.accent)),
        ];
        let rows: Vec<Row> = acts.iter().map(|(_, r)| r.clone()).collect();
        let Some(i) = k.group(f, "##rowacts", &rows) else {
            return k.button(f, "##rowcancel", "Cancel", None, Variant::Plain);
        };
        if let Some(a) = self.account.as_mut() {
            self.status = match acts[i].0 {
                "pin" => self.chats.set_mark(a, &c.key, ChatMark::Pinned, !c.pinned),
                "mute" => self.chats.set_mark(a, &c.key, ChatMark::Muted, !c.muted),
                "archive" => self.chats.set_mark(a, &c.key, ChatMark::Archived, !c.archived),
                _ => self.chats.set_mark(a, &c.key, ChatMark::MarkedUnread, true),
            };
            self.chats.fresh = false;
        }
        true
    }

    // ---- a voice message in the conversation ---------------------------------------------------------------------------------------

    /// Draw a voice message at (x, top): a play / pause button, the bar with how far it has played and its length. Returns
    /// its left edge, width and height.
    pub(super) fn draw_voice(&mut self, f: &mut Frame, x: f32, top: f32, m: &crate::ChatMessage, v: &chatkinds::Voice) -> (f32, f32, f32) {
        let k = self.k;
        let w = (k.col * 0.78).round().min(260.0);
        let h = 52.0;
        let bx = if m.mine { x + k.col - w } else { x };
        let (fill, ink) = if m.mine { (k.l.accent, k.l.on_accent) } else { (k.l.fill, k.l.text) };
        f.fill_rect(bx, top, w, h, fill, radius::LARGE);
        let state = self.chats.voice_path(&v.url).map(voice::state).unwrap_or(voice::State::Idle);
        let (playing, frac) = match state {
            voice::State::Playing(p) => (true, p),
            voice::State::Paused(p) => (false, p),
            voice::State::Idle => (false, 0.0),
        };
        let active = !matches!(state, voice::State::Idle);
        let (cx, cy) = (bx + 10.0 + 18.0, top + h * 0.5);
        f.fill_circle(cx, cy, 18.0, if m.mine { ink.alpha(0.25) } else { k.l.accent });
        let on = if m.mine { ink } else { k.l.on_accent };
        if playing {
            f.fill_rect(cx - 6.0, cy - 7.0, 4.0, 14.0, on, 1.0);
            f.fill_rect(cx + 2.0, cy - 7.0, 4.0, 14.0, on, 1.0);
        } else if self.chats.live.voice_wait.as_deref() == Some(v.url.as_str()) {
            let t = ((self.now * 2.0) % 1.0) as f32;
            f.stroke_circle(cx, cy, 7.0, on.alpha(0.4 + 0.6 * t), 2.0);
        } else {
            f.icon(Icon::Play, cx + 1.0, cy, 16.0, on);
        }
        let (px, pw) = (bx + 56.0, w - 56.0 - 14.0);
        let (bar_frac, label) = chatkinds::voice_progress(frac, v.secs, active);
        f.fill_rect(px, cy - 2.0, pw, 4.0, ink.alpha(0.25), 2.0);
        if bar_frac > 0.0 {
            f.fill_rect(px, cy - 2.0, pw * bar_frac, 4.0, ink, 2.0);
            f.fill_circle(px + pw * bar_frac, cy, 5.0, ink);
        }
        let (name, color) = match &self.chats.live.voice_error {
            Some(e) if self.chats.voice_path(&v.url).is_none() => (style_fit(e, pw), k.l.danger),
            _ => (label, ink.alpha(0.75)),
        };
        f.draw_text(px, cy + 8.0, &name, color, text::CAPTION);
        (bx, w, h)
    }
}

fn style_fit(s: &str, w: f32) -> String {
    let max = (w / 6.0).max(8.0) as usize;
    if s.chars().count() <= max {
        s.to_string()
    } else {
        format!("{}...", s.chars().take(max.saturating_sub(3)).collect::<String>())
    }
}
