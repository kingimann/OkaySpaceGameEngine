// The canvas test (W10; run_wasm.sh runs it): client.wasm (okay.web.canvas) in the pre-installed headless Chromium on a
// page with <canvas id="picture" width="40" height="20"> and <canvas id="stamp" width="2" height="2">. main must print
// client.expect; then the test reads the picture itself (getImageData) before the program's last step (SetSize), from a
// copy the page keeps, to check that the pixels the program read are the canvas's, and that the letter "W" drawn at the
// top left changed some pixels. Prints "ok" or what went wrong.
//   node run_canvas.js <loader.js> <client.wasm> <client.expect>
// Our own code, written from the WHATWG HTML Living Standard 4.12.5 (the 2D context, ImageData).
const fs = require("fs");
const { programPage } = require("../browser_page.js");

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const body = '<canvas id="picture" width="40" height="20"></canvas><canvas id="stamp" width="2" height="2"></canvas>';
  const { browser, page } = await programPage(loader, wasm, body);
  const got = await page.evaluate(async () => {
    const { loadOkayScript } = await import("/okay_loader.js");
    let out = "";
    // a copy of the picture before SetSize clears it: taken when the program prints "pixels of ..."
    let copy = null;
    const prog = await loadOkayScript("/prog.wasm", { output: (fd, bytes) => {
      const text = new TextDecoder().decode(bytes);
      if (text.startsWith("pixels of") && !copy) {
        const c = document.getElementById("picture");
        copy = Array.from(c.getContext("2d").getImageData(0, 0, c.width, c.height).data);
      }
      out += text;
    } });
    const code = await prog.run();
    return { code, out, copy };
  });
  const problems = [];
  if (got.code !== 0) problems.push("exit code " + got.code);
  if (got.out !== fs.readFileSync(expect, "utf8")) problems.push("printed:\n" + got.out);
  const at = (x, y) => (got.copy ? got.copy.slice((y * 40 + x) * 4, (y * 40 + x) * 4 + 4).join(" ") : "none");
  const want = { "15,5": "0 0 0 0", "25,5": "0 0 255 255", "12,15": "10 20 30 255", "13,15": "40 50 60 128",
                 "17,13": "1 2 3 255", "1,11": "255 255 255 255" };
  for (const [xy, w] of Object.entries(want)) {
    const [x, y] = xy.split(",").map(Number);
    if (at(x, y) !== w) problems.push("pixel " + xy + ": " + at(x, y) + ", want " + w);
  }
  // the letter: some pixel of the top left 10 x 10 (where only the red square, cleared in part, was) is now dark
  let dark = false;
  for (let y = 0; y < 10 && got.copy; y++) {
    for (let x = 0; x < 10; x++) if (got.copy[(y * 40 + x) * 4] < 128 && got.copy[(y * 40 + x) * 4 + 3] > 0) dark = true;
  }
  if (!dark) problems.push("FillText drew nothing");
  await browser.close();
  if (problems.length) {
    console.log("FAIL wasm canvas: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
