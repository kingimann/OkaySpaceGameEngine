//! The Marketplace on a phone: the launcher's Marketplace (launcher/main.cpp, tab "Market") in the app's own widgets
//! ([`super::kit`]). The same features: Browse, Your listings and Saved; the categories with their counts; search (title,
//! description and seller); Newest, Popular and Top rated; a rating floor; a grid of item tiles; an item page with its
//! picture, Free, the category, the rating and downloads, Get (with the launcher's safety note), Save, Report or (your own)
//! Remove, the description, what is included, the seller (their page, Message) and the reviews (write, change and delete
//! yours). Every list and action is the launcher's own code through the engine ([`crate::Account::market_query`] and the
//! rest: engine/src/CApi/Marketplace.cpp). Get works where the device can use the file (the engine says why not otherwise).
//! Listing something is done from the launcher on a computer for now (a phone has no file to pick yet).

use super::chrome::Sheet;
use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{market_kinds, Frame, Icon, MarketItem, ReportKind, Review, Rgba, TextBox, MARKET_SORTS};

/// "980", "1.5k", "12k", "1.2M": short enough for a tile (the launcher's ShortCount rule, launcher/PageLayout.hpp).
pub fn short_count(n: i64) -> String {
    if n >= 1_000_000 {
        format!("{:.1}M", n as f64 / 1_000_000.0)
    } else if n >= 10_000 {
        format!("{}k", n / 1000)
    } else if n >= 1000 {
        format!("{:.1}k", n as f64 / 1000.0)
    } else {
        n.to_string()
    }
}

/// "1 download", "1.5k downloads".
pub fn downloads_line(n: i64) -> String {
    format!("{} download{}", short_count(n), if n == 1 { "" } else { "s" })
}

/// How full the `i`th star (0..5) of a rating is: 0, 0.5 or 1 (halves round to the nearest half).
pub fn star_fill(rating: f32, i: usize) -> f32 {
    let halves = (rating.clamp(0.0, 5.0) * 2.0).round() / 2.0;
    (halves - i as f32).clamp(0.0, 1.0)
}

/// Chips laid out in rows `width` wide: each chip's (x, y) from the top-left, and the height they take. `widths` are the chips'
/// own widths; a chip wider than the row gets a row of its own.
pub fn chip_rows(widths: &[f32], width: f32, gap: f32, h: f32) -> (Vec<(f32, f32)>, f32) {
    let mut out = Vec::with_capacity(widths.len());
    let (mut x, mut y) = (0.0f32, 0.0f32);
    for &w in widths {
        if x > 0.0 && x + w > width {
            x = 0.0;
            y += h + gap;
        }
        out.push((x, y));
        x += w + gap;
    }
    (out, if widths.is_empty() { 0.0 } else { y + h })
}

/// The rating floors the launcher's filter offers: (the floor, its words).
pub const RATINGS: [(f32, &str); 3] = [(0.0, "Any rating"), (4.0, "4 stars and up"), (3.0, "3 stars and up")];

/// The Marketplace's views, in the launcher's order.
pub const VIEWS: [&str; 3] = ["Browse", "Your listings", "Saved"];

/// Each category's colour, in the order of [`crate::market_kinds`] (the launcher's kMktKinds colours, launcher/LauncherShared.hpp).
pub fn kind_color(i: i32) -> Rgba {
    match i {
        1 => Rgba::rgb(148, 115, 209), // template
        2 => Rgba::rgb(230, 140, 64),  // 3D model
        3 => Rgba::rgb(77, 179, 140),  // texture
        4 => Rgba::rgb(235, 107, 158), // 2D art
        5 => Rgba::rgb(242, 191, 64),  // audio
        6 => Rgba::rgb(89, 204, 217),  // script
        7 => Rgba::rgb(153, 166, 184), // tool
        8 => Rgba::rgb(77, 158, 102),  // scene
        _ => Rgba::rgb(66, 140, 217),  // game
    }
}

/// What the Marketplace and the Community pages keep between frames.
pub struct Market {
    /// The listings were read (false = read them before showing).
    pub fresh: bool,
    /// Why the last read failed ("" when it worked).
    pub failed: String,
    pub view: i32,
    pub kind: Option<i32>,
    pub sort: i32,
    pub min_rating: f32,
    pub search: TextBox,
    /// The grid, read again when what it shows changes (and once a second, for saves and blocks made elsewhere).
    list: Vec<MarketItem>,
    list_key: String,
    list_at: f64,
    /// The listing whose page is open (0 = the first one, for `--page item`).
    pub open: i64,
    pub reviews: Vec<Review>,
    pub reviews_for: i64,
    /// Get asked: the safety note shows with Download and Cancel.
    pub confirm: bool,
    /// Get is running: 2 the frame that shows "Getting", 1 the frame that waits for the file.
    pub getting: u8,
    pub stars: i32,
    pub review: TextBox,
    /// The Community showcase's view ([`crate::SHOWCASE_VIEWS`]).
    pub showcase: i32,
}

impl Default for Market {
    fn default() -> Self {
        Market {
            fresh: false,
            failed: String::new(),
            view: 0,
            kind: None,
            sort: 0,
            min_rating: 0.0,
            search: TextBox::new(64),
            list: Vec::new(),
            list_key: String::new(),
            list_at: -10.0,
            open: 0,
            reviews: Vec::new(),
            reviews_for: -1,
            confirm: false,
            getting: 0,
            stars: 5,
            review: TextBox::new(400),
            showcase: 0,
        }
    }
}

impl App {
    /// The Marketplace's and the Community's listings: read once the page has shown its placeholders for a frame. True when
    /// they are there to draw.
    pub(super) fn market_ready(&mut self) -> bool {
        if self.market.fresh {
            return true;
        }
        if !self.read_now() {
            return false;
        }
        if let Some(a) = self.account.as_mut() {
            self.market.failed = match a.refresh_market() {
                Ok(()) => String::new(),
                Err(e) => e.message,
            };
        }
        self.market.fresh = true;
        self.market.list_key.clear();
        true
    }

    /// The failure when nothing could be read (true: it was drawn and the page ends there).
    pub(super) fn market_failed(&mut self, f: &mut Frame) -> bool {
        let loaded = self.account.as_ref().is_some_and(|a| a.market_loaded());
        if self.market.failed.is_empty() || loaded {
            return false;
        }
        let k = self.k;
        let why = self.market.failed.clone();
        if k.empty(f, "##mktfail", Icon::Info, "Couldn't reach the Marketplace", &why, Some(("Try again", Icon::Refresh)), None) == Some(0)
        {
            self.market.fresh = false;
        }
        true
    }

    /// Draw the Marketplace, a listing or the Community showcase when one is shown; false for any other page.
    pub(super) fn market_page(&mut self, f: &mut Frame) -> bool {
        let p = self.nav.page();
        if !matches!(p, Page::Marketplace | Page::MarketItem | Page::Community) {
            return false;
        }
        if !self.signed_in() {
            self.nav.signed_out(); // the sign-in page, and back here after it
            return false;
        }
        match p {
            Page::Marketplace => self.marketplace_page(f),
            Page::MarketItem => self.market_item_page(f),
            _ => self.community_hub_page(f),
        }
        true
    }

    /// Home's rows under Community: the showcase and the Marketplace (signed out, they open the sign-in first).
    pub(super) fn market_home_rows(&mut self, f: &mut Frame) {
        let k = self.k;
        let show = Row::new("Showcase").icon(Icon::Sparkle, k.l.warning).sub("Games and levels people made").chevron();
        let market = Row::new("Marketplace").icon(Icon::Cube, k.l.info).sub("Games, models, art and sounds, free").chevron();
        let page = match k.group(f, "##markethome", &[show, market]) {
            Some(0) => Page::Community,
            Some(_) => Page::Marketplace,
            None => return,
        };
        if page == Page::Marketplace {
            self.go(super::nav::Section::Games);
        }
        if self.signed_in() {
            self.open(page);
        } else {
            self.open(Page::SignIn);
        }
    }

    /// Open a listing's page.
    pub(super) fn open_listing(&mut self, id: i64) {
        self.market.open = id;
        self.market.confirm = false;
        self.market.reviews_for = -1;
        self.open(Page::MarketItem);
    }

    /// Open a seller's or creator's profile (the one person page, profile.rs): by account id, or by name when that is all
    /// there is.
    pub(super) fn open_person_page(&mut self, id: &str, name: &str) {
        if id.is_empty() {
            self.open_person(name, true);
        } else {
            self.open_person(id, false);
        }
    }

    /// A profile's "Creations" section (profile.rs's person page calls it): their listings on the Marketplace as tiles; a tap
    /// opens the listing. The listings are read once if no Marketplace page has read them yet.
    pub(super) fn creations_of(&mut self, f: &mut Frame, id: &str, username: &str) {
        let k = self.k;
        let Some(a) = self.account.as_mut() else { return };
        if !a.market_loaded() && !self.market.fresh {
            self.market.failed = match a.refresh_market() {
                Ok(()) => String::new(),
                Err(e) => e.message,
            };
            self.market.fresh = true;
        }
        let items = a.listings_by(id, username);
        k.section(f, &format!("Creations ({})", items.len()), None);
        if items.is_empty() {
            k.para(f, "Nothing on the Marketplace yet.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        } else {
            self.listing_grid(f, "##pcre", &items);
        }
    }

    /// Report a listing (the Report sheet's reasons), or take it down when it is yours.
    fn report_listing(&mut self, it: &MarketItem) {
        let target =
            ReportTarget { kind: ReportKind::MarketItem, id: it.id.to_string(), what: format!("the listing \u{201c}{}\u{201d}", it.title) };
        let me = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        let mut acts = vec![Act::Report(target)];
        if !it.author.is_empty() && !it.author.eq_ignore_ascii_case(&me) {
            acts.push(Act::Block { id: it.author_id.clone(), name: it.author.clone(), shown: it.author.clone() });
        }
        self.actions = acts;
        self.actions_about = format!("\u{201c}{}\u{201d} by {}", it.title, it.author);
        self.open_sheet(Sheet::Actions);
    }

    /// A row of chips (pills) that wraps: which one was tapped.
    pub(super) fn chips(&mut self, f: &mut Frame, id: &str, labels: &[String], on: &[bool]) -> Option<usize> {
        let k = self.k;
        let (x, y) = f.cursor();
        let h = 34.0;
        let widths: Vec<f32> = labels.iter().map(|l| k.width(f, l, text::CAPTION + 1.0) + 28.0).collect();
        let (at, total) = chip_rows(&widths, k.col, space::S, h);
        let mut tapped = None;
        for (i, l) in labels.iter().enumerate() {
            let (cx, cy) = (x + at[i].0, y + at[i].1);
            let hit = k.hit(f, &format!("{}{}", id, i), cx, cy, widths[i], h);
            let sel = on.get(i).copied().unwrap_or(false);
            let bg = if sel {
                k.l.accent
            } else if hit.held {
                k.l.fill_pressed
            } else {
                k.l.fill
            };
            f.fill_rect(cx, cy, widths[i], h, bg, radius::PILL);
            f.draw_text(cx + 14.0, cy + 8.5, l, if sel { k.l.on_accent } else { k.l.text }, text::CAPTION + 1.0);
            if hit.pressed {
                tapped = Some(i);
            }
        }
        f.reserve(k.col, total + space::M);
        tapped
    }

    /// A listing's picture: listings carry no image yet, so (as in the launcher) the category's colour, the title's first
    /// letter and the category's name.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn listing_picture(&self, f: &mut Frame, it: &MarketItem, x: f32, y: f32, w: f32, h: f32, r: f32) {
        let c = kind_color(it.kind_index);
        let dark = Rgba::rgb(16, 18, 24);
        let top = c.mix(dark, 0.35);
        let bottom = c.mix(dark, 0.75);
        f.fill_rect(x, y, w, h.min(2.0 * r), top, r);
        f.fill_rect(x, y + h - 2.0 * r, w, 2.0 * r, bottom, r);
        f.gradient(x, y + r, w, (h - 2.0 * r).max(0.0), top, bottom);
        let letter: String = it.title.chars().next().map(|c| c.to_uppercase().collect()).unwrap_or_else(|| "?".into());
        let size = (h * 0.42).min(64.0);
        let (lw, lh) = f.measure(&letter, size);
        let white = Rgba::rgb(255, 255, 255);
        self.k.strong(f, x + (w - lw) * 0.5, y + (h - lh) * 0.5, &letter, white.alpha(0.88), size);
        let kinds = market_kinds();
        let label = kinds.get(it.kind_index.max(0) as usize).map(|k| k.label.clone()).unwrap_or_default();
        let kw = self.k.width(f, &label, text::CAPTION) + 14.0;
        // the category's chip at the top left (a card's body covers the picture's bottom edge)
        f.fill_rect(x + 10.0, y + 10.0, kw, 22.0, Rgba::rgba(0, 0, 0, 120), radius::PILL);
        f.draw_text(x + 17.0, y + 13.5, &label, white, text::CAPTION);
    }

    /// Five stars `size` points across each at (x, y): filled to the rating, outlined beyond it. Returns their width.
    pub(super) fn stars(&self, f: &mut Frame, x: f32, y: f32, size: f32, rating: f32) -> f32 {
        let on = self.k.l.warning;
        let off = self.k.l.faint;
        for i in 0..5 {
            let cx = x + i as f32 * (size + 2.0) + size * 0.5;
            let cy = y + size * 0.5;
            let fill = star_fill(rating, i);
            star(f, cx, cy, size * 0.5, if fill > 0.0 { on } else { off }, fill);
        }
        5.0 * (size + 2.0)
    }

    // ---- the Marketplace page ------------------------------------------------------------------------------------------

    pub(super) fn marketplace_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.market_ready() {
            self.grid_skeleton(f);
            return;
        }
        if self.market_failed(f) {
            return;
        }
        // views, the search, then the category and the sort
        let views: Vec<String> = VIEWS.iter().map(|s| s.to_string()).collect();
        let on: Vec<bool> = (0..3).map(|i| i == self.market.view).collect();
        if let Some(i) = self.chips(f, "##mktview", &views, &on) {
            self.market.view = i as i32;
        }
        let (x, y) = f.cursor();
        f.next_width(k.col);
        f.input("##mktsearch", "Search the Marketplace", &mut self.market.search, false);
        if self.market.search.is_empty() {
            f.icon(Icon::Search, x + k.col - 22.0, y + 23.0, 18.0, k.l.faint);
        }
        f.reserve(k.col, space::S);
        let kinds = market_kinds();
        let browsing_home = self.market.view == 0 && self.market.kind.is_none() && self.market.search.text().trim().is_empty();
        if browsing_home {
            self.category_tiles(f);
        } else if let Some(kd) = self.market.kind {
            let name = kinds.get(kd as usize).map(|k| k.plural.clone()).unwrap_or_default();
            let labels = vec![format!("{}  \u{2715}", name)];
            if self.chips(f, "##mktkind", &labels, &[true]).is_some() {
                self.market.kind = None;
            }
        }
        let sorts: Vec<String> = MARKET_SORTS.iter().map(|s| s.to_string()).collect();
        let on: Vec<bool> = (0..3).map(|i| i == self.market.sort).collect();
        if let Some(i) = self.chips(f, "##mktsort", &sorts, &on) {
            self.market.sort = i as i32;
        }
        let ratings: Vec<String> = RATINGS.iter().map(|r| r.1.to_string()).collect();
        let on: Vec<bool> = RATINGS.iter().map(|r| r.0 == self.market.min_rating).collect();
        if let Some(i) = self.chips(f, "##mktrating", &ratings, &on) {
            self.market.min_rating = RATINGS[i].0;
        }
        let items = self.market_list();
        if items.is_empty() {
            let (title, line) = match self.market.view {
                1 => ("No listings yet", "Things you list from the OkaySpace launcher on a computer show here, with their review state."),
                2 => ("Nothing saved", "Tap + on a listing, or Save on its page, to keep it here for later."),
                _ if !self.market.search.text().trim().is_empty() => ("No matches", "Nothing on the Marketplace matches that search."),
                _ => ("Nothing here yet", "When people share games and assets, they show here."),
            };
            k.empty(f, "##mktnone", Icon::Search, title, line, None, None);
        } else {
            k.section(f, &format!("{} listing{}", items.len(), if items.len() == 1 { "" } else { "s" }), None);
            self.listing_grid(f, "##mkt", &items);
        }
        k.note(
            f,
            Icon::Info,
            k.l.info,
            "Everything on the Marketplace is free. To list something, use the OkaySpace launcher on a computer.",
        );
    }

    /// The grid's listings for the filters chosen (read again when they change, and once a second).
    fn market_list(&mut self) -> Vec<MarketItem> {
        let m = &self.market;
        let key = format!("{}|{:?}|{}|{}|{}", m.view, m.kind, m.sort, m.min_rating, m.search.text().trim().to_lowercase());
        if key != self.market.list_key || self.now - self.market.list_at > 1.0 {
            if let Some(a) = self.account.as_mut() {
                let m = &self.market;
                self.market.list = a.market_query(m.view, m.kind, m.min_rating, m.search.text().trim(), m.sort);
            }
            self.market.list_key = key;
            self.market.list_at = self.now;
        }
        self.market.list.clone()
    }

    /// Browse's start: the categories as tiles, two across, with how many listings each has.
    fn category_tiles(&mut self, f: &mut Frame) {
        let k = self.k;
        let kinds = market_kinds();
        let counts: Vec<i32> = match self.account.as_mut() {
            Some(a) => (0..kinds.len()).map(|i| a.market_kind_total(Some(i as i32))).collect(),
            None => vec![0; kinds.len()],
        };
        k.section(f, "Categories", None);
        let (x, y) = f.cursor();
        let tw = super::chrome::split(k.col, 2);
        let th = 52.0;
        let mut tapped = None;
        for (i, kd) in kinds.iter().enumerate() {
            let (tx, ty) = (x + (i % 2) as f32 * (tw + space::S), y + (i / 2) as f32 * (th + space::S));
            let hit = k.hit(f, &format!("##cat{}", i), tx, ty, tw, th);
            k.card(f, tx, ty, tw, th, hit.held);
            f.fill_circle(tx + 22.0, ty + th * 0.5, 7.0, kind_color(i as i32));
            let name = style::fit(&kd.plural, tw - 80.0, |s| f.measure(s, text::BODY).0);
            f.draw_text(tx + 38.0, ty + th * 0.5 - 9.0, &name, k.l.text, text::BODY);
            let c = counts[i].to_string();
            let cw = k.width(f, &c, text::CAPTION);
            f.draw_text(tx + tw - 14.0 - cw, ty + th * 0.5 - 7.0, &c, k.l.dim, text::CAPTION);
            if hit.pressed {
                tapped = Some(i as i32);
            }
        }
        f.reserve(k.col, kinds.len().div_ceil(2) as f32 * (th + space::S) + space::S);
        if tapped.is_some() {
            self.market.kind = tapped;
            self.market.list_key.clear();
        }
    }

    /// Placeholder tiles while the listings load.
    fn grid_skeleton(&mut self, f: &mut Frame) {
        let k = self.k;
        let (x, y) = f.cursor();
        let tw = super::chrome::split(k.col, 2);
        let ph = (tw * 0.75).floor();
        for i in 0..4 {
            let (tx, ty) = (x + (i % 2) as f32 * (tw + space::S), y + (i / 2) as f32 * (ph + 92.0));
            k.skeleton(f, tx, ty, tw, ph, radius::MEDIUM);
            k.skeleton(f, tx, ty + ph + 10.0, tw * 0.3, 14.0, 6.0);
            k.skeleton(f, tx, ty + ph + 32.0, tw * 0.8, 12.0, 6.0);
        }
        f.reserve(k.col, 2.0 * (ph + 92.0));
    }

    /// Listings as tiles, two across (three on a wide page): the picture with the heart, Free, the title, the seller and
    /// the downloads. A tap opens the listing's page.
    pub(super) fn listing_grid(&mut self, f: &mut Frame, id: &str, items: &[MarketItem]) {
        let k = self.k;
        let cols = if k.col > 600.0 { 3 } else { 2 };
        let tw = super::chrome::split(k.col, cols);
        let ph = (tw * 0.75).floor();
        let th = ph + 84.0;
        let (x, top) = f.cursor();
        let mut open = None;
        let mut heart = None;
        for (n, it) in items.iter().enumerate() {
            let (tx, ty) = (x + (n % cols) as f32 * (tw + space::S), top + (n / cols) as f32 * (th + space::M));
            let hit = k.hit(f, &format!("{}{}", id, it.id), tx, ty, tw, th);
            k.card(f, tx, ty, tw, th, hit.held);
            self.listing_picture(f, it, tx, ty, tw, ph, radius::LARGE);
            f.fill_rect(tx, ty + ph - radius::LARGE, tw, radius::LARGE, if hit.held { k.l.card_pressed } else { k.l.card }, 0.0);
            let hc = if it.saved { k.l.warning } else { Rgba::rgb(255, 255, 255) };
            if k.icon_button(
                f,
                &format!("{}h{}", id, it.id),
                tx + tw - 24.0,
                ty + 24.0,
                40.0,
                if it.saved { Icon::Check } else { Icon::Plus },
                hc,
                Some(Rgba::rgba(0, 0, 0, 110)),
                true,
            ) {
                heart = Some((it.id, !it.saved));
            }
            k.strong(f, tx + 12.0, ty + ph + 6.0, "Free", k.l.success, text::BODY);
            if it.mine && it.status != "approved" {
                let (s, c) = if it.status == "pending" { ("In review", k.l.warning) } else { ("Not approved", k.l.danger) };
                let bw = k.badge_width(f, s);
                k.badge(f, tx + tw - 10.0 - bw, ty + ph + 6.0, s, c);
            }
            let t = style::fit(&it.title, tw - 24.0, |s| f.measure(s, text::BODY).0);
            f.draw_text(tx + 12.0, ty + ph + 30.0, &t, k.l.text, text::BODY);
            let meta =
                style::fit(&format!("{}  \u{b7}  {}", it.author, short_count(it.downloads)), tw - 24.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(tx + 12.0, ty + ph + 54.0, &meta, k.l.dim, text::CAPTION);
            if hit.pressed && heart.is_none() {
                open = Some(it.id);
            }
        }
        f.reserve(k.col, items.len().div_ceil(cols) as f32 * (th + space::M));
        if let Some((id, on)) = heart {
            if let Some(a) = self.account.as_mut() {
                self.status = match a.market_save(id, on) {
                    Ok(()) => a.message(),
                    Err(e) => e.message,
                };
            }
            self.market.list_key.clear();
            self.haptic(0);
        } else if let Some(id) = open {
            self.open_listing(id);
        }
    }

    // ---- a listing's page ----------------------------------------------------------------------------------------------

    pub(super) fn market_item_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.market_ready() {
            k.skeleton(f, f.cursor().0, f.cursor().1, k.col, 200.0, radius::LARGE);
            f.reserve(k.col, 210.0);
            k.skeleton_rows(f, 2);
            return;
        }
        if self.market_failed(f) {
            return;
        }
        if self.market.open == 0 {
            // `--page item`: the first listing
            if let Some(a) = self.account.as_mut() {
                self.market.open = a.market_query(0, None, 0.0, "", 0).first().map(|i| i.id).unwrap_or(-1);
            }
        }
        let open = self.market.open;
        let Some(it) = self.account.as_mut().and_then(|a| a.market_item(open)) else {
            if k.empty(
                f,
                "##gone",
                Icon::Info,
                "Not listed any more",
                "This listing was taken down or is not for you to see.",
                None,
                Some("Back"),
            ) == Some(1)
            {
                self.back();
            }
            return;
        };
        self.do_get(&it);
        // the picture, the title, Free and the category, the rating and downloads
        let (x, y) = f.cursor();
        let ph = (k.col * 0.5).min(220.0).floor();
        self.listing_picture(f, &it, x, y, k.col, ph, radius::LARGE);
        f.reserve(k.col, ph + space::M);
        let (_, ty) = f.cursor();
        let th = k.para_height(f, &it.title, text::TITLE, k.col);
        k.para_at(f, x, ty, &it.title, text::TITLE, k.l.text, k.col, false);
        f.reserve(k.col, th + space::XS);
        let (_, ry) = f.cursor();
        k.strong(f, x, ry, "Free", k.l.success, text::HEADLINE);
        let fw = k.width(f, "Free", text::HEADLINE) + space::M;
        let sw = self.stars(f, x + fw, ry + 2.0, 14.0, it.rating);
        let rl = if it.rating_count > 0 {
            format!("{:.1} ({})  \u{b7}  {}", it.rating, it.rating_count, downloads_line(it.downloads))
        } else {
            format!("No ratings yet  \u{b7}  {}", downloads_line(it.downloads))
        };
        let rl = style::fit(&rl, k.col - fw - sw - 8.0, |s| f.measure(s, text::CAPTION).0);
        f.draw_text(x + fw + sw + 8.0, ry + 2.0, &rl, k.l.dim, text::CAPTION);
        f.reserve(k.col, 26.0 + space::S);
        if it.mine && it.status == "pending" {
            k.note(f, Icon::Info, k.l.warning, "In review: only you can see it until a moderator approves it.");
        } else if it.mine && it.status == "rejected" {
            let why = if it.review_note.is_empty() { String::new() } else { format!(": {}", it.review_note) };
            k.note(f, Icon::Info, k.l.danger, &format!("Not approved{}", why));
        }
        // Get (with the launcher's safety note first), Save, Report or Remove
        if self.market.getting > 0 {
            k.button_ex(f, "##getting", "Getting\u{2026}", None, Variant::Secondary, false);
        } else if self.market.confirm {
            let who = if it.author.is_empty() { "someone" } else { it.author.as_str() };
            k.note(
                f,
                Icon::Info,
                k.l.warning,
                &format!(
                    "You're about to download \u{201c}{}\u{201d} by {}. Community uploads aren't checked by OkaySpace: only get things from people you trust.",
                    it.title, who
                ),
            );
            match k.button_pair(f, "##getok", ("Download", Some(Icon::ArrowUp), Variant::Primary), ("Cancel", None, Variant::Secondary)) {
                Some(0) => {
                    self.market.confirm = false;
                    self.market.getting = 2;
                }
                Some(_) => self.market.confirm = false,
                None => {}
            }
        } else if it.can_get {
            let label = if it.got { "Get again" } else { "Get" };
            if k.button(f, "##get", label, Some(Icon::ArrowUp), Variant::Primary) {
                self.market.confirm = true;
            }
            if it.got {
                k.para(f, "You have this: it's in your downloads.", text::CAPTION, k.l.success, 0.0);
                f.reserve(k.col, space::S);
            }
        } else {
            k.button_ex(f, "##getno", "Get", Some(Icon::ArrowUp), Variant::Primary, false);
            k.para(f, &it.get_note, text::CAPTION, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
        }
        let save = if it.saved { "Saved" } else { "Save" };
        let other = if it.mine {
            ("Remove listing", Some(Icon::Trash), Variant::Destructive)
        } else {
            ("Report", Some(Icon::Flag), Variant::Secondary)
        };
        match k.button_pair(
            f,
            "##itemacts",
            (save, Some(if it.saved { Icon::Check } else { Icon::Plus }), if it.saved { Variant::Tonal } else { Variant::Secondary }),
            other,
        ) {
            Some(0) => {
                if let Some(a) = self.account.as_mut() {
                    self.status = match a.market_save(it.id, !it.saved) {
                        Ok(()) => a.message(),
                        Err(e) => e.message,
                    };
                }
                self.market.list_key.clear();
            }
            Some(_) if it.mine => {
                if let Some(a) = self.account.as_mut() {
                    self.status = match a.market_remove(it.id) {
                        Ok(()) => a.message(),
                        Err(e) => e.message,
                    };
                }
                self.market.list_key.clear();
                self.back();
                return;
            }
            Some(_) => self.report_listing(&it),
            None => {}
        }
        // the description and what is included
        k.section(f, "Description", None);
        let d = if it.description.is_empty() { "The seller did not write a description.".to_string() } else { it.description.clone() };
        k.para(f, &d, text::BODY, k.l.text, 0.0);
        f.reserve(k.col, space::S);
        k.section(f, "What's included", None);
        let inc = if it.file_name.is_empty() {
            Row::new("No file is attached")
        } else {
            Row::new(it.file_name.clone()).sub("Its size shows once you get it")
        };
        k.group(f, "##inc", &[inc.icon(Icon::Folder, k.l.info)]);
        // the seller
        k.section(f, "Seller", None);
        let others = self.account.as_mut().map(|a| a.listings_by(&it.author_id, &it.author).len()).unwrap_or(1).saturating_sub(1);
        let seller = if it.author.is_empty() { "unknown".to_string() } else { it.author.clone() };
        let row = Row::new(seller.clone())
            .avatar(seller.clone(), None)
            .sub(format!("{} other item{} on the Marketplace", others, if others == 1 { "" } else { "s" }))
            .chevron();
        if k.group(f, "##seller", &[row]).is_some() {
            self.open_person_page(&it.author_id, &it.author);
        }
        // the reviews
        self.reviews_block(f, &it);
    }

    /// Get, once the "Getting" button has been shown for a frame (the download holds the frame until the file is in).
    fn do_get(&mut self, it: &MarketItem) {
        match self.market.getting {
            2 => self.market.getting = 1,
            1 => {
                self.market.getting = 0;
                if let Some(a) = self.account.as_mut() {
                    self.status = match a.market_get(it.id) {
                        Ok(()) => a.message(),
                        Err(e) => e.message,
                    };
                }
                self.market.list_key.clear();
                self.haptic(1);
            }
            _ => {}
        }
    }

    fn reviews_block(&mut self, f: &mut Frame, it: &MarketItem) {
        let k = self.k;
        if self.market.reviews_for != it.id {
            if let Some(a) = self.account.as_mut() {
                let _ = a.refresh_reviews(it.id);
                self.market.reviews = a.reviews();
                if let Some(mine) = self.market.reviews.iter().find(|r| r.mine) {
                    self.market.stars = mine.rating.clamp(1, 5);
                    self.market.review.set(&mine.body);
                } else {
                    self.market.stars = 5;
                    self.market.review.clear();
                }
            }
            self.market.reviews_for = it.id;
        }
        let n = self.market.reviews.len();
        k.section(f, &format!("Reviews ({})", n), None);
        // write or change yours: tap a star, say something, Post
        let (x, y) = f.cursor();
        f.draw_text(x + 2.0, y + 6.0, "Your rating", k.l.dim, text::CAPTION + 0.5);
        let sx = x + 96.0;
        let size = 26.0;
        self.stars(f, sx, y, size, self.market.stars as f32);
        for i in 0..5 {
            if k.hit(f, &format!("##star{}", i), sx + i as f32 * (size + 2.0), y - 6.0, size + 2.0, size + 12.0).pressed {
                self.market.stars = i + 1;
            }
        }
        f.reserve(k.col, size + space::M);
        f.next_width(k.col);
        f.input("##reviewbody", "What did you think? (optional)", &mut self.market.review, false);
        f.reserve(k.col, space::S);
        let has_mine = self.market.reviews.iter().any(|r| r.mine);
        let post = if has_mine { "Update review" } else { "Post review" };
        let tapped = if has_mine {
            k.button_pair(f, "##rv", (post, Some(Icon::Check), Variant::Primary), ("Delete mine", Some(Icon::Trash), Variant::Destructive))
        } else if k.button(f, "##rvpost", post, Some(Icon::Check), Variant::Primary) {
            Some(0)
        } else {
            None
        };
        if let (Some(t), Some(a)) = (tapped, self.account.as_mut()) {
            let r = if t == 0 { a.send_review(it.id, self.market.stars, self.market.review.text().trim()) } else { a.delete_review(it.id) };
            self.status = match r {
                Ok(()) => a.message(),
                Err(e) => e.message,
            };
            self.market.reviews = a.reviews();
            self.market.list_key.clear();
        }
        if n == 0 {
            k.para(f, "No reviews yet. Be the first to say what you think.", text::BODY, k.l.dim, 0.0);
            f.reserve(k.col, space::S);
            return;
        }
        let reviews = self.market.reviews.clone();
        for (i, r) in reviews.iter().take(20).enumerate() {
            let (x, y) = f.cursor();
            let body_h = if r.body.is_empty() { 0.0 } else { k.para_height(f, &r.body, text::BODY, k.col - 2.0 * space::L) + space::XS };
            let h = 2.0 * space::M + 20.0 + body_h;
            k.card(f, x, y, k.col, h, false);
            let sw = self.stars(f, x + space::L, y + space::M + 2.0, 12.0, r.rating as f32);
            let who = if r.reviewer.is_empty() { "someone".to_string() } else { r.reviewer.clone() } + if r.mine { "  (you)" } else { "" };
            let who = style::fit(&who, k.col - sw - 3.0 * space::L - 40.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(x + space::L + sw + 8.0, y + space::M + 1.0, &who, k.l.dim, text::CAPTION);
            if !r.mine
                && k.icon_button(f, &format!("##rvmore{}", i), x + k.col - 24.0, y + space::M + 8.0, 36.0, Icon::More, k.l.dim, None, true)
            {
                // a review is reported as the listing it is on (the reports table has no kind for one review) and its
                // writer can be blocked: their reviews leave the list
                let target = ReportTarget {
                    kind: ReportKind::MarketItem,
                    id: it.id.to_string(),
                    what: format!("{}'s review of \u{201c}{}\u{201d}", r.reviewer, it.title),
                };
                self.actions =
                    vec![Act::Report(target), Act::Block { id: String::new(), name: r.reviewer.clone(), shown: r.reviewer.clone() }];
                self.actions_about = format!("{}'s review", r.reviewer);
                self.open_sheet(Sheet::Actions);
                self.market.reviews_for = -1; // read again after a block
            }
            if !r.body.is_empty() {
                k.para_at(f, x + space::L, y + space::M + 24.0, &r.body, text::BODY, k.l.text, k.col - 2.0 * space::L, false);
            }
            f.reserve(k.col, h + space::S);
        }
    }
}

/// A five-pointed star at (cx, cy) reaching `r`: outlined, and filled to `fill` (0, 0.5: the left half, 1) by lines from its
/// centre to its edge (the painter has no polygon fill).
fn star(f: &mut Frame, cx: f32, cy: f32, r: f32, c: Rgba, fill: f32) {
    let point = |i: usize| {
        let a = -std::f32::consts::FRAC_PI_2 + i as f32 * std::f32::consts::PI / 5.0;
        let rr = if i.is_multiple_of(2) { r } else { r * 0.45 };
        (cx + rr * a.cos(), cy + rr * a.sin())
    };
    for i in 0..10 {
        let (x0, y0) = point(i);
        let (x1, y1) = point((i + 1) % 10);
        f.line(x0, y0, x1, y1, c, 1.2);
        if fill > 0.0 {
            for s in 0..6 {
                let t = s as f32 / 6.0;
                let (px, py) = (x0 + (x1 - x0) * t, y0 + (y1 - y0) * t);
                if fill >= 1.0 || px <= cx + 0.01 {
                    f.line(cx, cy, px, py, c, 1.6);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn short_counts() {
        assert_eq!(short_count(980), "980");
        assert_eq!(short_count(1530), "1.5k");
        assert_eq!(short_count(42100), "42k");
        assert_eq!(short_count(1_200_000), "1.2M");
        assert_eq!(downloads_line(1), "1 download");
        assert_eq!(downloads_line(4210), "4.2k downloads");
    }

    #[test]
    fn stars_fill_to_the_nearest_half() {
        let row = |r: f32| (0..5).map(|i| star_fill(r, i)).collect::<Vec<f32>>();
        assert_eq!(row(4.5), [1.0, 1.0, 1.0, 1.0, 0.5]);
        assert_eq!(row(3.2), [1.0, 1.0, 1.0, 0.0, 0.0]);
        assert_eq!(row(3.3), [1.0, 1.0, 1.0, 0.5, 0.0]);
        assert_eq!(row(0.0), [0.0; 5]);
        assert_eq!(row(9.0), [1.0; 5]);
    }

    #[test]
    fn chips_wrap_into_rows() {
        let (at, h) = chip_rows(&[100.0, 100.0, 100.0], 250.0, 8.0, 34.0);
        assert_eq!(at, [(0.0, 0.0), (108.0, 0.0), (0.0, 42.0)]);
        assert_eq!(h, 76.0);
        let (at, h) = chip_rows(&[400.0, 50.0], 300.0, 8.0, 34.0);
        assert_eq!(at, [(0.0, 0.0), (0.0, 42.0)]); // too wide for the row: alone on its own
        assert_eq!(h, 76.0);
        assert_eq!(chip_rows(&[], 300.0, 8.0, 34.0).1, 0.0);
    }

    #[test]
    fn one_colour_per_kind() {
        assert_eq!(kind_color(0), kind_color(-1)); // unknown: a game's
        let all: Vec<Rgba> = (0..9).map(kind_color).collect();
        for (i, c) in all.iter().enumerate() {
            assert!(all.iter().skip(i + 1).all(|d| d != c));
        }
        assert_eq!(VIEWS.len(), 3);
        assert_eq!(RATINGS[0].0, 0.0);
    }
}
