// OkayGateway: THE endpoint permission table (docs/online/okay_gateway.md, "Routes"). Every route the gateway answers is
// one row here: its group, what the caller must have (a role rank, an admin permission, a key or service scope), its rate
// limits and its largest body, and the fields it takes. The gateway refuses any path or method that is not a row.
// No Deno APIs. Written for OkaySpace; no outside code.
import type { Schema } from "./validate.ts";

export type Group = "public" | "auth" | "developer" | "internal" | "admin";

export interface Route {
  id: string;                 // a stable name, used in logs and rate-limit keys
  method: "GET" | "POST";
  path: string;               // after the version: "/auth/keys" means /v1/auth/keys
  group: Group;
  rank?: number;              // admin: the lowest role rank (admin.sql role_rank: 1 moderator, 2 staff, 3 admin, 4 owner)
  permission?: string;        // admin: the admin_permissions row the database re-checks (admin_gate_as)
  scope?: string;             // developer: the key scope (gw_scopes); internal: the service scope
  rate: { ip: number; subject: number; window: number };   // requests per window (seconds) per address and per caller
  maxBody: number;            // bytes; 0 = no body allowed
  body?: Schema;
  query?: Schema;
  cache?: number;             // public answers only: seconds a CDN or client may keep it
}

export const API_VERSIONS = ["v1"] as const;
export const CURRENT_VERSION = "v1";

// Rate limits that hold across every route (the "*" buckets): per address before anyone is identified, then per
// account, key or service. Incidents block a subject through these same buckets (gw_block in gateway.sql).
export const GLOBAL_RATE = { ip: 600, subject: 1200, window: 60 };
export const ABSOLUTE_MAX_BODY = 65536;

const KEY_ID = /^[a-z0-9]{12}$/;
const SCOPE = /^[a-z_]+\.[a-z_]+$/;
const BOARD = /^[A-Za-z0-9_.:-]{1,64}$/;
const BADGES = ["owner", "admin", "staff", "moderator", "support", "developer", "beta", "partner"] as const;

export const ROUTES: readonly Route[] = [
  // ---- public: no account. Pointers only: release files and versions.json are fetched straight from the public bucket.
  { id: "public.status", method: "GET", path: "/public/status", group: "public",
    rate: { ip: 120, subject: 0, window: 60 }, maxBody: 0, cache: 15 },
  { id: "public.version", method: "GET", path: "/public/version", group: "public",
    rate: { ip: 60, subject: 0, window: 60 }, maxBody: 0, cache: 60 },
  { id: "public.downloads", method: "GET", path: "/public/downloads", group: "public",
    rate: { ip: 60, subject: 0, window: 60 }, maxBody: 0, cache: 300 },

  // ---- auth: a signed-in player's session token, checked by Supabase Auth, plus site and anti-cheat bans.
  { id: "auth.session", method: "GET", path: "/auth/session", group: "auth",
    rate: { ip: 60, subject: 60, window: 60 }, maxBody: 0 },
  { id: "auth.keys.list", method: "GET", path: "/auth/keys", group: "auth",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 0 },
  { id: "auth.keys.create", method: "POST", path: "/auth/keys", group: "auth",
    rate: { ip: 20, subject: 5, window: 3600 }, maxBody: 1024,
    body: { name: { t: "str", min: 1, max: 60 },
            scopes: { t: "strs", min: 1, max: 16, itemMax: 40, itemRe: SCOPE },
            days: { t: "int", min: 1, max: 365, opt: true } } },
  { id: "auth.keys.revoke", method: "POST", path: "/auth/keys/revoke", group: "auth",
    rate: { ip: 60, subject: 30, window: 3600 }, maxBody: 512,
    body: { key_id: { t: "str", max: 12, re: KEY_ID }, reason: { t: "str", max: 200, opt: true } } },
  { id: "auth.keys.rotate", method: "POST", path: "/auth/keys/rotate", group: "auth",
    rate: { ip: 20, subject: 10, window: 3600 }, maxBody: 256,
    body: { key_id: { t: "str", max: 12, re: KEY_ID } } },

  // ---- developer: an API key with the route's scope. No session token is accepted here.
  { id: "dev.whoami", method: "GET", path: "/dev/whoami", group: "developer",
    rate: { ip: 120, subject: 60, window: 60 }, maxBody: 0 },
  { id: "dev.leaderboard", method: "GET", path: "/dev/leaderboard", group: "developer", scope: "leaderboards.read",
    rate: { ip: 300, subject: 120, window: 60 }, maxBody: 0,
    query: { board: { t: "str", max: 64, re: BOARD }, limit: { t: "int", min: 1, max: 100, opt: true } } },
  { id: "dev.servers", method: "GET", path: "/dev/servers", group: "developer", scope: "servers.read",
    rate: { ip: 300, subject: 120, window: 60 }, maxBody: 0,
    query: { game: { t: "str", max: 64, re: BOARD, opt: true }, limit: { t: "int", min: 1, max: 200, opt: true } } },
  { id: "dev.profile", method: "GET", path: "/dev/profile", group: "developer", scope: "profile.read",
    rate: { ip: 120, subject: 60, window: 60 }, maxBody: 0 },

  // ---- internal: our own services, signed with a shared secret (x-okay-caller / -timestamp / -nonce / -signature).
  { id: "internal.users.state", method: "POST", path: "/internal/users/state", group: "internal", scope: "users.read",
    rate: { ip: 1200, subject: 1200, window: 60 }, maxBody: 256,
    body: { user_id: { t: "uuid" } } },
  { id: "internal.security.report", method: "POST", path: "/internal/security/report", group: "internal", scope: "security.report",
    rate: { ip: 600, subject: 600, window: 60 }, maxBody: 1024,
    body: { subject: { t: "str", max: 100, re: /^(ip:[0-9A-Fa-f:.]{2,45}|user:[0-9a-f-]{36}|key:[a-z0-9]{12})$/ },
            kind: { t: "str", max: 16, oneOf: ["cheat", "flood", "abuse", "other"] },
            detail: { t: "str", max: 250 } } },

  // ---- admin: a session token AND a role rank here, AND the permission re-checked in the database (admin_gate_as,
  // with its own per-admin rate limit and refusal log), AND every action written to admin_log. Never an API key.
  { id: "admin.whoami", method: "GET", path: "/admin/whoami", group: "admin", rank: 0, permission: "dashboard.view",
    rate: { ip: 60, subject: 60, window: 60 }, maxBody: 0 },
  { id: "admin.users.ban", method: "POST", path: "/admin/users/ban", group: "admin", rank: 1, permission: "users.ban",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 1024,
    body: { user_id: { t: "uuid" }, reason: { t: "str", max: 300 }, hours: { t: "int", min: 0, max: 87600 } } },
  { id: "admin.users.unban", method: "POST", path: "/admin/users/unban", group: "admin", rank: 1, permission: "users.ban",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 256,
    body: { user_id: { t: "uuid" } } },
  { id: "admin.users.badge", method: "POST", path: "/admin/users/badge", group: "admin", rank: 2, permission: "roles.manage",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 256,
    body: { user_id: { t: "uuid" }, badge: { t: "str", max: 16, oneOf: BADGES }, on: { t: "bool" } } },
  { id: "admin.users.verify", method: "POST", path: "/admin/users/verify", group: "admin", rank: 2, permission: "users.verify",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 256,
    body: { user_id: { t: "uuid" }, on: { t: "bool" } } },
  { id: "admin.config", method: "POST", path: "/admin/config", group: "admin", rank: 3, permission: "config.write",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 4096,
    body: { key: { t: "str", max: 64, re: /^[a-z0-9_.]{1,64}$/ }, value: { t: "str", max: 2000 },
            confirm: { t: "str", max: 64, opt: true } } },
  { id: "admin.keys.revoke", method: "POST", path: "/admin/keys/revoke", group: "admin", rank: 3, permission: "gateway.keys",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 512,
    body: { key_id: { t: "str", max: 12, re: KEY_ID }, reason: { t: "str", max: 200 } } },
  { id: "admin.security.log", method: "GET", path: "/admin/security/log", group: "admin", rank: 3, permission: "gateway.security",
    rate: { ip: 60, subject: 60, window: 60 }, maxBody: 0,
    query: { limit: { t: "int", min: 1, max: 500, opt: true } } },
  { id: "admin.security.incidents", method: "GET", path: "/admin/security/incidents", group: "admin", rank: 3, permission: "gateway.security",
    rate: { ip: 60, subject: 60, window: 60 }, maxBody: 0,
    query: { limit: { t: "int", min: 1, max: 500, opt: true } } },
  { id: "admin.security.close", method: "POST", path: "/admin/security/incidents/close", group: "admin", rank: 3, permission: "gateway.security",
    rate: { ip: 60, subject: 30, window: 60 }, maxBody: 128,
    body: { id: { t: "int", min: 1, max: 9007199254740991 } } },
];

/** The route for a method and path (after the version), and whether the path exists with another method. */
export function findRoute(method: string, path: string): { route?: Route; otherMethod: boolean } {
  let otherMethod = false;
  for (const r of ROUTES) {
    if (r.path !== path) continue;
    if (r.method === method) return { route: r, otherMethod: false };
    otherMethod = true;
  }
  return { otherMethod };
}

/** The group a path belongs to by its first part, so a route can never sit under another group's prefix. */
export function groupOfPath(path: string): Group | null {
  const first = path.split("/")[1];
  return first === "public" ? "public" : first === "auth" ? "auth" : first === "dev" ? "developer"
    : first === "internal" ? "internal" : first === "admin" ? "admin" : null;
}
