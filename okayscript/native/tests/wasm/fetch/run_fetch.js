// The fetch test (run_wasm.sh runs it): fetch.wasm on a page in the pre-installed headless Chromium, whose okay.http
// requests go through the page's fetch while main waits (JSPI, or the --no-jspi unwinding). The page's server is the
// test itself (browser_page.js answers every request, nothing goes to the network): /api/hello, /api/echo (which sends
// back the method, the X-Okay field and the body, and an X-Echo field the page may read), and an https origin that
// allows the page through CORS. Prints "ok" or what went wrong; "skip" without JSPI.
//   node run_fetch.js <loader.js> <fetch.wasm> <fetch.expect>
// Our own code.
const { programPage, verdict } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const seen = [];
  const other = async (page) => {
    await page.route("https://okay.test/**", (route) =>
      route.fulfill({ status: 200, contentType: "text/plain", body: "from another origin",
                      headers: { "Access-Control-Allow-Origin": "*", "Cross-Origin-Resource-Policy": "cross-origin" } }));
  };
  const api = {
    "/api/hello": ["text/plain", "hello from the page's server"],
    "/api/echo": (request) => {
      seen.push(request.method());
      const body = request.method() + " " + request.headers()["x-okay"] + " " + request.postDataBuffer().toString("utf8");
      return ["text/plain; charset=utf-8", body, 201, { "X-Echo": "back", "Access-Control-Expose-Headers": "X-Echo" }];
    },
  };
  const { browser, page } = await programPage(loader, wasm, "", other, api);
  const got = await page.evaluate(async () => {
    if (typeof WebAssembly.Suspending !== "function" && !window.okayNoJspi) return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", { output: (fd, bytes) => { out += new TextDecoder().decode(bytes); } });
    const code = await prog.run();
    return { code, out };
  });
  await browser.close();
  verdict("fetch", got, expect, () => [seen.join(",") !== "POST" && "the server saw " + JSON.stringify(seen)]);
}

main().catch((err) => {
  console.log("FAIL wasm fetch: " + err.message);
  process.exit(1);
});
