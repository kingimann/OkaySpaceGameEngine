//! The account through the engine's account service, against a fake Supabase server (Account::set_http: no request leaves the
//! process): the sign-in form's states, the session kept and forgotten, the profile read and saved (only what changed is
//! sent), a friend request accepted and declined, an invite answered, the notification feed (notifications.cfg) with the
//! requests and invites in it, and deleting the account (refused until confirmed; a server without the function; a real
//! deletion signs out). Also the Editor section's model on the editor's own commands.
use okay::launcher_app::editor::EditorView;
use okay::launcher_app::forms::{DeleteForm, ProfileForm, SignInForm, SignInState, Social};
use okay::{Account, ErrorKind, HttpRequest};
use std::cell::RefCell;
use std::fs;
use std::path::PathBuf;
use std::rc::Rc;
use std::sync::Mutex;

/// A token whose subject is "u-me" and that expires in 2100 (header and body base64url, as a JWT has them).
const TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiJ1LW1lIiwiZXhwIjo0MTAyNDQ0ODAwfQ.sig";

/// The engine's account service and editor are process-wide in places: these tests take turns.
static ONE_AT_A_TIME: Mutex<()> = Mutex::new(());
fn turn() -> std::sync::MutexGuard<'static, ()> {
    ONE_AT_A_TIME.lock().unwrap_or_else(|p| p.into_inner())
}

#[derive(Default)]
struct Server {
    password: String,
    display: String,
    bio: String,
    avatar: String,
    /// friendships: (id, requester, addressee, status)
    friendships: Vec<(i64, String, String, String)>,
    invite_status: String,
    delete_answer: (i32, String),
    log: Vec<HttpRequest>,
}

fn profile_of(s: &Server, id: &str) -> String {
    let (user, display, bio, avatar, code) = match id {
        "u-me" => ("maya", s.display.as_str(), s.bio.as_str(), s.avatar.as_str(), "MAYA42"),
        "u-sam" => ("sam", "Sam", "", "", "SAM111"),
        "u-lee" => ("lee", "", "", "", "LEE222"),
        _ => return "[]".into(),
    };
    format!(
        r#"[{{"username":"{}","friend_code":"{}","display_name":"{}","bio":"{}","avatar_url":"{}","playing":"","last_seen":null}}]"#,
        user, code, display, bio, avatar
    )
}

fn field(body: &str, key: &str) -> Option<String> {
    let k = format!("\"{}\":\"", key);
    let at = body.find(&k)? + k.len();
    Some(body[at..].split('"').next()?.to_string())
}

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    s.log.push(r.clone());
    let u = r.url.as_str();
    if u.contains("/auth/v1/token?grant_type=password") {
        return Some(if r.body.contains(&format!("\"password\":\"{}\"", s.password)) {
            (200, format!(r#"{{"access_token":"{}","refresh_token":"r1","user":{{"user_metadata":{{"username":"maya"}}}}}}"#, TOKEN))
        } else {
            (400, r#"{"error_description":"Invalid login credentials"}"#.into())
        });
    }
    if u.contains("/auth/v1/user") {
        return Some((200, r#"{"id":"u-me"}"#.into()));
    }
    if u.contains("/functions/v1/delete-account") {
        return Some(s.delete_answer.clone());
    }
    if u.contains("/rpc/respond_invite") {
        s.invite_status = if r.body.contains("\"p_accept\":true") { "accepted" } else { "declined" }.into();
        return Some((200, format!("\"{}\"", s.invite_status)));
    }
    if u.contains("/rest/v1/game_invites") {
        let status = if s.invite_status.is_empty() { "pending" } else { s.invite_status.as_str() };
        return Some((
            200,
            format!(
                r#"[{{"id":3,"sender":"u-lee","recipient":"u-me","kind":"party","title":"Moss crew","link":"P-1","status":"{}","created_at":"2026-12-01T10:00:00Z","expires_at":"2099-01-01T00:00:00Z"}}]"#,
                status
            ),
        ));
    }
    if u.contains("/rest/v1/friendships") {
        match r.method.as_str() {
            "GET" => {
                let rows: Vec<String> = s
                    .friendships
                    .iter()
                    .map(|(id, a, b, st)| format!(r#"{{"id":{},"requester":"{}","addressee":"{}","status":"{}"}}"#, id, a, b, st))
                    .collect();
                return Some((200, format!("[{}]", rows.join(","))));
            }
            "PATCH" => {
                for f in s.friendships.iter_mut() {
                    if u.contains(&format!("id=eq.{}", f.0)) {
                        f.3 = "accepted".into();
                    }
                }
                return Some((204, String::new()));
            }
            "DELETE" => {
                s.friendships.retain(|f| !u.contains(&format!("id=eq.{}", f.0)));
                return Some((204, String::new()));
            }
            _ => {
                s.friendships.push((9, "u-me".into(), "u-lee".into(), "pending".into()));
                return Some((201, String::new()));
            }
        }
    }
    if u.contains("/rest/v1/profiles") {
        if r.method == "PATCH" {
            if let Some(v) = field(&r.body, "display_name") {
                s.display = v;
            }
            if let Some(v) = field(&r.body, "bio") {
                s.bio = v;
            }
            if let Some(v) = field(&r.body, "avatar_url") {
                s.avatar = v;
            }
            return Some((204, String::new()));
        }
        if r.method == "POST" {
            return Some((201, String::new()));
        }
        if u.contains("select=id&") {
            // the id of a username
            for (name, id) in [("maya", "u-me"), ("sam", "u-sam"), ("lee", "u-lee")] {
                if u.contains(&format!("username=eq.{}", name)) {
                    return Some((200, format!(r#"[{{"id":"{}"}}]"#, id)));
                }
            }
            return Some((200, "[]".into()));
        }
        for id in ["u-me", "u-sam", "u-lee"] {
            if u.contains(&format!("id=eq.{}", id)) {
                return Some((200, profile_of(s, id)));
            }
        }
        return Some((200, "[]".into()));
    }
    Some((404, "{}".into()))
}

struct Fixture {
    data: PathBuf,
    config: PathBuf,
    server: Rc<RefCell<Server>>,
}

impl Fixture {
    fn new(tag: &str) -> Fixture {
        let data = std::env::temp_dir().join(format!("okay_rust_account_{}_{}", tag, std::process::id()));
        let _ = fs::remove_dir_all(&data);
        fs::create_dir_all(&data).unwrap();
        // The launcher's own way to name the account server: two one-line files in the data folder.
        fs::write(data.join("account_server.txt"), "https://fake.supabase.test\n").unwrap();
        fs::write(data.join("account_apikey.txt"), "anon-key\n").unwrap();
        let config = data.join("config");
        let server = Rc::new(RefCell::new(Server {
            password: "pw-123".into(),
            display: "Maya".into(),
            bio: "Builds moss games".into(),
            friendships: vec![(7, "u-sam".into(), "u-me".into(), "pending".into()), (8, "u-me".into(), "u-lee".into(), "accepted".into())],
            delete_answer: (404, "{}".into()),
            ..Default::default()
        }));
        Fixture { data, config, server }
    }
    fn open(&self) -> Account {
        let mut a = Account::open(Some(&self.data), Some(&self.config)).expect("open");
        let s = self.server.clone();
        a.set_http(Some(Box::new(move |r: &HttpRequest| answer(&mut s.borrow_mut(), r)))).unwrap();
        a
    }
    fn sent(&self, method: &str, part: &str) -> Vec<HttpRequest> {
        self.server.borrow().log.iter().filter(|r| r.method == method && r.url.contains(part)).cloned().collect()
    }
}

impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.data);
    }
}

fn signed_in(fx: &Fixture) -> Account {
    let mut a = fx.open();
    let mut form = SignInForm::default();
    form.email.set("maya@example.com");
    form.password.set("pw-123");
    assert_eq!(form.submit(&mut a), &SignInState::Done);
    a
}

#[test]
fn sign_in_states_and_the_saved_session() {
    let _t = turn();
    let fx = Fixture::new("signin");
    let mut a = fx.open();
    assert!(a.online());
    assert!(!a.signed_in());
    assert_eq!(a.username(), "");

    let mut form = SignInForm::default();
    assert!(!form.can_submit());
    assert_eq!(form.submit(&mut a), &SignInState::Failed("Enter your email and password.".into()));
    assert!(fx.server.borrow().log.is_empty(), "nothing is sent for an empty form");

    form.email.set("maya@example.com");
    form.password.set("wrong-pw");
    assert!(form.can_submit());
    match form.submit(&mut a) {
        SignInState::Failed(why) => assert!(why.contains("Invalid login credentials"), "{}", why),
        s => panic!("{:?}", s),
    }
    assert!(form.password.is_empty(), "the password is never kept");
    assert_eq!(form.email.text(), "maya@example.com");
    assert!(!a.signed_in());

    form.password.set("pw-123");
    assert_eq!(form.submit(&mut a), &SignInState::Done);
    assert!(a.signed_in());
    assert_eq!(a.username(), "maya");
    assert!(a.message().contains("maya"), "{}", a.message());
    // The request carried the project's key, never the password in a header.
    let sent = fx.sent("POST", "grant_type=password");
    assert_eq!(sent.len(), 2);
    assert!(sent[1].headers.iter().any(|h| h == "apikey: anon-key"), "{:?}", sent[1].headers);
    assert!(!sent[1].headers.iter().any(|h| h.contains("pw-123")));

    // The session is kept: a new Account on the same folders is signed in, and keep_alive asks the server.
    drop(a);
    let mut again = fx.open();
    assert!(again.signed_in());
    assert!(again.keep_alive());
    again.sign_out().unwrap();
    assert!(!again.signed_in());
    assert!(!fx.config.join("session.txt").exists());
    assert!(!fx.open().signed_in());
    form.reset();
    assert_eq!(form.state, SignInState::Form);
}

#[test]
fn not_reached_is_said_in_words() {
    let _t = turn();
    let fx = Fixture::new("offline");
    let mut a = Account::open(Some(&fx.data), Some(&fx.config)).unwrap();
    a.set_http(Some(Box::new(|_: &HttpRequest| None))).unwrap();
    let e = a.sign_in("maya@example.com", "pw-123").unwrap_err();
    assert!(e.message.to_lowercase().contains("reach"), "{}", e.message);
    // Signed out, the server-only calls refuse without sending anything.
    assert_eq!(a.profile().unwrap_err().kind(), ErrorKind::Refused);
    assert_eq!(a.refresh_friends().unwrap_err().kind(), ErrorKind::Refused);
}

#[test]
fn profile_edit_sends_only_what_changed() {
    let _t = turn();
    let fx = Fixture::new("profile");
    let mut a = signed_in(&fx);
    let mut form = ProfileForm::default();
    assert!(!form.save(&mut a), "not read yet");
    assert!(form.load(&mut a));
    let p = form.loaded.clone().unwrap();
    assert_eq!((p.display_name.as_str(), p.bio.as_str(), p.friend_code.as_str()), ("Maya", "Builds moss games", "MAYA42"));
    assert!(!form.changed());
    let before = fx.sent("PATCH", "/rest/v1/profiles").len();
    assert!(form.save(&mut a));
    assert_eq!(form.message, "Nothing changed.");
    assert_eq!(fx.sent("PATCH", "/rest/v1/profiles").len(), before);

    form.avatar.set("http://not-safe.example/a.png");
    assert!(!form.avatar_ok());
    assert!(!form.save(&mut a));
    form.avatar.set("");
    form.bio.set("Makes moss and kart games");
    assert!(form.changed());
    assert!(form.save(&mut a), "{}", form.message);
    assert_eq!(form.message, "Profile saved.");
    let patches = fx.sent("PATCH", "/rest/v1/profiles");
    assert_eq!(patches.len(), before + 1, "one field changed: one request");
    assert!(patches.last().unwrap().body.contains("\"bio\":\"Makes moss and kart games\""));
    assert_eq!(fx.server.borrow().bio, "Makes moss and kart games");
    assert_eq!(a.profile().unwrap().bio, "Makes moss and kart games");
    assert!(!form.changed());
}

#[test]
fn friend_requests_invites_and_notifications() {
    let _t = turn();
    let fx = Fixture::new("social");
    let mut a = signed_in(&fx);
    let mut social = Social::default();
    social.refresh(&mut a);
    assert!(social.fresh);
    let incoming = social.incoming();
    assert_eq!(incoming.len(), 1);
    assert_eq!((incoming[0].name.as_str(), incoming[0].row), ("Sam", 7));
    assert_eq!(incoming[0].line, "Wants to be your friend");
    let lee = social.friends.iter().find(|f| f.username == "lee").unwrap();
    assert!(!lee.pending);
    // The invite, worded by the engine's ViewInvite, with the sender's name from the friend list.
    assert_eq!(social.invites.len(), 1);
    assert!(social.invites[0].text.contains("lee invited you"), "{}", social.invites[0].text);
    assert!(social.invites[0].can_accept);
    // The bell: one line for the request, one for the invite, saved in the launcher's notifications.cfg.
    let keys: Vec<&str> = social.notifications.iter().map(|n| n.key.as_str()).collect();
    assert!(keys.contains(&"friend-requests") && keys.contains(&"invite:3"), "{:?}", keys);
    assert_eq!(social.unread(), 2);
    let cfg = fs::read_to_string(fx.data.join("notifications.cfg")).unwrap();
    assert!(cfg.contains("friend-requests") && cfg.contains("1 person wants to be your friend."), "{}", cfg);

    // Accept the request: a PATCH of that row, and Sam is a friend now.
    assert!(social.accept(&mut a, 7), "{}", social.message);
    let p = fx.sent("PATCH", "/rest/v1/friendships");
    assert_eq!(p.len(), 1);
    assert!(p[0].url.contains("id=eq.7") && p[0].body.contains("\"status\":\"accepted\""), "{:?}", p[0]);
    assert!(social.incoming().is_empty());
    assert!(social.friends.iter().any(|f| f.username == "sam" && !f.pending));
    assert!(!social.notifications.iter().any(|n| n.key == "friend-requests"), "the request line goes once it is answered");

    // A new request from someone else, declined: a DELETE of that row.
    fx.server.borrow_mut().friendships.push((11, "u-lee".into(), "u-me".into(), "pending".into()));
    social.refresh(&mut a);
    assert_eq!(social.incoming().len(), 1);
    assert!(social.decline(&mut a, 11));
    assert!(fx.sent("DELETE", "/rest/v1/friendships").iter().any(|r| r.url.contains("id=eq.11")));
    assert!(social.incoming().is_empty());

    // Answer the invite.
    assert!(social.respond(&mut a, 3, true), "{}", social.message);
    assert!(fx.sent("POST", "/rpc/respond_invite")[0].body.contains("\"p_id\":3"));
    assert!(!social.invites[0].can_accept);

    // Ask someone to be friends.
    assert!(social.request(&mut a, "lee"));
    assert!(fx.sent("POST", "/rest/v1/friendships").last().unwrap().body.contains("u-lee"));

    // Read and clear the feed; the marks are kept in the file.
    social.mark_all_read(&mut a);
    assert_eq!(social.unread(), 0);
    social.clear_all(&mut a);
    assert!(social.notifications.is_empty());
    assert!(fs::read_to_string(fx.data.join("notifications.cfg")).unwrap().contains("x\t"));
}

#[test]
fn deleting_the_account() {
    let _t = turn();
    let fx = Fixture::new("delete");
    let mut a = signed_in(&fx);
    let mut form = DeleteForm::default();
    assert!(!form.ready(&a));
    form.typed.set("MAYA ");
    form.password.set("pw-123");
    assert!(!form.ready(&a), "not until 'I understand' is ticked");
    form.understood = true;
    assert!(form.ready(&a), "the username in any case, spaces trimmed");
    form.typed.set("sam");
    assert!(!form.ready(&a));
    assert!(!form.submit(&mut a));
    assert!(fx.sent("POST", "delete-account").is_empty(), "nothing is sent unless confirmed");

    // A server without the function: nothing deleted, still signed in, the honest words.
    form.typed.set("maya");
    form.password.set("pw-123");
    assert!(!form.submit(&mut a));
    let (ok, words) = form.result.clone().unwrap();
    assert!(!ok && words.contains("not set up on this server"), "{}", words);
    assert!(a.signed_in());
    assert!(form.password.is_empty());
    let call = fx.sent("POST", "/functions/v1/delete-account");
    assert_eq!(call.len(), 1);
    assert!(call[0].body.contains("\"confirm_username\":\"maya\"") && call[0].body.contains("\"password\":\"pw-123\""));
    assert!(call[0].headers.iter().any(|h| h.starts_with("Authorization: Bearer ")), "identity is the bearer token");

    // The real thing: deleted and signed out.
    fx.server.borrow_mut().delete_answer = (200, r#"{"ok":true}"#.into());
    form.password.set("pw-123");
    assert!(form.submit(&mut a));
    let (ok, words) = form.result.clone().unwrap();
    assert!(ok && words.contains("deleted"), "{}", words);
    assert!(!a.signed_in());
    assert!(!fx.open().signed_in());
}

#[test]
fn the_editor_section_edits_through_the_editors_commands() {
    let _t = turn();
    let dir = std::env::temp_dir().join(format!("okay_rust_editor_view_{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    let mut v = EditorView::default();
    v.open(None).expect("an empty scene");
    assert!(v.is_open());
    let start = v.rows.len();
    assert!(!v.can_undo);
    assert!(v.add("cube"), "{}", v.message);
    assert_eq!(v.message, "Added a cube.");
    assert_eq!(v.rows.len(), start + 1);
    let cube = v.rows.iter().find(|r| r.name == "Cube").expect("a Cube row").id.clone();
    assert_eq!(v.selected.as_deref(), Some(cube.as_str()), "a new object is selected");
    assert!(v.can_undo);
    assert!(v.add("empty"));
    let empty = v.rows.iter().find(|r| r.name == "GameObject").unwrap().id.clone();
    assert!(v.select(&cube));
    assert_eq!(v.selected.as_deref(), Some(cube.as_str()));
    assert!(v.delete_selected(), "{}", v.message);
    assert!(v.rows.iter().all(|r| r.id != cube));
    assert!(v.undo());
    assert!(v.rows.iter().any(|r| r.id == cube), "undo brings it back");
    assert!(v.can_redo);
    assert!(v.redo());
    assert!(v.rows.iter().all(|r| r.id != cube));
    assert!(v.rows.iter().any(|r| r.id == empty));
    assert!(!v.select("no-such-id"));
    v.close();
    assert!(!v.is_open());
    let _ = fs::remove_dir_all(&dir);
}
