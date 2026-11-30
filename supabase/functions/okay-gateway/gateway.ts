// OkayGateway: our own API gateway in front of the Supabase backend (docs/online/okay_gateway.md).
//
//   https://<project>.supabase.co/functions/v1/okay-gateway/v1/<group>/...
//
// Five separate route groups, each with its own checks (routes.ts is the one table of every route):
//   public     nothing; status, version and pointers to the downloads (files are fetched straight from the public bucket)
//   auth       a signed-in player's session token, checked by Supabase Auth, then site and anti-cheat bans
//   developer  a scoped, revocable API key (okk_<id>_<secret>); only an HMAC of it is stored
//   internal   our own services: HMAC-SHA256 signed requests with a timestamp and a single-use nonce
//   admin      a session token, a role rank here, the permission re-checked in the database, every action logged
// Around every route: versioned paths (/v1/...), strict methods and content types, body size limits checked before the
// body is read, field-by-field validation that refuses unknown fields, rate limits per address, account, key and service
// (stored in Postgres, with backoff), and a security log whose suspicious patterns become incidents (gateway.sql).
//
// This file has no Deno APIs: index.ts gives it the real Supabase calls (service role, from the function's environment
// only) and gateway_test.ts gives it a fake, so the tests run on Node 22 and Deno. Written for OkaySpace from the
// Supabase and PostgreSQL documentation, RFC 7519, RFC 2104 and our own design; no outside code.
import { type BanAnswer, bannedBody, checkBans, clientAddresses } from "../session-ticket/bans.ts";
import { CALLER, canonicalRequest, fromB64url, hmacHex, keyHash, NONCE, newKeyId, newKeySecret, parseApiKey,
         readSessionToken, sameText, type TokenClaims } from "./gwcrypto.ts";
import { ABSOLUTE_MAX_BODY, API_VERSIONS, CURRENT_VERSION, findRoute, GLOBAL_RATE, groupOfPath, type Group,
         type Route } from "./routes.ts";
import { checkBody, checkQuery, jsonContentType, parseJson, readLimited } from "./validate.ts";

export interface RpcResult { ok: boolean; status: number; body: unknown }

/** Everything the gateway needs from outside. The service-role key lives behind this, in index.ts, and nowhere else. */
export interface Deps {
  /** Ask Supabase Auth who this session token belongs to (GET /auth/v1/user); null when it is not a live session. */
  authUser(token: string): Promise<{ id: string } | null>;
  /** Call a database function as the service role (POST /rest/v1/rpc/<fn>). */
  rpc(fn: string, args: Record<string, unknown>): Promise<RpcResult>;
  now(): number;                       // milliseconds
  random(n: number): Uint8Array;       // n random bytes
  warn?(line: string): void;           // the function's own log (never given a secret, token or key)
}

export interface Caller { secret: Uint8Array; scopes: string[] }
export interface Config {
  publicUrl: string;                    // https://<project>.supabase.co, for the download pointers
  keyPepper: string | null;             // OKAY_GATEWAY_KEY_PEPPER: API keys work only when set
  callers: Record<string, Caller>;      // OKAY_GATEWAY_CALLERS: the internal services and their scopes
  adminIps: string[];                   // OKAY_GATEWAY_ADMIN_IPS: if set, admin routes only from these addresses
  adminMfa: boolean;                    // OKAY_GATEWAY_ADMIN_MFA=required: admin routes need a second factor (aal2)
  ipSource: "cf-connecting-ip" | "x-real-ip" | "xff-last" | "xff-first";   // OKAY_GATEWAY_CLIENT_IP
  skewSeconds: number;                  // how far a signed request's timestamp may be from now
}

const ADDR = /^[0-9A-Fa-f:.]{2,45}$/;

/** The gateway's settings from its environment, and what is wrong with them (names only, never values). */
export function configFromEnv(get: (name: string) => string | undefined): { cfg: Config; problems: string[] } {
  const problems: string[] = [];
  const publicUrl = (get("OKAY_GATEWAY_PUBLIC_URL") ?? get("SUPABASE_URL") ?? "").replace(/\/+$/, "");
  if (!/^https:\/\/[A-Za-z0-9.-]+(:\d+)?$/.test(publicUrl)) problems.push("OKAY_GATEWAY_PUBLIC_URL / SUPABASE_URL is not an https address");
  let keyPepper: string | null = get("OKAY_GATEWAY_KEY_PEPPER") ?? null;
  if (keyPepper !== null && keyPepper.length < 32) { problems.push("OKAY_GATEWAY_KEY_PEPPER is shorter than 32 characters (API keys are off)"); keyPepper = null; }
  if (keyPepper === null) problems.push("OKAY_GATEWAY_KEY_PEPPER is not set (API keys are off)");
  const callers: Record<string, Caller> = {};
  const rawCallers = get("OKAY_GATEWAY_CALLERS");
  if (rawCallers) {
    try {
      const parsed = JSON.parse(rawCallers) as Record<string, { secret?: unknown; scopes?: unknown }>;
      for (const [id, c] of Object.entries(parsed ?? {})) {
        let secret: Uint8Array | null = null;
        try { secret = typeof c?.secret === "string" ? fromB64url(c.secret) : null; } catch { secret = null; }
        const scopes = Array.isArray(c?.scopes) && c.scopes.every((s) => typeof s === "string" && /^[a-z_]+\.[a-z_]+$/.test(s)) ? c.scopes as string[] : null;
        if (!CALLER.test(id) || !secret || secret.length < 32 || !scopes) { problems.push(`OKAY_GATEWAY_CALLERS: caller ${CALLER.test(id) ? id : "?"} is ignored (needs a base64url secret of 32+ bytes and scopes)`); continue; }
        callers[id] = { secret, scopes };
      }
    } catch { problems.push("OKAY_GATEWAY_CALLERS is not JSON (no internal callers)"); }
  }
  const adminIps = (get("OKAY_GATEWAY_ADMIN_IPS") ?? "").split(",").map((s) => s.trim().toLowerCase()).filter((s) => s !== "");
  const src = get("OKAY_GATEWAY_CLIENT_IP") ?? "xff-first";
  const ipSource = (["cf-connecting-ip", "x-real-ip", "xff-last", "xff-first"] as const).find((s) => s === src) ?? "xff-first";
  if (ipSource !== src) problems.push("OKAY_GATEWAY_CLIENT_IP is not one of cf-connecting-ip, x-real-ip, xff-last, xff-first");
  return { cfg: { publicUrl, keyPepper, callers, adminIps, adminMfa: get("OKAY_GATEWAY_ADMIN_MFA") === "required", ipSource, skewSeconds: 300 }, problems };
}

/** The one address rate limits and logs use. Which header carries it depends on the hosting (see the doc). */
export function clientIp(h: Headers, source: Config["ipSource"]): string | null {
  const clean = (s: string | null | undefined): string | null => {
    if (!s) return null;
    let a = s.trim();
    if (a.startsWith("[") && a.includes("]")) a = a.slice(1, a.indexOf("]"));
    else if (/^\d+\.\d+\.\d+\.\d+:\d+$/.test(a)) a = a.slice(0, a.lastIndexOf(":"));
    return ADDR.test(a) && (a.includes(".") || a.includes(":")) ? a.toLowerCase() : null;
  };
  if (source === "cf-connecting-ip" || source === "x-real-ip") return clean(h.get(source));
  const list = (h.get("x-forwarded-for") ?? "").split(",").map((s) => s.trim()).filter((s) => s !== "");
  return clean(source === "xff-last" ? list[list.length - 1] : list[0]);
}

interface Event { kind: string; route?: string; grp?: Group; status?: number; user_id?: string; key_id?: string; caller?: string; ip?: string | null; detail?: string }

interface Ctx {
  req: Request; deps: Deps; cfg: Config; url: URL; route: Route; ip: string | null; requestId: string;
  vpath: string;                        // "/v1/<group>/...": what a signed request signs
  events: Event[]; bytes: Uint8Array;
  userId?: string; claims?: TokenClaims; rank?: number; keyId?: string; keyOwner?: string; keyScopes?: string[]; caller?: string;
  input: Record<string, unknown>;
}

const BASE_HEADERS = { "content-type": "application/json; charset=utf-8", "x-content-type-options": "nosniff",
                       "x-okay-api-version": CURRENT_VERSION };

function reply(status: number, body: unknown, requestId: string, extra: Record<string, string> = {}): Response {
  // Every refusal names the gateway, so a client can tell it from Supabase's own 404 for a function that is not deployed
  // (engine/include/okay/Backend/SupabaseRoutes.hpp GatewayMissing).
  if (status >= 400 && body && typeof body === "object" && !Array.isArray(body)) body = { ...body, api: "okay-gateway" };
  return new Response(JSON.stringify(body), {
    status, headers: { ...BASE_HEADERS, "cache-control": "no-store", "x-request-id": requestId, ...extra },
  });
}

// (plain fields, not constructor parameter properties: Node's type stripping only takes erasable TypeScript)
class Refusal {
  status: number; code: string; message: string; kind: string | null; detail: string; headers: Record<string, string>;
  constructor(status: number, code: string, message: string, kind: string | null, detail = "", headers: Record<string, string> = {}) {
    this.status = status; this.code = code; this.message = message; this.kind = kind; this.detail = detail; this.headers = headers;
  }
}

/** Handle one request. Never throws: anything unexpected is a 500 without details. */
export async function handleGateway(req: Request, deps: Deps, cfg: Config): Promise<Response> {
  const requestId = crypto.randomUUID();
  const url = new URL(req.url);
  const ip = clientIp(req.headers, cfg.ipSource);

  // ---- version and route --------------------------------------------------------------------------------------------
  // The Edge runtime passes /okay-gateway/<rest> (or /functions/v1/okay-gateway/<rest>); a local run passes /<rest>.
  let rest = url.pathname;
  const at = rest.indexOf("/okay-gateway");
  if (at >= 0) rest = rest.slice(at + "/okay-gateway".length);
  const vm = /^\/(v\d+)(\/.*)?$/.exec(rest);
  if (!vm) return reply(404, { error: "not_found", api: "okay-gateway", message: "Use /v1/...", supported: API_VERSIONS }, requestId);
  if (!(API_VERSIONS as readonly string[]).includes(vm[1])) {
    return reply(404, { error: "unsupported_version", api: "okay-gateway", supported: API_VERSIONS }, requestId);
  }
  const path = vm[2] ?? "/";
  if (req.method === "OPTIONS") {
    // Browsers: only the public group may be read from another site, and only with GET. Everything else is for our
    // programs, which do not send preflight requests.
    const pub = groupOfPath(path) === "public";
    return new Response(null, { status: 204, headers: pub ? { "access-control-allow-origin": "*", "access-control-allow-methods": "GET",
                                                               "access-control-max-age": "3600" } : {} });
  }
  const found = findRoute(req.method, path);
  if (!found.route) {
    const status = found.otherMethod ? 405 : 404;
    await flush(deps, [{ kind: "invalid_request", route: path.slice(0, 100), status, ip, detail: found.otherMethod ? "wrong method" : "no such route" }]);
    return reply(status, { error: found.otherMethod ? "method_not_allowed" : "not_found", api: "okay-gateway", request_id: requestId }, requestId);
  }
  const route = found.route;
  const ctx: Ctx = { req, deps, cfg, url, route, ip, requestId, vpath: `/${vm[1]}${path}`, events: [], bytes: new Uint8Array(0), input: {} };
  try {
    const res = await run(ctx);
    await flush(deps, ctx.events);
    return res;
  } catch (e) {
    if (e instanceof Refusal) {
      if (e.kind) ctx.events.push(ev(ctx, e.kind, e.status, e.detail || e.message));
      await flush(deps, ctx.events);
      return reply(e.status, { error: e.code, message: e.message, request_id: requestId }, requestId,
                   route.group === "public" ? { "access-control-allow-origin": "*", ...e.headers } : e.headers);
    }
    deps.warn?.(`okay-gateway ${route.id} ${requestId}: unexpected error ${(e as Error)?.name ?? "?"}`);
    await flush(deps, ctx.events);
    return reply(500, { error: "internal", message: "Something went wrong; try again later.", request_id: requestId }, requestId);
  }
}

function ev(ctx: Ctx, kind: string, status: number, detail = ""): Event {
  return { kind, route: ctx.route.id, grp: ctx.route.group, status, ip: ctx.ip, user_id: ctx.userId, key_id: ctx.keyId,
           caller: ctx.caller, detail: detail.slice(0, 300) };
}

async function flush(deps: Deps, events: Event[]): Promise<void> {
  if (events.length === 0) return;
  try {
    const r = await deps.rpc("gw_log", { p_events: events.slice(0, 20) });
    if (!r.ok) deps.warn?.(`okay-gateway: the security log refused events (HTTP ${r.status})`);
    else if (Array.isArray(r.body) && r.body.length) deps.warn?.(`okay-gateway: ${r.body.length} new security incident(s)`);
  } catch { deps.warn?.("okay-gateway: the security log could not be written"); }
}

async function rateTake(ctx: Ctx, checks: { key: string; limit: number; window: number }[]): Promise<void> {
  if (checks.length === 0) return;
  let r: RpcResult;
  try { r = await ctx.deps.rpc("gw_rate_take", { p_checks: checks }); } catch { r = { ok: false, status: 0, body: null }; }
  if (!r.ok || !r.body || typeof r.body !== "object") {
    if (ctx.route.group === "public") return;   // public pointers stay up when the counter store is down; nothing else does
    throw new Refusal(503, "unavailable", "The service is busy; try again in a minute.", null);
  }
  const a = r.body as { allowed?: boolean; retry_after?: number; abusive?: boolean; denied_key?: string };
  if (a.allowed === false) {
    const retry = Math.max(1, Math.min(3600, Number(a.retry_after) || 60));
    if (a.abusive) ctx.events.push(ev(ctx, "abusive", 429, `over the limit again (${a.denied_key ?? "?"})`));
    const blocked = typeof a.denied_key === "string" && a.denied_key.startsWith("*|");
    throw new Refusal(429, "rate_limited", `Too many requests; try again in ${retry} seconds.`,
                      blocked ? "blocked" : "rate_limited", a.denied_key ?? "", { "retry-after": String(retry) });
  }
}

async function run(ctx: Ctx): Promise<Response> {
  const { req, route } = ctx;
  const ipSubject = `ip:${ctx.ip ?? "unknown"}`;

  // ---- 1. per-address limits, before anything costs a database or Auth call -------------------------------------
  const ipChecks = [{ key: `*|${ipSubject}`, limit: GLOBAL_RATE.ip, window: GLOBAL_RATE.window }];
  if (route.rate.ip > 0) ipChecks.push({ key: `${route.id}|${ipSubject}`, limit: route.rate.ip, window: route.rate.window });
  await rateTake(ctx, ipChecks);

  // ---- 2. content type and size, before the body is read ------------------------------------------------------------
  const max = Math.min(route.maxBody, ABSOLUTE_MAX_BODY);
  if (route.maxBody === 0) {
    const r = await readLimited(req, 0);
    if (!r.ok) throw new Refusal(r.tooLarge ? 413 : 400, r.tooLarge ? "body_not_allowed" : "bad_request",
                                 "This route takes no body.", r.tooLarge ? "payload_too_large" : "invalid_request");
  } else {
    if (!jsonContentType(req.headers.get("content-type"))) {
      throw new Refusal(415, "unsupported_media_type", "Send the body as application/json.", "invalid_request", "content type");
    }
    const r = await readLimited(req, max);
    if (!r.ok) throw new Refusal(r.tooLarge ? 413 : 400, r.tooLarge ? "payload_too_large" : "bad_request",
                                 r.tooLarge ? `The body is larger than ${max} bytes.` : "Bad Content-Length.",
                                 r.tooLarge ? "payload_too_large" : "invalid_request");
    ctx.bytes = r.bytes;
  }

  // ---- 3. who is calling: each group its own way ---------------------------------------------------------------------
  if (route.group === "auth" || route.group === "admin") await authenticateSession(ctx);
  else if (route.group === "developer") await authenticateKey(ctx);
  else if (route.group === "internal") await authenticateService(ctx);

  // ---- 4. per-subject limits ------------------------------------------------------------------------------------------
  const subject = ctx.userId ? `user:${ctx.userId}` : ctx.keyId ? `key:${ctx.keyId}` : ctx.caller ? `caller:${ctx.caller}` : null;
  if (subject) {
    const checks = [{ key: `*|${subject}`, limit: GLOBAL_RATE.subject, window: GLOBAL_RATE.window }];
    if (route.rate.subject > 0) checks.push({ key: `${route.id}|${subject}`, limit: route.rate.subject, window: route.rate.window });
    await rateTake(ctx, checks);
  }

  // ---- 5. the admin group's own gate (after the subject limit, so probing an admin route is rate limited too) --------
  if (route.group === "admin") await adminGate(ctx);

  // ---- 6. the request's fields -----------------------------------------------------------------------------------------
  if (route.query) {
    const q = checkQuery(ctx.url.searchParams, route.query);
    if (!q.ok) throw new Refusal(400, "invalid_request", q.why, "invalid_request", q.why);
    ctx.input = q.value;
  } else if ([...ctx.url.searchParams.keys()].length > 0) {
    throw new Refusal(400, "invalid_request", "This route takes no query parameters.", "invalid_request", "query");
  }
  if (route.body) {
    const parsed = parseJson(ctx.bytes);
    if (!parsed.ok) throw new Refusal(400, "invalid_json", "The body is not valid JSON.", "invalid_request", "json");
    const b = checkBody(parsed.value, route.body);
    if (!b.ok) throw new Refusal(400, "invalid_request", b.why, "invalid_request", b.why);
    ctx.input = b.value;
  }

  // ---- 7. the route itself -------------------------------------------------------------------------------------------
  const out = await HANDLERS[route.id](ctx);
  if (route.group === "admin") ctx.events.push(ev(ctx, "admin_action", out.status, route.permission ?? ""));
  if (route.group === "developer") ctx.events.push(ev(ctx, "key_use", out.status, route.scope ?? "whoami"));
  if (route.group === "internal") ctx.events.push(ev(ctx, "internal_call", out.status));
  const extra: Record<string, string> = {};
  if (route.group === "public") {
    extra["access-control-allow-origin"] = "*";
    if (route.cache && out.status === 200) extra["cache-control"] = `public, max-age=${route.cache}`;
  }
  return reply(out.status, out.body, ctx.requestId, extra);
}

// ---------------------------------------------------------------------------------------------------------------------
// Session tokens (auth and admin)
// ---------------------------------------------------------------------------------------------------------------------
async function authenticateSession(ctx: Ctx): Promise<void> {
  const h = ctx.req.headers.get("authorization") ?? "";
  if (ctx.req.headers.get("x-okay-api-key") || /^Bearer\s+okk_/i.test(h)) {
    throw new Refusal(401, "session_required", "This route needs a signed-in session, not an API key.", "auth_failed", "api key on a session route");
  }
  const m = /^Bearer\s+(\S+)$/i.exec(h);
  if (!m) throw new Refusal(401, "sign_in", "Sign in first.", "auth_failed", "no token");
  const read = readSessionToken(m[1], Math.floor(ctx.deps.now() / 1000));
  if (!read.ok) throw new Refusal(401, "sign_in", "Sign in again.", "auth_failed", read.why);
  let user: { id: string } | null;
  try { user = await ctx.deps.authUser(m[1]); } catch { throw new Refusal(503, "unavailable", "Sign-in could not be checked; try again.", null); }
  if (!user || user.id !== read.claims.sub) throw new Refusal(401, "sign_in", "Sign in again.", "auth_failed", "rejected by Supabase Auth");
  ctx.userId = user.id;
  ctx.claims = read.claims;

  const st = await ctx.deps.rpc("gw_user_state", { p_user: user.id });
  if (!st.ok || !st.body || typeof st.body !== "object") throw new Refusal(503, "unavailable", "Try again in a minute.", null);
  const s = st.body as { rank?: number; site_banned?: boolean; ban_reason?: string; ban_until?: string | null; exists?: boolean };
  if (s.exists === false) throw new Refusal(401, "sign_in", "Sign in again.", "auth_failed", "account is gone");
  ctx.rank = Number(s.rank) || 0;
  if (s.site_banned) {
    throw new Refusal(403, "banned", "This account is banned" + (s.ban_until ? ` until ${s.ban_until}` : "") + ".", "banned", "site ban");
  }
  // The anti-cheat bans, with session-ticket's own check (account, and the addresses the request came through).
  let ban: BanAnswer;
  try {
    ban = await checkBans(async (fn, body) => {
      const r = await ctx.deps.rpc(fn, body as Record<string, unknown>);
      return new Response(JSON.stringify(r.body), { status: r.status || 503 });
    }, user.id, null, null, clientAddresses((n) => ctx.req.headers.get(n)));
  } catch { throw new Refusal(503, "unavailable", "Try again in a minute.", null); }
  if (ban.banned) {
    const b = bannedBody(ban);
    throw new Refusal(403, "banned", `Banned (${b.kind})` + (b.until ? ` until ${b.until}` : "") + ".", "banned", `anti-cheat ${b.kind}`);
  }
}

async function adminGate(ctx: Ctx): Promise<void> {
  const r = ctx.route;
  if (ctx.cfg.adminIps.length > 0 && !(ctx.ip && ctx.cfg.adminIps.includes(ctx.ip))) {
    throw new Refusal(403, "forbidden", "Admin requests are not allowed from this address.", "admin_denied", "address not on OKAY_GATEWAY_ADMIN_IPS");
  }
  if ((ctx.rank ?? 0) < (r.rank ?? 4) || (r.rank === 0 && (ctx.rank ?? 0) === 0 && !(await holds(ctx, "dashboard.view")))) {
    throw new Refusal(403, "forbidden", "Your role cannot do this.", "admin_denied", `rank ${ctx.rank ?? 0} < ${r.rank}`);
  }
  if (ctx.cfg.adminMfa && ctx.claims?.aal !== "aal2") {
    throw new Refusal(403, "mfa_required", "Admin requests need a session with a second factor.", "admin_denied", "no second factor");
  }
}

async function holds(ctx: Ctx, permission: string): Promise<boolean> {
  const p = await ctx.deps.rpc("admin_permissions_of", { p_user: ctx.userId });
  return p.ok && Array.isArray(p.body) && (p.body as unknown[]).includes(permission);
}

// ---------------------------------------------------------------------------------------------------------------------
// API keys (developer)
// ---------------------------------------------------------------------------------------------------------------------
async function authenticateKey(ctx: Ctx): Promise<void> {
  const h = ctx.req.headers.get("authorization") ?? "";
  const raw = ctx.req.headers.get("x-okay-api-key") ?? (/^Bearer\s+(okk_\S+)$/i.exec(h)?.[1] ?? null);
  if (!raw) {
    throw new Refusal(401, "api_key_required", "Send your API key in the x-okay-api-key header.", "key_invalid",
                      h ? "a session token on a developer route" : "no key");
  }
  if (!ctx.cfg.keyPepper) throw new Refusal(503, "unavailable", "API keys are not enabled on this server.", null);
  const parsed = parseApiKey(raw);
  if (!parsed) throw new Refusal(401, "invalid_api_key", "That is not a valid API key.", "key_invalid", "malformed");
  ctx.keyId = parsed.id;
  const look = await ctx.deps.rpc("gw_key_lookup", { p_id: parsed.id });
  if (!look.ok) throw new Refusal(503, "unavailable", "Try again in a minute.", null);
  const k = look.body as { owner?: string; secret_hash?: string; scopes?: string[]; revoked?: boolean; expired?: boolean; owner_allowed?: boolean } | null;
  const want = await keyHash(ctx.cfg.keyPepper, parsed.id, parsed.secret);
  // the same work and the same answer for an unknown id and a wrong secret
  if (!k || typeof k.secret_hash !== "string" || !sameText(want, k.secret_hash)) {
    throw new Refusal(401, "invalid_api_key", "That is not a valid API key.", "key_invalid", k ? "wrong secret" : "unknown id");
  }
  if (k.revoked) throw new Refusal(401, "revoked_api_key", "This API key was revoked.", "key_revoked", "revoked");
  if (k.expired) throw new Refusal(401, "expired_api_key", "This API key has expired; make a new one.", "key_expired", "expired");
  if (!k.owner_allowed) throw new Refusal(403, "forbidden", "The owner of this key may no longer use API keys.", "key_revoked", "owner not allowed");
  ctx.keyOwner = k.owner;
  ctx.keyScopes = Array.isArray(k.scopes) ? k.scopes : [];
  if (ctx.route.scope && !ctx.keyScopes.includes(ctx.route.scope)) {
    throw new Refusal(403, "missing_scope", `This key does not have the ${ctx.route.scope} scope.`, "key_scope", `needs ${ctx.route.scope}`);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Signed service-to-service requests (internal)
// ---------------------------------------------------------------------------------------------------------------------
async function authenticateService(ctx: Ctx): Promise<void> {
  const h = ctx.req.headers;
  const caller = h.get("x-okay-caller") ?? "", ts = h.get("x-okay-timestamp") ?? "", nonce = h.get("x-okay-nonce") ?? "";
  const sig = (h.get("x-okay-signature") ?? "").toLowerCase();
  if (!CALLER.test(caller) || !/^\d{1,12}$/.test(ts) || !NONCE.test(nonce) || !/^[0-9a-f]{64}$/.test(sig)) {
    throw new Refusal(401, "unsigned", "This route needs a signed request.", "signature_invalid", "missing or malformed signature headers");
  }
  const c = ctx.cfg.callers[caller];
  ctx.caller = caller;
  const now = Math.floor(ctx.deps.now() / 1000);
  if (Math.abs(now - Number(ts)) > ctx.cfg.skewSeconds) {
    throw new Refusal(401, "stale_request", "The request's timestamp is too far from the server's clock.", "signature_invalid", "timestamp outside the window");
  }
  const text = await canonicalRequest(caller, ctx.req.method, ctx.vpath, ctx.url.searchParams, ts, nonce, ctx.bytes);
  // An unknown caller is checked against a throwaway key so it costs the same as a wrong signature.
  const want = await hmacHex(c ? c.secret : ctx.deps.random(32), text);
  if (!c || !sameText(want, sig)) throw new Refusal(401, "bad_signature", "The signature does not match.", "signature_invalid", c ? "wrong signature" : "unknown caller");
  if (ctx.route.scope && !c.scopes.includes(ctx.route.scope)) {
    throw new Refusal(403, "forbidden", "This service may not call this route.", "forbidden", `caller lacks ${ctx.route.scope}`);
  }
  const used = await ctx.deps.rpc("gw_nonce_use", { p_caller: caller, p_nonce: nonce, p_ttl_s: 2 * ctx.cfg.skewSeconds });
  if (!used.ok) throw new Refusal(503, "unavailable", "Try again in a minute.", null);
  if (used.body !== true) throw new Refusal(401, "replay", "This request was already used.", "replay", "nonce seen before");
}

// ---------------------------------------------------------------------------------------------------------------------
// The routes
// ---------------------------------------------------------------------------------------------------------------------
type Out = { status: number; body: unknown };
const ok = (body: unknown, status = 200): Out => ({ status, body });

async function rpcOrFail(ctx: Ctx, fn: string, args: Record<string, unknown>): Promise<unknown> {
  const r = await ctx.deps.rpc(fn, args);
  if (!r.ok) throw new Refusal(503, "unavailable", "Try again in a minute.", null, `${fn} failed`);
  return r.body;
}

/** What a gw_admin_* or gw_key_* answer means for the caller. */
function answer(ctx: Ctx, a: unknown, okBody: unknown = { ok: true }): Out {
  switch (a) {
    case "ok": return ok(okBody);
    case "not_found": return ok({ error: "not_found", message: "Not found." }, 404);
    case "bad_value": return ok({ error: "invalid_request", message: "A value is not allowed." }, 400);
    case "confirm_needed": return ok({ error: "confirm_needed", message: "Type the setting's name in confirm to change it." }, 409);
    case "unknown_key": return ok({ error: "not_found", message: "No such setting." }, 404);
    case "rate_limited": throw new Refusal(429, "rate_limited", "Too many admin actions; try again later.", "rate_limited", "admin_gate");
    case "signed_out": throw new Refusal(401, "sign_in", "Sign in again.", "auth_failed", "admin_gate");
    case "forbidden":
    default: throw new Refusal(403, "forbidden", "Your role cannot do this.", ctx.route.group === "admin" ? "admin_denied" : "forbidden",
                               `database refused (${String(a).slice(0, 40)})`);
  }
}

async function makeKey(ctx: Ctx): Promise<{ id: string; secret: string; hash: string }> {
  if (!ctx.cfg.keyPepper) throw new Refusal(503, "unavailable", "API keys are not enabled on this server.", null);
  const id = newKeyId(ctx.deps.random), secret = newKeySecret(ctx.deps.random);
  return { id, secret, hash: await keyHash(ctx.cfg.keyPepper, id, secret) };
}

const KEY_ERRORS: Record<string, [number, string]> = {
  not_allowed: [403, "Only accounts with the developer badge (or admins) can make API keys."],
  too_many: [409, "You already have 10 active keys; revoke one first."],
  bad_scope: [400, "Unknown scope."], bad_days: [400, "days must be 1 to 365."], bad_name: [400, "Bad name."],
  not_found: [404, "No such key."], not_active: [409, "That key is revoked or expired."],
};

const HANDLERS: Record<string, (ctx: Ctx) => Promise<Out>> = {
  "public.status": async (ctx) => ok({ ok: true, service: "okay-gateway", api: CURRENT_VERSION, time: new Date(ctx.deps.now()).toISOString() }),
  "public.version": async (ctx) => {
    const r = await ctx.deps.rpc("gw_public_info", {});
    return ok({ api: CURRENT_VERSION, supported: API_VERSIONS, server: r.ok ? r.body : {} });
  },
  "public.downloads": async (ctx) => {
    const base = `${ctx.cfg.publicUrl}/storage/v1/object/public/releases/`;
    return ok({ releases: base, versions_json: `${base}versions.json`,
                note: "Download files from these addresses directly; the gateway never serves release files." });
  },

  "auth.session": async (ctx) => ok({ user_id: ctx.userId, rank: ctx.rank, aal: ctx.claims?.aal ?? null }),
  "auth.keys.list": async (ctx) => ok({ keys: await rpcOrFail(ctx, "gw_key_list", { p_owner: ctx.userId }) }),
  "auth.keys.create": async (ctx) => {
    const k = await makeKey(ctx);
    const r = await rpcOrFail(ctx, "gw_key_create", {
      p_owner: ctx.userId, p_id: k.id, p_hash: k.hash, p_name: ctx.input.name, p_scopes: ctx.input.scopes,
      p_days: ctx.input.days ?? 90, p_rotated_from: null,
    }) as { ok?: boolean; error?: string; expires_at?: string };
    if (!r?.ok) {
      const [status, message] = KEY_ERRORS[r?.error ?? ""] ?? [400, "The key could not be made."];
      if (status === 403) throw new Refusal(403, "forbidden", message, "forbidden", "may not hold keys");
      return ok({ error: r?.error ?? "invalid_request", message }, status);
    }
    return ok({ key: `okk_${k.id}_${k.secret}`, id: k.id, expires_at: r.expires_at, scopes: ctx.input.scopes,
                note: "This is the only time the key is shown. Store it somewhere safe." }, 201);
  },
  "auth.keys.revoke": async (ctx) =>
    answer(ctx, await rpcOrFail(ctx, "gw_key_revoke", { p_actor: ctx.userId, p_id: ctx.input.key_id, p_reason: ctx.input.reason ?? null, p_as_admin: false })),
  "auth.keys.rotate": async (ctx) => {
    const k = await makeKey(ctx);
    const r = await rpcOrFail(ctx, "gw_key_rotate", { p_owner: ctx.userId, p_old_id: ctx.input.key_id, p_new_id: k.id, p_new_hash: k.hash }) as
      { ok?: boolean; error?: string; expires_at?: string };
    if (!r?.ok) { const [status, message] = KEY_ERRORS[r?.error ?? ""] ?? [400, "The key could not be rotated."]; return ok({ error: r?.error, message }, status); }
    return ok({ key: `okk_${k.id}_${k.secret}`, id: k.id, expires_at: r.expires_at, replaces: ctx.input.key_id,
                note: "This is the only time the key is shown. The old key stopped working." }, 201);
  },

  "dev.whoami": async (ctx) => ok({ key_id: ctx.keyId, owner: ctx.keyOwner, scopes: ctx.keyScopes }),
  "dev.leaderboard": async (ctx) => ok({ board: ctx.input.board,
    rows: await rpcOrFail(ctx, "gw_dev_leaderboard", { p_board: ctx.input.board, p_limit: ctx.input.limit ?? 10 }) }),
  "dev.servers": async (ctx) => ok({ servers: await rpcOrFail(ctx, "gw_dev_servers", { p_game: ctx.input.game ?? "", p_limit: ctx.input.limit ?? 50 }) }),
  "dev.profile": async (ctx) => ok(await rpcOrFail(ctx, "gw_dev_profile", { p_user: ctx.keyOwner })),

  "internal.users.state": async (ctx) => {
    const s = await rpcOrFail(ctx, "gw_user_state", { p_user: ctx.input.user_id }) as Record<string, unknown>;
    return ok({ exists: s?.exists === true, site_banned: s?.site_banned === true, rank: Number(s?.rank) || 0 });
  },
  "internal.security.report": async (ctx) => {
    const id = await rpcOrFail(ctx, "gw_incident_raise", { p_kind: "reported", p_subject: ctx.input.subject, p_events: 1,
                                                          p_detail: `${ctx.caller}: ${ctx.input.kind}: ${ctx.input.detail}` });
    ctx.events.push(ev(ctx, "internal_report", 200, `${ctx.input.kind} ${ctx.input.subject}`));
    return ok({ ok: true, incident: id ?? null, already_open: id === null });
  },

  "admin.whoami": async (ctx) => ok({ user_id: ctx.userId, rank: ctx.rank,
    permissions: await rpcOrFail(ctx, "admin_permissions_of", { p_user: ctx.userId }) }),
  "admin.users.ban": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_admin_ban", {
    p_actor: ctx.userId, p_target: ctx.input.user_id, p_reason: ctx.input.reason, p_hours: ctx.input.hours,
    p_request_id: ctx.requestId, p_ip: ctx.ip })),
  "admin.users.unban": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_admin_unban", {
    p_actor: ctx.userId, p_target: ctx.input.user_id, p_request_id: ctx.requestId, p_ip: ctx.ip })),
  "admin.users.badge": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_admin_set_badge", {
    p_actor: ctx.userId, p_target: ctx.input.user_id, p_badge: ctx.input.badge, p_on: ctx.input.on,
    p_request_id: ctx.requestId, p_ip: ctx.ip })),
  "admin.users.verify": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_admin_set_verified", {
    p_actor: ctx.userId, p_target: ctx.input.user_id, p_on: ctx.input.on, p_request_id: ctx.requestId, p_ip: ctx.ip })),
  "admin.config": async (ctx) => {
    const free = await rpcOrFail(ctx, "gw_admin_set_config", { p_actor: ctx.userId, p_key: ctx.input.key, p_value: ctx.input.value,
                                                               p_request_id: ctx.requestId, p_ip: ctx.ip });
    if (free !== "controlled") return answer(ctx, free);
    // A controlled key (maintenance, minimum versions, feature switches): app_config.sql's own checked function, and
    // only from a session with a second factor, as docs/platform/okay_backend_admin.md requires for these.
    if (ctx.claims?.aal !== "aal2") {
      throw new Refusal(403, "mfa_required", "Changing this setting needs a session with a second factor.", "admin_denied", "controlled key without aal2");
    }
    return answer(ctx, await rpcOrFail(ctx, "admin_set_config", {
      p_actor: ctx.userId, p_key: ctx.input.key, p_value: ctx.input.value, p_confirm: ctx.input.confirm ?? null,
      p_source: null, p_request_id: ctx.requestId, p_ip: ctx.ip, p_user_agent: "okay-gateway" }));
  },
  "admin.keys.revoke": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_key_revoke", {
    p_actor: ctx.userId, p_id: ctx.input.key_id, p_reason: ctx.input.reason, p_as_admin: true })),
  "admin.security.log": async (ctx) => securityRows(ctx, "log"),
  "admin.security.incidents": async (ctx) => securityRows(ctx, "incidents"),
  "admin.security.close": async (ctx) => answer(ctx, await rpcOrFail(ctx, "gw_admin_close_incident", {
    p_actor: ctx.userId, p_id: ctx.input.id, p_request_id: ctx.requestId, p_ip: ctx.ip })),
};

async function securityRows(ctx: Ctx, what: string): Promise<Out> {
  const r = await rpcOrFail(ctx, "gw_admin_security", { p_actor: ctx.userId, p_what: what, p_limit: ctx.input.limit ?? 50,
                                                        p_request_id: ctx.requestId, p_ip: ctx.ip }) as { error?: string; rows?: unknown };
  if (r?.error) return answer(ctx, r.error);
  return ok({ rows: r?.rows ?? [] });
}

/** Every route in the table has a handler, and every handler a route (checked by the tests). */
export const HANDLER_IDS = Object.keys(HANDLERS);
