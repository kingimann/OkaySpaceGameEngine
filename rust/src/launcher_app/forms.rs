//! What the Profile pages keep between frames and what their buttons do: the sign-in form, the profile editor, friends and
//! invites, and the account's deletion. Each action is one call of [`Account`] (the engine's account service); these types
//! only hold the boxes' text and the last outcome, so their logic is tested against a fake server (rust/tests/account.rs).

use crate::{
    Account, Blocked, Chat, ChatMark, ChatMessage, ForumPost, ForumSection, ForumThread, Friend, GameServer, Invite, Member, MessageKind,
    Notification, Profile, ReportKind, Starred, TextBox,
};
use std::collections::HashMap;

/// Which conversations the list shows (the chips over it).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ChatFilter {
    /// Every conversation that is not archived.
    All,
    Unread,
    Groups,
    /// Chats with one person.
    Direct,
    Archived,
}

impl ChatFilter {
    pub const ALL: [ChatFilter; 5] = [ChatFilter::All, ChatFilter::Unread, ChatFilter::Groups, ChatFilter::Direct, ChatFilter::Archived];
    pub fn label(self) -> &'static str {
        match self {
            ChatFilter::All => "All",
            ChatFilter::Unread => "Unread",
            ChatFilter::Groups => "Groups",
            ChatFilter::Direct => "One to one",
            ChatFilter::Archived => "Archived",
        }
    }
    /// Does the list show `c` under this filter?
    pub fn shows(self, c: &Chat) -> bool {
        match self {
            ChatFilter::Archived => c.archived,
            _ if c.archived => false,
            ChatFilter::All => true,
            ChatFilter::Unread => c.unread > 0 || c.marked_unread,
            ChatFilter::Groups => c.group,
            ChatFilter::Direct => !c.group,
        }
    }
}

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
    /// The message the box answers (a quote over the box), or the message of mine it changes (the box holds its words).
    pub reply: Option<ChatMessage>,
    pub editing: Option<ChatMessage>,
    /// The message held down (the long-press menu's).
    pub pressed: Option<ChatMessage>,
    /// Messages: the search box over the list. A conversation: its own search (`finding`: the box is shown).
    pub search: TextBox,
    pub find: TextBox,
    pub finding: bool,
    /// The picture shown full screen (a file on this device).
    pub viewer: Option<String>,
    /// When the open conversation was last looked at for news, and when "typing" was last sent (seconds on the app's clock).
    pub polled_at: f64,
    pub typed_at: f64,
    /// The other person is typing (a direct chat), as the last look read it.
    pub peer_typing: bool,
    /// An older page exists.
    pub has_older: bool,
    /// A group's people, the rename box, and the file box (a desktop: a file's path).
    pub members: Vec<Member>,
    pub rename: TextBox,
    pub file_path: TextBox,
    /// Settings > Blocked people.
    pub blocked: Vec<Blocked>,
    pub blocked_fresh: bool,
    /// A bubble held down: its message id, when and where the press started, and whether its menu already opened.
    pub hold: Option<(i64, f64, f32, f32, bool)>,
    /// The conversation's height last frame, and its height before an older page was added (to keep the same message
    /// under the reader); the top was left since the last older page (reaching it again reads the next one).
    pub chat_h: f32,
    pub older_from: Option<f32>,
    pub older_armed: bool,
    /// The list's filter chip.
    pub filter: ChatFilter,
    /// What was written in each conversation's box and not sent (kept while the app runs; the box is filled again on return).
    pub drafts: HashMap<String, String>,
    /// Choosing messages (a tap picks or unpicks one); the ones picked, by id.
    pub selecting: bool,
    pub selected: Vec<i64>,
    /// The messages to forward (the Forward sheet picks where to).
    pub forwarding: Vec<i64>,
    /// The message whose details the Info sheet shows.
    pub info: Option<ChatMessage>,
    /// Saved messages (on this device).
    pub starred: Vec<Starred>,
}

/// How often an open conversation is looked at for new messages, typing and Seen (seconds).
pub const POLL_SECS: f64 = 4.0;
/// How often "typing" is sent while the box has words (seconds; the server counts it fresh for 6).
pub const TYPING_SECS: f64 = 3.0;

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
            reply: None,
            editing: None,
            pressed: None,
            search: TextBox::new(64),
            find: TextBox::new(64),
            finding: false,
            viewer: None,
            polled_at: 0.0,
            typed_at: 0.0,
            peer_typing: false,
            has_older: false,
            members: Vec::new(),
            rename: TextBox::new(64),
            file_path: TextBox::new(1024),
            blocked: Vec::new(),
            blocked_fresh: false,
            hold: None,
            chat_h: 0.0,
            older_from: None,
            older_armed: false,
            filter: ChatFilter::All,
            drafts: HashMap::new(),
            selecting: false,
            selected: Vec::new(),
            forwarding: Vec::new(),
            info: None,
            starred: Vec::new(),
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
        pinned: false,
        muted: false,
        marked_unread: false,
        owner: false,
        archived: false,
    }
}

/// The words of what a person did, or why it failed.
fn said(account: &Account, r: crate::Result<()>) -> String {
    match r {
        Ok(()) => account.message(),
        Err(e) => e.message,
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
            self.keep_draft();
            self.compose.clear();
            if let Some(d) = self.drafts.get(&chat.key) {
                self.compose.set(d);
            }
            self.selecting = false;
            self.selected.clear();
            self.messages.clear();
            self.reply = None;
            self.editing = None;
            self.finding = false;
            self.find.clear();
            self.peer_typing = false;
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
        self.has_older = account.has_older_messages();
        self.peer_typing = account.peer_typing();
        self.list = account.chats();
        self.unread = account.chat_unread();
        if let Some(c) = self.list.iter().find(|c| c.key == self.open.key) {
            self.open = c.clone();
        }
        self.open_fresh = true;
        self.to_end = 3; // a few frames: the list's height is known once it is drawn
    }
    /// Send what is in the box (as an answer when a message is being replied to; the new words of a message being changed);
    /// it is emptied when that worked.
    pub fn send(&mut self, account: &mut Account) -> bool {
        let body = self.compose.text();
        if body.trim().is_empty() {
            return false;
        }
        let r = if let Some(m) = self.editing.clone() {
            account.edit_message(m.id, &body)
        } else {
            let to = self.reply.as_ref().map(|m| m.id).unwrap_or(0);
            account.send_reply(&self.open.key, &body, to)
        };
        match r {
            Ok(()) => {
                let edited = self.editing.is_some();
                self.compose.clear();
                self.message.clear();
                self.reply = None;
                self.editing = None;
                self.messages = account.chat_messages();
                if !edited {
                    self.after_open(account);
                }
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
    /// Answer a message: its quote goes over the box.
    pub fn start_reply(&mut self, m: &ChatMessage) {
        self.editing = None;
        self.reply = Some(m.clone());
    }
    /// Change one of my messages: its words go into the box.
    pub fn start_edit(&mut self, m: &ChatMessage) {
        self.reply = None;
        self.compose.set(&m.body);
        self.editing = Some(m.clone());
    }
    /// Stop answering or changing (the box is emptied after a change).
    pub fn cancel_compose(&mut self) {
        if self.editing.take().is_some() {
            self.compose.clear();
        }
        self.reply = None;
    }
    /// Add my reaction `key` to a message, or take it back when I left it already. The outcome's words ("" when it worked).
    pub fn toggle_reaction(&mut self, account: &mut Account, id: i64, key: &str) -> String {
        let mine = self.messages.iter().find(|m| m.id == id).is_some_and(|m| m.my_reactions.iter().any(|k| k == key));
        let r = account.react(id, key, !mine);
        self.messages = account.chat_messages();
        match r {
            Ok(()) => String::new(),
            Err(e) => e.message,
        }
    }
    /// Take one of my messages back for everyone.
    pub fn delete(&mut self, account: &mut Account, id: i64) -> String {
        let r = account.delete_message(id);
        let words = said(account, r);
        self.messages = account.chat_messages();
        if self.reply.as_ref().is_some_and(|m| m.id == id) || self.editing.as_ref().is_some_and(|m| m.id == id) {
            self.cancel_compose();
        }
        self.fresh = false;
        words
    }
    /// Read the page before the oldest message held: true when messages were added.
    pub fn older(&mut self, account: &mut Account) -> bool {
        if !self.has_older {
            return false;
        }
        let before = self.messages.len();
        if let Err(e) = account.older_messages() {
            self.message = e.message;
        }
        self.messages = account.chat_messages();
        self.has_older = account.has_older_messages();
        self.messages.len() > before
    }
    /// Every [`POLL_SECS`] while a conversation is open: what changed (true when the conversation shown changed). Sends "typing"
    /// every [`TYPING_SECS`] while the box has words (a direct chat).
    pub fn tick(&mut self, account: &mut Account, now: f64) -> bool {
        if self.open.key.is_empty() || !self.open_fresh {
            return false;
        }
        if !self.open.group && !self.compose.text().trim().is_empty() && self.editing.is_none() && now - self.typed_at >= TYPING_SECS {
            self.typed_at = now;
            let _ = account.typing();
        }
        if now - self.polled_at < POLL_SECS {
            return false;
        }
        self.polled_at = now;
        let changed = account.poll_chat().unwrap_or(false);
        if changed {
            let was_last = self.messages.last().map(|m| m.id);
            self.messages = account.chat_messages();
            self.has_older = account.has_older_messages();
            if self.messages.last().map(|m| m.id) != was_last {
                self.to_end = 3; // a new message: to the end
                self.fresh = false;
            }
        }
        self.peer_typing = account.peer_typing();
        changed
    }
    /// The list as the search box filters it (every word in the name or the last line, any case).
    pub fn shown_list(&self) -> Vec<Chat> {
        let q = self.search.text();
        self.list
            .iter()
            .filter(|c| self.filter.shows(c) && super::chattext::matches(&format!("{} {}", c.title, c.line), "", &q))
            .cloned()
            .collect()
    }
    /// Keep what is in the box as the open conversation's draft (an empty box forgets it; a message being changed is not one).
    pub fn keep_draft(&mut self) {
        if self.open.key.is_empty() || self.editing.is_some() {
            return;
        }
        let t = self.compose.text();
        if t.trim().is_empty() {
            self.drafts.remove(&self.open.key);
        } else {
            self.drafts.insert(self.open.key.clone(), t);
        }
    }
    /// The draft of a conversation, if any.
    pub fn draft_of(&self, key: &str) -> Option<&str> {
        self.drafts.get(key).map(|s| s.as_str()).filter(|s| !s.trim().is_empty())
    }
    /// Pick or unpick a message while choosing several.
    pub fn toggle_selected(&mut self, id: i64) {
        if let Some(i) = self.selected.iter().position(|x| *x == id) {
            self.selected.remove(i);
        } else {
            self.selected.push(id);
        }
    }
    /// Stop choosing messages.
    pub fn end_selecting(&mut self) {
        self.selecting = false;
        self.selected.clear();
    }
    /// Take the picked messages back for everyone (only mine can be); the words of what happened.
    pub fn delete_selected(&mut self, account: &mut Account) -> String {
        let ids: Vec<i64> = self.selected.clone();
        let mine: Vec<i64> = ids.iter().copied().filter(|id| self.messages.iter().any(|m| m.id == *id && m.mine)).collect();
        if mine.is_empty() {
            return "Only your own messages can be deleted for everyone.".into();
        }
        let mut done = 0;
        let mut last = String::new();
        for id in &mine {
            match account.delete_message(*id) {
                Ok(()) => done += 1,
                Err(e) => last = e.message,
            }
        }
        self.messages = account.chat_messages();
        self.end_selecting();
        self.fresh = false;
        let skipped = ids.len() - mine.len();
        let mut words = format!("Deleted {} message{} for everyone.", done, if done == 1 { "" } else { "s" });
        if skipped > 0 {
            words += &format!(" {} from others stayed (only your own can be deleted).", skipped);
        }
        if !last.is_empty() {
            words = format!("{} {}", words, last);
        }
        words
    }
    /// Copy text of the picked messages, oldest first, one per line ("sender: words").
    pub fn selected_text(&self) -> String {
        self.messages
            .iter()
            .filter(|m| self.selected.contains(&m.id))
            .map(|m| {
                let words = match m.kind {
                    MessageKind::Image => m.media_url.clone(),
                    MessageKind::File => format!("{} {}", m.file_name, m.media_url),
                    _ => m.body.clone(),
                };
                format!("{}: {}", m.sender, words)
            })
            .collect::<Vec<_>>()
            .join("\n")
    }
    /// Forward the messages waiting in `forwarding` to `to_key`, oldest first; the words of what happened.
    pub fn forward_to(&mut self, account: &mut Account, to_key: &str) -> String {
        let ids: Vec<i64> = self.messages.iter().filter(|m| self.forwarding.contains(&m.id)).map(|m| m.id).collect();
        let mut done = 0;
        let mut last = String::new();
        for id in ids {
            match account.forward_message(id, to_key) {
                Ok(()) => done += 1,
                Err(e) => last = e.message,
            }
        }
        self.forwarding.clear();
        self.end_selecting();
        self.fresh = false;
        if done == 0 {
            return if last.is_empty() { "Nothing was forwarded.".into() } else { last };
        }
        format!("Forwarded {} message{}.", done, if done == 1 { "" } else { "s" })
    }
    /// Pin or unpin a message for everyone in the chat.
    pub fn pin(&mut self, account: &mut Account, id: i64, on: bool) -> String {
        let r = account.pin_message(id, on);
        let words = said(account, r);
        self.messages = account.chat_messages();
        words
    }
    /// Save a message on this device, or forget it.
    pub fn star(&mut self, account: &mut Account, id: i64, on: bool) -> String {
        let r = account.star_message(id, on);
        let words = said(account, r);
        self.messages = account.chat_messages();
        words
    }
    /// Read the saved messages.
    pub fn load_starred(&mut self, account: &mut Account) {
        self.starred = account.starred();
    }
    /// The open conversation's messages as its search filters them (all while it is not searching).
    pub fn shown_messages(&self) -> Vec<ChatMessage> {
        let q = self.find.text();
        if !self.finding || q.trim().is_empty() {
            return self.messages.clone();
        }
        self.messages
            .iter()
            .filter(|m| {
                let words = match m.kind {
                    MessageKind::File => m.file_name.clone(),
                    MessageKind::Image => "photo picture".to_string(),
                    _ => m.body.clone(),
                };
                super::chattext::matches(&words, &m.sender, &q)
            })
            .cloned()
            .collect()
    }
    /// Pin, mute or mark unread a conversation; the list is read back sorted.
    pub fn set_mark(&mut self, account: &mut Account, key: &str, mark: ChatMark, on: bool) -> String {
        let r = account.set_chat_mark(key, mark, on);
        let words = said(account, r);
        self.list = account.chats();
        self.unread = account.chat_unread();
        if let Some(c) = self.list.iter().find(|c| c.key == self.open.key) {
            self.open = c.clone();
        }
        words
    }
    /// Read the open group's people.
    pub fn load_members(&mut self, account: &mut Account) {
        self.message = match account.refresh_members(&self.open.key) {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.members = account.members();
    }
    /// Rename the open group to what is in the rename box.
    pub fn rename_group(&mut self, account: &mut Account) -> String {
        let name = self.rename.text().trim().to_string();
        let r = account.rename_group(&self.open.key, &name);
        let ok = r.is_ok();
        let words = said(account, r);
        if ok {
            self.list = account.chats();
            if let Some(c) = self.list.iter().find(|c| c.key == self.open.key) {
                self.open = c.clone();
            }
            self.fresh = false;
        }
        words
    }
    /// Add a friend to the open group, or take someone out (the group's owner).
    pub fn add_member(&mut self, account: &mut Account, row: i64) -> String {
        let r = account.add_to_group(&self.open.key, row);
        let words = said(account, r);
        self.members = account.members();
        self.fresh = false;
        words
    }
    pub fn remove_member(&mut self, account: &mut Account, id: &str) -> String {
        let r = account.remove_from_group(&self.open.key, id);
        let words = said(account, r);
        self.members = account.members();
        self.fresh = false;
        words
    }
    /// Leave the open group: true when I left (the conversation is closed).
    pub fn leave_group(&mut self, account: &mut Account) -> (bool, String) {
        let r = account.leave_group(&self.open.key);
        let ok = r.is_ok();
        let words = said(account, r);
        if ok {
            self.open = empty_chat();
            self.messages.clear();
            self.list = account.chats();
            self.unread = account.chat_unread();
        }
        (ok, words)
    }
    /// Send a picture or a file from this device (its path).
    pub fn send_file(&mut self, account: &mut Account, path: &str) -> String {
        let r = account.send_file(&self.open.key, path.trim());
        let ok = r.is_ok();
        let words = said(account, r);
        if ok {
            self.file_path.clear();
            self.after_open(account);
            self.fresh = false;
        }
        words
    }
    /// Read the people I blocked.
    pub fn load_blocked(&mut self, account: &mut Account) {
        self.blocked = account.blocked();
        self.blocked_fresh = true;
    }
    /// Unblock someone (their chats come back on the next read of the list).
    pub fn unblock(&mut self, account: &mut Account, id: &str) -> String {
        let r = account.unblock(id);
        let words = said(account, r);
        self.blocked = account.blocked();
        self.fresh = false;
        words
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
