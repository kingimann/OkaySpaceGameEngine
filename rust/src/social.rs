//! The account's social side through the engine (okay.h's okay_account_chat*, _report, _block): Messages (direct chats and
//! group chats with unread counts), and reporting and blocking (the forums are in forums.rs, the game servers in servers.rs).
//! Every call is the launcher's own C++ code (engine/src/CApi/Social.cpp); this file only carries values across, as account.rs
//! does.
//! [`Account::set_http`] answers these requests too (tests answer as a fake server).

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Account, Result};
use std::os::raw::{c_char, c_int};

/// A conversation in the Messages list.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Chat {
    /// "d:<their account id>" or "g:<group id>": what [`Account::open_chat`] and [`Account::send`] take.
    pub key: String,
    /// The person's name, or the group's title.
    pub title: String,
    /// The last message ("You: ..." when I sent it, "sam: ..." in a group).
    pub line: String,
    /// A direct chat: the other person's account id (for report and block); "" for a group.
    pub peer: String,
    /// Unix seconds of the last message.
    pub when: i64,
    /// A direct chat: their messages I have not seen; a group: 1 when something is new.
    pub unread: i32,
    pub group: bool,
    pub members: i32,
    pub online: bool,
    /// Kept at the top of the list (on this device).
    pub pinned: bool,
    /// Its unread messages do not count in [`Account::chat_unread`].
    pub muted: bool,
    /// Marked unread by hand: shown as unread until it is opened.
    pub marked_unread: bool,
    /// A group I made (I may rename it and add or remove people).
    pub owner: bool,
    /// Moved out of the list by hand (shown under Archived; its unread messages do not count).
    pub archived: bool,
}

/// What [`Account::set_chat_mark`] sets.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ChatMark {
    Pinned,
    Muted,
    MarkedUnread,
    Archived,
}

/// What a message is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MessageKind {
    Text,
    /// A party invite from the launcher (the body is then "Party invite"; the party's id is never shown).
    PartyInvite,
    /// A picture: [`ChatMessage::media_url`], and [`ChatMessage::media_path`] once it is on this device.
    Image,
    /// A file: its name, size and address.
    File,
}

/// How far a message of mine in a direct chat got.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Receipt {
    /// Not mine, or a group.
    None,
    /// The server has it.
    Sent,
    /// Their app was online after it.
    Delivered,
    /// They read it.
    Seen,
}

/// Someone in a group.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Member {
    pub id: String,
    pub name: String,
    pub owner: bool,
    pub me: bool,
    /// The newest message they have read in the group.
    pub last_read: i64,
}

/// A message saved on this device.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Starred {
    /// The conversation it is in.
    pub key: String,
    pub id: i64,
    pub when: i64,
    /// The conversation's name when it was saved.
    pub chat: String,
    pub sender: String,
    /// Its words on one line ("Photo", "File: name").
    pub body: String,
}

/// One earlier version of an edited message.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct EditVersion {
    /// Its words before that edit.
    pub body: String,
    /// When that edit replaced them (unix seconds).
    pub when: i64,
}

/// One message found by a search over every conversation (same shape as [`Starred`]: the conversation to open and the
/// message to jump to).
pub type SearchHit = Starred;

/// One message of the open conversation (oldest first).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ChatMessage {
    pub id: i64,
    pub sender: String,
    pub sender_id: String,
    pub body: String,
    pub when: i64,
    pub mine: bool,
    pub edited: bool,
    /// A party invite from the launcher (the body is then "Party invite"; the party's id is never shown).
    pub party_invite: bool,
    /// A party invite: who sent it, as the invite carries it ("" when it does not say).
    pub invite_from: String,
    pub kind: MessageKind,
    /// The message this one answers (0 = none), and its sender and words when it is among the ones read.
    pub reply_to: i64,
    pub reply_sender: String,
    pub reply_body: String,
    /// The reactions: (key, count), the most first; and the keys I left.
    pub reactions: Vec<(String, i32)>,
    pub my_reactions: Vec<String>,
    /// A picture or a file: its address; a picture on this device; a file's name and size.
    pub media_url: String,
    pub media_path: String,
    pub file_name: String,
    pub file_size: String,
    pub receipt: Receipt,
    /// Pinned in this chat, for everyone in it.
    pub pinned: bool,
    /// Saved on this device.
    pub starred: bool,
}

/// "heart:2,laugh:1" into its parts (a part that does not read is skipped).
pub fn parse_reactions(s: &str) -> Vec<(String, i32)> {
    s.split(',').filter_map(|p| p.split_once(':')).filter_map(|(k, n)| n.parse().ok().map(|n| (k.to_string(), n))).collect()
}

/// What a report is about (the reports table's target kinds).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReportKind {
    Player,
    Message,
    GroupMessage,
    ForumThread,
    ForumPost,
    /// A Marketplace listing (its id).
    MarketItem,
}

impl ReportKind {
    fn key(self) -> &'static str {
        match self {
            ReportKind::Player => "user",
            ReportKind::Message => "message",
            ReportKind::GroupMessage => "group_message",
            ReportKind::ForumThread => "forum_thread",
            ReportKind::ForumPost => "forum_post",
            ReportKind::MarketItem => "market_item",
        }
    }
}

/// The reaction palette (the keys stored on the server, as the launcher's): what the long-press menu offers.
pub const REACTIONS: [&str; 6] = ["heart", "thumbsup", "laugh", "wow", "sad", "fire"];

/// The reasons a report can give: (key, the words shown), the server's fixed list.
pub fn report_reasons() -> Vec<(String, String)> {
    let n = unsafe { ffi::okay_report_reason_count() };
    (0..n).map(|i| unsafe { (text(ffi::okay_report_reason_key(i)), text(ffi::okay_report_reason_label(i))) }).collect()
}

zeroed_default!(
    ffi::okay_chat_info,
    ffi::okay_message_info,
    ffi::okay_member_info,
    ffi::okay_starred_info,
    ffi::okay_message_edit_info,
    ffi::okay_search_hit_info
);

impl Account {
    // ---- Messages ----

    /// Read the conversation list from the server (newest first).
    pub fn refresh_chats(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_chats_refresh(self.ptr) })
    }
    pub fn chats(&self) -> Vec<Chat> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_chat_count(p) },
            |i, out: &mut ffi::okay_chat_info| unsafe { ffi::okay_account_chat(p, i, out) },
            |c| Chat {
                key: text(c.key),
                title: text(c.title),
                line: text(c.line),
                peer: text(c.peer),
                when: c.when,
                unread: c.unread,
                group: c.group != 0,
                members: c.members,
                online: c.online != 0,
                pinned: c.pinned != 0,
                muted: c.muted != 0,
                marked_unread: c.marked_unread != 0,
                owner: c.owner != 0,
                archived: c.archived != 0,
            },
        )
    }
    /// Pin, mute or mark unread a conversation (kept on this device; the list is sorted again).
    pub fn set_chat_mark(&mut self, key: &str, mark: ChatMark, on: bool) -> Result<()> {
        let k = cstr(key);
        let flag = match mark {
            ChatMark::Pinned => ffi::OKAY_CHAT_PINNED,
            ChatMark::Muted => ffi::OKAY_CHAT_MUTED,
            ChatMark::MarkedUnread => ffi::OKAY_CHAT_MARKED_UNREAD,
            ChatMark::Archived => ffi::OKAY_CHAT_ARCHIVED,
        };
        check(unsafe { ffi::okay_account_chat_set_flag(self.ptr, k.as_ptr(), flag, on as c_int) })
    }
    /// The unread count over every conversation.
    pub fn chat_unread(&self) -> i32 {
        unsafe { ffi::okay_account_chat_unread(self.ptr) }
    }
    /// Read a conversation and mark it seen.
    pub fn open_chat(&mut self, key: &str) -> Result<()> {
        let k = cstr(key);
        check(unsafe { ffi::okay_account_chat_open(self.ptr, k.as_ptr()) })
    }
    /// The conversation [`Account::open_chat`] read ("" for none).
    pub fn current_chat(&self) -> String {
        text(unsafe { ffi::okay_account_chat_current(self.ptr) })
    }
    pub fn chat_messages(&self) -> Vec<ChatMessage> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_chat_message_count(p) },
            |i, out: &mut ffi::okay_message_info| unsafe { ffi::okay_account_chat_message(p, i, out) },
            |m| ChatMessage {
                id: m.id,
                sender: text(m.sender),
                sender_id: text(m.sender_id),
                body: text(m.body),
                when: m.when,
                mine: m.mine != 0,
                edited: m.edited != 0,
                party_invite: m.kind == ffi::OKAY_MESSAGE_PARTY_INVITE,
                invite_from: text(m.invite_from),
                kind: match m.kind {
                    ffi::OKAY_MESSAGE_PARTY_INVITE => MessageKind::PartyInvite,
                    ffi::OKAY_MESSAGE_IMAGE => MessageKind::Image,
                    ffi::OKAY_MESSAGE_FILE => MessageKind::File,
                    _ => MessageKind::Text,
                },
                reply_to: m.reply_to,
                reply_sender: text(m.reply_sender),
                reply_body: text(m.reply_body),
                reactions: parse_reactions(&text(m.reactions)),
                my_reactions: text(m.my_reactions).split(',').filter(|k| !k.is_empty()).map(String::from).collect(),
                media_url: text(m.media_url),
                media_path: text(m.media_path),
                file_name: text(m.file_name),
                file_size: text(m.file_size),
                receipt: match m.receipt {
                    ffi::OKAY_RECEIPT_SENT => Receipt::Sent,
                    ffi::OKAY_RECEIPT_DELIVERED => Receipt::Delivered,
                    ffi::OKAY_RECEIPT_SEEN => Receipt::Seen,
                    _ => Receipt::None,
                },
                pinned: m.pinned != 0,
                starred: m.starred != 0,
            },
        )
    }
    /// Send a message (the open conversation is read again).
    pub fn send(&mut self, key: &str, body: &str) -> Result<()> {
        let (k, b) = (cstr(key), cstr(body));
        check(unsafe { ffi::okay_account_chat_send(self.ptr, k.as_ptr(), b.as_ptr()) })
    }
    /// Send a message as an answer to the message `reply_to` (0 = a plain message).
    pub fn send_reply(&mut self, key: &str, body: &str, reply_to: i64) -> Result<()> {
        let (k, b) = (cstr(key), cstr(body));
        check(unsafe { ffi::okay_account_chat_reply(self.ptr, k.as_ptr(), b.as_ptr(), reply_to) })
    }
    /// Change the words of one of my messages in the open conversation.
    pub fn edit_message(&mut self, id: i64, body: &str) -> Result<()> {
        let b = cstr(body);
        check(unsafe { ffi::okay_account_chat_edit(self.ptr, id, b.as_ptr()) })
    }
    /// Take one of my messages back for everyone.
    pub fn delete_message(&mut self, id: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_delete(self.ptr, id) })
    }
    /// Add or take back my reaction (a key of [`REACTIONS`]).
    pub fn react(&mut self, id: i64, key: &str, on: bool) -> Result<()> {
        let k = cstr(key);
        check(unsafe { ffi::okay_account_chat_react(self.ptr, id, k.as_ptr(), on as c_int) })
    }
    /// Read the 50 messages before the oldest held.
    pub fn older_messages(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_older(self.ptr) })
    }
    pub fn has_older_messages(&self) -> bool {
        unsafe { ffi::okay_account_chat_has_older(self.ptr) == 1 }
    }
    /// Look for what changed in the open conversation: true when something did.
    pub fn poll_chat(&mut self) -> Result<bool> {
        let r = unsafe { ffi::okay_account_chat_poll(self.ptr) };
        if r < 0 {
            return Err(crate::Error::last(r));
        }
        Ok(r == 1)
    }
    /// Tell the other person of the open direct chat that I am typing.
    pub fn typing(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_typing(self.ptr) })
    }
    /// The other person of the open direct chat is typing (as the last open or poll read it).
    pub fn peer_typing(&self) -> bool {
        unsafe { ffi::okay_account_chat_peer_typing(self.ptr) == 1 }
    }
    /// Send a picture or another file from this device.
    pub fn send_file(&mut self, key: &str, path: &str) -> Result<()> {
        let (k, p) = (cstr(key), cstr(path));
        check(unsafe { ffi::okay_account_chat_send_file(self.ptr, k.as_ptr(), p.as_ptr()) })
    }
    /// Pin a message of the open conversation for everyone in it, or unpin it.
    pub fn pin_message(&mut self, id: i64, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_pin(self.ptr, id, on as c_int) })
    }
    /// Save a message of the open conversation on this device, or forget it.
    pub fn star_message(&mut self, id: i64, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_star(self.ptr, id, on as c_int) })
    }
    /// The messages saved on this device, the newest saved first.
    pub fn starred(&mut self) -> Vec<Starred> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_starred_count(p) },
            |i, out: &mut ffi::okay_starred_info| unsafe { ffi::okay_account_starred(p, i, out) },
            |x| Starred { key: text(x.key), id: x.id, when: x.when, chat: text(x.chat), sender: text(x.sender), body: text(x.body) },
        )
    }
    /// The earlier versions of an edited message of the open conversation, oldest first (empty when the server kept none).
    pub fn edit_history(&mut self, id: i64) -> Vec<EditVersion> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_chat_edit_history(p, id) },
            |i, out: &mut ffi::okay_message_edit_info| unsafe { ffi::okay_account_chat_edit_version(p, i, out) },
            |x| EditVersion { body: text(x.body), when: x.when },
        )
    }
    /// Search every conversation (direct chats and groups) for messages with these words, newest first.
    pub fn search_chats(&mut self, query: &str) -> Vec<SearchHit> {
        let (p, q) = (self.ptr, cstr(query));
        list(
            unsafe { ffi::okay_account_chat_search(p, q.as_ptr()) },
            |i, out: &mut ffi::okay_search_hit_info| unsafe { ffi::okay_account_chat_search_hit(p, i, out) },
            |x| Starred { key: text(x.key), id: x.id, when: x.when, chat: text(x.chat), sender: text(x.sender), body: text(x.body) },
        )
    }
    /// Send a message of the open conversation again, as it is, to another conversation.
    pub fn forward_message(&mut self, id: i64, to_key: &str) -> Result<()> {
        let k = cstr(to_key);
        check(unsafe { ffi::okay_account_chat_forward(self.ptr, id, k.as_ptr()) })
    }
    /// The newest message of a conversation in the list read last: its id and time, and whether I sent it.
    pub fn chat_last(&self, key: &str) -> Option<(i64, i64, bool)> {
        let k = cstr(key);
        let (mut id, mut when, mut mine) = (0i64, 0i64, 0 as c_int);
        let found = unsafe { ffi::okay_account_chat_last(self.ptr, k.as_ptr(), &mut id, &mut when, &mut mine) };
        (found == 1).then_some((id, when, mine != 0))
    }
    /// A direct chat's other person: typing to me now, and how far my newest message got (`last` is what [`Account::chat_last`]
    /// gave when it is mine). Asks the server: a few requests.
    pub fn chat_status(&mut self, peer: &str, last: Option<(i64, i64)>) -> Option<(bool, Receipt)> {
        let p = cstr(peer);
        let mut out = ffi::okay_chat_status::default();
        let (id, when) = last.unwrap_or((0, 0));
        if unsafe { ffi::okay_account_chat_status(self.ptr, p.as_ptr(), id, when, &mut out) } != 0 {
            return None;
        }
        let r = match out.receipt {
            ffi::OKAY_RECEIPT_SEEN => Receipt::Seen,
            ffi::OKAY_RECEIPT_DELIVERED => Receipt::Delivered,
            ffi::OKAY_RECEIPT_SENT => Receipt::Sent,
            _ => Receipt::None,
        };
        Some((out.typing != 0, r))
    }
    /// A voice message's sound, fetched once from this server's chat files: its place on this device.
    pub fn voice_fetch(&mut self, url: &str) -> Result<String> {
        let u = cstr(url);
        let mut buf = vec![0 as c_char; 1024];
        check(unsafe { ffi::okay_account_voice_fetch(self.ptr, u.as_ptr(), buf.as_mut_ptr(), buf.len() as c_int) })?;
        Ok(text(buf.as_ptr()))
    }
    /// Read a group's people.
    pub fn refresh_members(&mut self, key: &str) -> Result<()> {
        let k = cstr(key);
        check(unsafe { ffi::okay_account_group_members_refresh(self.ptr, k.as_ptr()) })
    }
    pub fn members(&self) -> Vec<Member> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_group_member_count(p) },
            |i, out: &mut ffi::okay_member_info| unsafe { ffi::okay_account_group_member(p, i, out) },
            |m| Member { id: text(m.id), name: text(m.name), owner: m.owner != 0, me: m.me != 0, last_read: m.last_read },
        )
    }
    pub fn rename_group(&mut self, key: &str, title: &str) -> Result<()> {
        let (k, t) = (cstr(key), cstr(title));
        check(unsafe { ffi::okay_account_group_rename(self.ptr, k.as_ptr(), t.as_ptr()) })
    }
    /// Add a friend (their friendship row) to a group I made.
    pub fn add_to_group(&mut self, key: &str, row: i64) -> Result<()> {
        let k = cstr(key);
        check(unsafe { ffi::okay_account_group_add(self.ptr, k.as_ptr(), row) })
    }
    pub fn remove_from_group(&mut self, key: &str, member: &str) -> Result<()> {
        let (k, m) = (cstr(key), cstr(member));
        check(unsafe { ffi::okay_account_group_remove(self.ptr, k.as_ptr(), m.as_ptr()) })
    }
    pub fn leave_group(&mut self, key: &str) -> Result<()> {
        let k = cstr(key);
        check(unsafe { ffi::okay_account_group_leave(self.ptr, k.as_ptr()) })
    }
    /// Open the direct chat with a friend (their friendship row, [`crate::Friend::row`]).
    pub fn chat_with_friend(&mut self, row: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_chat_start(self.ptr, row) })
    }
    /// Make a group chat with friends (their friendship rows) and open it.
    pub fn create_group(&mut self, title: &str, rows: &[i64]) -> Result<()> {
        let t = cstr(title);
        check(unsafe { ffi::okay_account_group_create(self.ptr, t.as_ptr(), rows.as_ptr(), rows.len() as c_int) })
    }

    // ---- reports and blocks ----

    /// Report something to the moderators; `reason` is a key from [`report_reasons`]. [`Account::message`] says what
    /// happened.
    pub fn report(&mut self, kind: ReportKind, id: &str, reason: &str, note: &str) -> Result<()> {
        let (k, i, r, n) = (cstr(kind.key()), cstr(id), cstr(reason), cstr(note));
        check(unsafe { ffi::okay_account_report(self.ptr, k.as_ptr(), i.as_ptr(), r.as_ptr(), n.as_ptr()) })
    }
    /// Block a player by account id, or by name when `account_id` is "" (a forum author).
    pub fn block(&mut self, account_id: &str, name: &str) -> Result<()> {
        let (i, n) = (cstr(account_id), cstr(name));
        check(unsafe { ffi::okay_account_block(self.ptr, i.as_ptr(), n.as_ptr()) })
    }
    pub fn unblock(&mut self, account_id: &str) -> Result<()> {
        let i = cstr(account_id);
        check(unsafe { ffi::okay_account_unblock(self.ptr, i.as_ptr()) })
    }
    pub fn is_blocked(&mut self, account_id: &str) -> bool {
        let i = cstr(account_id);
        unsafe { ffi::okay_account_is_blocked(self.ptr, i.as_ptr()) == 1 }
    }
}

/// This device's time zone: seconds east of UTC now.
pub fn utc_offset_seconds() -> i64 {
    unsafe { ffi::okay_utc_offset_seconds() as i64 }
}

/// Playing one voice message at a time through the engine's audio (ChatExtras.cpp).
pub mod voice {
    use crate::{check, cstr, ffi, Result};

    /// Where a clip is.
    #[derive(Clone, Copy, Debug, PartialEq)]
    pub enum State {
        Idle,
        Playing(f32),
        Paused(f32),
    }
    pub fn play(path: &str) -> Result<()> {
        let p = cstr(path);
        check(unsafe { ffi::okay_voice_play(p.as_ptr()) })
    }
    pub fn pause(on: bool) {
        unsafe { ffi::okay_voice_pause(on as std::os::raw::c_int) };
    }
    pub fn stop() {
        unsafe { ffi::okay_voice_stop() }
    }
    /// How far `path` has played (Idle when it is not the clip on the speaker, or when it ended).
    pub fn state(path: &str) -> State {
        let p = cstr(path);
        let mut pos = 0.0f32;
        match unsafe { ffi::okay_voice_state(p.as_ptr(), &mut pos) } {
            1 => State::Playing(pos),
            2 => State::Paused(pos),
            _ => State::Idle,
        }
    }
}
