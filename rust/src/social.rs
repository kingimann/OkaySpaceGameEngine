//! The account's social side through the engine (okay.h's okay_account_chat*, _report, _block): Messages (direct chats and
//! group chats with unread counts), and reporting and blocking (the forums are in forums.rs, the game servers in servers.rs).
//! Every call is the launcher's own C++ code (engine/src/CApi/Social.cpp); this file only carries values across, as account.rs
//! does.
//! [`Account::set_http`] answers these requests too (tests answer as a fake server).

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Account, Result};
use std::os::raw::c_int;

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
}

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
}

/// What a report is about (the reports table's target kinds).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReportKind {
    Player,
    Message,
    GroupMessage,
    ForumThread,
    ForumPost,
}

impl ReportKind {
    fn key(self) -> &'static str {
        match self {
            ReportKind::Player => "user",
            ReportKind::Message => "message",
            ReportKind::GroupMessage => "group_message",
            ReportKind::ForumThread => "forum_thread",
            ReportKind::ForumPost => "forum_post",
        }
    }
}

/// The reasons a report can give: (key, the words shown), the server's fixed list.
pub fn report_reasons() -> Vec<(String, String)> {
    let n = unsafe { ffi::okay_report_reason_count() };
    (0..n).map(|i| unsafe { (text(ffi::okay_report_reason_key(i)), text(ffi::okay_report_reason_label(i))) }).collect()
}

zeroed_default!(ffi::okay_chat_info, ffi::okay_message_info);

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
            },
        )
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
            },
        )
    }
    /// Send a message (the open conversation is read again).
    pub fn send(&mut self, key: &str, body: &str) -> Result<()> {
        let (k, b) = (cstr(key), cstr(body));
        check(unsafe { ffi::okay_account_chat_send(self.ptr, k.as_ptr(), b.as_ptr()) })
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
