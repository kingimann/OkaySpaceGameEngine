// OkayGateway: the hashing, signing and token-reading pieces (docs/online/okay_gateway.md).
// Web Crypto only (no imports), so the same file runs in Supabase Edge (Deno) and in Node 22 for the tests. Written from
// RFC 2104 (HMAC), FIPS 180-4 (SHA-256, through Web Crypto), RFC 4648 section 5 (base64url) and RFC 7519 (JWT); no
// outside code. Nothing here prints or logs a secret.

const enc = new TextEncoder();

export function hex(bytes: Uint8Array): string {
  let s = "";
  for (const b of bytes) s += b.toString(16).padStart(2, "0");
  return s;
}

export function b64url(bytes: Uint8Array): string {
  let bin = "";
  for (const b of bytes) bin += String.fromCharCode(b);
  return btoa(bin).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

export function fromB64url(text: string): Uint8Array {
  if (!/^[A-Za-z0-9_-]*$/.test(text) || text.length % 4 === 1) throw new Error("bad base64url");
  const pad = text.length % 4 === 0 ? "" : "=".repeat(4 - (text.length % 4));
  const bin = atob(text.replace(/-/g, "+").replace(/_/g, "/") + pad);
  return Uint8Array.from(bin, (c) => c.charCodeAt(0));
}

export async function sha256Hex(data: Uint8Array | string): Promise<string> {
  const bytes = typeof data === "string" ? enc.encode(data) : data;
  return hex(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)));
}

export async function hmacHex(key: Uint8Array | string, message: string): Promise<string> {
  const raw = typeof key === "string" ? enc.encode(key) : key;
  const k = await crypto.subtle.importKey("raw", raw, { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  return hex(new Uint8Array(await crypto.subtle.sign("HMAC", k, enc.encode(message))));
}

/** Compare two strings in time that depends only on their length (both sides are hex digests of a fixed, public length). */
export function sameText(a: string, b: string): boolean {
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Developer API keys: "okk_<id>_<secret>". The id (12 lower-case letters and digits) is public and finds the row; the
// secret is 32 random bytes in base64url (43 characters). The database keeps only HMAC-SHA256(pepper, "<id>.<secret>")
// in hex: a copy of the table alone cannot test guesses without the pepper, which lives only in the function's secrets.
// ---------------------------------------------------------------------------------------------------------------------
export const API_KEY = /^okk_([a-z0-9]{12})_([A-Za-z0-9_-]{43})$/;
const ID_ALPHABET = "abcdefghijklmnopqrstuvwxyz0123456789";

export function newKeyId(random: (n: number) => Uint8Array): string {
  // 36 does not divide 256: bytes >= 252 are skipped so every character is equally likely
  let id = "";
  while (id.length < 12) for (const b of random(16)) if (b < 252 && id.length < 12) id += ID_ALPHABET[b % 36];
  return id;
}

export function newKeySecret(random: (n: number) => Uint8Array): string {
  return b64url(random(32));
}

export function keyHash(pepper: string, id: string, secret: string): Promise<string> {
  return hmacHex(pepper, `${id}.${secret}`);
}

export function parseApiKey(text: string): { id: string; secret: string } | null {
  const m = API_KEY.exec(text);
  return m ? { id: m[1], secret: m[2] } : null;
}

// ---------------------------------------------------------------------------------------------------------------------
// Signed service-to-service requests. The caller sends
//   x-okay-caller: <id>   x-okay-timestamp: <unix seconds>   x-okay-nonce: <16-64 base64url>   x-okay-signature: <hex>
// and the signature is HMAC-SHA256(shared secret, canonical text) in hex, where the canonical text is these lines
// joined with "\n":
//   OKAY-GW1-HMAC-SHA256
//   <caller id>
//   <METHOD>
//   <path from /v1/..., no query>
//   <query parameters sorted by name then value, each name=value percent-encoded as URLSearchParams writes them, joined by &>
//   <timestamp>
//   <nonce>
//   <lower-case hex SHA-256 of the body bytes (of nothing for an empty body)>
// Everything that changes what the request does is covered, so a captured request cannot be changed or sent to another
// route; the timestamp limits how old a request may be and the nonce makes each one usable once.
// ---------------------------------------------------------------------------------------------------------------------
export const SIGN_PREFIX = "OKAY-GW1-HMAC-SHA256";
export const CALLER = /^[a-z0-9_-]{1,32}$/;
export const NONCE = /^[A-Za-z0-9_-]{16,64}$/;

export function canonicalQuery(params: URLSearchParams): string {
  const pairs = [...params.entries()].sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : a[1] < b[1] ? -1 : a[1] > b[1] ? 1 : 0);
  const out = new URLSearchParams();
  for (const [k, v] of pairs) out.append(k, v);
  return out.toString();
}

export async function canonicalRequest(caller: string, method: string, path: string, query: URLSearchParams,
                                       timestamp: string, nonce: string, body: Uint8Array): Promise<string> {
  return [SIGN_PREFIX, caller, method.toUpperCase(), path, canonicalQuery(query), timestamp, nonce, await sha256Hex(body)].join("\n");
}

/** The headers a service sends (used by tests, and by any TypeScript service calling the gateway). */
export async function signInternal(caller: string, secret: Uint8Array, method: string, path: string, query: URLSearchParams,
                                   body: Uint8Array, timestamp: number, nonce: string): Promise<Record<string, string>> {
  const text = await canonicalRequest(caller, method, path, query, String(timestamp), nonce, body);
  return {
    "x-okay-caller": caller,
    "x-okay-timestamp": String(timestamp),
    "x-okay-nonce": nonce,
    "x-okay-signature": await hmacHex(secret, text),
  };
}

// ---------------------------------------------------------------------------------------------------------------------
// Reading a session token (RFC 7519) BEFORE asking Supabase Auth about it: cheap shape checks that turn away junk without
// a network call. This never trusts the token: the signature and the session are checked by Supabase Auth
// (GET /auth/v1/user), and the account id it answers must equal "sub".
// ---------------------------------------------------------------------------------------------------------------------
export const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
export interface TokenClaims { sub: string; exp: number; iat?: number; role: string; aal?: string; session_id?: string }

export function readSessionToken(token: string, nowSeconds: number): { ok: true; claims: TokenClaims } | { ok: false; why: string } {
  if (token.length > 8192) return { ok: false, why: "token too long" };
  const parts = token.split(".");
  if (parts.length !== 3 || parts.some((p) => !/^[A-Za-z0-9_-]+$/.test(p))) return { ok: false, why: "not a token" };
  let header: Record<string, unknown>, payload: Record<string, unknown>;
  try {
    header = JSON.parse(new TextDecoder().decode(fromB64url(parts[0])));
    payload = JSON.parse(new TextDecoder().decode(fromB64url(parts[1])));
  } catch { return { ok: false, why: "not a token" }; }
  if (!header || typeof header !== "object" || !payload || typeof payload !== "object") return { ok: false, why: "not a token" };
  if (typeof header.alg !== "string" || !/^(HS|RS|ES|PS)(256|384|512)$|^EdDSA$/.test(header.alg)) return { ok: false, why: "unsigned or unknown algorithm" };
  const sub = payload.sub, exp = payload.exp, role = payload.role;
  if (typeof sub !== "string" || !UUID.test(sub)) return { ok: false, why: "no account id" };
  if (typeof exp !== "number" || !Number.isFinite(exp)) return { ok: false, why: "no expiry" };
  if (exp <= nowSeconds) return { ok: false, why: "expired" };
  if (role !== "authenticated") return { ok: false, why: "not a signed-in session" };
  const aud = payload.aud;
  if (aud !== undefined && aud !== "authenticated" && !(Array.isArray(aud) && aud.includes("authenticated"))) {
    return { ok: false, why: "wrong audience" };
  }
  return {
    ok: true,
    claims: {
      sub, exp, role,
      iat: typeof payload.iat === "number" ? payload.iat : undefined,
      aal: typeof payload.aal === "string" ? payload.aal : undefined,
      session_id: typeof payload.session_id === "string" ? payload.session_id : undefined,
    },
  };
}
