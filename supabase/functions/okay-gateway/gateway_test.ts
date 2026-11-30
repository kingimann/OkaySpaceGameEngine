// OkayGateway unit tests. Run under Node 22+ (`node --experimental-strip-types --test gateway_test.ts`) or Deno
// (`deno test --allow-all gateway_test.ts`). A fake Deps stands in for Supabase Auth and the database functions; the real
// SQL is tested by tests/scripts/test_gateway_sql.sh, and the two together by gateway_pg_test.ts. No network.
import test from "node:test";
import assert from "node:assert/strict";
import { type Config, configFromEnv, clientIp, type Deps, HANDLER_IDS, handleGateway, type RpcResult } from "./gateway.ts";
import { b64url, canonicalQuery, keyHash, parseApiKey, readSessionToken, sameText, signInternal } from "./gwcrypto.ts";
import { findRoute, groupOfPath, ROUTES } from "./routes.ts";
import { checkBody, checkQuery, jsonContentType, parseJson } from "./validate.ts";

const BASE = "https://proj.example.test/functions/v1/okay-gateway";
const PEPPER = "test-pepper-0123456789abcdef0123456789";   // lint-allow: secret (made up, tests only)
const SVC_SECRET = new Uint8Array(32).fill(9);
const NOW = 1_800_000_000_000;

const U = {
  player: "11111111-1111-4111-8111-111111111111",
  dev: "22222222-2222-4222-8222-222222222222",
  mod: "33333333-3333-4333-8333-333333333333",
  admin: "44444444-4444-4444-8444-444444444444",
  banned: "55555555-5555-4555-8555-555555555555",
  acbanned: "66666666-6666-4666-8666-666666666666",
  support: "77777777-7777-4777-8777-777777777777",
};
const RANK: Record<string, number> = { [U.mod]: 1, [U.admin]: 3 };

function jwt(sub: string, opts: { exp?: number; role?: string; alg?: string; aal?: string } = {}): string {
  const enc = (o: unknown) => b64url(new TextEncoder().encode(JSON.stringify(o)));
  return `${enc({ alg: opts.alg ?? "HS256", typ: "JWT" })}.${enc({ sub, exp: opts.exp ?? NOW / 1000 + 3600, role: opts.role ?? "authenticated",
                                                                  aud: "authenticated", aal: opts.aal ?? "aal1" })}.c2ln`;
}

interface Key { id: string; owner: string; secret_hash: string; scopes: string[]; revoked: boolean; expired: boolean; owner_allowed: boolean; name: string }

/** An in-memory stand-in for the gateway's database functions, close enough to gateway.sql for the routing tests. */
class FakeDb {
  calls: { fn: string; args: Record<string, unknown> }[] = [];
  events: Record<string, unknown>[] = [];
  keys = new Map<string, Key>();
  nonces = new Set<string>();
  hits = new Map<string, number>();
  blocked = new Set<string>();
  answers: Record<string, unknown> = {};      // forced answers for a function
  down = new Set<string>();                    // functions that fail
  sessions = new Set<string>();                // live session tokens
  rpc = async (fn: string, args: Record<string, unknown>): Promise<RpcResult> => {
    this.calls.push({ fn, args });
    if (this.down.has(fn)) return { ok: false, status: 500, body: { message: "down" } };
    if (fn in this.answers) return { ok: true, status: 200, body: this.answers[fn] };
    switch (fn) {
      case "gw_rate_take": {
        let allowed = true, denied: string | null = null;
        for (const c of args.p_checks as { key: string; limit: number }[]) {
          if (this.blocked.has(c.key)) { allowed = false; denied ??= c.key; continue; }
          const n = (this.hits.get(c.key) ?? 0) + 1;
          this.hits.set(c.key, n);
          if (n > c.limit) { allowed = false; denied ??= c.key; }
        }
        return { ok: true, status: 200, body: { allowed, retry_after: allowed ? 0 : 60, strikes: allowed ? 0 : 1, abusive: false, denied_key: denied } };
      }
      case "gw_log": this.events.push(...(args.p_events as Record<string, unknown>[])); return { ok: true, status: 200, body: [] };
      case "gw_user_state": {
        const id = args.p_user as string;
        return { ok: true, status: 200, body: { rank: RANK[id] ?? 0, site_banned: id === U.banned, ban_reason: id === U.banned ? "spam" : null,
                                                ban_until: null, exists: Object.values(U).includes(id) } };
      }
      case "ac_ban_check": return { ok: true, status: 200, body: { banned: args.p_user === U.acbanned, kind: "account", reason: "aimbot" } };
      case "admin_permissions_of": {
        const id = args.p_user as string;
        return { ok: true, status: 200, body: id === U.support ? ["dashboard.view", "users.read"] : (RANK[id] ?? 0) > 0 ? ["dashboard.view", "users.ban"] : [] };
      }
      case "gw_key_lookup": {
        const k = this.keys.get(args.p_id as string);
        return { ok: true, status: 200, body: k ? { ...k } : null };
      }
      case "gw_key_create": {
        if (args.p_owner !== U.dev && args.p_owner !== U.admin) return { ok: true, status: 200, body: { ok: false, error: "not_allowed" } };
        this.keys.set(args.p_id as string, { id: args.p_id as string, owner: args.p_owner as string, secret_hash: args.p_hash as string,
                                             scopes: args.p_scopes as string[], revoked: false, expired: false, owner_allowed: true, name: args.p_name as string });
        return { ok: true, status: 200, body: { ok: true, id: args.p_id, expires_at: "2027-01-01T00:00:00Z" } };
      }
      case "gw_key_list": return { ok: true, status: 200, body: [...this.keys.values()].filter((k) => k.owner === args.p_owner).map((k) => ({ id: k.id, name: k.name })) };
      case "gw_key_revoke": {
        const k = this.keys.get(args.p_id as string);
        if (!k || (!args.p_as_admin && k.owner !== args.p_actor)) return { ok: true, status: 200, body: "not_found" };
        if (args.p_as_admin && (RANK[args.p_actor as string] ?? 0) < 3) return { ok: true, status: 200, body: "forbidden" };
        k.revoked = true; return { ok: true, status: 200, body: "ok" };
      }
      case "gw_key_rotate": {
        const k = this.keys.get(args.p_old_id as string);
        if (!k || k.owner !== args.p_owner) return { ok: true, status: 200, body: { ok: false, error: "not_found" } };
        k.revoked = true;
        this.keys.set(args.p_new_id as string, { ...k, id: args.p_new_id as string, secret_hash: args.p_new_hash as string, revoked: false });
        return { ok: true, status: 200, body: { ok: true, id: args.p_new_id, expires_at: "2027-01-01T00:00:00Z" } };
      }
      case "gw_nonce_use": {
        const k = `${args.p_caller}/${args.p_nonce}`;
        const fresh = !this.nonces.has(k); this.nonces.add(k);
        return { ok: true, status: 200, body: fresh };
      }
      case "gw_admin_ban": case "gw_admin_unban": case "gw_admin_set_badge": case "gw_admin_set_verified": case "gw_admin_set_config":
        return { ok: true, status: 200, body: (RANK[args.p_actor as string] ?? 0) >= 1 ? "ok" : "forbidden" };
      case "gw_admin_security": return { ok: true, status: 200, body: { rows: [{ kind: "replay", subject: "caller:relay" }] } };
      case "gw_public_info": return { ok: true, status: 200, body: { maintenance: "off" } };
      case "gw_dev_leaderboard": return { ok: true, status: 200, body: [{ rank: 1, name: "alice", score: 10 }] };
      case "gw_dev_servers": return { ok: true, status: 200, body: [] };
      case "gw_dev_profile": return { ok: true, status: 200, body: { id: args.p_user, username: "dev" } };
      case "gw_user_state_x": return { ok: true, status: 200, body: null };
      case "gw_incident_raise": return { ok: true, status: 200, body: 7 };
      case "admin_set_config": return { ok: true, status: 200, body: "confirm_needed" };
      default: return { ok: false, status: 404, body: { code: "PGRST202" } };
    }
  };
  fn(name: string) { return this.calls.filter((c) => c.fn === name); }
  kinds() { return this.events.map((e) => e.kind); }
}

function setup(over: Partial<Config> = {}) {
  const db = new FakeDb();
  let seed = 1;
  const deps: Deps = {
    authUser: async (t) => {
      if (!db.sessions.has(t)) return null;
      const payload = JSON.parse(new TextDecoder().decode(Uint8Array.from(atob(t.split(".")[1].replace(/-/g, "+").replace(/_/g, "/")), (c) => c.charCodeAt(0))));
      return { id: payload.sub };
    },
    rpc: db.rpc,
    now: () => NOW,
    random: (n) => Uint8Array.from({ length: n }, () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) & 255),
  };
  const cfg: Config = { publicUrl: "https://proj.example.test", keyPepper: PEPPER,
                        callers: { relay: { secret: SVC_SECRET, scopes: ["security.report", "users.read"] }, stats: { secret: SVC_SECRET, scopes: ["stats.write"] } },
                        adminIps: [], adminMfa: false, ipSource: "xff-first", skewSeconds: 300, ...over };
  const session = (sub: string, o = {}) => { const t = jwt(sub, o); db.sessions.add(t); return t; };
  const call = async (method: string, path: string, init: { headers?: Record<string, string>; body?: unknown; raw?: BodyInit; ip?: string } = {}) => {
    const headers: Record<string, string> = { "x-forwarded-for": init.ip ?? "203.0.113.5", ...(init.headers ?? {}) };
    let body: BodyInit | undefined = init.raw;
    if (init.body !== undefined) { body = JSON.stringify(init.body); headers["content-type"] ??= "application/json"; }
    const res = await handleGateway(new Request(BASE + path, { method, headers, body }), deps, cfg);
    const text = await res.text();
    return { status: res.status, headers: res.headers, json: text ? JSON.parse(text) : null, text };
  };
  return { db, deps, cfg, session, call };
}
const bearer = (t: string) => ({ authorization: `Bearer ${t}` });

async function devKey(s: ReturnType<typeof setup>, scopes = ["leaderboards.read"]) {
  const r = await s.call("POST", "/v1/auth/keys", { headers: bearer(s.session(U.dev)), body: { name: "site", scopes } });
  assert.equal(r.status, 201, r.text);
  return r.json.key as string;
}

// ---- the table ---------------------------------------------------------------------------------------------------------
test("the route table: every route has a handler, a group that matches its path, limits, and unique ids", () => {
  assert.deepEqual([...ROUTES.map((r) => r.id)].sort(), [...HANDLER_IDS].sort());
  assert.equal(new Set(ROUTES.map((r) => r.id)).size, ROUTES.length);
  assert.equal(new Set(ROUTES.map((r) => r.method + r.path)).size, ROUTES.length);
  for (const r of ROUTES) {
    assert.equal(groupOfPath(r.path), r.group, `${r.id} sits under its own group's prefix`);
    assert.ok(r.rate.ip > 0 && r.rate.window > 0, `${r.id} has an address limit`);
    if (r.group !== "public") assert.ok(r.rate.subject > 0, `${r.id} has a per-caller limit`);
    if (r.method === "GET") assert.equal(r.maxBody, 0, `${r.id}: GET takes no body`);
    if (r.method === "POST") assert.ok(r.body && r.maxBody > 0 && r.maxBody <= 65536, `${r.id}: POST has a schema and a size`);
    if (r.group === "admin") assert.ok(r.permission && r.rank !== undefined, `${r.id}: admin routes name a rank and a permission`);
    if (r.group === "internal") assert.ok(r.scope, `${r.id}: internal routes name a scope`);
    if (r.group === "developer" && r.id !== "dev.whoami") assert.ok(r.scope, `${r.id}: developer routes name a scope`);
    if (r.cache) assert.equal(r.group, "public", "only public answers may be cached");
  }
  assert.equal(findRoute("GET", "/auth/keys").route?.id, "auth.keys.list");
  assert.equal(findRoute("DELETE", "/auth/keys").otherMethod, true);
  assert.equal(findRoute("GET", "/nope").route, undefined);
});

// ---- versions and routing ------------------------------------------------------------------------------------------------
test("versions: /v1 works, other versions and unversioned paths are refused, the answer names the version", async () => {
  const s = setup();
  const ok = await s.call("GET", "/v1/public/status");
  assert.equal(ok.status, 200);
  assert.equal(ok.headers.get("x-okay-api-version"), "v1");
  assert.equal(ok.json.api, "v1");
  for (const p of ["/v2/public/status", "/v0/public/status"]) {
    const r = await s.call("GET", p);
    assert.equal(r.status, 404); assert.equal(r.json.error, "unsupported_version"); assert.deepEqual(r.json.supported, ["v1"]);
  }
  assert.equal((await s.call("GET", "/public/status")).status, 404);
  assert.equal((await s.call("GET", "/v1/public/nothing")).status, 404);
  assert.equal((await s.call("POST", "/v1/public/status", { body: {} })).status, 405);
  // a path passed without the function name (local runs) routes the same
  const local = await handleGateway(new Request("http://localhost/v1/public/status"), s.deps, s.cfg);
  assert.equal(local.status, 200);
});

// ---- public -----------------------------------------------------------------------------------------------------------
test("public: no account needed, cacheable pointers, and downloads point at the public bucket (never served here)", async () => {
  const s = setup();
  const d = await s.call("GET", "/v1/public/downloads");
  assert.equal(d.status, 200);
  assert.equal(d.json.versions_json, "https://proj.example.test/storage/v1/object/public/releases/versions.json");
  assert.match(d.headers.get("cache-control") ?? "", /^public, max-age=300$/);
  assert.equal(d.headers.get("access-control-allow-origin"), "*");
  assert.ok(d.text.length < 400, "a pointer, not a file");
  const v = await s.call("GET", "/v1/public/version");
  assert.deepEqual(v.json.supported, ["v1"]); assert.equal(v.json.server.maintenance, "off");
  assert.equal(s.db.fn("gw_user_state").length, 0, "public routes never look up an account");
  s.db.down.add("gw_rate_take");
  assert.equal((await s.call("GET", "/v1/public/status")).status, 200, "public pointers stay up when the counter store is down");
});

test("public: preflight only for public routes", async () => {
  const s = setup();
  const a = await s.call("OPTIONS", "/v1/public/status");
  assert.equal(a.status, 204); assert.equal(a.headers.get("access-control-allow-origin"), "*");
  const b = await s.call("OPTIONS", "/v1/admin/whoami");
  assert.equal(b.status, 204); assert.equal(b.headers.get("access-control-allow-origin"), null);
});

// ---- auth ---------------------------------------------------------------------------------------------------------------
test("auth: a live session works; missing, junk, expired, unsigned, anon-role and dead tokens are refused and logged", async () => {
  const s = setup();
  const good = await s.call("GET", "/v1/auth/session", { headers: bearer(s.session(U.player)) });
  assert.equal(good.status, 200); assert.equal(good.json.user_id, U.player); assert.equal(good.json.rank, 0);
  const cases: [string, Record<string, string>][] = [
    ["none", {}],
    ["junk", bearer("abc")],
    ["expired", bearer(s.session(U.player, { exp: NOW / 1000 - 1 }))],
    ["alg none", bearer(s.session(U.player, { alg: "none" }))],
    ["anon role", bearer(s.session(U.player, { role: "anon" }))],
    ["not live at Supabase Auth", bearer(jwt(U.player, { exp: NOW / 1000 + 7200 }))],
    ["basic", { authorization: "Basic dXNlcjpwdw==" }],
  ];
  for (const [what, h] of cases) {
    const before = s.db.fn("gw_user_state").length;
    const r = await s.call("GET", "/v1/auth/session", { headers: h });
    assert.equal(r.status, 401, what);
    assert.equal(s.db.fn("gw_user_state").length, before, `${what}: no account lookup`);
  }
  assert.equal(s.db.kinds().filter((k) => k === "auth_failed").length, cases.length);
  assert.ok(!JSON.stringify(s.db.events).includes("c2ln"), "no token text in the log");
});

test("auth: a token whose account differs from what Supabase Auth says is refused", async () => {
  const s = setup();
  const t = jwt(U.player); s.db.sessions.add(t);
  s.deps.authUser = async () => ({ id: U.admin });
  assert.equal((await s.call("GET", "/v1/auth/session", { headers: bearer(t) })).status, 401);
});

test("auth: site bans and anti-cheat bans (session-ticket's check) are refused", async () => {
  const s = setup();
  const a = await s.call("GET", "/v1/auth/session", { headers: bearer(s.session(U.banned)) });
  assert.equal(a.status, 403); assert.equal(a.json.error, "banned");
  const b = await s.call("GET", "/v1/auth/session", { headers: { ...bearer(s.session(U.acbanned)), "x-forwarded-for": "198.51.100.7" } });
  assert.equal(b.status, 403); assert.match(b.json.message, /account/);
  const ac = s.db.fn("ac_ban_check").at(-1)!;
  assert.deepEqual(ac.args.p_ips, ["198.51.100.7"], "the caller's addresses go to the address-ban check");
  assert.equal(s.db.kinds().filter((k) => k === "banned").length, 2);
  s.db.down.add("ac_ban_check");
  assert.equal((await s.call("GET", "/v1/auth/session", { headers: bearer(s.session(U.player)) })).status, 503, "a failed ban check refuses");
});

test("auth: an API key is not a session", async () => {
  const s = setup();
  const key = await devKey(s);
  assert.equal((await s.call("GET", "/v1/auth/session", { headers: { authorization: `Bearer ${key}` } })).status, 401);
  assert.equal((await s.call("GET", "/v1/auth/session", { headers: { ...bearer(s.session(U.player)), "x-okay-api-key": key } })).status, 401);
});

// ---- API keys -------------------------------------------------------------------------------------------------------------
test("keys: made by a developer, shown once, only a hash stored; a player may not make one", async () => {
  const s = setup();
  const key = await devKey(s);
  const p = parseApiKey(key)!;
  assert.ok(p, "okk_<id>_<secret>");
  const stored = s.db.keys.get(p.id)!;
  assert.equal(stored.secret_hash, await keyHash(PEPPER, p.id, p.secret));
  assert.ok(!JSON.stringify(s.db.calls).includes(p.secret), "the secret never reaches the database");
  const list = await s.call("GET", "/v1/auth/keys", { headers: bearer(s.session(U.dev)) });
  assert.ok(!list.text.includes(p.secret) && !list.text.includes(stored.secret_hash), "the list shows neither secret nor hash");
  const no = await s.call("POST", "/v1/auth/keys", { headers: bearer(s.session(U.player)), body: { name: "x", scopes: ["servers.read"] } });
  assert.equal(no.status, 403);
  const none = setup({ keyPepper: null });
  assert.equal((await none.call("POST", "/v1/auth/keys", { headers: bearer(none.session(U.dev)), body: { name: "x", scopes: ["servers.read"] } })).status, 503,
               "no pepper, no keys");
});

test("keys: scopes are enforced on every developer route; the use is logged", async () => {
  const s = setup();
  const key = await devKey(s, ["leaderboards.read"]);
  const h = { "x-okay-api-key": key };
  const lb = await s.call("GET", "/v1/dev/leaderboard?board=arcade&limit=5", { headers: h });
  assert.equal(lb.status, 200); assert.equal(lb.json.rows[0].name, "alice");
  assert.equal(s.db.fn("gw_dev_leaderboard")[0].args.p_limit, 5);
  const sv = await s.call("GET", "/v1/dev/servers", { headers: h });
  assert.equal(sv.status, 403); assert.equal(sv.json.error, "missing_scope");
  assert.ok(s.db.kinds().includes("key_use") && s.db.kinds().includes("key_scope"));
  const who = await s.call("GET", "/v1/dev/whoami", { headers: { authorization: `Bearer ${key}` } });
  assert.equal(who.status, 200); assert.deepEqual(who.json.scopes, ["leaderboards.read"]);
});

test("keys: wrong secret, unknown id, malformed, revoked, expired and disallowed owners are refused", async () => {
  const s = setup();
  const key = await devKey(s, ["servers.read"]);
  const p = parseApiKey(key)!;
  const tryKey = (k: string) => s.call("GET", "/v1/dev/servers", { headers: { "x-okay-api-key": k } });
  const wrong = `okk_${p.id}_${"A".repeat(43)}`;
  assert.equal((await tryKey(wrong)).json.error, "invalid_api_key");
  assert.equal((await tryKey(`okk_zzzzzzzzzzzz_${p.secret}`)).json.error, "invalid_api_key", "an unknown id looks the same as a wrong secret");
  assert.equal((await tryKey("okk_short")).status, 401);
  assert.equal((await s.call("GET", "/v1/dev/servers")).status, 401, "no key");
  assert.equal((await s.call("GET", "/v1/dev/servers", { headers: bearer(s.session(U.dev)) })).status, 401, "a session is not a key");
  s.db.keys.get(p.id)!.expired = true;
  assert.equal((await tryKey(key)).json.error, "expired_api_key");
  s.db.keys.get(p.id)!.expired = false; s.db.keys.get(p.id)!.owner_allowed = false;
  assert.equal((await tryKey(key)).status, 403);
  s.db.keys.get(p.id)!.owner_allowed = true;
  assert.equal((await tryKey(key)).status, 200);
  const rv = await s.call("POST", "/v1/auth/keys/revoke", { headers: bearer(s.session(U.dev)), body: { key_id: p.id } });
  assert.equal(rv.status, 200);
  const after = await tryKey(key);
  assert.equal(after.status, 401); assert.equal(after.json.error, "revoked_api_key", "revocation is checked on every request");
  for (const k of ["key_invalid", "key_expired", "key_revoked"]) assert.ok(s.db.kinds().includes(k), k);
});

test("keys: rotate gives a new working key and ends the old one; another user cannot revoke or rotate mine", async () => {
  const s = setup();
  const key = await devKey(s, ["servers.read"]);
  const p = parseApiKey(key)!;
  assert.equal((await s.call("POST", "/v1/auth/keys/revoke", { headers: bearer(s.session(U.player)), body: { key_id: p.id } })).status, 404);
  assert.equal((await s.call("POST", "/v1/auth/keys/rotate", { headers: bearer(s.session(U.player)), body: { key_id: p.id } })).status, 404);
  const r = await s.call("POST", "/v1/auth/keys/rotate", { headers: bearer(s.session(U.dev)), body: { key_id: p.id } });
  assert.equal(r.status, 201); assert.equal(r.json.replaces, p.id);
  assert.equal((await s.call("GET", "/v1/dev/servers", { headers: { "x-okay-api-key": key } })).status, 401);
  assert.equal((await s.call("GET", "/v1/dev/servers", { headers: { "x-okay-api-key": r.json.key } })).status, 200);
});

// ---- internal -------------------------------------------------------------------------------------------------------------
async function signed(s: ReturnType<typeof setup>, path: string, body: unknown, o: { caller?: string; secret?: Uint8Array; ts?: number; nonce?: string; tamper?: string } = {}) {
  const bytes = new TextEncoder().encode(JSON.stringify(body));
  const url = new URL(BASE + path);
  const h = await signInternal(o.caller ?? "relay", o.secret ?? SVC_SECRET, "POST", path.split("?")[0],
                               url.searchParams, bytes, o.ts ?? NOW / 1000, o.nonce ?? b64url(crypto.getRandomValues(new Uint8Array(18))));
  return s.call("POST", path, { headers: { ...h, "content-type": "application/json" }, raw: o.tamper ?? JSON.stringify(body) });
}

test("internal: a signed request works once; replay, tampering, wrong key, unknown caller, old clock and missing scope are refused", async () => {
  const s = setup();
  const body = { user_id: U.banned };
  const nonce = "nonce-0123456789abcdef";
  const ok = await signed(s, "/v1/internal/users/state", body, { nonce });
  assert.equal(ok.status, 200, ok.text); assert.equal(ok.json.site_banned, true);
  const replay = await signed(s, "/v1/internal/users/state", body, { nonce });
  assert.equal(replay.status, 401); assert.equal(replay.json.error, "replay");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { tamper: JSON.stringify({ user_id: U.player }) })).json.error, "bad_signature");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { secret: new Uint8Array(32).fill(1) })).json.error, "bad_signature");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { caller: "nobody" })).json.error, "bad_signature");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { ts: NOW / 1000 - 301 })).json.error, "stale_request");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { ts: NOW / 1000 + 301 })).json.error, "stale_request");
  assert.equal((await signed(s, "/v1/internal/users/state", body, { caller: "stats" })).status, 403, "stats lacks users.read");
  assert.equal((await s.call("POST", "/v1/internal/users/state", { body })).status, 401, "unsigned");
  assert.equal((await s.call("POST", "/v1/internal/users/state", { headers: bearer(s.session(U.admin)), body })).status, 401, "a session is not a signature");
  const k = s.db.kinds();
  assert.ok(k.includes("replay") && k.includes("signature_invalid") && k.includes("internal_call"));
  assert.equal(s.db.fn("gw_nonce_use").length, 2, "a nonce is spent only after the signature and scope check out (the good call and its replay)");
});

test("internal: the signature covers the route, so a request signed for one route fails on another", async () => {
  const s = setup();
  const bytes = new TextEncoder().encode(JSON.stringify({ user_id: U.player }));
  const h = await signInternal("relay", SVC_SECRET, "POST", "/v1/internal/users/state", new URLSearchParams(), bytes, NOW / 1000, "nonce-aaaaaaaaaaaaaaaa");
  const r = await s.call("POST", "/v1/internal/security/report", { headers: { ...h, "content-type": "application/json" }, raw: bytes });
  assert.equal(r.status, 401);
  const rep = await signed(s, "/v1/internal/security/report", { subject: "ip:198.51.100.9", kind: "flood", detail: "10k packets/s" });
  assert.equal(rep.status, 200); assert.equal(rep.json.incident, 7);
  assert.equal(s.db.fn("gw_incident_raise")[0].args.p_subject, "ip:198.51.100.9");
});

test("internal: Python (scripts/gateway_sign.py) and TypeScript sign the same request the same way", async () => {
  const h = await signInternal("relay", new Uint8Array(32).fill(9), "POST", "/v1/internal/users/state", new URLSearchParams("b=2&a=1"),
    new TextEncoder().encode('{"user_id":"11111111-1111-4111-8111-111111111111"}'), 1800000000, "nonce-0123456789abcdef");
  assert.equal(h["x-okay-signature"], "d957bf18385dec3194032a7c73c92baf72b44e6192a78cd9f14b1f3f6d2d5283");   // the same constant as its self-test
});

// ---- admin ------------------------------------------------------------------------------------------------------------------
test("admin: rank here, then the database's permission; players and keys never get in; every action logged", async () => {
  const s = setup();
  const target = { user_id: U.player, reason: "spam", hours: 24 };
  const asPlayer = await s.call("POST", "/v1/admin/users/ban", { headers: bearer(s.session(U.player)), body: target });
  assert.equal(asPlayer.status, 403);
  assert.equal(s.db.fn("gw_admin_ban").length, 0, "a player never reaches the admin function");
  const key = await devKey(s);
  assert.equal((await s.call("POST", "/v1/admin/users/ban", { headers: { authorization: `Bearer ${key}` }, body: target })).status, 401);
  const asMod = await s.call("POST", "/v1/admin/users/ban", { headers: bearer(s.session(U.mod)), body: target });
  assert.equal(asMod.status, 200);
  const call = s.db.fn("gw_admin_ban")[0].args;
  assert.equal(call.p_actor, U.mod, "the actor is the verified session, never the body");
  assert.equal(call.p_ip, "203.0.113.5");
  assert.ok(s.db.kinds().includes("admin_action") && s.db.kinds().includes("admin_denied"));
  // staff-only route: a moderator is turned away here
  assert.equal((await s.call("POST", "/v1/admin/users/badge", { headers: bearer(s.session(U.mod)), body: { user_id: U.player, badge: "beta", on: true } })).status, 403);
  // the database says no -> 403 and admin_denied
  s.db.answers.gw_admin_unban = "forbidden";
  assert.equal((await s.call("POST", "/v1/admin/users/unban", { headers: bearer(s.session(U.mod)), body: { user_id: U.mod } })).status, 403);
  s.db.answers.gw_admin_unban = "rate_limited";
  assert.equal((await s.call("POST", "/v1/admin/users/unban", { headers: bearer(s.session(U.mod)), body: { user_id: U.player } })).status, 429);
  // an actor field in the body is an unknown field
  assert.equal((await s.call("POST", "/v1/admin/users/unban", { headers: bearer(s.session(U.admin)), body: { user_id: U.player, actor: U.admin } })).status, 400);
});

test("admin: whoami for support (rank 0) needs dashboard.view; players are refused", async () => {
  const s = setup();
  assert.equal((await s.call("GET", "/v1/admin/whoami", { headers: bearer(s.session(U.support)) })).status, 200);
  assert.equal((await s.call("GET", "/v1/admin/whoami", { headers: bearer(s.session(U.player)) })).status, 403);
});

test("admin: optional address list and second factor", async () => {
  const s = setup({ adminIps: ["192.0.2.10"], adminMfa: true });
  const h = bearer(s.session(U.admin));
  assert.equal((await s.call("GET", "/v1/admin/security/log", { headers: h })).status, 403, "wrong address");
  const noMfa = await s.call("GET", "/v1/admin/security/log", { headers: h, ip: "192.0.2.10" });
  assert.equal(noMfa.status, 403); assert.equal(noMfa.json.error, "mfa_required");
  const mfa = await s.call("GET", "/v1/admin/security/log", { headers: bearer(s.session(U.admin, { aal: "aal2" })), ip: "192.0.2.10" });
  assert.equal(mfa.status, 200); assert.equal(mfa.json.rows[0].kind, "replay");
});

test("admin: controlled settings need a second factor and go through admin_set_config", async () => {
  const s = setup();
  s.db.answers.gw_admin_set_config = "controlled";
  const no = await s.call("POST", "/v1/admin/config", { headers: bearer(s.session(U.admin)), body: { key: "maintenance", value: "on" } });
  assert.equal(no.status, 403); assert.equal(s.db.fn("admin_set_config").length, 0);
  const yes = await s.call("POST", "/v1/admin/config", { headers: bearer(s.session(U.admin, { aal: "aal2" })), body: { key: "maintenance", value: "on" } });
  assert.equal(yes.status, 409, "admin_set_config asked for the typed confirmation");
  assert.equal(s.db.fn("admin_set_config")[0].args.p_actor, U.admin);
});

// ---- rate limits -------------------------------------------------------------------------------------------------------------
test("rate limits: per address before sign-in, per account after; 429 with Retry-After; blocked subjects refused", async () => {
  const s = setup();
  const t = s.session(U.player);
  for (let i = 0; i < 60; i++) assert.equal((await s.call("GET", "/v1/auth/session", { headers: bearer(t) })).status, 200);
  const over = await s.call("GET", "/v1/auth/session", { headers: bearer(t) });
  assert.equal(over.status, 429); assert.equal(over.headers.get("retry-after"), "60");
  assert.ok(s.db.kinds().includes("rate_limited"));
  // another address and another account still get in
  assert.equal((await s.call("GET", "/v1/auth/session", { headers: bearer(s.session(U.dev)), ip: "203.0.113.77" })).status, 200);
  // an address an incident blocked ("*|ip:...") is refused before any Auth call
  s.db.blocked.add("*|ip:198.51.100.200");
  const calls = s.db.calls.length;
  const b = await s.call("GET", "/v1/public/status", { ip: "198.51.100.200" });
  assert.equal(b.status, 429); assert.ok(s.db.kinds().includes("blocked"));
  assert.ok(!s.db.calls.slice(calls).some((c) => c.fn === "gw_user_state"));
  // the per-address limit runs before the token is even read: a flood of bad tokens from one address stops at 60
  const f = setup();
  let last = 0;
  for (let i = 0; i < 62; i++) last = (await f.call("GET", "/v1/auth/session", { headers: bearer("junk"), ip: "192.0.2.33" })).status;
  assert.equal(last, 429);
  f.db.down.add("gw_rate_take");
  assert.equal((await f.call("GET", "/v1/auth/session", { headers: bearer(f.session(U.player)) })).status, 503, "no counter store: closed, not open");
});

test("rate limits: the abusive flag from the store is logged", async () => {
  const s = setup();
  s.db.answers.gw_rate_take = { allowed: false, retry_after: 240, strikes: 3, abusive: true, denied_key: "auth.session|user:x" };
  const r = await s.call("GET", "/v1/public/status");
  assert.equal(r.status, 429); assert.equal(r.headers.get("retry-after"), "240");
  assert.ok(s.db.kinds().includes("abusive"));
});

// ---- payload limits and validation ------------------------------------------------------------------------------------------
test("payloads: Content-Length over the limit is refused before reading; a streamed body is cut at the limit", async () => {
  const s = setup();
  const h = { ...bearer(s.session(U.admin)), "content-type": "application/json" };
  const big = JSON.stringify({ user_id: U.player, reason: "x".repeat(2000), hours: 1 });
  const r = await s.call("POST", "/v1/admin/users/ban", { headers: h, raw: big });
  assert.equal(r.status, 413);
  let pulled = 0;
  const stream = new ReadableStream<Uint8Array>({ pull(c) { pulled++; if (pulled > 100) c.close(); else c.enqueue(new Uint8Array(512).fill(32)); } });
  const res = await handleGateway(new Request(BASE + "/v1/admin/users/ban", { method: "POST", headers: h, body: stream, duplex: "half" } as RequestInit),
                                  s.deps, s.cfg);
  assert.equal(res.status, 413); assert.ok(pulled < 10, `stopped reading after ${pulled} pieces`);
  assert.equal((await s.call("GET", "/v1/public/status", { headers: { "content-length": "5" } })).status, 413, "a GET takes no body");
  assert.ok(s.db.kinds().includes("payload_too_large"));
});

test("validation: strict content type, JSON objects only, unknown fields, types, ranges, formats, control characters", async () => {
  const s = setup();
  const t = s.session(U.admin);
  const post = (body: unknown, ct = "application/json") =>
    s.call("POST", "/v1/admin/users/ban", { headers: { ...bearer(t), "content-type": ct }, raw: typeof body === "string" ? body : JSON.stringify(body) });
  const good = { user_id: U.player, reason: "spam", hours: 1 };
  assert.equal((await post(good)).status, 200);
  assert.equal((await post(good, "application/json; charset=utf-8")).status, 200);
  for (const ct of ["text/plain", "application/x-www-form-urlencoded", "application/json; charset=latin1", "multipart/form-data"]) {
    assert.equal((await post(good, ct)).status, 415, ct);
  }
  const bad: [string, unknown][] = [
    ["not JSON", "{nope"], ["an array", [good]], ["a string", "\"x\""],
    ["unknown field", { ...good, admin: true }], ["missing field", { user_id: U.player, reason: "x" }],
    ["wrong type", { ...good, hours: "1" }], ["fraction", { ...good, hours: 1.5 }], ["out of range", { ...good, hours: -1 }],
    ["not an id", { ...good, user_id: "../../etc" }], ["control character", { ...good, reason: "a\u0000b" }],
    ["newline", { ...good, reason: "line1\nline2" }], ["too deep", "{\"a\":{\"b\":{\"c\":{\"d\":{\"e\":1}}}}}"],
  ];
  for (const [what, body] of bad) assert.equal((await post(body)).status, 400, what);
  const q = await s.call("GET", "/v1/admin/security/log?limit=5&evil=1", { headers: bearer(t) });
  assert.equal(q.status, 400);
  assert.equal((await s.call("GET", "/v1/admin/security/log?limit=5&limit=6", { headers: bearer(t) })).status, 400, "a parameter twice");
  assert.equal((await s.call("GET", "/v1/admin/security/log?limit=99999", { headers: bearer(t) })).status, 400);
  assert.equal((await s.call("GET", "/v1/auth/session?x=1", { headers: bearer(t) })).status, 400, "no query on a route without one");
});

test("validate.ts on its own", () => {
  assert.ok(jsonContentType("Application/JSON")); assert.ok(!jsonContentType(null)); assert.ok(!jsonContentType("application/jsonp"));
  assert.deepEqual(checkBody({ a: "x" }, { a: { t: "str", max: 2 } }), { ok: true, value: { a: "x" } });
  assert.equal(checkBody({ a: "xyz" }, { a: { t: "str", max: 2 } }).ok, false);
  assert.equal(checkBody({ a: "\ud800" }, { a: { t: "str", max: 2 } }).ok, false, "a lone surrogate");
  assert.equal(checkBody({ s: ["a", 1] }, { s: { t: "strs", min: 1, max: 3, itemMax: 5 } }).ok, false);
  assert.equal(checkBody({ s: [] }, { s: { t: "strs", min: 1, max: 3, itemMax: 5 } }).ok, false);
  assert.equal(checkBody({}, { o: { t: "bool", opt: true } }).ok, true);
  assert.equal(checkBody({ ["__proto__"]: 1 }, { a: { t: "bool", opt: true } }).ok, false, "an own __proto__ field is unknown");
  assert.equal(checkBody(JSON.parse("{\"__proto__\":{\"x\":1}}"), { a: { t: "bool", opt: true } }).ok, false, "a __proto__ field from JSON is unknown");
  assert.deepEqual(checkQuery(new URLSearchParams("n=12"), { n: { t: "int", min: 1, max: 20 } }), { ok: true, value: { n: 12 } });
  assert.equal(checkQuery(new URLSearchParams("n=1e3"), { n: { t: "int", min: 1, max: 2000 } }).ok, false);
  assert.equal(parseJson(new Uint8Array([0x7b, 0xff, 0x7d])).ok, false, "invalid UTF-8");
  assert.equal(parseJson(new TextEncoder().encode("{\"a\":\"[[[[[[\"}")).ok, true, "brackets inside a string are not depth");
});

// ---- the pieces ---------------------------------------------------------------------------------------------------------------
test("crypto pieces: token reading, constant-length compare, canonical query, config from the environment", async () => {
  assert.equal(readSessionToken(jwt(U.player), NOW / 1000).ok, true);
  assert.equal(readSessionToken("a.b", 0).ok, false);
  assert.equal(readSessionToken(jwt("not-a-uuid"), NOW / 1000).ok, false);
  assert.equal(readSessionToken("x".repeat(9000), 0).ok, false);
  assert.ok(sameText("abc", "abc") && !sameText("abc", "abd") && !sameText("abc", "abcd"));
  assert.equal(canonicalQuery(new URLSearchParams("b=2&a=1&a=0")), "a=0&a=1&b=2");
  const { cfg, problems } = configFromEnv((n) => ({
    SUPABASE_URL: "https://proj.example.test/", OKAY_GATEWAY_KEY_PEPPER: "tiny-pepper-value",
    OKAY_GATEWAY_CALLERS: JSON.stringify({ relay: { secret: b64url(SVC_SECRET), scopes: ["users.read"] }, BAD: { secret: "x", scopes: [] } }),
    OKAY_GATEWAY_ADMIN_IPS: " 192.0.2.1 , ", OKAY_GATEWAY_ADMIN_MFA: "required",
  } as Record<string, string>)[n]);
  assert.equal(cfg.publicUrl, "https://proj.example.test");
  assert.equal(cfg.keyPepper, null, "a short pepper turns keys off");
  assert.deepEqual(Object.keys(cfg.callers), ["relay"]);
  assert.deepEqual(cfg.adminIps, ["192.0.2.1"]); assert.equal(cfg.adminMfa, true);
  assert.ok(problems.some((p) => p.includes("PEPPER")) && problems.some((p) => p.includes("caller")));
  assert.ok(!problems.join(" ").includes("tiny-pepper-value") && !problems.join(" ").includes(b64url(SVC_SECRET)), "problems name settings, never values");
  const h = new Headers({ "x-forwarded-for": "203.0.113.1, 10.0.0.1", "cf-connecting-ip": "198.51.100.3" });
  assert.equal(clientIp(h, "xff-first"), "203.0.113.1"); assert.equal(clientIp(h, "xff-last"), "10.0.0.1");
  assert.equal(clientIp(h, "cf-connecting-ip"), "198.51.100.3");
  assert.equal(clientIp(new Headers({ "x-forwarded-for": "<script>" }), "xff-first"), null);
});

test("nothing secret leaves the gateway: no pepper, service secret or token in any answer or log event", async () => {
  const s = setup();
  const t = s.session(U.admin);
  const outs: string[] = [];
  outs.push((await s.call("GET", "/v1/admin/whoami", { headers: bearer(t) })).text);
  outs.push((await s.call("GET", "/v1/auth/session", { headers: bearer("garbage.token.here") })).text);
  outs.push((await signed(s, "/v1/internal/users/state", { user_id: U.player })).text);
  const all = outs.join("\n") + JSON.stringify(s.db.events) + JSON.stringify(s.db.calls);
  assert.ok(!all.includes(PEPPER)); assert.ok(!all.includes(b64url(SVC_SECRET))); assert.ok(!all.includes(t));
});
