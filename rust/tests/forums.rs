//! The forums and the game servers through the engine's account (the launcher's own code), against a fake Supabase server
//! (Account::set_http: no request leaves the process) and, for the pings, small UDP answerers on this machine that speak the
//! server query (engine/src/Net/ServerQuery.cpp's packets): votes and taking them back, sorting and searching, editing my post,
//! joining a section, a moderator's pin and remove, a forum author's profile; the server list pinged without waiting, who is
//! playing, favourites and servers played before in servers.cfg. With OKAY_SHOT_DIR set, `forum_and_server_pictures` draws the
//! new pages at iPhone size into that folder (never the repository).
mod common;
use common::{field, turn, TOKEN};
use okay::launcher_app::forums::{sort_threads, Forums, ThreadSort, Writing};
use okay::launcher_app::servers::{ServerFilter, Servers};
use okay::{Account, FriendState, HttpRequest, Ping};
use std::cell::RefCell;
use std::fs;
use std::net::UdpSocket;
use std::path::PathBuf;
use std::rc::Rc;
use std::thread;
use std::time::Duration;

const ME: &str = "11111111-1111-4111-8111-111111111111";
const SAM: &str = "22222222-2222-4222-8222-222222222222";
const LEE: &str = "33333333-3333-4333-8333-333333333333";

fn now() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs() as i64
}

/// Unix seconds as the server writes them.
fn iso(t: i64) -> String {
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

struct Thread {
    id: i64,
    section: i64,
    author: (&'static str, &'static str),
    title: String,
    body: String,
    when: i64,
    pinned: bool,
    locked: bool,
}
struct Post {
    id: i64,
    thread: i64,
    author: (&'static str, &'static str),
    body: String,
    when: i64,
}

#[derive(Default)]
struct Server {
    threads: Vec<Thread>,
    posts: Vec<Post>,
    /// (kind:id, voter, value)
    votes: Vec<(String, String, i32)>,
    edited: Vec<i64>,
    joined: Vec<i64>,
    servers: String,
    next: i64,
}

impl Server {
    fn sample() -> Server {
        let t = now();
        let th = |id, section, author, title: &str, body: &str, when, pinned, locked| Thread {
            id,
            section,
            author,
            title: title.into(),
            body: body.into(),
            when,
            pinned,
            locked,
        };
        let sam = ("sam", SAM);
        let lee = ("lee", LEE);
        let me = ("maya", ME);
        let po = |id, thread, author, body: &str, when| Post { id, thread, author, body: body.into(), when };
        let mut votes = Vec::new();
        for (k, n) in [("thread:3", 14), ("thread:2", 6), ("thread:1", 22), ("thread:5", 3), ("post:10", 4), ("post:12", 2)] {
            for i in 0..n {
                votes.push((k.to_string(), format!("voter{}", i), 1));
            }
        }
        Server {
            threads: vec![
                th(
                    1,
                    0,
                    sam,
                    "Welcome to the OkaySpace forums",
                    "Say hi and tell us what you are making. Be kind; report anything that is not.",
                    t - 9 * 86400,
                    true,
                    false,
                ),
                th(
                    2,
                    0,
                    lee,
                    "How do I light a night scene?",
                    "My scene is too dark on phones. I tried a point light but the shadows look wrong.",
                    t - 7200,
                    false,
                    false,
                ),
                th(
                    3,
                    3,
                    sam,
                    "Desert map for Star Arena",
                    "Made it in an evening. Dunes, a canyon and two bases. Feedback welcome!",
                    t - 86400,
                    false,
                    false,
                ),
                th(4, 3, me, "Snow map (work in progress)", "Trees next. Pictures soon.", t - 3 * 3600, false, false),
                th(5, 3, lee, "Rules for map posts", "One map per post, say which game it is for.", t - 20 * 86400, true, true),
                th(6, 4, lee, "Build fails on my phone", "", t - 1800, false, false),
            ],
            posts: vec![
                po(10, 3, lee, "The canyon is great. The north base spawns too close to the edge though.", t - 80000),
                po(
                    11,
                    3,
                    me,
                    "> lee: The canyon is great.\n@lee thanks! I moved the spawn. Notes: https://example.com/desert-map",
                    t - 3600,
                ),
                po(12, 3, sam, "Fixed in version 2, thanks @maya and @lee.", t - 600),
                po(13, 2, sam, "Add a point light near the player and turn the ambient up a little.", t - 6000),
                po(14, 2, me, "Baking the lights helped me on phones too.", t - 3000),
            ],
            votes,
            next: 100,
            ..Default::default()
        }
    }
}

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    let u = r.url.as_str();
    let m = r.method.as_str();
    let rows = r.headers.iter().any(|h| h.contains("return=representation"));
    let id_in = |key: &str| u.split(key).nth(1).and_then(|x| x.split('&').next()).and_then(|x| x.parse::<i64>().ok()).unwrap_or(-1);
    if u.contains("/auth/v1/token?grant_type=password") {
        return Some((
            200,
            format!(r#"{{"access_token":"{}","refresh_token":"r1","user":{{"user_metadata":{{"username":"maya"}}}}}}"#, TOKEN),
        ));
    }
    if u.contains("/rest/v1/profiles") {
        if u.contains("select=id&") {
            for (name, id) in [("maya", ME), ("sam", SAM), ("lee", LEE)] {
                if u.contains(&format!("username=eq.{}", name)) {
                    return Some((200, format!(r#"[{{"id":"{}"}}]"#, id)));
                }
            }
            return Some((200, "[]".into()));
        }
        if u.contains(LEE) {
            return Some((
                200,
                format!(
                    r#"[{{"id":"{}","username":"lee","display_name":"Lee","bio":"I make maps for Star Arena and Kart Rally. Ask me about lighting.","status":"","playing":"Star Arena","last_seen":"{}","created_at":"{}","verified":false}}]"#,
                    LEE,
                    iso(now() - 30),
                    iso(now() - 200 * 86400)
                ),
            ));
        }
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/friendships") {
        if u.contains(LEE) {
            return Some((200, "[]".into()));
        }
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/rpc/profile_friend_count") {
        return Some((200, "12".into()));
    }
    if u.contains("/rest/v1/blocks") || u.contains("/rest/v1/game_invites") || u.contains("forum_section_bans") {
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/rpc/my_role_rank") {
        return Some((200, "0".into()));
    }
    if u.contains("/rest/v1/forum_sections") {
        return Some((
            200,
            format!(
                r#"[{{"id":3,"slug":"maps","name":"Maps and levels","description":"Share what you built and get feedback.","rules":"","color":3,"owner":"{}"}},{{"id":4,"slug":"help","name":"Help","description":"Stuck? Ask here.","rules":"","color":9,"owner":"{}"}}]"#,
                SAM, SAM
            ),
        ));
    }
    if u.contains("/rest/v1/rpc/forum_section_counts") {
        return Some((200, r#"[{"section_id":3,"members":41,"threads":3},{"section_id":4,"members":17,"threads":1}]"#.into()));
    }
    if u.contains("/rest/v1/forum_section_members") {
        if m == "POST" {
            s.joined.push(4);
            return Some((201, String::new()));
        }
        if m == "DELETE" {
            s.joined.clear();
            return Some((204, String::new()));
        }
        let mut v = vec![r#"{"section_id":3,"role":"moderator"}"#.to_string()];
        for j in &s.joined {
            v.push(format!(r#"{{"section_id":{},"role":"member"}}"#, j));
        }
        return Some((200, format!("[{}]", v.join(","))));
    }
    if u.contains("/rest/v1/forum_votes") {
        let kind = if u.contains("target_kind=eq.post") || r.body.contains("\"post\"") { "post" } else { "thread" };
        if m == "DELETE" {
            let key = format!("{}:{}", kind, id_in("target_id=eq."));
            s.votes.retain(|v| !(v.0 == key && v.1 == ME));
            return Some((204, String::new()));
        }
        if m == "POST" {
            let id: i64 = r.body.split("\"target_id\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            let value: i32 = r.body.split("\"value\":").nth(1).and_then(|x| x.split('}').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            s.votes.push((format!("{}:{}", kind, id), ME.into(), value));
            return Some((201, String::new()));
        }
        let mine = u.contains("voter=eq.");
        let rows: Vec<String> = s
            .votes
            .iter()
            .filter(|v| v.0.starts_with(kind) && (!mine || v.1 == ME))
            .map(|v| format!(r#"{{"target_id":{},"value":{}}}"#, &v.0[kind.len() + 1..], v.2))
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/forum_threads") {
        if m == "POST" {
            s.next += 1;
            let section = if r.body.contains("\"section_id\":3") { 3 } else { 0 };
            s.threads.push(Thread {
                id: s.next,
                section,
                author: ("maya", ME),
                title: field(&r.body, "title").unwrap_or_default(),
                body: field(&r.body, "body").unwrap_or_default(),
                when: now(),
                pinned: false,
                locked: false,
            });
            return Some((201, String::new()));
        }
        let id = id_in("id=eq.");
        if m == "PATCH" || m == "DELETE" {
            let Some(at) = s.threads.iter().position(|t| t.id == id) else { return Some((200, "[]".into())) };
            let (mine, moderated) = (s.threads[at].author.1 == ME, s.threads[at].section == 3);
            if m == "DELETE" {
                if !(mine || moderated) {
                    return Some((200, "[]".into()));
                }
                s.threads.remove(at);
                return Some((200, format!(r#"[{{"id":{}}}]"#, id)));
            }
            if let Some(title) = field(&r.body, "title") {
                if !mine {
                    return Some((200, "[]".into()));
                }
                s.threads[at].title = title;
                s.threads[at].body = field(&r.body, "body").unwrap_or_default();
                s.edited.push(id);
            } else {
                if !moderated {
                    return Some((200, "[]".into()));
                }
                if r.body.contains("pinned") {
                    s.threads[at].pinned = r.body.contains("true");
                }
                if r.body.contains("locked") {
                    s.threads[at].locked = r.body.contains("true");
                }
            }
            return Some((200, if rows { format!(r#"[{{"id":{}}}]"#, id) } else { String::new() }));
        }
        if u.contains("edited_at=not.is.null") {
            let v: Vec<String> = s.edited.iter().map(|e| format!(r#"{{"id":{}}}"#, e)).collect();
            return Some((200, format!("[{}]", v.join(","))));
        }
        let v: Vec<String> = s
            .threads
            .iter()
            .map(|t| {
                format!(
                    r#"{{"id":{},"title":"{}","author":"{}","author_name":"{}","created_at":"{}","body":"{}","category":"","section_id":{},"pinned":{},"locked":{}}}"#,
                    t.id,
                    t.title,
                    t.author.1,
                    t.author.0,
                    iso(t.when),
                    t.body,
                    if t.section == 0 { "null".into() } else { t.section.to_string() },
                    t.pinned,
                    t.locked
                )
            })
            .collect();
        return Some((200, format!("[{}]", v.join(","))));
    }
    if u.contains("/rest/v1/forum_posts") {
        if m == "POST" {
            s.next += 1;
            let thread = r.body.split("\"thread_id\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            let body = field(&r.body, "body").unwrap_or_default().replace("\\n", "\n");
            s.posts.push(Post { id: s.next, thread, author: ("maya", ME), body, when: now() });
            return Some((201, String::new()));
        }
        if u.contains("edited_at=not.is.null") {
            return Some((200, "[]".into()));
        }
        let id = id_in("id=eq.");
        if m == "DELETE" {
            s.posts.retain(|p| p.id != id);
            return Some((200, format!(r#"[{{"id":{}}}]"#, id)));
        }
        let v: Vec<String> = s
            .posts
            .iter()
            .filter(|p| {
                u.contains("select=thread_id")
                    || u.contains(&format!("thread_id=eq.{}&", p.thread))
                    || u.ends_with(&format!("thread_id=eq.{}", p.thread))
            })
            .map(|p| {
                format!(
                    r#"{{"id":{},"thread_id":{},"author":"{}","author_name":"{}","body":"{}","created_at":"{}"}}"#,
                    p.id,
                    p.thread,
                    p.author.1,
                    p.author.0,
                    p.body.replace('\n', "\\n"),
                    iso(p.when)
                )
            })
            .collect();
        return Some((200, format!("[{}]", v.join(","))));
    }
    if u.contains("/rest/v1/game_sessions") {
        return Some((200, s.servers.clone()));
    }
    Some((404, "{}".into()))
}

// ---- small servers that answer the server query (the packets of engine/src/Net/ServerQuery.cpp) -------------------------

fn put_str(b: &mut Vec<u8>, s: &str) {
    b.extend_from_slice(&(s.len() as u32).to_le_bytes());
    b.extend_from_slice(s.as_bytes());
}

/// A UDP answerer on 127.0.0.1 for `ms` milliseconds' delay: its name, game, map, players; who plays there. Its port.
fn answerer(
    name: &'static str,
    game: &'static str,
    map: &'static str,
    players: u32,
    max: u32,
    ms: u64,
    who: &'static [&'static str],
) -> u16 {
    let sock = UdpSocket::bind("127.0.0.1:0").unwrap();
    sock.set_read_timeout(Some(Duration::from_millis(200))).unwrap();
    let port = sock.local_addr().unwrap().port();
    thread::spawn(move || {
        let mut buf = [0u8; 2048];
        let start = std::time::Instant::now();
        while start.elapsed() < Duration::from_secs(120) {
            let Ok((n, from)) = sock.recv_from(&mut buf) else { continue };
            if n < 13 || &buf[5..9] != b"OKQ1" {
                continue;
            }
            let word = u32::from_le_bytes([buf[9], buf[10], buf[11], buf[12]]);
            let mut out = Vec::new();
            match buf[0] {
                17 => {
                    out.push(18);
                    put_str(&mut out, "OKQ1");
                    out.extend_from_slice(&word.to_le_bytes());
                    out.push(1);
                    put_str(&mut out, name);
                    put_str(&mut out, game);
                    put_str(&mut out, map);
                    out.extend_from_slice(&players.to_le_bytes());
                    out.extend_from_slice(&max.to_le_bytes());
                    out.push(0);
                }
                20 if word != 77 => {
                    out.push(22);
                    put_str(&mut out, "OKQ1");
                    out.extend_from_slice(&77u32.to_le_bytes());
                }
                20 => {
                    out.push(21);
                    put_str(&mut out, "OKQ1");
                    out.extend_from_slice(&(who.len() as u32).to_le_bytes());
                    for (i, p) in who.iter().enumerate() {
                        put_str(&mut out, p);
                        put_str(&mut out, "");
                        out.extend_from_slice(&(10 * (i as i32 + 1)).to_le_bytes());
                        out.extend_from_slice(&(600.0f32 * (i as f32 + 1.0)).to_le_bytes());
                    }
                }
                _ => continue,
            }
            thread::sleep(Duration::from_millis(ms));
            let _ = sock.send_to(&out, from);
        }
    });
    port
}

/// The listing: three servers answering on this machine (fast, fair and slow) and one that never answers.
fn listing() -> String {
    let fast = answerer("Sam's desert match", "Star Arena", "Desert", 5, 8, 8, &["sam", "lee", "maya"]);
    let fair = answerer("Kart Rally 24/7", "Kart Rally", "Moss Valley", 12, 12, 75, &[]);
    let slow = answerer("Builders only", "Moss Builder", "Island", 2, 6, 150, &["robin"]);
    let row = |name: &str, port: u16, players: i32, max: i32, game: &str, map: &str, region: &str, pw: bool, host: &str| {
        format!(
            r#"{{"id":"x","name":"{}","room":"","host_addr":"127.0.0.1","port":{},"players":{},"max_players":{},"region":"{}","game":"{}","map":"{}","has_password":{},"dedicated":false,"host_id":"{}"}}"#,
            name, port, players, max, region, game, map, pw, host
        )
    };
    let rows = [
        row("Sam's desert match", fast, 4, 8, "Star Arena", "Desert", "EU West", false, SAM),
        row("Kart Rally 24/7", fair, 12, 12, "Kart Rally", "Moss Valley", "US East", false, LEE),
        row("Builders only", slow, 2, 6, "Moss Builder", "Island", "EU West", true, LEE),
        row("Night arena", 1, 0, 8, "Star Arena", "Docks", "Asia", false, SAM),
    ];
    format!("[{}]", rows.join(","))
}

struct Fixture {
    data: PathBuf,
    config: PathBuf,
    server: Rc<RefCell<Server>>,
}

impl Fixture {
    fn new(tag: &str) -> Fixture {
        let data = common::data_folder("forums", tag);
        let config = data.join("config");
        Fixture { data, config, server: Rc::new(RefCell::new(Server::sample())) }
    }
    fn account(&self) -> Account {
        let s = self.server.clone();
        common::open_account(&self.data, &self.config, move |r: &HttpRequest| answer(&mut s.borrow_mut(), r))
    }
    fn signed_in(&self) -> Account {
        let mut a = self.account();
        common::sign_in(&mut a);
        a
    }
}

impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.data);
    }
}

#[test]
fn votes_sorting_and_search() {
    let _t = turn();
    let fx = Fixture::new("votes");
    let mut a = fx.signed_in();
    let mut fo = Forums::default();
    fo.refresh(&mut a);
    assert!(fo.message.is_empty(), "{}", fo.message);
    let maps = fo.sections.iter().find(|s| s.id == 3).unwrap().clone();
    assert!(maps.moderator && maps.can_moderate && maps.latest > 0 && maps.color == 3);
    fo.open_section(&mut a, &maps);
    let titles = |fo: &Forums| fo.threads.iter().map(|t| t.title.clone()).collect::<Vec<_>>();
    assert_eq!(titles(&fo)[0], "Rules for map posts"); // pinned first
    fo.set_sort(ThreadSort::Top);
    assert_eq!(titles(&fo)[1], "Desert map for Star Arena"); // 14 votes
    fo.set_sort(ThreadSort::Active);
    assert_eq!(titles(&fo)[1], "Snow map (work in progress)"); // posted 3 h ago, after the desert map's last reply
    fo.search.set("desert");
    assert_eq!(fo.shown_threads().len(), 1);
    fo.search.set("lighting phones");
    assert!(fo.search_all(&mut a).is_empty());
    fo.search.set("phones");
    assert_eq!(fo.search_all(&mut a).len(), 1); // the night scene post in General
    fo.search.clear();
    // votes: up, up again takes it back, down
    let desert = fo.threads.iter().find(|t| t.id == 3).unwrap().clone();
    fo.open_thread(&desert);
    fo.load_posts(&mut a);
    assert!(fo.vote(&mut a, 0, true), "{}", fo.message);
    assert_eq!(fo.thread.as_ref().map(|t| (t.score, t.my_vote)), Some((15, 1)));
    assert!(fo.vote(&mut a, 0, true));
    assert_eq!(fo.thread.as_ref().map(|t| (t.score, t.my_vote)), Some((14, 0)));
    assert!(fo.vote(&mut a, 0, false));
    assert_eq!(fo.thread.as_ref().map(|t| (t.score, t.my_vote)), Some((13, -1)));
    assert!(fo.vote(&mut a, 10, true));
    assert_eq!(fo.posts.iter().find(|p| p.id == 10).map(|p| (p.score, p.my_vote)), Some((5, 1)));
    let mut v = a.forum_threads(Some(3));
    sort_threads(&mut v, ThreadSort::Top);
    assert_eq!(v[1].my_vote, -1);
}

#[test]
fn replies_edits_joining_and_moderation() {
    let _t = turn();
    let fx = Fixture::new("edits");
    let mut a = fx.signed_in();
    let mut fo = Forums::default();
    fo.refresh(&mut a);
    let maps = fo.sections.iter().find(|s| s.id == 3).unwrap().clone();
    fo.open_section(&mut a, &maps);
    let desert = fo.threads.iter().find(|t| t.id == 3).unwrap().clone();
    fo.open_thread(&desert);
    fo.load_posts(&mut a);
    assert_eq!(fo.posts.len(), 3);
    assert!(fo.posts[1].mine && fo.posts[1].can_remove && fo.posts[0].can_remove); // I moderate Maps
                                                                                   // a reply to a reply carries the quote
    fo.quoting = Some(okay::launcher_app::forums::quote_line("lee", &fo.posts[0].body));
    fo.reply.set("@lee moved it");
    assert!(fo.send_reply(&mut a), "{}", fo.message);
    let last = fo.posts.last().unwrap().clone();
    assert!(last.body.starts_with("> lee: The canyon is great.") && last.body.ends_with("@lee moved it"));
    assert!(fo.quoting.is_none() && fo.reply.is_empty());
    // edit my post (the Snow map)
    let snow = fo.threads.iter().find(|t| t.id == 4).unwrap().clone();
    fo.open_thread(&snow);
    fo.start_edit(Writing::Thread(4));
    assert_eq!(fo.new_title.text(), "Snow map (work in progress)");
    fo.new_title.set("Snow map v2");
    assert!(fo.post_thread(&mut a), "{}", fo.message);
    assert_eq!(fo.thread.as_ref().map(|t| (t.title.as_str(), t.edited)), Some(("Snow map v2", true)));
    assert_eq!(fo.writing, Writing::New);
    // not mine: the server changes nothing, and the app says so
    fo.open_thread(&desert);
    fo.start_edit(Writing::Thread(3));
    fo.new_title.set("mine now");
    assert!(!fo.post_thread(&mut a));
    assert!(fo.message.contains("did not let you change it"), "{}", fo.message);
    // moderation: pin, then remove someone's reply
    assert!(fo.pin(&mut a, true));
    assert!(fo.thread.as_ref().unwrap().pinned);
    fo.load_posts(&mut a);
    let n = fo.posts.len();
    assert!(fo.remove(&mut a, 10));
    assert_eq!(fo.posts.len(), n - 1);
    // joining Help
    let help = fo.sections.iter().find(|s| s.id == 4).unwrap().clone();
    fo.open_section(&mut a, &help);
    assert!(fo.join(&mut a, true), "{}", fo.message);
    assert!(fo.section.as_ref().unwrap().joined);
    assert!(fo.join(&mut a, false));
    assert!(!fo.section.as_ref().unwrap().joined);
    // a forum author's profile
    fo.player_ask = (LEE.into(), "lee".into());
    fo.load_player(&mut a);
    let p = fo.player.clone().expect("lee's profile");
    assert_eq!((p.display_name.as_str(), p.friend, p.is_me, p.online), ("Lee", FriendState::Stranger, false, true));
    assert_eq!(p.friends, 12);
}

#[test]
fn servers_pinged_favourites_and_history() {
    let _t = turn();
    let fx = Fixture::new("servers");
    fx.server.borrow_mut().servers = listing();
    let mut a = fx.signed_in();
    let mut sv = Servers::default();
    sv.refresh(&mut a, 0.0);
    assert_eq!(sv.list.len(), 4);
    assert!(sv.pinging);
    let start = std::time::Instant::now();
    while sv.pinging && start.elapsed() < Duration::from_secs(5) {
        sv.poll(&mut a);
        thread::sleep(Duration::from_millis(2));
    }
    let ping = |name: &str| sv.list.iter().find(|s| s.name == name).unwrap().ping;
    assert!(matches!(ping("Sam's desert match"), Ping::Ms(ms) if ms < 60), "{:?}", ping("Sam's desert match"));
    assert!(matches!(ping("Builders only"), Ping::Ms(ms) if ms >= 120), "{:?}", ping("Builders only"));
    assert_eq!(ping("Night arena"), Ping::NoAnswer);
    // the live answer's player count replaces the listing's
    assert_eq!(sv.list.iter().find(|s| s.name == "Sam's desert match").unwrap().players, 5);
    sv.sort = okay::launcher_app::servers::ServerSort::Ping;
    assert_eq!(sv.shown()[0].name, "Sam's desert match");
    sv.filter = ServerFilter { hide_full: true, ..Default::default() };
    assert!(sv.shown().iter().all(|s| s.name != "Kart Rally 24/7"));
    // who is playing on the first
    let i = sv.list.iter().position(|s| s.name == "Sam's desert match").unwrap();
    a.ask_server_players(i).unwrap();
    sv.players_waiting = true;
    let start = std::time::Instant::now();
    while sv.players_waiting && start.elapsed() < Duration::from_secs(5) {
        sv.poll(&mut a);
        thread::sleep(Duration::from_millis(2));
    }
    let who: Vec<String> = sv.players.clone().unwrap_or_default().into_iter().map(|p| p.name).collect();
    assert_eq!(who, ["sam", "lee", "maya"]);
    // favourites and played before, in servers.cfg (the launcher's file)
    sv.favourite(&mut a, i, true);
    a.remember_server(i).unwrap();
    let cfg = fs::read_to_string(fx.config.join("servers.cfg")).unwrap();
    assert!(cfg.starts_with("fav\t127.0.0.1:") && cfg.contains("\nhist\t127.0.0.1:"), "{}", cfg);
    sv.refresh(&mut a, 1.0);
    sv.filter = ServerFilter { only: okay::launcher_app::servers::Only::Played, ..Default::default() };
    assert_eq!(sv.shown().iter().map(|s| s.name.as_str()).collect::<Vec<_>>(), ["Sam's desert match"]);
    assert!(sv.shown()[0].favorite && sv.shown()[0].last_played > 0);
}

/// The new pages at iPhone size (390 x 844, a notch and a home bar) into OKAY_SHOT_DIR: the forums' first page, a section
/// with its sort, a post with votes and replies, the new-post page, the servers with pings and filters, a server's page and a
/// player's profile. Skipped without it.
#[test]
fn forum_and_server_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir);
    fs::create_dir_all(&dir).unwrap();
    let servers = listing();
    // (picture, --page, frames)
    let shots: &[(&str, &str, &str)] = &[
        ("forums", "forums", "14"),
        ("section", "section", "14"),
        ("post", "post", "14"),
        ("newpost", "newpost", "14"),
        ("servers", "servers", "160"),
        ("server", "server", "160"),
        ("player", "player", "14"),
    ];
    for (name, page, frames) in shots {
        let fx = Fixture::new(&format!("shot_{}", name));
        fx.server.borrow_mut().servers = servers.clone();
        if *name == "servers" {
            fs::create_dir_all(&fx.config).unwrap();
            fs::write(fx.config.join("servers.cfg"), "fav\t198.51.100.4:45000\tStar Arena\tOld arena\t100\n").unwrap();
        }
        // the section page opens Maps (the first with posts is General: give General's posts to Maps for the picture)
        if *name == "section" || *name == "post" {
            let mut s = fx.server.borrow_mut();
            for t in s.threads.iter_mut() {
                if t.section == 0 {
                    t.section = 3;
                }
            }
            if *name == "post" {
                // the first post shown is the pinned rules post; put the desert map first
                s.threads.retain(|t| !t.pinned);
                for t in s.threads.iter_mut() {
                    if t.id == 3 {
                        t.when = now() - 60;
                    }
                }
            }
        }
        let a = fx.signed_in();
        let shot = dir.join(format!("{}.png", name));
        let mut args: Vec<String> = [
            "--data",
            &fx.data.to_string_lossy(),
            "--config",
            &fx.config.to_string_lossy(),
            "--page",
            page,
            "--size",
            "390x844",
            "--safe-area",
            "0,47,0,34",
            "--frame-time",
            "16",
            "--frames",
            frames,
            "--screenshot",
            &shot.to_string_lossy(),
        ]
        .iter()
        .map(|s| s.to_string())
        .collect();
        if *name == "player" {
            args.extend(["--player".to_string(), "lee".to_string()]);
        }
        let mut r = okay::launcher_app::start_with_account(args, a).expect("start").expect("a window");
        while r.frame() {
            if *frames != "14" {
                thread::sleep(Duration::from_millis(12)); // real time for the pings to come back
            }
        }
        assert_eq!(r.code, 0);
        assert!(shot.exists(), "{}", shot.display());
    }
}
