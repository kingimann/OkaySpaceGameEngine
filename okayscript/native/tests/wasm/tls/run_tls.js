// The TLS test (run_wasm.sh runs it): tls.wasm on a page in the pre-installed headless Chromium. Its sockets go through
// the loader's `options.net` to real TCP sockets of this Node process (as in ../net/run_net.js), and its TLS handshake
// to `startTls` (Deno.startTls's shape), done here by Node's TLS client with a test certificate authority made for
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
const { programPage } = require("../browser_page.js");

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

function upper(socket) {  // each line back in capitals
  let text = "";
  socket.on("data", (d) => {
    text += d.toString();
    let nl;
    while ((nl = text.indexOf("\n")) >= 0) {
      socket.write(text.slice(0, nl + 1).toUpperCase());
      text = text.slice(nl + 1);
    }
  });
  socket.on("error", () => {});
}

const listen = (server) => new Promise((done) => server.listen(0, "127.0.0.1", () => done(server.address().port)));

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
  const tlsServer = tls.createServer({ cert: pki.cert, key: pki.key }, (s) => { open.push(s); upper(s); });
  const tlsPort = await listen(tlsServer);
  const startServer = net.createServer((plain) => {
    open.push(plain);
    plain.once("data", () => {  // the first line, then "S" and TLS on the same socket
      plain.write("S", () => {
        const secure = new tls.TLSSocket(plain, { isServer: true, cert: pki.cert, key: pki.key });
        open.push(secure);
        upper(secure);
      });
    });
    plain.on("error", () => {});
  });
  const startPort = await listen(startServer);

  // the page's sockets: Node sockets by number, each keeping what arrived until the page reads it
  const sockets = new Map();
  let next = 1;
  const keep = (socket) => {
    const s = { socket, chunks: [], ended: false, error: null, wake: null };
    const poke = () => { if (s.wake) { const w = s.wake; s.wake = null; w(); } };
    socket.on("data", (d) => { s.chunks.push(d); poke(); });
    socket.on("end", () => { s.ended = true; poke(); });
    socket.on("error", (e) => { s.error = e; poke(); });
    s.poke = poke;
    return s;
  };
  const { browser, page } = await programPage(loader, wasm, "", (p) => {
    p.exposeFunction("tcpConnect", async (host, port) => {
      const socket = net.connect({ host, port });
      await new Promise((done, failed) => { socket.once("connect", done); socket.once("error", failed); });
      const id = next++;
      sockets.set(id, keep(socket));
      open.push(socket);
      return id;
    });
    p.exposeFunction("tcpRead", async (id, max) => {
      const s = sockets.get(id);
      while (s.chunks.length === 0 && !s.ended && !s.error) await new Promise((w) => { s.wake = w; });
      if (s.chunks.length === 0) return null;
      let d = s.chunks.shift();
      if (d.length > max) { s.chunks.unshift(d.subarray(max)); d = d.subarray(0, max); }
      return Array.from(d);
    });
    p.exposeFunction("tcpWrite", (id, bytes) => new Promise((done) => sockets.get(id).socket.write(Buffer.from(bytes), () => done(bytes.length))));
    p.exposeFunction("tcpClose", (id) => { const s = sockets.get(id); if (s) s.socket.destroy(); sockets.delete(id); });
    // Deno.startTls's work: the same connection (number), now TLS to `hostname`, verified with the test CA
    p.exposeFunction("tcpStartTls", async (id, hostname) => {
      const old = sockets.get(id);
      old.socket.removeAllListeners("data");
      const secure = tls.connect({ socket: old.socket, servername: hostname, ca: pki.ca });
      await new Promise((done, failed) => { secure.once("secureConnect", done); secure.once("error", failed); });
      sockets.set(id, keep(secure));
      open.push(secure);
      return id;
    });
  });
  const got = await page.evaluate(async ({ tlsPort, startPort }) => {
    if (typeof WebAssembly.Suspending !== "function") return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    const conn = (id) => ({
      async read(buffer) {
        const bytes = await window.tcpRead(id, buffer.length);
        if (bytes === null) return null;
        buffer.set(bytes);
        return bytes.length;
      },
      write: (bytes) => window.tcpWrite(id, Array.from(bytes)),
      closeWrite() {},
      close: () => { window.tcpClose(id); },
      id,
      localAddr: { hostname: "127.0.0.1", port: 0 },
      remoteAddr: { hostname: "127.0.0.1", port: 0 },
    });
    const provider = {
      connect: ({ hostname, port }) => window.tcpConnect(hostname, port).then(conn),
      resolveDns: async (name, kind) => (kind === "A" && (name === "localhost" || name === "wrong.test") ? ["127.0.0.1"] : []),
      startTls: (c, { hostname }) => window.tcpStartTls(c.id, hostname).then(conn),
      listen() { throw new Error("no listening here"); },
    };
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
  for (const s of open) s.destroy();
  tlsServer.close();
  startServer.close();
  if (got === null) {
    console.log("skip: this browser has no JSPI");
    return;
  }
  const problems = [];
  if (got.code !== 0) problems.push("exit code " + got.code);
  if (got.out !== fs.readFileSync(expect, "utf8")) problems.push("printed:\n" + got.out);
  if (problems.length) {
    console.log("FAIL wasm tls: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.log("FAIL wasm tls: " + err.message);
  process.exit(1);
});
