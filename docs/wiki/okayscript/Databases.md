# Databases

**Status: Implemented** for SQLite (our own file format code and SQL engine), PostgreSQL and Redis clients, on
linux-x64, linux-arm64 (simulator) and windows-x64 (stand-ins; not run on a real Windows PC). **Not implemented:**
MySQL/MariaDB, Microsoft SQL Server, document and geospatial databases. Each capability's status, what was tested and
what is missing is tracked in `docs/design/okayscript_db.md` (in the repository). Native compiler only; not in the
script VM.

All of it is our own code, written from public specifications: SQLite's file format and SQL language pages,
PostgreSQL's frontend/backend protocol and Redis's RESP specification. No client library is linked.

## Contents

- [One interface: okay.db](#one-interface-okaydb)
- [Rows into structs, and values from structs](#rows-into-structs-and-values-from-structs)
- [The query builder](#the-query-builder)
- [Migrations](#migrations)
- [The connection pool](#the-connection-pool)
- [SQLite: okay.db.sqlite](#sqlite-okaydbsqlite)
- [PostgreSQL: okay.db.postgres](#postgresql-okaydbpostgres)
- [Redis: okay.db.redis](#redis-okaydbredis)
- [Not done yet](#not-done-yet)

## One interface: okay.db

File: `okayscript/okay/db.okay`; `import okay.db`. **Implemented.** A driver module makes a driver
(`sqlite.Memory()`, `sqlite.Open(path)`, `pg.Connect(options)`), and `db.Open` wraps it in a `db.Connection<D>`.
Every connection has the same calls. **Values are never pasted into SQL text:** the text has `?` marks and the values
go separately, in the database's own parameter form, so a value cannot change what a statement means.

| Name | What it does |
|---|---|
| `db.Value` | `Null`, `Int(long)`, `Real(double)`, `Text(string)`, `Blob(string)`; made with `db.Null()`, `db.Int(5)`, `db.Real(1.5)`, `db.Text("x")`, `db.Blob(bytes)`, `db.Bool(b)` (1 or 0). `db.Show(v)` writes it as SQL would (`'it''s'`, `X'00FF'`), for messages and tests |
| `db.Args()` | the values for the `?` marks, in order: `db.Args().Int(5).Text("Ann").Null()` |
| `c.Query(sql, args)` | the result: `db.Result { columns, rows, affected, lastId }`; `r.Get(row, "name")` reads one value by column name |
| `c.Execute(sql, args)` | how many rows an INSERT, UPDATE or DELETE changed |
| `c.Scalar(sql, args)` | the first value of the first row (NULL when there is no row) |
| `c.Script(sql)` | several statements separated by `;`, with no values |
| `c.Rows<T>(sql, args)`, `c.One<T>(sql, args)` | the rows as structs (below) |
| `c.Prepare(sql)`, `c.Run(st, args)`, `c.Forget(st)` | a statement made ready once and run many times |
| `c.Begin()`, `c.Commit()`, `c.Rollback()` | a transaction; a `Begin` inside one is a savepoint, so an inner `Rollback` undoes only the inner part |
| `c.Do(q)` | a statement made by the query builder |
| `c.Dialect()`, `c.Close()` | which SQL the database speaks (`Sqlite`, `Postgres`, `MySql`, `SqlServer`); close |
| `db.DbError` | `Connect`, `Query(code, message)` (the database's own code: SQLSTATE, `SQLITE_ERROR`, a Redis error word), `Constraint(code, message)`, `Type`, `Closed`, `Protocol`, `Io`, `Unsupported`, `PoolExhausted`; `db.Describe(e)` |
| `db.Driver` | the interface a driver implements: `Execute`, `Prepare`, `Run`, `Forget`, `Close`, `Kind` |

Code that works with any database takes `ref db.Connection<D>` with `<D: db.Driver>`; the driver is known while
compiling, so its calls are direct.

```okayscript run
import okay.db
import okay.db.sqlite

function Total<D: db.Driver>(ref db.Connection<D> c) -> string throws db.DbError {
    return db.Show(try c.Scalar("SELECT sum(score) FROM player"))
}

var c = db.Open(sqlite.Memory())
try {
    try c.Script("CREATE TABLE player (id INTEGER PRIMARY KEY, name TEXT NOT NULL, score INTEGER)")
    try c.Execute("INSERT INTO player (name, score) VALUES (?, ?)", db.Args().Text("Ann").Int(30))
    try c.Execute("INSERT INTO player (name, score) VALUES (?, ?)", db.Args().Text("'; DROP TABLE player; --").Int(5))
    db.Result r = try c.Query("SELECT id, name FROM player WHERE score > ?", db.Args().Int(1))
    foreach (row in r.rows) {
        print($"{db.Show(row[0])} {db.Show(row[1])}")
    }
    try c.Begin()
    try c.Execute("DELETE FROM player")
    try c.Rollback()
    print(try Total(ref c))
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
1 'Ann'
2 '''; DROP TABLE player; --'
35
```

## Rows into structs, and values from structs

A struct that lists `db.Row` is filled from a row by column name, field by field (made while compiling with okay.meta,
as okay.json does). `@db("column")` reads another column name; `@db(skip)` leaves a field out. A field may be a whole
number, `bool`, `float`, `double`, `string`, `db.Value` or an optional of one (`long?`: NULL is the missing value). A
value that does not fit is `db.DbError.Type` naming the field. `db.ArgsOf(value)` gives a struct's fields as values in
field order, and `db.InsertInto(table).Fields(value)` an INSERT of them.

```okayscript run
import okay.db
import okay.db.sqlite

struct Item : db.Row {
    public long id
    public string name
    public long? qty
    @db("price") public double cost
}

var c = db.Open(sqlite.Memory())
try {
    try c.Script("CREATE TABLE item (id INTEGER PRIMARY KEY, name TEXT, qty INTEGER, price REAL); INSERT INTO item VALUES (1, 'rope', 3, 2.5), (2, 'lamp', NULL, 10)")
    List<Item> items = try c.Rows<Item>("SELECT * FROM item ORDER BY id")
    foreach (it in items) {
        print($"{it.name}: {it.qty ?? 0} at {it.cost}")
    }
    Item one = try c.One<Item>("SELECT * FROM item WHERE id = ?", db.Args().Int(2))
    print(one.qty is None)
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
rope: 3 at 2.5
lamp: 0 at 10.0
true
```

## The query builder

`db.From(table)`, `db.InsertInto(table)`, `db.Update(table)` and `db.DeleteFrom(table)` make a `db.Query` (its SQL
text and its values) for a dialect; `c.Do(q)` runs it. Names must be letters, digits and `_` (or `table.column`), and
are quoted for the dialect (`"name"`, or `` `name` `` for MySQL); a name the builder does not take is a panic (names
are part of the program, not data). Comparisons: `=`, `<>`, `!=`, `<`, `<=`, `>`, `>=`, `LIKE`, `NOT LIKE`; also
`WhereNull`, `WhereNotNull`, `WhereIn`, `OrWhere`, `OrderBy(column, desc)`, `Limit`, `Offset` (SQL Server's
`OFFSET ... FETCH`). An `Update` or `Delete` with no `Where` panics unless it says `EveryRow()`. For joins, grouping
and anything else, write the SQL: the builder only makes the common statements simple.

```okayscript run
import okay.db

db.Query q = db.From("player").Pick("name").Where("score", ">=", db.Int(10)).OrderBy("name", true).Limit(5).Build(db.Dialect.Postgres)
print(q.sql)
print(q.args.Length())
db.Query u = db.Update("player").Set("score", db.Int(0)).Where("id", "=", db.Int(3)).Build(db.Dialect.MySql)
print(u.sql)
```

```output
SELECT "name" FROM "player" WHERE "score" >= ? ORDER BY "name" DESC LIMIT 5
1
UPDATE `player` SET `score` = ? WHERE `id` = ?
```

## Migrations

`db.Migrate(ref c, steps)` runs the steps (`db.Step(version, name, sql)`) the database has not had yet, in version
order, each in a transaction of its own with its row in the table `okay_migrations`; a step that fails leaves the
database as it was before that step and throws. It gives how many steps ran. `db.SchemaVersion(ref c)` is the highest
version applied (0: none).

`db.ApplyFolder(ref c, folder)` is the other form, for a schema kept as SQL files: every `.sql` file of the folder not
applied yet runs once, in name order (`001_heroes.sql`, `002_scores.sql` ...), each in its own transaction with its row
in `schema_migrations (name, applied_at)`; on PostgreSQL an advisory lock keeps two servers starting at once from
applying the same file twice. It gives the names applied now. (Moved here from the OpenWar server's `lib.migrate`, with
the same table and lock, so a program using that one can switch with nothing to move.)

`db.IsRetryable(e)` says whether trying the same transaction again may work: a serialization failure or deadlock
(SQLSTATE 40001, 40P01; MySQL 1213, 1205) or `SQLITE_BUSY`.

```okayscript run
import okay.db
import okay.db.sqlite

var c = db.Open(sqlite.Memory())
List<db.Migration> steps = List<db.Migration>()
steps.Push(db.Step(1, "players", "CREATE TABLE player (id INTEGER PRIMARY KEY, name TEXT)"))
steps.Push(db.Step(2, "scores", "ALTER TABLE player ADD COLUMN score INTEGER DEFAULT 0"))
try {
    print(try db.Migrate(ref c, steps))
    print(try db.Migrate(ref c, steps))
    print(try db.SchemaVersion(ref c))
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
2
0
2
```

## The connection pool

`db.Pool<D, O>(opener, max)` keeps connections to use again: `Take()` gives an idle one or opens a new one with the
opener (a struct that lists `db.Opener<D>`), at most `max` at once (`db.DbError.PoolExhausted` past that); `Give(c)`
puts one back, rolling back a transaction left open. `Idle()`, `InUse()`, `CloseIdle()`. A Pool is used by one thread;
for several threads keep it in a `sync.Mutex`.

```okayscript run
import okay.db
import okay.db.sqlite

struct InMemory : db.Opener<sqlite.Driver> {
    public function Open(this) -> db.Connection<sqlite.Driver> throws db.DbError {
        return db.Open(sqlite.Memory())
    }
}

db.Pool<sqlite.Driver, InMemory> pool = db.Pool<sqlite.Driver, InMemory>(InMemory(), 2)
try {
    var a = try pool.Take()
    var b = try pool.Take()
    pool.Give(a)
    print($"{pool.Idle()} idle, {pool.InUse()} in use")
    pool.Give(b)
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
1 idle, 1 in use
```

## SQLite: okay.db.sqlite

Files: `okayscript/okay/db/sqlite.okay` (the SQL engine and the driver), `okay/db/sqlite/parse.okay` (SQL text),
`okay/db/sqlite/file.okay` (the file format). **Implemented.** `db.Open(sqlite.Memory())` is a database in memory;
`db.Open(try sqlite.Open("game.db"))` a file in SQLite's format (made if missing), `sqlite.OpenReadOnly(path)` one only
read. Written from SQLite's public documentation (the file format page and the SQL language pages); no SQLite code.

**The file.** Pages, B-trees for tables and indexes, overflow pages for big values, the freelist (freed pages are used
again), and the schema in `sqlite_schema` as the format says. Every change is made in a transaction (each statement on
its own is one): the pages' old contents go into a rollback journal (`name.db-journal`) that is synced before the file
is written, and deleted when the commit is done; a journal left by a program that stopped mid-commit is played back
the next time the file opens. Two connections in one program to the same file see each other's commits (the file's
change counter is checked when a transaction starts). **Not done:** WAL mode (such a file is refused), file locks
between programs (use a file from one program at a time), UTF-16 files, auto-vacuum, WITHOUT ROWID tables. Our files
pass our own `PRAGMA integrity_check`; they have not been checked with SQLite itself.

**SQL.** `CREATE TABLE` (column types and affinity, `INTEGER PRIMARY KEY` as the rowid, `AUTOINCREMENT`,
`NOT NULL`, `UNIQUE`, `DEFAULT`, `CHECK`, `PRIMARY KEY (..)`, `UNIQUE (..)`; `REFERENCES` read, not enforced, as in
SQLite by default), `CREATE TABLE ... AS SELECT`, `CREATE [UNIQUE] INDEX`, `DROP TABLE`, `DROP INDEX`,
`ALTER TABLE ... ADD COLUMN` and `RENAME TO`; `INSERT` (several rows, `DEFAULT VALUES`, `INSERT ... SELECT`,
`OR IGNORE`, `OR REPLACE`, `ON CONFLICT ... DO NOTHING` and `DO UPDATE SET ... excluded.col`, `RETURNING`);
`UPDATE` and `DELETE` with `WHERE` and `RETURNING`; `SELECT` with `DISTINCT`, inner, `LEFT` and cross joins with `ON`,
`WHERE`, `GROUP BY`, `HAVING`, `ORDER BY` (names, numbers, `DESC`), `LIMIT`/`OFFSET`, subqueries (`IN (SELECT ..)`,
`EXISTS`, scalar, in `FROM`, correlated), `UNION [ALL]`, `INTERSECT`, `EXCEPT`, `VALUES`; `BEGIN`, `COMMIT`,
`ROLLBACK`, `SAVEPOINT`, `RELEASE`, `ROLLBACK TO`; `PRAGMA user_version`, `application_id`, `table_info`,
`integrity_check`, `page_size`, `page_count`, `freelist_count`, `schema_version`, `journal_mode`. Expressions: the
operators, `IS [NOT]`, `[NOT] IN`, `BETWEEN`, `LIKE` (ASCII letters in either case, `ESCAPE`), `GLOB`, `CASE`,
`CAST`, `COLLATE` (read; only BINARY compares), `?`, `?NNN`, `:name` parameters. Functions: `count`, `sum`, `total`,
`avg`, `min`, `max`, `group_concat` (with `DISTINCT`); `abs`, `coalesce`, `ifnull`, `iif`, `nullif`, `typeof`,
`lower`, `upper`, `length`, `octet_length`, `substr`, `trim`/`ltrim`/`rtrim`, `replace`, `instr`, `hex`, `quote`,
`round`, `sign`, `zeroblob`, `unicode`, `char`, `min`/`max` of several, `last_insert_rowid`, `changes`,
`total_changes`, `CURRENT_TIMESTAMP`/`DATE`/`TIME` (UTC). Values follow "Datatypes In SQLite": column affinity on
insert (`'40'` into an INTEGER column is 40), comparisons by kind, whole-number arithmetic that becomes real when it
would overflow, division by zero is NULL.

A statement finds rows by the rowid (`id = ?`, `id IN (..)`) or by an index whose first column is compared with `=`,
inside joins too; anything else reads the whole table. **Not done:** `WITH`, window functions, views, triggers,
`RIGHT`/`FULL` joins, `JOIN ... USING`, `RENAME COLUMN`, `VACUUM`, NOCASE comparisons, date functions other than the
three above. A real number is written in the shortest form that reads back as the same double
(`9.223372036854776e18`, where SQLite prints `9.22337203685478e+18`).

| Name | What it does |
|---|---|
| `sqlite.Memory() -> sqlite.Driver` | a database in memory |
| `sqlite.Open(path) -> sqlite.Driver throws db.DbError` | a database file (made if missing; a hot journal played back) |
| `sqlite.OpenReadOnly(path)` | a file only read (a change is `SQLITE_READONLY`) |
| `sqlite.Driver` | the `db.Driver`; also `Check()`, the integrity check |
| errors | `db.DbError.Query("SQLITE_ERROR", ..)` for a mistake in the SQL, `Constraint("SQLITE_CONSTRAINT", "UNIQUE constraint failed: t.c")` and the NOT NULL and CHECK ones, `Query("SQLITE_CORRUPT", ..)` for a damaged file, `Unsupported` for what is not done |

```okayscript run
import okay.db
import okay.db.sqlite

var c = db.Open(sqlite.Memory())
try {
    try c.Script("CREATE TABLE team (id INTEGER PRIMARY KEY, name TEXT UNIQUE); CREATE TABLE player (name TEXT, team INTEGER, score INTEGER); INSERT INTO team (name) VALUES ('red'), ('blue'); INSERT INTO player VALUES ('ann', 1, 30), ('bob', 1, 10), ('cy', 2, 25)")
    db.Result r = try c.Query("SELECT t.name, count(*) AS players, max(p.score) FROM player p JOIN team t ON t.id = p.team GROUP BY t.name ORDER BY players DESC")
    foreach (row in r.rows) {
        print($"{db.Show(row[0])} {db.Show(row[1])} {db.Show(row[2])}")
    }
    try c.Execute("INSERT INTO team (name) VALUES ('red')")
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
'red' 2 30
'blue' 1 25
constraint failed (SQLITE_CONSTRAINT): UNIQUE constraint failed: team.name
```

## PostgreSQL: okay.db.postgres

File: `okayscript/okay/db/postgres.okay`; `import okay.db.postgres as pg` (with `import okay.db`). **Implemented** on
linux-x64, linux-arm64 and windows-x64 (Windows checked through the stand-ins and a built `.exe`, not yet run on a real
Windows PC). A PostgreSQL client, the driver `pg.Client : db.Driver`, over `okay.net`'s TCP; written
from PostgreSQL's documentation, chapter "Frontend/Backend Protocol" (protocol 3.0). Not in the script VM. Tested
against a pretend server in `tests/run/db_postgres_protocol.okay` and against a real PostgreSQL 16 server by
`tests/db/live_postgres.sh`.

```text
var c = db.Open(try pg.Connect(o))          // o: pg.Options; or pg.ConnectUrl("postgres://ann:pw@127.0.0.1:5432/game")
db.Result r = try c.Query("SELECT id, name FROM players WHERE score > ?", db.Args().Real(10.0))
long id = (try c.Query("INSERT INTO players (name) VALUES (?) RETURNING id", db.Args().Text(name))).lastId
```

`pg.Connect` gives the driver and `db.Open` wraps it in a `db.Connection<pg.Client>`, as for every driver.

**Values are never put into the SQL text.** A statement with values goes through the extended query protocol: Parse
(the text), Bind (the values, apart), Describe, Execute, Sync. Int and Real are sent as decimal text (`NaN`,
`Infinity`, `-Infinity` for those doubles), Text as it is, Blob as binary bytes typed `bytea`, Null as NULL. A Real is
typed `float8`, so `? * 4` with 2.5 is not read as an integer; the other values are left untyped and the server reads
each as the type its place needs (integer, bigint, boolean for `db.Bool`, numeric, dates, json). A named prepared
statement leaves every type to the server (one statement runs with any values): write `CAST(? AS double precision)`
where the place says nothing, as in `? * 4`. `SELECT ?` alone gives text. A statement with no values goes as one Query message, so
several statements separated by `;` are allowed there (`Script`); the result is the last one's.

**`?` and `$n` marks.** Write `?` as for every okay.db driver; they become `$1`, `$2`... (`db.NumberMarks`) outside quotes
and comments. A statement that already has PostgreSQL's own `$n` marks is sent as written and takes as many values as
its highest `$n` (`db.ParamCount`), so jsonb's `?`, `?|` and `?&` operators can be used: `SELECT doc ? $1`. A `?`
inside dollar-quoted text (`$$...$$`) is taken as a mark: send such text without values.

**Results.** Columns come as text and are read by their type: int2, int4, int8 and oid give Int (a number that does
not fit a long gives Text); float4, float8 and numeric give Real (numeric rounded to the nearest double); bool gives
Int 1 or 0; bytea gives Blob (the hex form, which the client asks for at start-up); every other type gives its text
(dates, times, json, uuid, arrays); NULL gives Null. `affected` is the number in the command tag (INSERT, UPDATE,
DELETE, SELECT, MERGE, FETCH, MOVE, COPY). **`lastId`**: PostgreSQL does not say which id an INSERT made: write
`INSERT ... RETURNING id`, and `lastId` is the first column of the INSERT's last row; otherwise 0.

**Errors.** An ErrorResponse gives `db.DbError.Constraint(code, message)` for SQLSTATE class 23 (unique, foreign key,
not null, check) and `db.DbError.Query(code, message)` otherwise; the message has the server's detail in brackets. The
client reads on to ReadyForQuery first, so the connection is ready for the next statement (in a failed transaction
only ROLLBACK works, as in every PostgreSQL client). A start-up error is `Connect`; a message the protocol does not have
is `Protocol`, after which the connection refuses every call. Notices are skipped.

**Hosted databases (Supabase) and poolers.** `pg.ConnectEnv()` connects to the address in the environment variable
`DATABASE_URL` (or another name given). The address may carry options after `?`: `sslmode` (`disable`, the start;
`prefer`; `require`), `application_name`, `connect_timeout` (seconds) and `pooled=true` (or `pgbouncer=true`).
**`pooled`** is for a connection pooler in transaction mode (Supabase's Supavisor or PgBouncer on port 6543), where the
server connection may change between transactions: `Prepare` keeps the statement on the client and each `Run` sends
its text as an unnamed statement (Parse, Bind, Execute in one round trip), so nothing depends on a server-side
statement. **`sslmode`** sends PostgreSQL's SSLRequest (`pg.AskTls`): a server without TLS answers no, and `prefer`
goes on without it while `require` is refused; a server that answers yes needs a TLS stream, which **waits for the
crypto module**, so today `require` against such a server throws `Unsupported` and `prefer` connects again without
asking. Supabase needs TLS and SCRAM, which work on Linux; reaching it from this machine was not tried (no account).

**Sign-in.** Trust, a clear-text password, **SCRAM-SHA-256** (RFC 5802 and 7677; the hashing is okay.crypto's, and the
connection is refused if the server never proves it knows the password) and **peer** over a Unix socket (a host that is
a folder, such as `/var/run/postgresql`: the client connects to `<folder>/.s.PGSQL.<port>`; also `?host=/folder` in an
address). **MD5 is refused**: okay.crypto has no MD5 (store passwords with `scram-sha-256`, PostgreSQL's default).
The SCRAM password is used as its UTF-8 bytes (SASLprep is not applied, so a password it would change, some non-ASCII
ones, does not match). **Not done:** COPY (refused with `Unsupported`; the connection stays usable), LISTEN/NOTIFY
(skipped), cancel requests (the key is kept), binary results, Kerberos/GSSAPI/SSPI.

**TLS.** `sslmode=prefer` or `require` (`verify-ca` and `verify-full` mean `require` here) sends the SSLRequest and,
when the server agrees, makes the same connection TLS with okay.tls: the server's certificate is always checked against
the trusted CAs (`sslrootcert`, a PEM file, or the system's) and the host name, so `require` is as strict as libpq's
`verify-full`. `require` refuses a server without TLS; `prefer` goes on without it. A Unix socket never uses TLS.

**Where it runs.** okay.crypto and okay.tls load the system's libsodium and libssl while the program runs, so a program
that imports okay.db.postgres is a hosted linux-x64 program (linked to the C library) or a windows-x64 one (where TLS
and SCRAM wait for SChannel and the crypto module's Windows side); a linux-arm64 program cannot import it until hosted
ARM64 programs exist.

| Name | Signature | What it does |
|---|---|---|
| `Options` | `struct Options { host; port; user; database; password; application; connectTimeoutMs }`, `Options()` | `localhost`, 5432, a 10-second connect timeout; `database` empty: the user's name; `application` is `application_name` |
| `Connect` | `function Connect(Options o) -> Client throws db.DbError` | a TCP connection and the start-up; `Connect` when the server cannot be reached or refuses |
| `ConnectUrl` | `function ConnectUrl(string_view url) -> Client throws db.DbError` | the same from `postgres://user:password@host:port/database` (or `postgresql://`, `[v6]` hosts; percent-decoded; text after `?` not read) |
| `ParseUrl` | `function ParseUrl(string_view url) -> Options throws db.DbError` | the Options an address gives (with `sslmode`, `application_name`, `connect_timeout`, `pooled`/`pgbouncer` after `?`) |
| `ConnectEnv` | `function ConnectEnv(string_view name = "DATABASE_URL") -> Client throws db.DbError` | the same from an environment variable |
| `AskTls` | `function AskTls(ref net.TcpStream s) -> bool throws db.DbError` | sends the SSLRequest; whether the server is ready for TLS |
| `Options.sslmode`, `Options.sslrootcert`, `Options.pooled` | `string`, `string`, `bool` | see above (`"disable"`, empty and `false` at the start); `host` may be a Unix socket's folder |
| `ScramClientFinal` | `function ScramClientFinal(password, clientFirstBare, clientNonce, serverFirst, ref string serverSignature) -> string throws db.DbError` | the SCRAM-SHA-256 computation (checked against RFC 7677's example) |
| `Start` | `function Start(own net.TcpStream s, Options o) -> Client throws db.DbError` | the start-up on a stream that is already connected |
| `Client` | `.Execute`, `.Prepare`, `.Run`, `.Forget`, `.Close`, `.Kind()` (`db.Driver`), `.TransactionStatus() -> char`, `.ServerParameter(name) -> string`, `.BackendPid()`, `.BackendSecret()` | the driver; `TransactionStatus` is `'I'`, `'T'` or `'E'` (a failed transaction) as the last ReadyForQuery said. `Prepare` makes the server-side statement `okay_s<N>`; `Forget` closes it |
| `Numbered` | `function Numbered(string_view sql) -> string` | the text as sent: `?` numbered, unless it has `$n` marks |
| `ValueOf` | `function ValueOf(string_view text, unsigned long type) -> db.Value` | a column's text read by its type number |
| `ErrorOf` | `function ErrorOf(string_view fields) -> db.DbError` | an ErrorResponse's fields as a `db.DbError` |

`okay.db` gained for this driver: `db.Open<D: Driver>(own D d) -> Connection<D>`, `db.ParamCount(sql, dialect)` and
`db.DollarMarks(sql)`; a Connection counts a PostgreSQL statement's parameters with `ParamCount`.

```okayscript run
module pg_url
import okay.db
import okay.db.postgres as pg

function main() {
    try {
        pg.Options o = try pg.ParseUrl("postgres://ann:s%40cret@127.0.0.1:6543/game")
        print($"{o.user} at {o.host}:{o.port}, database {o.database}")
    } catch (db.DbError e) {
        print(db.Describe(e))
    }
    print(pg.Numbered("SELECT * FROM t WHERE a = ? AND b = '?'"))
}
```

```output
ann at 127.0.0.1:6543, database game
SELECT * FROM t WHERE a = $1 AND b = '?'
```

## Redis: okay.db.redis

File: `okayscript/okay/db/redis.okay`. **Implemented** (linux-x64, windows-x64 with stand-ins, linux-arm64 in the
simulator; tested against a fake server in the test program and a real Redis 7.0 server; not run on real Windows).
Redis is not an SQL database, so this is not a `db.Driver`: it is its own `redis.Client` in the okay.db family. Its
failures are `db.DbError`: an error reply is `db.DbError.Query(kind, message)` with the error's first word as the kind
(`"ERR"`, `"WRONGTYPE"`, `"NOAUTH"`, `"WRONGPASS"`, `"EXECABORT"`), a broken reply `Protocol`, a socket failure `Io`,
a failed connection `Connect`, and any call after the connection was lost `Closed`.

Commands are sent as RESP arrays of bulk strings: each argument goes with its byte count, so a key or value with
spaces, line breaks, zero bytes or a whole command inside stays one argument (it is never put into command text).
Replies are read by `redis.Reader`, which takes bytes as they come (split anywhere) and gives each reply once all of
it has come. Our own code, written from the Redis serialization protocol specification (RESP2 and RESP3) and the
command pages on redis.io.

| Name | What it does |
|---|---|
| `Reply` | one reply: `Simple`, `Error(code, message)`, `Integer`, `Bulk`, `Null` (RESP2's null bulk string and null array, RESP3's null), `Array`, and RESP3's `Map` (keys and values one after the other), `Set`, `Double`, `Boolean`, `BigNumber` (its digits), `Verbatim(format, text)`, `Push`. RESP3 attributes are read and dropped; streamed strings and aggregates are read whole |
| `Show(r)`, `AppendShown` | the reply as text for logs and tests: `+OK`, `-ERR msg`, `:12`, `"bytes"` (escaped), `(nil)`, `[..]`, `{k: v}`, `~[..]`, `,1.5`, `#t`, `(123`, `=txt:".."`, `>[..]` |
| `TextOf(r)`, `IsNullReply(r)`, `ThrowIfError(r)` | the text of a string reply (None otherwise); whether it is null; an error reply thrown as `db.DbError.Query` |
| `AppendCommand(ref out, string_view[] args)`, `AppendCommandList(ref out, List<string>)` | a command's bytes |
| `Reader` | `Feed(bytes)`, `Next() -> Reply? throws db.DbError` (None until a whole reply has come), `Buffered()`, `InReply()`. Limits: a bulk string up to 512 MB, nesting up to 256 levels |
| `Connect(host, port, timeoutMs) -> Client` | a connection; `timeoutMs` also bounds every read and write (`SetTimeout` changes it). `Over(own net.TcpStream)` wraps one already open |
| `Client.Call(string_view[] args)`, `Command(List<string>)` | any command; its reply (an error reply throws) |
| typed calls | `Ping`, `Get` (None when missing), `Set(key, value, expireSeconds = 0)`, `Del`, `Exists`, `Incr`, `IncrBy`, `Expire`, `Ttl`, `HSet`, `HGet`, `HGetAll -> List<Field>`, `LPush`, `RPush`, `LPop`, `RPop`, `LRange`, `SAdd`, `SMembers`, `SIsMember`, `Publish`, `Select`, `Auth(password)`, `AuthUser(user, password)`, `Hello(version)` (3 switches the connection to RESP3) |
| `Pipeline` + `Client.Run(ref p)` | `p.Add([...])` queues commands; `Run` sends them in one write and gives every reply in order (an error reply stays in the list) |
| `Multi`, `Exec -> List<Reply>?`, `Discard`, `Watch(keys)`, `Unwatch` | transactions: inside one, `Call` gives `+QUEUED`; `Exec` gives None when a watched key changed |
| `Subscribe`, `PSubscribe`, `Unsubscribe`, `PUnsubscribe`, `UnsubscribeAll`, `PUnsubscribeAll`, `Subscriptions()` | pub/sub, waiting for the server's confirmations |
| `NextMessage(ms) -> Message?` | the next `message`/`pmessage`/`smessage` (`kind`, `pattern`, `channel`, `payload`), or None after `ms` milliseconds; a RESP3 push that comes before a command's reply is kept for it |

AUTH sends the password as it is, as the protocol does; TLS is not there yet (it waits for the crypto module).

```okayscript run
import okay.db
import okay.db.redis as redis

string cmd = string("")
redis.AppendCommand(ref cmd, ["SET", "name", "a b\r\nc"])
print(redis.Show(redis.Reply.Bulk(cmd.Copy())))

redis.Reader r = redis.Reader()
r.Feed("*2\r\n$5\r\nhel")
redis.Reply? first = r.Next() catch Optional<redis.Reply>.None
print(first is None)
r.Feed("lo\r\n:42\r\n")
try {
    redis.Reply? got = try r.Next()
    match (got) {
        Has(v) => print(redis.Show(v))
        None => print("not yet")
    }
} catch (db.DbError e) {
    print(db.Describe(e))
}
```

```output
"*3\r\n$3\r\nSET\r\n$4\r\nname\r\n$6\r\na b\r\nc\r\n"
true
["hello", :42]
```

With a server (not run by the wiki check):

```text
import okay.db
import okay.db.redis as redis

function main() {
    try {
        redis.Client c = try redis.Connect("127.0.0.1", 6379, 2000)
        try c.Set("visits", "0")
        print(try c.Incr("visits"))
        redis.Pipeline p = redis.Pipeline()
        p.Add(["INCR", "visits"])
        p.Add(["GET", "visits"])
        List<redis.Reply> replies = try c.Run(ref p)
        print(redis.Show(replies.Get(1)))
    } catch (db.DbError e) {
        print(db.Describe(e))
    }
}
```

## Not done yet

- **MySQL and MariaDB, Microsoft SQL Server:** not implemented. Their sign-in needs hashing or TLS, which waits for
  the crypto module (cryptography is the one third-party part we use, and we do not write it).
- **Document and geospatial databases:** not implemented; the plan is in `docs/design/okayscript_db.md`.
- **TLS** for SQLite has no meaning; Redis TLS is not done yet. PostgreSQL's MD5 sign-in is refused (no MD5 in okay.crypto).
- The SQLite gaps listed above; the pool is for one thread.
- **Threads:** a program that uses a driver on a thread it starts with `spawn` is refused today (OS2084), because the
  number reader the drivers use (okay.text's `ParseF64Status`) is not yet safe to share between threads; that fix is
  under way in the library.
