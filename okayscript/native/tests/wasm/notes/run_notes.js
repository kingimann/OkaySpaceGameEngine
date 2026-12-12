// The Notes application's front end in OkayScript (W12's exit check; run_wasm.sh runs it): the real back end
// (examples/okayscript_web/notes/server.okay, built for this machine) serves its page, made on the server, and the
// front end client.okay built for wasm32 (app.wasm and app.js in the site folder); the pre-installed headless Chromium
// opens it and uses it as a person would. Checked: taking the page over changes nothing the server drew; adding, ticking
// and deleting notes go through the JSON API and change only the notes they touch (a MutationObserver records every
// change; notes that stay are the same objects); the views /open, /done and /notes/:id are shown by links and Back with
// no page load; a write without the token and a blank title show the server's reason; a page loaded at /open starts on
// that view. Prints "ok" or what went wrong.
//   node run_notes.js <notes server program> <site folder>
// Our own code, written from the WHATWG DOM (MutationObserver) and HTML (session history) Living Standards.
const { spawn } = require("child_process");
const { chromium } = require("playwright");

const TOKEN = "notes-test-token";

// The server started on a free port; its address once it has printed it.
function startServer(program, site) {
  const server = spawn(program, [], { env: { ...process.env, NOTES_SITE: site, NOTES_PORT: "0", NOTES_TOKEN: TOKEN },
                                      stdio: ["ignore", "pipe", "inherit"] });
  return new Promise((resolve, reject) => {
    let out = "";
    server.stdout.on("data", (d) => {
      out += d;
      const m = /http:\/\/127\.0\.0\.1:\d+/.exec(out);
      if (m) resolve({ server, base: m[0] });
    });
    server.on("exit", (code) => reject(new Error("the server ended with " + code + ": " + out)));
  });
}

async function api(base, method, path, body) {
  const r = await fetch(base + path, { method, headers: { "Content-Type": "application/json", Authorization: "Bearer " + TOKEN },
                                       body: body === undefined ? undefined : JSON.stringify(body) });
  return r.status === 204 ? null : r.json();
}

// Put on every page before its scripts: once the page is parsed (the front end starts after, when its module has
// loaded), each note's element is remembered by its key and every change to the page is recorded.
function watch() {
  addEventListener("DOMContentLoaded", () => {
    window.okayItems = {};
    window.okayChanges = [];
    for (const li of document.querySelectorAll("#notes > li")) window.okayItems[li.dataset.okayKey] = li;
    new MutationObserver((records) => { window.okayChanges.push(...records); })
      .observe(document.body, { subtree: true, childList: true, attributes: true, characterData: true });
  });
}

// The changes recorded since the last call, sorted out: notes put into and taken out of the list, and every other
// change as "type attribute element note" (the element by id or tag, the note by its key, "-" outside notes).
function changes() {
  const list = document.getElementById("notes");
  const keysOf = (nodes) => Array.from(nodes).filter((n) => n.nodeType === 1).map((n) => n.dataset.okayKey);
  const into = [], out = [], other = [];
  for (const r of window.okayChanges) {
    if (r.target === list && r.type === "childList") {
      into.push(...keysOf(r.addedNodes));
      out.push(...keysOf(r.removedNodes));
    } else {
      const at = r.target.nodeType === 1 ? r.target : r.target.parentElement;
      const note = at.closest("[data-okay-key]");
      other.push(r.type + " " + (r.attributeName || "") + " " + (at.id || at.tagName.toLowerCase()) + " " +
                 (note ? note.dataset.okayKey : "-"));
    }
  }
  window.okayChanges = [];
  return { into: into.sort().join(","), out: out.sort().join(","), other };
}

// The page now: the path, the heading, the notes' keys in order, whether each note seen before is the same object
// (new ones are remembered from now on; one that left the list and came back is a new element), the status line and the marker put on window (gone after a page load).
function state() {
  const items = Array.from(document.querySelectorAll("#notes > li"));
  const same = items.every((li) => !window.okayItems[li.dataset.okayKey] || window.okayItems[li.dataset.okayKey] === li);
  window.okayItems = Object.fromEntries(items.map((li) => [li.dataset.okayKey, li]));
  return { path: location.pathname, view: document.getElementById("view").textContent,
           keys: items.map((li) => li.dataset.okayKey).join(","), same,
           done: items.map((li) => li.dataset.done).join(","), status: document.getElementById("status").textContent,
           marker: window.okayMarker || null };
}

async function main() {
  const [program, site] = process.argv.slice(2);
  const { server, base } = await startServer(program, site);
  const problems = [];
  const check = (what, got, want) => {
    if (JSON.stringify(got) !== JSON.stringify(want)) problems.push(what + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want));
  };
  const browser = await chromium.launch();
  try {
    await api(base, "POST", "/api/notes", { title: "milk", text: "two litres" });
    await api(base, "POST", "/api/notes", { title: "bread <b>&</b>", text: "" });
    await api(base, "POST", "/api/notes", { title: "eggs", text: "six" });
    await api(base, "PUT", "/api/notes/1", { title: "milk", text: "two litres", done: true });
    const page = await browser.newPage();
    const errors = [];
    page.on("pageerror", (e) => errors.push(String(e)));
    // (the browser logs each answer of 400 or more as "Failed to load resource": the refused writes below)
    page.on("console", (m) => { if (m.type() === "error" && !m.text().startsWith("Failed to load resource")) errors.push(m.text()); });
    const loads = [];
    page.on("request", (q) => { if (q.resourceType() === "document") loads.push(new URL(q.url()).pathname); });
    await page.addInitScript(watch);
    await page.goto(base + "/");
    await page.waitForSelector('#app[data-okay-hydrated="yes"]', { timeout: 30000 });
    await page.evaluate(() => { window.okayMarker = "kept"; });
    // the page as the server drew it, taken over without a change (but the mark on <main>)
    check("taking the page over", await page.evaluate(changes), { into: "", out: "", other: ["attributes data-okay-hydrated app -"] });
    let s = await page.evaluate(state);
    check("first view", [s.path, s.view, s.keys, s.done], ["/", "All notes", "1,2,3", "true,false,false"]);
    check("a title with markup in it, as text", await page.textContent('[data-okay-key="2"] h2'), "bread <b>&</b>");
    const step = async (name, wantChanges, wantState, waitFor) => {
      await page.waitForFunction(waitFor, null, { timeout: 30000 }).catch(() => problems.push(name + ": timed out"));
      check(name + ": changes", await page.evaluate(changes), wantChanges);
      const now = await page.evaluate(state);
      check(name + ": page", [now.path, now.view, now.keys, now.done, now.same, now.status, now.marker], wantState);
    };
    // a note added through the form: only its element comes into the list
    await page.fill("#token", TOKEN);
    await page.fill("#title", "tea");
    await page.fill("#text", "green");
    await page.click('button[type="submit"]');
    await step("add", { into: "4", out: "", other: [] },
               ["/", "All notes", "1,2,3,4", "true,false,false,false", true, "", "kept"],
               () => document.querySelectorAll("#notes > li").length === 4);
    check("the form emptied", await page.inputValue("#title"), "");
    // a note ticked: only its bound attribute changes
    await page.click('[data-okay-key="2"] .toggle');
    await step("tick", { into: "", out: "", other: ["attributes data-done li 2"] },
               ["/", "All notes", "1,2,3,4", "true,true,false,false", true, "", "kept"],
               () => document.querySelector('[data-okay-key="2"]').dataset.done === "true");
    // the Open view by its link: the done notes leave, no page is loaded
    await page.click('nav a[href="/open"]');
    await step("open", { into: "", out: "1,2", other: ["childList  view -"] },
               ["/open", "Open notes", "3,4", "false,false", true, "", "kept"],
               () => location.pathname === "/open" && document.querySelectorAll("#notes > li").length === 2);
    // one note by its title's link
    await page.click('[data-okay-key="3"] h2 a');
    await step("one", { into: "", out: "4", other: ["childList  view -"] },
               ["/notes/3", "Note 3", "3", "false", true, "", "kept"],
               () => location.pathname === "/notes/3");
    // Back: the Open view again (note 4 made again in the browser, note 3 the same element)
    await page.goBack();
    await step("back", { into: "4", out: "", other: ["childList  view -"] },
               ["/open", "Open notes", "3,4", "false,false", true, "", "kept"],
               () => location.pathname === "/open" && document.querySelectorAll("#notes > li").length === 2);
    check("a note made in the browser", await page.evaluate(() => document.querySelector('[data-okay-key="4"]').outerHTML),
          '<li class="note" data-okay-component="note" data-okay-key="4" data-done="false" data-okay-attr="data-done:done">' +
          '<input type="checkbox" class="toggle" data-id="4" aria-label="Done"><div><h2><a href="/notes/4" data-okay-link="" ' +
          'data-okay-field="title">tea</a></h2><p data-okay-field="text">green</p></div><button class="delete" type="button" ' +
          'data-id="4">Delete</button></li>');
    // a note deleted
    await page.click('[data-okay-key="4"] .delete');
    await step("delete", { into: "", out: "4", other: [] },
               ["/open", "Open notes", "3", "false", true, "", "kept"],
               () => document.querySelectorAll("#notes > li").length === 1);
    // writes the server refuses: its reason is shown, the notes stay
    await page.fill("#token", "");
    await page.fill("#title", "coffee");
    await page.click('button[type="submit"]');
    await step("no token", { into: "", out: "", other: ["childList  status -"] },
               ["/open", "Open notes", "3", "false", true, "a write needs the token (Authorization: Bearer ...)", "kept"],
               () => document.getElementById("status").textContent !== "");
    await page.fill("#token", TOKEN);
    await page.fill("#title", "   ");
    await page.click('button[type="submit"]');
    await step("blank title", { into: "", out: "", other: ["childList  status -"] },
               ["/open", "Open notes", "3", "false", true, "title: must not be empty or only spaces", "kept"],
               () => document.getElementById("status").textContent.startsWith("title"));
    // the Done view
    await page.click('nav a[href="/done"]');
    await step("done", { into: "1,2", out: "3", other: ["childList  view -"] },
               ["/done", "Done notes", "1,2", "true,true", true, "title: must not be empty or only spaces", "kept"],
               () => location.pathname === "/done");
    check("pages loaded", loads, ["/"]);
    // a page loaded at /open starts on that view, drawn by the server and taken over without a change
    await page.goto(base + "/open");
    await page.waitForSelector('#app[data-okay-hydrated="yes"]', { timeout: 30000 });
    check("loaded at /open: changes", await page.evaluate(changes), { into: "", out: "", other: ["attributes data-okay-hydrated app -"] });
    s = await page.evaluate(state);
    check("loaded at /open", [s.path, s.view, s.keys], ["/open", "Open notes", "3"]);
    const all = await api(base, "GET", "/api/notes");
    check("the server's notes", all.notes.map((n) => n.id + " " + n.title + " " + n.done),
          ["1 milk true", "2 bread <b>&</b> true", "3 eggs false"]);
    check("errors on the page", errors, []);
  } finally {
    await browser.close();
    server.kill();
  }
  if (problems.length) {
    console.log("FAIL wasm notes: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
