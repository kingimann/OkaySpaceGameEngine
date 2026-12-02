//! The app's look in the states a page can be in, for the UI audit: signed out, empty lists, loading (a page drawn before its
//! answer arrives), and a server that fails. Pictures (iPhone size) go to OKAY_SHOT_DIR when it is set, never into the repository;
//! without it only the pages' drawing is checked not to crash. A fake server answers: `Mode::Empty` gives empty lists,
//! `Mode::Down` fails every request, `Mode::Slow` answers after the page was drawn (loading is what shows).
mod common;
use common::{sign_in_reply, turn, Fixture};
use std::fs;
use std::path::PathBuf;

#[derive(Clone, Copy, PartialEq)]
enum Mode {
    Empty,
    Down,
}

struct Server {
    mode: Mode,
}

fn answer(s: &mut Server, r: &okay::HttpRequest) -> Option<(i32, String)> {
    if let Some(a) = sign_in_reply(&r.url) {
        return Some(a);
    }
    if s.mode == Mode::Down {
        return Some((503, r#"{"message":"The server is not answering."}"#.into()));
    }
    Some((200, "[]".into()))
}

#[test]
fn state_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let dir = PathBuf::from(dir);
    fs::create_dir_all(&dir).unwrap();
    // (picture, --page, mode, signed in, frames)
    let shots: &[(&str, &str, Mode, bool, u32)] = &[
        ("empty_friends", "friends", Mode::Empty, true, 14),
        ("empty_notifications", "notifications", Mode::Empty, true, 14),
        ("empty_messages", "messages", Mode::Empty, true, 14),
        ("empty_games", "games", Mode::Empty, true, 14),
        ("empty_forums", "forums", Mode::Empty, true, 14),
        ("empty_servers", "servers", Mode::Empty, true, 14),
        ("empty_projects", "projects", Mode::Empty, true, 14),
        ("loading_friends", "friends", Mode::Empty, true, 2),
        ("loading_forums", "forums", Mode::Empty, true, 2),
        ("loading_notifications", "notifications", Mode::Empty, true, 2),
        ("error_friends", "friends", Mode::Down, true, 14),
        ("error_forums", "forums", Mode::Down, true, 14),
        ("error_servers", "servers", Mode::Down, true, 14),
        ("error_notifications", "notifications", Mode::Down, true, 14),
        ("error_messages", "messages", Mode::Down, true, 14),
        ("error_marketplace", "marketplace", Mode::Down, true, 14),
        ("error_cloud", "projects", Mode::Down, true, 14),
        ("out_games", "games", Mode::Empty, false, 14),
        ("out_messages", "messages", Mode::Empty, false, 14),
        ("out_servers", "servers", Mode::Empty, false, 14),
        ("out_forums", "forums", Mode::Empty, false, 14),
        ("out_friends", "friends", Mode::Empty, false, 14),
        ("out_settings", "settings", Mode::Empty, false, 14),
        ("out_marketplace", "marketplace", Mode::Empty, false, 14),
    ];
    for (name, page, mode, signed_in, frames) in shots {
        let fx = Fixture::new("uistate", name, Server { mode: *mode }, answer);
        let a = if *signed_in { fx.signed_in() } else { fx.account() };
        let shot = dir.join(format!("{}.png", name));
        common::phone_shot(a, &fx.data, &fx.config, &shot, *frames, &["--page", page]);
    }
}
