// The source map of a module (W13; run_wasm.sh runs it): a program built with `--target wasm32 --source-map`. The map
// is read here as Source Map revision 3 says (version 3, sources, sourcesContent, mappings in base64 VLQ) and checked:
// one generated line; offsets rising and inside the module's code section (found by reading the module's sections);
// every source and line real; the program's own lines `want` (texts found in its source) each mapped. Then the module is
// loaded in the pre-installed headless Chromium with the DevTools protocol on, and the browser must report the map's
// URL from the module's sourceMappingURL section (Debugger.scriptParsed). Prints "ok" or what went wrong.
//   node run_sourcemap.js <loader.js> <prog.wasm> <program file name> <text of a line>...
// Our own code, written from Source Map revision 3, the WebAssembly Core Specification (5.5: sections) and the
// Chrome DevTools Protocol's Debugger domain.
const fs = require("fs");
const { openPage } = require("../browser_page.js");

// a base64 digit's value (RFC 4648 table 1: A-Z, a-z, 0-9, + and /), -1 for another character
function digit(ch) {
  const c = ch.charCodeAt(0);
  if (c >= 65 && c <= 90) return c - 65;
  if (c >= 97 && c <= 122) return c - 71;
  if (c >= 48 && c <= 57) return c + 4;
  return ch === "+" ? 62 : ch === "/" ? 63 : -1;
}

function decodeSegment(text) {  // the numbers of one segment
  const out = [];
  let value = 0, shift = 0;
  for (const ch of text) {
    const d = digit(ch);
    if (d < 0) throw new Error("not base64: " + ch);
    value += (d & 31) * 2 ** shift;
    if (d & 32) {
      shift += 5;
    } else {
      out.push(value % 2 === 1 ? -(value - 1) / 2 : value / 2);
      value = 0;
      shift = 0;
    }
  }
  return out;
}

function codeSection(bytes) {  // [start, end) of the code section's contents
  let at = 8;
  const uleb = () => { let v = 0, s = 0, b; do { b = bytes[at++]; v += (b & 127) * 2 ** s; s += 7; } while (b & 128); return v; };
  while (at < bytes.length) {
    const id = bytes[at++];
    const size = uleb();
    if (id === 10) return [at, at + size];
    at += size;
  }
  return [0, 0];
}

async function main() {
  const [loader, wasm, programName, ...want] = process.argv.slice(2);
  const problems = [];
  const map = JSON.parse(fs.readFileSync(wasm + ".map", "utf8"));
  const bytes = fs.readFileSync(wasm);
  const [codeStart, codeEnd] = codeSection(bytes);
  if (map.version !== 3) problems.push("version " + map.version);
  if (map.sources.length !== map.sourcesContent.length) problems.push("sources and sourcesContent differ in length");
  if (map.mappings.includes(";")) problems.push("more than one generated line");
  const lines = map.sourcesContent.map((t) => (t === null ? null : t.split("\n")));
  const mapped = map.sources.map(() => new Set());
  let offset = 0, source = 0, line = 0, col = 0, last = -1, count = 0;
  for (const seg of map.mappings.split(",")) {
    const n = decodeSegment(seg);
    if (n.length !== 4) { problems.push("a segment of " + n.length + " numbers"); break; }
    offset += n[0]; source += n[1]; line += n[2]; col += n[3];
    count++;
    if (offset <= last) problems.push("offsets not rising at " + offset);
    if (offset < codeStart || offset >= codeEnd) problems.push("offset " + offset + " outside the code section");
    if (source < 0 || source >= map.sources.length) { problems.push("source " + source); break; }
    if (lines[source] && (line < 0 || line >= lines[source].length)) problems.push("line " + (line + 1) + " of " + map.sources[source]);
    mapped[source].add(line);
    last = offset;
  }
  const prog = map.sources.findIndex((s) => s.endsWith(programName));
  if (prog < 0) problems.push("the program is not among the sources: " + map.sources.join(", "));
  else {
    for (const text of want) {
      const at = lines[prog].findIndex((l) => l.includes(text));
      if (at < 0 || !mapped[prog].has(at)) problems.push("the line \"" + text + "\" (" + (at + 1) + ") is not mapped");
    }
  }
  if (!map.sources.some((s) => s.startsWith("okay/"))) problems.push("no standard library source");
  // the browser reads the module's sourceMappingURL section
  const { browser, page } = await openPage({
    "/index.html": ["text/html", "<!doctype html><title>t</title>"],
    "/okay_loader.js": ["text/javascript", fs.readFileSync(loader)],
    "/prog.wasm": ["application/wasm", bytes],
  });
  const cdp = await page.context().newCDPSession(page);
  const parsed = [];
  cdp.on("Debugger.scriptParsed", (e) => { if (e.scriptLanguage === "WebAssembly") parsed.push(e.sourceMapURL); });
  await cdp.send("Debugger.enable");
  await page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    await loadOkayScript("/prog.wasm", { output: () => {} });
  });
  await new Promise((d) => setTimeout(d, 500));
  if (!parsed.includes("prog.wasm.map")) problems.push("the browser reported " + JSON.stringify(parsed));
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm sourcemap: " + problems.slice(0, 10).join("; "));
    process.exit(1);
  }
  console.log("ok (" + count + " segments, " + map.sources.length + " sources)");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
