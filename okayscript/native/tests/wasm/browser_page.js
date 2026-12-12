// One page in the pre-installed headless Chromium (through its Playwright driver) for the wasm32 tests: the files a
// test gives are served from a made-up localhost origin by the script itself (nothing goes to the network), with the
// cross-origin isolation headers shared memory needs (localhost is a secure context, which isolation also needs).
//   const { browser, page, origin } = await openPage({ "/index.html": ["text/html", text or Buffer], ... });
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
    const file = files[new URL(route.request().url()).pathname];
    const [contentType, body] = file || ["text/plain", ""];
    return route.fulfill({ status: file ? 200 : 404, contentType, body: typeof body === "function" ? body() : body,
                           headers: ISOLATED });
  });
  await page.goto(ORIGIN + "/index.html");
  return { browser, page, origin: ORIGIN };
}

// A page with one program: index.html (`body` inside), the loader as /okay_loader.js and the module as /prog.wasm.
function programPage(loader, wasm, body = "", prepare = () => {}) {
  const fs = require("fs");
  return openPage({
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

module.exports = { openPage, programPage, verdict, ORIGIN, ISOLATED };
