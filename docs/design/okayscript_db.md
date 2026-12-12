# OkayScript databases (owner's mandate, section 6)

Internal record for `docs/design/okayscript_mandate.md` section 6 ("Provide a consistent database interface supporting
SQLite, PostgreSQL, MySQL and MariaDB, Microsoft SQL Server, Redis, document databases, geospatial databases ...").
Branch `claude/okayscript-db`, claim on #422 (2026-12-12). The "Capabilities" section below is written so it can move
as it is into the central tracker `docs/design/okayscript_capabilities.md` once that file is on main.

## Audit (2026-12-12, before any code)

What existed, found with `grep` over `okayscript/`, `engine/`, `tools/`, `server/` and the CI workflow:

- **No database code in OkayScript.** `okayscript/okay/` had no SQL, SQLite or client-protocol module; nothing named
  db, sql or storage. Nothing to extend in place, so a new `okay.db` family was the only way (rules 19c/19d).
- **Pieces reused:** `okay.net` (TcpStream, timeouts) for the PostgreSQL and Redis clients; `okay.fs` (`ReadAt`,
  `WriteAt`, `Sync`, `Truncate`) for the SQLite pager; `okay.meta` (field walks while compiling) for rows into structs,
  as `okay.json` does; `okay.math.Bits/FromBits` for REAL values; okay.text's parsers for numbers in SQL.
- **The engine's own database use is not a client library:** CI's "SQL row-level-security tests (Postgres)" job runs
  SQL files against a Postgres service with `psql`; the launcher and server reach Supabase over HTTPS (REST), never
  over a database protocol. No SQLite-like storage exists in `engine/`.
- **Cryptography:** none in `okayscript/okay/` (`okay.hash` is FNV-1a and SplitMix, not cryptographic). PostgreSQL's
  MD5 and SCRAM-SHA-256 sign-in and TLS for every client wait for the crypto module (another session; owner 2026-12-12:
  third-party code for cryptography only, and we never write crypto).

## What was built

| Module | File | Written from |
|---|---|---|
| `okay.db` | `okayscript/okay/db.okay` | our own design; SQL-92's transaction and savepoint statements and quoted names |
| `okay.db.sqlite.file` | `okayscript/okay/db/sqlite/file.okay` | sqlite.org/fileformat.html (header, pages, freelist, B-trees, cells, overflow, records, rollback journal) |
| `okay.db.sqlite.parse` | `okayscript/okay/db/sqlite/parse.okay` | sqlite.org/lang.html (the statement and expression pages) |
| `okay.db.sqlite` | `okayscript/okay/db/sqlite.okay` | the same pages, "Datatypes In SQLite" (affinity, comparisons), lang_corefunc and lang_aggfunc |
| `okay.db.postgres` | `okayscript/okay/db/postgres.okay` | PostgreSQL docs, "Frontend/Backend Protocol" (3.0), Appendix A, Data Types, Connection Strings |
| `okay.db.redis` | `okayscript/okay/db/redis.okay` | redis.io "Redis serialization protocol specification" (RESP2, RESP3), the command pages, "Pub/Sub" |

No other project's code was read, copied or linked. The SQLite, PostgreSQL and Redis programs were used only as
follows: a local PostgreSQL 16 and redis-server 7.0 (installed in the container, not by us) as servers for the live
tests; no SQLite program or library was run at all (a check of our files with one was refused under rule 19a), so the
SQLite tests compare against values worked out by hand and our own integrity check.

### Compiler change made for it

`okayscript/native/src/Check.cpp`: a generic constraint met in a function signature (`db.Connection<sqlite.Driver>`,
where `Connection` needs `D: db.Driver`) was checked before the pass that records which interfaces each struct
implements, so every struct looked as if it implemented nothing (OS2062 "Driver does not implement Driver"). Such
checks are now kept and run right after that pass. Found by the PostgreSQL work; needed for `db.Opener<sqlite.Driver>`.

## Capabilities

Status words: Not implemented / Partially implemented / Implemented but untested / Tested and functional /
Production-ready. "Tested" means tests in `okayscript/native/tests/run/` (and, for clients, a live script against a
real server in `okayscript/native/tests/db/`) whose expected output was worked out by hand. Nothing here is called
production-ready: it is new, unreviewed, and has had no use by real programs yet.

| Capability | Status | Where, and what is missing |
|---|---|---|
| One interface (`db.Connection<D>`, `db.Driver`, `db.Value`, `db.Result`, `db.DbError`) | Tested and functional | `db_core`, every driver test |
| Safe parameter handling (values never in SQL text) | Tested and functional | `?` marks; SQLite binds values in the engine, PostgreSQL sends Bind, Redis sends bulk strings; injection text tested as data in all three |
| Prepared statements | Tested and functional | SQLite (parsed once, run many), PostgreSQL (server-side `okay_s<N>`) |
| Transactions, nested as savepoints | Tested and functional | `Connection.Begin/Commit/Rollback`; SQLite, PostgreSQL |
| Rows into typed structs (`db.Row`, `@db("col")`, `@db(skip)`) | Tested and functional | whole numbers, bool, float, double, string, db.Value, `T?` |
| Query builder (`db.From`, `InsertInto`, `Update`, `DeleteFrom`) | Tested and functional | names checked and quoted per dialect; Update/Delete without Where refused; no joins or aggregates in the builder (write SQL) |
| Migrations (`db.Migrate`, `db.SchemaVersion`) | Tested and functional | `okay_migrations` table, one transaction per step; tested on SQLite |
| Migrations from a folder of .sql files (`db.ApplyFolder`) | Tested and functional | moved from OpenWar's `server/lib/migrate.okay` (same `schema_migrations` table and advisory lock key); tested on SQLite and live PostgreSQL |
| Retryable errors (`db.IsRetryable`) | Tested and functional | from OpenWar's `lib.pg` `IsRetryable`, for every driver |
| Connection pool (`db.Pool<D, O>`) | Partially implemented | one thread; several threads must hold it in a `sync.Mutex`; no idle timeouts or health checks |
| Serialization (`db.ArgsOf`, `Insert.Fields`, `db.ToValue`) | Tested and functional | a struct's fields as values in field order |
| SQLite file format: read and write | Tested and functional | B-trees with overflow pages and freelist; files we write pass our integrity check; **not checked against SQLite itself** (rule 19a) |
| SQLite rollback journal and crash recovery | Tested and functional | journal written and synced before pages; a hot journal is played back on open (tested with a journal built by hand) |
| SQLite WAL mode | Not implemented | a WAL file is refused with Unsupported |
| SQLite file locking between programs | Not implemented | one program at a time; connections in one program see each other's commits (change counter) |
| SQL engine (CREATE/DROP TABLE and INDEX, INSERT/UPDATE/DELETE, SELECT with joins, GROUP BY, HAVING, ORDER BY, LIMIT, subqueries, UNION/INTERSECT/EXCEPT, upsert, RETURNING, ALTER ADD COLUMN/RENAME) | Tested and functional | `db_sqlite_sql`, `db_sqlite_file`; RIGHT/FULL joins, USING, CTEs (`WITH`), window functions, views, triggers, RENAME COLUMN, VACUUM, collations other than BINARY: not implemented |
| SQLite query planning | Partially implemented | rowid lookups and an index's first column for `=` (also inside joins); everything else is a full scan; GROUP BY and DISTINCT compare rows one by one (quadratic) |
| PostgreSQL client | Tested and functional | trust, clear-text password, SCRAM-SHA-256 (RFC 7677 example and live), TLS via okay.tls (live, test CA), peer over a Unix socket (live); MD5 refused (no MD5 in okay.crypto); no COPY, LISTEN/NOTIFY, cancel; needs a hosted linux-x64 program (no linux-arm64 yet) |
| PostgreSQL for hosted servers (Supabase): `DATABASE_URL`, URL options, pooler mode, TLS, SCRAM | Implemented but untested against Supabase | every part tested against a local PostgreSQL 16 (TLS with a test CA); not run against Supabase itself (no account here) |
| Using the drivers on threads (`spawn`) | Not implemented | refused while compiling (OS2084): okay.text's `ParseF64Status` reads a shared table, and both drivers read numbers with it; the thread-safe parser is another session's fix; `tests/run/db_threads` is ready and skipped until then |
| PostgreSQL over a Unix domain socket (peer sign-in) | Tested and functional | `net.ConnectUnix` from `claude/okayscript-systems`; live peer sign-in as root |
| Redis client (RESP2/RESP3, pipelines, MULTI/EXEC, pub/sub) | Tested and functional | no TLS (crypto), no Cluster or Sentinel, no async calls |
| MySQL and MariaDB client | Not implemented | next: client/server protocol; `caching_sha2_password` and `mysql_native_password` need the crypto module |
| Microsoft SQL Server client | Not implemented | after MySQL: [MS-TDS]; login needs TLS for the password, so it waits for the crypto module |
| Document databases | Not implemented | design below |
| Geospatial databases | Not implemented | design below |

## OpenWar's client (rule 19d)

The OpenWar server (repository `kingimann/OpenWar`, branch `claude/lucid-feynman-6ffbql`) had its own OkayScript
PostgreSQL client, `server/lib/pg.okay`, and migrations runner, `server/lib/migrate.okay`, written before this module.
Compared on 2026-12-12: `okay.db.postgres` already does everything `lib.pg` does (start-up, trust and clear-text
password, simple and extended query with text parameters, NULLs, command tags, SQLSTATE errors, transaction status)
and more (prepared statements, typed values, bytea, URLs, the db interface). What `lib.pg` and `lib.migrate` had that
the library did not was moved in: `IsRetryable` (now `db.IsRetryable`) and the folder migrations (now
`db.ApplyFolder`, same table and lock). Left out on purpose: `lib.pg.Quote` (pasting a quoted literal into SQL text; the
library only sends values apart). OpenWar's own session switches it to the library and deletes its copy.

## Known gaps and decisions

- **Real numbers as text** are shown in their shortest exact form (`9.223372036854776e18`), where SQLite prints 15
  digits (`9.22337203685478e+18`). Kept on purpose: it reads back as the same double.
- **Speed:** 4,000 inserts with three indexes take about 1.1 s; each page is parsed into cells and written back whole
  on every change. No benchmark exists for it yet; making it fast (cells changed in place, a parsed-page cache) is the
  next speed work.
- **`Connection<D>` is generic over its driver** (not an interface value), because an interface value is taken to
  possibly hold text views and every call with a temporary string was refused (the view rule). Code for any database
  takes `ref db.Connection<D>` with `<D: db.Driver>`; a driver module gives the driver and `db.Open` wraps it.

## Next

1. MySQL/MariaDB client (protocol 10, text and binary protocol, prepared statements) with trust-style sign-in tested
   against a recorded transcript (no MySQL server is installed here), hashing sign-in when the crypto module lands.
2. SQL Server ([MS-TDS] pre-login, login7, SQL batch, RPC with parameters), transcript-tested.
3. Document databases: a JSON document store on top of `okay.db.sqlite` (collections as tables of `okay.dynamic`
   values, queries by path with an index per path), with a MongoDB wire-protocol client considered after it.
4. Geospatial: points, boxes and polygons in `okay.db.geo`, an R-tree index stored in SQLite tables, and PostGIS's
   text forms (WKT/WKB) read and written for the PostgreSQL client.
5. SQLite: WAL mode, CTEs, views, a faster page layer, and the `sqlite3` comparison once the owner allows it.
