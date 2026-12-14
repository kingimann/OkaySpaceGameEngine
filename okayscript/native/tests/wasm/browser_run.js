// Runs wasm32 programs in the pre-installed headless Chromium (through Playwright, the browser driver this container
// provides) with the loader `okayscript build --target wasm32` writes, and saves what each printed.
//   node browser_run.js <loader.js> <prog.wasm>...
// For each prog.wasm: prog.wasm.out gets its standard output and standard error together, in the order written,
// prog.wasm.stdout and prog.wasm.stderr each stream alone, prog.wasm.code its exit code (or "error: <message>" when the
// module failed to load), prog.wasm.ms the run's time. A trap (an out of bounds access, unreachable) is written to the
// standard error as "trap: <message>" and the code is 134. Programs with threads run in workers (the loader's
// runOkayScript), so every response carries the cross-origin isolation headers shared memory needs.
// The pages come from a made-up origin served by the script itself (page.route), so nothing goes to the network.
// Our own code.
const fs = require("fs");
const path = require("path");
const { chromium } = require("playwright");

const ISOLATED = { "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp" };

async function main() {
  const [loader, ...programs] = process.argv.slice(2);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const origin = "http://localhost:47913";  // localhost is a secure context, which cross-origin isolation needs
  await page.route(origin + "/**", (route) => {
    const url = new URL(route.request().url());
    const answer = (contentType, body, status = 200) => route.fulfill({ status, contentType, body, headers: ISOLATED });
    if (url.pathname === "/" || url.pathname === "/index.html") return answer("text/html", "<!doctype html><title>wasm tests</title>");
    if (url.pathname === "/okay_loader.js") return answer("text/javascript", fs.readFileSync(loader));
    const file = decodeURIComponent(url.pathname.slice("/file/".length));
    if (url.pathname.startsWith("/file/") && fs.existsSync(file)) return answer("application/wasm", fs.readFileSync(file));
    return answer("text/plain", "", 404);
  });
  await page.goto(origin + "/index.html");
  for (const prog of programs) {
    const abs = path.resolve(prog);
    const result = await page.evaluate(async (url) => {
      const { runOkayScript } = await import("/okay_loader.js");
      const chunks = [];
      const t0 = performance.now();
      let code;
      try {
        code = await runOkayScript(url, { output: (fd, bytes) => chunks.push([fd, Array.from(bytes)]) });
      } catch (err) {
        chunks.push([2, Array.from(new TextEncoder().encode("trap: " + err.message + "\n"))]);
        code = 134;
      }
      return { code, chunks, ms: performance.now() - t0 };
    }, origin + "/file/" + encodeURIComponent(abs));
    const pick = (want) => Buffer.from(result.chunks.filter((c) => want.includes(c[0])).flatMap((c) => c[1]));
    fs.writeFileSync(prog + ".out", pick([1, 2]));
    fs.writeFileSync(prog + ".stdout", pick([1]));
    fs.writeFileSync(prog + ".stderr", pick([2]));
    fs.writeFileSync(prog + ".code", String(result.code) + "\n");
    fs.writeFileSync(prog + ".ms", result.ms.toFixed(3) + "\n");
  }
  await browser.close();
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
