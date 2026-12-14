// Real TCP (and TLS) for the wasm32 socket tests (net/, tls/), run in the pre-installed headless Chromium through its
// Playwright driver: the page has no sockets, so the loader's `options.net` provider (shaped like Deno's API:
// Deno.connect, Deno.listen, Deno.startTls, Deno.resolveDns) reaches sockets of this Node process (node:net, node:tls)
// through Playwright's exposeFunction.
//   const b = bridge();                      the Node side: sockets by number
//   await expose(page, b, ca);               window.tcp* on the page (ca: the test CA's PEM for startTls, or null)
//   window.okayTcpProvider(resolveDns)       on the page: the provider (resolveDns: Deno.resolveDns's shape)
// Our own code, written from the Node.js documentation of net and tls and the Deno manual's descriptions of those calls.
const net = require("net");
const tls = require("tls");

// Node's error codes as the names of Deno's errors (Deno.errors), which the loader turns into Linux error numbers.
const NAMES = { ECONNREFUSED: "ConnectionRefused", ECONNRESET: "ConnectionReset", EPIPE: "BrokenPipe",
                EADDRINUSE: "AddrInUse", ETIMEDOUT: "TimedOut" };

// `server` listening on a free port of 127.0.0.1: a Promise of the port.
function listenOn(server) {
  return new Promise((done) => server.listen(0, "127.0.0.1", () => done(server.address().port)));
}

// A server's side of a connection that sends each line back in capitals.
function upperLines(socket) {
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

// The sockets the page uses, by number: each keeps what arrived until the page reads it.
function bridge() {
  const sockets = new Map();
  let next = 1;
  const keep = (socket, id = next++) => {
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
    // Deno.startTls's work: connection `id` made a TLS client to `hostname`, verified with the CA `ca` (PEM)
    async startTls(id, hostname, ca) {
      const plain = sockets.get(id).socket;
      plain.removeAllListeners("data");
      plain.removeAllListeners("end");
      const secure = tls.connect({ socket: plain, servername: hostname, ca });
      await new Promise((done, failed) => { secure.once("secureConnect", done); secure.once("error", failed); });
      keep(secure, id);
      return { id, local: plain.localPort, remote: plain.remotePort };
    },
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
    // every socket and listener closed (the end of a test)
    closeAll() {
      for (const s of sockets.values()) {
        if (s.socket) s.socket.destroy();
        if (s.server) s.server.close();
      }
    },
  };
}

// On the page (as an init script): window.okayTcpProvider(resolveDns), a provider over window.tcp*.
function pageProvider() {
  const named = (err) => {  // the Node side's error, with Deno's error name ("ConnectionRefused: ...")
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
    id,
    localAddr: { hostname: "127.0.0.1", port: local },
    remoteAddr: { hostname: "127.0.0.1", port: remote },
  });
  window.okayTcpProvider = (resolveDns) => ({
    resolveDns,
    connect: ({ hostname, port }) => window.tcpConnect(hostname, port).then(conn, (err) => { throw named(err); }),
    startTls: (c, { hostname }) => window.tcpStartTls(c.id, hostname).then(conn),
    listen({ hostname, port }) {
      const made = window.tcpListen(port);
      return {
        addr: { hostname, port },
        accept: () => made.then((id) => window.tcpAccept(id)).then(conn),
        close() {},
      };
    },
  });
}

async function expose(page, b, ca = null) {
  await page.exposeFunction("tcpConnect", b.connect);
  await page.exposeFunction("tcpRead", b.read);
  await page.exposeFunction("tcpWrite", b.write);
  await page.exposeFunction("tcpEnd", b.end);
  await page.exposeFunction("tcpClose", b.close);
  await page.exposeFunction("tcpListen", b.listen);
  await page.exposeFunction("tcpAccept", (id) => b.sockets.get(id).accept());
  await page.exposeFunction("tcpStartTls", (id, hostname) => b.startTls(id, hostname, ca));
  await page.addInitScript(pageProvider);
}

module.exports = { bridge, expose, listenOn, upperLines };
