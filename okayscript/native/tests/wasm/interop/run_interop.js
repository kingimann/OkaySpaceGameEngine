// The JavaScript interop test of the wasm32 target (run_wasm.sh runs it): numbers.wasm loaded in the pre-installed
// headless Chromium with JavaScript functions for its `extern "C"` declarations; main's output must be numbers.expect,
// then each `export "C"` function is called from JavaScript and its answer checked. Prints "ok" or what went wrong.
//   node run_interop.js <loader.js> <numbers.wasm> <numbers.expect>
// Our own code.
const fs = require("fs");
const path = require("path");
const { chromium } = require("playwright");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const origin = "http://okay-wasm.test";
  await page.route(origin + "/**", (route) => {
    const p = new URL(route.request().url()).pathname;
    if (p === "/index.html") return route.fulfill({ contentType: "text/html", body: "<!doctype html><title>t</title>" });
    if (p === "/okay_loader.js") return route.fulfill({ contentType: "text/javascript", body: fs.readFileSync(loader) });
    if (p === "/prog.wasm") return route.fulfill({ contentType: "application/wasm", body: fs.readFileSync(wasm) });
    return route.fulfill({ status: 404, body: "" });
  });
  await page.goto(origin + "/index.html");
  const result = await page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    const notes = [];
    const prog = await loadOkayScript("/prog.wasm", {
      output: (fd, bytes) => { out += new TextDecoder().decode(bytes); },
      imports: {
        js_add: (a, b) => a + b,
        js_scale: (x) => x * 3,
        js_half: (x) => x / 2,
        js_big: (a, b) => a * b,  // BigInt in, BigInt out
        js_note: (n) => { notes.push(n); out += "note " + n + "\n"; },
        js_say: (text, times) => { out += "say " + text + " x" + times + "\n"; return text.length * times; },
      },
    });
    const code = prog.run();
    const checks = [];
    const check = (what, got, want) => checks.push(Object.is(got, want) ? null : what + ": got " + got + ", want " + want);
    const e = prog.exports;
    check("Add(2, 40)", e.Add(2, 40), 42);
    check("Add(-5, 3)", e.Add(-5, 3), -2);
    // a debug build checks overflow: the panic ends the call as an OkayExit with code 70, its message on stderr
    let code70 = null;
    try {
      e.Add(2147483647, 1);
    } catch (err) {
      code70 = err.code;
    }
    check("Add overflow panics", code70, 70);
    check("panic message", out.includes("panic: integer overflow"), true);
    check("Mix", e.Mix(10n, 0.5, 0.25, false, 4), 14.75);
    check("Mix negated", e.Mix(1n, 1.0, 1.0, true, 1), -4);
    check("Through", e.Through(1), 202);
    check("Big", e.Big(5n), 16n);
    check("Big negative", e.Big(-7000000000n), -20999999999n);
    check("Nothing", e.Nothing(), undefined);
    check("notes", notes.join(","), "42,7");
    check("FibOf(20)", e.FibOf(20), 6765);
    check("CountBytes", e.CountBytes("héllo"), 6n);
    check("CountBytes empty", e.CountBytes(""), 0n);
    check("Greeting", e.Greeting(), "Hello from OkayScript, é");
    check("SayTwice", e.SayTwice("echo"), 8);
    check("said", out.includes("say echo x2\n"), true);
    return { code, out, checks: checks.filter((c) => c) };
  });
  await browser.close();
  const want = fs.readFileSync(expect, "utf8");
  const problems = result.checks;
  if (result.code !== 0) problems.push("main's exit code " + result.code);
  if (!result.out.startsWith(want)) problems.push("main printed:\n" + result.out);
  if (problems.length) {
    console.log("FAIL wasm interop/" + path.basename(wasm) + ": " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
