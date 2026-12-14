// The waiting-calls test (run_wasm.sh runs it): wait.wasm on a page in the pre-installed headless Chromium. main sleeps
// 200 ms, then reads standard input that the page gives later, as Promises (two lines, 50 ms apart, then the end).
// With JSPI (WebAssembly.Suspending and promising) the page must keep running while main waits: a 10 ms interval
// timer counts how often it ran. Then the export Nap (a sleep) is called plainly and through `waiting`. Prints "ok"
// or what went wrong; without JSPI it prints "skip".
//   node run_wait.js <loader.js> <wait.wasm> <wait.expect>
// Our own code.
const { programPage, verdict } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const { browser, page } = await programPage(loader, wasm);
  const got = await page.evaluate(async () => {
    if (typeof WebAssembly.Suspending !== "function" && !window.okayNoJspi) return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    const lines = ["first\n", "second\n"];
    const later = (value, ms) => new Promise((done) => setTimeout(() => done(value), ms));
    let ticks = 0;
    const timer = setInterval(() => ticks++, 10);
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", {
      output: (fd, bytes) => { out += new TextDecoder().decode(bytes); },
      stdin: () => later(lines.length ? new TextEncoder().encode(lines.shift()) : null, 50),
    });
    const code = await prog.run();
    clearInterval(timer);
    let plain;
    try {
      plain = prog.exports.Nap();
    } catch (err) {
      plain = "threw: " + err.message;
    }
    const waited = await prog.waiting.Nap();
    return { code, out, ticks, plain, waited };
  });
  await browser.close();
  verdict("wait", got, expect, (g) => [
    // 200 ms of sleep and 150 ms of input: a page that was blocked would have run the timer about never
    g.ticks < 10 && "the page ran its timer only " + g.ticks + " times while main waited",
    g.plain !== 7 && "the plain export Nap gave " + g.plain,
    g.waited !== 7 && "the waiting export Nap gave " + g.waited,
  ]);
}

main().catch((err) => {
  console.log("FAIL wasm wait: " + err.message);
  process.exit(1);
});
