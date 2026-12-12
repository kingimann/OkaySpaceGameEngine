// The browser WebSocket test (W10; run_wasm.sh runs it): client.wasm (okay.web.websocket) in the pre-installed headless
// Chromium, with an echo server on the page's origin made by the Playwright driver's WebSocket routing (no network):
// a Text message comes back as "echo: " + it, a Binary one reversed, and "bye" makes the server close with code 4001
// and reason "bye back". The program prints each step; the test waits for "done" and compares the output with
// client.expect, and checks what the server got. Prints "ok" or what went wrong.
//   node run_socket.js <loader.js> <client.wasm> <client.expect>
// Our own code, written from the WHATWG WebSockets Living Standard and RFC 6455 (close codes).
const fs = require("fs");
const { programPage, startProgram } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const got = [];
  const { browser, page } = await programPage(loader, wasm, "", (p) => p.routeWebSocket("ws://localhost:47913/echo", (ws) => {
    ws.onMessage((message) => {
      got.push(typeof message === "string" ? "text " + message : "binary " + Array.from(message).join(","));
      if (message === "bye") ws.close({ code: 4001, reason: "bye back" });
      else if (typeof message === "string") ws.send("echo: " + message);
      else ws.send(Buffer.from(message).reverse());
    });
  }));
  const problems = [];
  const started = await startProgram(page);
  if (started.code !== null) problems.push("run() gave " + started.code + ", not null");
  await page.waitForFunction(() => window.okayOut().includes("done\n"), null, { timeout: 20000 })
    .catch(() => problems.push("the program did not finish"));
  const out = await page.evaluate(() => window.okayOut());
  if (out !== fs.readFileSync(expect, "utf8")) problems.push("printed:\n" + out);
  const want = ["text hello", "binary 0,1,2,255", "text héllo ✓", "text bye"];
  if (JSON.stringify(got) !== JSON.stringify(want)) problems.push("the server got " + JSON.stringify(got));
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm socket: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
