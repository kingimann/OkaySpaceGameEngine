// Supabase Edge Function: OkayGateway (docs/online/okay_gateway.md). gateway.ts holds the logic; this file gives it the
// real calls.
//
//   https://<project>.supabase.co/functions/v1/okay-gateway/v1/...
//
// Deploy with verify_jwt OFF (scripts/deploy-gateway.sh does): the public, developer and internal groups have no session
// token, and the gateway checks every session token itself through Supabase Auth.
//
// Settings (function secrets, set by the project owner; never committed, never printed; see the doc):
//   OKAY_GATEWAY_KEY_PEPPER   32+ random characters; API keys work only when it is set (rotating it ends every key)
//   OKAY_GATEWAY_CALLERS      JSON {"<service id>": {"secret": "<base64url, 32+ bytes>", "scopes": ["users.read", ...]}}
//   OKAY_GATEWAY_ADMIN_IPS    optional: a comma list; admin routes only from these addresses
//   OKAY_GATEWAY_ADMIN_MFA    optional: "required" = every admin route needs a session with a second factor (aal2)
//   OKAY_GATEWAY_CLIENT_IP    optional: which header carries the caller's address (default xff-first)
//   OKAY_GATEWAY_PUBLIC_URL   optional: the address the download pointers use (default SUPABASE_URL)
// SUPABASE_URL, SUPABASE_ANON_KEY and SUPABASE_SERVICE_ROLE_KEY are provided by the Edge runtime. The service-role key
// is used only in this file, only for /rest/v1/rpc calls to the gateway's own database functions, and never leaves the
// function: no answer, log line or header carries it.
import { configFromEnv, type Deps, handleGateway, type RpcResult } from "./gateway.ts";

const SUPA = (Deno.env.get("SUPABASE_URL") ?? "").replace(/\/+$/, "");
const ANON = Deno.env.get("SUPABASE_ANON_KEY") ?? "";
const SERVICE = Deno.env.get("SUPABASE_SERVICE_ROLE_KEY") ?? "";
const { cfg, problems } = configFromEnv((n) => Deno.env.get(n));
for (const p of problems) console.warn(`okay-gateway setting: ${p}`);

// The legacy service_role key is a JWT and goes in both headers; a newer "sb_secret_..." key is not a JWT and goes in
// apikey only (Supabase's API keys documentation).
const serviceHeaders: Record<string, string> = SERVICE.startsWith("sb_secret_")
  ? { apikey: SERVICE, "content-type": "application/json" }
  : { apikey: SERVICE, authorization: `Bearer ${SERVICE}`, "content-type": "application/json" };

const deps: Deps = {
  async authUser(token) {
    const r = await fetch(`${SUPA}/auth/v1/user`, { headers: { apikey: ANON, authorization: `Bearer ${token}` } });
    if (!r.ok) { await r.body?.cancel(); return null; }
    const u = await r.json().catch(() => null);
    return typeof u?.id === "string" ? { id: u.id } : null;
  },
  async rpc(fn, args): Promise<RpcResult> {
    const r = await fetch(`${SUPA}/rest/v1/rpc/${encodeURIComponent(fn)}`, { method: "POST", headers: serviceHeaders, body: JSON.stringify(args) });
    const text = await r.text();
    let body: unknown = null;
    try { body = text ? JSON.parse(text) : null; } catch { body = null; }
    return { ok: r.ok, status: r.status, body };
  },
  now: () => Date.now(),
  random: (n) => crypto.getRandomValues(new Uint8Array(n)),
  warn: (line) => console.warn(line),
};

Deno.serve(async (req) => {
  if (!SUPA || !ANON || !SERVICE) {
    return new Response(JSON.stringify({ error: "not_configured", message: "The gateway is not configured." }),
                        { status: 503, headers: { "content-type": "application/json", "cache-control": "no-store" } });
  }
  return await handleGateway(req, deps, cfg);
});
