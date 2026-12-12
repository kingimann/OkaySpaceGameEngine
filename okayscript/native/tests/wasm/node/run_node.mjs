// Modules built for a host without JSPI or shared memory (`--no-threads --no-jspi`, as Supabase's Edge Runtime needs),
// run in plain Node: no browser, no WebAssembly.Suspending at all (Node 22 has none), our loader as it is. The wait
// program (a sleep, standard input given later as Promises) and the crypto program (Web Crypto, compared byte for byte
// with linux-x64's libsodium and OpenSSL output) must print what their .expect files say and end with 0.
//   node run_node.mjs <loader.js> <folder with wait.wasm and crypto.wasm> <tests/wasm>
// Our own code.
import { readFileSync, copyFileSync } from "fs";
import { join } from "path";

const [loader, dir, tests] = process.argv.slice(2);
copyFileSync(loader, join(dir, "okay_loader.mjs"));  // an ES module by its name, for Node
const { loadOkayScript } = await import(join(dir, "okay_loader.mjs"));
const problems = [];
if (typeof WebAssembly.Suspending === "function") problems.push("this Node has JSPI: the test needs one without");
for (const name of ["wait", "crypto"]) {
  let out = "";
  const lines = ["first\n", "second\n"];
  const prog = await loadOkayScript(readFileSync(join(dir, name + ".wasm")), {
    output: (fd, bytes) => { out += new TextDecoder().decode(bytes); },
    stdin: () => new Promise((done) => setTimeout(() => done(lines.length ? new TextEncoder().encode(lines.shift()) : null), 20)),
  });
  const code = await prog.run();
  if (code !== 0) problems.push(name + ": exit code " + code);
  if (out !== readFileSync(join(tests, name, name + ".expect"), "utf8")) problems.push(name + " printed:\n" + out);
}
if (problems.length) {
  console.log("FAIL wasm node: " + problems.join("; "));
  process.exit(1);
}
console.log("ok");
