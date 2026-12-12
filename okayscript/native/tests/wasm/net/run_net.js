// The socket test (run_wasm.sh runs it): tcp.wasm on a page in the pre-installed headless Chromium, its socket calls
// answered by the loader through `options.net`, a provider shaped like Deno's API (Deno.connect, Deno.listen) whose
// sockets are real TCP sockets of this Node process (node:net), reached from the page through Playwright's
// exposeFunction. The test runs an echo server (each line back in capitals), gives main a port nobody listens on, and
// connects to main's own server once it says "listening", and answers name lookups (echo.test). Then it calls the exported Ask through `waiting` (a
// Promise). Prints "ok" or what went wrong; "skip" without JSPI.
//   node run_net.js <loader.js> <tcp.wasm> <tcp.expect>
// Our own code.
const fs = require("fs");
const net = require("net");
const { programPage } = require("../browser_page.js");

// Node's error codes as the names of Deno's errors (Deno.errors), which the loader turns into Linux error numbers.
const NAMES = { ECONNREFUSED: "ConnectionRefused", ECONNRESET: "ConnectionReset", EPIPE: "BrokenPipe",
                EADDRINUSE: "AddrInUse", ETIMEDOUT: "TimedOut" };

function listenOn(server) {
  return new Promise((done) => server.listen(0, "127.0.0.1", () => done(server.address().port)));
}

// The sockets the page uses, by number: each keeps what arrived until the page reads it.
function bridge() {
  const sockets = new Map();
  let next = 1;
  const keep = (socket) => {
    const id = next++;
    const s = { socket, chunks: [], ended: false, error: null, wake: null };
    const poke = () => { if (s.wake) { const w = s.wake; s.wake = null; w(); } };
    socket.on("data", (d) => { s.chunks.push(d); poke(); });
    socket.on("end", () => { s.ended = true; poke(); });
    socket.on("error", (e) => { s.error = e; poke(); });
    sockets.set(id, s);
    return id;
  };
  const fail = (e) => { throw new Error((NAMES[e.code] || "ConnectionReset") + ": " + e.message); };
  return {
    sockets,
    async connect(hostname, port) {
      const socket = net.connect({ host: hostname, port });
      await new Promise((done, failed) => { socket.once("connect", done); socket.once("error", failed); }).catch(fail);
      const id = keep(socket);
      return { id, local: socket.localPort, remote: socket.remotePort };
    },
    async read(id, max) {
      const s = sockets.get(id);
      while (s.chunks.length === 0 && !s.ended && !s.error) await new Promise((w) => { s.wake = w; });
      if (s.chunks.length > 0) {
        let d = s.chunks.shift();
        if (d.length > max) { s.chunks.unshift(d.subarray(max)); d = d.subarray(0, max); }
        return Array.from(d);
      }
      if (s.error) fail(s.error);
      return null;
    },
    async write(id, bytes) {
      const s = sockets.get(id);
      await new Promise((done, failed) => s.socket.write(Buffer.from(bytes), (e) => (e ? failed(e) : done()))).catch(fail);
      return bytes.length;
    },
    end(id) { sockets.get(id).socket.end(); },
    close(id) { const s = sockets.get(id); if (s) { s.socket.destroy(); sockets.delete(id); } },
    // a listener: its connections wait in a queue for accept
    listen(port) {
      const server = net.createServer();
      const queue = [];
      let wake = null;
      server.on("connection", (c) => { queue.push(c); if (wake) { const w = wake; wake = null; w(); } });
      const ready = new Promise((done, failed) => { server.once("listening", done); server.once("error", failed); });
      server.listen(port, "127.0.0.1");
      const id = next++;
      sockets.set(id, { server, ready, async accept() {
        await ready;
        while (queue.length === 0) await new Promise((w) => { wake = w; });
        const c = queue.shift();
        return { id: keep(c), local: c.localPort, remote: c.remotePort };
      } });
      return id;
    },
  };
}

async function main() {
  const [loader, wasm, expect] = process.argv.slice(2);
  const echoed = [];
  const echo = net.createServer((c) => {
    echoed.push(c);
    let text = "";
    c.on("data", (d) => {
      text += d.toString();
      let nl;
      while ((nl = text.indexOf("\n")) >= 0) {
        c.write(text.slice(0, nl + 1).toUpperCase());
        text = text.slice(nl + 1);
      }
    });
  });
  const echoPort = await listenOn(echo);
  const closed = net.createServer();
  const closedPort = await listenOn(closed);
  await new Promise((done) => closed.close(done));  // a port nobody listens on now
  const spare = net.createServer();
  const servePort = await listenOn(spare);
  await new Promise((done) => spare.close(done));

  const b = bridge();
  let served = null;
  const { browser, page } = await programPage(loader, wasm, "", (p) => {
    p.exposeFunction("tcpConnect", b.connect);
    p.exposeFunction("tcpRead", b.read);
    p.exposeFunction("tcpWrite", b.write);
    p.exposeFunction("tcpEnd", b.end);
    p.exposeFunction("tcpClose", b.close);
    p.exposeFunction("tcpListen", b.listen);
    p.exposeFunction("tcpAccept", (id) => b.sockets.get(id).accept());
    // main's server is up: connect to it, say a line, keep its answer
    p.exposeFunction("tcpListening", () => {
      const c = net.connect({ host: "127.0.0.1", port: servePort }, () => c.write("from the test\n"));
      let got = "";
      c.on("data", (d) => { got += d.toString(); });
      c.on("close", () => { served = got; });
      c.on("error", (e) => { served = "error " + e.message; });
    });
  });
  const got = await page.evaluate(async ({ echoPort, closedPort, servePort }) => {
    if (typeof WebAssembly.Suspending !== "function") return null;
    const { loadOkayScript } = await import("/okay_loader.js");
    const named = (err) => {
      const e = new Error(err.message);
      e.name = String(err.message).split(":")[0];
      return e;
    };
    const conn = ({ id, local, remote }) => ({
      async read(buffer) {
        const bytes = await window.tcpRead(id, buffer.length).catch((err) => { throw named(err); });
        if (bytes === null) return null;
        buffer.set(bytes);
        return bytes.length;
      },
      write: (bytes) => window.tcpWrite(id, Array.from(bytes)).catch((err) => { throw named(err); }),
      closeWrite: () => window.tcpEnd(id),
      close: () => { window.tcpClose(id); },
      localAddr: { hostname: "127.0.0.1", port: local },
      remoteAddr: { hostname: "127.0.0.1", port: remote },
    });
    const provider = {
      // Deno.resolveDns's shape: the addresses of a record kind, or a NotFound error
      async resolveDns(name, kind) {
        if (name === "echo.test") return kind === "A" ? ["127.0.0.1"] : ["::1"];
        const e = new Error("no such name");
        e.name = "NotFound";
        throw e;
      },
      connect: ({ hostname, port }) => window.tcpConnect(hostname, port).then(conn, (err) => { throw named(err); }),
      listen({ hostname, port }) {
        const made = window.tcpListen(port);
        return {
          addr: { hostname, port },
          accept: () => made.then((id) => window.tcpAccept(id)).then(conn),
          close() {},
        };
      },
    };
    let out = "";
    const prog = await loadOkayScript("/prog.wasm", {
      env: { ECHO_PORT: String(echoPort), CLOSED_PORT: String(closedPort), SERVE_PORT: String(servePort) },
      net: provider,
      output: (fd, bytes) => {
        const text = new TextDecoder().decode(bytes);
        out += text;
        if (text.includes("listening")) window.tcpListening();
      },
    });
    const code = await prog.run();
    const asked = await prog.waiting.Ask(echoPort);
    return { code, out, asked };
  }, { echoPort, closedPort, servePort });
  await browser.close();
  for (const s of b.sockets.values()) {
    if (s.socket) s.socket.destroy();
    if (s.server) s.server.close();
  }
  for (const c of echoed) c.destroy();
  echo.close();
  if (got === null) {
    console.log("skip: this browser has no JSPI");
    return;
  }
  const problems = [];
  if (got.code !== 0) problems.push("exit code " + got.code);
  if (got.out !== fs.readFileSync(expect, "utf8")) problems.push("printed:\n" + got.out);
  if (served !== "you said from the test\n") problems.push("main's server answered " + JSON.stringify(served));
  if (got.asked !== "FROM AN EXPORT".length) problems.push("Ask gave " + got.asked);
  if (problems.length) {
    console.log("FAIL wasm net: " + problems.join("; "));
    process.exit(1);
  }
  console.log("ok");
}

main().catch((err) => {
  console.log("FAIL wasm net: " + err.message);
  process.exit(1);
});
