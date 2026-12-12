// The reference web application's test (examples/okayscript_web/todo, run by run_wasm.sh): todo.wasm with the example's
// own index.html in the pre-installed headless Chromium. Adds three items (Enter and the Add button), one of them HTML
// text that must stay text, marks one done, deletes one, uses the filters, reloads the page and checks the list came
// back from the page's storage. Prints "ok" or what went wrong.
//   node run_todo.js <todo.js> <todo.wasm> <index.html>
// Our own code.
const fs = require("fs");
const { chromium } = require("playwright");

async function main() {
  const [loader, wasm, html] = process.argv.slice(2);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const origin = "http://okay-wasm.test";
  const errors = [];
  page.on("pageerror", (err) => errors.push(err.message));
  await page.route(origin + "/**", (route) => {
    const p = new URL(route.request().url()).pathname;
    if (p === "/index.html") return route.fulfill({ contentType: "text/html", body: fs.readFileSync(html) });
    if (p === "/todo.js") return route.fulfill({ contentType: "text/javascript", body: fs.readFileSync(loader) });
    if (p === "/todo.wasm") return route.fulfill({ contentType: "application/wasm", body: fs.readFileSync(wasm) });
    return route.fulfill({ status: 404, body: "" });
  });
  const problems = [];
  const check = (what, got, want) => {
    if (JSON.stringify(got) !== JSON.stringify(want)) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want));
  };
  const items = () => page.evaluate(() => Array.from(document.querySelectorAll("#items li")).map((li) =>
    (li.classList.contains("done") ? "+" : "-") + li.querySelector("span").textContent));
  await page.goto(origin + "/index.html");
  await page.waitForSelector("#new");
  await page.fill("#new", "milk");
  await page.press("#new", "Enter");
  await page.fill("#new", "bread");
  await page.click("#add");
  await page.fill("#new", "<b>bold</b>");
  await page.press("#new", "Enter");
  await page.fill("#new", "   ");
  await page.press("#new", "Enter");  // only spaces: nothing added
  check("three added", await items(), ["-milk", "-bread", "-<b>bold</b>"]);
  check("HTML stays text", await page.evaluate(() => document.querySelectorAll("#items b").length), 0);
  check("field cleared", await page.inputValue("#new"), "");
  await page.click("#items li:nth-child(2) span");
  check("bread done", await items(), ["-milk", "+bread", "-<b>bold</b>"]);
  check("count", await page.textContent("#left"), "2 left");
  await page.click("#items li:nth-child(1) button.delete");
  check("milk deleted", await items(), ["+bread", "-<b>bold</b>"]);
  await page.click("#filters button[data-filter=active]");
  check("active only", await items(), ["-<b>bold</b>"]);
  await page.click("#filters button[data-filter=done]");
  check("done only", await items(), ["+bread"]);
  await page.reload();
  await page.waitForSelector("#new");
  check("kept: filter", await page.getAttribute("body", "data-filter"), "done");
  await page.click("#filters button[data-filter=all]");
  check("kept: items", await items(), ["+bread", "-<b>bold</b>"]);
  check("title", await page.title(), "To do");
  check("page errors", errors, []);
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm web/todo: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
