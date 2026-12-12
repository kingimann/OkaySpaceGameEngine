// The hydration test (W12, run_wasm.sh runs it): the body page.okay made on the server with okay.html, opened in the
// pre-installed headless Chromium; every element is tagged from JavaScript first; then client.wasm (the same component
// module, built for wasm32) hydrates it. It must print what client.expect says, keep every element the server made (the
// same nodes, none added or removed, the labels' text as it was), mark the roots hydrated, and make the buttons count
// on from the server's numbers when clicked. Prints "ok" or what went wrong.
//   node run_hydrate.js <loader.js> <client.wasm> <body.html> <client.expect>
// Our own code.
const fs = require("fs");
const { programPage } = require("../browser_page.js");

async function main() {
  const [loader, wasm, bodyFile, expect] = process.argv.slice(2);
  const body = fs.readFileSync(bodyFile, "utf8");
  const { browser, page } = await programPage(loader, wasm, body);
  const before = await page.evaluate(() => {
    const all = Array.from(document.body.querySelectorAll("*"));
    all.forEach((n, i) => { n.okayTag = i; });
    return { count: all.length, labels: Array.from(document.querySelectorAll(".label")).map((n) => n.textContent) };
  });
  const started = await page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", { output: (fd, bytes) => { out += new TextDecoder().decode(bytes); } });
    const code = prog.run();
    return { code, out };
  });
  const problems = [];
  const want = fs.readFileSync(expect, "utf8");
  if (started.code !== null) problems.push("run() gave " + started.code + ", not null (web.Run keeps it running)");
  if (started.out !== want) problems.push("the program printed:\n" + started.out);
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
  await page.click('[data-okay-key="a"] .count');
  await page.click('[data-okay-key="a"] .count');
  await page.click('[data-okay-key="b\\"q"] .count');
  const counts = await page.evaluate(() => Array.from(document.querySelectorAll(".count")).map((n) => n.textContent));
  check("counts after clicks", counts, ["7", "1"]);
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
