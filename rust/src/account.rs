//! [`Account`]: the OkaySpace account through the engine's account service (okay_account_* in okay.h): sign-in and the
//! session, the profile, friends and requests, game invites, the bell's notifications and deleting the account. Every call is
//! the C++ code the launcher uses; this file only carries values across. [`Account::set_http`] sends the account's requests
//! to a Rust function instead of the network (tests answer as a fake server).

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Error, Result};
use std::any::Any;
use std::ffi::CStr;
use std::os::raw::{c_char, c_int, c_void};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::Path;

/// The profile others see: every field the launcher's Account page edits.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Profile {
    pub display_name: String,
    pub bio: String,
    pub avatar_url: String,
    pub friend_code: String,
    /// The one-line status under the name.
    pub status: String,
    pub favorite_game: String,
    pub location: String,
    /// The profile colour (an index of [`crate::profile_colors`]).
    pub accent: i32,
}

/// What to change in the profile: each `Some` field is saved, the others are left as they are.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct ProfileChanges {
    pub display_name: Option<String>,
    pub bio: Option<String>,
    pub avatar_url: Option<String>,
    pub status: Option<String>,
    pub favorite_game: Option<String>,
    pub location: Option<String>,
    pub accent: Option<i32>,
}

impl ProfileChanges {
    /// Nothing to save.
    pub fn is_empty(&self) -> bool {
        *self == ProfileChanges::default()
    }
}

/// A friend, or a friend request.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Friend {
    pub name: String,
    pub username: String,
    /// "Online", "Playing ...", "Wants to be your friend", "Request sent".
    pub line: String,
    /// The friendship's id, for accept and decline.
    pub row: i64,
    pub pending: bool,
    /// A request sent to me (I can accept or decline it).
    pub incoming: bool,
    pub online: bool,
}

/// A game invite sent to me.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Invite {
    pub id: i64,
    pub text: String,
    pub sub: String,
    pub can_accept: bool,
}

/// One line of the notification feed.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Notification {
    pub key: String,
    pub title: String,
    pub body: String,
    pub read: bool,
    pub time: i64,
}

/// One request the account sends, as a fake server sees it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HttpRequest {
    pub method: String,
    pub url: String,
    /// "Name: value" lines.
    pub headers: Vec<String>,
    pub body: String,
}

/// A function that answers the account's requests: `Some((status, body))`, or `None` for "the server was not reached".
pub type HttpFn = Box<dyn FnMut(&HttpRequest) -> Option<(i32, String)>>;

zeroed_default!(ffi::okay_profile_info, ffi::okay_friend_info, ffi::okay_invite_info, ffi::okay_notification_info);

/// The account. Dropping it closes it (the saved sign-in stays).
pub struct Account {
    pub(crate) ptr: *mut ffi::okay_account,
    // The function set_http gave (boxed twice, so its address stays put while the engine holds it).
    http: Option<Box<HttpFn>>,
    // The fake server that [`Account::set_http_shared`] gave: it may be asked from any thread.
    shared: bool,
}

/// A fake server that more than one thread may ask (see [`Account::set_http_shared`]).
pub type SharedHttp = std::sync::Arc<dyn Fn(&HttpRequest) -> Option<(i32, String)> + Send + Sync>;

pub(crate) fn opt(p: Option<&std::ffi::CString>) -> *const c_char {
    p.map_or(std::ptr::null(), |c| c.as_ptr())
}

impl Account {
    /// Open the account for the data folder `data` (None = the one the launcher shares) with the saved sign-in in `config`
    /// (None = the launcher's).
    pub fn open(data: Option<&Path>, config: Option<&Path>) -> Result<Account> {
        let d = data.map(|p| cstr(&p.to_string_lossy()));
        let c = config.map(|p| cstr(&p.to_string_lossy()));
        let ptr = unsafe { ffi::okay_account_open(opt(d.as_ref()), opt(c.as_ref())) };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Account { ptr, http: None, shared: false })
        }
    }

    /// What the last call said in plain words.
    pub fn message(&self) -> String {
        text(unsafe { ffi::okay_account_message(self.ptr) })
    }
    /// A real account server is set up (false = accounts on this device only).
    pub fn online(&self) -> bool {
        unsafe { ffi::okay_account_online(self.ptr) == 1 }
    }
    pub fn signed_in(&self) -> bool {
        unsafe { ffi::okay_account_signed_in(self.ptr) == 1 }
    }
    /// The name to show ("" when signed out).
    pub fn username(&self) -> String {
        text(unsafe { ffi::okay_account_username(self.ptr) })
    }

    pub fn sign_in(&mut self, email: &str, password: &str) -> Result<()> {
        let (e, p) = (cstr(email), cstr(password));
        check(unsafe { ffi::okay_account_sign_in(self.ptr, e.as_ptr(), p.as_ptr()) })
    }
    /// Make a new account (signed in when the server allows it at once; else an error that says to confirm the email first).
    pub fn sign_up(&mut self, email: &str, password: &str, username: &str) -> Result<()> {
        let (e, p, u) = (cstr(email), cstr(password), cstr(username));
        check(unsafe { ffi::okay_account_sign_up(self.ptr, e.as_ptr(), p.as_ptr(), u.as_ptr()) })
    }
    /// Forgot password: email a reset code to `email`.
    pub fn request_password_reset(&mut self, email: &str) -> Result<()> {
        let e = cstr(email);
        check(unsafe { ffi::okay_account_request_password_reset(self.ptr, e.as_ptr()) })
    }
    /// Set a new password with the code from the reset email.
    pub fn reset_password(&mut self, email: &str, code: &str, new_password: &str) -> Result<()> {
        let (e, c, p) = (cstr(email), cstr(code), cstr(new_password));
        check(unsafe { ffi::okay_account_reset_password(self.ptr, e.as_ptr(), c.as_ptr(), p.as_ptr()) })
    }
    pub fn sign_out(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_sign_out(self.ptr) })
    }
    /// Renew the session when it is near its end; false when it ended (then signed out).
    pub fn keep_alive(&mut self) -> bool {
        unsafe { ffi::okay_account_keep_alive(self.ptr) == 1 }
    }

    pub fn profile(&mut self) -> Result<Profile> {
        let mut i = ffi::okay_profile_info::default();
        check(unsafe { ffi::okay_account_profile(self.ptr, &mut i) })?;
        Ok(Profile {
            display_name: text(i.display_name),
            bio: text(i.bio),
            avatar_url: text(i.avatar_url),
            friend_code: text(i.friend_code),
            status: text(i.status),
            favorite_game: text(i.favorite_game),
            location: text(i.location),
            accent: i.accent,
        })
    }
    /// Save the fields given (None = leave it as it is).
    pub fn set_profile(&mut self, c: &ProfileChanges) -> Result<()> {
        let s = |v: &Option<String>| v.as_deref().map(cstr);
        let (n, b, a, st, g, l) = (s(&c.display_name), s(&c.bio), s(&c.avatar_url), s(&c.status), s(&c.favorite_game), s(&c.location));
        let info = ffi::okay_profile_info {
            display_name: opt(n.as_ref()),
            bio: opt(b.as_ref()),
            avatar_url: opt(a.as_ref()),
            friend_code: std::ptr::null(),
            status: opt(st.as_ref()),
            favorite_game: opt(g.as_ref()),
            location: opt(l.as_ref()),
            accent: c.accent.unwrap_or(-1),
        };
        check(unsafe { ffi::okay_account_set_profile(self.ptr, &info) })
    }

    /// Read the friends and requests from the server.
    pub fn refresh_friends(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_friends_refresh(self.ptr) })
    }
    /// The friends and requests the last refresh read.
    pub fn friends(&self) -> Vec<Friend> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_friend_count(p) },
            |i, out: &mut ffi::okay_friend_info| unsafe { ffi::okay_account_friend(p, i, out) },
            |f| Friend {
                name: text(f.name),
                username: text(f.username),
                line: text(f.line),
                row: f.row,
                pending: f.pending != 0,
                incoming: f.incoming != 0,
                online: f.online != 0,
            },
        )
    }
    pub fn accept_friend(&mut self, row: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_friend_accept(self.ptr, row) })
    }
    pub fn decline_friend(&mut self, row: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_friend_decline(self.ptr, row) })
    }
    /// Ask a player (a username or friend code) to be friends.
    pub fn request_friend(&mut self, who: &str) -> Result<()> {
        let w = cstr(who);
        check(unsafe { ffi::okay_account_friend_request(self.ptr, w.as_ptr()) })
    }

    pub fn refresh_invites(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_invites_refresh(self.ptr) })
    }
    pub fn invites(&self) -> Vec<Invite> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_invite_count(p) },
            |i, out: &mut ffi::okay_invite_info| unsafe { ffi::okay_account_invite(p, i, out) },
            |v| Invite { id: v.id, text: text(v.text), sub: text(v.sub), can_accept: v.can_accept != 0 },
        )
    }
    pub fn respond_invite(&mut self, id: i64, accept: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_invite_respond(self.ptr, id, accept as c_int) })
    }

    /// Read the feed file and add the friend requests and invites the last refreshes read.
    pub fn refresh_notifications(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_notifications_refresh(self.ptr) })
    }
    pub fn notifications(&self) -> Vec<Notification> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_notification_count(p) },
            |i, out: &mut ffi::okay_notification_info| unsafe { ffi::okay_account_notification(p, i, out) },
            |n| Notification { key: text(n.key), title: text(n.title), body: text(n.body), read: n.read != 0, time: n.time },
        )
    }
    /// Mark one read (None = all).
    pub fn mark_read(&mut self, key: Option<&str>) -> Result<()> {
        let k = key.map(cstr);
        check(unsafe { ffi::okay_account_notification_read(self.ptr, opt(k.as_ref())) })
    }
    /// Clear one (None = all).
    pub fn clear_notification(&mut self, key: Option<&str>) -> Result<()> {
        let k = key.map(cstr);
        check(unsafe { ffi::okay_account_notification_clear(self.ptr, opt(k.as_ref())) })
    }

    /// Whether "Delete my account" may be pressed: the username typed, the password, and "I understand" ticked.
    pub fn delete_ready(&self, typed_username: &str, password: &str, understood: bool) -> bool {
        let (t, p) = (cstr(typed_username), cstr(password));
        unsafe { ffi::okay_account_delete_ready(self.ptr, t.as_ptr(), p.as_ptr(), understood as c_int) == 1 }
    }
    /// Delete the account and its data (the server's delete-account function). [`Account::message`] says what happened.
    pub fn delete(&mut self, typed_username: &str, password: &str, understood: bool) -> Result<()> {
        let (t, p) = (cstr(typed_username), cstr(password));
        check(unsafe { ffi::okay_account_delete(self.ptr, t.as_ptr(), p.as_ptr(), understood as c_int) })
    }

    /// [`Account::set_http`] with a fake server that is safe to ask from any thread (tests that want the app to read on its
    /// own thread give this; a plain `set_http` keeps every request on the thread that made it).
    pub fn set_http_shared(&mut self, f: SharedHttp) -> Result<()> {
        self.set_http(Some(Box::new(move |r: &HttpRequest| f(r))))?;
        self.shared = true;
        Ok(())
    }

    /// The account may be handed to another thread for a while (the engine's own network, or a fake server from
    /// [`Account::set_http_shared`]); a `set_http` fake lives on its own thread and must not move.
    pub fn movable(&self) -> bool {
        self.http.is_none() || self.shared
    }

    /// Send every request to `f` instead of the network (None = the network again).
    pub fn set_http(&mut self, f: Option<HttpFn>) -> Result<()> {
        match f {
            None => {
                check(unsafe { ffi::okay_account_set_http(self.ptr, None, std::ptr::null_mut()) })?;
                self.http = None;
                self.shared = false;
            }
            Some(f) => {
                let mut boxed: Box<HttpFn> = Box::new(f);
                let user = &mut *boxed as *mut HttpFn as *mut c_void;
                check(unsafe { ffi::okay_account_set_http(self.ptr, Some(http_tramp), user) })?;
                self.http = Some(boxed);
                self.shared = false;
            }
        }
        Ok(())
    }
}

/// The C side of an [`HttpFn`] (`user` is a `*mut HttpFn`): okay_account_set_http and the app's updater
/// (launcher_app/updates.rs) pass it with their boxed function.
pub(crate) unsafe extern "C" fn http_tramp(
    user: *mut c_void,
    method: *const c_char,
    url: *const c_char,
    headers: *const c_char,
    body: *const c_char,
    reply: *mut ffi::okay_http_reply,
) {
    let f = &mut *(user as *mut HttpFn);
    let s = |p: *const c_char| if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() };
    let req = HttpRequest {
        method: s(method),
        url: s(url),
        headers: s(headers).split('\n').filter(|l| !l.is_empty()).map(str::to_string).collect(),
        // the whole body (an uploaded file's bytes can hold NUL), read for its length
        body: if body.is_null() {
            String::new()
        } else {
            let n = ffi::okay_http_request_body_size(reply);
            String::from_utf8_lossy(std::slice::from_raw_parts(body as *const u8, n)).into_owned()
        },
    };
    // A panic never crosses into the engine: it becomes "not reached".
    let answer: std::result::Result<_, Box<dyn Any + Send>> = catch_unwind(AssertUnwindSafe(|| f(&req)));
    if let Ok(Some((status, text))) = answer {
        ffi::okay_http_reply_set(reply, status, text.as_ptr() as *const c_char, text.len());
    }
}

impl Drop for Account {
    fn drop(&mut self) {
        unsafe { ffi::okay_account_close(self.ptr) }
    }
}
