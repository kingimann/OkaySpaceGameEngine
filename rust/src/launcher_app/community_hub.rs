//! The Community on a phone: the launcher's Community showcase (launcher/main.cpp DrawCommunityShowcase) and its public
//! profile page (launcher/PublicProfilePage.cpp) in the app's own widgets ([`super::kit`]). The same features: Featured, New,
//! Popular, Following (your friends' creations) and Your creations, shown as big cards that open the listing's page; the top
//! creators and a creation's maker open their profile (the one person page: profile.rs, which lists their creations through
//! [`App::creations_of`]); the friends playing now. Every list and action is the launcher's own code through the engine
//! ([`crate::Account::showcase`] and the rest: engine/src/CApi/Marketplace.cpp).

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
    fn empty_showcase_words() {
        assert!(showcase_empty(3).0.contains("friends"));
        assert!(showcase_empty(4).0.contains("You"));
        assert_eq!(showcase_empty(0), showcase_empty(1));
    }
}
