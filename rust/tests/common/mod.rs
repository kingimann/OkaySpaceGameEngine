//! What the account tests share (tests/account.rs, tests/social.rs): a fake sign-in token, the lock that makes them take
//! turns, a data folder that names the fake account server the launcher's way, and reading a value out of a request's JSON.
#![allow(dead_code)]
use std::fs;
use std::path::PathBuf;
use std::sync::Mutex;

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
    a.set_http(Some(Box::new(answer))).unwrap();
    a
}

/// Sign in as maya (password pw-123) through the app's sign-in form.
pub fn sign_in(a: &mut okay::Account) {
    let mut form = okay::launcher_app::forms::SignInForm::default();
    form.email.set("maya@example.com");
    form.password.set("pw-123");
    assert_eq!(form.submit(a), &okay::launcher_app::forms::SignInState::Done);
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
    let frames = frames.to_string();
    let mut args: Vec<String> = [
        "--data",
        &data.to_string_lossy(),
        "--config",
        &config.to_string_lossy(),
        "--size",
        "390x844",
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
    while r.frame() {}
    assert_eq!(r.code, 0);
    assert!(shot.exists(), "{}", shot.display());
}
