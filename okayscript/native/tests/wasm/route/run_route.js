// The client-side routing test (W12, run_wasm.sh runs it): client.wasm (okay.web.route) in the pre-installed headless
// Chromium on a page with links marked data-okay-link and a button that calls route.Go. Each move must change the
// address with no new page load (a marker put on window before the program starts must still be there, and the
// server is asked for no other page), show the matching view, and the Back and Forward buttons (history.back and
// forward: popstate) must bring the earlier views back. Prints "ok" or what went wrong.
//   node run_route.js <loader.js> <client.wasm> <client.expect>
// Our own code, written from the WHATWG HTML Living Standard (session history, following hyperlinks).
const { programPage, startAndCheck } = require("../browser_page.js");

const BODY = '<nav><a id="note" href="/notes/7" data-okay-link>seven</a> <a id="spaced" href="/notes/a%20b" data-okay-link>a b</a> ' +
  '<a id="file" href="/files/x/y.txt" data-okay-link>file</a> <a id="lost" href="/nowhere" data-okay-link><b id="inner">lost</b></a> ' +
  '<a id="plain" href="/notes/9">plain</a></nav><div id="view"></div><button id="go">go</button>';

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const { browser, page } = await programPage(loader, wasm, BODY);
  const loads = [];
  page.on("request", (q) => { if (q.resourceType() === "document") loads.push(new URL(q.url()).pathname); });  // from now on
  await page.evaluate(() => { window.okayMarker = "kept"; });
  const problems = await startAndCheck(page, expect);
  const check = (what, got, want) => {
    if (JSON.stringify(got) !== JSON.stringify(want)) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want));
  };
  const state = () => page.evaluate(() => ({ path: location.pathname, view: document.getElementById("view").textContent,
                                             marker: window.okayMarker || null, length: history.length }));
  // a move through history (back or forward) and its popstate, which the program handles first
  const travel = (way) => page.evaluate((w) => new Promise((done) => {
    addEventListener("popstate", () => setTimeout(done, 0), { once: true });
    history[w]();
  }), way);
  const steps = [];
  const step = async (name) => { const s = await state(); steps.push(name + " " + s.path + " " + s.view + " " + s.marker); };
  await step("start");
  await page.click("#note");
  await step("link");
  await page.click("#go");
  await step("go");
  await travel("back");
  await step("back");
  await travel("back");
  await step("back");
  await travel("forward");
  await step("forward");
  await page.click("#spaced");
  await step("link");
  await page.click("#file");
  await step("link");
  await page.click("#inner");
  await step("inner");
  await page.click("#note", { modifiers: ["Shift"] }).catch(() => {});
  await step("shift");
  check("steps", steps, [
    "start /index.html home kept",
    "link /notes/7 note [7] kept",
    "go /notes/42 note [42] kept",
    "back /notes/7 note [7] kept",
    "back /index.html home kept",
    "forward /notes/7 note [7] kept",
    "link /notes/a%20b note [a b] kept",
    "link /files/x/y.txt file [x/y.txt] kept",
    "inner /nowhere not found [/nowhere] kept",
    "shift /nowhere not found [/nowhere] kept",
  ]);
  const out = await page.evaluate(() => window.okayOut());
  check("printed", out.split("\n").slice(5), ["note [7]", "note [42]", "note [7]", "home", "note [7]", "note [a b]",
                                              "file [x/y.txt]", "not found [/nowhere]", ""]);
  check("no page loaded after the start", loads, []);
  // a link without data-okay-link is left to the browser: a real page load (the server answers 404, and the marker
  // is gone with the old page)
  await Promise.all([page.waitForNavigation(), page.click("#plain")]);
  check("plain link", await page.evaluate(() => [location.pathname, window.okayMarker || null]), ["/notes/9", null]);
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm route: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
