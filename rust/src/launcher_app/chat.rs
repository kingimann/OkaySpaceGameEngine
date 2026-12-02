//! Messages and a conversation, drawn: the conversation list with its search, pins, mutes and unread marks; a conversation's
//! bubbles (quotes of the message answered, links and @mentions picked out, the chat's own emoji, photos and file cards,
//! reactions under a bubble, Sent / Delivered / Seen under my last message, "typing" under the last one, earlier messages read
//! when the top is reached); the box to write in (with the quote of what it answers, or the message it changes); and the
//! sheets: a message held down (react, reply, copy, edit, delete, report, block), a conversation's options (search, pin,
//! mute, mark unread, people, rename, leave), a group's people, a new message, sending a photo or a file; a photo full
//! screen; Settings > Blocked people. Every action is one call of [`super::forms::Chats`] (the launcher's Messages code in
//! the engine). Our own layout, written from what phone messaging apps visibly do; no code from anywhere else.

use super::chattext::{self, Piece, Style};
use super::chrome::Sheet;
use super::community::{ago_of, name_shown, time_breaks, COMPOSER_H};
use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{ChatMark, ChatMessage, Frame, Friend, Icon, MessageKind, Receipt, ReportKind, Rgba, REACTIONS};

/// The room the quote of the message being answered (or changed) takes over the box.
pub const QUOTE_H: f32 = 46.0;
/// How long a bubble is held before its menu opens (seconds), and how far the finger may move meanwhile (points).
pub const HOLD_SECS: f64 = 0.45;
const HOLD_SLOP: f32 = 10.0;

/// What the screenshots set up once a conversation is read (`--chat NAME`): its menu, a reply, its options, its search, a
/// photo full screen; "group..." opens the group first.
pub fn chat_demo_names() -> &'static [&'static str] {
    &["menu", "reply", "options", "search", "photo", "groupoptions", "groupmenu", "people"]
}

/// The words under my last message in a direct chat.
pub fn receipt_words(r: Receipt) -> &'static str {
    match r {
        Receipt::Seen => "Seen",
        Receipt::Delivered => "Delivered",
        Receipt::Sent => "Sent",
        Receipt::None => "",
    }
}

/// What a quote of a message says, for the box ("Photo", "File: name", its words on one line).
fn quote_line(m: &ChatMessage) -> String {
    match m.kind {
        MessageKind::Image => "Photo".into(),
        MessageKind::File => format!("File: {}", m.file_name),
        _ => m.body.replace('\n', " "),
    }
}

impl App {
    /// The height of the box under a conversation: taller while the quote of the message it answers (or changes) sits over it.
    pub(super) fn composer_height(&self) -> f32 {
        if self.chats.reply.is_some() || self.chats.editing.is_some() {
            COMPOSER_H + QUOTE_H
        } else {
            COMPOSER_H
        }
    }

    // ---- the list ------------------------------------------------------------------------------------------------------

    pub(super) fn messages_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_chats() {
            k.skeleton_rows(f, 5);
            return;
        }
        let m = self.chats.message.clone();
        self.note_if(f, &m);
        if self.chats.list.is_empty() {
            match k.empty(
                f,
                "##nochats",
                Icon::Chat,
                "No messages yet",
                "Message a friend from your friends list, or make a group with a few of them.",
                Some(("New message", Icon::Plus)),
                Some("Make a group"),
            ) {
                Some(0) => self.open_sheet(Sheet::NewChat),
                Some(_) => {
                    self.chats.picked.clear();
                    self.open(Page::NewGroup);
                }
                None => {}
            }
            return;
        }
        f.next_width(k.col);
        f.input("##chatsearch", "Search people and messages", &mut self.chats.search, false);
        f.reserve(k.col, space::S);
        let list = self.chats.shown_list();
        if list.is_empty() {
            k.para(f, "No conversation matches that.", text::BODY, k.l.dim, 0.0);
            return;
        }
        let rows: Vec<Row> = list
            .iter()
            .map(|c| {
                let line = if c.line.is_empty() { "No messages yet".to_string() } else { c.line.clone() };
                let mut r = Row::new(c.title.clone()).sub(if c.pinned { format!("Pinned \u{b7} {}", line) } else { line });
                r = if c.group { r.icon(Icon::Friends, k.l.accent) } else { r.avatar(c.title.clone(), Some(c.online)) };
                if c.unread > 0 {
                    let n = if c.group { "New".to_string() } else { c.unread.to_string() };
                    r = r.badge(n, if c.muted { k.l.faint } else { k.l.danger });
                    r.dot = !c.muted;
                } else {
                    let when = ago_of(c.when);
                    r = r.value(if c.muted { format!("Muted \u{b7} {}", when) } else { when });
                    r.dot = c.marked_unread;
                }
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##chats", &rows) {
            self.chats.choose(&list[i]);
            self.open(Page::Chat);
        }
    }

    // ---- a conversation ------------------------------------------------------------------------------------------------

    pub(super) fn chat_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.chats.open.key.is_empty() {
            // no conversation chosen (`--page chat`): the newest one (a group for the group screenshots)
            if !self.load_chats() {
                k.skeleton_rows(f, 3);
                return;
            }
            let want_group = self.chat_demo.as_deref().is_some_and(|d| d.starts_with("group") || d == "people");
            let pick = self.chats.list.iter().find(|c| !want_group || c.group).or(self.chats.list.first()).cloned();
            match pick {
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
            self.chats.polled_at = self.now;
            self.run_chat_demo();
        } else if self.active_sheet().is_none() && self.chats.viewer.is_none() {
            // live: new messages, typing and Seen every few seconds (the request waits for the server, so only now and then)
            if let Some(a) = self.account.as_mut() {
                self.chats.tick(a, self.now);
            }
        }
        if self.chats.to_end > 0 {
            f.set_scroll_y(1.0e7);
            self.chats.to_end -= 1;
        }
        let (_, start) = f.cursor();
        let m = self.chats.message.clone();
        self.note_if(f, &m);
        if self.chats.finding {
            let (x0, y0) = f.cursor();
            f.next_width(k.col - 52.0);
            f.input("##chatfind", "Search this conversation", &mut self.chats.find, false);
            if k.icon_button(f, "##findclose", x0 + k.col - 22.0, y0 + 23.0, 40.0, Icon::Close, k.l.dim, Some(k.l.fill), true) {
                self.chats.finding = false;
                self.chats.find.clear();
                self.chats.to_end = 3;
            }
            f.reserve(k.col, space::S);
        }
        // earlier messages: a row at the top; reaching the top reads them too (the same message stays under the reader)
        let searching = self.chats.finding && !self.chats.find.text().trim().is_empty();
        if self.chats.has_older && !searching {
            let top = f.scroll_y() <= 1.0;
            if !top {
                self.chats.older_armed = true;
            }
            let reached = top && self.chats.older_armed && self.chats.to_end == 0;
            let tapped = k.button(f, "##older", "Earlier messages", Some(Icon::ArrowUp), Variant::Plain);
            if tapped || reached {
                self.chats.older_armed = false;
                self.chats.older_from = Some(self.chats.chat_h);
                if let Some(a) = self.account.as_mut() {
                    self.chats.older(a);
                }
            }
        }
        let msgs = self.chats.shown_messages();
        let group = self.chats.open.group;
        if msgs.is_empty() {
            let line = if searching {
                "No message matches that."
            } else if group {
                "Say hello to the group."
            } else {
                "Say hello."
            };
            k.para(f, line, text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::L);
        }
        let breaks = time_breaks(&msgs.iter().map(|m| m.when).collect::<Vec<_>>());
        let last_mine = if group { None } else { msgs.iter().rposition(|m| m.mine) };
        let mut menu = None;
        let mut view = None;
        let mut toggle: Option<(i64, String)> = None;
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
                f.draw_text(x + 12.0, top, &m.sender, k.l.dim, text::CAPTION);
                top += 18.0;
            }
            let (bx, bw, bh) = self.draw_message(f, x, top, m);
            // a tap opens the message's menu (a photo opens full screen); holding it opens the menu too, with a buzz
            let hit = k.hit(f, &format!("##msg{}", m.id), bx, top, bw, bh);
            if self.held(f, m.id, hit.held) {
                menu = Some(m.clone());
            } else if hit.pressed && !self.chats.hold.is_some_and(|h| h.0 == m.id && h.4) {
                if m.kind == MessageKind::Image && !m.media_path.is_empty() {
                    view = Some(m.media_path.clone());
                } else {
                    menu = Some(m.clone());
                }
            }
            let mut bottom = top + bh;
            // reactions: a chip for each (the emoji and how many); a tap adds mine or takes it back
            if !m.reactions.is_empty() {
                let mut cx = if m.mine { x + k.col } else { x };
                let chips: Vec<(String, i32, f32)> = m
                    .reactions
                    .iter()
                    .map(|(key, n)| (key.clone(), *n, 34.0 + if *n > 1 { k.width(f, &n.to_string(), text::CAPTION) + 4.0 } else { 0.0 }))
                    .collect();
                if m.mine {
                    cx -= chips.iter().map(|c| c.2 + 4.0).sum::<f32>();
                }
                let cy = bottom + 2.0;
                for (key, n, w) in chips {
                    let mine = m.my_reactions.contains(&key);
                    let chip = k.hit(f, &format!("##re{}{}", m.id, key), cx, cy, w, 26.0);
                    f.fill_rect(cx, cy, w, 26.0, if mine { k.l.tonal } else { k.l.elevated }, radius::PILL);
                    f.stroke_rect(cx, cy, w, 26.0, if mine { k.l.accent } else { k.l.line }, radius::PILL, 1.0);
                    f.emoji(&key, cx + 16.0, cy + 13.0, 17.0);
                    if n > 1 {
                        f.draw_text(cx + 28.0, cy + 6.0, &n.to_string(), if mine { k.l.accent } else { k.l.dim }, text::CAPTION);
                    }
                    if chip.pressed {
                        toggle = Some((m.id, key.clone()));
                    }
                    cx += w + 4.0;
                }
                bottom = cy + 26.0;
            }
            if Some(i) == last_mine && m.receipt != Receipt::None {
                let words = receipt_words(m.receipt);
                let tw = k.width(f, words, text::CAPTION);
                f.draw_text(
                    x + k.col - tw - 4.0,
                    bottom + 2.0,
                    words,
                    if m.receipt == Receipt::Seen { k.l.accent } else { k.l.faint },
                    text::CAPTION,
                );
                bottom += 18.0;
            }
            f.reserve(k.col, bottom - y + space::XS);
        }
        if self.chats.peer_typing && !group && !searching {
            let (x, y) = f.cursor();
            let (w, h) = (58.0, 32.0);
            f.fill_rect(x, y, w, h, k.l.fill, radius::LARGE);
            for d in 0..3 {
                let phase = ((self.now * 3.0 + d as f64 * 0.33) % 1.0) as f32;
                let lift = (phase * std::f32::consts::PI).sin() * 3.0;
                f.fill_circle(x + 17.0 + d as f32 * 12.0, y + 16.0 - lift, 3.5, k.l.dim);
            }
            let who = format!("{} is typing", self.chats.open.title);
            f.draw_text(x + w + 8.0, y + 9.0, &who, k.l.faint, text::CAPTION);
            f.reserve(k.col, h + space::XS);
        }
        f.reserve(k.col, space::S);
        // after an older page came in above: the same message under the reader
        let (_, end) = f.cursor();
        let h = end - start;
        if let Some(before) = self.chats.older_from.take() {
            if h > before {
                f.set_scroll_y(f.scroll_y() + (h - before));
            }
        }
        self.chats.chat_h = h;
        if let Some((id, key)) = toggle {
            if let Some(a) = self.account.as_mut() {
                let words = self.chats.toggle_reaction(a, id, &key);
                if !words.is_empty() {
                    self.status = words;
                }
            }
            self.haptic(0);
        }
        if let Some(p) = view {
            self.chats.viewer = Some(p);
        }
        if let Some(m) = menu {
            self.chats.pressed = Some(m);
            self.open_sheet(Sheet::Message);
        }
    }

    /// A bubble held down this frame (`down`): true once, when it has been held long enough without moving (its menu opens).
    /// A press that moved (a scroll) or that opened the menu is marked used, so letting go does not tap the bubble too.
    fn held(&mut self, f: &Frame, id: i64, down: bool) -> bool {
        if !down {
            return false;
        }
        let (px, py, _) = f.pointer();
        let fresh = !self.prev_down;
        match self.chats.hold {
            Some((hid, t0, x0, y0, used)) if hid == id && !fresh => {
                if used {
                    return false;
                }
                if (px - x0).abs() > HOLD_SLOP || (py - y0).abs() > HOLD_SLOP {
                    self.chats.hold = Some((hid, t0, x0, y0, true)); // a scroll, not a hold
                    return false;
                }
                if self.now - t0 >= HOLD_SECS {
                    self.chats.hold = Some((hid, t0, x0, y0, true));
                    self.haptic(0);
                    return true;
                }
                false
            }
            _ => {
                self.chats.hold = Some((id, self.now, px, py, false));
                false
            }
        }
    }

    /// Draw one message at (x, top): the bubble (or a photo, a file card, a party invite, big emoji). Returns its left edge,
    /// width and height.
    fn draw_message(&mut self, f: &mut Frame, x: f32, top: f32, m: &ChatMessage) -> (f32, f32, f32) {
        let k = self.k;
        let maxw = (k.col * 0.78).round();
        let pad = 12.0;
        let place = |w: f32| if m.mine { x + k.col - w } else { x };
        if m.party_invite {
            // a party invite from the launcher: a card saying who invited, never the party's id
            let (bw, bh) = (maxw, 64.0);
            let bx = place(bw);
            k.card(f, bx, top, bw, bh, false);
            k.tile(f, bx + 12.0, top + 12.0, 40.0, Icon::Friends, k.l.accent);
            let from = if !m.invite_from.is_empty() { m.invite_from.clone() } else { m.sender.clone() };
            let title = if m.mine { "You sent a party invite".to_string() } else { format!("Party invite from {}", from) };
            let t = style::fit(&title, bw - 76.0, |s| f.measure(s, text::BODY).0);
            k.strong(f, bx + 64.0, top + 13.0, &t, k.l.text, text::BODY);
            let line = if m.mine { "Parties are joined in the launcher on a computer" } else { "Join it from the launcher on a computer" };
            let l = style::fit(line, bw - 76.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(bx + 64.0, top + 36.0, &l, k.l.dim, text::CAPTION);
            return (bx, bw, bh);
        }
        // the quote of the message it answers, inside the bubble's top
        let quote = m.reply_to > 0;
        let quote_h = if quote { 44.0 } else { 0.0 };
        let fill = if m.mine { k.l.accent } else { k.l.fill };
        let tc = if m.mine { k.l.on_accent } else { k.l.text };
        let draw_quote = |f: &mut Frame, bx: f32, bw: f32| {
            let qx = bx + pad;
            f.fill_rect(qx, top + 9.0, 3.0, 30.0, if m.mine { k.l.on_accent.alpha(0.7) } else { k.l.accent }, 1.5);
            let who = if m.reply_sender.is_empty() { "An earlier message".to_string() } else { m.reply_sender.clone() };
            let w = bw - 2.0 * pad - 12.0;
            let who = style::fit(&who, w, |s| f.measure(s, text::CAPTION).0);
            k.strong(f, qx + 10.0, top + 8.0, &who, if m.mine { k.l.on_accent } else { k.l.accent }, text::CAPTION);
            let line = style::fit(&m.reply_body.replace('\n', " "), w, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(qx + 10.0, top + 24.0, &line, tc.alpha(0.75), text::CAPTION);
        };
        match m.kind {
            MessageKind::Image => {
                let w = maxw.min(240.0);
                let size = if m.media_path.is_empty() { None } else { f.image_size(&m.media_path) };
                let h = match size {
                    Some((iw, ih)) if iw > 0 => (w * ih as f32 / iw as f32).clamp(90.0, 320.0),
                    _ => 150.0,
                };
                let bh = h + quote_h;
                let bx = place(w);
                if quote {
                    f.fill_rect(bx, top, w, bh, fill, radius::LARGE);
                    draw_quote(f, bx, w);
                }
                let iy = top + quote_h;
                if size.is_none() || !f.image(&m.media_path, bx, iy, w, h, radius::LARGE) {
                    // not on this device (a picture somewhere else is never fetched) or not readable: a card with its address
                    f.fill_rect(bx, iy, w, h, k.l.fill, radius::LARGE);
                    f.icon(Icon::Camera, bx + w * 0.5, iy + h * 0.5 - 14.0, 28.0, k.l.dim);
                    let host = chattext::link_host(&m.media_url);
                    let l = style::fit(&format!("Photo from {}", host), w - 24.0, |s| f.measure(s, text::CAPTION).0);
                    let lw = k.width(f, &l, text::CAPTION);
                    f.draw_text(bx + (w - lw) * 0.5, iy + h * 0.5 + 12.0, &l, k.l.dim, text::CAPTION);
                }
                (bx, w, bh)
            }
            MessageKind::File => {
                let w = maxw.min(260.0);
                let bh = 60.0 + quote_h;
                let bx = place(w);
                f.fill_rect(bx, top, w, bh, fill, radius::LARGE);
                if quote {
                    draw_quote(f, bx, w);
                }
                let fy = top + quote_h;
                f.fill_rect(bx + 10.0, fy + 10.0, 40.0, 40.0, if m.mine { k.l.on_accent.alpha(0.2) } else { k.l.elevated }, radius::SMALL);
                f.icon(Icon::Folder, bx + 30.0, fy + 30.0, 20.0, tc);
                let name = style::fit(&m.file_name, w - 74.0, |s| f.measure(s, text::BODY).0);
                k.strong(f, bx + 60.0, fy + 11.0, &name, tc, text::BODY);
                let sub = if m.file_size.is_empty() { "File".to_string() } else { format!("File \u{b7} {}", m.file_size) };
                f.draw_text(bx + 60.0, fy + 32.0, &sub, tc.alpha(0.75), text::CAPTION);
                (bx, w, bh)
            }
            _ => {
                let body = if m.edited { format!("{} (edited)", m.body) } else { m.body.clone() };
                let pieces = chattext::pieces(&body);
                let big = if quote || m.edited { 0 } else { chattext::emoji_only(&pieces) };
                if big > 0 {
                    // one to three emoji: big, without a bubble
                    let s = 44.0;
                    let w = big as f32 * (s + 4.0);
                    let bx = place(w);
                    let mut ex = bx + s * 0.5;
                    for p in &pieces {
                        if let Piece::Emoji(key) = p {
                            f.emoji(key, ex, top + s * 0.5 + 2.0, s);
                            ex += s + 4.0;
                        }
                    }
                    return (bx, w, s + 6.0);
                }
                let inner = maxw - 2.0 * pad;
                let size = text::BODY;
                let lh = (size * 1.36).round();
                let lay = chattext::layout(&pieces, inner, size * 1.25, |s| f.measure(s, size).0);
                let tw = lay.width.max(if quote { 140.0f32.min(inner) } else { 12.0 });
                let (bw, bh) = (tw + 2.0 * pad, lay.lines as f32 * lh + 2.0 * 9.0 + quote_h);
                let bx = place(bw);
                f.fill_rect(bx, top, bw, bh, fill, radius::LARGE);
                if quote {
                    draw_quote(f, bx, bw);
                }
                let ty = top + 9.0 + quote_h;
                for p in &lay.placed {
                    let (px, py) = (bx + pad + p.x, ty + p.line as f32 * lh);
                    match &p.piece {
                        Piece::Word(w, st) => {
                            let c = match st {
                                Style::Plain => tc,
                                Style::Link | Style::Mention if m.mine => k.l.on_accent,
                                _ => k.l.accent,
                            };
                            if *st == Style::Mention {
                                k.strong(f, px, py, w, c, size);
                            } else {
                                f.draw_text(px, py, w, c, size);
                            }
                            if *st == Style::Link {
                                f.line(px, py + size + 1.0, px + p.w, py + size + 1.0, c.alpha(0.8), 1.0);
                            }
                        }
                        Piece::Emoji(key) => f.emoji(key, px + p.w * 0.5, py + lh * 0.5 - 1.0, size * 1.2),
                        _ => {}
                    }
                }
                (bx, bw, bh)
            }
        }
    }

    /// The box to write in and Send, pinned under a conversation (above the home bar, or above the keyboard while it is up):
    /// `x`, `y` its top left, `w` wide. Over it, the quote of the message it answers or changes; at its left, the button that
    /// sends a photo or a file. Its height is [`App::composer_height`].
    pub(super) fn chat_composer(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) {
        let k = self.k;
        let mut y = y;
        let quote = match (&self.chats.editing, &self.chats.reply) {
            (Some(m), _) => Some(("Editing your message".to_string(), quote_line(m))),
            (None, Some(m)) => Some((format!("Replying to {}", if m.mine { "yourself" } else { m.sender.as_str() }), quote_line(m))),
            _ => None,
        };
        if let Some((title, line)) = quote {
            f.fill_rect(x, y + 9.0, 3.0, 30.0, k.l.accent, 1.5);
            k.strong(f, x + 12.0, y + 8.0, &title, k.l.accent, text::CAPTION);
            let l = style::fit(&line, w - 70.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(x + 12.0, y + 25.0, &l, k.l.dim, text::CAPTION);
            if k.icon_button(f, "##quoteclose", x + w - 20.0, y + 24.0, 36.0, Icon::Close, k.l.dim, Some(k.l.fill), true) {
                self.chats.cancel_compose();
            }
            y += QUOTE_H;
        }
        let editing = self.chats.editing.is_some();
        let lead = if editing { 0.0 } else { 46.0 };
        if !editing && k.icon_button(f, "##attach", x + 20.0, y + 8.0 + 23.0, 40.0, Icon::Camera, k.l.accent, None, true) {
            self.open_sheet(Sheet::Attach);
        }
        f.set_cursor(x + lead, y + 8.0);
        f.next_width(w - 56.0 - lead);
        f.input("##compose", if editing { "Change your message" } else { "Message" }, &mut self.chats.compose, false);
        let ready = !self.chats.compose.text().trim().is_empty();
        if k.icon_button(
            f,
            "##send",
            x + w - 22.0,
            y + 8.0 + 23.0,
            44.0,
            if editing { Icon::Check } else { Icon::ArrowUp },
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

    /// A photo full screen over everything: shown whole on black; a tap, Back or the close button closes it.
    pub(super) fn draw_viewer(&mut self, f: &mut Frame, w: f32, h: f32) {
        let Some(path) = self.chats.viewer.clone() else { return };
        let mut close = false; // Back closes it too (App::back_key)
        let top = self.safe[1].max(12.0);
        f.layer("##viewer", 0.0, 0.0, w, h, Rgba::rgb(0, 0, 0), |f| {
            if let Some((iw, ih)) = f.image_size(&path) {
                let room_h = h - top - self.safe[3] - 60.0;
                let s = (w / iw.max(1) as f32).min(room_h / ih.max(1) as f32);
                let (dw, dh) = (iw as f32 * s, ih as f32 * s);
                f.image(&path, (w - dw) * 0.5, top + 52.0 + (room_h - dh) * 0.5, dw, dh, 0.0);
            }
            if f.hit("##viewerhit", 0.0, 0.0, w, h).pressed {
                close = true;
            }
            f.fill_circle(36.0, top + 24.0, 20.0, Rgba::rgb(60, 60, 66));
            f.icon(Icon::Close, 36.0, top + 24.0, 18.0, Rgba::rgb(240, 240, 244));
        });
        if close {
            self.chats.viewer = None;
        }
    }

    /// `--chat NAME` (screenshots): what to show once the conversation is read.
    fn run_chat_demo(&mut self) {
        let Some(d) = self.chat_demo.take() else { return };
        let others: Vec<ChatMessage> = self.chats.messages.iter().filter(|m| !m.mine && m.kind == MessageKind::Text).cloned().collect();
        let pick = others.iter().rev().find(|m| !m.reactions.is_empty()).or(others.last()).cloned();
        match d.as_str() {
            "menu" | "groupmenu" => {
                if let Some(m) = pick {
                    self.chats.pressed = Some(m);
                    self.open_sheet(Sheet::Message);
                    self.sheet_t0 = -10.0;
                }
            }
            "reply" => {
                if let Some(m) = pick {
                    self.chats.start_reply(&m);
                }
            }
            "options" | "groupoptions" => {
                self.open_sheet(Sheet::ChatOptions);
                self.sheet_t0 = -10.0;
            }
            "people" => {
                if let Some(a) = self.account.as_mut() {
                    self.chats.load_members(a);
                }
                self.open_sheet(Sheet::Members);
                self.sheet_t0 = -10.0;
            }
            "search" => {
                self.chats.finding = true;
                self.chats.find.set("map");
            }
            "photo" => {
                self.chats.viewer = self.chats.messages.iter().find(|m| !m.media_path.is_empty()).map(|m| m.media_path.clone());
            }
            _ => {}
        }
    }

    // ---- the sheets ----------------------------------------------------------------------------------------------------

    /// A message held down (or tapped): a row of reactions, then reply, copy, open or copy its link, edit and delete (mine),
    /// report and block (someone else's).
    pub(super) fn message_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let Some(m) = self.chats.pressed.clone() else { return true };
        let about = match m.kind {
            MessageKind::Image => format!("{}: a photo", m.sender),
            MessageKind::File => format!("{}: {}", m.sender, m.file_name),
            _ => format!(
                "{}: \u{201c}{}\u{201d}",
                m.sender,
                style::fit(&m.body.replace('\n', " "), k.col - 40.0, |t| f.measure(t, text::BODY).0)
            ),
        };
        k.para(f, &about, text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        let mut close = false;
        if !m.party_invite {
            // the reactions: six round buttons, mine filled
            let (x, y) = f.cursor();
            let n = REACTIONS.len() as f32;
            let d = ((k.col - 5.0 * 8.0) / n).min(52.0);
            let gap = (k.col - n * d) / (n - 1.0);
            for (i, key) in REACTIONS.iter().enumerate() {
                let cx = x + d * 0.5 + i as f32 * (d + gap);
                let mine = m.my_reactions.iter().any(|r| r == key);
                let hit = k.hit(f, &format!("##react{}", key), cx - d * 0.5, y, d, d);
                f.fill_circle(
                    cx,
                    y + d * 0.5,
                    d * 0.5,
                    if mine {
                        k.l.tonal
                    } else if hit.held {
                        k.l.fill_pressed
                    } else {
                        k.l.fill
                    },
                );
                if mine {
                    f.stroke_circle(cx, y + d * 0.5, d * 0.5, k.l.accent, 2.0);
                }
                f.emoji(key, cx, y + d * 0.5, d * 0.62);
                if hit.pressed {
                    if let Some(a) = self.account.as_mut() {
                        let words = self.chats.toggle_reaction(a, m.id, key);
                        if !words.is_empty() {
                            self.status = words;
                        }
                    }
                    close = true;
                }
            }
            f.reserve(k.col, d + space::M);
        }
        let link = chattext::first_link(&m.body);
        let text_msg = m.kind == MessageKind::Text;
        let mut acts: Vec<(&str, Row)> = vec![("reply", Row::new("Reply").icon(Icon::Undo, k.l.accent))];
        if text_msg {
            acts.push(("copy", Row::new("Copy text").icon(Icon::Text, k.l.info)));
        }
        if m.kind == MessageKind::Image && !m.media_path.is_empty() {
            acts.push(("view", Row::new("View photo").icon(Icon::Eye, k.l.info)));
        }
        let url = if !link.is_empty() { link.clone() } else { m.media_url.clone() };
        if !url.is_empty() && !m.party_invite {
            let host = chattext::link_host(&url);
            acts.push(("open", Row::new("Open link").icon(Icon::External, k.l.info).sub(host)));
            acts.push(("copylink", Row::new("Copy link").icon(Icon::Text, k.l.info)));
        }
        if m.mine && text_msg {
            acts.push(("edit", Row::new("Edit").icon(Icon::Pencil, k.l.accent)));
        }
        if m.mine {
            acts.push(("delete", Row::new("Delete for everyone").icon(Icon::Trash, k.l.danger).tint(k.l.danger)));
        } else {
            acts.push(("report", Row::new("Report this message").icon(Icon::Flag, k.l.warning).tint(k.l.danger).chevron()));
            let me = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
            if !m.sender.eq_ignore_ascii_case(&me) {
                acts.push(("block", Row::new(format!("Block {}", m.sender)).icon(Icon::Block, k.l.danger).tint(k.l.danger)));
            }
        }
        let rows: Vec<Row> = acts.iter().map(|(_, r)| r.clone()).collect();
        if let Some(i) = k.group(f, "##msgacts", &rows) {
            close = true;
            match acts[i].0 {
                "reply" => self.chats.start_reply(&m),
                "copy" => {
                    f.copy_text(&m.body);
                    self.status = "Copied.".into();
                }
                "view" => self.chats.viewer = Some(m.media_path.clone()),
                "open" => {
                    if !f.open_url(&url) {
                        f.copy_text(&url);
                        self.status = "Links open in your browser: the link was copied instead.".into();
                    }
                }
                "copylink" => {
                    f.copy_text(&url);
                    self.status = "Link copied.".into();
                }
                "edit" => self.chats.start_edit(&m),
                "delete" => {
                    if let Some(a) = self.account.as_mut() {
                        self.status = self.chats.delete(a, m.id);
                    }
                }
                "report" => {
                    let kind = if self.chats.open.group { ReportKind::GroupMessage } else { ReportKind::Message };
                    self.report = Some(ReportTarget { kind, id: m.id.to_string(), what: format!("{}\u{2019}s message", m.sender) });
                    self.sheet = Some(Sheet::Report); // the same sheet, now the reasons
                    return false;
                }
                "block" => {
                    self.actions = vec![Act::Block { id: m.sender_id.clone(), name: m.sender.clone(), shown: m.sender.clone() }];
                    self.actions_about = format!("{} won't be able to message you, and you won't see their messages.", m.sender);
                    self.sheet = Some(Sheet::Actions);
                    return false;
                }
                _ => {}
            }
        }
        close || k.button(f, "##msgcancel", "Cancel", None, Variant::Plain)
    }

    /// A conversation's options.
    pub(super) fn chat_options_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let c = self.chats.open.clone();
        if c.key.is_empty() {
            return true;
        }
        let about = if c.group { format!("{} \u{b7} {} people", c.title, c.members) } else { c.title.clone() };
        k.para(f, &about, text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::M);
        let mut acts: Vec<(&str, Row)> = vec![
            ("search", Row::new("Search in this conversation").icon(Icon::Search, k.l.info)),
            ("pin", Row::new(if c.pinned { "Unpin" } else { "Pin to the top" }).icon(Icon::ArrowUp, k.l.accent)),
            (
                "mute",
                Row::new(if c.muted { "Unmute" } else { "Mute" }).icon(Icon::Bell, k.l.warning).sub(if c.muted {
                    "Its new messages count in your unread number again"
                } else {
                    "Its new messages stop counting as unread"
                }),
            ),
            ("unread", Row::new("Mark as unread").icon(Icon::Chat, k.l.accent)),
        ];
        if c.group {
            acts.push(("people", Row::new("People").icon(Icon::Friends, k.l.accent).value(c.members.to_string()).chevron()));
            if c.owner {
                acts.push(("rename", Row::new("Rename the group").icon(Icon::Pencil, k.l.accent).chevron()));
            }
            acts.push(("leave", Row::new("Leave the group").icon(Icon::SignOut, k.l.danger).tint(k.l.danger)));
        } else if !c.peer.is_empty() {
            acts.push(("report", Row::new("Report this player").icon(Icon::Flag, k.l.warning).tint(k.l.danger).chevron()));
            acts.push(("block", Row::new(format!("Block {}", c.title)).icon(Icon::Block, k.l.danger).tint(k.l.danger)));
        }
        let rows: Vec<Row> = acts.iter().map(|(_, r)| r.clone()).collect();
        let Some(i) = k.group(f, "##chatopts", &rows) else {
            return k.button(f, "##optscancel", "Cancel", None, Variant::Plain);
        };
        let Some(a) = self.account.as_mut() else { return true };
        match acts[i].0 {
            "search" => {
                self.chats.finding = true;
                self.pending_top = true; // the search box is at the top
            }
            "pin" => self.status = self.chats.set_mark(a, &c.key, ChatMark::Pinned, !c.pinned),
            "mute" => self.status = self.chats.set_mark(a, &c.key, ChatMark::Muted, !c.muted),
            "unread" => {
                self.status = self.chats.set_mark(a, &c.key, ChatMark::MarkedUnread, true);
                self.chats.fresh = false;
                self.nav.back();
            }
            "people" => {
                self.chats.load_members(a);
                self.sheet = Some(Sheet::Members);
                return false;
            }
            "rename" => {
                self.chats.rename.set(&c.title);
                self.sheet = Some(Sheet::Rename);
                return false;
            }
            "leave" => {
                let (ok, words) = self.chats.leave_group(a);
                self.status = words;
                if ok {
                    self.chats.fresh = false;
                    self.nav.back();
                }
            }
            "report" => {
                self.report = Some(ReportTarget { kind: ReportKind::Player, id: c.peer.clone(), what: c.title.clone() });
                self.sheet = Some(Sheet::Report);
                return false;
            }
            "block" => {
                self.actions = vec![Act::Block { id: c.peer.clone(), name: c.title.clone(), shown: c.title.clone() }];
                self.actions_about = format!("{} won't be able to message you, and you won't see their messages.", c.title);
                self.sheet = Some(Sheet::Actions);
                return false;
            }
            _ => {}
        }
        true
    }

    /// A group's people: everyone (the one who made it first); its owner adds friends and takes people out.
    pub(super) fn members_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let owner = self.chats.open.owner;
        let members = self.chats.members.clone();
        if members.is_empty() {
            let m = if self.chats.message.is_empty() { "Nobody to show.".to_string() } else { self.chats.message.clone() };
            k.para(f, &m, text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::M);
        }
        let rows: Vec<Row> = members
            .iter()
            .map(|p| {
                let mut r = Row::new(p.name.clone()).avatar(p.name.clone(), None);
                if p.owner {
                    r = r.value("Made the group");
                } else if owner && !p.me {
                    r = r.value("Remove");
                }
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##members", &rows) {
            let p = &members[i];
            if owner && !p.me && !p.owner {
                if let Some(a) = self.account.as_mut() {
                    self.status = self.chats.remove_member(a, &p.id);
                }
            }
        }
        if owner {
            if !self.social.fresh {
                if let Some(a) = self.account.as_mut() {
                    self.social.refresh(a);
                }
            }
            let add: Vec<Friend> =
                self.social.friends.iter().filter(|x| !x.pending && !members.iter().any(|m| m.name == x.name)).cloned().collect();
            if !add.is_empty() {
                k.section(f, "Add a friend", None);
                let rows: Vec<Row> =
                    add.iter().map(|x| Row::new(x.name.clone()).avatar(x.name.clone(), Some(x.online)).value("Add")).collect();
                if let Some(i) = k.group(f, "##addmember", &rows) {
                    if let Some(a) = self.account.as_mut() {
                        self.status = self.chats.add_member(a, add[i].row);
                    }
                }
            }
        } else {
            k.para(f, "Only the person who made the group can add or remove people.", text::CAPTION, k.l.faint, 0.0);
            f.reserve(k.col, space::S);
        }
        k.button(f, "##membersdone", "Done", None, Variant::Plain)
    }

    /// Rename a group.
    pub(super) fn rename_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        k.label(f, "The group's name (empty: named after how many are in it)");
        f.next_width(k.col);
        f.input("##renamebox", "Weekend crew", &mut self.chats.rename, false);
        f.reserve(k.col, space::M);
        if k.button(f, "##renamesave", "Save", Some(Icon::Check), Variant::Primary) {
            if let Some(a) = self.account.as_mut() {
                self.status = self.chats.rename_group(a);
            }
            return true;
        }
        k.button(f, "##renamecancel", "Cancel", None, Variant::Plain)
    }

    /// Messages > +: a new group, or a chat with any friend.
    pub(super) fn new_chat_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if k.group(f, "##newgrouprow", &[Row::new("New group").icon(Icon::Friends, k.l.accent).sub("Pick a few friends").chevron()])
            .is_some()
        {
            self.chats.picked.clear();
            self.open(Page::NewGroup);
            return true;
        }
        if !self.social.fresh {
            if let Some(a) = self.account.as_mut() {
                self.social.refresh(a);
            }
        }
        k.section(f, "Friends", None);
        let friends: Vec<Friend> = self.social.friends.iter().filter(|x| !x.pending).cloned().collect();
        if friends.is_empty() {
            k.note(f, Icon::Friends, k.l.accent, "Chats are with friends. Add a friend from Profile > Friends first.");
            return k.button(f, "##newchatcancel", "Cancel", None, Variant::Plain);
        }
        let rows: Vec<Row> =
            friends.iter().map(|x| Row::new(x.name.clone()).avatar(x.name.clone(), Some(x.online)).sub(x.line.clone()).chevron()).collect();
        if let Some(i) = k.group(f, "##newchatfriends", &rows) {
            let fr = friends[i].clone();
            self.message_friend(&fr);
            return true;
        }
        k.button(f, "##newchatcancel", "Cancel", None, Variant::Plain)
    }

    /// Send a photo (the phone's photo library, where the app can open it) or any file from this device (its path).
    pub(super) fn attach_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if let Some(p) = f.picked_photo() {
            if p.is_empty() {
                return true; // cancelled
            }
            if let Some(a) = self.account.as_mut() {
                self.status = self.chats.send_file(a, &p);
            }
            return true;
        }
        if self.device == super::nav::Device::Phone
            && k.button(f, "##pickphoto", "Choose a photo", Some(Icon::Camera), Variant::Primary)
            && !f.pick_photo()
        {
            self.status = "This phone's photo library can't be opened from the app yet.".into();
        }
        k.label(f, "A file on this device (its full path)");
        f.next_width(k.col);
        f.input("##filepath", "/home/me/Pictures/map.png", &mut self.chats.file_path, false);
        f.reserve(k.col, space::S);
        k.para(
            f,
            "Pictures (PNG, JPEG, GIF, WebP) show in the chat; other files are sent as a file card. 25 MB at most.",
            text::CAPTION,
            k.l.faint,
            0.0,
        );
        f.reserve(k.col, space::M);
        let ready = !self.chats.file_path.text().trim().is_empty();
        if k.button_ex(f, "##sendfile", "Send", Some(Icon::ArrowUp), Variant::Primary, ready) {
            if let Some(a) = self.account.as_mut() {
                let path = self.chats.file_path.text();
                self.status = self.chats.send_file(a, &path);
            }
            return true;
        }
        k.button(f, "##attachcancel", "Cancel", None, Variant::Plain)
    }

    // ---- Settings > Blocked people ---------------------------------------------------------------------------------------

    pub(super) fn blocked_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.chats.blocked_fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 3);
                return;
            }
            if let Some(a) = self.account.as_mut() {
                self.chats.load_blocked(a);
            }
        }
        let list = self.chats.blocked.clone();
        if list.is_empty() {
            k.empty(
                f,
                "##noblocked",
                Icon::Block,
                "Nobody is blocked",
                "People you block from a chat, a post or a server show here.",
                None,
                None,
            );
            return;
        }
        k.para(
            f,
            "Blocked people can't message you, and you don't see their messages, posts or servers. Tap someone to unblock them.",
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        let rows: Vec<Row> = list
            .iter()
            .map(|b| {
                let name = if b.name.is_empty() { "Someone (no name was saved)".to_string() } else { b.name.clone() };
                Row::new(name.clone()).avatar(name, None).value("Unblock")
            })
            .collect();
        if let Some(i) = k.group(f, "##blocked", &rows) {
            if let Some(a) = self.account.as_mut() {
                self.status = self.chats.unblock(a, &list[i].id);
            }
            self.forums.fresh = false;
            self.servers.fresh = false;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn receipts_in_words() {
        assert_eq!(receipt_words(Receipt::Seen), "Seen");
        assert_eq!(receipt_words(Receipt::Delivered), "Delivered");
        assert_eq!(receipt_words(Receipt::None), "");
        assert!(chat_demo_names().contains(&"menu"));
    }
}
