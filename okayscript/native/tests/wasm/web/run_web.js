// The okay.web test (run_wasm.sh runs it): counter.wasm on a page in the pre-installed headless Chromium. main must
// print what counter.expect says and call web.Run (run() gives null); then the test clicks the button three times and
// types a name, and checks the page: the count and its class, the heading, the timer's and the frame call's marks,
// the title, the page's storage and the console line. Prints "ok" or what went wrong.
//   node run_web.js <loader.js> <counter.wasm> <counter.expect>
// Our own code.
const fs = require("fs");
const { chromium } = require("playwright");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const origin = "http://okay-wasm.test";
  const consoleLines = [];
  page.on("console", (msg) => consoleLines.push(msg.text()));
  await page.route(origin + "/**", (route) => {
    const p = new URL(route.request().url()).pathname;
    if (p === "/index.html") return route.fulfill({ contentType: "text/html", body: "<!doctype html><title>t</title><body></body>" });
    if (p === "/okay_loader.js") return route.fulfill({ contentType: "text/javascript", body: fs.readFileSync(loader) });
    if (p === "/prog.wasm") return route.fulfill({ contentType: "application/wasm", body: fs.readFileSync(wasm) });
    return route.fulfill({ status: 404, body: "" });
  });
  await page.goto(origin + "/index.html");
  const started = await page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", { output: (fd, bytes) => { out += new TextDecoder().decode(bytes); } });
    const code = prog.run();
    window.okayOut = () => out;
    return { code, out };
  });
  const problems = [];
  const want = fs.readFileSync(expect, "utf8");
  if (started.code !== null) problems.push("run() gave " + started.code + ", not null (web.Run keeps it running)");
  if (started.out !== want) problems.push("main printed:\n" + started.out);
  for (let i = 0; i < 3; i++) await page.click("#count");
  await page.fill("#name", "Ada");
  await page.waitForFunction(() => document.body.dataset.timer === "fired" && document.body.dataset.frames === "yes",
                             null, { timeout: 5000 }).catch(() => problems.push("the timer or the frame call did not run"));
  const seen = await page.evaluate(() => ({
    count: document.getElementById("count").textContent,
    odd: document.getElementById("count").classList.contains("odd"),
    heading: document.getElementById("heading").textContent,
    title: document.title,
    stored: localStorage.getItem("clicks"),
    out: window.okayOut(),
  }));
  const check = (what, got, wantValue) => { if (got !== wantValue) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(wantValue)); };
  check("count", seen.count, "3");
  check("odd class", seen.odd, true);
  check("heading", seen.heading, "Hello, Ada");
  check("title", seen.title, "Counter");
  check("storage", seen.stored, "3");
  check("output after main", seen.out, want);
  check("console", consoleLines.includes("counter ready"), true);
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm web/counter: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
