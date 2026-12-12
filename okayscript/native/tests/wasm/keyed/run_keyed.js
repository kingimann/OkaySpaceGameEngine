// The keyed list test (W12, run_wasm.sh runs it): the body page.okay made on the server with okay.html (a list marked
// with Page.KeyedList, five items marked with Page.Mark), opened in the pre-installed headless Chromium; client.wasm
// takes the list over with okay.web.hydrate's Keyed, then each click on #step gives the list a new order and content.
// A MutationObserver records every change to the page. Taking the list over must change nothing; each step must add,
// remove and move only the items whose keys came, went or moved (a moved item is the same node, taken out and put back),
// set only the bound elements of an item whose fields changed, and every item that stays must be the same object. The
// items the browser makes must be what the server would have written for them. Prints "ok" or what went wrong.
//   node run_keyed.js <loader.js> <client.wasm> <body.html> <client.expect>
// Our own code, written from the WHATWG DOM Living Standard (MutationObserver, MutationRecord, insertBefore).
const fs = require("fs");
const { programPage, startAndCheck } = require("../browser_page.js");

// What each step must give: the keys in order, the printed line, the keys of the items put into the list and taken
// out of it (a moved item in both), and the changes inside items ("what class key").
const STEPS = [
  { keys: "acdbe", line: "step 1: added 0, removed 0, moved 1, set 0, now 5", into: "b", out: "b", inside: [] },
  { keys: "fadbe", line: "step 2: added 1, removed 1, moved 0, set 3, now 5", into: "f", out: "c",
    inside: ["childList  label d", "childList  count d", "attributes data-count item d"] },
  { keys: "ebdaf", line: "step 3: added 0, removed 0, moved 4, set 0, now 5", into: "abde", out: "abde", inside: [] },
  { keys: "gebdafh", line: "step 4: added 2, removed 0, moved 0, set 0, now 7", into: "gh", out: "", inside: [] },
  { keys: "", line: "step 5: added 0, removed 7, moved 0, set 0, now 0", into: "", out: "abdefgh", inside: [] },
  { keys: "xy", line: "step 6: added 2, removed 0, moved 0, set 0, now 2", into: "xy", out: "", inside: [] },
];

async function main() {
  const [loader, wasm, bodyFile, expect] = process.argv.slice(2);
  const body = fs.readFileSync(bodyFile, "utf8");
  const { browser, page } = await programPage(loader, wasm, body);
  // every item tagged by its key, and every change recorded from before the program starts
  await page.evaluate(() => {
    window.okayItems = {};
    for (const li of document.querySelectorAll("ul > li")) window.okayItems[li.dataset.okayKey] = li;
    window.okayChanges = [];
    new MutationObserver((records) => { window.okayChanges.push(...records); })
      .observe(document.body, { subtree: true, childList: true, attributes: true, characterData: true });
  });
  const problems = await startAndCheck(page, expect);
  const check = (what, got, want) => {
    if (JSON.stringify(got) !== JSON.stringify(want)) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want));
  };
  // the changes so far, sorted out (and forgotten): items put into and taken out of the list, and the rest
  const changes = () => page.evaluate(() => {
    const list = document.querySelector("ul");
    const keysOf = (nodes) => Array.from(nodes).filter((n) => n.nodeType === 1).map((n) => n.dataset.okayKey);
    const into = [], out = [], inside = [];
    for (const r of window.okayChanges) {
      if (r.target === list && r.type === "childList") {
        into.push(...keysOf(r.addedNodes));
        out.push(...keysOf(r.removedNodes));
      } else {
        const at = r.target.nodeType === 1 ? r.target : r.target.parentElement;
        const item = at.closest("[data-okay-key]");
        inside.push(r.type + " " + (r.attributeName || "") + " " + at.className + " " + (item ? item.dataset.okayKey : "-"));
      }
    }
    window.okayChanges = [];
    return { into: into.sort().join(""), out: out.sort().join(""), inside };
  });
  const hydration = await changes();
  check("changes while the list was taken over", hydration, { into: "", out: "", inside: [] });
  for (let i = 0; i < STEPS.length; i++) {
    const want = STEPS[i];
    await page.click("#step");
    const got = await changes();
    const now = await page.evaluate(() => {
      const items = Array.from(document.querySelectorAll("ul > li"));
      // an item that was on the page before must be the same object; a new one is remembered from now on
      const same = items.every((li) => !window.okayItems[li.dataset.okayKey] || window.okayItems[li.dataset.okayKey] === li);
      for (const li of items) window.okayItems[li.dataset.okayKey] = li;
      return { keys: items.map((li) => li.dataset.okayKey).join(""), same,
               html: Object.fromEntries(items.map((li) => [li.dataset.okayKey, li.outerHTML])) };
    });
    check("step " + (i + 1) + " keys", now.keys, want.keys);
    check("step " + (i + 1) + " the same items", now.same, true);
    check("step " + (i + 1) + " put in", got.into, want.into);
    check("step " + (i + 1) + " taken out", got.out, want.out);
    check("step " + (i + 1) + " inside items", got.inside, want.inside);
    if (i === 1) {
      check("an item made in the browser", now.html.f, '<li class="item" data-okay-component="item" data-okay-key="f" ' +
            'data-count="6" data-okay-attr="data-count:count"><span class="label" data-okay-field="label">Figs</span> ' +
            '<b class="count" data-okay-field="count">6</b></li>');
      check("an item patched", now.html.d, '<li class="item" data-okay-component="item" data-okay-key="d" ' +
            'data-count="7" data-okay-attr="data-count:count"><span class="label" data-okay-field="label">Dried dates</span> ' +
            '<b class="count" data-okay-field="count">7</b></li>');
      check("text kept as text", await page.evaluate(() => document.querySelector('[data-okay-key="a"] .label').textContent),
            "Apples & <pears>");
    }
    if (i === 3) check("a repeated key left out", await page.evaluate(() => document.querySelector('[data-okay-key="b"] .count').textContent), "2");
  }
  const out = await page.evaluate(() => window.okayOut());
  check("the steps' lines", out.split("\n").slice(1), STEPS.map((s) => s.line).concat([""]));
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm keyed: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
