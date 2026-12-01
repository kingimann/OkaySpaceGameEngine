// Ban inputs for the session-ticket function (docs/online/anticheat.md "Bans: account, address, device").
// Plain functions with no Deno or network calls, so bans_test.ts runs them on Node 22 in CI.

// The device parts a game sends: three entries (machine id, system volume, CPU), each 32 lower-case hex digits
// (a salted one-way hash made on the player's machine) or "" when the machine had no such part. Anything else is
// dropped: the function never stores or forwards a value that could be a raw serial number.
const PART = /^[0-9a-f]{32}$/;
export function parseHwParts(v: unknown): string[] | null {
  if (!Array.isArray(v) || v.length !== 3) return null;
  const out: string[] = [];
  for (const x of v) {
    if (typeof x !== "string" || (x !== "" && !PART.test(x))) return null;
    out.push(x);
  }
  // the same rule as the engine and ac_valid_hw_parts: the machine id, or two other parts
  if (out[0] === "" && (out[1] === "" || out[2] === "")) return null;
  return out;
}

// Every address the request's proxies reported, at most 8, for the address-ban check. A player can put a fake
// address in front of X-Forwarded-For, but the proxies append the real one, and a ban on ANY listed address
// refuses the ticket: so a fake entry can't hide a banned address. Only text that looks like an IPv4 or IPv6
// address is kept (Postgres parses it again).
const ADDR = /^[0-9A-Fa-f:.]{2,45}$/;
/** One header entry as an address ("[v6]:port" and "v4:port" lose the port), or null when it does not look like one.
 *  Shared with okay-gateway's clientIp. */
export function cleanAddress(s: string): string | null {
  let a = s.trim();
  if (a.startsWith("[") && a.includes("]")) a = a.slice(1, a.indexOf("]"));           // [v6]:port
  else if (/^\d+\.\d+\.\d+\.\d+:\d+$/.test(a)) a = a.slice(0, a.lastIndexOf(":"));   // v4:port
  return ADDR.test(a) && (a.includes(".") || a.includes(":")) ? a : null;
}
export function clientAddresses(get: (name: string) => string | null): string[] {
  const out: string[] = [];
  const add = (s: string) => {
    const a = cleanAddress(s);
    if (a !== null && !out.includes(a) && out.length < 8) out.push(a);
  };
  for (const h of ["x-forwarded-for", "x-real-ip", "cf-connecting-ip", "fly-client-ip"]) {
    const v = get(h);
    if (v) for (const part of v.split(",")) add(part);
  }
  return out;
}

// What a banned player is told: the kind, the reason and when it ends (null = never).
export interface BanAnswer { banned: boolean; kind?: string; reason?: string; until?: string | null }
export function bannedBody(b: BanAnswer): Record<string, unknown> {
  return {
    error: "banned",
    kind: typeof b.kind === "string" ? b.kind : "account",
    reason: typeof b.reason === "string" ? b.reason.slice(0, 300) : "",
    until: typeof b.until === "string" ? b.until : null,
  };
}

// Does this account, the machine it says it's on, or the address it calls from have an active anti-cheat ban?
// `call(fn, body)` posts to a database function as the service role (/rest/v1/rpc/<fn>); the session-ticket and
// okay-gateway functions each pass their own. The machine hash and device parts come from the player, so they're only
// hints: they can find a machine ban, never hide an account or address ban. ac_ban_check (docs/sql/anticheat_bans.sql)
// answers with the kind, the reason and the end; a project that hasn't run that file falls back to ac_is_banned
// (anticheat.sql: account and machine hash only); a project with neither has nobody banned. Any other failure throws,
// and the caller refuses.
export type RpcCall = (fn: string, body: unknown) => Promise<Response>;
export async function checkBans(call: RpcCall, sub: string, hw: string | null, parts: string[] | null, ips: string[]): Promise<BanAnswer> {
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
