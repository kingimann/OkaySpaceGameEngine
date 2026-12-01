//! What the Profile pages keep between frames and what their buttons do: the sign-in form, the profile editor, friends and
//! invites, and the account's deletion. Each action is one call of [`Account`] (the engine's account service); these types
//! only hold the boxes' text and the last outcome, so their logic is tested against a fake server (rust/tests/account.rs).

use crate::{Account, Friend, Invite, Notification, Profile, TextBox};

/// Where the sign-in form is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum SignInState {
    /// Waiting for an email and a password.
    Form,
    /// The last try failed, with the reason in words (the form stays filled in, but for the password).
    Failed(String),
    /// Signed in.
    Done,
}

pub struct SignInForm {
    pub email: TextBox,
    pub password: TextBox,
    pub state: SignInState,
}

impl Default for SignInForm {
    fn default() -> Self {
        SignInForm { email: TextBox::new(256), password: TextBox::new(256), state: SignInState::Form }
    }
}

impl SignInForm {
    /// "Sign in" can be pressed: an email (or username) and a password are there.
    pub fn can_submit(&self) -> bool {
        !self.email.text().trim().is_empty() && !self.password.is_empty()
    }
    /// Sign in. The password box is emptied whatever happens (it is never kept).
    pub fn submit(&mut self, account: &mut Account) -> &SignInState {
        if !self.can_submit() {
            self.state = SignInState::Failed("Enter your email and password.".into());
            return &self.state;
        }
        let r = account.sign_in(self.email.text().trim(), &self.password.text());
        self.password.clear();
        self.state = match r {
            Ok(()) => SignInState::Done,
            Err(e) => SignInState::Failed(if e.message.is_empty() { "Sign-in failed.".into() } else { e.message }),
        };
        &self.state
    }
    /// After signing out: an empty form again (the email is kept, as a sign-in page does).
    pub fn reset(&mut self) {
        self.password.clear();
        self.state = SignInState::Form;
    }
}

/// The profile editor: the boxes, filled from the server once.
pub struct ProfileForm {
    pub name: TextBox,
    pub bio: TextBox,
    pub avatar: TextBox,
    /// What the server had when the form was filled (None = not read yet, or it could not be read).
    pub loaded: Option<Profile>,
    /// The last load's or save's outcome in words.
    pub message: String,
}

impl Default for ProfileForm {
    fn default() -> Self {
        ProfileForm { name: TextBox::new(64), bio: TextBox::new(512), avatar: TextBox::new(512), loaded: None, message: String::new() }
    }
}

impl ProfileForm {
    /// Fill the boxes from the server.
    pub fn load(&mut self, account: &mut Account) -> bool {
        match account.profile() {
            Ok(p) => {
                self.name.set(&p.display_name);
                self.bio.set(&p.bio);
                self.avatar.set(&p.avatar_url);
                self.loaded = Some(p);
                self.message.clear();
                true
            }
            Err(e) => {
                self.loaded = None;
                self.message = e.message;
                false
            }
        }
    }
    /// The boxes differ from what was loaded.
    pub fn changed(&self) -> bool {
        match &self.loaded {
            Some(p) => p.display_name != self.name.text() || p.bio != self.bio.text() || p.avatar_url != self.avatar.text(),
            None => false,
        }
    }
    /// An avatar must be an https address (or nothing): the app shows only pictures it can fetch safely.
    pub fn avatar_ok(&self) -> bool {
        let a = self.avatar.text();
        let a = a.trim();
        a.is_empty() || (a.starts_with("https://") && !a.contains(char::is_whitespace))
    }
    /// Save what changed; only the changed fields are sent.
    pub fn save(&mut self, account: &mut Account) -> bool {
        let Some(old) = self.loaded.clone() else {
            self.message = "The profile was not read yet.".into();
            return false;
        };
        if !self.avatar_ok() {
            self.message = "The picture must be an https:// address.".into();
            return false;
        }
        let (n, b, a) = (self.name.text(), self.bio.text(), self.avatar.text().trim().to_string());
        let pick = |new: &str, was: &str| if new != was { Some(new.to_string()) } else { None };
        let (pn, pb, pa) = (pick(&n, &old.display_name), pick(&b, &old.bio), pick(&a, &old.avatar_url));
        if pn.is_none() && pb.is_none() && pa.is_none() {
            self.message = "Nothing changed.".into();
            return true;
        }
        match account.set_profile(pn.as_deref(), pb.as_deref(), pa.as_deref()) {
            Ok(()) => {
                self.loaded = Some(Profile { display_name: n, bio: b, avatar_url: a, friend_code: old.friend_code });
                self.message = "Profile saved.".into();
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
}

/// Friends, requests, invites and the notification feed, read together.
#[derive(Default)]
pub struct Social {
    pub friends: Vec<Friend>,
    pub invites: Vec<Invite>,
    pub notifications: Vec<Notification>,
    pub add: Option<TextBox>,
    /// The last action's outcome in words.
    pub message: String,
    /// Read from the server since the last change (false = read again before showing).
    pub fresh: bool,
}

impl Social {
    /// Read everything from the server (and the feed file).
    pub fn refresh(&mut self, account: &mut Account) {
        let mut words = Vec::new();
        if let Err(e) = account.refresh_friends() {
            words.push(e.message);
        }
        if let Err(e) = account.refresh_invites() {
            words.push(e.message);
        }
        let _ = account.refresh_notifications();
        self.friends = account.friends();
        self.invites = account.invites();
        self.notifications = account.notifications();
        self.message = words.join(" ");
        self.fresh = true;
    }
    /// Requests sent to me.
    pub fn incoming(&self) -> Vec<&Friend> {
        self.friends.iter().filter(|f| f.pending && f.incoming).collect()
    }
    pub fn unread(&self) -> usize {
        self.notifications.iter().filter(|n| !n.read).count()
    }
    fn after(&mut self, account: &mut Account, r: crate::Result<()>) -> bool {
        let ok = r.is_ok();
        let said = account.message();
        self.refresh(account);
        self.message = match r {
            Ok(()) => said,
            Err(e) => e.message,
        };
        ok
    }
    pub fn accept(&mut self, account: &mut Account, row: i64) -> bool {
        let r = account.accept_friend(row);
        self.after(account, r)
    }
    pub fn decline(&mut self, account: &mut Account, row: i64) -> bool {
        let r = account.decline_friend(row);
        self.after(account, r)
    }
    pub fn request(&mut self, account: &mut Account, who: &str) -> bool {
        let r = account.request_friend(who.trim());
        self.after(account, r)
    }
    pub fn respond(&mut self, account: &mut Account, id: i64, accept: bool) -> bool {
        let r = account.respond_invite(id, accept);
        self.after(account, r)
    }
    pub fn mark_all_read(&mut self, account: &mut Account) {
        let _ = account.mark_read(None);
        self.notifications = account.notifications();
    }
    pub fn clear_all(&mut self, account: &mut Account) {
        let _ = account.clear_notification(None);
        self.notifications = account.notifications();
    }
}

/// The account's deletion: the username typed again, the password, and "I understand" ticked (Apple asks that an app that
/// makes accounts can delete them, guideline 5.1.1(v)).
pub struct DeleteForm {
    pub typed: TextBox,
    pub password: TextBox,
    pub understood: bool,
    /// The outcome: (deleted, the words to show).
    pub result: Option<(bool, String)>,
}

impl Default for DeleteForm {
    fn default() -> Self {
        DeleteForm { typed: TextBox::new(128), password: TextBox::new(256), understood: false, result: None }
    }
}

impl DeleteForm {
    /// "Delete my account" may be pressed.
    pub fn ready(&self, account: &Account) -> bool {
        account.delete_ready(&self.typed.text(), &self.password.text(), self.understood)
    }
    /// Ask the server to delete the account. The password box is emptied whatever happens.
    pub fn submit(&mut self, account: &mut Account) -> bool {
        let r = account.delete(&self.typed.text(), &self.password.text(), self.understood);
        self.password.clear();
        let ok = r.is_ok();
        self.result = Some((ok, account.message()));
        if ok {
            self.typed.clear();
            self.understood = false;
        }
        ok
    }
}
