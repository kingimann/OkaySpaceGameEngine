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
export function clientAddresses(get: (name: string) => string | null): string[] {
  const out: string[] = [];
  const add = (s: string) => {
    let a = s.trim();
    if (a.startsWith("[") && a.includes("]")) a = a.slice(1, a.indexOf("]"));           // [v6]:port
    else if (/^\d+\.\d+\.\d+\.\d+:\d+$/.test(a)) a = a.slice(0, a.lastIndexOf(":"));   // v4:port
    if (ADDR.test(a) && (a.includes(".") || a.includes(":")) && !out.includes(a) && out.length < 8) out.push(a);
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
