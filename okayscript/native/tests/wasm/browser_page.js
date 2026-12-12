// One page in the pre-installed headless Chromium (through its Playwright driver) for the wasm32 tests: the files a
// test gives are served from a made-up localhost origin by the script itself (nothing goes to the network), with the
// cross-origin isolation headers shared memory needs (localhost is a secure context, which isolation also needs).
//   const { browser, page, origin } = await openPage({ "/index.html": ["text/html", text or Buffer], ... });
// An entry may also be a function of the request (Playwright's Request) giving [contentType, body, status, headers].
// Every other path answers 404. The page is opened at origin + "/index.html". Our own code.
const { chromium } = require("playwright");

const ORIGIN = "http://localhost:47913";
const ISOLATED = { "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp" };

async function openPage(files, prepare = () => {}) {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  // OKAY_TEST_NO_JSPI=1: the page without JSPI (WebAssembly.Suspending and promising removed before anything runs), as
  // on hosts that lack it (Supabase's Edge Runtime): modules built with --no-jspi must work there; window.okayNoJspi
  // tells the tests not to skip
  if (process.env.OKAY_TEST_NO_JSPI === "1") {
    await page.addInitScript(() => {
      delete WebAssembly.Suspending;
      delete WebAssembly.promising;
      window.okayNoJspi = true;
    });
  }
  await prepare(page);
  await page.route(ORIGIN + "/**", (route) => {
    const entry = files[new URL(route.request().url()).pathname];
    const file = typeof entry === "function" ? entry(route.request()) : entry;  // a function answers from the request
    const [contentType, body, status = 200, headers = {}] = file || ["text/plain", ""];
    return route.fulfill({ status: file ? status : 404, contentType, body: typeof body === "function" ? body() : body,
                           headers: { ...ISOLATED, ...headers } });
  });
  await page.goto(ORIGIN + "/index.html");
  return { browser, page, origin: ORIGIN };
}

// A page with one program: index.html (`body` inside), the loader as /okay_loader.js and the module as /prog.wasm.
function programPage(loader, wasm, body = "", prepare = () => {}, more = {}) {
  const fs = require("fs");
  return openPage({
    ...more,
    "/index.html": ["text/html", "<!doctype html><title>t</title>" + body],
    "/okay_loader.js": ["text/javascript", fs.readFileSync(loader)],
    "/prog.wasm": ["application/wasm", fs.readFileSync(wasm)],
  }, prepare);
}

// The end of a test that needs JSPI: "skip" when `got` is null (the page found no WebAssembly.Suspending); else exit
// code 0 and `got.out` as the file `expect` says, and each problem `more(got)` lists (a text, or a false value when
// fine). Prints "ok" or "FAIL wasm <name>: ..." (and ends the process with 1).
function verdict(name, got, expect, more = () => []) {
  if (got === null) {
    console.log("skip: this browser has no JSPI");
    return;
  }
  const problems = [];
  if (got.code !== 0) problems.push("exit code " + got.code);
  if (got.out !== require("fs").readFileSync(expect, "utf8")) problems.push("printed:\n" + got.out);
  problems.push(...more(got).filter(Boolean));
  if (problems.length) {
    console.log("FAIL wasm " + name + ": " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

// Start the page's program (programPage's /prog.wasm) and keep what it prints: run() gives null for a program that
// stays running (okay.web's Run); window.okayOut() gives the output so far. For the okay.web tests.
async function startProgram(page) {
  return page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", { output: (fd, bytes) => { out += new TextDecoder().decode(bytes); } });
    window.okayOut = () => out;
    const code = await prog.run();  // a Promise for a program whose calls can wait (JSPI): null once main called Run
    return { code, out };
  });
}

// startProgram, then its first checks: run() must give null (web.Run keeps it running) and main must print what the
// file `expect` says. The problems found, as texts (empty when fine).
async function startAndCheck(page, expect) {
  const fs = require("fs");
  const started = await startProgram(page);
  const problems = [];
  const want = fs.readFileSync(expect, "utf8");
  if (started.code !== null) problems.push("run() gave " + started.code + ", not null (web.Run keeps it running)");
  if (started.out !== want) problems.push("main printed:\n" + started.out);
  return problems;
}

// Run in the page (page.evaluate(listChanges, selector)): the MutationRecords kept in window.okayChanges since the last
// call, sorted out and forgotten. The keys (data-okay-key) of the elements put into and taken out of the list `selector`
// (a moved item is in both), each sorted; every other change as "type attribute element item": the element by its id,
// else its class, else its tag; the item by the key of the nearest marked element around it, "-" outside one. For the
// keyed list tests (keyed/, notes/).
function listChanges(selector) {
  const list = document.querySelector(selector);
  const keysOf = (nodes) => Array.from(nodes).filter((n) => n.nodeType === 1).map((n) => n.dataset.okayKey);
  const into = [], out = [], other = [];
  for (const r of window.okayChanges) {
    if (r.target === list && r.type === "childList") {
      into.push(...keysOf(r.addedNodes));
      out.push(...keysOf(r.removedNodes));
    } else {
      const at = r.target.nodeType === 1 ? r.target : r.target.parentElement;
      const item = at.closest("[data-okay-key]");
      other.push(r.type + " " + (r.attributeName || "") + " " + (at.id || at.className || at.tagName.toLowerCase()) + " " +
                 (item ? item.dataset.okayKey : "-"));
    }
  }
  window.okayChanges = [];
  return { into: into.sort().join(","), out: out.sort().join(","), other };
}

// A TCP port of 127.0.0.1 that is free now (listened on and let go), for a server a test starts.
function freePort() {
  return new Promise((done) => {
    const s = require("net").createServer();
    s.listen(0, "127.0.0.1", () => {
      const port = s.address().port;
      s.close(() => done(port));
    });
  });
}

module.exports = { freePort, openPage, programPage, startProgram, startAndCheck, verdict, listChanges, ORIGIN, ISOLATED };
