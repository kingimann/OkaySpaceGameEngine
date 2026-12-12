// The socket test (run_wasm.sh runs it): tcp.wasm on a page in the pre-installed headless Chromium, its socket calls
// answered by the loader through `options.net`, a provider shaped like Deno's API whose sockets are real TCP sockets
// of this Node process (../tcp_bridge.js). The test runs an echo server (each line back in capitals), gives main a
// port nobody listens on, answers name lookups (echo.test), and connects to main's own server once it says
// "listening". Then it calls the exported Ask through `waiting` (a Promise). Prints "ok" or what went wrong; "skip"
// without JSPI.
//   node run_net.js <loader.js> <tcp.wasm> <tcp.expect>
// Our own code.
const net = require("net");
const { programPage, verdict } = require("../browser_page.js");
const { bridge, expose, listenOn, upperLines } = require("../tcp_bridge.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const echoed = [];
  const echo = net.createServer((c) => {
    echoed.push(c);
    upperLines(c);
  });
  const echoPort = await listenOn(echo);
  const closed = net.createServer();
  const closedPort = await listenOn(closed);
  await new Promise((done) => closed.close(done));  // a port nobody listens on now
  const spare = net.createServer();
  const servePort = await listenOn(spare);
  await new Promise((done) => spare.close(done));

  const b = bridge();
  let served = null;
  const { browser, page } = await programPage(loader, wasm, "", async (p) => {
    await expose(p, b);
    // main's server is up: connect to it, say a line, keep its answer
    await p.exposeFunction("tcpListening", () => {
      const c = net.connect({ host: "127.0.0.1", port: servePort }, () => c.write("from the test\n"));
      let got = "";
      c.on("data", (d) => { got += d.toString(); });
      c.on("close", () => { served = got; });
      c.on("error", (e) => { served = "error " + e.message; });
    });
  });
  const got = await page.evaluate(async ({ echoPort, closedPort, servePort }) => {
    if (typeof WebAssembly.Suspending !== "function" && !window.okayNoJspi) return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    // Deno.resolveDns's shape: the addresses of a record kind, or a NotFound error
    const provider = window.okayTcpProvider(async (name, kind) => {
      if (name === "echo.test") return kind === "A" ? ["127.0.0.1"] : ["::1"];
      const e = new Error("no such name");
      e.name = "NotFound";
      throw e;
    });
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", {
      env: { ECHO_PORT: String(echoPort), CLOSED_PORT: String(closedPort), SERVE_PORT: String(servePort) },
      net: provider,
      output: (fd, bytes) => {
        const text = new TextDecoder().decode(bytes);
        out += text;
        if (text.includes("listening")) window.tcpListening();
      },
    });
    const code = await prog.run();
    const asked = await prog.waiting.Ask(echoPort);
    return { code, out, asked };
  }, { echoPort, closedPort, servePort });
  await browser.close();
  b.closeAll();
  for (const c of echoed) c.destroy();
  echo.close();
  verdict("net", got, expect, (g) => [
    served !== "you said from the test\n" && "main's server answered " + JSON.stringify(served),
    g.asked !== "FROM AN EXPORT".length && "Ask gave " + g.asked,
  ]);
}

main().catch((err) => {
  console.log("FAIL wasm net: " + err.message);
  process.exit(1);
});
