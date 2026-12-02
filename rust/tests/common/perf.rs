//! Timing the app page by page (the speed work): every page of the app is opened in its own run at iPhone size with a fake
//! server that can wait `OKAY_PERF_LATENCY_MS` before each answer (a phone on mobile data), and each frame is timed. The numbers
//! (first frame, slowest frame, requests asked, the frames that stalled) print as a table. Skipped unless OKAY_PERF is set.
//! Run: `scripts/app_speed.sh` (it sets the size, the painter and the display).
#![allow(dead_code)]
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::Mutex;
use std::time::{Duration, Instant};

static FRAME: AtomicUsize = AtomicUsize::new(0);
static ARMED: AtomicUsize = AtomicUsize::new(0);
static BLOCKED_NS: AtomicU64 = AtomicU64::new(0);
static LOG: Mutex<Vec<(usize, String)>> = Mutex::new(Vec::new());

/// The fake server's wait before each answer, in milliseconds (OKAY_PERF_LATENCY_MS, 0 when not set).
pub fn latency_ms() -> u64 {
    std::env::var("OKAY_PERF_LATENCY_MS").ok().and_then(|v| v.parse().ok()).unwrap_or(0)
}

/// The timing runs are wanted (OKAY_PERF is set).
pub fn wanted() -> bool {
    std::env::var("OKAY_PERF").is_ok()
}

/// Called for every request the account sends (from `open_account`): logged against the frame it came in, and answered after the
/// latency while a run is on.
pub fn note(r: &okay::HttpRequest) {
    if ARMED.load(Ordering::Relaxed) == 0 {
        return;
    }
    let t = Instant::now();
    let ms = latency_ms();
    if ms > 0 {
        std::thread::sleep(Duration::from_millis(ms));
    }
    BLOCKED_NS.fetch_add(t.elapsed().as_nanos() as u64, Ordering::Relaxed);
    let short = r.url.split("/rest/v1/").nth(1).or_else(|| r.url.split("/auth/v1/").nth(1)).unwrap_or(&r.url);
    LOG.lock().unwrap().push((FRAME.load(Ordering::Relaxed), format!("{} {}", r.method, short.split('?').next().unwrap_or(short))));
}

/// Resident memory in MB: (now, the most so far), from /proc (0 where there is none).
pub fn rss_mb() -> (f64, f64) {
    let s = std::fs::read_to_string("/proc/self/status").unwrap_or_default();
    let kb = |key: &str| s.lines().find(|l| l.starts_with(key)).and_then(|l| l.split_whitespace().nth(1)).and_then(|v| v.parse::<f64>().ok()).unwrap_or(0.0);
    (kb("VmRSS:") / 1024.0, kb("VmHWM:") / 1024.0)
}

/// What one page's run measured.
pub struct PageRun {
    pub page: String,
    /// Opening the window and the app (before the first frame), ms.
    pub open_ms: f64,
    pub first_ms: f64,
    pub worst_ms: f64,
    /// The usual frame once it has settled (the middle one of the last ten), ms.
    pub still_ms: f64,
    /// The frames that took over 50 ms, and the time they took together.
    pub long_frames: usize,
    pub stalled_ms: f64,
    pub requests: Vec<(usize, String)>,
    /// From the start of the run to the end of the last frame that asked something: the data is on screen after this.
    pub settled_ms: f64,
    pub frames: Vec<f64>,
    pub rss_mb: f64,
}

/// Open the app on `page` (a `--page` name; "" for the app's own first page) with `account` and time `frames` frames.
pub fn run_page(
    account: okay::Account,
    data: &std::path::Path,
    config: &std::path::Path,
    page: &str,
    extra: &[&str],
    frames: usize,
) -> PageRun {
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
    ]
    .iter()
    .map(|s| s.to_string())
    .collect();
    if !page.is_empty() {
        args.extend(["--page".to_string(), page.to_string()]);
    }
    args.extend(extra.iter().map(|s| s.to_string()));
    LOG.lock().unwrap().clear();
    BLOCKED_NS.store(0, Ordering::Relaxed);
    FRAME.store(0, Ordering::Relaxed);
    ARMED.store(1, Ordering::Relaxed);
    let t0 = Instant::now();
    let mut r = okay::launcher_app::start_with_account(args, account).expect("start").expect("a window");
    let open_ms = t0.elapsed().as_secs_f64() * 1000.0;
    let mut times = Vec::new();
    let mut settled = open_ms;
    // at least `frames` frames, then on until half a second has passed with no new request (the data is on screen), at most 20 s
    let mut quiet = 0;
    let mut i = 0;
    while i < frames || (quiet < 30 && t0.elapsed().as_secs() < 20) {
        FRAME.store(i + 1, Ordering::Relaxed);
        i += 1;
        let before = LOG.lock().unwrap().len();
        let t = Instant::now();
        if !r.frame() {
            break;
        }
        times.push(t.elapsed().as_secs_f64() * 1000.0);
        if LOG.lock().unwrap().len() > before {
            settled = t0.elapsed().as_secs_f64() * 1000.0;
            quiet = 0;
        } else {
            quiet += 1;
        }
    }
    ARMED.store(0, Ordering::Relaxed);
    let requests = LOG.lock().unwrap().clone();
    let long: Vec<f64> = times.iter().copied().filter(|t| *t > 50.0).collect();
    PageRun {
        page: if page.is_empty() { "(first page)".into() } else { page.to_string() },
        open_ms,
        first_ms: times.first().copied().unwrap_or(0.0),
        worst_ms: times.iter().copied().fold(0.0, f64::max),
        still_ms: {
            let mut last: Vec<f64> = times.iter().rev().take(10).copied().collect();
            last.sort_by(|a, b| a.partial_cmp(b).unwrap());
            last.get(last.len() / 2).copied().unwrap_or(0.0)
        },
        long_frames: long.len(),
        stalled_ms: long.iter().sum(),
        requests,
        settled_ms: settled,
        frames: times,
        rss_mb: rss_mb().0,
    }
}

/// Print a table of runs: one line a page.
pub fn print_table(title: &str, runs: &[PageRun]) {
    println!("\n== {} (fake server wait {} ms a request) ==", title, latency_ms());
    println!("{:<14} {:>8} {:>8} {:>8} {:>8} {:>5} {:>10} {:>5} {:>10} {:>7}", "page", "open ms", "1st ms", "still ms", "worst ms", ">50ms", "stalled ms", "reqs", "settled ms", "RSS MB");
    for r in runs {
        println!(
            "{:<14} {:>8.1} {:>8.1} {:>8.1} {:>8.1} {:>5} {:>10.0} {:>5} {:>10.0} {:>7.0}",
            r.page,
            r.open_ms,
            r.first_ms,
            r.still_ms,
            r.worst_ms,
            r.long_frames,
            r.stalled_ms,
            r.requests.len(),
            r.settled_ms,
            r.rss_mb
        );
    }
    let (_, peak) = rss_mb();
    println!("peak RSS {:.0} MB", peak);
    if std::env::var("OKAY_PERF_REQUESTS").is_ok() {
        for r in runs {
            for (f, u) in &r.requests {
                println!("  {} frame {}: {}", r.page, f, u);
            }
        }
    }
}
