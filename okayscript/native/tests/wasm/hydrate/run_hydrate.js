// The hydration test (W12, run_wasm.sh runs it): the body page.okay made on the server with okay.html, opened in the
// pre-installed headless Chromium; every element is tagged from JavaScript first; then client.wasm (the same component
// module, built for wasm32) hydrates it. It must print what client.expect says, keep every element the server made (the
// same nodes, none added or removed, the labels' text as it was), mark the roots hydrated, and make the buttons count
// on from the server's numbers when clicked: each click changes the counter's state, and okay.web.hydrate's Patch must
// change only the elements bound to the count (the button's text and data-count), every other node staying the same
// object (a MutationObserver records every change). Prints "ok" or what went wrong.
//   node run_hydrate.js <loader.js> <client.wasm> <body.html> <client.expect>
// Our own code.
const fs = require("fs");
const { programPage, startAndCheck } = require("../browser_page.js");

async function main() {
  const [loader, wasm, bodyFile, expect] = process.argv.slice(2);
  const body = fs.readFileSync(bodyFile, "utf8");
  const { browser, page } = await programPage(loader, wasm, body);
  const before = await page.evaluate(() => {
    const all = Array.from(document.body.querySelectorAll("*"));
    all.forEach((n, i) => { n.okayTag = i; });
    return { count: all.length, labels: Array.from(document.querySelectorAll(".label")).map((n) => n.textContent) };
  });
  const problems = await startAndCheck(page, expect);
  const kept = await page.evaluate(() => {
    const all = Array.from(document.body.querySelectorAll("*"));
    return { count: all.length, tagged: all.every((n, i) => n.okayTag === i),
             hydrated: document.querySelectorAll('[data-okay-hydrated="yes"]').length,
             labels: Array.from(document.querySelectorAll(".label")).map((n) => n.textContent) };
  });
  const check = (what, got, wantValue) => {
    if (JSON.stringify(got) !== JSON.stringify(wantValue)) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(wantValue));
  };
  check("elements after hydration", kept.count, before.count);
  check("the same element nodes", kept.tagged, true);
  check("roots marked hydrated", kept.hydrated, 2);
  check("labels as the server wrote them", kept.labels, before.labels);
  check("first label", before.labels[0], "Apples </script> & <b>");
  // reactive state: every node (text nodes too) tagged, and every change to the page recorded while the buttons are
  // clicked; only the bound elements whose field changed may change (the button's text and its data-count)
  await page.evaluate(() => {
    const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_ALL);
    window.okayNodes = [];
    for (let n = walker.currentNode; n; n = walker.nextNode()) window.okayNodes.push(n);
    window.okayChanges = [];
    new MutationObserver((records) => {
      for (const r of records) {
        const at = r.target.nodeType === 1 ? r.target : r.target.parentElement;
        window.okayChanges.push(r.type + " " + (r.attributeName || "") + " " + at.className + " " +
                                at.closest("[data-okay-key]").getAttribute("data-okay-key"));
      }
    }).observe(document.body, { subtree: true, childList: true, attributes: true, characterData: true });
  });
  await page.click('[data-okay-key="a"] .count');
  await page.click('[data-okay-key="a"] .count');
  await page.click('[data-okay-key="b\\"q"] .count');
  const after = await page.evaluate(() => {
    const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_ALL);
    const now = [];
    for (let n = walker.currentNode; n; n = walker.nextNode()) now.push(n);
    const buttonText = new Set(Array.from(document.querySelectorAll(".count")).map((b) => b.firstChild));
    // the same objects, except the buttons' text nodes (textContent makes a new one)
    const same = now.length === window.okayNodes.length &&
      now.every((n, i) => n === window.okayNodes[i] || (buttonText.has(n) && window.okayNodes[i].nodeType === 3));
    return { same, changes: window.okayChanges, out: window.okayOut(),
             counts: Array.from(document.querySelectorAll(".count")).map((n) => n.textContent),
             dataCounts: Array.from(document.querySelectorAll(".count")).map((n) => n.getAttribute("data-count")) };
  });
  check("counts after clicks", after.counts, ["7", "1"]);
  check("data-count after clicks", after.dataCounts, ["7", "1"]);
  check("every other node the same object", after.same, true);
  check("what changed", after.changes, ["childList  count a", "attributes data-count count a",
                                        "childList  count a", "attributes data-count count a",
                                        "childList  count b\"q", "attributes data-count count b\"q"]);
  check("the handlers' lines", after.out.split("\n").slice(2), ["a: 6, 2 set", "a: 7, 2 set", "b\"q: 1, 2 set", ""]);
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm hydrate: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
