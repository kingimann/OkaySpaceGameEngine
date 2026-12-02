//! The Marketplace, the Community showcase and a person's public page through the engine (okay.h's okay_market_*,
//! okay_account_market_*, okay_account_person_*). Every call is the launcher's own C++ code (engine/src/CApi/Marketplace.cpp:
//! okay::Workshop, the launcher's filter, sort and showcase rules in launcher/PageLayout.hpp, okay::Profiles); this file only
//! carries values across, as social.rs does. [`Account::set_http`] answers these requests too (tests answer as a fake server).

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Account, Result};
use std::os::raw::c_int;

/// A listing kind ("game", "model", ...): its key and its words.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MarketKind {
    pub key: String,
    /// One of them: "Full game", "3D model".
    pub label: String,
    /// The category's name: "Games", "3D models".
    pub plural: String,
}

/// The listing kinds in the Marketplace's order (the launcher's categories).
pub fn market_kinds() -> Vec<MarketKind> {
    let n = unsafe { ffi::okay_market_kind_count() };
    (0..n)
        .map(|i| unsafe {
            MarketKind {
                key: text(ffi::okay_market_kind_key(i)),
                label: text(ffi::okay_market_kind_label(i)),
                plural: text(ffi::okay_market_kind_plural(i)),
            }
        })
        .collect()
}

/// The Marketplace's sorts, in the launcher's order (the number is what [`Account::market_query`] takes).
pub const MARKET_SORTS: [&str; 3] = ["Newest", "Popular", "Top rated"];
/// The Community showcase's views, in the launcher's order (the number is what [`Account::showcase`] takes).
pub const SHOWCASE_VIEWS: [&str; 5] = ["Featured", "New", "Popular", "Following", "Your creations"];

/// One listing.
#[derive(Debug, Clone, PartialEq)]
pub struct MarketItem {
    pub id: i64,
    pub title: String,
    pub author: String,
    /// The seller's account id ("" when the server did not say).
    pub author_id: String,
    pub description: String,
    pub kind: String,
    /// Its place in [`market_kinds`].
    pub kind_index: i32,
    /// The file Get downloads ("" = none).
    pub file_name: String,
    /// "approved", "pending" (in review), "rejected".
    pub status: String,
    pub review_note: String,
    pub downloads: i64,
    pub created: i64,
    /// The average rating (0 with none).
    pub rating: f32,
    pub rating_count: i32,
    pub featured: bool,
    pub mine: bool,
    pub saved: bool,
    /// Already downloaded on this device.
    pub got: bool,
    /// Get works on this device; when not, [`MarketItem::get_note`] says why.
    pub can_get: bool,
    pub get_note: String,
}

/// A review of a listing.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Review {
    pub reviewer: String,
    pub rating: i32,
    pub body: String,
    pub when: i64,
    pub mine: bool,
}

/// A top creator: their name, downloads added up, and how many things they listed.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Creator {
    pub name: String,
    pub downloads: i64,
    pub creations: i32,
}

/// A person's public page.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Person {
    pub id: String,
    pub username: String,
    pub display_name: String,
    pub bio: String,
    pub status: String,
    pub location: String,
    pub playing: String,
    pub online: bool,
    pub verified: bool,
    pub is_me: bool,
    /// -1 = not known.
    pub friends: i32,
    /// -1 = not known (no follows on the server).
    pub followers: i32,
    pub following: i32,
    pub i_follow: bool,
    pub follows_me: bool,
    /// "" none, "pending", "accepted".
    pub friend_status: String,
    /// A pending request they sent me.
    pub incoming: bool,
    pub friend_row: i64,
    pub member_since: i64,
}

zeroed_default!(ffi::okay_market_item_info, ffi::okay_creator_info, ffi::okay_market_review_info, ffi::okay_person_info);

fn item_of(i: &ffi::okay_market_item_info) -> MarketItem {
    MarketItem {
        id: i.id,
        title: text(i.title),
        author: text(i.author),
        author_id: text(i.author_id),
        description: text(i.description),
        kind: text(i.kind),
        kind_index: i.kind_index,
        file_name: text(i.file_name),
        status: text(i.status),
        review_note: text(i.review_note),
        downloads: i.downloads,
        created: i.created,
        rating: i.rating,
        rating_count: i.rating_count,
        featured: i.featured != 0,
        mine: i.mine != 0,
        saved: i.saved != 0,
        got: i.got != 0,
        can_get: i.can_get != 0,
        get_note: text(i.get_note),
    }
}

impl Account {
    fn picked(&self, n: c_int) -> Vec<MarketItem> {
        let p = self.ptr;
        list(n, |i, out: &mut ffi::okay_market_item_info| unsafe { ffi::okay_account_market_item(p, i, out) }, item_of)
    }

    /// Read the listings and ratings (Err when the server could not be reached; the last list is kept).
    pub fn refresh_market(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_market_refresh(self.ptr) })
    }
    /// A list has been read at least once.
    pub fn market_loaded(&self) -> bool {
        unsafe { ffi::okay_account_market_loaded(self.ptr) == 1 }
    }
    /// Check Get for another device: "windows", "android", "ios", "web" ("" = this one). Tests and screenshots.
    pub fn set_market_platform(&mut self, platform: &str) -> Result<()> {
        let p = cstr(platform);
        check(unsafe { ffi::okay_account_market_set_platform(self.ptr, if platform.is_empty() { std::ptr::null() } else { p.as_ptr() }) })
    }
    /// The listings for a view (0 Browse, 1 Your listings, 2 Saved), a kind (None = every kind), a rating floor, a search and
    /// a sort ([`MARKET_SORTS`]).
    pub fn market_query(&mut self, view: i32, kind: Option<i32>, min_rating: f32, search: &str, sort: i32) -> Vec<MarketItem> {
        let s = cstr(search);
        let n = unsafe { ffi::okay_account_market_query(self.ptr, view, kind.unwrap_or(-1), min_rating, s.as_ptr(), sort) };
        self.picked(n)
    }
    /// The Community showcase for a view ([`SHOWCASE_VIEWS`]).
    pub fn showcase(&mut self, view: i32) -> Vec<MarketItem> {
        let n = unsafe { ffi::okay_account_market_showcase(self.ptr, view) };
        self.picked(n)
    }
    /// One person's listings (by account id, else by name).
    pub fn listings_by(&mut self, author_id: &str, author: &str) -> Vec<MarketItem> {
        let (i, a) = (cstr(author_id), cstr(author));
        let n = unsafe { ffi::okay_account_market_by(self.ptr, i.as_ptr(), a.as_ptr()) };
        self.picked(n)
    }
    /// One listing by id (None when it is not listed for you).
    pub fn market_item(&mut self, id: i64) -> Option<MarketItem> {
        let mut out = ffi::okay_market_item_info::default();
        if unsafe { ffi::okay_account_market_find(self.ptr, id, &mut out) } == ffi::OKAY_OK {
            Some(item_of(&out))
        } else {
            None
        }
    }
    /// How many listings of a kind (None: all) you can see.
    pub fn market_kind_total(&mut self, kind: Option<i32>) -> i32 {
        unsafe { ffi::okay_account_market_kind_total(self.ptr, kind.unwrap_or(-1)) }.max(0)
    }
    /// Save for later, or take out of Saved (the launcher's list).
    pub fn market_save(&mut self, id: i64, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_market_save(self.ptr, id, on as c_int) })
    }
    /// Get: download the file into the downloads folder and count it. Blocks until it is in.
    pub fn market_get(&mut self, id: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_market_get(self.ptr, id) })
    }
    /// Where the last Get put its file.
    pub fn market_got_path(&self) -> String {
        text(unsafe { ffi::okay_account_market_got_path(self.ptr) })
    }
    /// Take one of your own listings down.
    pub fn market_remove(&mut self, id: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_market_remove(self.ptr, id) })
    }
    /// List something: upload the file and add the listing.
    pub fn market_publish(&mut self, title: &str, description: &str, kind: &str, file: &str) -> Result<()> {
        let (t, d, k, f) = (cstr(title), cstr(description), cstr(kind), cstr(file));
        check(unsafe { ffi::okay_account_market_publish(self.ptr, t.as_ptr(), d.as_ptr(), k.as_ptr(), f.as_ptr()) })
    }
    /// The top creators (at most `max`).
    pub fn top_creators(&mut self, max: i32) -> Vec<Creator> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_market_creators(p, max) },
            |i, out: &mut ffi::okay_creator_info| unsafe { ffi::okay_account_market_creator(p, i, out) },
            |c| Creator { name: text(c.name), downloads: c.downloads, creations: c.creations },
        )
    }
    /// Read a listing's reviews (newest first).
    pub fn refresh_reviews(&mut self, id: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_market_reviews_refresh(self.ptr, id) })
    }
    pub fn reviews(&self) -> Vec<Review> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_market_review_count(p) },
            |i, out: &mut ffi::okay_market_review_info| unsafe { ffi::okay_account_market_review(p, i, out) },
            |r| Review { reviewer: text(r.reviewer), rating: r.rating, body: text(r.body), when: r.when, mine: r.mine != 0 },
        )
    }
    /// Write (or replace) your review: 1 to 5 stars.
    pub fn send_review(&mut self, id: i64, stars: i32, body: &str) -> Result<()> {
        let b = cstr(body);
        check(unsafe { ffi::okay_account_market_review_send(self.ptr, id, stars, b.as_ptr()) })
    }
    pub fn delete_review(&mut self, id: i64) -> Result<()> {
        check(unsafe { ffi::okay_account_market_review_delete(self.ptr, id) })
    }

    /// Open a person's page: by account id, or by name.
    pub fn open_person(&mut self, who: &str, by_name: bool) -> Result<Person> {
        let w = cstr(who);
        check(unsafe { ffi::okay_account_person_open(self.ptr, w.as_ptr(), by_name as c_int) })?;
        self.person().ok_or_else(|| crate::Error::last(ffi::OKAY_ERR_NOT_FOUND))
    }
    /// The page [`Account::open_person`] opened.
    pub fn person(&self) -> Option<Person> {
        let mut o = ffi::okay_person_info::default();
        if unsafe { ffi::okay_account_person(self.ptr, &mut o) } != ffi::OKAY_OK {
            return None;
        }
        Some(Person {
            id: text(o.id),
            username: text(o.username),
            display_name: text(o.display_name),
            bio: text(o.bio),
            status: text(o.status),
            location: text(o.location),
            playing: text(o.playing),
            online: o.online != 0,
            verified: o.verified != 0,
            is_me: o.is_me != 0,
            friends: o.friends,
            followers: o.followers,
            following: o.following,
            i_follow: o.i_follow != 0,
            follows_me: o.follows_me != 0,
            friend_status: text(o.friend_status),
            incoming: o.incoming != 0,
            friend_row: o.friend_row,
            member_since: o.member_since,
        })
    }
    pub fn follow(&mut self, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_person_follow(self.ptr, on as c_int) })
    }
    /// Send the open person a friend request.
    pub fn add_person_as_friend(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_person_add_friend(self.ptr) })
    }
}
