// Runs wasm32 programs in the pre-installed headless Chromium (through Playwright, the browser driver this container
// provides) with the loader `okayscript build --target wasm32` writes, and saves what each printed.
//   node browser_run.js <loader.js> <prog.wasm>...
// For each prog.wasm: prog.wasm.out gets its standard output and standard error together, in the order written,
// prog.wasm.stdout and prog.wasm.stderr each stream alone, and
// prog.wasm.code its exit code (or "error: <message>" when the module failed to load or trapped). A trap (an out of
// bounds access, unreachable) is written to the .out as "trap: <message>" and the code is 134.
// The pages come from a made-up origin served by the script itself (page.route), so nothing goes to the network.
// Our own code.
const fs = require("fs");
const path = require("path");
const { chromium } = require("playwright");

async function main() {
  const [loader, ...programs] = process.argv.slice(2);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const origin = "http://okay-wasm.test";
  await page.route(origin + "/**", (route) => {
    const url = new URL(route.request().url());
    if (url.pathname === "/" || url.pathname === "/index.html")
      return route.fulfill({ contentType: "text/html", body: "<!doctype html><title>wasm tests</title>" });
    if (url.pathname === "/okay_loader.js")
      return route.fulfill({ contentType: "text/javascript", body: fs.readFileSync(loader) });
    const file = decodeURIComponent(url.pathname.slice("/file/".length));
    if (url.pathname.startsWith("/file/") && fs.existsSync(file))
      return route.fulfill({ contentType: "application/wasm", body: fs.readFileSync(file) });
    return route.fulfill({ status: 404, body: "" });
  });
  await page.goto(origin + "/index.html");
  for (const prog of programs) {
    const abs = path.resolve(prog);
    const result = await page.evaluate(async (url) => {
      const { loadOkayScript } = await import("/okay_loader.js");
      const chunks = [];
      let code;
      try {
        const p = await loadOkayScript(url, { output: (fd, bytes) => chunks.push([fd, Array.from(bytes)]) });
        const t0 = performance.now();
        try {
          code = p.run();
        } catch (err) {
          const text = new TextEncoder().encode("trap: " + err.message + "\n");
          chunks.push([2, Array.from(text)]);
          code = 134;
        }
        return { code, chunks, ms: performance.now() - t0 };
      } catch (err) {
        return { code: "error: " + err.message, chunks, ms: 0 };
      }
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
