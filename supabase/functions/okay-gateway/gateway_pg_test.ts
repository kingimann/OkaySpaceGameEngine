// OkayGateway end to end: gateway.ts in front of the REAL SQL (docs/sql/gateway.sql and the files before it) in a LOCAL,
// throwaway Postgres. Only Supabase Auth is faked (a map of made-up tokens to account ids); every database function call
// goes through psql as the service role, the way PostgREST's /rest/v1/rpc/<fn> would run it. So the argument names, the
// answers and the rules on both sides are checked together.
//
// Run by tests/scripts/test_gateway_pg.sh, which makes the database and sets OKAY_GW_PG_DB (and OKAY_SQL_TEST_PGHOST /
// PORT / USER). Skipped when OKAY_GW_PG_DB is not set. Node 22+ (`node --experimental-strip-types --test`) or Deno.
import test from "node:test";
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import process from "node:process";
import { type Config, type Deps, handleGateway, type RpcResult } from "./gateway.ts";
import { b64url, signInternal } from "./gwcrypto.ts";

const DB = process.env.OKAY_GW_PG_DB ?? "";
const PG = ["-h", process.env.OKAY_SQL_TEST_PGHOST ?? "", "-p", process.env.OKAY_SQL_TEST_PGPORT ?? "5432",
            "-U", process.env.OKAY_SQL_TEST_PGUSER ?? "postgres", "-X", "-q", "-At", "-v", "ON_ERROR_STOP=1", "-d", DB];

function psql(sql: string): { ok: boolean; out: string; err: string } {
  // one -c string: run as one request, the last statement's rows printed (Deno's spawnSync has no stdin `input`)
  const r = spawnSync("psql", [...PG, "-c", sql], { encoding: "utf8" });
  return { ok: r.status === 0, out: (r.stdout ?? "").trim(), err: (r.stderr ?? "").trim() };
}
function sql1(sql: string): string {
  const r = psql(sql);
  if (!r.ok) throw new Error(r.err);
  return r.out;
}

// The function's arguments (name and type) and whether it returns a set, looked up once.
const shapes = new Map<string, { args: { n: string; t: string }[]; set: boolean } | null>();
function shape(fn: string) {
  if (!shapes.has(fn)) {
    if (!/^[a-z_]+$/.test(fn)) throw new Error("bad function name");
    const out = sql1(`select json_build_object('set', p.proretset, 'args', coalesce((select json_agg(json_build_object('n', a.n, 't', a.t) order by a.i)
                        from unnest(p.proargnames, p.proargtypes::oid[]::regtype[]::text[]) with ordinality a(n, t, i)), '[]'))
                      from pg_proc p where p.pronamespace = 'public'::regnamespace and p.proname = '${fn}' order by p.pronargs desc limit 1`);
    shapes.set(fn, out ? JSON.parse(out) : null);
  }
  return shapes.get(fn)!;
}

/** POST /rest/v1/rpc/<fn> as the service role, through psql. */
function rpc(fn: string, args: Record<string, unknown>): RpcResult {
  const s = shape(fn);
  if (!s) return { ok: false, status: 404, body: { code: "PGRST202", message: `no function ${fn}` } };
  const tag = "gwj" + Math.random().toString(36).slice(2, 10);
  const J = `$${tag}$${JSON.stringify(args)}$${tag}$::jsonb`;
  const named = s.args.filter((a) => Object.hasOwn(args, a.n)).map((a) => {
    const v = a.t === "jsonb" ? `(${J} -> '${a.n}')`
      : a.t === "text[]" ? `(case jsonb_typeof(${J} -> '${a.n}') when 'array' then (select coalesce(array_agg(x), '{}') from jsonb_array_elements_text(${J} -> '${a.n}') x) end)`
      : `((${J} ->> '${a.n}')::${a.t})`;
    return `${a.n} => ${v}`;
  }).join(", ");
  const call = `public.${fn}(${named})`;
  const q = s.set ? `select coalesce(jsonb_agg(x), '[]'::jsonb)::text from ${call} x` : `select coalesce(to_jsonb(${call})::text, 'null')`;
  const r = psql(`set role service_role;\nselect set_config('request.jwt.claims', '{"role":"service_role"}', false);\n${q};`);
  if (!r.ok) return { ok: false, status: 400, body: { message: r.err.replace(/^.*ERROR:\s*/s, "").split("\n")[0] } };
  const last = r.out.split("\n").pop() ?? "null";
  return { ok: true, status: 200, body: JSON.parse(last) };
}

const NOW_S = Math.floor(Date.now() / 1000);
const U = {
  dev: "a0000000-0000-4000-8000-000000000001", admin: "a0000000-0000-4000-8000-000000000002",
  mod: "a0000000-0000-4000-8000-000000000003", staff: "a0000000-0000-4000-8000-000000000004",
  player: "a0000000-0000-4000-8000-000000000005", other: "a0000000-0000-4000-8000-000000000006",
};
const tokens = new Map<string, string>();
function session(sub: string): string {
  const enc = (o: unknown) => b64url(new TextEncoder().encode(JSON.stringify(o)));
  const t = `${enc({ alg: "HS256" })}.${enc({ sub, exp: NOW_S + 3600, role: "authenticated", aud: "authenticated", n: tokens.size })}.c2ln`;
  tokens.set(t, sub);
  return t;
}
const SECRET = new Uint8Array(32).fill(5);
const deps: Deps = {
  authUser: async (t) => tokens.has(t) ? { id: tokens.get(t)! } : null,
  rpc: async (fn, args) => rpc(fn, args),
  now: () => Date.now(),
  random: (n) => crypto.getRandomValues(new Uint8Array(n)),
};
const cfg: Config = { publicUrl: "https://proj.example.test", keyPepper: "pg-test-pepper-0123456789abcdefghijkl",   // lint-allow: secret (made up)
                      callers: { relay: { secret: SECRET, scopes: ["users.read", "security.report"] } },
                      adminIps: [], adminMfa: false, ipSource: "xff-first", skewSeconds: 300 };
async function call(method: string, path: string, o: { token?: string; key?: string; body?: unknown; ip?: string; headers?: Record<string, string> } = {}) {
  const headers: Record<string, string> = { "x-forwarded-for": o.ip ?? "203.0.113.20", ...(o.headers ?? {}) };
  if (o.token) headers.authorization = `Bearer ${o.token}`;
  if (o.key) headers["x-okay-api-key"] = o.key;
  if (o.body !== undefined) headers["content-type"] = "application/json";
  const res = await handleGateway(new Request(`https://proj.example.test/functions/v1/okay-gateway${path}`,
                                              { method, headers, body: o.body === undefined ? undefined : JSON.stringify(o.body) }), deps, cfg);
  const text = await res.text();
  return { status: res.status, json: text ? JSON.parse(text) : null, headers: res.headers };
}
async function signedCall(path: string, body: unknown, nonce: string, ip = "198.51.100.40") {
  const bytes = new TextEncoder().encode(JSON.stringify(body));
  const h = await signInternal("relay", SECRET, "POST", path, new URLSearchParams(), bytes, Math.floor(Date.now() / 1000), nonce);
  return call("POST", path, { body, ip, headers: h });
}

const skip = DB ? false : "OKAY_GW_PG_DB is not set (run tests/scripts/test_gateway_pg.sh)";

test("set up accounts in the local database", { skip }, () => {
  sql1(`insert into auth.users (id, email) values ${Object.entries(U).map(([n, id]) => `('${id}', '${n}@x')`).join(", ")};
        update public.profiles set username = split_part((select email from auth.users u where u.id = profiles.id), '@', 1);
        insert into public.profile_badges (owner, badge) values ('${U.dev}', 'developer'), ('${U.admin}', 'admin'), ('${U.mod}', 'moderator'), ('${U.staff}', 'staff');
        insert into public.leaderboards (user_id, board, name, score) values ('${U.player}', 'arcade', 'player', 1200), ('${U.other}', 'arcade', 'other', 900);`);
  assert.equal(sql1(`select count(*) from public.profile_badges where badge = 'developer'`), "1");
});

let key = "";
test("developer key: made through the auth route, stored as a hash, used on a developer route; no user ids leak", { skip }, async () => {
  const made = await call("POST", "/v1/auth/keys", { token: session(U.dev), body: { name: "my site", scopes: ["leaderboards.read"], days: 30 } });
  assert.equal(made.status, 201, JSON.stringify(made.json));
  key = made.json.key;
  // The secret is base64url, so it can hold "_" itself: take everything after "okk_<id>_", and search with strpos, not
  // LIKE, where "_" would match any character (a secret starting "x_" could make this check fail, a few runs in a hundred).
  const secret = key.slice("okk_".length + 12 + 1);
  assert.equal(secret.length, 43, key);
  const part = secret.slice(0, 8);
  assert.equal(sql1(`select count(*) from public.gw_api_keys where strpos(secret_hash, '${part}') > 0 or strpos(name, '${part}') > 0`), "0");
  const lb = await call("GET", "/v1/dev/leaderboard?board=arcade&limit=10", { key });
  assert.equal(lb.status, 200, JSON.stringify(lb.json));
  assert.deepEqual(lb.json.rows.map((r: { name: string }) => r.name), ["player", "other"]);
  assert.ok(!JSON.stringify(lb.json).includes(U.player), "no account ids");
  assert.equal(sql1(`select use_count from public.gw_api_keys where id = '${made.json.id}'`), "1", "the use is counted");
  const player = await call("POST", "/v1/auth/keys", { token: session(U.player), body: { name: "x", scopes: ["servers.read"] } });
  assert.equal(player.status, 403, "a plain player may not hold keys");
});

test("developer key: scope refused, revoked key refused on the next request, misuse becomes an incident", { skip }, async () => {
  const sv = await call("GET", "/v1/dev/servers", { key });
  assert.equal(sv.status, 403);
  const id = key.split("_")[1];
  const rv = await call("POST", "/v1/auth/keys/revoke", { token: session(U.dev), body: { key_id: id, reason: "test" } });
  assert.equal(rv.status, 200);
  for (let i = 0; i < 4; i++) assert.equal((await call("GET", "/v1/dev/leaderboard?board=arcade", { key, ip: `192.0.2.${i + 1}` })).status, 401);
  assert.equal(sql1(`select count(*) from public.gw_incidents where kind = 'key_misuse' and subject = 'key:${id}'`), "1");
  assert.equal(sql1(`select count(*) from public.admin_log where action = 'security_incident' and detail like 'key_misuse key:${id}%'`), "1");
  const admin = await call("GET", "/v1/admin/security/incidents?limit=20", { token: session(U.admin) });
  assert.equal(admin.status, 200);
  assert.ok(admin.json.rows.some((r: { kind: string; subject: string }) => r.kind === "key_misuse" && r.subject === `key:${id}`));
  assert.equal((await call("GET", "/v1/admin/security/incidents", { token: session(U.mod) })).status, 403, "a moderator may not read them");
});

test("admin: a moderator bans a player through the gateway; the player is refused; banning staff is refused and logged", { skip }, async () => {
  const ban = await call("POST", "/v1/admin/users/ban", { token: session(U.mod), body: { user_id: U.player, reason: "spam", hours: 2 } });
  assert.equal(ban.status, 200, JSON.stringify(ban.json));
  assert.equal(sql1(`select banned_by from public.site_bans where user_id = '${U.player}'`), U.mod);
  assert.equal(sql1(`select count(*) from public.admin_log where action = 'ban' and actor = '${U.mod}' and target = '${U.player}' and outcome = 'ok' and ip = '203.0.113.20'`), "1");
  const banned = await call("GET", "/v1/auth/session", { token: session(U.player) });
  assert.equal(banned.status, 403); assert.equal(banned.json.error, "banned");
  const up = await call("POST", "/v1/admin/users/ban", { token: session(U.mod), body: { user_id: U.staff, reason: "x", hours: 1 } });
  assert.equal(up.status, 403);
  assert.equal(sql1(`select count(*) from public.site_bans where user_id = '${U.staff}'`), "0");
  assert.equal(sql1(`select count(*) from public.admin_log where actor = '${U.mod}' and target = '${U.staff}' and outcome = 'refused'`), "1");
  assert.equal((await call("POST", "/v1/admin/users/badge", { token: session(U.staff), body: { user_id: U.other, badge: "beta", on: true } })).status, 200);
  assert.equal(sql1(`select count(*) from public.profile_badges where owner = '${U.other}' and badge = 'beta'`), "1");
  assert.equal((await call("POST", "/v1/admin/users/badge", { token: session(U.staff), body: { user_id: U.other, badge: "admin", on: true } })).status, 403);
  assert.equal((await call("POST", "/v1/admin/config", { token: session(U.admin), body: { key: "voice_relay", value: "relay.example.test:7000" } })).status, 200);
  assert.equal(sql1(`select value from public.app_config where key = 'voice_relay'`), "relay.example.test:7000");
  assert.equal((await call("POST", "/v1/admin/users/unban", { token: session(U.admin), body: { user_id: U.player } })).status, 200);
  assert.equal((await call("GET", "/v1/auth/session", { token: session(U.player) })).status, 200);
});

test("internal: a signed call works, its replay is refused, raises an incident and blocks the caller", { skip }, async () => {
  const nonce = "pg-nonce-" + Math.random().toString(36).slice(2, 14);
  const first = await signedCall("/v1/internal/users/state", { user_id: U.mod }, nonce);
  assert.equal(first.status, 200, JSON.stringify(first.json)); assert.equal(first.json.rank, 1);
  const again = await signedCall("/v1/internal/users/state", { user_id: U.mod }, nonce);
  assert.equal(again.status, 401); assert.equal(again.json.error, "replay");
  assert.equal(sql1(`select count(*) from public.gw_incidents where kind = 'replay' and subject = 'caller:relay'`), "1");
  const blocked = await signedCall("/v1/internal/users/state", { user_id: U.mod }, nonce + "x");
  assert.equal(blocked.status, 429, "an incident blocks the subject at the gateway for 15 minutes");
  sql1(`update public.gw_rate_buckets set blocked_until = null where key = '*|caller:relay'`);
  const rep = await signedCall("/v1/internal/security/report", { subject: "ip:198.51.100.99", kind: "flood", detail: "relay flood" }, nonce + "y");
  assert.equal(rep.status, 200, JSON.stringify(rep.json));
  assert.equal(sql1(`select count(*) from public.gw_incidents where kind = 'reported' and subject = 'ip:198.51.100.99'`), "1");
});

test("rate limits and brute force against the real counters", { skip }, async () => {
  let last = 0, retry = "";
  for (let i = 0; i < 121; i++) { const r = await call("GET", "/v1/public/status", { ip: "192.0.2.200" }); last = r.status; retry = r.headers.get("retry-after") ?? ""; }
  assert.equal(last, 429); assert.equal(retry, "60");
  assert.equal((await call("GET", "/v1/public/status", { ip: "192.0.2.201" })).status, 200, "another address is not affected");
  for (let i = 0; i < 10; i++) assert.equal((await call("GET", "/v1/auth/session", { token: "x.y.z", ip: "192.0.2.210" })).status, 401);
  assert.equal(sql1(`select count(*) from public.gw_incidents where kind = 'auth_bruteforce' and subject = 'ip:192.0.2.210'`), "1");
  assert.equal((await call("GET", "/v1/public/status", { ip: "192.0.2.210" })).status, 429, "the address is blocked after the incident");
  assert.ok(Number(sql1(`select count(*) from public.gw_security_log where kind = 'auth_failed' and ip = '192.0.2.210'`)) === 10);
});
