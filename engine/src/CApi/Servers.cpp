// Engine C interface, the game servers (okay/CApi/okay.h okay_account_server*): the public listing
// (okay::Matchmaking::BrowseWith, game_sessions: the launcher's Multiplayer > Internet tab) with an okay://join link for each
// (okay::JoinLink), then the favourites and the servers played before that are not listed now (servers.cfg, the launcher's
// file, through shared/SavedServers.hpp); a ping of every server and who is playing on one, over the launcher's own UDP
// server query (okay::ServerQueryRound / PlayerQueryRound: started here and polled once a frame, so the app's one thread
// never waits). Moved out of Social.cpp (the server list) and extended; the people you blocked are left out. Our own code.
#include "AccountState.hpp"

#include "SavedServers.hpp"   // shared/: servers.cfg (favourites and history)
#include "okay/Net/JoinLink.hpp"
#include "okay/Net/Matchmaking.hpp"

#include <algorithm>
#include <string>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;
using okay::capi::ReadBlocks;
using okay::capi::ServerRow;

namespace {

std::filesystem::path SavedFile(const okay_account* a) { return a->config / "servers.cfg"; }

std::string LinkFor(const ServerRow& r, const std::string& room) {
    okay::JoinLink l;
    l.game = r.game; l.addr = r.address; l.room = room; l.name = r.name;
    l.players = r.players; l.maxPlayers = r.maxPlayers;
    l.needsPassword = r.password != 0;
    if (r.dedicated) l.target = "dedicated";
    return l.Format();
}

bool Valid(const okay_account* a, int index) { return a && index >= 0 && index < (int)a->servers.size(); }

}  // namespace

extern "C" {

int okay_account_servers_refresh(okay_account* a, const char* game) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) {
            a->servers.clear(); a->ping.reset(); a->pingRows.clear();
            return a->Say(OKAY_ERR_REFUSED, "Sign in to see game servers.");
        }
        ReadBlocks(a);
        const okay::savedservers::Lists saved = okay::savedservers::Load(SavedFile(a));
        const okay::capi::ReadWatch watch(a);
        const std::vector<okay::GameSession> listed = okay::Matchmaking::BrowseWith(*a->svc, game ? game : "");
        if (watch.Failed()) return watch.Error();   // the servers read before stay
        a->servers.clear();
        a->ping.reset(); a->pingRows.clear();
        for (const okay::GameSession& g : listed) {
            if (!g.hostId.empty() && a->blocked.count(g.hostId)) continue;
            ServerRow r;
            r.name = g.name.empty() ? g.hostAddr : g.name;
            r.game = g.game; r.map = g.map; r.region = g.region; r.host = g.hostId;
            r.address = g.hostAddr + ":" + std::to_string(g.port);   // as the launcher's list writes it (ServerInfo::Address)
            r.players = g.players; r.maxPlayers = g.maxPlayers; r.password = g.hasPassword; r.dedicated = g.dedicated;
            r.favorite = okay::savedservers::IsFavourite(saved, r.address) ? 1 : 0;
            r.lastPlayed = okay::savedservers::LastPlayed(saved, r.address);
            okay::JoinLink l;
            l.game = g.game; l.addr = r.address; l.room = g.room; l.name = g.name;
            l.players = g.players; l.maxPlayers = g.maxPlayers;
            l.needsPassword = g.hasPassword;
            if (g.dedicated) l.target = "dedicated";
            r.link = l.Format();
            a->servers.push_back(r);
        }
        // favourites and servers played before that are not listed now: their address, game and name as saved (a ping fills in
        // the rest when they answer)
        const std::string only = game ? game : "";
        auto addSaved = [&](const okay::savedservers::Saved& m) {
            if (!only.empty() && m.game != only) return;
            for (const ServerRow& r : a->servers)
                if (r.address == m.addr) return;
            ServerRow r;
            r.name = m.name.empty() ? m.addr : m.name; r.game = m.game; r.address = m.addr;
            r.listed = 0;
            r.favorite = okay::savedservers::IsFavourite(saved, m.addr) ? 1 : 0;
            r.lastPlayed = okay::savedservers::LastPlayed(saved, m.addr);
            r.link = LinkFor(r, "");
            a->servers.push_back(r);
        };
        for (const auto& m : saved.favs) addSaved(m);
        for (const auto& m : saved.hist) addSaved(m);
        return (int)OKAY_OK;
    });
}
int okay_account_server_count(okay_account* a) { return a ? (int)a->servers.size() : 0; }
int okay_account_server(okay_account* a, int index, okay_game_server_info* out) {
    if (!Valid(a, index) || !out) return Fail(OKAY_ERR_ARGUMENT, "no such server");
    const ServerRow& r = a->servers[(std::size_t)index];
    out->name = r.name.c_str(); out->game = r.game.c_str(); out->map = r.map.c_str(); out->region = r.region.c_str();
    out->address = r.address.c_str(); out->join_link = r.link.c_str(); out->host_id = r.host.c_str();
    out->players = r.players; out->max_players = r.maxPlayers; out->password = r.password; out->dedicated = r.dedicated;
    out->ping_ms = r.pingMs; out->ping_state = r.pingState; out->favorite = r.favorite; out->last_played = r.lastPlayed;
    out->listed = r.listed; out->auth = r.auth;
    return OKAY_OK;
}

int okay_account_servers_ping(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
#if defined(__EMSCRIPTEN__)
        return a->Say(OKAY_ERR_REFUSED, "Pings need the app on a phone or a computer (a browser cannot send them).");
#else
        std::vector<okay::QueryTarget> targets;
        a->pingRows.clear();
        for (std::size_t i = 0; i < a->servers.size(); ++i) {
            okay::QueryTarget t;
            if (!okay::SplitHostPort(a->servers[i].address, t.host, t.port)) { a->servers[i].pingState = OKAY_PING_NO_ANSWER; continue; }
            targets.push_back(t);
            a->pingRows.push_back(i);
            a->servers[i].pingState = OKAY_PING_WAITING;
        }
        a->ping.reset(new okay::ServerQueryRound());
        if (!a->ping->Start(targets, 1500, false)) {
            for (std::size_t i : a->pingRows) a->servers[i].pingState = OKAY_PING_NO_ANSWER;
            a->ping.reset(); a->pingRows.clear();
            return a->Say(OKAY_ERR, "The network could not be opened to ping the servers.");
        }
        return (int)OKAY_OK;
#endif
    });
}

int okay_account_servers_ping_poll(okay_account* a) {
    if (!a || !a->ping) return 0;
    return Guard([&] {
        const bool waiting = a->ping->Poll();
        const std::vector<okay::ServerInfo>& res = a->ping->Results();
        for (std::size_t k = 0; k < a->pingRows.size() && k < res.size(); ++k) {
            if (a->pingRows[k] >= a->servers.size()) continue;
            ServerRow& r = a->servers[a->pingRows[k]];
            const okay::ServerInfo& s = res[k];
            if (s.responded) {
                if (r.pingState != OKAY_PING_ANSWERED) {
                    r.pingState = OKAY_PING_ANSWERED;
                    r.pingMs = s.pingMs;
                    // the server's own answer is newer than the listing's heartbeat (as the launcher shows it)
                    if (!s.name.empty() && !r.listed) r.name = s.name;
                    if (!s.game.empty() && r.game.empty()) r.game = s.game;
                    if (!s.map.empty()) r.map = s.map;
                    r.players = s.players;
                    if (s.maxPlayers > 0) r.maxPlayers = s.maxPlayers;
                    r.password = s.password ? 1 : 0; r.dedicated = s.dedicated ? 1 : 0; r.auth = s.auth ? 1 : 0;
                    if (!r.listed) r.link = LinkFor(r, "");
                }
            } else if (!waiting) {
                r.pingState = OKAY_PING_NO_ANSWER;
            }
        }
        if (!waiting) { a->ping.reset(); a->pingRows.clear(); }
        return waiting ? 1 : 0;
    });
}

int okay_account_server_favorite(okay_account* a, int index, int on) {
    return Guard([&] {
        if (!Valid(a, index)) return Fail(OKAY_ERR_ARGUMENT, "no such server");
        ServerRow& r = a->servers[(std::size_t)index];
        okay::savedservers::Lists l = okay::savedservers::Load(SavedFile(a));
        if (okay::savedservers::IsFavourite(l, r.address) != (on != 0))
            okay::savedservers::ToggleFavourite(l, r.address, r.game, r.name);
        if (!okay::savedservers::Save(SavedFile(a), l)) return a->Say(OKAY_ERR, "Your favourites could not be saved on this device.");
        r.favorite = on ? 1 : 0;
        return a->Say(OKAY_OK, on ? "Added to favourites." : "Removed from favourites.");
    });
}

int okay_account_server_remember(okay_account* a, int index) {
    return Guard([&] {
        if (!Valid(a, index)) return Fail(OKAY_ERR_ARGUMENT, "no such server");
        ServerRow& r = a->servers[(std::size_t)index];
        okay::savedservers::Lists l = okay::savedservers::Load(SavedFile(a));
        okay::savedservers::Remember(l, r.address, r.game, r.name);
        if (!okay::savedservers::Save(SavedFile(a), l)) return Fail(OKAY_ERR, "servers.cfg could not be written");
        r.lastPlayed = okay::savedservers::LastPlayed(l, r.address);
        return (int)OKAY_OK;
    });
}

int okay_account_server_players(okay_account* a, int index) {
    return Guard([&] {
        if (!Valid(a, index)) return Fail(OKAY_ERR_ARGUMENT, "no such server");
        a->serverPlayers.clear();
        a->playersOf = a->servers[(std::size_t)index].address;
#if defined(__EMSCRIPTEN__)
        a->playersState = OKAY_PING_NO_ANSWER;
        return a->Say(OKAY_ERR_REFUSED, "Who is playing can be asked from a phone or a computer, not a browser.");
#else
        okay::QueryTarget t;
        a->playersAsk.reset(new okay::PlayerQueryRound());
        if (!okay::SplitHostPort(a->playersOf, t.host, t.port) || !a->playersAsk->Start(t.host, t.port, 1500)) {
            a->playersAsk.reset();
            a->playersState = OKAY_PING_NO_ANSWER;
            return a->Say(OKAY_ERR, "The server could not be asked who is playing.");
        }
        a->playersState = OKAY_PING_WAITING;
        return (int)OKAY_OK;
#endif
    });
}
int okay_account_server_players_poll(okay_account* a) {
    if (!a || !a->playersAsk) return 0;
    return Guard([&] {
        if (a->playersAsk->Poll()) return 1;
        a->playersState = a->playersAsk->Answered() ? OKAY_PING_ANSWERED : OKAY_PING_NO_ANSWER;
        a->serverPlayers = a->playersAsk->Players();
        a->playersAsk.reset();
        return 0;
    });
}
int okay_account_server_players_state(okay_account* a) { return a ? a->playersState : OKAY_PING_NONE; }
int okay_account_server_player_count(okay_account* a) { return a ? (int)a->serverPlayers.size() : 0; }
int okay_account_server_player(okay_account* a, int index, okay_server_player_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->serverPlayers.size()) return Fail(OKAY_ERR_ARGUMENT, "no such player");
    const okay::ServerPlayer& p = a->serverPlayers[(std::size_t)index];
    out->name = p.name.c_str(); out->score = p.score; out->seconds = p.seconds;
    return OKAY_OK;
}

}  // extern "C"
