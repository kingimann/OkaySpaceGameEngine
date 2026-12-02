//! The app's speed, page by page (feature map 17.1.15, "speed"): each page opened in its own run at iPhone size, signed in, against
//! a fake server that answers every list with a few plain rows and waits OKAY_PERF_LATENCY_MS before each answer (a phone on
//! mobile data). Prints a table of the first frame, the slowest frame, the frames that stalled and the requests asked on the
//! frame. Skipped unless OKAY_PERF is set; `scripts/app_speed.sh` runs it (with the painter and scale of a phone).
//! The pages with real sample data (Messages, Forums, Servers; the Market) are timed by `tests/social.rs` and `tests/market.rs`
//! through the same `common::perf` module.
mod common;
use common::perf;
use common::turn;
use okay::HttpRequest;

/// Every list is empty except the account's own (the sign-in); posts and patches are accepted. A plain function, so the
/// app's reading thread may ask it too (`Account::set_http_shared`).
fn reply(r: &HttpRequest) -> Option<(i32, String)> {
    perf::note(r); // the speed runs: logs the request and waits as a slow network does
    if let Some(reply) = common::sign_in_reply(&r.url).or_else(|| common::id_by_name_reply(&r.url)) {
        return Some(reply);
    }
    if r.method == "GET" {
        Some((200, "[]".into()))
    } else {
        Some((201, String::new()))
    }
}

const PAGES: &[&str] = &[
    "home", "games", "create", "messages", "profile", "marketplace", "community", "forums", "servers", "settings", "friends",
    "notifications", "saved", "edit", "storage", "about",
];

#[test]
fn page_speed() {
    if !perf::wanted() {
        return;
    }
    let _t = turn();
    let data = common::data_folder("speed", "pages");
    let config = data.join("config");
    let _gone = common::RemoveOnDrop(data.clone());
    let signed_in = || {
        let mut a = okay::Account::open(Some(&data), Some(&config)).expect("open");
        a.set_http_shared(std::sync::Arc::new(reply)).unwrap();
        common::sign_in(&mut a);
        a
    };
    let runs: Vec<perf::PageRun> = PAGES.iter().map(|p| perf::run_page(signed_in(), &data, &config, p, &[], 40)).collect();
    perf::print_table("pages, empty lists", &runs);
}

/// The touch editor: a 3D project opened, the scene still, the camera orbited by a finger, and Play. Frame times in ms at the
/// size the run is given (OKAY_UI_SCALE=3 for a phone's own pixels). Skipped unless OKAY_PERF is set.
#[test]
fn editor_speed() {
    if !perf::wanted() {
        return;
    }
    let _t = turn();
    let data = common::data_folder("speed", "editor");
    let config = data.join("config");
    let _gone = common::RemoveOnDrop(data.clone());
    let dir = okay::Launcher::open(Some(&data)).unwrap().create_project("Speed Game", None).unwrap();
    let dir = dir.to_string_lossy().to_string();
    let signed_in = || {
        let mut a = okay::Account::open(Some(&data), Some(&config)).expect("open");
        a.set_http_shared(std::sync::Arc::new(reply)).unwrap();
        common::sign_in(&mut a);
        a
    };
    let stats = |v: &[f64]| {
        let mut s = v.to_vec();
        s.sort_by(|a, b| a.partial_cmp(b).unwrap());
        let n = s.len().max(1);
        (s.get(n / 2).copied().unwrap_or(0.0), s.get(n * 95 / 100).copied().unwrap_or(0.0), s.last().copied().unwrap_or(0.0))
    };
    println!("\n== touch editor ==");
    println!("{:<28} {:>8} {:>8} {:>8} {:>8} {:>8}", "what", "open ms", "1st ms", "median", "p95", "worst");
    for (what, steps, extra) in [
        ("project opened, scene still", "", vec![]),
        ("orbiting with a finger", "", vec!["--drag", "800,1200,300,900,30,150"]),
        ("Play", "play", vec![]),
    ] {
        std::env::set_var("OKAY_APP_EDITOR", steps);
        let mut args = vec!["--project", dir.as_str()];
        args.extend(extra);
        let r = perf::run_page(signed_in(), &data, &config, "", &args, 160);
        let (m, p, w) = stats(&r.frames[r.frames.len().min(10)..]);
        println!("{:<28} {:>8.0} {:>8.0} {:>8.1} {:>8.1} {:>8.1}   (RSS {:.0} MB)", what, r.open_ms, r.first_ms, m, p, w, r.rss_mb);
    }
}

/// The reading thread asks the server for exactly what the frame used to ask for, page by page: the same requests, as many.
#[test]
fn reading_thread_asks_the_same() {
    let _t = turn();
    let data = common::data_folder("speed", "same");
    let config = data.join("config");
    let _gone = common::RemoveOnDrop(data.clone());
    let sorted = |run: &perf::PageRun| {
        let mut v: Vec<String> = run.requests.iter().map(|r| r.1.clone()).collect();
        v.sort();
        v
    };
    for page in ["friends", "messages", "forums", "marketplace", "create", "profile", "edit", "community", "servers"] {
        // the frame reads (a fake that stays on its thread: the app cannot hand the account to another thread)
        let mut a = okay::Account::open(Some(&data), Some(&config)).expect("open");
        a.set_http(Some(Box::new(|r: &HttpRequest| reply(r)))).unwrap();
        common::sign_in(&mut a);
        let inline = perf::run_page(a, &data, &config, page, &[], 60);
        // the reading thread reads (a fake that any thread may ask)
        let mut b = okay::Account::open(Some(&data), Some(&config)).expect("open");
        b.set_http_shared(std::sync::Arc::new(reply)).unwrap();
        common::sign_in(&mut b);
        let threaded = perf::run_page(b, &data, &config, page, &[], 60);
        assert!(!inline.requests.is_empty(), "{}", page);
        assert_eq!(sorted(&inline), sorted(&threaded), "{}", page);
    }
}
