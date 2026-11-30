// Supabase Edge function: issue an OkaySpace session ticket (anti-cheat P2).
//
//   POST /functions/v1/session-ticket
//   Authorization: Bearer <the player's Supabase access token>
//   body: {"aud": "<game server id>", "cnf": "<optional key binding>",
//          "hw_hash": "<optional machine hash>", "hw_parts": ["<32 hex>", "<32 hex or empty>", "<32 hex or empty>"]}
//   -> 200 {"ticket": "okt1....", "exp": <unix seconds>, "iat": <unix seconds, this service's clock>}
//   -> 403 {"error": "banned", "kind": "account" | "machine" | "address", "reason": "...", "until": "<ISO time>" | null}
//          the account, that machine (fuzzy device match) or the caller's address has an active anti-cheat ban
//
// The player's login is checked with Supabase Auth, then their anti-cheat bans
// (public.ac_is_banned, docs/sql/anticheat.sql): a banned player gets no ticket,
// so no ticket-checking server lets them in. The ticket names their account id
// and the server it's for, and lives OKAY_TICKET_TTL seconds. With "cnf"
// (NetworkManager::TicketBinding(): base64url SHA-256 of the client's session
// key) the ticket works only for that one connection. Game servers verify it
// with the PUBLIC key only (`ticketKey` in .okayac); they never need a
// Supabase key.
//
// Secrets (set by the project owner, never committed; see docs/online/anticheat.md):
//   OKAY_TICKET_SEED        base64url 32-byte ed25519 seed (the private key)
//   OKAY_TICKET_PUBLIC_KEY  base64url 32-byte ed25519 public key (= ticketKey)
//   OKAY_TICKET_TTL         optional, seconds (default 600, at most 3600)
// SUPABASE_URL, SUPABASE_ANON_KEY and SUPABASE_SERVICE_ROLE_KEY are provided by
// the Edge runtime; the service key is used only for the ban lookup and never
// leaves the function.

import { importSigningKey, KEY_BINDING, MAX_LIFETIME_SECONDS, signTicket } from "./ticket.ts";
import { type BanAnswer, bannedBody, clientAddresses, parseHwParts } from "./bans.ts";

const AUD = /^[A-Za-z0-9._:-]{1,64}$/; // a concrete server id ("*" tickets aren't issued here)
const HW = /^[0-9a-f]{64}$/;            // engine/include/okay/AntiCheat/AntiCheatHardware.hpp's machine hash

function json(status: number, body: unknown): Response {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "content-type": "application/json", "cache-control": "no-store" },
  });
}

let keyPromise: Promise<CryptoKey> | null = null;
function signingKey(): Promise<CryptoKey> {
  if (!keyPromise) {
    const seed = Deno.env.get("OKAY_TICKET_SEED"), pub = Deno.env.get("OKAY_TICKET_PUBLIC_KEY");
    if (!seed || !pub) return Promise.reject(new Error("ticket key secrets are not set"));
    keyPromise = importSigningKey(seed, pub);
    keyPromise.catch(() => { keyPromise = null; });
  }
  return keyPromise;
}

async function userIdFor(accessToken: string): Promise<string | null> {
  const url = Deno.env.get("SUPABASE_URL"), anon = Deno.env.get("SUPABASE_ANON_KEY");
  if (!url || !anon) throw new Error("Supabase environment is missing");
  const r = await fetch(`${url}/auth/v1/user`, {
    headers: { apikey: anon, authorization: `Bearer ${accessToken}` },
  });
  if (!r.ok) return null;
  const user = await r.json().catch(() => null);
  return typeof user?.id === "string" ? user.id : null;
}

// Does this account, the machine it says it's on, or the address it calls from have an active anti-cheat ban?
// The machine hash and device parts come from the player, so they're only hints: they can find a machine ban,
// never hide an account or address ban. ac_ban_check (docs/sql/anticheat_bans.sql) answers with the kind, the
// reason and the end; a project that hasn't run that file falls back to ac_is_banned (anticheat.sql: account and
// machine hash only); a project with neither has nobody banned. Any other failure refuses the ticket.
async function banFor(sub: string, hw: string | null, parts: string[] | null, ips: string[]): Promise<BanAnswer> {
  const url = Deno.env.get("SUPABASE_URL"), key = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY");
  if (!url || !key) throw new Error("Supabase environment is missing");
  const call = (fn: string, body: unknown) => fetch(`${url}/rest/v1/rpc/${fn}`, {
    method: "POST",
    headers: { apikey: key, authorization: `Bearer ${key}`, "content-type": "application/json" },
    body: JSON.stringify(body),
  });
  const missing = async (r: Response) => r.status === 404 && (await r.json().catch(() => null))?.code === "PGRST202";
  const r = await call("ac_ban_check", { p_user: sub, p_hw_hash: hw, p_hw_parts: parts, p_ips: ips });
  if (r.ok) {
    const a = await r.json();
    return a && typeof a === "object" && a.banned === true ? a as BanAnswer : { banned: false };
  }
  if (!(await missing(r))) throw new Error(`ban lookup failed (${r.status})`);
  const old = await call("ac_is_banned", { p_user: sub, p_hw_hash: hw });
  if (!old.ok) {
    if (await missing(old)) return { banned: false };
    throw new Error(`ban lookup failed (${old.status})`);
  }
  return (await old.json()) === true ? { banned: true, kind: "account" } : { banned: false };
}

// Record that this account used this machine (docs/sql/anticheat.sql ac_note_device): it feeds the admins' "linked accounts" view and
// the ban-evasion signal. Best effort and never blocks a ticket: a project without the function, or a failure, is ignored.
async function noteDevice(sub: string, hw: string | null): Promise<void> {
  if (!hw) return;
  const url = Deno.env.get("SUPABASE_URL"), key = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY");
  if (!url || !key) return;
  try {
    await fetch(`${url}/rest/v1/rpc/ac_note_device`, {
      method: "POST",
      headers: { apikey: key, authorization: `Bearer ${key}`, "content-type": "application/json" },
      body: JSON.stringify({ p_user: sub, p_hw_hash: hw }),
    });
  } catch { /* the ticket matters more than the note */ }
}

Deno.serve(async (req: Request) => {
  if (req.method !== "POST") return json(405, { error: "use POST" });
  const auth = req.headers.get("authorization") ?? "";
  const m = /^Bearer\s+(\S+)$/i.exec(auth);
  if (!m) return json(401, { error: "sign in first" });

  let body: { aud?: unknown; cnf?: unknown; hw_hash?: unknown; hw_parts?: unknown } | null;
  try { body = await req.json(); } catch { return json(400, { error: "body must be JSON" }); }
  const aud = body?.aud, cnf = body?.cnf, hwIn = body?.hw_hash;
  if (typeof aud !== "string" || !AUD.test(aud)) return json(400, { error: "aud must be a game server id" });
  if (cnf !== undefined && (typeof cnf !== "string" || !KEY_BINDING.test(cnf)))
    return json(400, { error: "cnf must be the client's key binding" });
  const hw = typeof hwIn === "string" && HW.test(hwIn) ? hwIn : null;
  const parts = parseHwParts(body?.hw_parts);
  const ips = clientAddresses((n) => req.headers.get(n));

  let sub: string | null;
  try { sub = await userIdFor(m[1]); } catch { return json(500, { error: "auth check failed" }); }
  if (!sub) return json(401, { error: "sign in first" });

  try {
    const ban = await banFor(sub, hw, parts, ips);
    if (ban.banned) return json(403, bannedBody(ban));
  } catch { return json(503, { error: "ban check failed" }); }

  await noteDevice(sub, hw);

  const ttl = Math.min(MAX_LIFETIME_SECONDS, Math.max(30, Number(Deno.env.get("OKAY_TICKET_TTL") ?? 600) || 600));
  const iat = Math.floor(Date.now() / 1000);
  try {
    const ticket = await signTicket({ sub, aud, iat, exp: iat + ttl, cnf: cnf as string | undefined }, await signingKey());
    return json(200, { ticket, exp: iat + ttl, iat });
  } catch {
    return json(500, { error: "could not issue a ticket" });
  }
});
