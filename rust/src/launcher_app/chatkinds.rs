//! The special messages of Messages and the rules around them, all pure so they are tested as is: how a sticker and a voice
//! message sit in a message's words (the same "[Kind] ..." style the launcher uses for files, voice and party invites, so
//! the launcher shows a readable line for a sticker), the plain line the conversation list shows for them, the times
//! "Send later" offers, the order of the list (pinned first, archived apart) and the @mention suggestions while writing.
//! Written from the launcher's own message bodies ("[Voice] m:ss <url>", "[Sticker] ...") and plain date arithmetic.

use crate::Chat;

// ---- stickers ------------------------------------------------------------------------------------------------------------

/// The stickers we draw (chatsticker.rs). Their names travel in the message, so they never change.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sticker {
    ThumbsUp,
    Heart,
    Laugh,
    Party,
    Fire,
    Sad,
    Wave,
    Star,
    Check,
    Question,
    Cool,
    Wow,
    Sleepy,
    Love,
}

/// The words a sticker message starts with (the launcher's own kind: its list shows it as "Sticker").
pub const STICKER_PREFIX: &str = "[Sticker] ";
/// What comes before our sticker's name, where the launcher's stickers have a picture's address ("okay:heart").
const STICKER_SCHEME: &str = "okay:";

impl Sticker {
    pub const ALL: [Sticker; 14] = [
        Sticker::ThumbsUp,
        Sticker::Heart,
        Sticker::Laugh,
        Sticker::Party,
        Sticker::Fire,
        Sticker::Sad,
        Sticker::Wave,
        Sticker::Star,
        Sticker::Check,
        Sticker::Question,
        Sticker::Cool,
        Sticker::Wow,
        Sticker::Sleepy,
        Sticker::Love,
    ];
    /// The name in the message and in the plain line ("Sticker: heart").
    pub fn key(self) -> &'static str {
        match self {
            Sticker::ThumbsUp => "thumbs up",
            Sticker::Heart => "heart",
            Sticker::Laugh => "laughing",
            Sticker::Party => "party",
            Sticker::Fire => "fire",
            Sticker::Sad => "sad",
            Sticker::Wave => "wave",
            Sticker::Star => "star",
            Sticker::Check => "check",
            Sticker::Question => "question",
            Sticker::Cool => "cool",
            Sticker::Wow => "wow",
            Sticker::Sleepy => "sleepy",
            Sticker::Love => "love",
        }
    }
    pub fn from_key(key: &str) -> Option<Sticker> {
        Sticker::ALL.iter().copied().find(|s| s.key() == key.trim())
    }
}

/// The message that sends `s`: "[Sticker] okay:heart".
pub fn sticker_body(s: Sticker) -> String {
    format!("{}{}{}", STICKER_PREFIX, STICKER_SCHEME, s.key())
}

/// The sticker a message holds, when it is one of ours.
pub fn parse_sticker(body: &str) -> Option<Sticker> {
    let rest = body.trim().strip_prefix(STICKER_PREFIX)?;
    Sticker::from_key(rest.trim().strip_prefix(STICKER_SCHEME)?)
}

// ---- voice messages --------------------------------------------------------------------------------------------------------

/// A voice message as the launcher sends it: "[Voice] m:ss <address of the sound>".
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Voice {
    pub secs: u32,
    pub url: String,
}

pub fn parse_voice(body: &str) -> Option<Voice> {
    let rest = body.trim().strip_prefix("[Voice] ")?;
    let (clock, url) = rest.split_once(' ')?;
    let (m, s) = clock.split_once(':')?;
    let (m, s): (u32, u32) = (m.parse().ok()?, s.parse().ok()?);
    if s >= 60 || !url.starts_with("http") {
        return None;
    }
    Some(Voice { secs: m * 60 + s, url: url.trim().to_string() })
}

/// 72 seconds as "1:12".
pub fn clock(secs: u32) -> String {
    format!("{}:{:02}", secs / 60, secs % 60)
}

/// How far a clip has played, as the bar's fraction and the time shown beside it ("0:07 / 0:12"; the whole length when it is
/// not playing).
pub fn voice_progress(frac: f32, total: u32, playing: bool) -> (f32, String) {
    if !playing {
        return (0.0, clock(total));
    }
    let f = frac.clamp(0.0, 1.0);
    (f, format!("{} / {}", clock((f * total as f32).round() as u32), clock(total)))
}

// ---- the list's line ---------------------------------------------------------------------------------------------------------

/// The last line of a conversation as the list shows it: a sticker as "Sticker: heart", a voice message as "Voice message 0:12",
/// the "You: " or "sam: " in front kept.
pub fn list_line(line: &str) -> String {
    // the speaker's part, when there is one in front of a "[Kind]" body
    let (who, body) = match line.find(": [") {
        Some(i) => (&line[..i + 2], &line[i + 2..]),
        None => ("", line),
    };
    let shown = if body.starts_with(STICKER_PREFIX) {
        match parse_sticker(body) {
            Some(s) => format!("Sticker: {}", s.key()),
            None => "Sticker".to_string(),
        }
    } else if let Some(v) = parse_voice(body) {
        format!("Voice message {}", clock(v.secs))
    } else if body.starts_with("[Voice] ") {
        "Voice message".to_string()
    } else {
        return line.to_string();
    };
    format!("{}{}", who, shown)
}

// ---- the list's order --------------------------------------------------------------------------------------------------------

/// The last line's words for a conversation (a draft is shown by the caller): "typing..." while the other person types, else the
/// line with its kind made plain.
pub fn row_line(c: &Chat, typing: bool) -> String {
    if typing && !c.group {
        return "typing...".to_string();
    }
    if c.line.is_empty() {
        "No messages yet".to_string()
    } else {
        list_line(&c.line)
    }
}

/// The list a filter shows: pinned first, then the newest message first (stable inside each).
pub fn ordered(list: &[Chat], keep: impl Fn(&Chat) -> bool) -> Vec<Chat> {
    let mut v: Vec<Chat> = list.iter().filter(|c| keep(c)).cloned().collect();
    v.sort_by(|a, b| b.pinned.cmp(&a.pinned).then(b.when.cmp(&a.when)));
    v
}

/// How many conversations are archived (the "Archived" row at the bottom of the list), and how many of them have news.
pub fn archived_counts(list: &[Chat]) -> (usize, usize) {
    let a: Vec<&Chat> = list.iter().filter(|c| c.archived).collect();
    (a.len(), a.iter().filter(|c| c.unread > 0 || c.marked_unread).count())
}

// ---- Send later --------------------------------------------------------------------------------------------------------------

/// A day's seconds.
pub const DAY: i64 = 86_400;

/// The start of the local day `t` falls in; `utc_offset` is the device's offset from UTC in seconds (so "tonight" means
/// tonight where the person is).
pub fn day_start(t: i64, utc_offset: i64) -> i64 {
    (t + utc_offset).div_euclid(DAY) * DAY - utc_offset
}

/// The times "Send later" offers from `now`: in 1 hour, tonight at 8 pm (tomorrow's when it is less than an hour away), tomorrow
/// at 9 am (the day after's when that is less than an hour away). Each is a label and Unix seconds, always in the future.
pub fn send_later_choices(now: i64, utc_offset: i64) -> Vec<(&'static str, i64)> {
    let today = day_start(now, utc_offset);
    let mut tonight = today + 20 * 3600;
    if tonight < now + 3600 {
        tonight += DAY;
    }
    let mut morning = today + DAY + 9 * 3600;
    if morning <= now + 3600 {
        morning += DAY;
    }
    vec![("In 1 hour", now + 3600), ("Tonight at 8 pm", tonight), ("Tomorrow at 9 am", morning)]
}

/// "2026-12-05 18:30" into Unix seconds in the device's time (None when it does not read or is not a real date and time).
pub fn parse_when(text: &str, utc_offset: i64) -> Option<i64> {
    let (d, h) = text.trim().split_once(' ')?;
    let mut dp = d.split('-');
    let (y, mo, da): (i64, i64, i64) = (dp.next()?.parse().ok()?, dp.next()?.parse().ok()?, dp.next()?.parse().ok()?);
    if dp.next().is_some() {
        return None;
    }
    let mut hp = h.trim().split(':');
    let (hh, mm): (i64, i64) = (hp.next()?.parse().ok()?, hp.next()?.parse().ok()?);
    if hp.next().is_some() || !(1..=12).contains(&mo) || !(0..24).contains(&hh) || !(0..60).contains(&mm) || !(1970..=2200).contains(&y) || !(1..=days_in(y, mo)).contains(&da) {
        return None;
    }
    Some(days_from_civil(y, mo, da) * DAY + hh * 3600 + mm * 60 - utc_offset)
}

fn days_in(y: i64, m: i64) -> i64 {
    match m {
        2 if (y % 4 == 0 && y % 100 != 0) || y % 400 == 0 => 29,
        2 => 28,
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    }
}

/// Days since 1970-01-01 of a calendar date (the proleptic Gregorian calendar; standard day-count arithmetic).
pub fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let doy = (153 * (if m > 2 { m - 3 } else { m + 9 }) + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

/// The calendar date of a day count (the opposite of [`days_from_civil`]).
pub fn civil_from_days(z: i64) -> (i64, i64, i64) {
    let z = z + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    (if m <= 2 { y + 1 } else { y }, m, d)
}

/// A time in words for the list of scheduled messages: "today at 18:30", "tomorrow at 09:00", "2026-12-05 at 09:00".
pub fn when_words(at: i64, now: i64, utc_offset: i64) -> String {
    let local = at + utc_offset;
    let (h, m) = (local.rem_euclid(DAY) / 3600, local.rem_euclid(DAY) % 3600 / 60);
    let days = (at + utc_offset).div_euclid(DAY) - (now + utc_offset).div_euclid(DAY);
    match days {
        0 => format!("today at {:02}:{:02}", h, m),
        1 => format!("tomorrow at {:02}:{:02}", h, m),
        _ => {
            let (y, mo, d) = civil_from_days(local.div_euclid(DAY));
            format!("{:04}-{:02}-{:02} at {:02}:{:02}", y, mo, d, h, m)
        }
    }
}

/// A message waiting for its time. Kept in the same file the launcher keeps (scheduled.cfg: one line each, "id, time, group,
/// uid, name, body" with tabs and line breaks escaped), here with the conversation's key.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Scheduled {
    pub id: i64,
    pub at: i64,
    /// "d:<account id>" or "g:<group id>".
    pub key: String,
    pub name: String,
    pub body: String,
}

fn esc(s: &str) -> String {
    let mut o = String::new();
    for c in s.chars() {
        match c {
            '\\' => o.push_str("\\\\"),
            '\n' => o.push_str("\\n"),
            '\t' => o.push_str("\\t"),
            '\r' => {}
            c => o.push(c),
        }
    }
    o
}

fn unesc(s: &str) -> String {
    let mut o = String::new();
    let mut it = s.chars();
    while let Some(c) = it.next() {
        if c == '\\' {
            match it.next() {
                Some('n') => o.push('\n'),
                Some('t') => o.push('\t'),
                Some(x) => o.push(x),
                None => {}
            }
        } else {
            o.push(c);
        }
    }
    o
}

/// The saved file's text for `list`.
pub fn scheduled_to_text(list: &[Scheduled]) -> String {
    let mut t = String::new();
    for m in list {
        let (group, uid) = match m.key.split_once(':') {
            Some(("g", n)) => (n.parse::<i64>().unwrap_or(0), String::new()),
            Some((_, u)) => (0, u.to_string()),
            None => (0, String::new()),
        };
        t.push_str(&format!("{}\t{}\t{}\t{}\t{}\t{}\n", m.id, m.at, group, esc(&uid), esc(&m.name), esc(&m.body)));
    }
    t
}

/// The list in a saved file's text (a line that does not read is skipped).
pub fn scheduled_from_text(text: &str) -> Vec<Scheduled> {
    let mut out = Vec::new();
    for line in text.lines() {
        let c: Vec<&str> = line.split('\t').collect();
        if c.len() < 6 {
            continue;
        }
        let (Ok(id), Ok(at), Ok(group)) = (c[0].parse::<i64>(), c[1].parse::<i64>(), c[2].parse::<i64>()) else { continue };
        let uid = unesc(c[3]);
        let key = if group > 0 {
            format!("g:{}", group)
        } else if !uid.is_empty() {
            format!("d:{}", uid)
        } else {
            continue;
        };
        let body = unesc(c[5]);
        if id > 0 && !body.is_empty() {
            out.push(Scheduled { id, at, key, name: unesc(c[4]), body });
        }
    }
    out
}

/// Add a message to the list (the next free id), keeping it in the order of its time.
pub fn schedule(list: &mut Vec<Scheduled>, key: &str, name: &str, body: &str, at: i64) -> i64 {
    let id = list.iter().map(|m| m.id).max().unwrap_or(0) + 1;
    list.push(Scheduled { id, at, key: key.to_string(), name: name.to_string(), body: body.to_string() });
    list.sort_by_key(|m| (m.at, m.id));
    id
}

/// The messages whose time has come (taken out of the list, oldest time first).
pub fn take_due(list: &mut Vec<Scheduled>, now: i64) -> Vec<Scheduled> {
    let (due, rest): (Vec<Scheduled>, Vec<Scheduled>) = list.drain(..).partition(|m| m.at <= now);
    *list = rest;
    due
}

// ---- @mentions ---------------------------------------------------------------------------------------------------------------

/// The word being typed when it starts with "@": (where the "@" is in `text`, the letters after it). None when the last word is
/// not a mention being typed.
pub fn mention_query(text: &str) -> Option<(usize, String)> {
    let start = text.char_indices().rev().find(|(_, c)| c.is_whitespace()).map(|(i, c)| i + c.len_utf8()).unwrap_or(0);
    let rest = text[start..].strip_prefix('@')?;
    if rest.chars().all(|c| c.is_alphanumeric() || c == '_') {
        Some((start, rest.to_string()))
    } else {
        None
    }
}

/// Up to `max` names that start with `query` (any case; spaces in a name are ignored), in the order given. `me` is left out.
pub fn mention_suggestions(query: &str, names: &[String], me: &str, max: usize) -> Vec<String> {
    let q = query.to_lowercase();
    let plain = |s: &str| s.to_lowercase().replace(' ', "");
    names.iter().filter(|n| !n.is_empty() && n.as_str() != me && plain(n).starts_with(&q)).take(max).cloned().collect()
}

/// The text with the mention being typed (from `at`) replaced by "@name ".
pub fn complete_mention(text: &str, at: usize, name: &str) -> String {
    format!("{}@{} ", &text[..at], name)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn chat(key: &str, when: i64, pinned: bool) -> Chat {
        Chat {
            key: key.into(),
            title: key.into(),
            line: String::new(),
            peer: String::new(),
            when,
            unread: 0,
            group: false,
            members: 0,
            online: false,
            pinned,
            muted: false,
            marked_unread: false,
            owner: false,
            archived: false,
        }
    }

    #[test]
    fn a_sticker_round_trips_and_every_one_has_its_own_name() {
        for s in Sticker::ALL {
            assert_eq!(parse_sticker(&sticker_body(s)), Some(s));
        }
        assert_eq!(sticker_body(Sticker::Heart), "[Sticker] okay:heart");
        let mut keys: Vec<&str> = Sticker::ALL.iter().map(|s| s.key()).collect();
        keys.sort();
        keys.dedup();
        assert_eq!(keys.len(), Sticker::ALL.len());
        assert!((12..=16).contains(&Sticker::ALL.len()));
    }

    #[test]
    fn what_is_not_one_of_our_stickers_is_not_parsed() {
        assert_eq!(parse_sticker("hello"), None);
        assert_eq!(parse_sticker("[Sticker] okay:nothing"), None);
        // the launcher's own stickers carry a picture's address: not ours to draw
        assert_eq!(parse_sticker("[Sticker] https://example.com/a.png"), None);
        assert_eq!(parse_sticker("  [Sticker] okay:fire \n"), Some(Sticker::Fire));
    }

    #[test]
    fn the_list_says_what_a_special_message_is_in_plain_words() {
        assert_eq!(list_line("You: [Sticker] okay:heart"), "You: Sticker: heart");
        assert_eq!(list_line("[Sticker] okay:thumbs up"), "Sticker: thumbs up");
        assert_eq!(list_line("sam: [Sticker] https://x.test/a.png"), "sam: Sticker");
        assert_eq!(list_line("sam: [Voice] 0:12 https://x.test/v.wav"), "sam: Voice message 0:12");
        assert_eq!(list_line("[Voice] bad"), "Voice message");
        assert_eq!(list_line("You: see you [Sticker] later"), "You: see you [Sticker] later"); // only a kind at the start
        assert_eq!(list_line("hello"), "hello");
    }

    #[test]
    fn a_voice_message_is_read_with_its_length() {
        let v = parse_voice("[Voice] 1:07 https://x.test/chat/v.wav").unwrap();
        assert_eq!((v.secs, v.url.as_str()), (67, "https://x.test/chat/v.wav"));
        assert_eq!(parse_voice("[Voice] 0:75 https://x.test/v.wav"), None);
        assert_eq!(parse_voice("[Voice] 0:05 ftp://x.test/v.wav"), None);
        assert_eq!(parse_voice("Voice 0:05 https://x"), None);
        assert_eq!(clock(67), "1:07");
        assert_eq!(voice_progress(0.5, 12, true), (0.5, "0:06 / 0:12".to_string()));
        assert_eq!(voice_progress(0.9, 12, false), (0.0, "0:12".to_string()));
        assert_eq!(voice_progress(3.0, 12, true).0, 1.0);
    }

    #[test]
    fn typing_shows_in_place_of_the_last_line_in_a_direct_chat_only() {
        let mut c = chat("d:x", 5, false);
        c.line = "You: hi".into();
        assert_eq!(row_line(&c, false), "You: hi");
        assert_eq!(row_line(&c, true), "typing...");
        c.group = true;
        assert_eq!(row_line(&c, true), "You: hi");
        c.line.clear();
        assert_eq!(row_line(&c, false), "No messages yet");
    }

    #[test]
    fn the_list_puts_pinned_first_then_newest_and_archived_apart() {
        let mut arch = chat("d:old", 900, false);
        arch.archived = true;
        arch.marked_unread = true;
        let list = vec![chat("d:a", 10, false), chat("d:b", 30, false), chat("d:c", 20, true), chat("d:d", 5, true), arch];
        let keys: Vec<String> = ordered(&list, |c| !c.archived).into_iter().map(|c| c.key).collect();
        assert_eq!(keys, vec!["d:c", "d:d", "d:b", "d:a"]);
        let only: Vec<String> = ordered(&list, |c| c.archived).into_iter().map(|c| c.key).collect();
        assert_eq!(only, vec!["d:old"]);
        assert_eq!(archived_counts(&list), (1, 1));
        assert_eq!(archived_counts(&list[..4]), (0, 0));
    }

    #[test]
    fn send_later_offers_three_future_times() {
        let off = 3600; // UTC+1
        let now = parse_when("2026-12-02 15:00", off).unwrap();
        let c = send_later_choices(now, off);
        assert_eq!(c[0], ("In 1 hour", now + 3600));
        assert_eq!(c[1].1, parse_when("2026-12-02 20:00", off).unwrap()); // tonight
        assert_eq!(c[2].1, parse_when("2026-12-03 09:00", off).unwrap()); // tomorrow morning
        // late evening: tonight is tomorrow's 8 pm, and 9 am is still the next morning
        let late = parse_when("2026-12-02 19:30", off).unwrap();
        let c = send_later_choices(late, off);
        assert_eq!(c[1].1, parse_when("2026-12-03 20:00", off).unwrap());
        assert_eq!(c[2].1, parse_when("2026-12-03 09:00", off).unwrap());
        // just after midnight: "tomorrow" at 9 am is the next day's
        let night = parse_when("2026-12-03 00:30", off).unwrap();
        assert_eq!(send_later_choices(night, off)[2].1, parse_when("2026-12-04 09:00", off).unwrap());
        for (_, t) in send_later_choices(late, off) {
            assert!(t > late);
        }
    }

    #[test]
    fn a_typed_date_and_time_is_read_or_refused() {
        assert_eq!(parse_when("1970-01-02 00:00", 0), Some(86_400));
        assert_eq!(parse_when(" 2028-02-29 23:59 ", 0), parse_when("2028-02-29 23:59", 0));
        assert!(parse_when("2028-02-29 23:59", 0).is_some());
        assert_eq!(parse_when("2026-02-29 10:00", 0), None); // not a leap year
        assert_eq!(parse_when("2026-13-01 10:00", 0), None);
        assert_eq!(parse_when("2026-12-01 24:00", 0), None);
        assert_eq!(parse_when("2026-12-01", 0), None);
        assert_eq!(parse_when("tomorrow", 0), None);
        // the device's offset moves the instant, not the wall clock
        assert_eq!(parse_when("2026-12-02 10:00", 7200), Some(parse_when("2026-12-02 10:00", 0).unwrap() - 7200));
        assert_eq!(parse_when("2026-12-02 10:00", 0), Some(1_796_205_600));
    }

    #[test]
    fn days_and_dates_go_both_ways() {
        for (y, m, d) in [(1970, 1, 1), (2000, 2, 29), (2026, 12, 2), (1999, 12, 31), (2100, 3, 1)] {
            assert_eq!(civil_from_days(days_from_civil(y, m, d)), (y, m, d));
        }
        assert_eq!(days_from_civil(1970, 1, 1), 0);
        assert_eq!(days_from_civil(2000, 3, 1) - days_from_civil(2000, 2, 28), 2);
    }

    #[test]
    fn a_time_is_said_in_words() {
        let now = parse_when("2026-12-02 15:00", 0).unwrap();
        assert_eq!(when_words(parse_when("2026-12-02 18:30", 0).unwrap(), now, 0), "today at 18:30");
        assert_eq!(when_words(parse_when("2026-12-03 09:05", 0).unwrap(), now, 0), "tomorrow at 09:05");
        assert_eq!(when_words(parse_when("2026-12-09 09:00", 0).unwrap(), now, 0), "2026-12-09 at 09:00");
        let off = -5 * 3600;
        let now = parse_when("2026-12-02 22:00", off).unwrap();
        assert_eq!(when_words(parse_when("2026-12-02 23:30", off).unwrap(), now, off), "today at 23:30");
    }

    #[test]
    fn scheduled_messages_keep_their_order_save_and_come_due() {
        let mut l = Vec::new();
        let a = schedule(&mut l, "d:abc", "Alex", "late one", 200);
        let b = schedule(&mut l, "g:7", "Crew", "line one\nline\ttwo \\ end", 100);
        assert_eq!((a, b), (1, 2));
        assert_eq!(l.iter().map(|m| m.id).collect::<Vec<_>>(), vec![2, 1]); // by time
        let text = scheduled_to_text(&l);
        assert!(text.starts_with("2\t100\t7\t\tCrew\t")); // the launcher's columns: id, time, group, uid, name, body
        assert!(text.contains("1\t200\t0\tabc\tAlex\tlate one"));
        assert_eq!(scheduled_from_text(&text), l);
        assert!(scheduled_from_text("junk\n1\t2\t3\n0\t5\t0\tx\tn\tb\n3\t5\t0\t\tn\tb\n").is_empty()); // bad lines are skipped
        let due = take_due(&mut l, 150);
        assert_eq!(due.iter().map(|m| m.id).collect::<Vec<_>>(), vec![2]);
        assert_eq!(l.len(), 1);
        assert!(take_due(&mut l, 150).is_empty());
        assert_eq!(take_due(&mut l, 200).len(), 1);
        assert_eq!(schedule(&mut l, "d:z", "Z", "x", 1), 1); // ids start again from an empty list
    }

    #[test]
    fn a_mention_is_found_in_the_word_being_typed() {
        assert_eq!(mention_query("hi @al"), Some((3, "al".to_string())));
        assert_eq!(mention_query("@"), Some((0, String::new())));
        assert_eq!(mention_query("hi @al "), None); // the word is finished
        assert_eq!(mention_query("mail me@al"), None); // not at the start of a word
        assert_eq!(mention_query("hello"), None);
        assert_eq!(mention_query("a\n@b_1"), Some((2, "b_1".to_string())));
        assert_eq!(mention_query("@\u{e9}"), Some((0, "\u{e9}".to_string())));
    }

    #[test]
    fn mention_suggestions_match_the_start_leave_me_out_and_fill_in() {
        let names: Vec<String> = ["Alex Rivera", "alice", "Bo", "Me"].iter().map(|s| s.to_string()).collect();
        assert_eq!(mention_suggestions("al", &names, "Me", 5), vec!["Alex Rivera", "alice"]);
        assert_eq!(mention_suggestions("alexr", &names, "Me", 5), vec!["Alex Rivera"]); // spaces are ignored
        assert_eq!(mention_suggestions("", &names, "Me", 2), vec!["Alex Rivera", "alice"]);
        assert!(mention_suggestions("m", &names, "Me", 5).is_empty());
        assert_eq!(complete_mention("hi @al", 3, "alice"), "hi @alice ");
        let (at, _) = mention_query("a @x").unwrap();
        assert_eq!(complete_mention("a @x", at, "Bo"), "a @Bo ");
    }
}
