// Self-test for bans.ts: `node --experimental-strip-types bans_test.ts` (Node 22+) or `deno run bans_test.ts`.
import { bannedBody, checkBans, clientAddresses, parseHwParts } from "./bans.ts";

let failures = 0;
function check(ok: boolean, what: string) { if (!ok) { failures++; console.error("FAIL:", what); } }

const g = "1".repeat(32), v = "2".repeat(32), c = "3".repeat(32);
check(JSON.stringify(parseHwParts([g, v, c])) === JSON.stringify([g, v, c]), "three parts");
check(parseHwParts([g, "", c]) !== null, "a missing volume is fine");
check(parseHwParts(["", v, c]) !== null, "two parts without the machine id are fine");
check(parseHwParts(["", "", c]) === null, "a CPU alone is not an id");
check(parseHwParts(["C:\\1234-ABCD", "", ""]) === null, "a raw serial is refused");
check(parseHwParts(["A".repeat(32), v, c]) === null, "upper-case hex is refused");
check(parseHwParts([g, v]) === null, "two entries are refused");
check(parseHwParts("nope") === null, "not an array");

const hdr = (m: Record<string, string>) => (n: string) => m[n] ?? null;
check(JSON.stringify(clientAddresses(hdr({ "x-forwarded-for": "10.9.8.7, 198.51.100.77" }))) === JSON.stringify(["10.9.8.7", "198.51.100.77"]),
      "every forwarded address is kept (a fake first one can't hide the real one)");
check(JSON.stringify(clientAddresses(hdr({ "x-real-ip": "[2001:db8::1]:443" }))) === JSON.stringify(["2001:db8::1"]), "v6 with a port");
check(JSON.stringify(clientAddresses(hdr({ "x-forwarded-for": "203.0.113.7:5000" }))) === JSON.stringify(["203.0.113.7"]), "v4 with a port");
check(clientAddresses(hdr({ "x-forwarded-for": "<script>, ;drop table" })).length === 0, "junk is dropped");
check(clientAddresses(hdr({ "x-forwarded-for": Array(20).fill("1.2.3.4").map((x, i) => x.replace("4", String(i))).join(",") })).length === 8,
      "at most 8 addresses");

const b = bannedBody({ banned: true, kind: "address", reason: "cheat farm", until: "2026-12-06T10:00:00+00:00" });
check(b.error === "banned" && b.kind === "address" && b.reason === "cheat farm" && b.until === "2026-12-06T10:00:00+00:00", "banned body");
check(bannedBody({ banned: true }).until === null && bannedBody({ banned: true }).kind === "account", "banned body defaults");

// checkBans: the new function, the old one, neither, and a failure (a fake service-role call; no network)
const answer = (status: number, body: unknown) => new Response(JSON.stringify(body), { status });
const noFn = () => answer(404, { code: "PGRST202" });
const seen: string[] = [];
const viaNew = await checkBans(async (fn, body) => { seen.push(fn + JSON.stringify(body)); return answer(200, { banned: true, kind: "address", reason: "r" }); },
                               "u1", null, null, ["203.0.113.7"]);
check(viaNew.banned && viaNew.kind === "address" && seen[0].startsWith('ac_ban_check{"p_user":"u1"') && seen[0].includes("203.0.113.7"), "ac_ban_check answers");
check(!(await checkBans(async () => answer(200, { banned: false }), "u1", null, null, [])).banned, "not banned");
const viaOld = await checkBans(async (fn) => fn === "ac_ban_check" ? noFn() : answer(200, true), "u1", "a".repeat(64), null, []);
check(viaOld.banned && viaOld.kind === "account", "falls back to ac_is_banned");
check(!(await checkBans(async () => noFn(), "u1", null, null, [])).banned, "neither function: nobody is banned");
let threw = false;
try { await checkBans(async () => answer(500, { message: "boom" }), "u1", null, null, []); } catch { threw = true; }
check(threw, "a failed lookup throws (the caller refuses)");

if (failures) { console.error(`${failures} check(s) failed`); throw new Error("bans_test failed"); }
console.log("bans_test: all checks passed");
