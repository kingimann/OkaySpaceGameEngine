// W13's exit check (run_wasm.sh runs it): the Notes application as a packaged site of plain files (`notes page`, then
// `okayscript build --target wasm32 --no-threads client.okay --site <folder> --package`), served two ways and used in
// the pre-installed headless Chromium:
//   1. by the development server, `okayscript serve <folder> --api server.okay` (the back end built from its source and
//      started by the server; /api forwarded to it);
//   2. by a plain static file server written here (files only, the .gz copy when the browser accepts gzip, hashed names
//      kept for a year) with /api passed to the Notes back end started on its own, as a static host in front of an
//      API would.
// Each time: the page loads the front end by its hashed names, starts on the page made ahead (no notes in it) and loads
// the server's three notes from /api; a note added through the form and one ticked go through the API. The static
// server also checks that the browser got the gzip copies (Content-Encoding: gzip) and that each copy is the file
// gzipped (node's zlib reads it). Prints "ok" or what went wrong.
//   node run_packaged.js <okayscript> <notes source folder> <notes server program> <site folder>
// Our own code, written from RFC 9110 (Content-Encoding, Accept-Encoding) and RFC 9111 (Cache-Control).
const { spawn } = require("child_process");
const fs = require("fs");
const http = require("http");
const net = require("net");
const path = require("path");
const zlib = require("zlib");
const { chromium } = require("playwright");

const TOKEN = "notes-test-token";

function freePort() {
  return new Promise((done) => {
    const s = net.createServer();
    s.listen(0, "127.0.0.1", () => {
      const port = s.address().port;
      s.close(() => done(port));
    });
  });
}

// A program started; resolves once a line of its output matches `ready` (its match), rejects when it ends first.
function start(program, args, env, ready, cwd) {
  // its own process group, so that stopping it stops what it started (`okayscript serve` runs the server it builds,
  // which runs the back end)
  const child = spawn(program, args, { env: { ...process.env, ...env }, cwd, stdio: ["ignore", "pipe", "pipe"], detached: true });
  let out = "";
  return new Promise((resolve, reject) => {
    const seen = (d) => {
      out += d;
      const m = ready.exec(out);
      if (m) resolve({ child, match: m[0], output: () => out });
    };
    child.stdout.on("data", seen);
    child.stderr.on("data", seen);
    child.on("exit", (code) => reject(new Error(program + " ended with " + code + ": " + out)));
  });
}

// Waits until GET url answers 200 (the dev server's back end is built first), for up to `ms`.
async function answered(url, ms) {
  const until = Date.now() + ms;
  while (Date.now() < until) {
    try {
      const r = await fetch(url);
      if (r.status === 200) return true;
    } catch (err) { /* not up yet */ }
    await new Promise((d) => setTimeout(d, 250));
  }
  return false;
}

async function api(base, method, p, body) {
  const r = await fetch(base + p, { method, headers: { "Content-Type": "application/json", Authorization: "Bearer " + TOKEN },
                                    body: body === undefined ? undefined : JSON.stringify(body) });
  return r.status === 204 ? null : r.json();
}

// The plain static file server: the folder's files (/ is index.html), the .gz copy for a browser that accepts gzip,
// /api passed on to `apiBase`. Records what it served.
function staticServer(folder, apiBase, served) {
  const types = { html: "text/html; charset=utf-8", js: "text/javascript", wasm: "application/wasm", css: "text/css" };
  return http.createServer((q, a) => {
    const url = new URL(q.url, "http://x");
    if (url.pathname === "/api" || url.pathname.startsWith("/api/")) {
      const chunks = [];
      q.on("data", (c) => chunks.push(c));
      q.on("end", async () => {
        const headers = { ...q.headers };
        delete headers.host;
        delete headers.connection;
        const r = await fetch(apiBase + url.pathname + url.search, { method: q.method, headers,
                                                                     body: chunks.length ? Buffer.concat(chunks) : undefined });
        a.writeHead(r.status, { "Content-Type": r.headers.get("content-type") || "text/plain" });
        a.end(Buffer.from(await r.arrayBuffer()));
      });
      return;
    }
    const name = url.pathname === "/" ? "index.html" : url.pathname.slice(1);
    const file = path.join(folder, name);
    if (name.includes("..") || name.includes("/") || !fs.existsSync(file)) {
      a.writeHead(404);
      a.end();
      return;
    }
    const gzip = /\bgzip\b/.test(q.headers["accept-encoding"] || "") && fs.existsSync(file + ".gz");
    const hashed = /\.[0-9a-f]{12}\.[a-z]+$/.test(name);
    a.writeHead(200, { "Content-Type": types[name.split(".").pop()] || "application/octet-stream",
                       "Cache-Control": hashed ? "public, max-age=31536000, immutable" : "no-cache",
                       ...(gzip ? { "Content-Encoding": "gzip", Vary: "Accept-Encoding" } : {}) });
    served.push(name + (gzip ? " gzip" : ""));
    a.end(fs.readFileSync(gzip ? file + ".gz" : file));
  });
}

// The application used in a new page at `base`: returns the problems found.
async function useIt(browser, base, name) {
  const problems = [];
  const check = (what, got, want) => {
    if (JSON.stringify(got) !== JSON.stringify(want)) problems.push(name + ": " + what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want));
  };
  const page = await browser.newPage();
  const errors = [];
  page.on("pageerror", (e) => errors.push(String(e)));
  const asked = [];
  page.on("request", (q) => asked.push(new URL(q.url()).pathname));
  await page.goto(base + "/");
  await page.waitForSelector('#app[data-okay-hydrated="yes"]', { timeout: 30000 }).catch(() => problems.push(name + ": not hydrated"));
  const keys = () => page.evaluate(() => Array.from(document.querySelectorAll("#notes > li")).map((li) => li.dataset.okayKey).join(","));
  await page.waitForFunction(() => document.querySelectorAll("#notes > li").length === 3, null, { timeout: 30000 })
    .catch(() => problems.push(name + ": the notes were not loaded"));
  check("notes loaded", await keys(), "1,2,3");
  check("the front end by hashed names", asked.filter((p) => /^\/app\.[0-9a-f]{12}\.(js|wasm)$/.test(p)).length, 2);
  check("the style sheet by its hashed name", asked.some((p) => /^\/style\.[0-9a-f]{12}\.css$/.test(p)), true);
  await page.fill("#token", TOKEN);
  await page.fill("#title", "tea " + name);
  await page.click('button[type="submit"]');
  await page.waitForFunction(() => document.querySelectorAll("#notes > li").length === 4, null, { timeout: 30000 })
    .catch(() => problems.push(name + ": the note was not added"));
  await page.click('[data-okay-key="2"] .toggle');
  await page.waitForFunction(() => document.querySelector('[data-okay-key="2"]').dataset.done === "true", null, { timeout: 30000 })
    .catch(() => problems.push(name + ": the note was not ticked"));
  check("errors on the page", errors, []);
  await page.close();
  return problems;
}

async function seed(base) {
  await api(base, "POST", "/api/notes", { title: "milk", text: "two litres" });
  await api(base, "POST", "/api/notes", { title: "bread", text: "" });
  await api(base, "POST", "/api/notes", { title: "eggs", text: "six" });
}

async function main() {
  const [okayscript, notesDir, notesServer, site] = process.argv.slice(2);
  const problems = [];
  const browser = await chromium.launch();
  const children = [];
  try {
    // 1. the development server, with the back end built from source
    const devPort = await freePort();
    const dev = await start(okayscript, ["serve", site, "--port", String(devPort), "--api", path.join(notesDir, "server.okay")],
                            { NOTES_TOKEN: TOKEN, NOTES_PORT: "", TMPDIR: path.dirname(path.resolve(site)) }, /on http:\/\/127\.0\.0\.1:\d+/, notesDir);
    children.push(dev.child);
    const devBase = "http://127.0.0.1:" + devPort;
    if (!(await answered(devBase + "/api/notes", 120000))) {
      problems.push("dev: the back end did not answer: " + dev.output());
    } else {
      await seed(devBase);
      const page = await (await fetch(devBase + "/")).text();
      if (!page.includes("/__reload")) problems.push("dev: the page has no reload script");
      problems.push(...(await useIt(browser, devBase, "dev")));
    }
    // 2. a plain static file server, /api passed to the back end started on its own
    const back = await start(notesServer, [], { NOTES_PORT: "0", NOTES_TOKEN: TOKEN, NOTES_SITE: site },
                             /http:\/\/127\.0\.0\.1:\d+/);
    children.push(back.child);
    await seed(back.match);
    const served = [];
    const server = staticServer(site, back.match, served);
    const port = await freePort();
    await new Promise((d) => server.listen(port, "127.0.0.1", d));
    try {
      problems.push(...(await useIt(browser, "http://127.0.0.1:" + port, "static")));
    } finally {
      server.close();
    }
    const gz = served.filter((s) => s.endsWith(" gzip")).map((s) => s.replace(/\.[0-9a-f]{12}\./, ".#."));
    for (const want of ["index.html gzip", "app.#.js gzip", "app.#.wasm gzip", "style.#.css gzip"]) {
      if (!gz.includes(want)) problems.push("static: not served as gzip: " + want + " (served " + served.join(", ") + ")");
    }
    for (const f of fs.readdirSync(site).filter((n) => n.endsWith(".gz"))) {
      const same = Buffer.compare(zlib.gunzipSync(fs.readFileSync(path.join(site, f))), fs.readFileSync(path.join(site, f.slice(0, -3)))) === 0;
      if (!same) problems.push("the gzip copy " + f + " is not its file");
    }
  } finally {
    await browser.close();
    for (const c of children) {
      try { process.kill(-c.pid, "SIGTERM"); } catch (err) { /* already ended */ }
    }
  }
  if (problems.length) {
    console.log("FAIL wasm notes_packaged: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
