// The Edge Function test (run_wasm.sh runs it): server.wasm, a plain okay.http server, started by the loader's
// serveOkayScript on a page in the pre-installed headless Chromium; Fetch API Requests are handed to its handler as a
// Supabase Edge Function's Deno.serve would, and the Responses are checked: status, body, a field, a 404, a POST body,
// three requests at once (answered in turn), and the program ending in the middle of a request (503 for it and later
// ones). Prints "ok" or what went wrong; "skip" without JSPI.
//   node run_edge.js <loader.js> <server.wasm>
// Our own code.
const { programPage } = require("../browser_page.js");

async function main() {
  const [loader, wasm] = process.argv.slice(2);
  const { browser, page, origin } = await programPage(loader, wasm);
  const got = await page.evaluate(async (origin) => {
    if (typeof WebAssembly.Suspending !== "function" && !window.okayNoJspi) return null;
    const { serveOkayScript } = await import("/okay_loader.js");
    let out = "";
    const handle = await serveOkayScript("/prog.wasm", {
      output: (fd, bytes) => { out += new TextDecoder().decode(bytes); },
      onExit: (code) => { out += "ended " + code + "\n"; },
    });
    const ask = async (path, init) => {
      const r = await handle(new Request(origin + path, init));
      return { status: r.status, body: await r.text(), okay: r.headers.get("x-okay"), type: r.headers.get("content-type") };
    };
    const hello = await ask("/hello?name=ada");
    const echo = await ask("/echo", { method: "POST", body: '{"n":1}', headers: { "Content-Type": "application/json" } });
    const missing = await ask("/missing");
    const together = await Promise.all([ask("/hello?a"), ask("/hello?b"), ask("/hello?c")]);
    const stop = await ask("/stop");
    const after = await ask("/hello");
    return { out, hello, echo, missing, together, stop, after };
  }, origin);
  await browser.close();
  if (got === null) {
    console.log("skip: this browser has no JSPI");
    return;
  }
  const problems = [];
  const check = (what, value, want) => {
    if (JSON.stringify(value) !== JSON.stringify(want)) problems.push(what + ": got " + JSON.stringify(value) + ", want " + JSON.stringify(want));
  };
  check("hello", [got.hello.status, got.hello.body], [200, "hello GET name=ada"]);
  check("echo", [got.echo.status, got.echo.body, got.echo.okay, got.echo.type], [201, '{"n":1}', "yes", "application/json"]);
  check("missing", [got.missing.status, got.missing.body], [404, "no such page"]);
  check("together", got.together.map((r) => r.body), ["hello GET a", "hello GET b", "hello GET c"]);
  check("output", got.out, "serving\nended 3\n");
  check("stop", [got.stop.status, got.after.status, got.after.body],
        [503, 503, "the server program has ended (exit code 3)"]);
  if (problems.length) {
    console.log("FAIL wasm edge: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.log("FAIL wasm edge: " + err.message);
  process.exit(1);
});
