// The TLS test (run_wasm.sh runs it): tls.wasm on a page in the pre-installed headless Chromium. Its sockets go through
// the loader's `options.net` to real TCP sockets of this Node process (../tcp_bridge.js), and its TLS handshake to
// `startTls` (Deno.startTls's shape), done there by Node's TLS client with a test certificate authority made for
// this run with the openssl program (the TLS library's own tool, as okayscript/native/tests/tls/run_tls.sh does). The
// servers: a TLS echo server (lines back in capitals) and a STARTTLS-style one (answers "S" to a first line, then TLS on
// the same socket, as PostgreSQL's SSLRequest). Prints "ok", "skip" (no JSPI or no openssl) or what went wrong.
//   node run_tls.js <loader.js> <tls.wasm> <tls.expect>
// Our own code.
const fs = require("fs");
const os = require("os");
const path = require("path");
const net = require("net");
const tls = require("tls");
const { execFileSync } = require("child_process");
const { programPage, verdict } = require("../browser_page.js");
const { bridge, expose, listenOn, upperLines } = require("../tcp_bridge.js");

// A test CA and a certificate for localhost signed by it (EC P-256 keys), in a fresh folder.
function certificates() {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "okay-wasm-tls-"));
  const at = (name) => path.join(dir, name);
  fs.writeFileSync(at("san.cnf"), "subjectAltName = DNS:localhost\nextendedKeyUsage = serverAuth\n");
  const ssl = (...args) => execFileSync("openssl", args, { stdio: "ignore" });
  const curve = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes"];
  ssl("req", "-x509", ...curve, "-days", "1", "-subj", "/CN=OkayScript wasm test CA", "-keyout", at("ca.key"), "-out", at("ca.pem"));
  ssl("req", ...curve, "-subj", "/CN=localhost", "-keyout", at("server.key"), "-out", at("server.csr"));
  ssl("x509", "-req", "-in", at("server.csr"), "-CA", at("ca.pem"), "-CAkey", at("ca.key"), "-CAcreateserial", "-days", "1",
      "-extfile", at("san.cnf"), "-out", at("server.pem"));
  const out = { ca: fs.readFileSync(at("ca.pem")), cert: fs.readFileSync(at("server.pem")), key: fs.readFileSync(at("server.key")) };
  fs.rmSync(dir, { recursive: true, force: true });
  return out;
}

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  let pki;
  try {
    pki = certificates();
  } catch (err) {
    console.log("skip: the openssl program could not make the test certificates");
    return;
  }
  const open = [];
  const tlsServer = tls.createServer({ cert: pki.cert, key: pki.key }, (s) => { open.push(s); upperLines(s); });
  const tlsPort = await listenOn(tlsServer);
  const startServer = net.createServer((plain) => {
    open.push(plain);
    plain.once("data", () => {  // the first line, then "S" and TLS on the same socket
      plain.write("S", () => {
        const secure = new tls.TLSSocket(plain, { isServer: true, cert: pki.cert, key: pki.key });
        open.push(secure);
        upperLines(secure);
      });
    });
    plain.on("error", () => {});
  });
  const startPort = await listenOn(startServer);

  const b = bridge();
  const { browser, page } = await programPage(loader, wasm, "", (p) => expose(p, b, pki.ca));
  const got = await page.evaluate(async ({ tlsPort, startPort }) => {
    if (typeof WebAssembly.Suspending !== "function" && !window.okayNoJspi) return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    const provider = window.okayTcpProvider(async (name, kind) =>
      (kind === "A" && (name === "localhost" || name === "wrong.test") ? ["127.0.0.1"] : []));
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", {
      env: { TLS_PORT: String(tlsPort), STARTTLS_PORT: String(startPort) },
      net: provider,
      output: (fd, bytes) => { out += new TextDecoder().decode(bytes); },
    });
    const code = await prog.run();
    return { code, out };
  }, { tlsPort, startPort });
  await browser.close();
  b.closeAll();
  for (const s of open) s.destroy();
  tlsServer.close();
  startServer.close();
  verdict("tls", got, expect, () => []);
}

main().catch((err) => {
  console.log("FAIL wasm tls: " + err.message);
  process.exit(1);
});
