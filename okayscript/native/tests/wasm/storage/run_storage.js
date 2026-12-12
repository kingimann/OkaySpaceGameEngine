// The IndexedDB test (W10; run_wasm.sh runs it): client.wasm (okay.web.indexeddb) in the pre-installed headless
// Chromium. The first visit (/index.html) keeps, reads, lists, removes and clears values and must print client.expect;
// then the database is read with IndexedDB itself (its version, its two stores, the bytes kept under "b"); then a
// second page of the same origin (/again.html) runs the program again, which must find what the first visit kept
// (again.expect). Prints "ok" or what went wrong.
//   node run_storage.js <loader.js> <client.wasm> <client.expect> <again.expect>
// Our own code, written from the W3C Indexed Database API 3.0.
const fs = require("fs");
const { openPage, startProgram } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect, again] = process.argv.slice(2);
  const page0 = ["text/html", "<!doctype html><title>t</title>"];
  const { browser, page, origin } = await openPage({
    "/index.html": page0,
    "/again.html": page0,
    "/okay_loader.js": ["text/javascript", fs.readFileSync(loader)],
    "/prog.wasm": ["application/wasm", fs.readFileSync(wasm)],
  });
  const problems = [];
  const visit = async (name, want) => {
    const started = await startProgram(page);
    if (started.code !== null) problems.push(name + ": run() gave " + started.code + ", not null");
    await page.waitForFunction(() => window.okayOut().includes("done\n"), null, { timeout: 20000 })
      .catch(() => problems.push(name + ": the program did not finish"));
    const out = await page.evaluate(() => window.okayOut());
    if (out !== fs.readFileSync(want, "utf8")) problems.push(name + " printed:\n" + out);
  };
  await visit("first visit", expect);
  const seen = await page.evaluate(() => new Promise((done, fail) => {
    const q = indexedDB.open("okaytest");
    q.onerror = () => fail(q.error);
    q.onsuccess = () => {
      const db = q.result;
      const g = db.transaction("things").objectStore("things").get("b");
      g.onsuccess = () => {
        const v = g.result;
        done({ version: db.version, stores: Array.from(db.objectStoreNames).join(","),
               b: v instanceof Uint8Array ? Array.from(v).join(",") : String(v) });
        db.close();
      };
    };
  }));
  const want = { version: 2, stores: "other,things", b: "0,7,255" };
  if (JSON.stringify(seen) !== JSON.stringify(want)) problems.push("the database: " + JSON.stringify(seen));
  await page.goto(origin + "/again.html");
  await visit("second visit", again);
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm storage: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
