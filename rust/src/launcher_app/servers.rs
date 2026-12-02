//! The game servers: the list (the public listing, then favourites and servers played before that are not listed now) with
//! a ping for each (the launcher's own UDP server query, polled once a frame so the list never waits), search, filters (show
//! all, favourites or played before; hide full; hide password; a region; a game), sorting (most players, lowest ping, name), a
//! fresh read every 30 seconds while the list is shown, and a server's page: its details, who is playing, Join (on a computer),
//! Copy join link, Share, Favourite, Report and Block the host. What a button does is one call of the account
//! ([`crate::Account`]'s server calls: engine/src/CApi/Servers.cpp) or of the launcher (joining). Moved out of community.rs and
//! forms.rs (no copy left there).

use super::forms::{Act, ReportTarget};
use super::kit::Variant;
use super::nav::Page;
use super::style::{self, space, text};
use super::App;
use crate::{Account, Frame, GameServer, Icon, Ping, ReportKind, Rgba, ServerPlayer, TextBox};

/// Seconds between fresh reads of the list while it is shown.
pub const AUTO_REFRESH: f64 = 30.0;

/// Which servers the list shows.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum Only {
    #[default]
    All,
    Favourites,
    /// Servers joined before (from here or the launcher).
    Played,
}

/// The list's order.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum ServerSort {
    #[default]
    Players,
    Ping,
    Name,
}

impl ServerSort {
    pub const ALL: [ServerSort; 3] = [ServerSort::Players, ServerSort::Ping, ServerSort::Name];
    pub fn label(self) -> &'static str {
        match self {
            ServerSort::Players => "Most players",
            ServerSort::Ping => "Lowest ping",
            ServerSort::Name => "Name",
        }
    }
}

/// What the filters let through.
#[derive(Clone, Debug, PartialEq, Eq, Default)]
pub struct ServerFilter {
    pub only: Only,
    pub hide_full: bool,
    pub hide_password: bool,
    /// "" = every region / game.
    pub region: String,
    pub game: String,
}

impl ServerFilter {
    /// How many filters are on (for the Filters button's count).
    pub fn count(&self) -> usize {
        [self.only != Only::All, self.hide_full, self.hide_password, !self.region.is_empty(), !self.game.is_empty()]
            .iter()
            .filter(|b| **b)
            .count()
    }
}

/// A server matches a search when its name, game, map or region has every word of it (any case).
pub fn server_matches(s: &GameServer, query: &str) -> bool {
    let hay = format!("{} {} {} {}", s.name, s.game, s.map, s.region).to_lowercase();
    query.to_lowercase().split_whitespace().all(|w| hay.contains(w))
}

pub fn full(s: &GameServer) -> bool {
    s.max_players > 0 && s.players >= s.max_players
}

/// The servers the search and the filters let through, in `sort`'s order: their places in `list`.
pub fn shown(list: &[GameServer], query: &str, filter: &ServerFilter, sort: ServerSort) -> Vec<usize> {
    let mut v: Vec<usize> = (0..list.len())
        .filter(|&i| {
            let s = &list[i];
            server_matches(s, query)
                && match filter.only {
                    Only::All => s.listed || s.favorite,
                    Only::Favourites => s.favorite,
                    Only::Played => s.last_played > 0,
                }
                && !(filter.hide_full && full(s))
                && !(filter.hide_password && s.password)
                && (filter.region.is_empty() || s.region == filter.region)
                && (filter.game.is_empty() || s.game == filter.game)
        })
        .collect();
    let ping_key = |s: &GameServer| match s.ping {
        Ping::Ms(ms) => ms,
        _ => i32::MAX,
    };
    v.sort_by(|&a, &b| {
        let (x, y) = (&list[a], &list[b]);
        match sort {
            ServerSort::Players => y.players.cmp(&x.players).then(ping_key(x).cmp(&ping_key(y))),
            ServerSort::Ping => ping_key(x).cmp(&ping_key(y)).then(y.players.cmp(&x.players)),
            ServerSort::Name => x.name.to_lowercase().cmp(&y.name.to_lowercase()),
        }
        .then(y.listed.cmp(&x.listed))
    });
    if filter.only == Only::Played {
        v.sort_by(|&a, &b| list[b].last_played.cmp(&list[a].last_played));
    }
    v
}

/// The regions (or games) the list has, each once, in order: for the filter's choices.
pub fn distinct(list: &[GameServer], pick: impl Fn(&GameServer) -> &str) -> Vec<String> {
    let mut v: Vec<String> = list.iter().map(|s| pick(s).to_string()).filter(|s| !s.is_empty()).collect();
    v.sort_by_key(|s| s.to_lowercase());
    v.dedup();
    v
}

/// How good a ping is: 0 good (under 60 ms), 1 fair (under 120 ms), 2 poor, 3 none.
pub fn ping_level(p: Ping) -> u8 {
    match p {
        Ping::Ms(ms) if ms < 60 => 0,
        Ping::Ms(ms) if ms < 120 => 1,
        Ping::Ms(_) => 2,
        _ => 3,
    }
}

/// A ping in words: "42 ms", "…" while waiting, "No answer".
pub fn ping_text(p: Ping) -> String {
    match p {
        Ping::Ms(ms) => format!("{} ms", ms.max(1)),
        Ping::Waiting => "\u{2026}".into(),
        Ping::NoAnswer => "No answer".into(),
        Ping::None => "\u{2014}".into(),
    }
}

/// A server's details in a line: "3 of 8 players · Dunes · EU", with "Full" and "Password" when they apply.
pub fn server_line(s: &GameServer) -> String {
    let mut parts = Vec::new();
    if s.max_players > 0 {
        parts.push(if full(s) {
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

/// "1 h 5 min", "12 min", "40 s": how long someone has played.
pub fn played_for(seconds: f32) -> String {
    let s = seconds.max(0.0) as i64;
    match s {
        0..=59 => format!("{} s", s),
        60..=3599 => format!("{} min", s / 60),
        _ => format!("{} h {} min", s / 3600, s % 3600 / 60),
    }
}

/// The game server list, its search and filters, the pings, and the server whose page is open.
pub struct Servers {
    pub list: Vec<GameServer>,
    pub fresh: bool,
    pub search: TextBox,
    pub message: String,
    /// Why the last read of the list failed ("" when it worked); the old list stays.
    pub read_error: String,
    pub filter: ServerFilter,
    pub sort: ServerSort,
    pub filters_open: bool,
    /// Pings are being read.
    pub pinging: bool,
    /// When the list was last read (the app's clock).
    pub read_at: f64,
    /// The server whose page is open (its address) and who plays there.
    pub open: String,
    pub players: Option<Vec<ServerPlayer>>,
    pub players_asked: bool,
    pub players_waiting: bool,
}

impl Default for Servers {
    fn default() -> Self {
        Servers {
            list: Vec::new(),
            fresh: false,
            search: TextBox::new(64),
            message: String::new(),
            read_error: String::new(),
            filter: ServerFilter::default(),
            sort: ServerSort::Players,
            filters_open: false,
            pinging: false,
            read_at: 0.0,
            open: String::new(),
            players: None,
            players_asked: false,
            players_waiting: false,
        }
    }
}

impl Servers {
    /// Read the list, then start pinging every server.
    pub fn refresh(&mut self, account: &mut Account, now: f64) {
        self.message = match account.refresh_servers("") {
            Ok(()) => String::new(),
            Err(e) => e.message,
        };
        self.read_error = self.message.clone();
        self.list = account.servers();
        self.fresh = true;
        self.read_at = now;
        self.pinging = !self.list.is_empty() && account.ping_servers().is_ok();
    }
    /// Read the answers that came in (each frame while pinging).
    pub fn poll(&mut self, account: &mut Account) {
        if self.pinging {
            self.pinging = account.poll_pings();
            self.list = account.servers();
        }
        if self.players_waiting {
            self.players_waiting = account.poll_server_players();
            if !self.players_waiting {
                self.players = account.server_players();
            }
        }
    }
    /// The servers the search and filters let through.
    pub fn shown(&self) -> Vec<&GameServer> {
        shown(&self.list, &self.search.text(), &self.filter, self.sort).into_iter().map(|i| &self.list[i]).collect()
    }
    /// Where the open server is in the list.
    pub fn open_index(&self) -> Option<usize> {
        self.list.iter().position(|s| s.address == self.open)
    }
    pub fn favourite(&mut self, account: &mut Account, index: usize, on: bool) {
        self.message = match account.favorite_server(index, on) {
            Ok(()) => account.message(),
            Err(e) => e.message,
        };
        self.list = account.servers();
    }
}

impl App {
    /// Draw Servers or a server's page; false for any other page.
    pub(super) fn server_pages(&mut self, f: &mut Frame) -> bool {
        match self.nav.page() {
            Page::Servers => self.servers_page(f),
            Page::ServerInfo => self.server_info_page(f),
            _ => return false,
        }
        true
    }

    fn poll_servers(&mut self) {
        if let Some(a) = self.account.as_mut() {
            self.servers.poll(a);
        }
    }

    fn servers_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.signed_in() {
            if k.empty(
                f,
                "##serverssignin",
                Icon::Server,
                "Sign in to see servers",
                "The list of games people are hosting is shown to signed-in players.",
                Some(("Sign in", Icon::Person)),
                None,
            ) == Some(0)
            {
                self.open(Page::SignIn);
            }
            return;
        }
        if !self.servers.fresh {
            let now = self.now;
            if !self.read_ready(|a| &mut a.servers, move |s, a| s.refresh(a, now)) {
                k.skeleton_rows(f, 5);
                return;
            }
        } else if self.now - self.servers.read_at > AUTO_REFRESH && self.motion.is_none() && self.sheet.is_none() {
            // a fresh read every 30 seconds while the list is shown (no placeholders: the list stays as it is meanwhile)
            if let Some(a) = self.account.as_mut() {
                self.servers.refresh(a, self.now);
            }
        }
        self.poll_servers();
        if !self.device.starts_programs() {
            k.note(f, Icon::Info, k.l.info, "Joining starts the game on a computer. Here you can see what people are playing.");
        }
        self.search_box(f, "##serversearch", "Search by name, game, map or region");
        let read_error = self.servers.read_error.clone();
        if !read_error.is_empty() {
            if k.read_failed(f, "##serversfail", "Couldn't load the servers", &read_error, !self.servers.list.is_empty()) {
                self.servers.fresh = false;
            }
            if self.servers.list.is_empty() {
                return;
            }
        } else {
            let m = self.servers.message.clone();
            self.note_if(f, &m);
        }
        if self.servers.list.is_empty() {
            if k.empty(
                f,
                "##noservers",
                Icon::Server,
                "No servers right now",
                "Servers show here while someone hosts a game. Pull down to look again.",
                Some(("Look again", Icon::Refresh)),
                None,
            ) == Some(0)
            {
                self.servers.fresh = false;
            }
            return;
        }
        self.server_filters(f);
        let shown: Vec<GameServer> = self.servers.shown().into_iter().cloned().collect();
        if shown.is_empty() {
            let line = match self.servers.filter.only {
                Only::Favourites if self.servers.search.is_empty() => "Tap the star on a server's page to add it here.".to_string(),
                Only::Played if self.servers.search.is_empty() => "Servers you join show here.".to_string(),
                _ => "No server matches the search and filters.".to_string(),
            };
            if k.empty(f, "##noservermatch", Icon::Search, "No servers", &line, None, Some("Show every server")) == Some(1) {
                self.servers.search.clear();
                self.servers.filter = ServerFilter::default();
            }
            return;
        }
        let head = format!(
            "{} server{}{}",
            shown.len(),
            if shown.len() == 1 { "" } else { "s" },
            if self.servers.pinging { " \u{b7} pinging\u{2026}" } else { "" }
        );
        k.section(f, &head, None);
        if let Some(i) = self.server_cards(f, &shown) {
            self.servers.open = shown[i].address.clone();
            self.servers.players = None;
            self.servers.players_asked = false;
            self.open(Page::ServerInfo);
        }
    }

    /// The order, and (behind Filters) which servers show.
    fn server_filters(&mut self, f: &mut Frame) {
        let k = self.k;
        let sv = &self.servers;
        let n = sv.filter.count();
        let filters = if n > 0 { format!("Filters ({})", n) } else { "Filters".into() };
        let mut items: Vec<(&str, bool)> = ServerSort::ALL.iter().map(|s| (s.label(), *s == sv.sort)).collect();
        items.push((filters.as_str(), sv.filters_open || n > 0));
        match k.chips(f, "##ssort", &items) {
            Some(3) => self.servers.filters_open = !self.servers.filters_open,
            Some(i) => self.servers.sort = ServerSort::ALL[i],
            None => {}
        }
        if !self.servers.filters_open {
            return;
        }
        let fl = self.servers.filter.clone();
        let only = [
            ("Every server", fl.only == Only::All),
            ("Favourites", fl.only == Only::Favourites),
            ("Played before", fl.only == Only::Played),
        ];
        if let Some(i) = k.chips(f, "##sonly", &only) {
            self.servers.filter.only = [Only::All, Only::Favourites, Only::Played][i];
        }
        let hide = [("Hide full", fl.hide_full), ("Hide password-protected", fl.hide_password)];
        match k.chips(f, "##shide", &hide) {
            Some(0) => self.servers.filter.hide_full = !fl.hide_full,
            Some(_) => self.servers.filter.hide_password = !fl.hide_password,
            None => {}
        }
        for (label, values, now, which) in [
            ("Region", distinct(&self.servers.list, |s| &s.region), fl.region.clone(), 0),
            ("Game", distinct(&self.servers.list, |s| &s.game), fl.game.clone(), 1),
        ] {
            if values.len() < 2 {
                continue;
            }
            k.label(f, label);
            let any = if which == 0 { "Any region" } else { "Any game" };
            let mut items: Vec<(&str, bool)> = vec![(any, now.is_empty())];
            items.extend(values.iter().map(|v| (v.as_str(), *v == now)));
            if let Some(i) = k.chips(f, &format!("##sf{}", which), &items) {
                let v = if i == 0 { String::new() } else { values[i - 1].clone() };
                if which == 0 {
                    self.servers.filter.region = v;
                } else {
                    self.servers.filter.game = v;
                }
            }
        }
    }

    fn ping_color(&self, p: Ping) -> Rgba {
        let k = self.k;
        match ping_level(p) {
            0 => k.l.success,
            1 => k.l.warning,
            2 => k.l.danger,
            _ => k.l.faint,
        }
    }

    /// Servers as cards: the name, the game and map, players, the ping with its colour, Password, a star for favourites.
    fn server_cards(&mut self, f: &mut Frame, list: &[GameServer]) -> Option<usize> {
        let k = self.k;
        let mut tapped = None;
        let pad = 14.0;
        for (i, s) in list.iter().enumerate() {
            let (x, y) = f.cursor();
            let h = 74.0;
            let hit = k.hit(f, &format!("##srv{}", s.address), x, y, k.col, h);
            k.card(f, x, y, k.col, h, hit.held);
            let up = matches!(s.ping, Ping::Ms(_));
            k.tile(
                f,
                x + pad,
                y + 18.0,
                38.0,
                Icon::Server,
                if up {
                    k.l.success
                } else if s.listed {
                    k.l.info
                } else {
                    Rgba::rgb(120, 128, 146)
                },
            );
            let tx = x + pad + 50.0;
            // the right: the ping, and the players under it
            let pt = ping_text(s.ping);
            let pc = self.ping_color(s.ping);
            let pw = k.width(f, &pt, text::BODY - 0.5);
            let rx = x + k.col - pad;
            if up {
                f.fill_circle(rx - pw - 9.0, y + 26.0, 4.0, pc);
            }
            f.draw_text(rx - pw, y + 17.0, &pt, if up { k.l.text } else { k.l.faint }, text::BODY - 0.5);
            let pl = if s.max_players > 0 { format!("{}/{}", s.players, s.max_players) } else { s.players.to_string() };
            let plw = k.width(f, &pl, text::CAPTION + 0.5);
            f.draw_text(rx - plw, y + 43.0, &pl, if full(s) { k.l.danger } else { k.l.dim }, text::CAPTION + 0.5);
            f.icon(Icon::Person, rx - plw - 10.0, y + 51.0, 13.0, k.l.faint);
            let room = rx - tx - pw.max(plw + 16.0) - 18.0;
            let mut nx = tx;
            if s.favorite {
                f.icon(Icon::Star, nx + 7.0, y + 27.0, 15.0, k.l.warning);
                nx += 19.0;
            }
            if s.password {
                f.icon(Icon::Lock, nx + 7.0, y + 27.0, 14.0, k.l.dim);
                nx += 18.0;
            }
            let name = style::fit(&s.name, room - (nx - tx), |t| f.measure(t, text::HEADLINE - 1.0).0);
            k.strong(f, nx, y + 17.0, &name, k.l.text, text::HEADLINE - 1.0);
            let mut sub = vec![if s.game.is_empty() { "A game".to_string() } else { s.game.clone() }];
            for v in [&s.map, &s.region] {
                if !v.is_empty() {
                    sub.push(v.clone());
                }
            }
            if !s.listed {
                sub.push(if s.favorite { "not listed now".into() } else { "played before".into() });
            } else if full(s) {
                sub.push("Full".into());
            }
            let sub = style::fit(&sub.join(" \u{b7} "), room, |t| f.measure(t, text::BODY - 1.5).0);
            f.draw_text(tx, y + 43.0, &sub, k.l.dim, text::BODY - 1.5);
            f.reserve(k.col, h + space::S);
            if hit.pressed {
                tapped = Some(i);
            }
        }
        tapped
    }

    // ---- a server's page ----------------------------------------------------------------------------------------------------

    fn server_info_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.servers.fresh {
            let now = self.now;
            if !self.read_ready(|a| &mut a.servers, move |s, a| s.refresh(a, now)) {
                k.skeleton_rows(f, 3);
                return;
            }
        }
        if self.servers.open.is_empty() {
            // `--page server`: the first server
            if let Some(s) = self.servers.list.first() {
                self.servers.open = s.address.clone();
            }
        }
        let Some(index) = self.servers.open_index() else {
            k.empty(
                f,
                "##noserver",
                Icon::Server,
                "This server is gone",
                "It is no longer listed. Pull down on Servers to look again.",
                None,
                None,
            );
            return;
        };
        if !self.servers.players_asked {
            self.servers.players_asked = true;
            if let Some(a) = self.account.as_mut() {
                self.servers.players_waiting = a.ask_server_players(index).is_ok();
                if !self.servers.players_waiting {
                    self.servers.players = None;
                }
            }
        }
        self.poll_servers();
        let s = self.servers.list[index].clone();
        // the head: the name, the game, the ping
        let (x, y) = f.cursor();
        let h = 112.0;
        k.card(f, x, y, k.col, h, false);
        let up = matches!(s.ping, Ping::Ms(_));
        k.tile(f, x + 16.0, y + 16.0, 52.0, Icon::Server, if up { k.l.success } else { k.l.info });
        let tx = x + 82.0;
        let tw = k.col - 96.0;
        k.strong(f, tx, y + 16.0, &style::fit(&s.name, tw, |t| f.measure(t, text::TITLE - 2.0).0), k.l.text, text::TITLE - 2.0);
        let game = if s.game.is_empty() { "A game".to_string() } else { s.game.clone() };
        f.draw_text(tx, y + 46.0, &style::fit(&game, tw, |t| f.measure(t, text::BODY).0), k.l.dim, text::BODY);
        let pt = ping_text(s.ping);
        let pc = self.ping_color(s.ping);
        f.fill_circle(tx + 5.0, y + 85.0, 5.0, pc);
        let ping_words = match s.ping {
            Ping::Ms(_) => format!("Ping {}", pt),
            Ping::Waiting => "Pinging\u{2026}".into(),
            Ping::NoAnswer => "It did not answer a ping (it may be off, or this network blocks it)".into(),
            Ping::None => "Not pinged".into(),
        };
        f.draw_text(
            tx + 16.0,
            y + 76.0,
            &style::fit(&ping_words, tw - 16.0, |t| f.measure(t, text::CAPTION + 0.5).0),
            k.l.dim,
            text::CAPTION + 0.5,
        );
        f.reserve(k.col, h + space::M);
        // Join: a computer starts the game; a phone says so
        if self.device.starts_programs() {
            if k.button_ex(f, "##sjoin", if full(&s) { "Full" } else { "Join" }, Some(Icon::Play), Variant::Primary, !full(&s)) {
                self.haptic(0);
                self.status = match self.launcher.join(&s.join_link) {
                    Ok(()) => {
                        if let Some(a) = self.account.as_mut() {
                            let _ = a.remember_server(index);
                        }
                        self.launcher.message()
                    }
                    Err(e) => e.message,
                };
            }
        } else {
            k.note(
                f,
                Icon::Info,
                k.l.info,
                "Joining starts the game on a computer: copy or share the join link and open it in OkaySpace there.",
            );
        }
        match k.button_pair(
            f,
            "##slink",
            ("Copy join link", Some(Icon::Link), Variant::Secondary),
            ("Share", Some(Icon::Share), Variant::Secondary),
        ) {
            Some(0) => {
                f.copy_text(&s.join_link);
                self.status = "Join link copied.".into();
                self.haptic(0);
            }
            Some(_) => {
                let text = format!("Join me on {} in OkaySpace: {}", s.name, s.join_link);
                if !f.share_text(&text, &s.name) {
                    f.copy_text(&s.join_link);
                    self.status = "Sharing is not available here; the join link was copied instead.".into();
                }
            }
            None => {}
        }
        let (fav_label, fav_v) =
            if s.favorite { ("In your favourites", Variant::Tonal) } else { ("Add to favourites", Variant::Secondary) };
        if k.button(f, "##sfav", fav_label, Some(Icon::Star), fav_v) {
            if let Some(a) = self.account.as_mut() {
                self.servers.favourite(a, index, !s.favorite);
                self.status = std::mem::take(&mut self.servers.message);
                self.haptic(0);
            }
        }
        // the details
        k.section(f, "Details", None);
        let mut facts: Vec<(String, String)> = Vec::new();
        facts.push((
            "Players".into(),
            if s.max_players > 0 {
                format!("{} of {}{}", s.players, s.max_players, if full(&s) { " (full)" } else { "" })
            } else {
                s.players.to_string()
            },
        ));
        if !s.map.is_empty() {
            facts.push(("Map".into(), s.map.clone()));
        }
        if !s.region.is_empty() {
            facts.push(("Region".into(), s.region.clone()));
        }
        facts.push(("Kind".into(), if s.dedicated { "Dedicated server".into() } else { "Hosted by a player".into() }));
        if s.password {
            facts.push(("Password".into(), "Asked for when you join".into()));
        }
        if s.auth {
            facts.push(("Who can join".into(), "OkaySpace accounts only".into()));
        }
        facts.push(("Address".into(), s.address.clone()));
        if s.last_played > 0 {
            facts.push(("You played".into(), style::ago(now_secs() - s.last_played)));
        }
        if !s.listed {
            facts.push(("Listing".into(), "Not in the public list now".into()));
        }
        let rows: Vec<super::kit::Row> = facts.iter().map(|(a, b)| super::kit::Row::new(a.clone()).value(b.clone())).collect();
        k.group(f, "##sfacts", &rows);
        // who is playing
        k.section(f, "Playing now", None);
        match (&self.servers.players, self.servers.players_waiting) {
            (_, true) => k.para(f, "Asking the server\u{2026}", text::BODY, k.l.dim, 0.0),
            (Some(p), _) if p.is_empty() => k.para(f, "Nobody is playing right now.", text::BODY, k.l.dim, 0.0),
            (Some(p), _) => {
                let rows: Vec<super::kit::Row> = p
                    .iter()
                    .map(|pl| {
                        super::kit::Row::new(pl.name.clone())
                            .avatar(pl.name.clone(), None)
                            .value(played_for(pl.seconds))
                            .sub(format!("Score {}", pl.score))
                    })
                    .collect();
                k.group(f, "##splayers", &rows);
                0.0
            }
            (None, _) => k.para(f, "The server did not say who is playing.", text::BODY, k.l.dim, 0.0),
        };
        f.reserve(k.col, space::L);
        if !s.host_id.is_empty() && k.button(f, "##shost", "Report or block the host", Some(Icon::Flag), Variant::Plain) {
            let target = ReportTarget { kind: ReportKind::Player, id: s.host_id.clone(), what: format!("the host of {}", s.name) };
            let acts = vec![
                Act::Report(target),
                Act::Block { id: s.host_id.clone(), name: String::new(), shown: format!("the host of {}", s.name) },
            ];
            self.open_actions(&format!("{} \u{b7} {}", s.name, s.address), acts);
        }
    }

    /// The page's heading button: refresh the pings on a server's page.
    pub(super) fn server_action(&mut self, f: &mut Frame, right: f32, cy: f32) {
        let k = self.k;
        if matches!(self.nav.page(), Page::Servers | Page::ServerInfo) {
            let busy = self.servers.pinging;
            if k.icon_button(f, "##sping", right, cy, 44.0, Icon::Refresh, k.l.text, None, !busy) {
                if let Some(a) = self.account.as_mut() {
                    self.servers.pinging = a.ping_servers().is_ok();
                    self.servers.players_asked = false;
                }
                self.haptic(0);
            }
        }
    }
}

fn now_secs() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn s(name: &str, players: i32, max: i32, ping: Ping) -> GameServer {
        GameServer { name: name.into(), players, max_players: max, ping, listed: true, ..Default::default() }
    }

    #[test]
    fn filters_and_orders() {
        let mut list = vec![s("Bravo", 8, 8, Ping::Ms(90)), s("alpha", 3, 8, Ping::Ms(20)), s("Charlie", 5, 10, Ping::NoAnswer)];
        list[0].region = "EU".into();
        list[1].region = "US".into();
        list[2].region = "EU".into();
        list[1].password = true;
        list[2].favorite = true;
        list.push(GameServer { name: "Old".into(), favorite: false, listed: false, last_played: 50, ..Default::default() });
        let names = |v: Vec<usize>| v.into_iter().map(|i| list[i].name.clone()).collect::<Vec<_>>();
        let mut fl = ServerFilter::default();
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Players)), ["Bravo", "Charlie", "alpha"]); // played-before only server hidden
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Ping)), ["alpha", "Bravo", "Charlie"]); // no answer last
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Name)), ["alpha", "Bravo", "Charlie"]);
        fl.hide_full = true;
        fl.hide_password = true;
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Players)), ["Charlie"]);
        fl = ServerFilter { region: "EU".into(), ..Default::default() };
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Name)), ["Bravo", "Charlie"]);
        assert_eq!(fl.count(), 1);
        fl = ServerFilter { only: Only::Favourites, ..Default::default() };
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Name)), ["Charlie"]);
        fl.only = Only::Played;
        assert_eq!(names(shown(&list, "", &fl, ServerSort::Name)), ["Old"]);
        assert_eq!(names(shown(&list, "alp", &ServerFilter::default(), ServerSort::Name)), ["alpha"]);
        assert_eq!(distinct(&list, |s| &s.region), ["EU", "US"]);
    }

    #[test]
    fn pings_in_words_and_colours() {
        assert_eq!(
            (ping_level(Ping::Ms(42)), ping_level(Ping::Ms(80)), ping_level(Ping::Ms(300)), ping_level(Ping::NoAnswer)),
            (0, 1, 2, 3)
        );
        assert_eq!(ping_text(Ping::Ms(42)), "42 ms");
        assert_eq!(ping_text(Ping::Ms(0)), "1 ms");
        assert_eq!(ping_text(Ping::NoAnswer), "No answer");
        assert_eq!(
            (played_for(42.0), played_for(750.0), played_for(3900.0)),
            ("42 s".to_string(), "12 min".to_string(), "1 h 5 min".to_string())
        );
    }

    #[test]
    fn lines() {
        let mut g = GameServer {
            game: "Star Arena".into(),
            map: "Desert".into(),
            region: "EU".into(),
            players: 3,
            max_players: 8,
            ..Default::default()
        };
        assert_eq!(server_line(&g), "3 of 8 players \u{b7} Desert \u{b7} EU");
        g.players = 8;
        g.password = true;
        g.map.clear();
        assert_eq!(server_line(&g), "Full (8 of 8) \u{b7} EU \u{b7} Password");
        assert!(server_matches(&g, "ARENA eu") && !server_matches(&g, "kart"));
    }
}
