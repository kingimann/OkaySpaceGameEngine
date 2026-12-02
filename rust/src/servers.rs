//! The game servers through the engine (okay.h's okay_account_server*): the public listing with join links, the favourites and
//! servers played before (servers.cfg, the launcher's file), a ping of every server and who is playing on one over the
//! launcher's own UDP server query, started and then polled once a frame so the app never waits. Every call is the launcher's
//! own C++ code (engine/src/CApi/Servers.cpp); this file only carries values across. Moved out of social.rs.

use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, ffi, text, Account, Result};
use std::os::raw::c_int;

/// Where a server's ping is.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum Ping {
    /// Not asked yet.
    #[default]
    None,
    Waiting,
    /// It answered in this many milliseconds.
    Ms(i32),
    NoAnswer,
}

/// A game server from the public listing, or a saved one (a favourite or played before) not listed now.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct GameServer {
    pub name: String,
    pub game: String,
    pub map: String,
    pub region: String,
    /// "host:port".
    pub address: String,
    /// okay://join?... for [`crate::Launcher::join`].
    pub join_link: String,
    /// The hosting account's id (for report and block; "" when the server did not say).
    pub host_id: String,
    pub players: i32,
    pub max_players: i32,
    pub password: bool,
    pub dedicated: bool,
    pub ping: Ping,
    pub favorite: bool,
    /// When I last joined it (unix seconds; 0 = never).
    pub last_played: i64,
    /// In the public listing now (false: saved only).
    pub listed: bool,
    /// Only signed-in OkaySpace accounts may join.
    pub auth: bool,
}

/// Someone playing on a server.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct ServerPlayer {
    pub name: String,
    pub score: i32,
    /// How long they have played this session.
    pub seconds: f32,
}

zeroed_default!(ffi::okay_game_server_info, ffi::okay_server_player_info);

impl Account {
    /// Read the public server list ("" = every game), then the saved servers not listed now.
    pub fn refresh_servers(&mut self, game: &str) -> Result<()> {
        let g = cstr(game);
        check(unsafe { ffi::okay_account_servers_refresh(self.ptr, g.as_ptr()) })
    }
    pub fn servers(&self) -> Vec<GameServer> {
        let p = self.ptr;
        list(
            unsafe { ffi::okay_account_server_count(p) },
            |i, out: &mut ffi::okay_game_server_info| unsafe { ffi::okay_account_server(p, i, out) },
            |s| GameServer {
                name: text(s.name),
                game: text(s.game),
                map: text(s.map),
                region: text(s.region),
                address: text(s.address),
                join_link: text(s.join_link),
                host_id: text(s.host_id),
                players: s.players,
                max_players: s.max_players,
                password: s.password != 0,
                dedicated: s.dedicated != 0,
                ping: match s.ping_state {
                    ffi::OKAY_PING_WAITING => Ping::Waiting,
                    ffi::OKAY_PING_ANSWERED => Ping::Ms(s.ping_ms),
                    ffi::OKAY_PING_NO_ANSWER => Ping::NoAnswer,
                    _ => Ping::None,
                },
                favorite: s.favorite != 0,
                last_played: s.last_played,
                listed: s.listed != 0,
                auth: s.auth != 0,
            },
        )
    }
    /// Start pinging every server; then [`Account::poll_pings`] once a frame.
    pub fn ping_servers(&mut self) -> Result<()> {
        check(unsafe { ffi::okay_account_servers_ping(self.ptr) })
    }
    /// Read the answers that came in; true while more are awaited.
    pub fn poll_pings(&mut self) -> bool {
        unsafe { ffi::okay_account_servers_ping_poll(self.ptr) == 1 }
    }
    /// The server at `index` in [`Account::servers`] into my favourites (or out of them).
    pub fn favorite_server(&mut self, index: usize, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_account_server_favorite(self.ptr, index as c_int, on as c_int) })
    }
    /// Put it at the top of the servers played before (when joining).
    pub fn remember_server(&mut self, index: usize) -> Result<()> {
        check(unsafe { ffi::okay_account_server_remember(self.ptr, index as c_int) })
    }
    /// Ask who is playing on the server at `index`; then [`Account::poll_server_players`] once a frame.
    pub fn ask_server_players(&mut self, index: usize) -> Result<()> {
        check(unsafe { ffi::okay_account_server_players(self.ptr, index as c_int) })
    }
    /// True while waiting for the answer.
    pub fn poll_server_players(&mut self) -> bool {
        unsafe { ffi::okay_account_server_players_poll(self.ptr) == 1 }
    }
    /// The answer: `None` while waiting or when the server did not answer.
    pub fn server_players(&self) -> Option<Vec<ServerPlayer>> {
        let p = self.ptr;
        if unsafe { ffi::okay_account_server_players_state(p) } != ffi::OKAY_PING_ANSWERED {
            return None;
        }
        Some(list(
            unsafe { ffi::okay_account_server_player_count(p) },
            |i, out: &mut ffi::okay_server_player_info| unsafe { ffi::okay_account_server_player(p, i, out) },
            |x| ServerPlayer { name: text(x.name), score: x.score, seconds: x.seconds },
        ))
    }
    /// Where the question about who is playing is (waiting, answered or not answered).
    pub fn server_players_state(&self) -> Ping {
        match unsafe { ffi::okay_account_server_players_state(self.ptr) } {
            ffi::OKAY_PING_WAITING => Ping::Waiting,
            ffi::OKAY_PING_ANSWERED => Ping::Ms(0),
            ffi::OKAY_PING_NO_ANSWER => Ping::NoAnswer,
            _ => Ping::None,
        }
    }
}
