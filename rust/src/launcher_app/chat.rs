//! Messages and a conversation, drawn: the conversation list with its search, pins, mutes and unread marks; a conversation's
//! bubbles (quotes of the message answered, links and @mentions picked out, the chat's own emoji, photos and file cards,
//! reactions under a bubble, Sent / Delivered / Seen under my last message, "typing" under the last one, earlier messages read
//! when the top is reached); the box to write in (with the quote of what it answers, or the message it changes); and the
//! sheets: a message held down (react, reply, copy, edit, delete, report, block), a conversation's options (search, pin,
//! mute, mark unread, people, rename, leave), a group's people, a new message, sending a photo or a file; a photo full
//! screen. (Blocked people are in Settings > Privacy and safety, settings.rs.) Every action is one call of [`super::forms::Chats`] (the launcher's Messages code in
//! the engine). Our own layout, written from what phone messaging apps visibly do; no code from anywhere else.

use super::chatkinds::{self, parse_sticker, parse_voice};
use super::chatlive::{history_rows, pin_bar, worth_searching, FLASH_SECS, JUMP_PAGES};
use super::chattext::{self, Piece, Style};
use super::chrome::Sheet;
use super::community::{ago_of, name_shown, time_breaks, COMPOSER_H};
use super::forms::{Act, ChatFilter, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{ChatMark, ChatMessage, Frame, Friend, Icon, MessageKind, Picture, Receipt, ReportKind, Rgba, REACTIONS};

/// The room the quote of the message being answered (or changed) takes over the box.
pub const QUOTE_H: f32 = 46.0;

/// What the screenshots set up once a conversation is read (`--chat NAME`): its menu, a reply, its options, its search, a
/// photo full screen; "group..." opens the group first.
pub fn chat_demo_names() -> &'static [&'static str] {
    &[
        "menu",
        "reply",
        "options",
        "search",
        "photo",
        "groupoptions",
        "groupmenu",
        "people",
        "select",
        "forward",
        "info",
        "groupinfo",
        "pinned",
        "stickers",
        "later",
        "mention",
        "waiting",
    ]
}

/// The grey of tiles that are neither an action nor a warning.
const GREY: Rgba = Rgba::rgb(120, 128, 146);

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
        _ => chatkinds::list_line(&m.body.replace('\n', " ")),
    }
}

impl App {
    /// The height of the box under a conversation: taller while the quote of the message it answers (or changes) sits over it.
    pub(super) fn composer_height(&self) -> f32 {
        let strips = self.strips_height();
        if self.chats.reply.is_some() || self.chats.editing.is_some() {
            COMPOSER_H + QUOTE_H + strips
        } else {
            COMPOSER_H + strips
        }
    }

    // ---- the list ------------------------------------------------------------------------------------------------------

    pub(super) fn messages_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.load_chats() {
            k.skeleton_rows(f, 5);
            return;
        }
        let read_error = self.chats.read_error.clone();
        if !read_error.is_empty() {
            if k.read_failed(f, "##chatsfail", "Couldn't load your messages", &read_error, !self.chats.list.is_empty()) {
                self.chats.fresh = false;
            }
            if self.chats.list.is_empty() {
                return;
            }
        } else {
            let m = self.chats.message.clone();
            self.note_if(f, &m);
        }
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
        // the filter chips: All, Unread, Groups, One to one, Archived
        {
            let (mut cx, cy) = f.cursor();
            for flt in ChatFilter::ALL {
                let label = flt.label();
                let w = k.width(f, label, text::CAPTION + 1.0) + 24.0;
                let on = self.chats.filter == flt;
                let hit = k.hit(f, &format!("##filter{}", label), cx, cy, w, 32.0);
                f.fill_rect(
                    cx,
                    cy,
                    w,
                    32.0,
                    if on {
                        k.l.accent
                    } else if hit.held {
                        k.l.fill_pressed
                    } else {
                        k.l.fill
                    },
                    radius::PILL,
                );
                f.draw_text(cx + 12.0, cy + 8.0, label, if on { k.l.on_accent } else { k.l.text }, text::CAPTION + 1.0);
                if hit.pressed {
                    self.chats.filter = flt;
                }
                cx += w + 6.0;
            }
            f.reserve(k.col, 32.0 + space::M);
        }
        if let Some(a) = self.account.as_mut() {
            self.chats.search_all(a, self.now);
            self.chats.poll_status(a, self.now);
        }
        let list = self.chats.shown_list();
        if list.is_empty() && self.chats.live.groups.is_empty() {
            let words = if !self.chats.search.text().trim().is_empty() {
                "No conversation matches that."
            } else if self.chats.filter == ChatFilter::Archived {
                "Nothing is archived. A conversation's ... > Archive moves it here."
            } else {
                "No conversation here."
            };
            k.para(f, words, text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::M);
        }
        let rows: Vec<Row> = list
            .iter()
            .map(|c| {
                let (typing, receipt) = self.chats.status_of(&c.key);
                let line = match self.chats.draft_of(&c.key) {
                    Some(d) if !typing => format!("Draft: {}", d.replace('\n', " ")),
                    _ => chatkinds::row_line(c, typing),
                };
                let mut r = Row::new(c.title.clone()).sub(if c.pinned { format!("Pinned \u{b7} {}", line) } else { line });
                r = if c.group { r.icon(Icon::Friends, k.l.accent) } else { r.avatar(c.title.clone(), Some(c.online)) };
                if c.unread > 0 {
                    let n = if c.group { "New".to_string() } else { c.unread.to_string() };
                    r = r.badge(n, if c.muted { k.l.faint } else { k.l.danger });
                    r.dot = !c.muted;
                } else {
                    let mut when = ago_of(c.when);
                    if !c.group && receipt != Receipt::None && c.line.starts_with("You: ") {
                        when = format!("{} \u{b7} {}", receipt_words(receipt), when);
                    }
                    r = r.value(if c.muted { format!("Muted \u{b7} {}", when) } else { when });
                    r.dot = c.marked_unread;
                }
                r
            })
            .collect();
        if !rows.is_empty() {
            // a tap opens it; holding a row opens its menu (pin, mute, archive, mark unread: kept on this device)
            let (px, py, _) = f.pointer();
            let (sy, now, fresh) = (f.scroll_y(), self.now, !self.prev_down);
            let hold = &mut self.chats.hold;
            let (tapped, held) = k.group_hold(f, "##chats", &rows, &mut |i, down| {
                let id = -(i as i64) - 1;
                let fired = down && hold.step(id, true, fresh, (px, py, sy), now);
                (fired, hold.used(id))
            });
            if let Some(i) = held {
                self.haptic(0);
                self.chats.row_menu = Some(list[i].clone());
                self.open_sheet(Sheet::ChatRow);
            } else if let Some(i) = tapped {
                self.chats.choose(&list[i]);
                self.open(Page::Chat);
            }
        }
        // Archived: a row at the bottom opens the conversations put away (the chips have it too)
        let (archived, news) = chatkinds::archived_counts(&self.chats.list);
        if archived > 0 && self.chats.filter != ChatFilter::Archived && self.chats.search.text().trim().is_empty() {
            let mut r = Row::new("Archived").icon(Icon::Folder, GREY).value(archived.to_string()).chevron();
            if news > 0 {
                r.dot = true;
            }
            if k.group(f, "##archivedrow", &[r]).is_some() {
                self.chats.filter = ChatFilter::Archived;
            }
        }
        // the words in the box found in the messages of every conversation: one section for each conversation, a tap opens it at
        // the message
        let query = self.chats.search.text().trim().to_string();
        if worth_searching(&query) {
            let groups = self.chats.live.groups.clone();
            if groups.is_empty() {
                let words = if self.chats.live.sent_query == query { "No message has those words." } else { "Searching messages..." };
                k.para(f, words, text::CAPTION, k.l.dim, 0.0);
                f.reserve(k.col, space::S);
            }
            let mut open_hit = None;
            for (gi, g) in groups.iter().enumerate() {
                k.section(f, &format!("In {}", g.chat), None);
                let rows: Vec<Row> = g
                    .hits
                    .iter()
                    .map(|h| Row::new(format!("{}: {}", h.sender, chatkinds::list_line(&h.body).replace('\n', " "))).sub(ago_of(h.when)).chevron())
                    .collect();
                if let Some(i) = k.group(f, &format!("##hits{}", gi), &rows) {
                    open_hit = Some((g.key.clone(), g.hits[i].id));
                }
            }
            if let Some((key, id)) = open_hit {
                if self.chats.open_hit(&key, id) {
                    self.open(Page::Chat);
                }
            }
        }
        f.reserve(k.col, space::S);
        let saved = Row::new("Saved messages").icon(Icon::Save, k.l.warning).sub("Messages you saved, on this device").chevron();
        if k.group(f, "##savedrow", &[saved]).is_some() {
            self.open(Page::Saved);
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
        // the keyboard came up (or grew, e.g. a word bar) over the conversation: keep the newest message in view above it,
        // as phone messaging apps do; going down leaves the place alone
        if keyboard_rose(self.chats.keyboard_seen, self.keyboard) {
            self.chats.to_end = 3;
        }
        self.chats.keyboard_seen = self.keyboard;
        if self.chats.live.jump.is_some() {
            self.chats.to_end = 0; // going to a message, not to the end
        }
        if self.chats.to_end > 0 {
            f.set_scroll_y(1.0e7);
            self.chats.to_end -= 1;
        }
        let (_, start) = f.cursor();
        self.chats.live.places.clear();
        if !self.chats.open_error.is_empty() {
            // the conversation could not be read: not "no messages"; the messages read before stay under a small note
            let why = self.chats.open_error.clone();
            if k.read_failed(f, "##openfail", "Couldn't load this conversation", &why, !self.chats.messages.is_empty()) {
                self.chats.open_fresh = false;
            }
            if self.chats.messages.is_empty() {
                return;
            }
        } else {
            let m = self.chats.message.clone();
            self.note_if(f, &m);
        }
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
        // the pinned message, over the conversation: a tap goes to it in the conversation (and on to the next pinned one the
        // next time); its menu has Unpin
        if let Some(bar) = pin_bar(&self.chats.messages, self.chats.live.pin_cursor) {
            let p = self.chats.messages.iter().find(|m| m.id == bar.id).cloned();
            if let Some(p) = p {
                let (x, y) = f.cursor();
                let h = 46.0;
                let hit = k.hit(f, "##pinnedbar", x, y, k.col, h);
                f.fill_rect(x, y, k.col, h, if hit.held { k.l.fill_pressed } else { k.l.fill }, radius::MEDIUM);
                f.fill_rect(x + 10.0, y + 9.0, 3.0, h - 18.0, k.l.accent, 1.5);
                k.strong(f, x + 22.0, y + 6.0, &bar.title(), k.l.accent_text, text::CAPTION);
                let line = style::fit(&format!("{}: {}", p.sender, quote_line(&p)), k.col - 34.0, |t| f.measure(t, text::CAPTION).0);
                f.draw_text(x + 22.0, y + 24.0, &line, k.l.dim, text::CAPTION);
                f.reserve(k.col, h + space::S);
                if hit.pressed {
                    self.chats.live.jump = Some(bar.id);
                    self.chats.live.jump_pages = 0;
                    self.chats.live.pin_cursor = bar.next_cursor();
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
        let mut details: Option<ChatMessage> = None;
        let mut toggle: Option<(i64, String)> = None;
        let mut swipe_reply: Option<ChatMessage> = None;
        let mut voice_tap: Option<String> = None;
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
            let aside = self.chats.swipe.shift(m.id);
            let (bx, bw, bh) = self.draw_message(f, x + aside, top, m);
            if aside > 0.0 {
                // the arrow shows from the left edge as the bubble moves over, firmer as it nears the line
                let r = self.chats.swipe.reach(m.id);
                f.fill_circle(x + 18.0, top + bh * 0.5, 14.0, k.l.fill.mix(k.l.accent, r * 0.35));
                f.icon(Icon::Undo, x + 18.0, top + bh * 0.5, 16.0, if r >= 1.0 { k.l.accent } else { k.l.dim });
            }
            self.chats.live.places.push((m.id, y - start));
            if let Some((fid, t0)) = self.chats.live.flash {
                if fid == m.id && self.now - t0 < FLASH_SECS {
                    let a = (1.0 - ((self.now - t0) / FLASH_SECS) as f32).clamp(0.0, 1.0);
                    f.stroke_rect(bx - 3.0, top - 3.0, bw + 6.0, bh + 6.0, k.l.accent.alpha(0.35 + 0.65 * a), radius::LARGE, 2.0);
                }
            }
            // a tap opens the message's menu (a photo opens full screen); holding it opens the menu too, with a buzz
            let hit = k.hit(f, &format!("##msg{}", m.id), bx, top, bw, bh);
            if self.chats.selecting {
                // choosing several: a ring beside the bubble, filled when picked; a tap picks or unpicks
                let on = self.chats.selected.contains(&m.id);
                let cx = if m.mine { bx - 20.0 } else { bx + bw + 20.0 };
                let cy = top + bh * 0.5;
                if on {
                    f.fill_circle(cx, cy, 11.0, k.l.accent);
                    f.icon(Icon::Check, cx, cy, 13.0, k.l.on_accent);
                    f.stroke_rect(bx - 1.0, top - 1.0, bw + 2.0, bh + 2.0, k.l.accent, radius::LARGE, 2.0);
                } else {
                    f.stroke_circle(cx, cy, 11.0, k.l.faint, 1.5);
                }
                if hit.pressed {
                    self.chats.toggle_selected(m.id);
                }
            } else if self.held(f, m.id, hit.held) {
                menu = Some(m.clone());
            } else if self.swiped(f, m.id, (bx, top, bw, bh), hit.held) {
                swipe_reply = Some(m.clone());
            } else if hit.pressed && !self.chats.hold.used(m.id) && !self.chats.swipe.used(m.id) {
                if m.kind == MessageKind::Image && !m.media_path.is_empty() {
                    view = Some(m.media_path.clone());
                } else if let Some(v) = parse_voice(&m.body) {
                    voice_tap = Some(v.url); // a voice message: a tap plays or pauses it (holding opens its menu)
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
                        f.draw_text(cx + 28.0, cy + 6.0, &n.to_string(), if mine { k.l.accent_text } else { k.l.dim }, text::CAPTION);
                    }
                    if chip.pressed {
                        toggle = Some((m.id, key.clone()));
                    }
                    cx += w + 4.0;
                }
                bottom = cy + 26.0;
            }
            // "edited" under a changed message; a tap shows the earlier versions
            if m.edited && m.kind == MessageKind::Text && !m.party_invite {
                let label = "edited";
                let tw = k.width(f, label, text::CAPTION);
                let ex = if m.mine { bx + bw - tw - 4.0 } else { bx + 4.0 };
                let ey = bottom + 1.0;
                let ehit = k.hit(f, &format!("##edited{}", m.id), ex - 8.0, ey - 4.0, tw + 16.0, 24.0);
                f.draw_text(ex, ey, label, if ehit.held { k.l.accent } else { k.l.faint }, text::CAPTION);
                if ehit.pressed && !self.chats.selecting {
                    details = Some(m.clone());
                }
                bottom += 16.0;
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
        if let Some(url) = voice_tap {
            if let Some(a) = self.account.as_mut() {
                self.chats.voice_tap(a, &url);
            }
        }
        if let Some(m) = swipe_reply {
            self.chats.start_reply(&m);
            self.haptic(0);
        }
        if let Some(m) = details {
            self.open_details(&m);
        } else if let Some(m) = menu {
            self.chats.pressed = Some(m);
            self.open_sheet(Sheet::Message);
        }
        self.apply_jump(f);
    }

    /// Go to the message `live.jump` names, once it is drawn: scroll it near the top and light it for a moment. A message
    /// older than the ones read asks for the page before (a few times), then gives up in words.
    fn apply_jump(&mut self, f: &mut Frame) {
        let Some(id) = self.chats.live.jump else { return };
        if let Some((_, y)) = self.chats.live.places.iter().find(|p| p.0 == id).copied() {
            f.set_scroll_y((y - 96.0).max(0.0));
            self.chats.live.jump = None;
            self.chats.live.flash = Some((id, self.now));
            return;
        }
        if self.chats.has_older && self.chats.live.jump_pages < JUMP_PAGES && !self.chats.finding {
            self.chats.live.jump_pages += 1;
            if let Some(a) = self.account.as_mut() {
                self.chats.older(a);
            }
        } else {
            self.chats.live.jump = None;
            self.status = "That message is too far back to find.".into();
        }
    }

    /// A message's details (when it was sent and edited, who has read it, its earlier versions).
    fn open_details(&mut self, m: &ChatMessage) {
        if self.chats.open.group {
            if let Some(a) = self.account.as_mut() {
                self.chats.load_members(a);
            }
        }
        self.chats.live.history.clear();
        self.chats.live.history_of = m.id;
        if m.edited {
            if let Some(a) = self.account.as_mut() {
                self.chats.sync_main(a);
                self.chats.live.history = a.edit_history(m.id);
            }
        }
        self.chats.info = Some(m.clone());
        self.open_sheet(Sheet::MessageInfo);
    }

    /// A bubble held down this frame (`down`): true once, when it has been held long enough without moving (its menu opens).
    /// A press that moved (a scroll) or that opened the menu is marked used, so letting go does not tap the bubble too.
    fn held(&mut self, f: &Frame, id: i64, down: bool) -> bool {
        if !down {
            return false;
        }
        let (px, py, _) = f.pointer();
        let fresh = !self.prev_down;
        if self.chats.hold.step(id, true, fresh, (px, py, f.scroll_y()), self.now) {
            self.haptic(0);
            return true;
        }
        false
    }

    /// A bubble dragged to the right this frame: true once, when the finger lets go far enough across (the reply starts). `rect`
    /// is the bubble (x, y, w, h) and `held` whether the bubble is held down. A press that goes down on the bubble is followed
    /// wherever the finger goes (it soon leaves the bubble sideways), also a scripted finger (--drag).
    fn swiped(&mut self, f: &Frame, id: i64, rect: (f32, f32, f32, f32), held: bool) -> bool {
        let (px, py, pointer_down) = self.pointer(f);
        let fresh = !self.prev_down;
        let (x, y, w, h) = rect;
        let on_it = px >= x && px <= x + w && py >= y && py <= y + h;
        let down = if self.chats.swipe.tracking(id) { pointer_down } else { held || (fresh && pointer_down && on_it) };
        self.chats.swipe.step(id, down, fresh, (px, py, f.scroll_y()))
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
            k.strong(f, qx + 10.0, top + 8.0, &who, if m.mine { k.l.on_accent } else { k.l.accent_text }, text::CAPTION);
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
                if size.is_none() || !f.image(Picture::File(&m.media_path), bx, iy, w, h, radius::LARGE) {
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
                if let Some(st) = parse_sticker(&m.body) {
                    // one of our stickers: drawn big, without a bubble
                    let s = 128.0;
                    let bx = place(s);
                    super::chatsticker::draw(f, st, bx, top, s);
                    return (bx, s, s);
                }
                if let Some(v) = parse_voice(&m.body) {
                    return self.draw_voice(f, x, top, m, &v);
                }
                let body = m.body.clone();
                let pieces = chattext::pieces(&body);
                let big = if quote { 0 } else { chattext::emoji_only(&pieces) };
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
        if self.chats.selecting {
            self.selection_bar(f, x, y, w);
            return;
        }
        self.chats.keep_draft();
        if let Some(a) = self.account.as_mut() {
            self.chats.mention_cache = self.chats.mention_names(a);
        }
        let mut y = self.draw_strips(f, x, y, w);
        let quote = match (&self.chats.editing, &self.chats.reply) {
            (Some(m), _) => Some(("Editing your message".to_string(), quote_line(m))),
            (None, Some(m)) => Some((format!("Replying to {}", if m.mine { "yourself" } else { m.sender.as_str() }), quote_line(m))),
            _ => None,
        };
        if let Some((title, line)) = quote {
            f.fill_rect(x, y + 9.0, 3.0, 30.0, k.l.accent, 1.5);
            k.strong(f, x + 12.0, y + 8.0, &title, k.l.accent_text, text::CAPTION);
            let l = style::fit(&line, w - 70.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(x + 12.0, y + 25.0, &l, k.l.dim, text::CAPTION);
            if k.icon_button(f, "##quoteclose", x + w - 20.0, y + 24.0, 36.0, Icon::Close, k.l.dim, Some(k.l.fill), true) {
                self.chats.cancel_compose();
            }
            y += QUOTE_H;
        }
        let editing = self.chats.editing.is_some();
        let lead = if editing { 0.0 } else { 92.0 };
        if !editing && k.icon_button(f, "##attach", x + 20.0, y + 8.0 + 23.0, 40.0, Icon::Camera, k.l.accent, None, true) {
            self.open_sheet(Sheet::Attach);
        }
        if !editing {
            // stickers: a small drawn face
            let hit = k.hit(f, "##stickers", x + 46.0, y + 8.0 + 3.0, 40.0, 40.0);
            if hit.held {
                f.fill_circle(x + 66.0, y + 8.0 + 23.0, 20.0, k.l.fill_pressed);
            }
            super::chatsticker::draw(f, super::chatkinds::Sticker::Laugh, x + 52.0, y + 8.0 + 9.0, 28.0);
            if hit.pressed {
                self.open_sheet(Sheet::Stickers);
            }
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
                f.image(Picture::File(&path), (w - dw) * 0.5, top + 52.0 + (room_h - dh) * 0.5, dw, dh, 0.0);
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
            "stickers" => {
                self.open_sheet(Sheet::Stickers);
                self.sheet_t0 = -10.0;
            }
            "later" => {
                self.chats.compose.set("Bringing the new desert map tonight");
                self.open_sheet(Sheet::SendLater);
                self.sheet_t0 = -10.0;
            }
            "mention" => {
                self.chats.compose.set("Thanks @sa");
            }
            "waiting" => {
                let (dir, user) = (self.launcher.data_dir(), self.account.as_ref().map(|a| a.username()).unwrap_or_default());
                let chat = self.chats.open.clone();
                let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0);
                self.chats.schedule_message(&dir, &user, &chat, "Bringing the new desert map tonight", now + 3 * 3600);
                self.chats.schedule_message(&dir, &user, &chat, "Happy birthday!", now + 20 * 3600);
                self.open_sheet(Sheet::Scheduled);
                self.sheet_t0 = -10.0;
            }
            "photo" => {
                self.chats.viewer = self.chats.messages.iter().find(|m| !m.media_path.is_empty()).map(|m| m.media_path.clone());
            }
            "select" => {
                self.chats.selecting = true;
                self.chats.selected =
                    self.chats.messages.iter().rev().filter(|m| m.kind == MessageKind::Text).take(2).map(|m| m.id).collect();
            }
            "forward" => {
                if let Some(m) = pick {
                    self.chats.forwarding = vec![m.id];
                    self.open_sheet(Sheet::Forward);
                    self.sheet_t0 = -10.0;
                }
            }
            "info" | "groupinfo" => {
                let m = if d == "info" {
                    self.chats.messages.iter().rev().find(|m| m.mine).cloned()
                } else {
                    self.chats.messages.first().cloned()
                };
                if let Some(m) = m {
                    if d == "groupinfo" {
                        if let Some(a) = self.account.as_mut() {
                            self.chats.load_members(a);
                        }
                    }
                    self.chats.info = Some(m);
                    self.open_sheet(Sheet::MessageInfo);
                    self.sheet_t0 = -10.0;
                }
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
        if !m.party_invite {
            acts.push(("forward", Row::new("Forward").icon(Icon::External, k.l.accent).chevron()));
        }
        acts.push(("pin", Row::new(if m.pinned { "Unpin" } else { "Pin in this chat" }).icon(Icon::ArrowUp, k.l.accent)));
        acts.push(("star", Row::new(if m.starred { "Remove from saved" } else { "Save" }).icon(Icon::Save, k.l.warning)));
        acts.push(("select", Row::new("Select messages").icon(Icon::Check, k.l.info)));
        if m.edited && text_msg {
            acts.push(("history", Row::new("Earlier versions").icon(Icon::Pencil, k.l.info).chevron()));
        }
        acts.push(("info", Row::new("Details").icon(Icon::Info, k.l.info).chevron()));
        if text_msg {
            acts.push(("copy", Row::new("Copy text").icon(Icon::Text, k.l.info)));
        }
        if m.kind == MessageKind::Image && !m.media_path.is_empty() {
            acts.push(("view", Row::new("View photo").icon(Icon::Eye, k.l.info)));
        }
        // an okay://play link (a game shared to test): open it in the app (share.rs)
        let share_link =
            m.body.split_whitespace().find(|w| crate::share_code_of(w).is_some() && w.starts_with("okay://play")).map(str::to_string);
        if share_link.is_some() {
            acts.push(("playshare", Row::new("Open the shared game").icon(Icon::Play, k.l.success).chevron()));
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
                "forward" => {
                    self.chats.forwarding = vec![m.id];
                    self.sheet = Some(Sheet::Forward);
                    return false;
                }
                "pin" => {
                    if let Some(a) = self.account.as_mut() {
                        self.status = self.chats.pin(a, m.id, !m.pinned);
                    }
                }
                "star" => {
                    if let Some(a) = self.account.as_mut() {
                        self.status = self.chats.star(a, m.id, !m.starred);
                    }
                }
                "select" => {
                    self.chats.selecting = true;
                    self.chats.selected = vec![m.id];
                }
                "info" | "history" => {
                    self.open_details(&m);
                    return false;
                }
                "copy" => {
                    f.copy_text(&m.body);
                    self.status = "Copied.".into();
                }
                "view" => self.chats.viewer = Some(m.media_path.clone()),
                "playshare" => {
                    if let Some(l) = share_link.as_deref() {
                        self.open_share_link(l);
                        return false;
                    }
                }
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
            ("later", Row::new("Send later...").icon(Icon::Refresh, k.l.accent).sub("Write the message in the box first, then choose when")),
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
            (
                "archive",
                Row::new(if c.archived { "Move back to your chats" } else { "Archive" }).icon(Icon::Folder, GREY).sub(if c.archived {
                    ""
                } else {
                    "Out of the list, under Archived; its unread messages stop counting"
                }),
            ),
        ];
        let waiting = self.chats.scheduled_here().len();
        if waiting > 0 {
            acts.push(("waiting", Row::new("Waiting to be sent").icon(Icon::Refresh, k.l.info).value(waiting.to_string()).chevron()));
        }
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
            "later" => {
                self.sheet = Some(Sheet::SendLater);
                return false;
            }
            "waiting" => {
                self.sheet = Some(Sheet::Scheduled);
                return false;
            }
            "search" => {
                self.chats.finding = true;
                self.pending_top = true; // the search box is at the top
            }
            "pin" => self.status = self.chats.set_mark(a, &c.key, ChatMark::Pinned, !c.pinned),
            "mute" => self.status = self.chats.set_mark(a, &c.key, ChatMark::Muted, !c.muted),
            "archive" => {
                self.status = self.chats.set_mark(a, &c.key, ChatMark::Archived, !c.archived);
                self.chats.fresh = false;
                if !c.archived {
                    self.nav.back();
                }
            }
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

    /// While choosing messages: how many are picked, Copy, Forward, Delete and Done, in place of the box.
    fn selection_bar(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) {
        let k = self.k;
        let n = self.chats.selected.len();
        let label = if n == 1 { "1 picked".to_string() } else { format!("{} picked", n) };
        k.strong(f, x + 4.0, y + 22.0, &label, k.l.text, text::BODY);
        let any = n > 0;
        let mut cx = x + w - 22.0;
        if k.icon_button(f, "##seldone", cx, y + 31.0, 44.0, Icon::Close, k.l.dim, Some(k.l.fill), true) {
            self.chats.end_selecting();
            return;
        }
        cx -= 52.0;
        if k.icon_button(f, "##seldelete", cx, y + 31.0, 44.0, Icon::Trash, k.l.danger, Some(k.l.fill), any) {
            if let Some(a) = self.account.as_mut() {
                self.status = self.chats.delete_selected(a);
            }
            return;
        }
        cx -= 52.0;
        if k.icon_button(f, "##selforward", cx, y + 31.0, 44.0, Icon::External, k.l.accent, Some(k.l.fill), any) {
            self.chats.forwarding = self.chats.selected.clone();
            self.open_sheet(Sheet::Forward);
            return;
        }
        cx -= 52.0;
        if k.icon_button(f, "##selcopy", cx, y + 31.0, 44.0, Icon::Text, k.l.info, Some(k.l.fill), any) {
            let t = self.chats.selected_text();
            f.copy_text(&t);
            self.status = "Copied.".into();
            self.chats.end_selecting();
        }
    }

    /// Forward: the conversations to send the picked messages to (the one open first is left out).
    pub(super) fn forward_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let n = self.chats.forwarding.len();
        if n == 0 {
            return true;
        }
        k.para(
            f,
            &format!(
                "Send {} again, as {}, to:",
                if n == 1 { "this message" } else { "these messages" },
                if n == 1 { "it is" } else { "they are" }
            ),
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        let chats: Vec<crate::Chat> = self.chats.list.iter().filter(|c| c.key != self.chats.open.key && !c.archived).cloned().collect();
        if chats.is_empty() {
            k.para(f, "No other conversation yet. Start one from Messages > +.", text::BODY, k.l.faint, 0.0);
            return k.button(f, "##fwdcancel", "Cancel", None, Variant::Plain);
        }
        let rows: Vec<Row> = chats
            .iter()
            .map(|c| {
                let r = Row::new(c.title.clone());
                if c.group {
                    r.icon(Icon::Friends, k.l.accent)
                } else {
                    r.avatar(c.title.clone(), Some(c.online))
                }
            })
            .collect();
        if let Some(i) = k.group(f, "##fwdto", &rows) {
            if let Some(a) = self.account.as_mut() {
                self.status = self.chats.forward_to(a, &chats[i].key);
            }
            return true;
        }
        if k.button(f, "##fwdcancel", "Cancel", None, Variant::Plain) {
            self.chats.forwarding.clear();
            return true;
        }
        false
    }

    /// A message's details: when it was sent and edited; in a direct chat how far it got, in a group who has read it (each
    /// person's last-read mark: the server keeps no per-message receipts).
    pub(super) fn message_info_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let Some(m) = self.chats.info.clone() else { return true };
        let mut rows = vec![Row::new("Sent").icon(Icon::ArrowUp, k.l.accent).value(ago_of(m.when))];
        if m.edited {
            rows.push(Row::new("Edited").icon(Icon::Pencil, k.l.accent));
        }
        if m.pinned {
            rows.push(Row::new("Pinned in this chat").icon(Icon::ArrowUp, k.l.accent));
        }
        if !self.chats.open.group && m.mine {
            let (words, sub) = match m.receipt {
                Receipt::Seen => ("Seen", "They have read it"),
                Receipt::Delivered => ("Delivered", "Their app was online after you sent it"),
                _ => ("Sent", "On the server; not read yet"),
            };
            rows.push(Row::new(words).icon(Icon::Check, k.l.success).sub(sub));
        }
        k.group(f, "##infosent", &rows);
        if m.edited && self.chats.live.history_of == m.id {
            k.section(f, "Edit history", None);
            let versions = history_rows(&self.chats.live.history, &m.body);
            if self.chats.live.history.is_empty() {
                k.para(f, "No earlier versions were kept for this message.", text::CAPTION, k.l.dim, 0.0);
                f.reserve(k.col, space::S);
            }
            let hrows: Vec<Row> = versions
                .iter()
                .map(|v| {
                    let r = Row::new(v.body.replace('\n', " ")).sub(if v.label == "Now" { "Now".to_string() } else { format!("Replaced {}", ago_of(v.when)) });
                    r
                })
                .collect();
            if !self.chats.live.history.is_empty() {
                k.group(f, "##infohistory", &hrows);
            }
        }
        if self.chats.open.group {
            let others: Vec<crate::Member> = self.chats.members.iter().filter(|p| !p.me && p.id != m.sender_id).cloned().collect();
            let (read, not): (Vec<_>, Vec<_>) = others.iter().partition(|p| p.last_read >= m.id);
            k.section(f, &format!("Read by {}", read.len()), None);
            if !read.is_empty() {
                let r: Vec<Row> = read.iter().map(|p| Row::new(p.name.clone()).avatar(p.name.clone(), None)).collect();
                k.group(f, "##inforead", &r);
            }
            if !not.is_empty() {
                k.section(f, &format!("Not read yet ({})", not.len()), None);
                let r: Vec<Row> = not.iter().map(|p| Row::new(p.name.clone()).avatar(p.name.clone(), None)).collect();
                k.group(f, "##infonot", &r);
            }
        }
        k.button(f, "##infodone", "Done", None, Variant::Plain)
    }

    // ---- Messages > Saved messages -------------------------------------------------------------------------------------

    pub(super) fn saved_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let list = self.chats.starred.clone();
        if list.is_empty() {
            k.empty(
                f,
                "##nosaved",
                Icon::Save,
                "No saved messages",
                "Hold a message and tap Save to keep it here. Saved messages stay on this device.",
                None,
                None,
            );
            return;
        }
        let rows: Vec<Row> = list
            .iter()
            .map(|s| {
                let title = if s.sender == s.chat { s.sender.clone() } else { format!("{} in {}", s.sender, s.chat) };
                Row::new(title).sub(chatkinds::list_line(&s.body)).value(ago_of(s.when)).chevron()
            })
            .collect();
        if let Some(i) = k.group(f, "##saved", &rows) {
            let key = list[i].key.clone();
            if let Some(c) = self.chats.list.iter().find(|c| c.key == key).cloned() {
                self.chats.choose(&c);
                self.open(Page::Chat);
            } else {
                self.status = "That conversation isn't in your list any more.".into();
            }
        }
    }
}

/// The on-screen keyboard opened or grew since the last frame (points; a change under 1 point is not a change).
fn keyboard_rose(before: f32, now: f32) -> bool {
    now > before + 1.0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_keyboard_opening_keeps_the_newest_message_in_view() {
        assert!(keyboard_rose(0.0, 336.0)); // it opens
        assert!(keyboard_rose(291.0, 336.0)); // a word bar appears on top of it
        assert!(!keyboard_rose(336.0, 336.0)); // it stays
        assert!(!keyboard_rose(336.0, 0.0)); // it closes: the place is kept
        assert!(!keyboard_rose(300.0, 300.5)); // a rounding change
    }

    #[test]
    fn receipts_in_words() {
        assert_eq!(receipt_words(Receipt::Seen), "Seen");
        assert_eq!(receipt_words(Receipt::Delivered), "Delivered");
        assert_eq!(receipt_words(Receipt::None), "");
        assert!(chat_demo_names().contains(&"menu"));
    }
}
