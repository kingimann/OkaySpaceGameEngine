// The front end's hot reload (W13; run_wasm.sh runs it): `okayscript serve <site> --app app.okay` builds app.okay for
// wasm32 into the empty site folder (with an index page) and the pre-installed headless Chromium opens it. Then: a .okay
// file in the same folder that the front end does not use changes, and the page must stay as it is (no reload); the
// module it imports (greeting.okay) changes, and the page must reload by itself and show the new text. Prints "ok" or
// what went wrong.
//   node run_hotreload.js <okayscript> <work folder>
// Our own code.
const { spawn } = require("child_process");
const fs = require("fs");
const path = require("path");
const { chromium } = require("playwright");
const { freePort } = require("../browser_page.js");

async function main() {
  const [okayscript, work] = process.argv.slice(2);
  const src = path.join(work, "src"), site = path.join(work, "site");
  fs.mkdirSync(src, { recursive: true });
  fs.mkdirSync(site, { recursive: true });
  for (const f of ["app.okay", "greeting.okay"]) fs.copyFileSync(path.join(__dirname, f), path.join(src, f));
  const port = await freePort();
  // its own process group, so that stopping it stops the server it runs
  const serve = spawn(okayscript, ["serve", site, "--port", String(port), "--app", path.join(src, "app.okay")],
                      { env: { ...process.env, TMPDIR: work }, stdio: ["ignore", "pipe", "pipe"], detached: true });
  let log = "";
  serve.stdout.on("data", (d) => { log += d; });
  serve.stderr.on("data", (d) => { log += d; });
  const problems = [];
  const browser = await chromium.launch();
  try {
    const until = Date.now() + 120000;
    while (!fs.existsSync(path.join(site, "app.wasm")) || !log.includes("front end")) {
      if (Date.now() > until) throw new Error("the front end was not built: " + log);
      await new Promise((d) => setTimeout(d, 200));
    }
    const page = await browser.newPage();
    const errors = [];
    page.on("pageerror", (e) => errors.push(String(e)));
    await page.goto("http://127.0.0.1:" + port + "/");
    const greeting = () => page.evaluate(() => (document.getElementById("greeting") || {}).textContent || null);
    await page.waitForFunction(() => document.getElementById("greeting"), null, { timeout: 30000 })
      .catch(() => problems.push("the page did not show the greeting: " + log));
    if ((await greeting()) !== "hello 1") problems.push("first greeting: " + (await greeting()));
    await page.evaluate(() => { window.okayMarker = "kept"; });
    // a file the front end does not use: no build, no reload
    fs.writeFileSync(path.join(src, "unused.okay"), "module unused\n");
    await new Promise((d) => setTimeout(d, 2500));
    if ((await page.evaluate(() => window.okayMarker || null)) !== "kept") problems.push("an unused file reloaded the page");
    // the module it imports: built again, and the page reloads with the new text
    const changed = fs.readFileSync(path.join(src, "greeting.okay"), "utf8").replace("hello 1", "hello 2");
    fs.writeFileSync(path.join(src, "greeting.tmp"), changed);  // whole at once: a half-written file does not build
    fs.renameSync(path.join(src, "greeting.tmp"), path.join(src, "greeting.okay"));
    await page.waitForFunction(() => !window.okayMarker && document.getElementById("greeting") &&
                                     document.getElementById("greeting").textContent === "hello 2", null, { timeout: 60000 })
      .catch(() => problems.push("the page did not reload with the new greeting: " + log));
    if (errors.length) problems.push("errors on the page: " + errors.join("; "));
    // the page may reload before the server's line is written: wait for it a little
    for (let i = 0; i < 50 && !log.includes("built again (build 2)"); i++) await new Promise((d) => setTimeout(d, 200));
    if (!log.includes("built again (build 2)")) problems.push("the server did not say it built again: " + log);
  } finally {
    await browser.close();
    try { process.kill(-serve.pid, "SIGTERM"); } catch (err) { /* ended */ }
  }
  if (problems.length) {
    console.log("FAIL wasm hotreload: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
