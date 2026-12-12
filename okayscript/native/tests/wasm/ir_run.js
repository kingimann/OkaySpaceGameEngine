// Runs the module ir_programs writes in the pre-installed headless Chromium and makes every call it lists, comparing
// each answer (64-bit numbers as BigInt). Prints "ok N" or the calls that went wrong.
//   node ir_run.js <ir.wasm> <ir.calls>
// Our own code.
const fs = require("fs");
const { chromium } = require("playwright");

async function main() {
  const [wasm, callsFile] = process.argv.slice(2);
  const calls = fs.readFileSync(callsFile, "utf8").trim().split("\n").map((l) => l.split(" "));
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const bytes = Array.from(fs.readFileSync(wasm));
  const bad = await page.evaluate(async ({ bytes, calls }) => {
    const { instance } = await WebAssembly.instantiate(new Uint8Array(bytes), {
      env: { syscall: () => { throw new Error("no system calls here"); } },
    });
    const out = [];
    for (const c of calls) {
      const [name, ...nums] = c;
      const want = BigInt(nums.pop());
      const got = instance.exports[name](...nums.map((x) => BigInt(x)));
      if (got !== want) out.push(c.join(" ") + ": got " + got);
    }
    return out;
  }, { bytes, calls });
  await browser.close();
  if (bad.length) {
    console.log("FAIL wasm ir_programs: " + bad.length + " of " + calls.length + " calls wrong");
    for (const b of bad.slice(0, 20)) console.log("  " + b);
    process.exit(1);
  }
  console.log("ok " + calls.length);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
