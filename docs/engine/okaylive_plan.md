# OkayLive: stream overlay games (plan)

> **What this is:** The plan for OkayLive, so OkaySpace users can make small games that sit on top of a livestream and
> that viewers play through chat and stream events. Internal record (rule 5). Round 1 is built; see section 7.
>
> **Status:** round 1 of 7 built (branch `claude2/okaylive-1`): events, simulator, command parser, cooldowns, viewer
> table, hub; pure logic, tested on Linux, nothing a person can use yet. Owner approved the feature on 2026-11-29 ("yes").
> Plan branch `claude2/okaylive-plan`.
>
> **Last checked:** 2026-11-29, against `origin/main` at `c30d99769`. The platform facts in section 3 are written from
> memory of the platforms' public documentation. This session could not reach `dev.twitch.tv`, `developers.google.com` or
> `docs.kick.com` (the network blocks them), so every number there is **unverified** and is checked again against the
> live docs at the start of the round that uses it.

## 1. What OkayLive is

A streamer adds a small game to their stream in OBS (or a similar program). The game runs as a strip, a banner or a
full transparent layer over the stream picture. Viewers play it without installing anything: they type commands in chat
(`!join`, `!jump`, `!vote 2`) or use stream events (follow, sub, bits, channel points, raid). The streamer plays nothing;
the game reads the chat and reacts.

Examples:

- **Chat-controlled mini-games:** a jumping character on a strip at the bottom; every `!jump` makes it jump.
- **Marble race:** each viewer who types `!join` gets a marble with their name; the race starts after a countdown.
- **Viewer avatars:** a banner where each chatter's little character walks around and says their message in a bubble.
- **Boss fight:** a boss loses health on every `!attack`; bits or subs do big hits; a raid brings a wave of helpers.
- **Polls:** `!vote 1` / `!vote 2` fills bars on screen; the result changes what happens next in the game.

The OkaySpace user (the "creator") makes the game in the editor. The streamer runs it. Often they are the same person.

## 2. What exists today

| Area | Status | Where | Notes |
|---|---|---|---|
| HTTP client | **Exists** | `engine/include/okay/Platform/NativeHttp.hpp`, `NativeFetch.hpp`, `OwnHttp.hpp`, `OwnHttpNet.hpp`; `docs/platform/own_http.md` | WinHTTP on Windows, our own HTTP/1.1 client on Linux. Enough for Twitch Helix calls and YouTube polling as they are. |
| TLS | **Exists (platform's)** | `OwnHttpNet.hpp` (system OpenSSL loaded at run time on Linux); WinHTTP on Windows | We do not write TLS (rule 18). WebSockets must reuse these. |
| WebSocket client | **Missing** | none | No WebSocket code anywhere. `OwnHttp.hpp` refuses a `101` answer on purpose (`tests/test_own_http.cpp` line 142). `engine/src/Browser/Script.cpp` hides `WebSocket` from page scripts (sandbox). |
| SHA-1 (WebSocket handshake check) | **Missing** | none | Needed only to check `Sec-WebSocket-Accept` (RFC 6455). Not a security use, but see risk R2. `engine/include/okay/Core/Base64.hpp` exists for the key. |
| IRC / line protocol parser | **Missing** | none | Nothing parses IRC. Small: written from RFC 1459/2812 and the IRCv3 message-tags spec. |
| Multiplayer events (`net.on`) | **Exists, reusable pattern** | `engine/src/Scripting/OkayScriptVM_Network.cpp`, `engine/src/Net/NetworkManagerEvents.cpp` (`CallEventArgs("net_event:" + name, ...)`) | The way a named event reaches OkayScript and visual scripts. OkayLive copies the pattern (not the code path): `live.on("join", fn)`. |
| Visual script event nodes | **Exists, reusable pattern** | `editor/VisualScriptModel.hpp` (`OnNetworkEvent` with an event-name field), `editor/VisualScriptPlaceRules.hpp` ("Network Events" group), `editor/VisualScriptCategories.hpp`, `VisualScriptNames.hpp`, `VisualScriptNodeDocs.inc` | A new "Stream Events" group goes beside "Network Events" with the same row shape. |
| New Project templates | **Exists** | `shared/ProjectCreate.hpp` (`okayproj::Templates()`), `editor/TemplateTable.hpp`, `tests/test_templates_work.cpp`, `docs/process/templates_check.md` | Adding a template is four rows that a test keeps in step. |
| Build Settings targets | **Exists** | `editor/BuildSettingsModel.hpp` (Desktop, Web, Android, Server, Xbox), `editor/BuildGame.cpp` | No new target needed: an overlay is a Desktop (or Web) game with overlay settings. |
| Web export (OBS Browser Source) | **Partial** | `scripts/build-web.sh`, `scripts/web_package.py`, `platform/web/shell.html`, `platform/web/okay_web.js`, `engine/src/Platform/WebBackend.cpp`, `editor/WebRun.cpp` | Works in CI's headless Chromium. But: the canvas is made opaque (`at.alpha = EM_FALSE`, `WebBackend.cpp` line 334) and the page paints black behind it (`#okay-stage { background: #000 }` in `shell.html`); the page refuses `file://`; the 3D view is the software renderer on the web; the editor cannot run Emscripten itself. |
| Borderless, always-on-top window | **Exists (Windows)** | `engine/include/okay/Platform/Platform.hpp` (`WindowDesc::borderless`, `SetBordered`, `SetAlwaysOnTop`), `engine/src/Platform/OwnWin32.cpp` lines 204, 358 | Always-on-top is Windows only (not Linux, not web). |
| Per-pixel transparent window | **Missing** | none | `GLAttributes` has no alpha bits; no layered window or DWM blur-behind code. A plain colour background (chroma key) works today with no engine change. |
| Game UI for overlays | **Exists** | `docs/feature_map/12-ingame-ui.md` (canvas, anchors, text, panels, progress bars, data binding 12.13), `engine/include/okay/UI/` | Name labels, bars, speech bubbles are all doable with what is there. |
| Credential storage for tokens | **Partial** | `engine/include/okay/Platform/Account/AccountService.hpp` (`SaveSession`, `session.txt`), `AccountDetail.hpp` (`WriteFileAtomic`) | The launcher keeps its own sign-in in `session.txt` in the config folder, protected on disk since `claude2/session-file-protect` (DPAPI on Windows, owner-only `0600` on Linux and macOS: `detail::WriteSecretFile` / `ReadSecretFile`, `docs/online/accounts.md`). OkayLive can reuse those helpers for its own token file (round 5). |
| Chat display helpers | **Partial, launcher only** | `launcher/ChatText.hpp/.cpp` (emoji shortcodes, markup), `launcher/main.cpp` chat poller | The launcher's own chat (Supabase, polled). Not a stream chat. The text formatting could move to `shared/` later if overlays want it; not needed for round 1. |
| Moderation | **Partial, different job** | `shared/MemberModeration.hpp` | Kick/ban for launcher servers. Not reusable for stream chat; no banned-word filter exists in the engine. |
| Live Updates | **Exists, not related** | `docs/design/live_updates.md`, `shared/ContentLiveConfig.hpp` | Downloadable content. **Name clash:** its config files already use the extension `.okaylive` and header `okay-live 1`. See section 8, D1. |
| Streamer / Twitch / YouTube features | **Missing** | only profile links in `launcher/PublicProfilePage.hpp` | Nothing talks to any stream platform. |

## 3. Platforms and their documented APIs

All of this is done with our own code over plain web APIs (rule 19a): no Twitch, YouTube, Kick or StreamElements SDKs,
no tmi.js, no wrappers. Numbers are from memory and **unverified** (see the top of the page).

### 3.1 Twitch chat (IRC over a WebSocket)

- **Address:** `wss://irc-ws.chat.twitch.tv:443`. Text frames, one or more IRC lines each, lines end in CR LF.
- **Read-only without a token:** connect with `NICK justinfan<random digits>` and any `PASS`, then `JOIN #channel`.
  This is widely used and appears in Twitch's examples, but check it is still documented before round 2. It reads chat
  only and cannot send.
- **With a token** (scopes `chat:read`, plus `chat:edit` to send): `PASS oauth:<token>`, `NICK <login>`.
- **Capabilities:** `CAP REQ :twitch.tv/tags twitch.tv/commands` gives display names, badges (broadcaster, moderator,
  subscriber, VIP), colours, user ids and message ids as IRCv3 tags.
- **Keep alive:** answer every `PING` with `PONG` and the same text. A `RECONNECT` command means: open a new connection
  soon. If nothing arrives for about 5 minutes, treat the link as dead.
- **Rate limits (sending):** about 20 messages per 30 seconds for a normal account, 100 per 30 seconds when the account is
  a moderator or the broadcaster; `JOIN` about 20 per 10 seconds. Going over gets the account muted for a while. OkayLive
  sends at most one reply per few seconds and queues the rest (or drops them).
- **Direction of travel:** Twitch now steers chat bots toward EventSub (`channel.chat.message`) and the Helix
  "Send Chat Message" endpoint. IRC still works and is the only way with no token. Plan: IRC for anonymous reading;
  EventSub chat as an option once round 5 exists.

### 3.2 Twitch EventSub over a WebSocket (follows, subs, bits, channel points, raids)

- **Address:** `wss://eventsub.wss.twitch.tv/ws`. The first message is `session_welcome` with a session id and a
  keep-alive time. The client must create its subscriptions within about 10 seconds with
  `POST https://api.twitch.tv/helix/eventsub/subscriptions` (transport `websocket`, the session id), or Twitch closes it.
- **Token:** a **user access token** of the streamer (an app token is not allowed for WebSocket transport), and a
  **Client-Id** header.
- **Events and scopes:** follow `channel.follow` v2 (`moderator:read:followers`); subs `channel.subscribe`,
  `channel.subscription.gift`, `channel.subscription.message` (`channel:read:subscriptions`); bits `channel.cheer`
  (`bits:read`); channel points `channel.channel_points_custom_reward_redemption.add` (`channel:read:redemptions`);
  raid `channel.raid` (no scope); chat `channel.chat.message` (`user:read:chat`).
- **Keep alive and reconnect:** `session_keepalive` messages come when nothing else does; if neither arrives within the
  keep-alive time, reconnect. `session_reconnect` gives a new URL: connect to it, wait for its welcome, then close the
  old one (subscriptions move over by themselves). `revocation` means a subscription was removed (token lost a scope).
- **Limits:** a few WebSocket connections per user token per Client-Id (about 3), a limit of subscriptions per
  connection (about 300) and a total "cost" limit. One connection is enough for an overlay.
- **Duplicates:** Twitch may send a message twice; drop repeats by `message_id`. Ignore messages older than about
  10 minutes (`message_timestamp`).
- **Token checks:** Twitch asks apps to validate tokens (`GET https://id.twitch.tv/oauth2/validate`) at start and about
  once an hour, and to stop using a token that fails.

**The user-side setup (no secret is ever shipped):**

1. The creator registers an application in the Twitch developer console (free), as a **public** client, and gets a
   **Client ID**. The Client ID is not secret. A client secret is never asked for, stored or shipped.
2. The creator types the Client ID into the game's OkayLive settings in the editor (it is saved in the project).
3. When the streamer runs the game, they press "Connect Twitch". The game uses the **Device Code** flow
   (`POST https://id.twitch.tv/oauth2/device`, then poll `.../oauth2/token`): it shows a short code and the address to
   type it in; the streamer approves the listed scopes in their own browser. This flow needs no secret and no local web
   server. (Fallback if Device Code is not allowed for public clients when we check: the implicit flow with a
   `http://localhost` redirect caught by a tiny loopback listener like `editor/WebRun.cpp`.)
4. The token is stored on the streamer's PC only (round 5, section 4.6), never in the project, the build or a log.

### 3.3 YouTube Live chat

- **Read:** `GET https://www.googleapis.com/youtube/v3/liveChat/messages?liveChatId=...&part=snippet,authorDetails`.
  The `liveChatId` comes from `videos.list` (`liveStreamingDetails.activeLiveChatId`, works with an API key for a public
  stream) or `liveBroadcasts.list?mine=true` (OAuth).
- **Polling, not a socket:** each answer carries `nextPageToken` and `pollingIntervalMillis`; we must wait at least that
  long before the next call.
- **Events:** chat messages; Super Chats and Super Stickers; new members (`newSponsorEvent`) and membership gifts come
  as special message types in the same list. Follows ("subscribe" on YouTube) are **not** in the list.
- **Key or token:** an **API key** (creator's own Google Cloud project, YouTube Data API v3 enabled) is enough to read a
  public stream. **OAuth** (`youtube.readonly`; `youtube.force-ssl` to send) is needed for `mine=true` and for sending.
  For OAuth from a desktop, Google's documented choices are the loopback redirect with PKCE or the limited-input device
  flow (check which scopes the device flow allows).
- **Quota:** the default is 10,000 units per day per Google project. A `liveChatMessages.list` call costs a few units
  (about 5) and sending costs about 50. Polling every 5 seconds for a 3-hour stream is about 2,000 calls, which uses all
  or most of a day's quota. OkayLive shows the units used and slows polling before the quota runs out.

### 3.4 Kick

From memory, Kick published a developer API in 2025 (OAuth, a "send chat message" endpoint, and events such as chat
messages, follows and subs delivered by **webhooks** to a public HTTPS address). A desktop overlay has no public
address, so it cannot receive those webhooks without a server of ours in between. The live chat socket that Kick's own
site uses is not documented. **Decision: Kick is not supported until there is a documented way for a desktop program to
receive chat and events** (or the owner decides to run a webhook relay, see D4). We do not read the undocumented socket
or scrape pages. Unverified: `docs.kick.com` could not be reached from here.

### 3.5 Rules for every platform

- **Be polite on the wire:** obey each platform's rate limits, keep-alive and reconnect messages. Reconnect with a
  growing wait (1 s, 2 s, 4 s ... up to about 2 minutes, with some randomness), never a tight loop.
- **No spam:** the game never sends chat on its own in a loop. Replies are off by default, need a token, are capped
  (for example one per 5 seconds, and never more than the platform allows), and the creator chooses the text.
- **Respect the platforms' terms and community rules:** no fake viewers, no fake engagement, no collecting viewer data
  for other uses, no rewards that break a platform's rules on paid features (bits, Super Chats). The editor shows a
  one-line reminder with links to each platform's developer terms when a creator turns a platform on.

## 4. Architecture

### 4.1 One connector layer: `okay::stream` (product name OkayLive)

The code namespace is **`okay::stream`** (files `engine/include/okay/Stream/`), not `okay::live`, because "live" is
already Live Updates (`okay::liveupdates`, `.okaylive` files); a second "live" in code would confuse search and people.
The product name stays **OkayLive** (D1). Header-first, pure logic with no sockets where possible, so it is tested on Linux.

- `StreamEvents.hpp` — the one event model:
  - `ChatMessage { platform, channel, userId, displayName, text, badges (broadcaster, moderator, vip, subscriber),
    color, messageId, Command cmd }`
  - `Follow { user }`, `Sub { user, tier, months, isGift, giftCount }`, `Cheer { user, amount (bits or money in
    cents + currency), text }`, `Redemption { user, rewardId, rewardTitle, input }`, `Raid { fromUser, viewers }`
  - `Status { provider, state (connecting, connected, reconnecting, failed), reason }` so the game and the editor can show
    "Twitch chat: connected".
  - Every event carries a `when` time and a de-dup id.
- `StreamProvider.hpp` — the interface each platform implements: `Start(settings)`, `Stop()`, `Poll(out events)`,
  `CanSend()`, `Send(text)`. Providers run their network on a worker and hand events over through a queue; the game reads
  them once a frame on the main thread (the same "polled once a frame" style as `editor/WebRun.cpp`).
- Providers: `SimProvider` (round 1), `TwitchChatProvider` (round 2), `TwitchEventSubProvider` (round 5),
  `YouTubeChatProvider` (round 6).
- `StreamHub` — owns the providers, merges their events, runs the command parser, cooldowns, moderation and the viewer
  table, then hands events to scripts.

### 4.2 Simulator provider

`SimProvider` makes every event with no account and no network: from the editor's test panel, from a script
(`live.fake_chat("bob", "!jump")`), or from a scripted list (for example "50 viewers join over 10 seconds, then random
`!jump`"). Tests use it, the template uses it by default, and a game with no platform set up still runs.

### 4.3 Command parser and cooldowns

- A command is a message whose first word starts with the prefix (default `!`). `!vote 2 now` gives name `vote` and
  arguments `["2", "now"]`. Names are matched without case. Unicode look-alikes are not folded (kept simple).
- Commands are registered by the game (`live.command("jump")`); anything else is plain chat.
- Cooldowns: per command for everyone (for example `!boss` once per 10 s), per viewer per command (`!jump` once per 2 s
  per viewer), and a global cap of handled commands per second so a raid cannot flood the game.
- Mods-only and broadcaster-only commands by badge.

### 4.4 Per-viewer state

`ViewerTable`: viewer id to `{ displayName, firstSeen, lastSeen, data (key/value for the game), object (the avatar the
game spawned) }`. Helpers: `live.viewer_object(id)`, a maximum viewer count (oldest idle ones leave first), and "left"
after a set idle time. This is what marble races and avatar banners are built on.

### 4.5 Moderation hooks

- Ignore list (bots such as the streamer's other bots; by name or id).
- Banned words list for **what the overlay shows** (names and bubbles): a hit shows the message hidden or skips it. We do
  not ship a word list (rule 19a: no third-party data); the creator or streamer types their own.
- Mods-only commands; a "clear all viewers" and "pause the game" command for mods.
- Display names are drawn as plain text (no markup, no links, length capped), so a viewer cannot inject formatting.

### 4.6 Privacy and tokens

- Show display names only. Do not show or store user ids, emails or anything else beyond what the event needs.
- Keep viewer data in memory for the session only. Saving (for example a season leaderboard) is off by default; the
  creator must turn it on, and then only display name, platform id and the game's own numbers are saved, locally.
- Tokens: entered or approved by the streamer at run time, stored on that PC only, in a file of its own beside the
  launcher's config (not in the project, not in the build, never logged, never sent anywhere but the platform it is for).
  On Windows, wrap the file with the system's per-user data protection (DPAPI, part of Windows, not a library) — that is
  a platform service like WinHTTP, not our own crypto. A "Disconnect" button deletes the token and asks the platform to
  revoke it. `session.txt` already does this (`detail::WriteSecretFile`); OkayLive's file can use the same helper.
- Nothing is sent to OkaySpace's servers. No analytics.

## 5. Engine side

- **"Stream Overlay" template** (`okayproj::Templates()`, `editor/TemplateTable.hpp`, `tests/test_templates_work.cpp`):
  a 2D scene, 1920x200 banner by default (a 1920x1080 full layer as a setting), background set to the overlay colour
  (section 6), the `StreamHub` set to the simulator, and a tiny ready-made game: viewers type `!join` and a name label
  bounces along the strip; `!jump` makes it jump.
- **Visual script nodes**, a new "Stream Events" group, plain names:
  - events: "When a viewer types a command" (field: the command, for example `join`), "When a chat message arrives",
    "When someone follows", "When someone subscribes", "When someone cheers bits", "When a reward is redeemed"
    (field: reward name), "When a raid arrives";
  - values: "Viewer's name", "Command words", "Bits amount", "Viewer count";
  - actions: "Give viewer an object", "Viewer's object", "Send chat reply" (optional; marked "needs a token").
  Rows go in `VisualScriptModel.hpp`, `VisualScriptNames.hpp`, `VisualScriptPlaceRules.hpp`, `VisualScriptNodeDocs.inc`,
  following the `OnNetworkEvent` rows.
- **OkayScript API** (beside `net.*`, same style): `live.on("command:join", fn)`, `live.on("follow", fn)`,
  `live.on("sub", fn)`, `live.on("cheer", fn)`, `live.on("redeem", fn)`, `live.on("raid", fn)`, `live.on("chat", fn)`;
  `live.command(name, {cooldown, perViewer, modsOnly})`; `live.reply(text)`; `live.viewers()`; `live.status()`;
  `live.fake_chat(name, text)`. C# and Lua get the same names later through their existing bindings.
- **Editor test panel** ("Stream Test", under View): type a name and a message and press Send; buttons for Follow, Sub,
  Cheer 100, Redeem, Raid 50; a "crowd" slider that sends random commands; a log of what the game received and what the
  cooldowns or moderation dropped; and the connection status of each real provider.

## 6. Output to OBS

| | A. Web export as a Browser Source | B. Native window, captured |
|---|---|---|
| How | OBS "Browser" source pointed at the game's page; OBS draws the page with a transparent background | The Windows player in a borderless window; OBS "Game Capture" or "Window Capture" |
| Transparency | Real alpha, once we change `WebBackend.cpp` (`alpha = EM_TRUE`, clear to alpha 0) and `shell.html` (no black stage behind the canvas) | Today: a chroma-key colour (for example pure green or magenta) and OBS's Chroma Key filter. Real alpha later needs alpha in the GL context plus a layered/DWM window, and Game Capture's "allow transparency" |
| Works today? | Partly: the web player runs in Chromium in CI but is not tried in OBS; refuses `file://` (needs a local server); 3D is software-drawn on the web | Yes: borderless window, always-on-top (Windows) and the clear colour exist |
| Network from inside | Browser WebSocket and `fetch` (from `okay_web.js`, our own code) | WinHTTP (Windows) |
| Tokens | Hard to keep safe in a page; URL parameters leak in OBS scene files | Stored per user on the PC (section 4.6) |
| Streamer setup | Paste one URL, size it in OBS; nothing on the desktop | Run a program, keep its window open (it can sit behind other windows with Game Capture) |

**Recommendation: B (native window with a chroma-key background) is the default for the first release**, because it
works in the Windows release today, keeps tokens safe and uses the network code we have. A is the better long-term
experience for streamers (one URL, real transparency, the way most overlay tools work), so it is planned as an extra
in round 4 (transparent web canvas and a "serve on localhost" mode in the exported player), not as the default until it
has been tried in real OBS on Windows.

## 7. Rounds

Each round is one PR with its own tests (no try-it write-ups, rule 4a), precheck before push (rule 7a), and the
feature map, `docs/status/UNFINISHED.md` and `STATUS.md` updated in the same PR. Each new file names what it was written
from (rule 19a).

1. **Event model, simulator, command parser.** `okay::stream` events, `StreamProvider`, `SimProvider`, `StreamHub`,
   command parser, cooldowns, viewer table, moderation filter. Tests: parsing (prefix, case, arguments, empty, very long,
   control characters), cooldown timing with a fake clock, viewer join/leave, banned words, de-dup.
   **Done (branch `claude2/okaylive-1`, 2026-11-29).** Module `stream` (`engine/modules/stream/module.okaymodule`),
   `engine/include/okay/Stream/` and `engine/src/Stream/`: `StreamEvents` (the model, with emote ranges), `StreamText`
   (clean text, safe names, simple case folding), `StreamProvider`, `SimProvider` (scripts, seeded crowds with okay::Rng,
   status drops), `StreamCommands` (parser, `CommandBook` with aliases, cooldowns, roles, a global token-bucket cap and a
   per-viewer rate limit), `StreamModeration` (ignore list, banned words), `ViewerTable` (session handles, idle leave,
   maximum count) and `StreamHub` (the dispatcher: de-dup per source, listeners by hook in the `net.on` style, built-in
   moderator pause/resume/clear, replies off by default and capped). Tests `okaylive_events`, `okaylive_sim`,
   `okaylive_parser`, `okaylive_rules`, `okaylive_viewers`, `okaylive_hub`, `okaylive_stress` (100,000 messages).
   Choices made here: moderators and the broadcaster skip the flood limits (not the cooldowns, unless a command says so);
   a hidden (banned-word) message still runs its command unless the banned word is in the command's words; paid events
   are never dropped for words, only hidden; de-dup ids are kept per provider. Not done in round 1: nothing fills emote
   ranges yet (round 2), `persistViewers` has no save code, the script and node hooks are only names
   (`VisualEntryName`, `ScriptFunctionName`) until round 3.
2. **Twitch chat read, anonymous.** Our own WebSocket client from RFC 6455 (handshake, masking, framing,
   ping/pong, close; pure layer plus a POSIX transport over `OwnHttpNet.hpp`'s TLS, and WinHTTP's built-in WebSocket
   calls on Windows), SHA-1 from FIPS 180-4 for the accept check (risk R2), an IRC line parser from RFC 1459/2812 and
   the IRCv3 message-tags spec, `TwitchChatProvider`. Tests against a local fake WebSocket/IRC server written in the
   test (plain sockets, like `tests/test_own_http_download.cpp`): tags, PING, RECONNECT, a dropped link with back-off,
   hostile frames (huge length, bad masking, fragmented control frames). The Windows WinHTTP path is unverified until run
   on Windows.
3. **Scripts and the test panel.** OkayScript `live.*`, the visual-script "Stream Events" nodes, the editor "Stream
   Test" panel. Tests: scripts receive simulator events; node rows pass the existing visual-script table checks.
4. **Stream Overlay template and output.** The template (four rows plus its builder and test), overlay settings
   (banner size, chroma-key colour, always on top, no frame), and the web player's transparent mode (canvas alpha, no
   black stage, a local-serve option). Tests: template test, settings saved and loaded, web pure tests.
5. **Twitch EventSub with the streamer's token.** Device Code sign-in, token store (DPAPI on Windows), validation
   every hour, `TwitchEventSubProvider` (welcome, subscribe in time, keep-alive, reconnect URL, revocation, de-dup),
   optional "Send chat reply" through Helix with the rate cap. Tests against a local fake EventSub server and a fake
   token endpoint.
6. **YouTube Live chat.** `YouTubeChatProvider`: API key or OAuth, `liveChatId` lookup, polling that obeys
   `pollingIntervalMillis`, quota counter and slow-down, Super Chat and membership mapping. Tests with recorded-shape
   JSON answers from a local fake server (written by hand from the API reference, not copied from real users' data).
7. **Polish and sample games.** Moderation UI, cooldown tuning, two shipped examples (`examples/okaylive/marble_race`,
   `examples/okaylive/avatar_banner`) built by `scripts/build-windows-dist.sh`, and a check that the template and samples
   run on the simulator in CI.

## 8. Owner decisions (defaults used until told otherwise)

- **D1. The name "OkayLive".** Default: **yes**. `docs/engine/okay_names.md` is not on main yet (it is in PR #1450), so
  it is noted here instead and added there once that file lands. Note the clash: Live Updates already uses `.okaylive`
  files and `okay::liveupdates`; OkayLive therefore uses `okay::stream` in code and never the `.okaylive` extension.
  (If the owner prefers, the product could be "OkayStream" instead; default stays OkayLive.)
- **D2. Which platforms first.** Default: **Twitch (chat, then EventSub), then YouTube.** Kick waits for a documented
  desktop-friendly API.
- **D3. Shared Twitch Client ID from OkaySpace, or each creator registers their own.** Default: **each creator
  registers their own** public client and types its Client ID in. Nothing secret is ever shipped. (A shared OkaySpace
  Client ID would be easier for beginners, but every game made with OkaySpace would share one app's limits and one
  app's standing with Twitch, and Twitch would see OkaySpace as the developer of every user's game.)
- **D4. A webhook relay for Kick (and maybe EventSub without a running PC).** Default: **no relay**; nothing runs on
  our servers for OkayLive.
- **D5. Default output.** Default: **native window with chroma key** (section 6); browser source as an option.

## 9. Risks

- **R1. Platform API changes.** Twitch, Google and Kick change endpoints, scopes and limits. Each provider keeps its
  addresses and limits in one table, the fake-server tests pin the message shapes we expect, and each round starts by
  checking the live docs. An unknown message type is logged once and ignored, never a crash.
- **R2. Our own SHA-1.** The WebSocket handshake check needs SHA-1. It protects nothing (TLS does that), so it is not a
  crypto replacement under rule 18, but it is a hash; it is written from FIPS 180-4, tested with the standard's own test
  vectors, and named as "not for security" in its header. On Windows, WinHTTP does the handshake and we do not need it.
- **R3. Token security.** A leaked token lets someone read or post as the streamer. Tokens: smallest scopes, stored
  per user on the PC (DPAPI on Windows), never in the project, build, logs or crash reports (`shared/CrashScrub.hpp`
  already scrubs secrets; add the token patterns), validated hourly, revoked on Disconnect.
- **R4. Abuse and spam.** Raids and bots can flood commands; viewers can send hateful names. Global command cap,
  per-viewer cooldowns, ignore list, banned words for what is drawn, mods-only controls, max viewer count, and replies
  off by default with a hard rate cap.
- **R5. Platform terms.** A game that rewards paid actions or posts automatically can break a platform's rules. The
  reminder in the editor, replies off by default, and no fake engagement features. We cannot check every creator's game.
- **R6. Web output unknowns.** The web player has not been tried in OBS's browser; WebGL 2 inside OBS on Windows is
  unverified. This is why it is not the default.
- **R7. Unverified facts.** Section 3 was written without reaching the platforms' sites from here. Wrong numbers would
  show up in round 2, 5 and 6 tests against the real services, which only the owner (or a session with those hosts
  allowed) can run.
