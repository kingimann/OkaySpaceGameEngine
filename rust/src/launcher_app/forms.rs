//! What the Profile pages keep between frames and what their buttons do: the sign-in form, the profile editor, friends and
//! invites, and the account's deletion. Each action is one call of [`Account`] (the engine's account service); these types
//! only hold the boxes' text and the last outcome, so their logic is tested against a fake server (rust/tests/account.rs).

use crate::{
    Account, Chat, ChatMessage, ForumPost, ForumSection, ForumThread, Friend, GameServer, Invite, Notification, Profile, ReportKind,
    TextBox,
};

/// Where the sign-in form is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum SignInState {
    /// Waiting for the boxes to be filled in.
    Form,
    /// The last try failed, with the reason in words (the form stays filled in, but for the password).
    Failed(String),
    /// Something worked that is not signing in yet, in words ("Check your email for a reset code.", "Password changed. ...").
    Said(String),
    /// Signed in.
    Done,
}

/// What the sign-in page is for: signing in, making an account, asking for a reset code, or choosing a new password with it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AuthMode {
    SignIn,
    SignUp,
    Forgot,
    Reset,
}

/// A box of the sign-in page.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AuthField {
    Email,
    Username,
    Password,
    Code,
}

/// What Return (a phone keyboard's Next or Go) does in a box: the next box takes the keyboard, or the form is sent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReturnKey {
    Next(AuthField),
    Submit,
}

pub struct SignInForm {
    pub email: TextBox,
    pub password: TextBox,
    /// Making an account: the name others see.
    pub username: TextBox,
    /// Choosing a new password: the code from the reset email.
    pub code: TextBox,
    /// The password is shown as typed (the eye button), not as dots.
    pub show_password: bool,
    pub mode: AuthMode,
    pub state: SignInState,
}

impl Default for SignInForm {
    fn default() -> Self {
        SignInForm {
            email: TextBox::new(256),
            password: TextBox::new(256),
            username: TextBox::new(64),
            code: TextBox::new(16),
            show_password: false,
            mode: AuthMode::SignIn,
            state: SignInState::Form,
        }
    }
}

impl SignInForm {
    /// The boxes of the form in order (Return moves down them).
    pub fn fields(&self) -> &'static [AuthField] {
        match self.mode {
            AuthMode::SignIn => &[AuthField::Email, AuthField::Password],
            AuthMode::SignUp => &[AuthField::Email, AuthField::Username, AuthField::Password],
            AuthMode::Forgot => &[AuthField::Email],
            AuthMode::Reset => &[AuthField::Code, AuthField::Password],
        }
    }
    /// What Return does in box `f`: the next box, or after the last one, send the form.
    pub fn after_return(&self, f: AuthField) -> ReturnKey {
        let fields = self.fields();
        match fields.iter().position(|x| *x == f) {
            Some(i) if i + 1 < fields.len() => ReturnKey::Next(fields[i + 1]),
            _ => ReturnKey::Submit,
        }
    }
    /// Another mode: what the last try said is cleared, the email is kept (the password and the code are not).
    pub fn set_mode(&mut self, m: AuthMode) {
        self.mode = m;
        self.password.clear();
        if m != AuthMode::Reset {
            self.code.clear();
        }
        self.state = SignInState::Form;
    }
    /// The page's heading and the main button's words.
    pub fn title(&self) -> &'static str {
        match self.mode {
            AuthMode::SignIn => "Sign in",
            AuthMode::SignUp => "Create account",
            AuthMode::Forgot => "Reset password",
            AuthMode::Reset => "Choose a new password",
        }
    }
    pub fn button(&self) -> &'static str {
        match self.mode {
            AuthMode::SignIn => "Sign in",
            AuthMode::SignUp => "Create account",
            AuthMode::Forgot => "Send reset code",
            AuthMode::Reset => "Change password",
        }
    }
    /// The main button can be pressed: every box it needs is filled in.
    pub fn can_submit(&self) -> bool {
        self.fields().iter().all(|f| match f {
            AuthField::Email => !self.email.text().trim().is_empty(),
            AuthField::Username => !self.username.text().trim().is_empty(),
            AuthField::Password => !self.password.is_empty(),
            AuthField::Code => !self.code.text().trim().is_empty(),
        })
    }
    /// Send the form: sign in, make the account, ask for the reset code (then the form asks for it), or set the new password
    /// (then back to signing in). The password box is emptied whatever happens (it is never kept).
    pub fn submit(&mut self, account: &mut Account) -> &SignInState {
        if !self.can_submit() {
            self.state = SignInState::Failed(
                match self.mode {
                    AuthMode::SignIn => "Enter your email and password.",
                    AuthMode::SignUp => "Enter your email, a username and a password.",
                    AuthMode::Forgot => "Enter your email.",
                    AuthMode::Reset => "Enter the code from the email and a new password.",
                }
                .into(),
            );
            return &self.state;
        }
        let email = self.email.text().trim().to_string();
        let password = self.password.text();
        let r = match self.mode {
            AuthMode::SignIn => account.sign_in(&email, &password),
            AuthMode::SignUp => account.sign_up(&email, &password, self.username.text().trim()),
            AuthMode::Forgot => account.request_password_reset(&email),
            AuthMode::Reset => account.reset_password(&email, self.code.text().trim(), &password),
        };
        self.password.clear();
        self.state = match (r, self.mode) {
            (Ok(()), AuthMode::SignIn | AuthMode::SignUp) => SignInState::Done,
            (Ok(()), AuthMode::Forgot) => {
                self.mode = AuthMode::Reset;
                SignInState::Said(account.message())
            }
            (Ok(()), AuthMode::Reset) => {
                self.mode = AuthMode::SignIn;
                self.code.clear();
                SignInState::Said(account.message())
            }
            (Err(e), _) => SignInState::Failed(if e.message.is_empty() { "That didn't work. Try again.".into() } else { e.message }),
        };
        &self.state
    }
    /// After signing out: an empty form again, signing in (the email is kept, as a sign-in page does).
    pub fn reset(&mut self) {
        self.password.clear();
        self.code.clear();
        self.show_password = false;
        self.mode = AuthMode::SignIn;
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

/// Messages: the conversation list, the open conversation and the box to write in, and the New group page's picks. Each
/// action is one call of [`Account`] (the launcher's Messages code in the engine).
pub struct Chats {
    pub list: Vec<Chat>,
    /// The unread count over every conversation (the badges on Home, Profile and the tab).
    pub unread: i32,
    /// The list was read since the last change (false = read again before showing).
    pub fresh: bool,
    /// The open conversation (its key is "" when none is open).
    pub open: Chat,
    pub messages: Vec<ChatMessage>,
    /// The open conversation was read (false = read it before showing).
    pub open_fresh: bool,
    pub compose: TextBox,
    /// Scroll the conversation to its newest message for this many more frames.
    pub to_end: u8,
    /// New group: its name and the friends picked (friendship rows).
    pub group_name: TextBox,
    pub picked: Vec<i64>,
    /// The last action's outcome in words ("" after one that worked).
    pub message: String,
}

impl Default for Chats {
    fn default() -> Self {
        Chats {
            list: Vec::new(),
            unread: 0,
            fresh: false,
            open: empty_chat(),
            messages: Vec::new(),
            open_fresh: false,
            compose: TextBox::new(2000),
            to_end: 0,
            group_name: TextBox::new(64),
            picked: Vec::new(),
            message: String::new(),
        }
    }
}

fn empty_chat() -> Chat {
    Chat {
        key: String::new(),
        title: String::new(),
        line: String::new(),
        peer: String::new(),
        when: 0,
        unread: 0,
        group: false,
        members: 0,
        online: false,
    }
}

impl Chats {
    /// Read the conversation list.
    pub fn refresh(&mut self, account: &mut Account) {
        self.message = match account.refresh_chats() {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.list = account.chats();
        self.unread = account.chat_unread();
        self.fresh = true;
    }
    /// Choose a conversation to show (it is read on the page's next frame).
    pub fn choose(&mut self, chat: &Chat) {
        if self.open.key != chat.key {
            self.compose.clear();
            self.messages.clear();
        }
        self.open = chat.clone();
        self.open_fresh = false;
    }
    /// Read the open conversation (and mark it seen: its unread count goes to 0).
    pub fn load_open(&mut self, account: &mut Account) {
        match account.open_chat(&self.open.key) {
            Ok(()) => self.message.clear(),
            Err(e) => self.message = e.message,
        }
        self.after_open(account);
    }
    fn after_open(&mut self, account: &mut Account) {
        self.messages = account.chat_messages();
        self.list = account.chats();
        self.unread = account.chat_unread();
        if let Some(c) = self.list.iter().find(|c| c.key == self.open.key) {
            self.open = c.clone();
        }
        self.open_fresh = true;
        self.to_end = 3; // a few frames: the list's height is known once it is drawn
    }
    /// Send what is in the box; it is emptied when the message went.
    pub fn send(&mut self, account: &mut Account) -> bool {
        let body = self.compose.text();
        if body.trim().is_empty() {
            return false;
        }
        match account.send(&self.open.key, &body) {
            Ok(()) => {
                self.compose.clear();
                self.message.clear();
                self.after_open(account);
                // the list's last line and order change with it
                self.fresh = false;
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
    /// Open the direct chat with a friend.
    pub fn start_with(&mut self, account: &mut Account, friend: &Friend) -> bool {
        match account.chat_with_friend(friend.row) {
            Ok(()) => {
                let mut c = empty_chat();
                c.key = account.current_chat();
                c.title = friend.name.clone();
                c.online = friend.online;
                c.peer = c.key.strip_prefix("d:").unwrap_or("").to_string();
                self.open = c;
                self.compose.clear();
                self.after_open(account);
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
    /// Pick or unpick a friend for a new group.
    pub fn toggle_pick(&mut self, row: i64) {
        if let Some(i) = self.picked.iter().position(|r| *r == row) {
            self.picked.remove(i);
        } else {
            self.picked.push(row);
        }
    }
    /// Make the group with the friends picked and open it.
    pub fn create_group(&mut self, account: &mut Account) -> bool {
        let name = self.group_name.text().trim().to_string();
        match account.create_group(&name, &self.picked) {
            Ok(()) => {
                let mut c = empty_chat();
                c.key = account.current_chat();
                c.group = true;
                c.members = self.picked.len() as i32 + 1;
                c.title = if name.is_empty() { format!("Group of {}", c.members) } else { name };
                self.open = c;
                self.group_name.clear();
                self.picked.clear();
                self.compose.clear();
                self.after_open(account);
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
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
        }
    }
}

impl Forums {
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
            self.threads = account.forum_threads(id);
        }
        self.fresh = true;
    }
    pub fn open_section(&mut self, account: &mut Account, s: &ForumSection) {
        self.section = Some(s.clone());
        self.threads = account.forum_threads(s.id);
    }
    pub fn open_thread(&mut self, t: &ForumThread) {
        if self.thread.as_ref().map(|x| x.id) != Some(t.id) {
            self.reply.clear();
        }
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
    /// Post the reply box's text in the open thread.
    pub fn send_reply(&mut self, account: &mut Account) -> bool {
        let Some(t) = self.thread.clone() else { return false };
        match account.reply(t.id, &self.reply.text()) {
            Ok(()) => {
                self.reply.clear();
                self.posts = account.forum_posts();
                self.message = account.message();
                if let Some(th) = self.thread.as_mut() {
                    th.replies = self.posts.len() as i32;
                }
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
    /// Post a new thread in the open section; the section's list is read again.
    pub fn post_thread(&mut self, account: &mut Account) -> bool {
        let Some(s) = self.section.clone() else { return false };
        match account.start_thread(s.id, self.new_title.text().trim(), self.new_body.text().trim()) {
            Ok(()) => {
                self.new_title.clear();
                self.new_body.clear();
                self.message = account.message();
                self.sections = account.forum_sections();
                self.threads = account.forum_threads(s.id);
                self.section = self.sections.iter().find(|x| x.id == s.id).cloned();
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
}

/// The game server list and its search box.
pub struct Servers {
    pub list: Vec<GameServer>,
    pub fresh: bool,
    pub search: TextBox,
    pub message: String,
}

impl Default for Servers {
    fn default() -> Self {
        Servers { list: Vec::new(), fresh: false, search: TextBox::new(64), message: String::new() }
    }
}

impl Servers {
    pub fn refresh(&mut self, account: &mut Account) {
        self.message = match account.refresh_servers("") {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.list = account.servers();
        self.fresh = true;
    }
    /// The servers the search box lets through.
    pub fn shown(&self) -> Vec<&GameServer> {
        let q = self.search.text();
        self.list.iter().filter(|s| server_matches(s, &q)).collect()
    }
}

/// A server matches a search when its name, game, map or region has every word of it (any case).
pub fn server_matches(s: &GameServer, query: &str) -> bool {
    let hay = format!("{} {} {} {}", s.name, s.game, s.map, s.region).to_lowercase();
    query.to_lowercase().split_whitespace().all(|w| hay.contains(w))
}

/// A server's details in a line: "3 of 8 players · Dunes · EU", with "Full" and "Password" when they apply.
pub fn server_line(s: &GameServer) -> String {
    let mut parts = Vec::new();
    if s.max_players > 0 {
        parts.push(if s.players >= s.max_players {
            format!("Full ({} of {})", s.players, s.max_players)
        } else {
            format!("{} of {} players", s.players, s.max_players)
        });
    } else {
        parts.push(format!("{} player{}", s.players, if s.players == 1 { "" } else { "s" }));
    }
    for x in [&s.map, &s.region] {
        if !x.is_empty() {
            parts.push(x.clone());
        }
    }
    if s.password {
        parts.push("Password".into());
    }
    parts.join(" \u{b7} ")
}

/// What a report is about, as the Report sheet shows it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ReportTarget {
    pub kind: ReportKind,
    pub id: String,
    /// "Sam's message", "the post Welcome", for the sheet's first line.
    pub what: String,
}

/// One choice in the actions sheet (a message, a post, a server or a person tapped).
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Act {
    Report(ReportTarget),
    /// Block a player: their account id ("" = look them up by name), their name ("" when it is not known: a server's
    /// host) and who they are in the row's words ("sam", "the host of Kart Rally 24/7").
    Block {
        id: String,
        name: String,
        shown: String,
    },
    /// Join a game server by its link.
    Join(String),
}

impl Act {
    /// The row's words.
    pub fn label(&self) -> String {
        match self {
            Act::Report(t) => match t.kind {
                ReportKind::Player => "Report this player".into(),
                ReportKind::Message | ReportKind::GroupMessage => "Report this message".into(),
                ReportKind::ForumThread => "Report this post".into(),
                ReportKind::ForumPost => "Report this reply".into(),
                ReportKind::MarketItem => "Report this listing".into(),
            },
            Act::Block { shown, .. } => format!("Block {}", shown),
            Act::Join(_) => "Join this server".into(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn return_moves_down_the_form_then_sends_it() {
        let mut f = SignInForm::default();
        assert_eq!(f.fields(), [AuthField::Email, AuthField::Password]);
        assert_eq!(f.after_return(AuthField::Email), ReturnKey::Next(AuthField::Password));
        assert_eq!(f.after_return(AuthField::Password), ReturnKey::Submit);
        f.set_mode(AuthMode::SignUp);
        assert_eq!(f.after_return(AuthField::Email), ReturnKey::Next(AuthField::Username));
        assert_eq!(f.after_return(AuthField::Username), ReturnKey::Next(AuthField::Password));
        assert_eq!(f.after_return(AuthField::Password), ReturnKey::Submit);
        f.set_mode(AuthMode::Forgot);
        assert_eq!(f.after_return(AuthField::Email), ReturnKey::Submit);
        f.set_mode(AuthMode::Reset);
        assert_eq!(f.after_return(AuthField::Code), ReturnKey::Next(AuthField::Password));
    }

    #[test]
    fn modes_keep_the_email_and_need_their_boxes() {
        let mut f = SignInForm::default();
        assert!(!f.can_submit());
        f.email.set("maya@example.com");
        f.password.set("pw-123");
        assert!(f.can_submit());
        assert_eq!((f.title(), f.button()), ("Sign in", "Sign in"));
        f.state = SignInState::Failed("no".into());
        f.set_mode(AuthMode::SignUp);
        assert_eq!(f.state, SignInState::Form);
        assert!(f.password.is_empty() && f.email.text() == "maya@example.com");
        f.password.set("pw-123");
        assert!(!f.can_submit()); // a username is needed too
        f.username.set("maya");
        assert!(f.can_submit());
        assert_eq!(f.button(), "Create account");
        f.set_mode(AuthMode::Forgot);
        assert!(f.can_submit()); // the email alone
        assert_eq!(f.button(), "Send reset code");
        f.set_mode(AuthMode::Reset);
        assert!(!f.can_submit());
        f.code.set("123456");
        f.password.set("new-pw");
        assert!(f.can_submit());
        f.show_password = true;
        f.reset();
        assert_eq!((f.mode, f.show_password, f.code.is_empty()), (AuthMode::SignIn, false, true));
    }
}
