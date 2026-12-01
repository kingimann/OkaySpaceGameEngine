// OkayGateway: request validation (docs/online/okay_gateway.md, "Request validation"). Our own small schema checker:
// every route names the fields it takes, their types and limits; anything else is refused. No Deno APIs, so it runs in
// Node for the tests. Written for OkaySpace; no outside code.

export type FieldSpec =
  | { t: "str"; max: number; min?: number; re?: RegExp; oneOf?: readonly string[]; opt?: boolean }
  | { t: "int"; min: number; max: number; opt?: boolean }
  | { t: "bool"; opt?: boolean }
  | { t: "uuid"; opt?: boolean }
  | { t: "strs"; min: number; max: number; itemMax: number; itemRe?: RegExp; opt?: boolean };
export type Schema = Readonly<Record<string, FieldSpec>>;
export type Checked = { ok: true; value: Record<string, unknown> } | { ok: false; why: string };

const UUID_RE = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
// No control characters (a log line or a reason can't be split or hidden), no lone UTF-16 halves.
const CONTROL = /[\u0000-\u001f\u007f]/;
const LONE_SURROGATE = /[\ud800-\udbff](?![\udc00-\udfff])|(?<![\ud800-\udbff])[\udc00-\udfff]/;

function checkString(name: string, v: string, max: number, min = 0, re?: RegExp, oneOf?: readonly string[]): string | null {
  if (v.length < min) return `${name} is too short`;
  if (v.length > max) return `${name} is too long (at most ${max} characters)`;
  if (CONTROL.test(v) || LONE_SURROGATE.test(v)) return `${name} contains characters that are not allowed`;
  if (oneOf && !oneOf.includes(v)) return `${name} must be one of: ${oneOf.join(", ")}`;
  if (re && !re.test(v)) return `${name} has the wrong format`;
  return null;
}

function checkField(name: string, spec: FieldSpec, v: unknown): string | null {
  switch (spec.t) {
    case "str":
      return typeof v !== "string" ? `${name} must be text` : checkString(name, v, spec.max, spec.min, spec.re, spec.oneOf);
    case "int":
      if (typeof v !== "number" || !Number.isSafeInteger(v)) return `${name} must be a whole number`;
      return v < spec.min || v > spec.max ? `${name} must be between ${spec.min} and ${spec.max}` : null;
    case "bool":
      return typeof v === "boolean" ? null : `${name} must be true or false`;
    case "uuid":
      return typeof v === "string" && UUID_RE.test(v) ? null : `${name} must be an account id`;
    case "strs": {
      if (!Array.isArray(v)) return `${name} must be a list`;
      if (v.length < spec.min || v.length > spec.max) return `${name} must have ${spec.min} to ${spec.max} entries`;
      for (const x of v) {
        if (typeof x !== "string") return `${name} must be a list of text`;
        const why = checkString(name, x, spec.itemMax, 1, spec.itemRe);
        if (why) return why;
      }
      return null;
    }
  }
}

/** A JSON body: an object with only the schema's fields, each of the right type and size. */
export function checkBody(value: unknown, schema: Schema): Checked {
  if (!value || typeof value !== "object" || Array.isArray(value)) return { ok: false, why: "the body must be a JSON object" };
  const obj = value as Record<string, unknown>;
  for (const k of Object.keys(obj)) if (!Object.hasOwn(schema, k)) return { ok: false, why: `unknown field: ${k.slice(0, 40)}` };
  const out: Record<string, unknown> = {};
  for (const [k, spec] of Object.entries(schema)) {
    if (!Object.hasOwn(obj, k) || obj[k] === null) {
      if (spec.opt) continue;
      return { ok: false, why: `${k} is required` };
    }
    const why = checkField(k, spec, obj[k]);
    if (why) return { ok: false, why };
    out[k] = obj[k];
  }
  return { ok: true, value: out };
}

/** Query parameters: the same rules, read from text (int as decimal digits, bool as true/false; no lists). Each at most once. */
export function checkQuery(params: URLSearchParams, schema: Schema): Checked {
  const seen = new Set<string>();
  const obj: Record<string, unknown> = {};
  for (const [k, v] of params) {
    if (!Object.hasOwn(schema, k)) return { ok: false, why: `unknown parameter: ${k.slice(0, 40)}` };
    if (seen.has(k)) return { ok: false, why: `${k} given twice` };
    seen.add(k);
    const spec = schema[k];
    if (spec.t === "int") obj[k] = /^-?\d{1,15}$/.test(v) ? Number(v) : v;
    else if (spec.t === "bool") obj[k] = v === "true" ? true : v === "false" ? false : v;
    else if (spec.t === "strs") return { ok: false, why: `${k} cannot be a query parameter` };
    else obj[k] = v;
  }
  return checkBody(obj, schema);
}

/** Strict content types: a body must be exactly application/json (with an optional utf-8 charset). */
export function jsonContentType(header: string | null): boolean {
  if (!header) return false;
  return /^application\/json\s*(;\s*charset\s*=\s*"?utf-8"?\s*)?$/i.test(header.trim());
}

/**
 * Read at most `max` bytes of a body. A Content-Length over the limit is refused before anything is read; a body without
 * one (or that lies about it) is read in pieces and stopped as soon as it passes the limit.
 */
export async function readLimited(req: Request, max: number): Promise<{ ok: true; bytes: Uint8Array } | { ok: false; tooLarge: boolean }> {
  const declared = req.headers.get("content-length");
  if (declared !== null) {
    if (!/^\d{1,12}$/.test(declared.trim())) return { ok: false, tooLarge: false };
    if (Number(declared) > max) { await req.body?.cancel().catch(() => {}); return { ok: false, tooLarge: true }; }
  }
  if (!req.body) return { ok: true, bytes: new Uint8Array(0) };
  const reader = req.body.getReader();
  const chunks: Uint8Array[] = [];
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    total += value.byteLength;
    if (total > max) { await reader.cancel().catch(() => {}); return { ok: false, tooLarge: true }; }
    chunks.push(value);
  }
  const out = new Uint8Array(total);
  let at = 0;
  for (const c of chunks) { out.set(c, at); at += c.byteLength; }
  return { ok: true, bytes: out };
}

/** Parse a body as JSON, refusing invalid UTF-8 and nesting deeper than `maxDepth`. */
export function parseJson(bytes: Uint8Array, maxDepth = 4): { ok: true; value: unknown } | { ok: false } {
  let text: string;
  try { text = new TextDecoder("utf-8", { fatal: true }).decode(bytes); } catch { return { ok: false }; }
  let depth = 0, maxSeen = 0, inStr = false;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (inStr) { if (c === "\\") i++; else if (c === "\"") inStr = false; continue; }
    if (c === "\"") inStr = true;
    else if (c === "{" || c === "[") { depth++; if (depth > maxSeen) maxSeen = depth; }
    else if (c === "}" || c === "]") depth--;
  }
  if (maxSeen > maxDepth) return { ok: false };
  try { return { ok: true, value: JSON.parse(text) }; } catch { return { ok: false }; }
}
