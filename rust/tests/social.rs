//! Messages, the forums and the game server list through the engine's account (the launcher's own social code), against a
//! fake Supabase server (Account::set_http: no request leaves the process): the conversation list's order and unread counts,
//! a conversation read (and marked seen) and a message sent, a group made, the forums' sections, threads and replies, a new
//! post, the server list and its search, a report and a block (the blocked person's messages, posts and servers leave every
//! list). With OKAY_SHOT_DIR set, `phone_pictures` also draws each new page at iPhone size into that folder.
mod common;
use common::{field, iso, now, turn, LEE, ME, SAM, TROLL};
use okay::launcher_app::chatlive::{history_rows, pin_bar};
use okay::launcher_app::forms::{ChatFilter, Chats};
use okay::launcher_app::forums::Forums;
use okay::launcher_app::servers::Servers;
use okay::{ChatMark, HttpRequest, MessageKind, Receipt, ReportKind};
use std::fs;
use std::path::PathBuf;

/// A forum thread: (id, section, title, author, body, when, pinned, locked).
type ThreadRow = (i64, i64, String, String, String, i64, bool, bool);

#[derive(Default)]
struct Server {
    /// (id, from, to, body, when)
    dms: Vec<(i64, String, String, String, i64)>,
    /// group 9's messages: (id, sender id, sender name, body, when)
    group: Vec<(i64, String, String, String, i64)>,
    /// (id, section, title, author, body, when, pinned, locked)
    threads: Vec<ThreadRow>,
    /// (id, thread, author, body, when)
    posts: Vec<(i64, i64, String, String, i64)>,
    blocked: Vec<(String, String)>,
    reports: Vec<String>,
    next: i64,
    log: Vec<HttpRequest>,
    /// Reactions: (message id, key, who); how far Sam read my messages; whether Sam is typing; edits recorded.
    reactions: Vec<(i64, String, String)>,
    sam_read: i64,
    sam_typing: bool,
    history: Vec<String>,
    /// (message, the one it answers), and the messages edited.
    replies: Vec<(i64, i64)>,
    edited: Vec<i64>,
    /// Pinned direct messages (message_pins).
    pins: Vec<i64>,
    /// How the server fails after the sign-in: 0 not at all, 1 a 503, 2 an answer that is not JSON, 3 no answer at all.
    down: u8,
}

impl Server {
    fn sample() -> Server {
        let t = now();
        let s = |x: &str| x.to_string();
        Server {
            dms: vec![
                (1, s(SAM), s(ME), s("Are you playing Star Arena tonight?"), t - 3 * 3600),
                (2, s(ME), s(SAM), s("Yes! After dinner"), t - 3 * 3600 + 120),
                (3, s(SAM), s(ME), s("Great. I'm hosting on the desert map, bring Lee"), t - 2 * 3600),
                (4, s(SAM), s(ME), s("Server's up"), t - 300),
                (5, s(LEE), s(ME), s("Thanks for the level tips!"), t - 26 * 3600),
                (6, s(TROLL), s(ME), s("cheap coins here"), t - 60),
            ],
            group: vec![
                (38, s(SAM), s("sam"), s("Who's in for Saturday?"), t - 5000),
                (39, s(TROLL), s("troll"), s("coins"), t - 4900),
                (40, s(LEE), s("lee"), s("Me! I'll bring the new map"), t - 1800),
            ],
            threads: vec![
                (
                    1,
                    0,
                    s("Welcome to the OkaySpace forums"),
                    s("sam"),
                    s("Say hi and tell us what you're making."),
                    t - 9 * 86400,
                    true,
                    false,
                ),
                (2, 0, s("How do I light a night scene?"), s("lee"), s("My scene is too dark on phones."), t - 7200, false, false),
                (3, 3, s("Desert map for Star Arena"), s("sam"), s("Made it in an evening. Feedback welcome."), t - 86400, false, false),
                (4, 0, s("FREE COINS"), s("troll"), String::new(), t - 600, false, false),
            ],
            posts: vec![
                (10, 2, s("sam"), s("Add a point light near the player and turn up the ambient a little."), t - 6000),
                (11, 2, s("troll"), s("coins coins"), t - 5000),
                (12, 2, s("maya"), s("Baking the lights helped me on phones too."), t - 3000),
                (13, 1, s("lee"), s("Hi all!"), t - 8 * 86400),
            ],
            next: 100,
            ..Default::default()
        }
    }
}

/// A 0.1 second 8-bit mono WAV whose every byte is plain ASCII (the fake server's bodies are text): 8000 Hz, so the rate and byte
/// rate are 0x1F40, and the samples are 0x40 to 0x7F.
fn tiny_wav() -> String {
    let mut b: Vec<u8> = Vec::new();
    b.extend(b"RIFF");
    b.extend(&(36u32 + 800).to_le_bytes());
    b.extend(b"WAVEfmt ");
    b.extend(&16u32.to_le_bytes());
    b.extend(&1u16.to_le_bytes()); // PCM
    b.extend(&1u16.to_le_bytes()); // mono
    b.extend(&8000u32.to_le_bytes());
    b.extend(&8000u32.to_le_bytes());
    b.extend(&1u16.to_le_bytes());
    b.extend(&8u16.to_le_bytes());
    b.extend(b"data");
    b.extend(&800u32.to_le_bytes());
    b.extend((0..800).map(|i| 0x40 + (i % 0x40) as u8));
    String::from_utf8(b).unwrap()
}

const VOICE_URL: &str = "https://fake.supabase.test/storage/v1/object/public/chat/u/v1.wav";

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    s.log.push(r.clone());
    let u = r.url.as_str();
    let get = r.method == "GET";
    if let Some(reply) = common::sign_in_reply(u).or_else(|| common::id_by_name_reply(u)) {
        return Some(reply);
    }
    match s.down {
        1 => return Some((503, r#"{"message":"upstream unavailable"}"#.into())),
        2 => return Some((200, "<html>Bad gateway</html>".into())),
        3 => return None,
        _ => {}
    }
    if u.contains("/rest/v1/profiles") {
        if !get {
            return Some((201, String::new()));
        }
        let people = [(ME, "maya", "Maya"), (SAM, "sam", "Sam"), (LEE, "lee", "Lee"), (TROLL, "troll", "")];
        let rows: Vec<String> = people
            .iter()
            .filter(|(id, _, _)| u.contains(id))
            .map(|(id, user, display)| {
                let seen = if *id == SAM { format!("\"{}\"", iso(now() - 30)) } else { "null".into() };
                format!(r#"{{"id":"{}","username":"{}","display_name":"{}","friend_code":"X","last_seen":{}}}"#, id, user, display, seen)
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/friendships") {
        return Some((
            200,
            format!(
                r#"[{{"id":5,"requester":"{}","addressee":"{}","status":"accepted"}},{{"id":6,"requester":"{}","addressee":"{}","status":"accepted"}}]"#,
                ME, SAM, LEE, ME
            ),
        ));
    }
    if u.contains("/rest/v1/game_invites") {
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/blocks") {
        return Some(common::blocks_reply(&mut s.blocked, r));
    }
    let num = |key: &str| -> i64 {
        u.split(key)
            .nth(1)
            .map(|x| x.chars().take_while(|c| c.is_ascii_digit()).collect::<String>())
            .and_then(|x| x.parse().ok())
            .unwrap_or(0)
    };
    if u.contains("/rest/v1/messages") {
        if r.method == "POST" {
            let to = field(&r.body, "recipient").unwrap_or_default();
            let body = field(&r.body, "body").unwrap_or_default();
            s.next += 1;
            s.dms.push((s.next, ME.into(), to, body, now()));
            if let Some(to) =
                r.body.split("\"reply_to\":").nth(1).and_then(|x| x.split([',', '}']).next()).and_then(|x| x.parse::<i64>().ok())
            {
                s.replies.push((s.next, to));
            }
            return Some((201, String::new()));
        }
        if r.method == "PATCH" || r.method == "DELETE" {
            let id = num("id=eq.");
            if r.method == "DELETE" {
                s.dms.retain(|m| m.0 != id);
            } else if let Some(m) = s.dms.iter_mut().find(|m| m.0 == id) {
                m.3 = field(&r.body, "body").unwrap_or_default();
                s.edited.push(id);
            }
            return Some((204, String::new()));
        }
        // a search: the messages with the words in them (the address's "*words*", spaces as %20)
        let found = u.split("body=ilike.*").nth(1).map(|x| x.split('*').next().unwrap_or("").replace("%20", " ").to_lowercase());
        let with = [SAM, LEE, TROLL].into_iter().find(|p| u.contains("or=") && u.contains(p));
        let mut rows: Vec<&(i64, String, String, String, i64)> =
            s.dms.iter().filter(|m| with.is_none_or(|p| m.1 == p || m.2 == p)).filter(|m| found.as_ref().is_none_or(|w| m.3.to_lowercase().contains(w))).collect();
        rows.sort_by_key(|m| std::cmp::Reverse(m.0));
        let rows: Vec<String> = rows
            .iter()
            .map(|m| {
                let reply = s.replies.iter().find(|x| x.0 == m.0).map(|x| x.1.to_string()).unwrap_or_else(|| "null".into());
                format!(
                    r#"{{"id":{},"sender":"{}","recipient":"{}","body":"{}","created_at":"{}","edited":{},"reply_to":{}}}"#,
                    m.0,
                    m.1,
                    m.2,
                    m.3,
                    iso(m.4),
                    s.edited.contains(&m.0),
                    reply
                )
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/message_reads") {
        if get && u.contains(&format!("reader=eq.{}", SAM)) && s.sam_read > 0 {
            return Some((200, format!(r#"[{{"last_read_id":{},"updated_at":"{}"}}]"#, s.sam_read, iso(now()))));
        }
        return Some(if get { (200, "[]".into()) } else { (204, String::new()) });
    }
    if u.contains("/rest/v1/typing_state") {
        if get && s.sam_typing && u.contains(SAM) {
            return Some((200, format!(r#"[{{"at":"{}"}}]"#, iso(now()))));
        }
        return Some(if get { (200, "[]".into()) } else { (201, String::new()) });
    }
    if u.contains("/rest/v1/message_reactions") {
        if r.method == "POST" {
            let id = r.body.split("\"target_id\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            s.reactions.push((id, field(&r.body, "emoji").unwrap_or_default(), ME.into()));
            return Some((201, String::new()));
        }
        if r.method == "DELETE" {
            let id = num("target_id=eq.");
            let key = u.split("emoji=eq.").nth(1).map(|x| x.split('&').next().unwrap_or("").to_string()).unwrap_or_default();
            s.reactions.retain(|x| !(x.0 == id && x.1 == key && x.2 == ME));
            return Some((204, String::new()));
        }
        let rows: Vec<String> =
            s.reactions.iter().map(|x| format!(r#"{{"target_id":{},"emoji":"{}","reactor":"{}"}}"#, x.0, x.1, x.2)).collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/message_pins") {
        if r.method == "POST" {
            let id =
                r.body.split("\"target_id\":").nth(1).and_then(|x| x.split([',', '}']).next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            s.pins.push(id);
            return Some((201, String::new()));
        }
        if r.method == "DELETE" {
            let id = num("target_id=eq.");
            s.pins.retain(|x| *x != id);
            return Some((204, String::new()));
        }
        if !u.contains("scope=eq.dm") {
            return Some((200, "[]".into()));
        }
        let rows: Vec<String> =
            s.pins.iter().map(|id| format!(r#"{{"target_id":{},"pinned_by":"{}","created_at":"{}"}}"#, id, ME, iso(now()))).collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/message_edits") {
        if get {
            // the earlier versions of one message, oldest first
            let id = num("target_id=eq.");
            let rows: Vec<String> = s
                .history
                .iter()
                .filter(|h| h.contains(&format!("\"target_id\":{},", id)))
                .map(|h| format!(r#"{{"old_body":"{}","edited_at":"{}"}}"#, field(h, "old_body").unwrap_or_default(), iso(now() - 60)))
                .collect();
            return Some((200, format!("[{}]", rows.join(","))));
        }
        s.history.push(r.body.clone());
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/group_members") {
        if get {
            return Some((
                200,
                format!(
                    r#"[{{"member":"{}","last_read":40,"role":"owner"}},{{"member":"{}","last_read":40,"role":"member"}},{{"member":"{}","last_read":38,"role":"member"}}]"#,
                    SAM, ME, LEE
                ),
            ));
        }
        return Some((204, String::new()));
    }
    if get && u.contains("/storage/v1/object/public/chat/") && u.ends_with(".wav") {
        return Some((200, tiny_wav()));
    }
    if u.contains("/storage/v1/object/chat/") {
        return Some((200, r#"{"Key":"chat/x"}"#.into()));
    }
    if u.contains("/rest/v1/rpc/my_groups") {
        let last = s.group.last().unwrap();
        return Some((
            200,
            format!(
                r#"[{{"convo_id":9,"title":"Saturday crew","owner":"{}","member_count":3,"last_id":{},"last_body":"{}","last_sender":"{}","last_when":"{}","last_read":38}}]"#,
                SAM,
                last.0,
                last.3,
                last.2,
                iso(last.4)
            ),
        ));
    }
    if u.contains("/rest/v1/rpc/create_group") {
        return Some((200, r#"[{"id":12}]"#.into()));
    }
    if u.contains("/rest/v1/group_messages") {
        if r.method == "POST" {
            return Some((201, String::new()));
        }
        let found = u.split("body=ilike.*").nth(1).map(|x| x.split('*').next().unwrap_or("").replace("%20", " ").to_lowercase());
        if !u.contains("convo_id=eq.9") && found.is_none() {
            return Some((200, "[]".into()));
        }
        let rows: Vec<String> = s
            .group
            .iter()
            .filter(|m| found.as_ref().is_none_or(|w| m.3.to_lowercase().contains(w)))
            .map(|m| {
                format!(
                    r#"{{"id":{},"convo_id":9,"sender":"{}","sender_name":"{}","body":"{}","created_at":"{}"}}"#,
                    m.0,
                    m.1,
                    m.2,
                    m.3,
                    iso(m.4)
                )
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/reports") {
        s.reports.push(r.body.clone());
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/forum_sections") {
        return Some((
            200,
            format!(
                r#"[{{"id":3,"slug":"maps","name":"Maps and levels","description":"Share what you built and get feedback.","rules":"","color":0,"owner":"{}"}},{{"id":4,"slug":"help","name":"Help","description":"Stuck? Ask here.","rules":"","color":0,"owner":"{}"}}]"#,
                SAM, SAM
            ),
        ));
    }
    if u.contains("/rest/v1/rpc/forum_section_counts") || u.contains("/rest/v1/forum_section_bans") || u.contains("forum_section_members") {
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/forum_threads") {
        if r.method == "POST" {
            let title = field(&r.body, "title").unwrap_or_default();
            let body = field(&r.body, "body").unwrap_or_default();
            let section = if r.body.contains("\"section_id\":3") { 3 } else { 0 };
            s.next += 1;
            s.threads.push((s.next, section, title, "maya".into(), body, now(), false, false));
            return Some((201, String::new()));
        }
        let rows: Vec<String> = s
            .threads
            .iter()
            .map(|t| {
                let sec = if t.1 == 0 { "null".to_string() } else { t.1.to_string() };
                format!(
                    r#"{{"id":{},"title":"{}","author_name":"{}","created_at":"{}","body":"{}","category":"","section_id":{},"pinned":{},"locked":{}}}"#,
                    t.0,
                    t.2,
                    t.3,
                    iso(t.5),
                    t.4,
                    sec,
                    t.6,
                    t.7
                )
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/forum_posts") {
        if r.method == "POST" {
            let body = field(&r.body, "body").unwrap_or_default();
            let thread: i64 =
                r.body.split("\"thread_id\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            s.next += 1;
            s.posts.push((s.next, thread, "maya".into(), body, now()));
            return Some((201, String::new()));
        }
        let rows: Vec<String> = s
            .posts
            .iter()
            .filter(|p| {
                u.contains("select=thread_id")
                    || u.contains(&format!("thread_id=eq.{}&", p.1))
                    || u.ends_with(&format!("thread_id=eq.{}", p.1))
            })
            .map(|p| {
                format!(r#"{{"id":{},"thread_id":{},"author_name":"{}","body":"{}","created_at":"{}"}}"#, p.0, p.1, p.2, p.3, iso(p.4))
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/game_sessions") {
        let row = |name: &str, addr: &str, players: i32, max: i32, game: &str, map: &str, region: &str, pw: bool, ded: bool, host: &str| {
            format!(
                r#"{{"id":"x","name":"{}","room":"","host_addr":"{}","port":45000,"players":{},"max_players":{},"region":"{}","game":"{}","map":"{}","has_password":{},"dedicated":{},"host_id":"{}"}}"#,
                name, addr, players, max, region, game, map, pw, ded, host
            )
        };
        let rows = [
            row("Sam's desert match", "203.0.113.7", 5, 8, "Star Arena", "Desert", "EU West", false, false, SAM),
            row("Kart Rally 24/7", "198.51.100.20", 12, 12, "Kart Rally", "Moss Valley", "US East", false, true, LEE),
            row("Builders only", "198.51.100.31", 2, 6, "Moss Builder", "Island", "EU West", true, false, LEE),
            row("Free coins!!", "192.0.2.9", 1, 4, "Star Arena", "", "", false, false, TROLL),
        ];
        // every server: leaving out the ones whose host is blocked is the app's job
        return Some((200, format!("[{}]", rows.join(","))));
    }
    Some((404, "{}".into()))
}

type Fixture = common::Fixture<Server>;

/// A fixture with the sample server (troll blocked).
fn fixture(tag: &str) -> Fixture {
    let mut server = Server::sample();
    server.blocked.push((TROLL.into(), "troll".into()));
    common::Fixture::new("social", tag, server, answer)
}

#[test]
fn messages_list_conversation_and_send() {
    let _t = turn();
    let fx = fixture("chats");
    let mut a = fx.signed_in();
    let mut c = Chats::default();
    c.refresh(&mut a);
    assert!(c.message.is_empty(), "{}", c.message);
    // newest first: Sam (5 min ago), the group (30 min ago), Lee (yesterday); the blocked person's chat is not there
    let titles: Vec<&str> = c.list.iter().map(|x| x.title.as_str()).collect();
    assert_eq!(titles, ["Sam", "Saturday crew", "Lee"]);
    let unread: Vec<i32> = c.list.iter().map(|x| x.unread).collect();
    assert_eq!(unread, [3, 1, 1]); // Sam's three, the group's newest (after my last read), Lee's one
    assert_eq!(c.unread, 5);
    assert!(c.list[0].online && !c.list[2].online);
    assert_eq!(c.list[1].line, "lee: Me! I'll bring the new map");
    // reading Sam's chat marks it seen
    let sam = c.list[0].clone();
    c.choose(&sam);
    c.load_open(&mut a);
    assert_eq!(c.messages.len(), 4);
    assert!(c.messages[1].mine && !c.messages[0].mine);
    assert_eq!(c.messages[3].body, "Server's up");
    assert_eq!((c.unread, c.open.unread), (2, 0));
    // sending: an empty box sends nothing; a message goes and the box empties
    assert!(!c.send(&mut a));
    c.compose.set("On my way");
    assert!(c.send(&mut a));
    assert!(c.compose.is_empty());
    assert_eq!(c.messages.last().map(|m| (m.mine, m.body.as_str())), Some((true, "On my way")));
    // the group: the blocked person's message left out
    let group = c.list.iter().find(|x| x.group).unwrap().clone();
    c.choose(&group);
    c.load_open(&mut a);
    let bodies: Vec<&str> = c.messages.iter().map(|m| m.sender.as_str()).collect();
    assert_eq!(bodies, ["sam", "lee"]);
    // a new group with Sam
    c.toggle_pick(5);
    c.toggle_pick(6);
    c.toggle_pick(6);
    assert_eq!(c.picked, [5]);
    c.group_name.set("Arena night");
    assert!(c.create_group(&mut a), "{}", c.message);
    assert_eq!((c.open.key.as_str(), c.open.title.as_str(), c.picked.is_empty()), ("g:12", "Arena night", true));
    let made = fx.server.borrow().log.iter().any(|r| r.url.contains("rpc/create_group") && r.body.contains(SAM));
    assert!(made);
}

#[test]
fn replies_edits_reactions_receipts_marks_people_and_files() {
    let _t = turn();
    let fx = fixture("extras");
    {
        let mut srv = fx.server.borrow_mut();
        srv.reactions.push((3, "heart".into(), SAM.into()));
        srv.reactions.push((3, "laugh".into(), LEE.into()));
        srv.reactions.push((3, "fire".into(), TROLL.into())); // blocked: not counted
        srv.sam_read = 2;
    }
    let mut a = fx.signed_in();
    let mut c = Chats::default();
    c.refresh(&mut a);
    let sam = c.list[0].clone();
    c.choose(&sam);
    c.load_open(&mut a);
    let by = |c: &Chats, id: i64| c.messages.iter().find(|m| m.id == id).cloned().unwrap();
    // reactions under Sam's message; Seen under mine (Sam read up to it)
    assert_eq!(by(&c, 3).reactions, vec![("heart".to_string(), 1), ("laugh".to_string(), 1)]);
    assert_eq!(by(&c, 2).receipt, Receipt::Seen);
    assert_eq!(by(&c, 3).receipt, Receipt::None);
    assert_eq!(c.toggle_reaction(&mut a, 3, "heart"), "");
    assert_eq!((by(&c, 3).reactions[0].1, by(&c, 3).my_reactions.clone()), (2, vec!["heart".to_string()]));
    assert_eq!(c.toggle_reaction(&mut a, 3, "heart"), "");
    assert!(by(&c, 3).my_reactions.is_empty());
    // a reply: the quote of what it answers
    let m3 = by(&c, 3);
    c.start_reply(&m3);
    c.compose.set("Count me in");
    assert!(c.send(&mut a), "{}", c.message);
    let last = c.messages.last().unwrap().clone();
    assert_eq!((last.reply_to, last.reply_sender.as_str(), c.reply.is_none()), (3, "Sam", true));
    assert!(last.reply_body.starts_with("Great. I'm hosting"));
    assert_eq!(last.receipt, Receipt::Sent);
    // changing it: its words in the box, the old words kept in the edit history
    c.start_edit(&last);
    assert_eq!(c.compose.text(), "Count me in");
    c.compose.set("Count me in, I'll bring Lee");
    assert!(c.send(&mut a), "{}", c.message);
    let changed = by(&c, last.id);
    assert_eq!((changed.body.as_str(), changed.edited, c.editing.is_none()), ("Count me in, I'll bring Lee", true, true));
    assert!(fx.server.borrow().history.iter().any(|h| h.contains("\"old_body\":\"Count me in\"")));
    // taking it back for everyone
    assert_eq!(c.delete(&mut a, last.id), "Deleted for everyone.");
    assert!(c.messages.iter().all(|m| m.id != last.id));
    // live: Sam typing and a new message show on the next look
    {
        let mut srv = fx.server.borrow_mut();
        srv.sam_typing = true;
        srv.next += 1;
        let id = srv.next;
        srv.dms.push((id, SAM.into(), ME.into(), "Desert map is up".into(), now()));
    }
    assert!(!c.tick(&mut a, 1.0)); // not time yet
    assert!(c.tick(&mut a, 10.0));
    assert!(c.peer_typing);
    assert_eq!(c.messages.last().map(|m| m.body.as_str()), Some("Desert map is up"));
    // search in the conversation and in the list
    c.finding = true;
    c.find.set("DESERT");
    assert_eq!(c.shown_messages().len(), 2);
    c.finding = false;
    assert_eq!(c.shown_messages().len(), c.messages.len());
    c.refresh(&mut a);
    c.search.set("crew");
    assert_eq!(c.shown_list().iter().map(|x| x.title.as_str()).collect::<Vec<_>>(), ["Saturday crew"]);
    c.search.set("");
    // pin, mute, mark unread (this device)
    let lee = c.list.iter().find(|x| x.title == "Lee").unwrap().key.clone();
    assert_eq!(c.set_mark(&mut a, &lee, ChatMark::Pinned, true), "Pinned.");
    assert_eq!((c.list[0].title.as_str(), c.list[0].pinned), ("Lee", true));
    let before = c.unread;
    c.set_mark(&mut a, &lee, ChatMark::Muted, true);
    assert_eq!(c.unread, before - 1);
    c.set_mark(&mut a, &sam.key, ChatMark::MarkedUnread, true);
    assert!(c.list.iter().any(|x| x.key == sam.key && x.marked_unread));
    // a photo sent from this device: shown from its own copy
    let pic = fx.data.join("map.png");
    okay::write_app_icon_png(&pic, 64, 48, false).unwrap();
    c.choose(&sam);
    c.load_open(&mut a);
    assert_eq!(c.send_file(&mut a, &pic.to_string_lossy()), "Photo sent.");
    let sent = c.messages.last().unwrap();
    assert_eq!(sent.kind, MessageKind::Image);
    assert!(std::path::Path::new(&sent.media_path).exists());
    assert!(c.send_file(&mut a, "/no/such/file.png").contains("could not be found"));
    // a group's people: its owner first, me marked; only the owner takes people out
    let group = c.list.iter().find(|x| x.group).unwrap().clone();
    c.choose(&group);
    c.load_open(&mut a);
    c.load_members(&mut a);
    let names: Vec<&str> = c.members.iter().map(|m| m.name.as_str()).collect();
    assert_eq!(names, ["Sam", "Lee", "Maya (you)"]);
    assert!(c.members[0].owner && c.members[2].me && !c.open.owner);
    assert!(c.remove_member(&mut a, LEE).contains("Only the person who made the group"));
    // pins (for everyone), saved messages (this device), forwarding, choosing several and deleting them, drafts, filters
    c.choose(&sam);
    c.load_open(&mut a);
    assert_eq!(c.pin(&mut a, 3, true), "Pinned for everyone in this chat.");
    assert!(by(&c, 3).pinned && fx.server.borrow().pins == [3]);
    assert_eq!(c.star(&mut a, 3, true), "Saved.");
    c.load_starred(&mut a);
    assert_eq!((c.starred.len(), c.starred[0].id, c.starred[0].chat.as_str()), (1, 3, "Sam"));
    c.forwarding = vec![3];
    assert_eq!(c.forward_to(&mut a, &lee), "Forwarded 1 message.");
    assert!(fx.server.borrow().dms.iter().any(|m| m.2 == LEE && m.3.starts_with("Great. I'm hosting")));
    c.compose.set("one");
    assert!(c.send(&mut a));
    c.compose.set("two");
    assert!(c.send(&mut a));
    let mine: Vec<i64> = c.messages.iter().rev().take(2).map(|m| m.id).collect();
    c.selecting = true;
    c.selected = vec![mine[0], mine[1], 3];
    assert!(c.selected_text().contains("Maya: one") || c.selected_text().contains(": one"));
    let words = c.delete_selected(&mut a);
    assert!(words.starts_with("Deleted 2 messages for everyone.") && words.contains("1 from others stayed"), "{}", words);
    assert!(!c.selecting && c.messages.iter().all(|m| !mine.contains(&m.id)));
    c.compose.set("half written");
    let group_chat = c.list.iter().find(|x| x.group).unwrap().clone();
    c.choose(&group_chat);
    assert!(c.compose.is_empty());
    c.choose(&sam);
    assert_eq!(c.compose.text(), "half written");
    assert_eq!(c.draft_of(&sam.key), Some("half written"));
    c.refresh(&mut a);
    c.filter = ChatFilter::Groups;
    assert!(c.shown_list().iter().all(|x| x.group));
    c.set_mark(&mut a, &lee, ChatMark::Archived, true);
    c.filter = ChatFilter::All;
    assert!(c.shown_list().iter().all(|x| x.key != lee));
    c.filter = ChatFilter::Archived;
    assert_eq!(c.shown_list().iter().map(|x| x.key.as_str()).collect::<Vec<_>>(), [lee.as_str()]);
    c.filter = ChatFilter::All;
}

#[test]
fn pins_edit_history_and_search_over_every_chat() {
    let _t = turn();
    let fx = fixture("round3");
    let mut a = fx.signed_in();
    let mut c = Chats::default();
    c.refresh(&mut a);
    let sam = c.list.iter().find(|x| !x.group && x.title == "Sam").unwrap().clone();
    c.choose(&sam);
    c.load_open(&mut a);
    // the pinned bar: the newest pinned message first, a tap goes on to the next, round to the newest again
    assert!(pin_bar(&c.messages, c.live.pin_cursor).is_none());
    assert_eq!(c.pin(&mut a, 1, true), "Pinned for everyone in this chat.");
    assert_eq!(c.pin(&mut a, 3, true), "Pinned for everyone in this chat.");
    let bar = pin_bar(&c.messages, c.live.pin_cursor).unwrap();
    assert_eq!((bar.id, bar.title()), (3, "Pinned message 1 of 2".to_string()));
    c.live.pin_cursor = bar.next_cursor();
    assert_eq!(pin_bar(&c.messages, c.live.pin_cursor).unwrap().id, 1);
    assert_eq!(c.pin(&mut a, 1, false), "Unpinned.");
    assert_eq!(pin_bar(&c.messages, 5).unwrap().title(), "Pinned message");
    // edit history: each edit keeps the words it replaced; the sheet lists them newest first under what the message says now
    c.compose.set("first words");
    assert!(c.send(&mut a), "{}", c.message);
    let mine = c.messages.last().unwrap().clone();
    assert!(a.edit_history(mine.id).is_empty(), "never edited: nothing kept");
    for words in ["second words", "third words"] {
        let m = c.messages.iter().find(|m| m.id == mine.id).unwrap().clone();
        c.start_edit(&m);
        c.compose.set(words);
        assert!(c.send(&mut a), "{}", c.message);
    }
    let versions = a.edit_history(mine.id);
    assert_eq!(versions.iter().map(|v| v.body.as_str()).collect::<Vec<_>>(), ["first words", "second words"]);
    assert!(versions.iter().all(|v| v.when > 0));
    let rows = history_rows(&versions, &c.messages.iter().find(|m| m.id == mine.id).unwrap().body);
    assert_eq!(rows.iter().map(|r| r.body.as_str()).collect::<Vec<_>>(), ["third words", "second words", "first words"]);
    // search over every conversation: the box's words, once they have stood still, give hits by conversation
    c.refresh(&mut a);
    c.search.set("map");
    c.search_all(&mut a, 10.0); // the words just changed: wait
    assert!(c.live.groups.is_empty());
    c.search_all(&mut a, 11.0);
    let found: Vec<(String, Vec<i64>)> = c.live.groups.iter().map(|g| (g.chat.clone(), g.hits.iter().map(|h| h.id).collect())).collect();
    assert_eq!(found, vec![("Saturday crew".to_string(), vec![40]), ("Sam".to_string(), vec![3])]);
    c.search.set("a");
    c.search_all(&mut a, 12.0);
    assert!(c.live.groups.is_empty(), "one letter is not searched");
    // a hit opens its conversation and asks to go to the message
    c.search.set("hosting");
    c.search_all(&mut a, 20.0);
    c.search_all(&mut a, 21.0);
    let g = c.live.groups[0].clone();
    assert!(c.open_hit(&g.key, g.hits[0].id));
    assert_eq!((c.open.title.as_str(), c.live.jump), ("Sam", Some(3)));
    assert!(!c.open_hit("d:nobody", 1));
}

#[test]
fn the_list_knows_typing_receipts_voice_sounds_and_the_time_zone() {
    let _t = turn();
    let fx = fixture("status");
    let t = now();
    {
        let mut srv = fx.server.borrow_mut();
        srv.dms.push((20, ME.into(), SAM.into(), "see you there".into(), t - 100));
        srv.sam_read = 2;
        srv.sam_typing = true;
    }
    let mut a = fx.signed_in();
    a.refresh_chats().unwrap();
    let sam_key = format!("d:{}", SAM);
    // the newest message of a chat and whether it is mine; nothing for a chat that is not there
    assert_eq!(a.chat_last(&sam_key), Some((20, t - 100, true)));
    assert_eq!(a.chat_last(&format!("d:{}", LEE)).map(|l| (l.0, l.2)), Some((5, false)));
    assert_eq!(a.chat_last("d:nobody"), None);
    // typing now; Sam read up to 2 and their app was online after my message: Delivered
    assert_eq!(a.chat_status(SAM, Some((20, t - 100))), Some((true, Receipt::Delivered)));
    // they read it: Seen
    fx.server.borrow_mut().sam_read = 20;
    fx.server.borrow_mut().sam_typing = false;
    assert_eq!(a.chat_status(SAM, Some((20, t - 100))), Some((false, Receipt::Seen)));
    // my newest message is not the chat's newest: no receipt asked for
    assert_eq!(a.chat_status(SAM, None), Some((false, Receipt::None)));
    assert!(a.chat_status("", None).is_none());
    // a voice message's sound: fetched once from this server's chat files, never from anywhere else
    let path = a.voice_fetch(VOICE_URL).expect("fetch");
    let bytes = fs::read(&path).unwrap();
    assert_eq!((&bytes[..4], bytes.len()), (&b"RIFF"[..], 844));
    let asked = fx.server.borrow().log.iter().filter(|r| r.url.ends_with("v1.wav")).count();
    assert_eq!(a.voice_fetch(VOICE_URL).unwrap(), path);
    assert_eq!(fx.server.borrow().log.iter().filter(|r| r.url.ends_with("v1.wav")).count(), asked, "fetched again");
    assert!(a.voice_fetch("https://elsewhere.example/v.wav").is_err());
    // playing needs a sound device: where there is none it says so in words and nothing is left playing
    assert_eq!(okay::voice::state(&path), okay::voice::State::Idle);
    match okay::voice::play(&path) {
        Ok(()) => assert!(!matches!(okay::voice::state(&path), okay::voice::State::Idle)),
        Err(e) => assert!(e.message.contains("udio") || e.message.contains("sound"), "{}", e.message),
    }
    okay::voice::stop();
    assert_eq!(okay::voice::state(&path), okay::voice::State::Idle);
    // the time zone: a whole number of minutes, within a day's reach
    let off = okay::utc_offset_seconds();
    assert!(off % 60 == 0 && off.abs() <= 14 * 3600, "{}", off);
}

#[test]
fn stickers_voice_messages_and_messages_for_later_in_a_conversation() {
    use okay::launcher_app::chatkinds::{parse_sticker, parse_voice, row_line, sticker_body, Sticker};
    let _t = turn();
    let fx = fixture("later");
    let t = now();
    fx.server.borrow_mut().dms.push((30, SAM.into(), ME.into(), format!("[Voice] 0:12 {}", VOICE_URL), t - 50));
    let mut a = fx.signed_in();
    let mut c = Chats::default();
    c.refresh(&mut a);
    let sam = c.list[0].clone();
    c.choose(&sam);
    c.load_open(&mut a);
    // a voice message is read as one, with its length
    let v = c.messages.iter().find_map(|m| parse_voice(&m.body)).expect("a voice message");
    assert_eq!((v.secs, v.url.as_str()), (12, VOICE_URL));
    // a tap fetches it (no worker here: on the spot), remembers its place, and plays it where there is a sound device
    assert!(c.voice_path(VOICE_URL).is_none());
    c.voice_tap(&mut a, VOICE_URL);
    let path = c.voice_path(VOICE_URL).expect("fetched").to_string();
    assert!(fs::metadata(&path).is_ok());
    okay::voice::stop();
    // a sticker goes as a message of its own kind and reads back; the list says it in words
    assert!(c.send_body(&mut a, &sticker_body(Sticker::Heart)), "{}", c.message);
    assert_eq!(fx.server.borrow().dms.last().map(|m| m.3.clone()), Some("[Sticker] okay:heart".to_string()));
    assert_eq!(c.messages.last().and_then(|m| parse_sticker(&m.body)), Some(Sticker::Heart));
    c.refresh(&mut a);
    let row = c.list.iter().find(|x| x.key == sam.key).unwrap();
    assert_eq!(row_line(row, false), "You: Sticker: heart");
    assert_eq!(row_line(row, true), "typing...");
    // a message for later: kept on this device, listed for the conversation, sent when its time comes and not before
    let at = t + 3600;
    c.schedule_message(&fx.data, "maya", &sam, "On my way", at);
    c.schedule_message(&fx.data, "maya", &sam, "Second", at + 60);
    assert_eq!(c.scheduled_here().iter().map(|m| m.body.as_str()).collect::<Vec<_>>(), ["On my way", "Second"]);
    let before = fx.server.borrow().dms.len();
    assert!(c.send_due(&mut a, &fx.data, "maya", at - 1).is_empty());
    assert_eq!(fx.server.borrow().dms.len(), before);
    // it survives the app being closed: another Chats reads the same file
    let mut again = Chats::default();
    again.load_scheduled(&fx.data, "maya");
    assert_eq!(again.scheduled.len(), 2);
    let id = again.scheduled[1].id;
    again.cancel_scheduled(&fx.data, "maya", id); // cancelled before its time
    let sent = c.send_due(&mut a, &fx.data, "maya", at + 10);
    assert_eq!(sent, ["Sent your scheduled message to Sam"]);
    assert_eq!(fx.server.borrow().dms.last().map(|m| (m.2.clone(), m.3.clone())), Some((SAM.to_string(), "On my way".to_string())));
    assert_eq!(c.scheduled.len(), 1); // the other one is still waiting here (this Chats did not know it was cancelled)
    // the file is the launcher's format: id, time, group, account, name, words
    let text = fs::read_to_string(fx.data.join("chat_scheduled_maya.cfg")).unwrap();
    assert!(text.contains(&format!("\t{}\t0\t{}\tSam\tSecond", at + 60, SAM)), "{}", text);
    // the @mention bar: the other person in a direct chat, the people in a group
    assert_eq!(c.mention_names(&mut a), ["Sam"]);
    let group = c.list.iter().find(|x| x.group).unwrap().clone();
    c.choose(&group);
    c.load_open(&mut a);
    let names = c.mention_names(&mut a);
    assert!(names.len() == 3 && names.iter().any(|n| n.to_lowercase().contains("lee")), "{:?}", names);
}

#[test]
fn the_list_orders_pinned_first_and_keeps_archived_apart() {
    let _t = turn();
    let fx = fixture("order");
    let mut a = fx.signed_in();
    let mut c = Chats::default();
    c.refresh(&mut a);
    let titles = |c: &Chats| c.shown_list().iter().map(|x| x.title.clone()).collect::<Vec<_>>();
    assert_eq!(titles(&c), ["Sam", "Saturday crew", "Lee"]);
    // pin Lee: first; archive the group: out of the list, in Archived, and its news does not count
    let lee = format!("d:{}", LEE);
    c.set_mark(&mut a, &lee, ChatMark::Pinned, true);
    c.set_mark(&mut a, "g:9", ChatMark::Archived, true);
    c.refresh(&mut a);
    assert_eq!(titles(&c), ["Lee", "Sam"]);
    c.filter = ChatFilter::Archived;
    assert_eq!(titles(&c), ["Saturday crew"]);
    assert_eq!(okay::launcher_app::chatkinds::archived_counts(&c.list).0, 1);
    // marked unread by hand: shows under Unread
    c.set_mark(&mut a, &format!("d:{}", SAM), ChatMark::MarkedUnread, true);
    c.refresh(&mut a);
    c.filter = ChatFilter::Unread;
    assert!(titles(&c).contains(&"Sam".to_string()));
}

#[test]
fn report_and_block() {
    let _t = turn();
    let fx = fixture("block");
    let mut a = fx.signed_in();
    let reasons = okay::report_reasons();
    assert_eq!(reasons.first().map(|r| r.0.as_str()), Some("spam"));
    a.report(ReportKind::Message, "3", "harassment", "").unwrap();
    assert!(a.message().starts_with("Report sent"));
    assert!(fx.server.borrow().reports[0].contains("\"target_type\":\"message\""));
    assert!(a.report(ReportKind::Player, ME, "spam", "").is_err()); // yourself
    let mut c = Chats::default();
    c.refresh(&mut a);
    assert_eq!(c.list.len(), 3);
    assert!(a.is_blocked(TROLL) && !a.is_blocked(LEE));
    a.block(LEE, "lee").unwrap();
    c.refresh(&mut a);
    assert_eq!(c.list.len(), 2);
    // a forum author blocked by name: their posts leave the forums
    let mut fo = Forums::default();
    fo.refresh(&mut a);
    let general = fo.sections[0].clone();
    assert_eq!((general.id, general.name.as_str(), general.threads), (0, "General", 1)); // Lee's and the troll's are gone
    a.block("", "sam").unwrap();
    fo.refresh(&mut a);
    assert_eq!(fo.sections[0].threads, 0);
}

#[test]
fn forums_sections_threads_and_replies() {
    let _t = turn();
    let fx = fixture("forums");
    let mut a = fx.signed_in();
    let mut fo = Forums::default();
    fo.refresh(&mut a);
    let names: Vec<&str> = fo.sections.iter().map(|s| s.name.as_str()).collect();
    assert_eq!(names, ["General", "Maps and levels", "Help"]);
    let counts: Vec<i64> = fo.sections.iter().map(|s| s.threads).collect();
    assert_eq!(counts, [2, 1, 0]);
    let general = fo.sections[0].clone();
    fo.open_section(&mut a, &general);
    // pinned first, then the newest
    let titles: Vec<&str> = fo.threads.iter().map(|t| t.title.as_str()).collect();
    assert_eq!(titles, ["Welcome to the OkaySpace forums", "How do I light a night scene?"]);
    assert_eq!((fo.threads[0].replies, fo.threads[1].replies), (1, 3));
    let t = fo.threads[1].clone();
    fo.open_thread(&t);
    fo.load_posts(&mut a);
    let who: Vec<&str> = fo.posts.iter().map(|p| p.author.as_str()).collect();
    assert_eq!(who, ["sam", "maya"]); // the troll's reply left out
    fo.reply.set("Thanks, that worked");
    assert!(fo.send_reply(&mut a));
    assert_eq!((fo.posts.len(), fo.reply.is_empty()), (3, true));
    // a new post in Maps and levels
    let maps = fo.sections[1].clone();
    fo.open_section(&mut a, &maps);
    fo.new_title.set("Snow map");
    assert!(fo.post_thread(&mut a), "{}", fo.message);
    assert_eq!(fo.threads[0].title, "Snow map");
    assert_eq!(fo.section.as_ref().map(|s| s.threads), Some(2));
    fo.new_title.set("");
    assert!(!fo.post_thread(&mut a)); // a title is needed
}

/// A server that fails (a 503, an answer that is not JSON, no answer): each read says why in plain words and keeps the rows read
/// before, so a page shows its error state or a small note over the old rows, never "nothing here".
#[test]
fn a_failing_server_is_an_error_and_keeps_the_last_rows() {
    let _t = turn();
    let fx = fixture("failing");
    let mut a = fx.signed_in();
    let mut social = okay::launcher_app::forms::Social::default();
    let mut chats = Chats::default();
    let mut forums = Forums::default();
    let mut servers = Servers::default();
    social.refresh(&mut a);
    chats.refresh(&mut a);
    forums.refresh(&mut a);
    servers.refresh(&mut a, 0.0);
    let general = forums.sections[0].clone();
    forums.open_section(&mut a, &general);
    forums.thread = forums.threads.first().cloned();
    assert!(forums.thread.is_some());
    assert!(social.read_error.is_empty() && chats.read_error.is_empty() && forums.read_error.is_empty() && servers.read_error.is_empty());
    let (friends, invites, chat_rows, sections, threads, server_rows) =
        (social.friends.len(), social.invites.len(), chats.list.len(), forums.sections.len(), forums.threads.len(), servers.list.len());
    assert!(friends > 0 && chat_rows > 0 && sections > 1 && server_rows > 0);
    for mode in 1..=3u8 {
        fx.server.borrow_mut().down = mode;
        social.refresh(&mut a);
        chats.refresh(&mut a);
        forums.refresh(&mut a);
        servers.refresh(&mut a, 0.0);
        for (what, why) in [("friends", &social.read_error), ("messages", &chats.read_error), ("forums", &forums.read_error), ("servers", &servers.read_error)] {
            assert!(!why.is_empty(), "{} said nothing with failure {}", what, mode);
            assert!(!why.contains("HTTP") && !why.contains("503"), "{}: {}", what, why);
        }
        // the rows read before stay
        assert_eq!(
            (social.friends.len(), social.invites.len(), chats.list.len(), forums.sections.len(), forums.threads.len(), servers.list.len()),
            (friends, invites, chat_rows, sections, threads, server_rows),
            "failure {}",
            mode
        );
        // the open post's replies too
        forums.load_posts(&mut a);
        assert!(!forums.posts_error.is_empty(), "failure {}", mode);
    }
    // and a server that is back clears it
    fx.server.borrow_mut().down = 0;
    social.refresh(&mut a);
    chats.refresh(&mut a);
    forums.refresh(&mut a);
    servers.refresh(&mut a, 0.0);
    assert!(social.read_error.is_empty() && chats.read_error.is_empty() && forums.read_error.is_empty() && servers.read_error.is_empty());
    // nothing read yet and the server fails: no rows and an error (the page shows its error state, not "No friends yet")
    let first = fixture("failing_first");
    first.server.borrow_mut().down = 1;
    let mut b = first.signed_in();
    let mut s2 = okay::launcher_app::forms::Social::default();
    s2.refresh(&mut b);
    assert!(s2.friends.is_empty() && !s2.read_error.is_empty());
}

#[test]
fn servers_list_and_search() {
    let _t = turn();
    let fx = fixture("servers");
    let mut a = fx.signed_in();
    let mut sv = Servers::default();
    sv.refresh(&mut a, 0.0);
    assert_eq!(sv.list.len(), 3); // the blocked host's server is not there
    assert!(sv.list.iter().all(|s| s.join_link.starts_with("okay://join?game=")));
    sv.search.set("star");
    assert_eq!(sv.shown().len(), 1);
    sv.search.set("eu west");
    assert_eq!(sv.shown().len(), 2);
    sv.search.set("island moss");
    assert_eq!(sv.shown().iter().map(|s| s.name.as_str()).collect::<Vec<_>>(), ["Builders only"]);
    sv.search.set("");
    assert_eq!(sv.shown().len(), 3);
}

/// The app at iPhone size (390 x 844 points, a notch and a home bar) with the sample data above, into OKAY_SHOT_DIR (never the
/// repository): every main page signed in and signed out, the sign-in page with and without the keyboard up (336 points, an
/// iPhone's), the side menu open, a sheet over the keyboard, and a conversation with a long message of mine and a party invite.
/// Skipped without it.
#[test]
fn phone_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir);
    fs::create_dir_all(&dir).unwrap();
    // (picture, --page, signed in, extra arguments)
    let shots: &[(&str, &str, bool, &[&str])] = &[
        ("home", "home", true, &[]),
        ("home_out", "home", false, &[]),
        ("menu", "home", true, &["--menu"]),
        ("menu_out", "home", false, &["--menu"]),
        ("signin", "signin", false, &[]),
        ("signin_keyboard", "signin", false, &["--keyboard", "336"]),
        ("messages", "messages", true, &[]),
        ("chat", "chat", true, &[]),
        ("chat_keyboard", "chat", true, &["--keyboard", "336"]),
        ("newgroup", "newgroup", true, &[]),
        ("games", "games", true, &[]),
        ("servers", "servers", true, &[]),
        ("forums", "forums", true, &[]),
        ("section", "section", true, &[]),
        ("post", "post", true, &[]),
        ("newpost", "newpost", true, &[]),
        ("projects", "projects", true, &[]),
        ("editor", "editor", true, &[]),
        ("profile", "profile", true, &[]),
        ("profile_out", "profile", false, &[]),
        ("friends", "friends", true, &[]),
        ("notifications", "notifications", true, &[]),
        ("settings", "settings", true, &[]),
        ("newscene_keyboard", "newscene", true, &["--keyboard", "336"]),
        // Messages' features
        ("chat_menu", "chat", true, &["--chat", "menu"]),
        ("chat_reply", "chat", true, &["--chat", "reply"]),
        ("chat_options", "chat", true, &["--chat", "options"]),
        ("chat_search", "chat", true, &["--chat", "search"]),
        ("chat_photo", "chat", true, &["--chat", "photo"]),
        ("group_options", "chat", true, &["--chat", "groupoptions"]),
        ("group_people", "chat", true, &["--chat", "people"]),
        ("newchat", "newchat", true, &[]),
        ("chat_select", "chat", true, &["--chat", "select"]),
        ("chat_forward", "chat", true, &["--chat", "forward"]),
        ("chat_info", "chat", true, &["--chat", "info"]),
        ("group_info", "chat", true, &["--chat", "groupinfo"]),
        ("saved", "saved", true, &[]),
    ];
    for (name, page, signed_in, extra) in shots {
        let fx = fixture(&format!("shot_{}", name));
        {
            // a long message of mine (it wraps inside its bubble) and a party invite from the launcher (a card, never its id)
            let t = now();
            let mut srv = fx.server.borrow_mut();
            srv.dms.push((
                7,
                ME.to_string(),
                SAM.to_string(),
                "Bringing Lee and the new desert map, and I fixed the spawn points so nobody starts inside a rock this time".into(),
                t - 200,
            ));
            srv.dms.push((8, SAM.to_string(), ME.to_string(), "[Party] 0b5c9e1a-7d1e-4c55-9a30-2f1d6c3b8e77\\nSam".into(), t - 100));
            // a photo, a message with a link, a mention and emoji, a reply, reactions and Seen
            srv.dms.push((
                10,
                SAM.to_string(),
                ME.to_string(),
                "@maya the map is on https://okay.example/maps/desert \u{1F525}\u{1F525} see you at 8 \u{1F44D}".into(),
                t - 80,
            ));
            srv.dms.push((11, ME.to_string(), SAM.to_string(), "Perfect, see you there".into(), t - 60));
            srv.dms.push((12, SAM.to_string(), ME.to_string(), "\u{1F602}\u{1F602}".into(), t - 50));
            srv.replies.push((11, 10));
            srv.reactions.push((10, "heart".into(), ME.into()));
            srv.reactions.push((10, "fire".into(), LEE.into()));
            srv.reactions.push((11, "thumbsup".into(), SAM.into()));
            srv.sam_read = 11;
            srv.pins.push(3);
        }

        let a = if *signed_in {
            let mut a = fx.signed_in();
            // a photo sent from this device (its picture is the app's launch screen), shown from the device's own copy
            let pic = fx.data.join("desert.png");
            okay::write_app_icon_png(&pic, 480, 320, false).unwrap();
            let mut c = Chats::default();
            c.refresh(&mut a);
            if let Some(sam) = c.list.iter().find(|x| x.title == "Sam").cloned() {
                c.choose(&sam);
                c.load_open(&mut a);
                assert_eq!(c.send_file(&mut a, &pic.to_string_lossy()), "Photo sent.");
                c.star(&mut a, 10, true); // one saved message for the Saved messages page
                c.star(&mut a, 3, true);
            }
            a
        } else {
            fx.account()
        };
        let shot = dir.join(format!("{}.png", name));
        let extra: Vec<&str> = ["--page", page].iter().chain(extra.iter()).copied().collect();
        common::phone_shot(a, &fx.data, &fx.config, &shot, 14, &extra);
    }
}

/// Pictures of Messages' later features (OKAY_SHOT_DIR; nothing without it): the list with a pinned chat, "typing..." and an
/// Archived row, the sticker grid, a conversation with a sticker and a voice message, Send later, the waiting messages, the
/// @mention bar and the Saved page.
#[test]
fn messages_more_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir);
    fs::create_dir_all(&dir).unwrap();
    let shots: &[(&str, &str, &[&str], u32)] = &[
        ("msg2_list", "messages", &[], 14),
        ("msg2_stickers", "chat", &["--chat", "stickers"], 14),
        ("msg2_chat", "chat", &[], 14),
        ("msg2_later", "chat", &["--chat", "later"], 14),
        ("msg2_waiting", "chat", &["--chat", "waiting"], 14),
        ("msg2_mention", "chat", &["--chat", "mention"], 14),
        ("msg2_saved", "saved", &[], 14),
        // a finger dragging "Server's up" to the right: part way (the arrow shows), and let go past the line (a reply starts)
        ("msg2_swipe_half", "chat", &["--drag-hold", "40,292,110,292,8,14"], 16),
        ("msg2_swipe_reply", "chat", &["--drag", "40,292,140,292,8,14"], 24),
    ];
    for (name, page, extra, frames) in shots {
        let fx = fixture(&format!("shot_{}", name));
        {
            let t = now();
            let mut srv = fx.server.borrow_mut();
            srv.dms.push((40, SAM.to_string(), ME.to_string(), format!("[Voice] 0:12 {}", VOICE_URL), t - 120));
            srv.dms.push((41, ME.to_string(), SAM.to_string(), "[Sticker] okay:heart".into(), t - 100));
            srv.dms.push((42, SAM.to_string(), ME.to_string(), "[Sticker] okay:thumbs up".into(), t - 90));
            if *name == "msg2_list" {
                srv.dms.push((43, ME.to_string(), LEE.to_string(), "Sent you the level, tell me what you think".into(), t - 20));
            }
            srv.sam_read = 41;
            srv.sam_typing = *name == "msg2_list";
        }
        let mut a = fx.signed_in();
        {
            let mut c = Chats::default();
            c.refresh(&mut a);
            if *name == "msg2_list" {
                c.set_mark(&mut a, &format!("d:{}", LEE), ChatMark::Pinned, true);
            }
            c.set_mark(&mut a, "g:9", ChatMark::Archived, true);
            if let Some(sam) = c.list.iter().find(|x| x.title == "Sam").cloned() {
                c.choose(&sam);
                c.load_open(&mut a);
                c.star(&mut a, 3, true);
                c.star(&mut a, 42, true);
            }
        }
        common::phone_shot(a, &fx.data, &fx.config, &dir.join(format!("{}.png", name)), *frames, &["--page", page].iter().chain(extra.iter()).copied().collect::<Vec<_>>());
    }
}

/// Pictures of the app's motion part way through, frame by frame (OKAY_SHOT_DIR; nothing without it): a page pushed, a back
/// swipe half way, let go and given up, a conversation pushed (the tab bar goes with the page under it), the side menu dragged
/// half way and let go, a sheet dragged down, the large title folding as the page scrolls. The finger is scripted (--drag).
#[test]
fn motion_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir).join("motion");
    fs::create_dir_all(&dir).unwrap();
    // (picture, --page, extra arguments, frames, pictures at)
    type Run<'a> = (&'a str, &'a str, &'a [&'a str], i32, &'a [i32]);
    let runs: &[Run] = &[
        ("push", "profile", &["--go", "settings"], 24, &[2, 4, 6, 8, 10, 14]),
        ("swipe_half", "settings", &["--drag-hold", "6,420,195,420,3,9"], 12, &[6]),
        ("swipe_back", "settings", &["--drag", "6,420,240,420,3,8"], 30, &[7, 10, 12, 14, 18]),
        ("swipe_cancel", "settings", &["--drag", "6,420,90,420,3,14"], 34, &[14, 16, 18, 22]),
        ("chat_push", "messages", &["--go", "chat"], 24, &[3, 6, 9, 12]),
        ("menu_half", "home", &["--drag-hold", "6,420,150,420,3,9"], 12, &[]),
        ("menu_open", "home", &["--drag", "6,420,200,420,3,6"], 26, &[8, 10, 13]),
        ("sheet_drag", "newscene", &["--drag-hold", "195,182,195,330,3,9"], 12, &[]),
        ("title_0", "home", &["--scroll", "0"], 6, &[]),
        ("title_25", "home", &["--scroll", "25"], 6, &[]),
        ("title_40", "home", &["--scroll", "40"], 6, &[]),
        ("title_80", "home", &["--scroll", "80"], 6, &[]),
        ("menu", "messages", &["--menu"], 6, &[]),
    ];
    for (name, page, extra, frames, shots) in runs {
        let fx = fixture(&format!("motion_{}", name));
        let shot = dir.join(format!("{}.png", name));
        let list = shots.iter().map(|n| n.to_string()).collect::<Vec<_>>().join(",");
        let mut args: Vec<&str> = vec!["--page", page];
        args.extend(extra.iter().copied());
        if !shots.is_empty() {
            args.extend(["--shots", list.as_str()]);
        }
        common::phone_shot(fx.signed_in(), &fx.data, &fx.config, &shot, *frames as u32, &args);
    }
}

/// Frame times of the app at iPhone size drawn at 3 pixels a point (1170 x 2532, the phone's own pixels), for the painter's speed
/// work: signed in with the sample data, `OKAY_PERF_ARGS` the app's arguments (a page, --menu, --go PAGE, --frames N), with
/// OKAY_UI_SCALE=3 and OKAY_PERF_DUMP set by the caller (the Engine C interface prints the averages; OKAY_UI_DRAG keeps a finger
/// moving). Skipped without OKAY_PERF_ARGS.
#[test]
fn phone_timing() {
    let Ok(extra) = std::env::var("OKAY_PERF_ARGS") else { return };
    let _t = turn();
    let fx = fixture("timing");
    let a = fx.signed_in();
    let mut args: Vec<String> =
        ["--data", &fx.data.to_string_lossy(), "--config", &fx.config.to_string_lossy(), "--size", "390x844", "--safe-area", "0,47,0,34"]
            .iter()
            .map(|s| s.to_string())
            .collect();
    args.extend(extra.split_whitespace().map(|s| s.to_string()));
    let mut r = okay::launcher_app::start_with_account(args, a).expect("start").expect("a window");
    while r.frame() {}
    assert_eq!(r.code, 0);
}
