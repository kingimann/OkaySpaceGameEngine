//! The Marketplace and the Community showcase through the engine's account (the launcher's own Workshop code and rules),
//! against a fake Supabase server (Account::set_http: no request leaves the process): browsing with categories, search, sorts
//! and the rating floor; Saved in launcher.cfg; a listing's page; Get on a computer and the phone rules; reviews; the
//! showcase views and top creators; a person's page with Follow and Add friend; report and block (the blocked seller's
//! listings leave every list). With OKAY_SHOT_DIR set, `phone_pictures` also draws the new pages at iPhone size there.
mod common;
use common::{field, turn, LEE, ME, SAM, TROLL};
use okay::{market_kinds, HttpRequest, ReportKind, MARKET_SORTS, SHOWCASE_VIEWS};
use std::fs;
use std::path::PathBuf;

const BUCKET: &str = "https://fake.supabase.test/storage/v1/object/public/workshop/";

#[derive(Default)]
struct Server {
    blocked: Vec<(String, String)>,
    reviews: Vec<(i64, String, i32, String)>,
    downloads_patch: Vec<String>,
    reports: Vec<String>,
    follows: bool,
    asked_lee: bool,
    file_gets: i32,
}

#[allow(clippy::too_many_arguments)]
fn listing(
    id: i64,
    title: &str,
    author: &str,
    author_id: &str,
    kind: &str,
    downloads: i64,
    day: u32,
    status: &str,
    featured: bool,
    file: &str,
    extra: &str,
) -> String {
    format!(
        r#"{{"id":{},"author":"{}","author_name":"{}","title":"{}","description":"{} by {}, made with OkaySpace.","kind":"{}","storage_path":"{}{}","downloads":{},"created_at":"2026-11-{:02}T10:00:00Z","status":"{}","review_note":"","reviews_locked":false,"featured":{}{}}}"#,
        id, author_id, author, title, title, author, kind, BUCKET, file, downloads, day, status, featured, extra
    )
}

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    let u = r.url.as_str();
    let get = r.method == "GET";
    if let Some(reply) = common::sign_in_reply(u).or_else(|| common::id_by_name_reply(u)) {
        return Some(reply);
    }
    if u.contains("/rest/v1/workshop_items") {
        if r.method == "PATCH" {
            s.downloads_patch.push(format!("{} {}", u, r.body));
            return Some((204, String::new()));
        }
        if u.contains("select=status&limit=1") {
            return Some((200, r#"[{"status":"approved"}]"#.into()));
        }
        let phone = r#","platforms":["windows","android","ios","web"],"package_kind":"data""#;
        let pc = r#","platforms":["windows"],"package_kind":"windows_exe""#;
        let rows = [
            listing(1, "Neon Drift", "sam", SAM, "game", 4210, 20, "approved", true, "sam/neon.zip", pc),
            listing(2, "Low-poly Space Props", "lee", LEE, "model", 980, 28, "approved", false, "lee/props.zip", ""),
            listing(3, "Orbit Hopper", "sam", SAM, "game", 3480, 29, "approved", false, "sam/orbit.okaygame", phone),
            listing(4, "Free Coins", "troll", TROLL, "script", 9999, 30, "approved", false, "troll/x.zip", ""),
            listing(5, "My first game", "maya", ME, "game", 0, 30, "pending", false, "maya/first.zip", ""),
            listing(6, "Retro SFX Pack", "lee", LEE, "audio", 2210, 26, "approved", true, "lee/sfx.zip", ""),
            listing(7, "Pixel Dungeon Tileset", "sam", SAM, "sprite", 1530, 25, "approved", false, "sam/tiles.zip", ""),
            listing(8, "Inventory System", "lee", LEE, "script", 870, 24, "approved", false, "lee/inv.zip", ""),
        ];
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/workshop_reviews") {
        if u.contains("select=item_id,rating") {
            let mut rows = vec![(1, 5), (1, 4), (2, 5), (3, 3), (6, 4), (7, 5), (7, 4)];
            rows.extend(s.reviews.iter().map(|r| (r.0, r.2)));
            let rows: Vec<String> = rows.iter().map(|(i, r)| format!(r#"{{"item_id":{},"rating":{}}}"#, i, r)).collect();
            return Some((200, format!("[{}]", rows.join(","))));
        }
        if r.method == "POST" {
            let id: i64 = r.body.split("\"item_id\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            let stars: i32 = r.body.split("\"rating\":").nth(1).and_then(|x| x.split(',').next()).and_then(|x| x.parse().ok()).unwrap_or(0);
            s.reviews.retain(|x| !(x.0 == id && x.1 == "maya"));
            s.reviews.push((id, "maya".into(), stars, field(&r.body, "body").unwrap_or_default()));
            return Some((201, String::new()));
        }
        if r.method == "DELETE" {
            s.reviews.retain(|x| !(u.contains(&format!("item_id=eq.{}", x.0)) && x.1 == "maya"));
            return Some((204, String::new()));
        }
        let mut rows = vec![
            r#"{"reviewer_name":"sam","rating":5,"body":"Tight controls, great music.","created_at":"2026-11-29T10:00:00Z"}"#.to_string(),
            r#"{"reviewer_name":"troll","rating":1,"body":"buy coins","created_at":"2026-11-29T11:00:00Z"}"#.to_string(),
        ];
        for (id, who, stars, body) in &s.reviews {
            if u.contains(&format!("item_id=eq.{}", id)) {
                rows.push(format!(
                    r#"{{"reviewer_name":"{}","rating":{},"body":"{}","created_at":"2026-11-30T10:00:00Z"}}"#,
                    who, stars, body
                ));
            }
        }
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/storage/v1/object/public/workshop/") {
        s.file_gets += 1;
        return Some((200, "PK fake zip".into()));
    }
    if u.contains("/rest/v1/profiles_visible") {
        if u.contains(ME) {
            return Some((200, format!(r#"[{{"id":"{}","username":"maya","display_name":"Maya"}}]"#, ME)));
        }
        if u.contains(SAM) {
            return Some((
                200,
                format!(
                    r#"[{{"id":"{}","username":"sam","display_name":"Sam Rivers","bio":"I make racing games and tiny planets.","status":"Making levels","location":"Somewhere sunny","playing":"Neon Drift","created_at":"2026-01-02T00:00:00Z","last_seen":null,"verified":true}}]"#,
                    SAM
                ),
            ));
        }
        if u.contains(LEE) {
            return Some((200, format!(r#"[{{"id":"{}","username":"lee","display_name":"Lee"}}]"#, LEE)));
        }
        return Some((200, "[]".into()));
    }
    if u.contains("/rest/v1/profiles") {
        if !get {
            return Some((201, String::new()));
        }
        let people = [(ME, "maya", "Maya"), (SAM, "sam", "Sam"), (LEE, "lee", "Lee")];
        let rows: Vec<String> = people
            .iter()
            .filter(|(id, _, _)| u.contains(id))
            .map(|(id, user, display)| {
                format!(r#"{{"id":"{}","username":"{}","display_name":"{}","friend_code":"X","last_seen":null}}"#, id, user, display)
            })
            .collect();
        return Some((200, format!("[{}]", rows.join(","))));
    }
    if u.contains("/rest/v1/rpc/follow_counts") {
        return Some((200, format!(r#"[{{"followers":{},"following":2}}]"#, if s.follows { 13 } else { 12 })));
    }
    if u.contains("/rest/v1/rpc/profile_friend_count") {
        return Some((200, "7".into()));
    }
    if u.contains("/rest/v1/follows") {
        match r.method.as_str() {
            "POST" => s.follows = true,
            "DELETE" => s.follows = false,
            _ => {
                let row = if s.follows { format!(r#"[{{"follower":"{}","followee":"{}"}}]"#, ME, SAM) } else { "[]".into() };
                return Some((200, row));
            }
        }
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/friendships") {
        if r.method == "POST" {
            s.asked_lee = r.body.contains(LEE);
            return Some((201, String::new()));
        }
        if u.contains(&format!("eq.{}", LEE)) && !u.contains(ME) {
            let row = if s.asked_lee {
                format!(r#"[{{"id":8,"requester":"{}","addressee":"{}","status":"pending"}}]"#, ME, LEE)
            } else {
                "[]".into()
            };
            return Some((200, row));
        }
        return Some((200, format!(r#"[{{"id":5,"requester":"{}","addressee":"{}","status":"accepted"}}]"#, ME, SAM)));
    }
    if u.contains("/rest/v1/reports") {
        s.reports.push(r.body.clone());
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/blocks") {
        return Some(common::blocks_reply(&mut s.blocked, r));
    }
    if u.contains("/rest/v1/game_invites") {
        return Some((200, "[]".into()));
    }
    Some((404, "{}".into()))
}

type Fixture = common::Fixture<Server>;

/// A fixture with the sample listings (troll blocked).
fn fixture(tag: &str) -> Fixture {
    let server = Server { blocked: vec![(TROLL.into(), "troll".into())], ..Default::default() };
    common::Fixture::new("market", tag, server, answer)
}

#[test]
fn browse_filter_sort_and_save() {
    let _t = turn();
    let fx = fixture("browse");
    let mut a = fx.signed_in();
    assert_eq!(market_kinds().len(), 9);
    assert_eq!(MARKET_SORTS, ["Newest", "Popular", "Top rated"]);
    a.refresh_market().unwrap();
    assert!(a.market_loaded());
    // the blocked seller is left out; my listing in review shows, to me
    let all = a.market_query(0, None, 0.0, "", 0);
    let ids: Vec<i64> = all.iter().map(|i| i.id).collect();
    assert_eq!(ids, [1, 2, 3, 5, 6, 7, 8]); // newest: as the server lists them
    assert!(all.iter().all(|i| i.author != "troll"));
    let mine = all.iter().find(|i| i.id == 5).unwrap();
    assert!(mine.mine && mine.status == "pending");
    let popular: Vec<i64> = a.market_query(0, None, 0.0, "", 1).iter().map(|i| i.id).collect();
    assert_eq!(popular, [1, 3, 6, 7, 2, 8, 5]);
    assert_eq!(a.market_query(0, None, 0.0, "", 2)[0].id, 2);
    assert_eq!(a.market_query(0, Some(6), 0.0, "", 0).len(), 1); // scripts: the blocked one is gone
    assert_eq!(a.market_query(0, None, 4.0, "", 0).len(), 4);
    assert_eq!(a.market_query(0, None, 0.0, "tiny", 0).len(), 0);
    assert_eq!(a.market_query(0, None, 0.0, "LEE", 0).len(), 3); // the seller's name
    assert_eq!(a.market_kind_total(None), 7);
    assert_eq!(a.market_kind_total(Some(0)), 3);
    // Saved: the launcher's own list in launcher.cfg
    assert!(a.market_query(2, None, 0.0, "", 0).is_empty());
    a.market_save(3, true).unwrap();
    let saved = a.market_query(2, None, 0.0, "", 0);
    assert_eq!(saved.len(), 1);
    assert!(saved[0].saved);
    assert!(fs::read_to_string(fx.data.join("launcher.cfg")).unwrap().contains("wish=3\n"));
    a.market_save(3, false).unwrap();
    assert!(a.market_query(2, None, 0.0, "", 0).is_empty());
    assert_eq!(a.market_query(1, None, 0.0, "", 0).len(), 1); // your listings
}

#[test]
fn listing_page_get_and_reviews() {
    let _t = turn();
    let fx = fixture("item");
    let mut a = fx.signed_in();
    a.refresh_market().unwrap();
    let neon = a.market_item(1).unwrap();
    assert_eq!((neon.rating_count, neon.file_name.as_str(), neon.featured), (2, "neon.zip", true));
    assert!(a.market_item(4).is_none()); // the blocked seller's
                                         // a computer gets it; a phone gets only what runs there
    assert!(neon.can_get);
    a.set_market_platform("ios").unwrap();
    let neon = a.market_item(1).unwrap();
    assert!(!neon.can_get && neon.get_note.contains("computer"));
    assert!(!a.market_item(8).unwrap().can_get); // a script, on an iPhone
    assert!(a.market_get(1).is_err());
    assert_eq!(fx.server.borrow().file_gets, 0);
    a.market_get(3).unwrap();
    assert_eq!(fx.server.borrow().file_gets, 1);
    assert!(a.market_got_path().ends_with("orbit.okaygame"));
    assert!(a.market_item(3).unwrap().got);
    assert!(fx.server.borrow().downloads_patch.iter().any(|p| p.contains("id=eq.3") && p.contains("3481")));
    a.set_market_platform("android").unwrap();
    assert!(a.market_item(8).unwrap().can_get);
    a.set_market_platform("").unwrap();
    // reviews: the blocked writer's is left out; mine is written and deleted
    a.refresh_reviews(1).unwrap();
    assert_eq!(a.reviews().len(), 1);
    a.send_review(1, 4, "Fun").unwrap();
    let r = a.reviews();
    assert_eq!(r.len(), 2);
    assert!(r.iter().any(|x| x.mine && x.rating == 4 && x.body == "Fun"));
    a.delete_review(1).unwrap();
    assert_eq!(a.reviews().len(), 1);
    // report a listing; block its seller: their listings leave every list
    a.report(ReportKind::MarketItem, "2", "spam", "").unwrap();
    assert!(fx.server.borrow().reports.last().unwrap().contains("market_item"));
    a.block(LEE, "lee").unwrap();
    assert!(a.market_query(0, None, 0.0, "", 0).iter().all(|i| i.author != "lee"));
    assert!(a.market_remove(1).is_err()); // not mine
}

#[test]
fn showcase_creators_and_a_person() {
    let _t = turn();
    let fx = fixture("community");
    let mut a = fx.signed_in();
    a.refresh_market().unwrap();
    assert_eq!(SHOWCASE_VIEWS.len(), 5);
    let featured: Vec<i64> = a.showcase(0).iter().map(|i| i.id).collect();
    assert_eq!(&featured[..2], [1, 6]); // featured first, then by rating
    assert!(!featured.contains(&5) && !featured.contains(&4)); // in review; blocked
    assert_eq!(a.showcase(1)[0].id, 3);
    assert_eq!(a.showcase(2)[0].id, 1);
    let following: Vec<String> = a.showcase(3).iter().map(|i| i.author.clone()).collect();
    assert!(!following.is_empty() && following.iter().all(|n| n == "sam"));
    assert_eq!(a.showcase(4).iter().map(|i| i.id).collect::<Vec<_>>(), [5]);
    let top = a.top_creators(5);
    assert_eq!(top[0].name, "sam");
    assert_eq!((top[0].creations, top[0].downloads), (3, 9220));
    // a person's page: Follow and back; Add friend
    let sam = a.open_person("sam", true).unwrap();
    assert_eq!((sam.display_name.as_str(), sam.verified, sam.followers, sam.friends), ("Sam Rivers", true, 12, 7));
    assert_eq!(sam.friend_status, "accepted");
    a.follow(true).unwrap();
    let sam = a.person().unwrap();
    assert!(sam.i_follow && sam.followers == 13);
    a.follow(false).unwrap();
    assert_eq!(a.listings_by(&sam.id, &sam.username).len(), 3);
    let lee = a.open_person(LEE, false).unwrap();
    assert_eq!(lee.friend_status, "");
    a.add_person_as_friend().unwrap();
    assert_eq!(a.person().unwrap().friend_status, "pending");
    assert!(a.add_person_as_friend().is_err());
    assert!(a.open_person("nobody", true).is_err());
}

/// The app at iPhone size (390 x 844 points, a notch and a home bar) with the sample data above, into OKAY_SHOT_DIR (never the
/// repository). Off without OKAY_SHOT_DIR.
#[test]
fn phone_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir);
    let _ = fs::create_dir_all(&dir);
    let shots: &[(&str, &str, &[&str])] = &[
        ("market_home", "marketplace", &[]),
        ("market_item", "item", &[]),
        ("community", "community", &[]),
        ("person", "person", &[]),
        ("menu", "home", &["--menu"]),
        ("games", "games", &[]),
    ];
    for (name, page, extra) in shots {
        let fx = fixture(&format!("shot_{}", name));
        let mut a = fx.signed_in();
        a.set_market_platform("ios").unwrap(); // the rules of an iPhone
        let shot = dir.join(format!("{}.png", name));
        common::phone_shot(&fx.data, &fx.config, page, extra, &shot, a);
    }
}
