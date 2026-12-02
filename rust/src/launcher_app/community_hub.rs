//! The Community on a phone: the launcher's Community showcase (launcher/main.cpp DrawCommunityShowcase) and its public
//! profile page (launcher/PublicProfilePage.cpp) in the app's own widgets ([`super::kit`]). The same features: Featured, New,
//! Popular, Following (your friends' creations) and Your creations, shown as big cards that open the listing's page; the top
//! creators; the friends playing now; and a person's page (their name, line, bio, friends and followers, Follow, Add friend,
//! Message, their creations, Report and Block). Every list and action is the launcher's own code through the engine
//! ([`crate::Account::showcase`], [`crate::Account::open_person`] and the rest: engine/src/CApi/Marketplace.cpp).

use super::chrome::Sheet;
use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::marketplace::{downloads_line, short_count};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{Frame, Friend, Icon, MarketItem, ReportKind, Rgba, SHOWCASE_VIEWS};

/// What a showcase view says when it has nothing.
pub fn showcase_empty(view: i32) -> (&'static str, &'static str) {
    match view {
        3 => ("Nothing from your friends yet", "When a friend shares a game or a level, it shows here."),
        4 => ("You haven't shared anything yet", "Things you list from the OkaySpace launcher on a computer show here."),
        _ => ("Be the first to showcase a game", "When people share games and levels, they show here."),
    }
}

/// "Member since 2026" from unix seconds ("" for none).
pub fn member_since(t: i64) -> String {
    if t <= 0 {
        return String::new();
    }
    // whole years from 1970 (a year is 365 or 366 days)
    let leap = |y: i64| (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    let (mut days, mut y) = (t / 86400, 1970);
    while days >= if leap(y) { 366 } else { 365 } {
        days -= if leap(y) { 366 } else { 365 };
        y += 1;
    }
    format!("Member since {}", y)
}

/// The friends playing now: (name, what), from the friends list's lines.
pub fn playing_now(friends: &[Friend]) -> Vec<(String, String)> {
    friends.iter().filter(|f| !f.pending && f.online && f.line.starts_with("Playing")).map(|f| (f.name.clone(), f.line.clone())).collect()
}

impl App {
    // ---- the Community page --------------------------------------------------------------------------------------------

    pub(super) fn community_hub_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let views: Vec<String> = SHOWCASE_VIEWS.iter().map(|s| s.to_string()).collect();
        let on: Vec<bool> = (0..views.len() as i32).map(|i| i == self.market.showcase).collect();
        if let Some(i) = self.chips(f, "##showview", &views, &on) {
            self.market.showcase = i as i32;
        }
        if !self.market_ready() {
            for _ in 0..2 {
                let (x, y) = f.cursor();
                k.skeleton(f, x, y, k.col, (k.col * 9.0 / 16.0).floor() + 120.0, radius::LARGE);
                f.reserve(k.col, (k.col * 9.0 / 16.0).floor() + 120.0 + space::M);
            }
            return;
        }
        if self.market_failed(f) {
            return;
        }
        let view = self.market.showcase;
        let items = self.account.as_mut().map(|a| a.showcase(view)).unwrap_or_default();
        if items.is_empty() {
            let (t, l) = showcase_empty(view);
            if k.empty(f, "##shownone", Icon::Sparkle, t, l, None, Some("Browse the Marketplace")) == Some(1) {
                self.go(super::nav::Section::Games);
                self.open(Page::Marketplace);
            }
        } else {
            for it in items.iter().take(30) {
                self.showcase_card(f, it);
            }
        }
        // top creators and the friends playing now (the launcher's right rail)
        let creators = self.account.as_mut().map(|a| a.top_creators(5)).unwrap_or_default();
        k.section(f, "Top creators", None);
        if creators.is_empty() {
            k.para(f, "No creators yet.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        } else {
            let rows: Vec<Row> = creators
                .iter()
                .map(|c| {
                    Row::new(c.name.clone())
                        .avatar(c.name.clone(), None)
                        .sub(format!(
                            "{} creation{}  \u{b7}  {}",
                            c.creations,
                            if c.creations == 1 { "" } else { "s" },
                            downloads_line(c.downloads)
                        ))
                        .chevron()
                })
                .collect();
            if let Some(i) = k.group(f, "##creators", &rows) {
                let name = creators[i].name.clone();
                self.open_person_page("", &name);
            }
        }
        if !self.social.fresh && self.signed_in() {
            if let Some(a) = self.account.as_mut() {
                self.social.refresh(a);
            }
        }
        k.section(f, "Friends playing now", None);
        let playing = playing_now(&self.social.friends);
        if playing.is_empty() {
            k.para(f, "None of your friends are playing right now.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        } else {
            let rows: Vec<Row> = playing.iter().map(|(n, w)| Row::new(n.clone()).avatar(n.clone(), Some(true)).sub(w.clone())).collect();
            k.group(f, "##playing", &rows);
        }
    }

    /// One creation, big: the picture (the category's chip and Featured on it), the title, the creator (their page), two
    /// lines of the description, then Play or Get (the listing's page) and its downloads and rating.
    fn showcase_card(&mut self, f: &mut Frame, it: &MarketItem) {
        let k = self.k;
        let (x, y) = f.cursor();
        let w = k.col;
        let ph = (w * 9.0 / 16.0).floor();
        let pad = space::L;
        let desc = if it.description.is_empty() { "No description yet.".to_string() } else { it.description.clone() };
        let lines = style::wrap(&desc, w - 2.0 * pad, |s| f.measure(s, text::BODY).0);
        let shown: Vec<String> = lines.into_iter().take(2).collect();
        let dh = shown.len() as f32 * text::BODY * 1.35;
        let h = ph + pad + 28.0 + 36.0 + dh + space::M + 44.0 + pad;
        let hit = k.hit(f, &format!("##show{}", it.id), x, y, w, h);
        k.card(f, x, y, w, h, hit.held);
        self.listing_picture(f, it, x, y, w, ph, radius::LARGE);
        f.fill_rect(x, y + ph - radius::LARGE, w, radius::LARGE, if hit.held { k.l.card_pressed } else { k.l.card }, 0.0);
        if it.featured {
            let fw = k.width(f, "Featured", text::CAPTION) + 16.0;
            f.fill_rect(x + w - 12.0 - fw, y + 12.0, fw, 24.0, k.l.warning, radius::PILL);
            f.draw_text(x + w - 4.0 - fw, y + 16.0, "Featured", Rgba::rgb(255, 255, 255), text::CAPTION);
        }
        let mut cy = y + ph + pad;
        let t = style::fit(&it.title, w - 2.0 * pad, |s| f.measure(s, text::HEADLINE + 2.0).0);
        k.strong(f, x + pad, cy, &t, k.l.text, text::HEADLINE + 2.0);
        cy += 28.0;
        // the creator: their page
        let by = if it.author.is_empty() { "unknown".to_string() } else { it.author.clone() };
        let bw = (k.width(f, &by, text::BODY) + 40.0).min(w - 2.0 * pad);
        let who = k.hit(f, &format!("##showby{}", it.id), x + pad, cy, bw, 32.0);
        k.avatar(f, x + pad + 13.0, cy + 15.0, 13.0, &by);
        let byf = style::fit(&by, bw - 34.0, |s| f.measure(s, text::BODY).0);
        f.draw_text(x + pad + 34.0, cy + 6.0, &byf, if who.held { k.l.accent } else { k.l.text }, text::BODY);
        cy += 36.0;
        for l in &shown {
            f.draw_text(x + pad, cy, l, k.l.dim, text::BODY);
            cy += text::BODY * 1.35;
        }
        cy += space::M;
        let label = if it.kind == "game" || it.kind == "scene" { "Play" } else { "Get" };
        let play =
            k.button_at(f, &format!("##showplay{}", it.id), x + pad, cy, 104.0, 40.0, label, Some(Icon::Play), Variant::Primary, true);
        let stat = if it.rating_count > 0 {
            format!("{} downloads  \u{b7}  {:.1}/5", short_count(it.downloads), it.rating)
        } else {
            format!("{} downloads", short_count(it.downloads))
        };
        let stat = style::fit(&stat, w - 2.0 * pad - 116.0, |s| f.measure(s, text::CAPTION).0);
        f.draw_text(x + pad + 116.0, cy + 12.0, &stat, k.l.dim, text::CAPTION);
        f.reserve(w, h + space::M);
        if who.pressed {
            let (id, name) = (it.author_id.clone(), it.author.clone());
            self.open_person_page(&id, &name);
        } else if play || hit.pressed {
            self.open_listing(it.id);
        }
    }

    // ---- a person's page -----------------------------------------------------------------------------------------------

    pub(super) fn person_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.market_ready() {
            k.skeleton_rows(f, 3);
            return;
        }
        if !self.market.person_fresh {
            if !self.read_now() {
                k.skeleton_rows(f, 3);
                return;
            }
            if self.market.person_who.is_empty() {
                // `--page person`: the first top creator
                let first = self.account.as_mut().and_then(|a| a.top_creators(1).into_iter().next());
                self.market.person_who = first.map(|c| c.name).unwrap_or_default();
                self.market.person_by_name = true;
            }
            let (who, by_name) = (self.market.person_who.clone(), self.market.person_by_name);
            if let Some(a) = self.account.as_mut() {
                match a.open_person(&who, by_name) {
                    Ok(p) => {
                        self.market.person_items = a.listings_by(&p.id, &p.username);
                        self.market.person = Some(p);
                        self.market.person_failed.clear();
                    }
                    Err(e) => {
                        self.market.person = None;
                        self.market.person_failed = e.message;
                    }
                }
            }
            self.market.person_fresh = true;
        }
        let Some(p) = self.market.person.clone() else {
            let why = self.market.person_failed.clone();
            if k.empty(f, "##nobody", Icon::Person, "Can't show this page", &why, Some(("Try again", Icon::Refresh)), None) == Some(0) {
                self.market.person_fresh = false;
            }
            return;
        };
        // the top: the avatar, the name, @username, what they do now
        let (x, y) = f.cursor();
        let name = if p.display_name.is_empty() { p.username.clone() } else { p.display_name.clone() };
        k.avatar(f, x + k.col * 0.5, y + 44.0, 44.0, &name);
        if p.online {
            f.fill_circle(x + k.col * 0.5 + 32.0, y + 76.0, 9.0, k.l.page);
            f.fill_circle(x + k.col * 0.5 + 32.0, y + 76.0, 6.5, k.l.success);
        }
        let nf = style::fit(&name, k.col - 40.0, |s| f.measure(s, text::TITLE).0);
        let nw = k.width(f, &nf, text::TITLE);
        k.strong(f, x + (k.col - nw) * 0.5, y + 100.0, &nf, k.l.text, text::TITLE);
        let mut sub = format!("@{}", p.username);
        if p.verified {
            sub += "  \u{b7}  Verified";
        }
        let sw = k.width(f, &sub, text::CAPTION + 1.0);
        f.draw_text(x + (k.col - sw) * 0.5, y + 132.0, &sub, k.l.dim, text::CAPTION + 1.0);
        f.reserve(k.col, 160.0);
        let line = if !p.playing.is_empty() { format!("Playing {}", p.playing) } else { p.status.clone() };
        if !line.is_empty() {
            let lw = k.width(f, &line, text::BODY);
            let (lx, ly) = f.cursor();
            f.draw_text(
                lx + ((k.col - lw) * 0.5).max(0.0),
                ly,
                &style::fit(&line, k.col, |s| f.measure(s, text::BODY).0),
                k.l.accent,
                text::BODY,
            );
            f.reserve(k.col, 26.0);
        }
        // the numbers: friends, followers, following (only the ones the server knows)
        let mut stats = Vec::new();
        if p.friends >= 0 {
            stats.push((p.friends, "Friends"));
        }
        if p.followers >= 0 {
            stats.push((p.followers, "Followers"));
            stats.push((p.following, "Following"));
        }
        if !stats.is_empty() {
            let (sx, sy) = f.cursor();
            let cw = k.col / stats.len() as f32;
            for (i, (n, label)) in stats.iter().enumerate() {
                let mid = sx + cw * (i as f32 + 0.5);
                let ns = n.to_string();
                let w1 = k.width(f, &ns, text::HEADLINE);
                k.strong(f, mid - w1 * 0.5, sy + 6.0, &ns, k.l.text, text::HEADLINE);
                let w2 = k.width(f, label, text::CAPTION);
                f.draw_text(mid - w2 * 0.5, sy + 30.0, label, k.l.dim, text::CAPTION);
            }
            f.reserve(k.col, 56.0);
        }
        // Follow, Add friend, Message (not on my own page)
        if !p.is_me {
            let follow =
                if p.i_follow { ("Following", Some(Icon::Check), Variant::Tonal) } else { ("Follow", Some(Icon::Plus), Variant::Primary) };
            let friend = match p.friend_status.as_str() {
                "accepted" => ("Message", Some(Icon::Chat), Variant::Secondary),
                "pending" if p.incoming => ("Answer request", Some(Icon::Friends), Variant::Secondary),
                "pending" => ("Request sent", Some(Icon::Check), Variant::Secondary),
                _ => ("Add friend", Some(Icon::Friends), Variant::Secondary),
            };
            let tapped = if p.followers >= 0 {
                k.button_pair(f, "##personacts", follow, friend).map(|i| i + 10)
            } else if k.button(f, "##personfriend", friend.0, friend.1, friend.2) {
                Some(11)
            } else {
                None
            };
            match tapped {
                Some(10) => {
                    if let Some(a) = self.account.as_mut() {
                        self.status = match a.follow(!p.i_follow) {
                            Ok(()) => a.message(),
                            Err(e) => e.message,
                        };
                        self.market.person = a.person();
                    }
                }
                Some(_) => match p.friend_status.as_str() {
                    "accepted" => {
                        let fr = Friend {
                            name: name.clone(),
                            username: p.username.clone(),
                            line: String::new(),
                            row: p.friend_row,
                            pending: false,
                            incoming: false,
                            online: p.online,
                        };
                        self.message_friend(&fr);
                    }
                    "pending" if p.incoming => self.open(Page::Friends),
                    "pending" => {}
                    _ => {
                        if let Some(a) = self.account.as_mut() {
                            self.status = match a.add_person_as_friend() {
                                Ok(()) => a.message(),
                                Err(e) => e.message,
                            };
                            self.market.person = a.person();
                        }
                        self.social.fresh = false;
                    }
                },
                None => {}
            }
        }
        // about them
        let mut about = Vec::new();
        if !p.bio.is_empty() {
            about.push(p.bio.clone());
        }
        let mut facts = Vec::new();
        if !p.location.is_empty() {
            facts.push(p.location.clone());
        }
        let since = member_since(p.member_since);
        if !since.is_empty() {
            facts.push(since);
        }
        if !about.is_empty() || !facts.is_empty() {
            k.section(f, "About", None);
            for a in &about {
                k.para(f, a, text::BODY, k.l.text, 0.0);
                f.reserve(k.col, space::XS);
            }
            if !facts.is_empty() {
                k.para(f, &facts.join("  \u{b7}  "), text::CAPTION + 0.5, k.l.dim, 0.0);
                f.reserve(k.col, space::S);
            }
        }
        // their creations
        let items = self.market.person_items.clone();
        k.section(f, &format!("Creations ({})", items.len()), None);
        if items.is_empty() {
            k.para(f, "Nothing on the Marketplace yet.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        } else {
            self.listing_grid(f, "##pcre", &items);
        }
        // report and block (App Store guideline 1.2), not on my own page
        if !p.is_me && k.button(f, "##personmore", "Report or block", Some(Icon::Flag), Variant::Plain) {
            let target = ReportTarget { kind: ReportKind::Player, id: p.id.clone(), what: name.clone() };
            self.actions = vec![Act::Report(target), Act::Block { id: p.id.clone(), name: p.username.clone(), shown: name.clone() }];
            self.actions_about = name.clone();
            self.open_sheet(Sheet::Actions);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn friend(name: &str, line: &str, online: bool, pending: bool) -> Friend {
        Friend { name: name.into(), username: name.into(), line: line.into(), row: 1, pending, incoming: false, online }
    }

    #[test]
    fn friends_playing_now() {
        let v = [
            friend("Sam", "Playing Orbit Hopper", true, false),
            friend("Lee", "Online", true, false),
            friend("Ana", "Playing Neon Drift", false, false), // not online: an old line
            friend("Kai", "Wants to be your friend", true, true),
        ];
        assert_eq!(playing_now(&v), [("Sam".to_string(), "Playing Orbit Hopper".to_string())]);
    }

    #[test]
    fn member_since_years() {
        assert_eq!(member_since(0), "");
        assert_eq!(member_since(1_767_312_000), "Member since 2026"); // 2026-01-02
        assert_eq!(member_since(951_782_400), "Member since 2000"); // 2000-02-29
    }

    #[test]
    fn empty_showcase_words() {
        assert!(showcase_empty(3).0.contains("friends"));
        assert!(showcase_empty(4).0.contains("You"));
        assert_eq!(showcase_empty(0), showcase_empty(1));
    }
}
