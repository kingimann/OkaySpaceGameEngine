// The JavaScript interop test of the wasm32 target (run_wasm.sh runs it): numbers.wasm loaded in the pre-installed
// headless Chromium with JavaScript functions for its `extern "C"` declarations; main's output must be numbers.expect,
// then each `export "C"` function is called from JavaScript and its answer checked. Prints "ok" or what went wrong.
//   node run_interop.js <loader.js> <numbers.wasm> <numbers.expect>
// Our own code.
const fs = require("fs");
const path = require("path");
const { programPage } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const { browser, page } = await programPage(loader, wasm);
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
        js_fill: (into) => { into.set([1, 20, 300, 4000]); },  // a typed array over the program's memory
        js_mirror: (p, k) => ({ x: p.y * k, y: p.x * k }),  // an object in, an object back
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
    // slices of numbers: a plain array or a typed array in; a typed array gets the program's changes back
    check("SumInts", e.SumInts([1, 2, -3, 2147483647]), 2147483647n);
    check("SumInts Int32Array", e.SumInts(new Int32Array([5, 6])), 11n);
    check("SumInts empty", e.SumInts([]), 0n);
    const v = new Float64Array([1.5, -2, 4]);
    e.ScaleAll(v, 2);
    check("ScaleAll changed the array", Array.from(v).join(","), "3,-4,8");
    check("Checksum", e.Checksum(new TextEncoder().encode("héllo")), 104 + 195 + 169 + 108 + 108 + 111);
    check("Filled", e.Filled(), 4321);
    // structs: objects in C's layout both ways
    const box = { low: { x: 1, y: 2 }, high: { x: 4, y: 6 }, tags: [5, 7], open: true, id: 41n };
    check("Area", e.Area(box), 24);
    check("Area closed", e.Area({ ...box, open: false }), -12);
    check("Area missing fields are 0", e.Area({ high: { x: 2, y: 3 }, open: true }), 6);
    const grown = e.Grow(box, 0.5);
    check("Grow", JSON.stringify(grown, (k, v) => (typeof v === "bigint" ? v + "n" : v)),
          '{"low":{"x":1,"y":2},"high":{"x":4.5,"y":6.5},"tags":[5,70],"open":false,"id":"42n"}');
    check("Mirrored", e.Mirrored({ x: 3, y: 0.25 }), 0.5 * 100 + 6);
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
