//! What the account tests share (tests/account.rs, tests/social.rs): a fake sign-in token, the lock that makes them take
//! turns, a data folder that names the fake account server the launcher's way, and reading a value out of a request's JSON.
#![allow(dead_code)]
use std::fs;
use std::path::PathBuf;
use std::sync::Mutex;

pub mod perf;

/// A token whose subject is "u-me" and that expires in 2100 (header and body base64url, as a JWT has them).
pub const TOKEN: &str = "eyJhbGciOiJub25lIn0.eyJzdWIiOiJ1LW1lIiwiZXhwIjo0MTAyNDQ0ODAwfQ.sig";

/// The engine's account service and editor are process-wide in places: these tests take turns.
static ONE_AT_A_TIME: Mutex<()> = Mutex::new(());
pub fn turn() -> std::sync::MutexGuard<'static, ()> {
    ONE_AT_A_TIME.lock().unwrap_or_else(|p| p.into_inner())
}

/// An empty data folder for one test (`kind` and `tag` name it), with the launcher's own way to name the account server: two
/// one-line files in it.
pub fn data_folder(kind: &str, tag: &str) -> PathBuf {
    let data = std::env::temp_dir().join(format!("okay_rust_{}_{}_{}", kind, tag, std::process::id()));
    let _ = fs::remove_dir_all(&data);
    fs::create_dir_all(&data).unwrap();
    fs::write(data.join("account_server.txt"), "https://fake.supabase.test\n").unwrap();
    fs::write(data.join("account_apikey.txt"), "anon-key\n").unwrap();
    data
}

/// A string value in a request's JSON body.
pub fn field(body: &str, key: &str) -> Option<String> {
    let k = format!("\"{}\":\"", key);
    let at = body.find(&k)? + k.len();
    Some(body[at..].split('"').next()?.to_string())
}

/// The account of a data folder, its requests answered by `answer` (a fake server) instead of the network.
pub fn open_account(
    data: &std::path::Path,
    config: &std::path::Path,
    answer: impl FnMut(&okay::HttpRequest) -> Option<(i32, String)> + 'static,
) -> okay::Account {
    let mut a = okay::Account::open(Some(data), Some(config)).expect("open");
    let mut answer = answer;
    a.set_http(Some(Box::new(move |r: &okay::HttpRequest| {
        perf::note(r); // the speed runs (tests/common/perf.rs): logs the request and waits as a slow network does; idle otherwise
        answer(r)
    })))
    .unwrap();
    a
}

/// Sign in as maya (password pw-123) through the app's sign-in form.
pub fn sign_in(a: &mut okay::Account) {
    let mut form = okay::launcher_app::forms::SignInForm::default();
    form.email.set("maya@example.com");
    form.password.set("pw-123");
    assert_eq!(form.submit(a), &okay::launcher_app::forms::SignInState::Done);
}

/// Now in unix seconds.
pub fn now() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs() as i64
}

/// Unix seconds as the server writes them ("2026-12-01T10:00:00Z"): whole years, then whole months, then the day.
pub fn iso(t: i64) -> String {
    let leap = |y: i64| (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    let (mut days, secs) = (t.div_euclid(86400), t.rem_euclid(86400));
    let mut y = 1970;
    while days >= if leap(y) { 366 } else { 365 } {
        days -= if leap(y) { 366 } else { 365 };
        y += 1;
    }
    let lengths = [31, if leap(y) { 29 } else { 28 }, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
    let mut m = 0;
    while days >= lengths[m] {
        days -= lengths[m];
        m += 1;
    }
    format!("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", y, m + 1, days + 1, secs / 3600, secs % 3600 / 60, secs % 60)
}

/// The fake server's answer to maya's sign-in (her token, a refresh token, her username).
pub fn signed_in_answer() -> (i32, String) {
    (200, format!(r#"{{"access_token":"{}","refresh_token":"r1","user":{{"user_metadata":{{"username":"maya"}}}}}}"#, TOKEN))
}

/// A number value in a request's JSON body.
pub fn number(body: &str, key: &str) -> Option<i64> {
    let k = format!("\"{}\":", key);
    let at = body.find(&k)? + k.len();
    body[at..].split([',', '}']).next()?.trim().parse().ok()
}

/// The requests in `log` with this method whose address holds `part`.
pub fn sent(log: &[okay::HttpRequest], method: &str, part: &str) -> Vec<okay::HttpRequest> {
    log.iter().filter(|r| r.method == method && r.url.contains(part)).cloned().collect()
}

/// A test's folder, removed when the test ends.
pub struct RemoveOnDrop(pub PathBuf);
impl Drop for RemoveOnDrop {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

/// Draw the app at iPhone size (390 x 844 points, a notch and a home bar) for `frames` frames with `account` and the `extra`
/// arguments, and save the picture to `shot`.
pub fn phone_shot(
    account: okay::Account,
    data: &std::path::Path,
    config: &std::path::Path,
    shot: &std::path::Path,
    frames: u32,
    extra: &[&str],
) {
    phone_shot_paced(account, data, config, shot, frames, extra, 0);
}

/// [`phone_shot`] with a real pause of `pause_ms` after each frame (for answers that come back in real time: server pings).
pub fn phone_shot_paced(
    account: okay::Account,
    data: &std::path::Path,
    config: &std::path::Path,
    shot: &std::path::Path,
    frames: u32,
    extra: &[&str],
    pause_ms: u64,
) {
    let frames = frames.to_string();
    // OKAY_SHOT_SIZE=820x1180 draws another size (the UI audit's tablet pictures); the default is an iPhone's
    let size = std::env::var("OKAY_SHOT_SIZE").unwrap_or_else(|_| "390x844".into());
    let mut args: Vec<String> = [
        "--data",
        &data.to_string_lossy(),
        "--config",
        &config.to_string_lossy(),
        "--size",
        &size,
        "--safe-area",
        "0,47,0,34",
        "--frame-time",
        "16",
        "--frames",
        &frames,
        "--screenshot",
        &shot.to_string_lossy(),
    ]
    .iter()
    .map(|s| s.to_string())
    .collect();
    args.extend(extra.iter().map(|s| s.to_string()));
    let mut r = okay::launcher_app::start_with_account(args, account).expect("start").expect("a window");
    while r.frame() {
        if pause_ms > 0 {
            std::thread::sleep(std::time::Duration::from_millis(pause_ms));
        }
    }
    assert_eq!(r.code, 0);
    assert!(shot.exists(), "{}", shot.display());
}

/// The people of the fake servers (tests/social.rs, tests/market.rs): my account id and three others'.
pub const ME: &str = "11111111-1111-4111-8111-111111111111";
pub const SAM: &str = "22222222-2222-4222-8222-222222222222";
pub const LEE: &str = "33333333-3333-4333-8333-333333333333";
pub const TROLL: &str = "44444444-4444-4444-8444-444444444444";

/// A fake server's answer to the password sign-in (maya, with [`TOKEN`]); None for any other request.
pub fn sign_in_reply(url: &str) -> Option<(i32, String)> {
    url.contains("/auth/v1/token?grant_type=password")
        .then(|| (200, format!(r#"{{"access_token":"{}","refresh_token":"r1","user":{{"user_metadata":{{"username":"maya"}}}}}}"#, TOKEN)))
}

/// A fake server's answer to "the id of username X" (profiles?select=id&username=eq.X): maya, sam, lee and troll are known.
/// None when the request is not that one.
pub fn id_by_name_reply(url: &str) -> Option<(i32, String)> {
    if !url.contains("/rest/v1/profiles") || !url.contains("select=id&") {
        return None;
    }
    for (name, id) in [("maya", ME), ("sam", SAM), ("lee", LEE), ("troll", TROLL)] {
        if url.contains(&format!("username=eq.{}", name)) {
            return Some((200, format!(r#"[{{"id":"{}"}}]"#, id)));
        }
    }
    Some((200, "[]".into()))
}

/// A fake server's blocks table: a POST adds to `blocked` (id, name), a GET lists it.
pub fn blocks_reply(blocked: &mut Vec<(String, String)>, r: &okay::HttpRequest) -> (i32, String) {
    if r.method == "POST" {
        let id = field(&r.body, "blocked").unwrap_or_default();
        let name = field(&r.body, "blocked_name").unwrap_or_default();
        blocked.push((id, name));
        return (201, String::new());
    }
    let rows: Vec<String> = blocked.iter().map(|(id, n)| format!(r#"{{"blocked":"{}","blocked_name":"{}"}}"#, id, n)).collect();
    (200, format!("[{}]", rows.join(",")))
}

/// A data folder, its config folder and a fake server `S` that `answer` answers for; the folder goes when it is dropped.
pub struct Fixture<S: 'static> {
    pub data: PathBuf,
    pub config: PathBuf,
    pub server: std::rc::Rc<std::cell::RefCell<S>>,
    answer: fn(&mut S, &okay::HttpRequest) -> Option<(i32, String)>,
}

impl<S: 'static> Fixture<S> {
    pub fn new(kind: &str, tag: &str, server: S, answer: fn(&mut S, &okay::HttpRequest) -> Option<(i32, String)>) -> Fixture<S> {
        let data = data_folder(kind, tag);
        let config = data.join("config");
        Fixture { data, config, server: std::rc::Rc::new(std::cell::RefCell::new(server)), answer }
    }
    /// The account, its requests answered by the fake server, not signed in.
    pub fn account(&self) -> okay::Account {
        let (s, answer) = (self.server.clone(), self.answer);
        open_account(&self.data, &self.config, move |r: &okay::HttpRequest| answer(&mut s.borrow_mut(), r))
    }
    /// The account, signed in as maya.
    pub fn signed_in(&self) -> okay::Account {
        let mut a = self.account();
        sign_in(&mut a);
        a
    }
}

impl<S> Drop for Fixture<S> {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.data);
    }
}
