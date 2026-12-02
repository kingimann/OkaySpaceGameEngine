//! The forums through the engine (okay.h's okay_account_forum*, okay_account_player*): sections, threads and replies with their
//! votes, a new post and a reply, voting, joining a section, editing and removing your own posts, the moderators' pin, lock and
//! remove, and a forum author's public profile. Every call is the launcher's own C++ code (engine/src/CApi/Forums.cpp:
//! okay::Forums and okay::Profiles); this file only carries values across, as account.rs does. Moved out of social.rs.

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Account, Result};
use std::os::raw::c_int;

/// A forum section (id 0: the general board).
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct ForumSection {
    pub id: i64,
    pub name: String,
    pub description: String,
    pub threads: i64,
    pub members: i64,
    pub joined: bool,
    /// I may not post here.
    pub banned: bool,
    /// I am one of its moderators or its admin.
    pub moderator: bool,
    /// I may pin, lock and remove posts here (its moderators and admin; staff everywhere).
    pub can_moderate: bool,
    /// The newest post or reply in it (unix seconds; 0 = none).
    pub latest: i64,
    /// Its colour number (0..31).
    pub color: i32,
}

/// A thread in a section.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct ForumThread {
    pub id: i64,
    pub section: i64,
    pub title: String,
    pub author: String,
    pub author_id: String,
    pub body: String,
    pub when: i64,
    pub replies: i32,
    pub pinned: bool,
    /// No new replies.
    pub locked: bool,
    /// Up votes minus down votes.
    pub score: i64,
    /// -1, 0 or 1.
    pub my_vote: i32,
    /// The newest reply, or the post itself when it has none.
    pub latest: i64,
    pub mine: bool,
    pub edited: bool,
    pub can_moderate: bool,
}

/// A reply in a thread.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct ForumPost {
    pub id: i64,
    pub author: String,
    pub author_id: String,
    pub body: String,
    pub when: i64,
    pub score: i64,
    pub my_vote: i32,
    pub mine: bool,
    pub edited: bool,
    /// Mine, or I moderate its section.
    pub can_remove: bool,
}

/// Where I stand with a player.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum FriendState {
    #[default]
    Stranger,
    RequestSent,
    RequestGot,
    Friend,
}

/// A player's public profile (a forum author tapped).
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Player {
    pub id: String,
    pub username: String,
    pub display_name: String,
    pub bio: String,
    pub status: String,
    pub playing: String,
    pub online: bool,
    pub last_seen: i64,
    pub member_since: i64,
    /// How many friends (-1 = unknown).
    pub friends: i32,
    pub friend: FriendState,
    /// The friendship's row when there is one (accept or decline it with [`Account::accept_friend`] / [`Account::decline_friend`]).
    pub friend_row: i64,
    pub is_me: bool,
    pub verified: bool,
}

zeroed_default!(ffi::okay_forum_section_info, ffi::okay_forum_thread_info, ffi::okay_forum_post_info, ffi::okay_player_info);

fn thread_of(t: &ffi::okay_forum_thread_info) -> ForumThread {
    ForumThread {
        id: t.id,
        section: t.section,
        title: text(t.title),
        author: text(t.author),
        author_id: text(t.author_id),
        body: text(t.body),
        when: t.when,
        replies: t.replies,
        pinned: t.pinned != 0,
        locked: t.locked != 0,
        score: t.score,
        my_vote: t.my_vote,
        latest: t.latest,
        mine: t.mine != 0,
        edited: t.edited != 0,
        can_moderate: t.can_moderate != 0,
    }
}

impl Account {
    /// Read the sections, every thread, the votes and the reply counts.
    pub fn refresh_forums(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_forums_refresh(self.ptr) })
    }
    pub fn forum_sections(&self) -> Vec<ForumSection> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_forum_section_count(p) },
            |i, out: &mut ffi::okay_forum_section_info| unsafe { ffi::okay_account_forum_section(p, i, out) },
            |s| ForumSection {
                id: s.id,
                name: text(s.name),
                description: text(s.description),
                threads: s.threads,
                members: s.members,
                joined: s.joined != 0,
                banned: s.banned != 0,
                moderator: s.role >= ffi::OKAY_FORUM_ROLE_MODERATOR,
                can_moderate: s.can_moderate != 0,
                latest: s.latest,
                color: s.color,
            },
        )
    }
    /// A section's threads (pinned first, then the newest); `None` = every section's.
    pub fn forum_threads(&mut self, section: Option<i64>) -> Vec<ForumThread> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_forum_threads_in(p, section.unwrap_or(ffi::OKAY_FORUM_ALL_SECTIONS)) },
            |i, out: &mut ffi::okay_forum_thread_info| unsafe { ffi::okay_account_forum_thread(p, i, out) },
            thread_of,
        )
    }
    /// One thread as the last refresh read it (with its vote kept up to date).
    pub fn forum_thread(&self, id: i64) -> Option<ForumThread> {
        let mut out = ffi::okay_forum_thread_info::default();
        (unsafe { ffi::okay_account_forum_thread_get(self.ptr, id, &mut out) } == 0).then(|| thread_of(&out))
    }
    /// Read a thread's replies.
    pub fn refresh_posts(&mut self, thread: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_posts_refresh(self.ptr, thread) })
    }
    pub fn forum_posts(&self) -> Vec<ForumPost> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_forum_post_count(p) },
            |i, out: &mut ffi::okay_forum_post_info| unsafe { ffi::okay_account_forum_post(p, i, out) },
            |x| ForumPost {
                id: x.id,
                author: text(x.author),
                author_id: text(x.author_id),
                body: text(x.body),
                when: x.when,
                score: x.score,
                my_vote: x.my_vote,
                mine: x.mine != 0,
                edited: x.edited != 0,
                can_remove: x.can_remove != 0,
            },
        )
    }
    pub fn start_thread(&mut self, section: i64, title: &str, body: &str) -> Result<()> {
        let (t, b) = (cstr(title), cstr(body));
        check(unsafe { ffi::okay_account_forum_start_thread(self.ptr, section, t.as_ptr(), b.as_ptr()) })
    }
    pub fn reply(&mut self, thread: i64, body: &str) -> Result<()> {
        let b = cstr(body);
        check(unsafe { ffi::okay_account_forum_reply(self.ptr, thread, b.as_ptr()) })
    }
    /// Vote on a thread (`post` 0) or one of the open thread's replies: 1 up, -1 down, 0 takes my vote back.
    pub fn vote(&mut self, thread: i64, post: i64, value: i32) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_vote(self.ptr, thread, post, value as c_int) })
    }
    pub fn join_section(&mut self, section: i64, join: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_join(self.ptr, section, join as c_int) })
    }
    pub fn edit_thread(&mut self, thread: i64, title: &str, body: &str) -> Result<()> {
        let (t, b) = (cstr(title), cstr(body));
        check(unsafe { ffi::okay_account_forum_edit_thread(self.ptr, thread, t.as_ptr(), b.as_ptr()) })
    }
    pub fn edit_post(&mut self, post: i64, body: &str) -> Result<()> {
        let b = cstr(body);
        check(unsafe { ffi::okay_account_forum_edit_post(self.ptr, post, b.as_ptr()) })
    }
    pub fn remove_thread(&mut self, thread: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_remove_thread(self.ptr, thread) })
    }
    pub fn remove_post(&mut self, post: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_remove_post(self.ptr, post) })
    }
    pub fn pin_thread(&mut self, thread: i64, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_pin(self.ptr, thread, on as c_int) })
    }
    pub fn lock_thread(&mut self, thread: i64, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_forum_lock(self.ptr, thread, on as c_int) })
    }
    /// Read a player's public profile by account id, or by username when `id` is "".
    pub fn open_player(&mut self, id: &str, username: &str) -> Result<Player> {
        let (i, u) = (cstr(id), cstr(username));
        check(unsafe { ffi::okay_account_player_open(self.ptr, i.as_ptr(), u.as_ptr()) })?;
        let mut p = ffi::okay_player_info::default();
        check(unsafe { ffi::okay_account_player(self.ptr, &mut p) })?;
        Ok(Player {
            id: text(p.id),
            username: text(p.username),
            display_name: text(p.display_name),
            bio: text(p.bio),
            status: text(p.status),
            playing: text(p.playing),
            online: p.online != 0,
            last_seen: p.last_seen,
            member_since: p.member_since,
            friends: p.friends,
            friend: match p.friend_state {
                ffi::OKAY_PLAYER_REQUEST_SENT => FriendState::RequestSent,
                ffi::OKAY_PLAYER_REQUEST_GOT => FriendState::RequestGot,
                ffi::OKAY_PLAYER_FRIEND => FriendState::Friend,
                _ => FriendState::Stranger,
            },
            friend_row: p.friend_row,
            is_me: p.is_me != 0,
            verified: p.verified != 0,
        })
    }
}
