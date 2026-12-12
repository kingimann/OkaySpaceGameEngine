# What OkayScript needs for OpenWar (2026-12-12)

Internal record. Owner, 2026-12-12: "see what okayscript is missing for openwar and add it to okayscript".

OpenWar (repository `kingimann/OpenWar`, branch `claude/lucid-feynman-6ffbql`, read at its head on 2026-12-12) is a
browser-based multiplayer strategy game on the real world map (OpenStreetMap). Its server is OkayScript; its database is
Supabase (PostgreSQL + PostGIS, reached over TLS). This page lists every OkayScript capability its server uses, works
around or will need for the planned features, with its state and who builds it. Branch of this work:
`claude/okayscript-openwar-needs`. Rows move into the capability tracker (`docs/design/okayscript_capabilities.md`)
when that page lands on main.

Read for this: OpenWar's `README.md`, `docs/OKAYSCRIPT_GAPS.md` (its own list of 16 gaps), `docs/HANDOFF.md`,
`server/main.okay`, `server/import.okay`, `server/lib/{pg,migrate,web,num,jsonbody}.okay`,
`server/game/{app,api,auth,economy,map,osm,property,territory}.okay`, the migrations and the Rust `gateway/`.

States: **Exists** (works today; the file and test named), **Worked around** (OpenWar has its own code or an outside
program for it; the OpenWar file named), **Missing**. Owners are the branches claimed on issue #422 on 2026-12-12;
**this branch** means `claude/okayscript-openwar-needs` builds it here.

## 1. What the server uses today

| Capability | State | Where | Owner |
|---|---|---|---|
| TCP server and client, keep-alive HTTP/1.1 server and client | Exists | `okay.net`, `okay.http` (`run/http_*`) | (claude/okayscript-web extends) |
| Threads, channels, shared values, atomics | Exists | `okay.thread`, `okay.sync` (`run/thread_*`, `run/sync_*`) | — |
| Environment variables, args, sleep, clocks | Exists | `okay.os` | — |
| Files: read whole, write | Exists | `okay.fs` | — |
| JSON read/write, dynamic values | Exists, not on threads | `okay.json`, `okay.dynamic`; OpenWar: `server/lib/jsonbody.okay` | claude/okayscript-unify |
| Number parse/print on threads | Worked around | OpenWar `server/lib/num.okay` | claude/okayscript-unify |
| `okay.math` tables on threads (Log, Tan ... used by territory cells) | Worked around | OpenWar resolves on the main thread | claude/okayscript-unify |
| DNS on threads | Worked around | OpenWar `pg.ResolveHost` once on the main thread | claude/okayscript-unify |
| PostgreSQL protocol v3 client, parameters, pool, migrations | Worked around | OpenWar `server/lib/pg.okay`, `server/lib/migrate.okay` | claude/okayscript-db (built from these files) |
| TLS to PostgreSQL (SSLRequest) and SCRAM-SHA-256 login (Supabase) | Worked around | OpenWar Rust `gateway/src/pgbridge.rs` | claude/okayscript-systems (TLS), claude/okayscript-db (SCRAM, pooler) |
| Password hashing, session tokens (secure random, SHA-256) | Worked around | pgcrypto inside PostgreSQL (`server/game/auth.okay`) | claude/okayscript-systems (okay.crypto: Argon2id, SHA-256, random) |
| Query strings, percent-decoding, bearer token, content types, safe paths | Worked around | OpenWar `server/lib/web.okay` | claude/okayscript-web (router, forms) |
| Rate limiting (token bucket per client) | Worked around | OpenWar `server/lib/web.okay` (`Bucket`) | claude/okayscript-web ("limits") |
| Long polling for game events | Worked around (no push) | `server/game/economy.okay` `Events` | claude/okayscript-web (SSE, WebSocket) |
| Logging | Worked around | `app.App.Info/Warn/Error` print lines | okay.log exists; structured fields: **this branch** |
| Web Mercator tile cells for territories | Worked around | OpenWar `server/game/territory.okay` | **this branch** (`okay.tiles`) |
| Seeded random | Exists | `okay.random.Rng` (`run/random_*`) | — |
| `panic` with any text, throwing `@test`, several `catch` | Worked around | boilerplate | claude/okayscript-unify |
| Dropped `spawn` handle joins its thread (start-up hang) | Worked around | handles kept in a `List` (`server/main.okay`) | claude/okayscript-diagnostics (a warning for it) |
| Libraries outside the program folder | Worked around | everything in `server/lib` | claude/okayscript-workflow |
| A static Linux binary | Exists | every `okayscript build` (static ELF, no C library; `tests/run_tests.sh` check_exe) | — |

## 2. What the planned features need

| Feature | Capability | State | Owner |
|---|---|---|---|
| OSM importer | HTTPS download | Missing (curl today) | claude/okayscript-systems (TLS, http client streaming) |
| OSM importer | Protocol Buffers wire format (encode, decode, schema-less) | Missing | **this branch** (`okay.protobuf`) |
| OSM importer | `.osm.pbf` reader (blobs, header block, dense nodes, ways, relations) | Missing | **this branch** (`okay.osm`) |
| OSM importer | zlib inflate for PBF blobs | Exists as engine port (`okayscript/engine/core/inflate.okay`), not in the library | claude/okayscript-stdlib (`okay.compress`); `okay.osm` reads raw blobs and takes zlib blobs through it once it lands |
| OSM importer | Streaming reads of huge files (buffered reader over a file) | Exists | `okay.io.Reader` |
| OSM importer | Streaming (pull) XML reader for OSM XML | Missing (`okay.xml` builds a whole tree) | **this branch** (extends `okay.xml` in place) |
| OSM importer | Streaming JSON reader (Overpass JSON) | Missing | unowned; touches `okay.json`, held by claude/okayscript-unify: asked there |
| OSM importer | Multipolygon ring assembly from way pieces | Missing | **this branch** (`okay.geometry`) |
| OSM importer / map | Spatial index (R-tree), geohash cells | Missing | **this branch** (`okay.spatial`) |
| Map | Polygon/line simplification (Douglas–Peucker, Visvalingam–Whyatt) | Missing | **this branch** (`okay.geometry`) |
| Map | Clipping to tile bounds (polygons and lines), point-in-polygon, planar area, centroid, orientation | Missing | **this branch** (`okay.geometry`) |
| Map | Web Mercator projection, tile x/y/z, tile bounds, quadkeys, tile-local coordinates | Missing (OpenWar's own `territory.okay`) | **this branch** (`okay.tiles`) |
| Map | Area and length on the sphere, haversine/Vincenty distances | Missing | claude/okayscript-stdlib (geography) |
| Map | Mapbox Vector Tile v2.1 encoding (and decoding for checks) | Missing (PostGIS `ST_AsMVT` today) | **this branch** (`okay.mvt`) |
| Map | gzip `Content-Encoding`, `ETag`/`If-None-Match`, `Cache-Control`, `Range` | Missing | claude/okayscript-web (gzip needs `okay.compress`, claude/okayscript-stdlib) |
| Map (client) | wasm32 target, JS/DOM interop, WebGL/Canvas | Missing | claude/okayscript-wasm (TypeScript client until then, rule 5c) |
| Real-time play | WebSocket server, SSE | Missing | claude/okayscript-web |
| Real-time play | Publish/subscribe between server threads (topics, fan-out to many subscribers) | Missing (one-to-one `sync.Channel` only) | **this branch** (extends `okay.sync`) |
| Real-time play | Presence (who is online) | Game code on top of pub/sub | OpenWar |
| Jobs | Scheduled tasks (every N, cron expressions), job queue with retries and back-off, worker pool | Missing (OpenWar's hand loop in `Jobs`) | **this branch** (`okay.jobs`) |
| Economy | Decimal fixed-point money (no float error, exact rounding modes) | Missing | **this branch** (`okay.decimal`) |
| Economy | Big integers | Missing | **this branch** (`okay.bigint`) |
| Trading/combat | Transactions | Exists in OpenWar's pg client | claude/okayscript-db |
| Trading/combat | Deterministic random with seeds | Exists | `okay.random.Rng` (PCG, seed + stream) |
| Trading/combat | Rate limits | Worked around (`web.okay`) | claude/okayscript-web |
| Trading/combat | Anti-cheat validation | Game rules (server-side checks in SQL) | OpenWar |
| Admin dashboard | Auth roles | Missing | claude/okayscript-web (auth) |
| Admin dashboard | Audit log | Exists as a table in OpenWar's schema | OpenWar |
| Observability | Structured logging (key/value fields, JSON lines) | Missing (`okay.log` writes plain lines) | **this branch** (extends `okay.log`) |
| Observability | Metrics (counters, gauges, histograms; Prometheus text format) | Missing | **this branch** (`okay.metrics`) |
| Observability | Health checks | Missing | **this branch** (`okay.metrics` health registry; the route is the program's) |
| Observability | Graceful shutdown on SIGINT/SIGTERM | Missing (`okay.os` cannot catch signals) | **this branch** (extends `okay.os`) |
| Configuration | From environment and files | Partly (`okay.os.Env`, `okay.toml`, `okay.ini`) | claude/okayscript-stdlib (configuration module) |
| Deployment | Static Linux binary | Exists | — |
| Deployment | Container image without Docker (OCI image layout: tar + JSON + SHA-256 digests) | Missing | unowned; needs `okay.crypto` (SHA-256) and tar (claude/okayscript-stdlib). Documented only for now |
| Supabase | PostgREST query building (filters, select, order, range, upsert) and a REST client | Missing | **this branch** (`okay.supabase`; real use waits on TLS) |
| Supabase | Auth (GoTrue) client: sign up, sign in, refresh, user | Missing | **this branch** (`okay.supabase`; real use waits on TLS) |
| Supabase | JWT (RFC 7519/7515): parse, claims checks, HS256 | Missing | **this branch** (`okay.jwt`: the format and checks; the HMAC comes from `okay.crypto`, claude/okayscript-systems) |
| Accounts | Email for account recovery (SMTP, MIME) | Missing | claude/okayscript-stdlib |
| Game text | Localization | Missing | claude/okayscript-stdlib |
| Dates | Time zones, dates | Partly (`okay.time` UTC) | claude/okayscript-stdlib |
| Caching | In-memory cache with expiry and a size bound (tiles, sessions) | Missing (`okay.collections` has no LRU) | **this branch** (`okay.cache`) |

## 3. Built here, in OpenWar's order

1. `okay.protobuf`, `okay.tiles`, `okay.geometry`, `okay.mvt`: map tiles from the server.
2. `okay.spatial`, `okay.osm`, `okay.xml` pull reader: the importer.
3. `okay.sync` topics, `okay.jobs`, `okay.os` signals, `okay.log` fields, `okay.metrics`, `okay.cache`: the server.
4. `okay.decimal`, `okay.bigint`: the economy.
5. `okay.jwt`, `okay.supabase`: Supabase over HTTPS (tested against a local stand-in server until TLS lands).

Each is a general-purpose library (nothing OpenWar-specific), our own code from the public specifications named in its
file, with run tests (positive and negative) and a section in the wiki's Standard Library Reference. Progress per
module is kept in the table below.

## 4. Progress (rows for the capability tracker)

| Module | Status | Tests | Written from |
|---|---|---|---|
| `okay.protobuf` | Tested and functional | `run/protobuf_wire`, `run/protobuf_read` | protobuf encoding documentation (wire format) |
| `okay.tiles` | Tested and functional | `run/tiles_grid` | EPSG:3857, OSM wiki "Slippy map tilenames", Bing Maps tile system (quadkeys) |
| `okay.geometry` | Tested and functional | `run/geometry_area`, `geometry_simplify`, `geometry_clip`, `geometry_rings` | Douglas & Peucker 1973; Visvalingam & Whyatt 1993; Sutherland & Hodgman 1974; Liang & Barsky 1984; shoelace formula; even-odd rule; OSM wiki "Relation:multipolygon" |
| `okay.mvt` | Tested and functional | `run/mvt_encode`, `run/mvt_decode` | Mapbox Vector Tile Specification 2.1 |
| `okay.spatial` | Tested and functional | `run/spatial_rtree`, `spatial_geohash` | Guttman 1984 (R-tree, with Delete); Leutenegger et al. 1997 (STR packing); Hjaltason & Samet 1999 (k nearest); geohash (public description) |
| `okay.osm` | Partially implemented (raw blocks tested and functional; zlib blocks wait for `okay.compress`, through the `Decompressor` interface) | `run/osm_read`, `run/osm_stream`, `run/osm_errors` | OSM wiki "PBF Format", fileformat.proto / osmformat.proto field numbers |
| `okay.xml` pull reader | Tested and functional | `run/xml_pull_events`, `xml_pull_errors`, `xml_pull_pieces`, `xml_pull_osm`, `xml_pull_file` | XML 1.0 (Fifth Edition) |
| `okay.sync` topics | Tested and functional (all three targets) | `run/sync_topic` | our design (on okay.sync's Channel and Mutex) |
| `okay.jobs` | Tested and functional (all three targets) | `run/jobs_cron`, `run/jobs_queue` | POSIX crontab field syntax; queue and scheduler our design |
| `okay.os` signals | Tested and functional (linux-x64; arm64 built, not run: the test simulator lacks these calls; Windows: NotSupported, tested) | `run/os_signals`, `run/os_signals_windows` | Linux man pages signal(7), signalfd(2), rt_sigprocmask(2), kill(2) |
| `okay.log` fields | Tested and functional (all three targets) | `run/log_fields` | our design (JSON lines per RFC 8259) |
| `okay.metrics` | Tested and functional (all three targets) | `run/metrics_prometheus` | Prometheus text exposition format 0.0.4; health registry our design |
| `okay.cache` | Tested and functional (all three targets) | `run/cache_lru` | our design (LRU with expiry) |
| `okay.decimal` | Tested and functional | `run/decimal_money` | IEEE 754-2008 rounding directions for decimal; our design |
| `okay.bigint` | Tested and functional | `run/bigint_values`, `run/bigint_random` | Knuth TAOCP vol. 2, 4.3.1 (algorithms A, S, M, D) |
| `okay.jwt` | Tested and functional (format and claim checks; signatures need `okay.crypto`) | `run/jwt_rfc`, `run/jwt_checks` | RFC 7519, RFC 7515, RFC 4648 section 5 |
| `okay.supabase` | Tested and functional against a local stand-in server (http only: hosted Supabase needs TLS) | `run/supabase_query`, `run/supabase_client` | PostgREST API documentation; Supabase Auth (GoTrue) HTTP API documentation; RFC 3986 |
