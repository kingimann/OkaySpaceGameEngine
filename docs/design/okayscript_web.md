# OkayScript for the web: audit, back-end libraries and roadmap

Internal record (CLAUDE.md rule 5). Answers the owner's request of 2026-12-12 ("Use OkayScript for all backend systems and
game logic. If OkayScript does not currently support browser execution, use TypeScript, HTML and CSS for the frontend.
Audit OkayScript's existing web capabilities before proceeding. ... establish a roadmap for native OkayScript web
development, including WebAssembly compilation, JavaScript interoperability, browser APIs and DOM bindings.") and section
1 of the owner's general-purpose request (web development) plus the server parts of its section 5. The central
capability tracker is `docs/design/okayscript_capabilities.md`; the statuses in section 5 below are written to be copied
into it. The WebAssembly back end itself is another session's (branch `claude/okayscript-wasm`); this page is the design
it follows and updates.

Statuses (the owner's five): **Not implemented**, **Partially implemented**, **Implemented but untested**, **Tested and
functional**, **Production-ready**. Nothing here is Production-ready: nothing has run on a real Windows PC or served real
traffic.

## 1. Audit: what OkayScript can do for the web today (checked against the code on 2026-12-12)

| Area | Today | Proof (file) |
|---|---|---|
| Compile targets | Native executables for linux-x64 (ELF), linux-arm64 (ELF, run in our simulator and on GitHub's ARM64 runners) and windows-x64 (PE32+, checked through the kernel32 stand-ins); object files (ELF, COFF) and shared libraries for C interop. No WebAssembly, no JavaScript output. | `okayscript/native/src/Target.cpp` (three targets), `okayscript/LANGUAGE_COMPLETENESS.md` row P-9 "WebAssembly: Missing" |
| Script VM | `okayscript script` runs a program in the C++ tree-walking VM; `.okbc` bytecode files exist. | `okayscript/src/` (Parser, Compile, BytecodeFile), `okayscript/cli/main.cpp` |
| Running in a browser | **Partly.** The engine's web player is built with Emscripten (`player/CMakeLists.txt`, `if(EMSCRIPTEN)`) and links the engine, which contains the OkayScript VM (`engine/src/Scripting/OkayScriptVM.cpp` instantiates `okayscript/detail/Eval.ipp`). So a *game script* written in OkayScript runs in the browser today, inside the player's WebGL canvas: CI packs `tests/web/webtest_game` (whose object has `script "okayscript"`) and plays it in headless Chromium (`.github/workflows/ci.yml`, "Play the web test game in headless Chromium"; `tests/scripts/test_web_player.js` checks "game script started"). What does not run there: compiled OkayScript (no wasm target), the standard library's `okay.net`/`okay.http`/`okay.fs` (not in the VM), and any access to the page (no DOM, no fetch, no JavaScript calls). | as listed |
| Other browser code in the repository | `web/okayjs/` (our own JavaScript library with the engine's script API, so a JavaScript game script runs in a page), `web/app/` (the app's browser test build: the engine's C interface and a Rust launcher compiled with Emscripten), `platform/web/okay_web.js` (the web player's page code). None is OkayScript. | `web/okayjs/okay.js`, `scripts/build-web-app.sh`, `platform/web/` |
| TCP and UDP | IPv4/IPv6 addresses, TCP connect/listen/accept, UDP, name lookup (our own DNS client on Linux), a readiness poller, async reads/writes/accepts. | `okayscript/okay/net.okay`, `okayscript/okay/net/dns.okay`, `net/linux.okay`, `net/windows.okay` |
| HTTP client | HTTP/1.1 `Get`, `Post`, `Send`, a kept `Connection`; Content-Length and chunked bodies; request-smuggling shapes refused; no https, no redirects, no response streaming (the client's streaming and https are another branch's). | `okayscript/okay/http.okay` (design note 124); test `okayscript/native/tests/run/http_server.okay`, `http_messages.okay` |
| HTTP server | `http.Serve` (connections in turn), `ServeConnection` (one per thread by hand), limits on lines, heads, fields and bodies, `Expect: 100-continue`, keep-alive, a Date field. Before this work: no routing, no query or form parsing, no cookies, no static files, no rate limit, no WebSocket, no streaming of responses. | same file; `ServeConnection`, `Serve` |
| TLS (https, wss) | None. Cryptography is never written by us (rule 18); the owner allowed third-party code for cryptography only (2026-12-12); a libsodium-based module and TLS are another branch's work. | `okayscript/okay/http.okay` top comment ("Not there: TLS") |
| JSON | Typed reading and writing from struct fields (`json.Fields`, attributes `@json("key")`, `skip`, `required`, `strict`, `names`), a dynamic value type, depth and UTF-8 checks. | `okayscript/okay/json.okay`, `okayscript/okay/dynamic.okay` |
| Text and encodings | UTF-8 checks, UTF-16 out, hex, percent-encoding (RFC 3986), base64 (RFC 4648, standard and URL alphabets), CSV, XML, TOML, INI, regular expressions. | `okayscript/okay/text.okay`, `base64.okay`, `csv.okay`, `xml.okay`, `toml.okay`, `ini.okay`, `regex.okay` |
| Async and event loop | `async`/`await` tasks on a worker pool (our own scheduler), timers, async file and socket calls, select over channels. | `okayscript/okay/async.okay`, `net.okay` (ReadAsync, AcceptAsync), `sync.okay` |
| Files | Read, write, folders, walk, temp files, paths, stat with change time. | `okayscript/okay/fs.okay` |
| Databases | None in OkayScript (no SQLite, PostgreSQL or other client). The database work is another session's. | no file |
| Hashing for auth | No password hash, no HMAC, no secure random source in OkayScript. The engine's C++ has SHA-256/HMAC/PBKDF2 (`engine/include/okay/Crypto/Sha256.hpp`) and libsodium; OkayScript reaches neither yet. | `okayscript/okay/random.okay` ("Not for secrets") |
| WebSocket | None before this work. | no file |
| Templating and HTML generation | None (no HTML escaping or template module). | no file |
| The engine's online services | C++: OkayBackend (`engine/include/okay/Backend/Supabase.hpp`, `Transport.hpp`) talks to our Supabase project over its plain web API through the HTTP seam (WinHTTP on Windows, our own client elsewhere). OkayScript has comparative ports of the pure parts only (request builders and answer readers: `okayscript/engine/platform/http.okay`, `social.okay`, `http_cache.okay`); the network calls stay C++. | as listed |

**Does OkayScript support browser execution today? Partly.** Game scripts run in the browser inside the engine's
Emscripten web player (the C++ VM compiled to WebAssembly, tested in CI in headless Chromium), but standalone OkayScript
cannot be compiled to WebAssembly or JavaScript, cannot reach the page (DOM, events, fetch) and its standard library's
network and file modules are not in the VM. **So, for now, a web front end is TypeScript (or type-checked JavaScript),
HTML and CSS, and the back end is OkayScript**, talking over HTTP and (once SHA-1 is there) WebSocket with message shapes
defined once in OkayScript (section 3).

## 2. Back-end libraries built (2026-12-12, branch `local/okayscript-web`)

All in the `okay.http` family beside `okay.http` itself (one system, "HTTP", rule 19e), our own code, each written from
the documents named in its file's top comment. Tests are `okayscript/native/tests/run/*.okay` with hand-worked `.out`
files (run on linux-x64, the linux-arm64 simulator and the windows-x64 stand-ins by `run_tests.sh`).

| Module | What it does | Written from | Test |
|---|---|---|---|
| `okay.http.form` | query strings and form bodies parsed and written (WHATWG's application/x-www-form-urlencoded), `GetLong`, a path cut into decoded segments with `.`/`..`/`%2F`/NUL refused, at most 1,000 pairs | WHATWG URL 1.3, 5.1, 5.2; RFC 3986 3.3 | `http_form_cookie` |
| `okay.http.cookie` | the Cookie field read (lenient, at most 200), Set-Cookie written (Expires, Max-Age, Domain, Path, Secure, HttpOnly, SameSite) with names and values checked so no CR/LF/`;` gets in | RFC 6265 4.1, 4.2, 5.4; draft-ietf-httpbis-rfc6265bis 4.1.2.7 | `http_form_cookie` |
| `okay.http.router` | routes by method and path with `:name` and `*rest`, 404, 405 with Allow, HEAD by GET, middleware (`Before` steps that can answer early, `After` steps that add fields), JSON answers and requests (`Json`, `ReadJson`, `JsonError`) | RFC 9110 9.1, 9.3.2, 15.5.5, 15.5.6; RFC 8259 | `http_router_limit`, `http_auth_session` |
| `okay.http.limit` | token-bucket rate limits per key with a bounded table and Retry-After | the token-bucket idea; RFC 6585 4; RFC 9110 10.2.3 | `http_router_limit` |
| `okay.http.files` | static files with no way out of the root (hidden files, `..`, `\`, `:` refused), index.html, media types, weak ETag, Last-Modified, 304, 405, a size limit | RFC 9110 8.3, 8.8, 13.1.2, 15.4.5; IANA media types; the WebAssembly Web API (application/wasm) | `http_files` |
| `okay.http.auth` | Bearer and Basic credentials read, the 401 challenge written | RFC 9110 11; RFC 6750 2.1; RFC 7617 | `http_auth_session` |
| `okay.http.session` | sessions in memory with idle and absolute timeouts and a bounded table, the session cookie | RFC 6265; the OWASP session management advice | `http_auth_session` |
| `okay.http.websocket` | the handshake checked and answered, frames encoded and decoded (masking, lengths in their shortest form, reserved bits, control frames), fragmented messages joined, pings answered, close codes checked and echoed, UTF-8 checked, size limits, a server `Socket` over an `http.Connection` | RFC 6455 1.3, 4, 5, 7, 11.7; RFC 4648 | `http_websocket` |
| `okay.http.sse` and `http.Connection.StartStream`, `WriteChunk`, `EndStream` | a response sent in pieces as they are made (chunked coding on HTTP/1.1, to the end of the connection on HTTP/1.0, the head only for HEAD) and Server-Sent Events on top (events with id, name, retry and multi-line data, keep-alive comments, Last-Event-ID) | RFC 9112 7.1, 6.3; WHATWG HTML 9.2 | `http_stream` |
| `router.ServeThreads`, `router.Site`, `http.NextRequest`, `http.Answer` | a threaded server: worker threads take accepted connections from a queue, each with its own Router; the site (a `shareable class`) holds the shared state and may answer a request on the connection itself (`Direct`: SSE, WebSocket); `http.ServeConnection` is now made of `NextRequest` and `Answer` too | RFC 9112 9.3 (persistence) | `http_threads` (linux-x64 and the Windows stand-ins; not on the arm64 simulator, which runs threads in turns) |
| `okay.html` | HTML pages as values: elements, text and attributes escaped as WHATWG HTML 13.3 serialises them, element and attribute names checked, event handlers and script URLs refused, void and raw text elements handled | WHATWG HTML 13.1.2, 13.3; WHATWG URL 4.4 | `html_page` |
| `okay.http.dev` | a development server: a folder served without caching, a reload script added to HTML pages, a Server-Sent Events stream on `/__reload` that says `reload` when a file changed | WHATWG HTML 9.2, 13.3 | `http_dev` (linux-x64, Windows stand-ins) |
| `okay.http.multipart` | uploads (multipart/form-data) read into parts with limits; Content-Disposition for downloads | RFC 7578, RFC 2046 5.1.1, RFC 6266, RFC 8187 | `http_multipart` |
| `sse.Hub`, `router.Site.StreamTopic`/`Adopt` | idle event streams kept open with no thread waiting on them: the worker sends the head and hands the connection to the site's hub, any thread publishes to a topic, a failed or slow write drops that stream (the browser reconnects with Last-Event-ID) | our own design on okay.http's Stream | `http_hub` |
| `okay.json.typescript` | TypeScript declarations of the JSON okay.json writes for OkayScript types (the shared contract, section 3) | okay.json's own mapping; the TypeScript handbook's type syntax | `json_typescript` |

Changes to existing modules: `text.PercentDecode` gained `keepBad` (WHATWG's lenient decoding), in the native library and
the script VM alike (`okayscript/src/StdlibModules.cpp`; test `tests/both/agree/text_percent_keep_bad`); `http.Connection`
gained `ReadBytes` and `WriteBytes` (raw bytes after a 101 answer) and `StartStream`, `WriteChunk` and `EndStream` (a response in pieces), in blocks of their own at the end of the struct, with the `Stream` struct just after it; the chunks themselves are written by `WriteChunk(data)` and `EndChunks()`, shared with chunked uploads (merged from the systems branch).

**Cryptography, now from `okay.crypto` (2026-12-12; rule 18, the owner allows third-party code only for cryptography):**
the WebSocket accept value is `websocket.AcceptValue(try crypto.Sha1(websocket.AcceptInput(key).AsStr()))` (okay.http.websocket
itself imports no library, so a server that only frames messages stays static); `okay.http.websocket.client` (`Dial`,
`Client`) makes its key and masking keys from `crypto.RandomBytes` and checks the answer's accept value; session ids are
made by `session.Store.Create` from `auth.NewToken` (256 secure random bits; the program cannot choose them; `Renew` for
sign-in); `auth.HashPassword` and `auth.CheckPassword` store and check Argon2id strings (a missing account costs the same
time); `auth.SameSecret` compares tokens in constant time (`crypto.Equal`; the Notes write token uses it). Programs that
import auth, session or the client are hosted on linux-x64 and need libsodium (and libcrypto for SHA-1); the Windows
stand-ins load no libraries, so those tests run on linux-x64 only and the Notes demo runs on linux-x64 (its stand-in
build is still checked). `http.Connection.Release` moves a lent connection out (a WebSocket kept by `Site.Direct`).
okay.base64's tables became constants, so any thread may decode (the race check refused base64 in worker threads).

**Reference application:** `examples/okayscript_web/notes/` (Notes): an OkayScript server (`server.okay`: REST API over
JSON with create, read, update, delete, validation, a write token, a rate limit, security headers, the application's page
made with `okay.html` for each view, and the static files) and a front end in OkayScript built for wasm32 (`client.okay`,
since 2026-12-12 on branch `claude/okayscript-web-8`: it hydrates the server's page, keeps the notes as a keyed list,
routes `/`, `/open`, `/done` and `/notes/:id` on the History API and talks to the API with `okay.web.fetch`). Both sides
import the same messages (`notes_messages.okay`) and draw a note with the same function (`notes_view.okay`); the
TypeScript front end and `site/contract.d.ts` were deleted (section 3, point 4). `tests/shipped_examples.sh` builds the
server three ways and runs its demo (the program starts itself again as a client) against `server.expected.txt`;
`tests/wasm/run_wasm.sh` (notes/) runs the server and drives the front end in headless Chromium. Its `/list` page is made
on the server with `okay.html` and works without JavaScript. The notes are kept in memory: the database-backed version waits on the
database work, and the API will not change for it.

## 3. The shared contract (TypeScript front end now, OkayScript front end later)

The rule that lets the front end be replaced without touching the back end: **every message is an OkayScript struct (or
plain enum) in the back end's code, and the wire form is exactly what `okay.json` writes for it.**

1. The back end declares its messages as `struct X : json.Fields` (with `@json` attributes where needed) and uses them
   with `router.Json` and `router.ReadJson<X>`. WebSocket messages are the same structs as JSON text frames.
2. A small program (or the server itself, `server contract`) calls `typescript.Declare<X>(ref c)` for each top-level
   message and writes `contract.d.ts`. The TypeScript front end imports those types; it never declares a message itself.
   A check in the back end's tests compares the written file with the committed one, so a changed struct shows up as a
   changed contract in the same change.
3. The URL paths, methods and status codes are the router's table; they stay as they are when the front end changes.
4. (Done 2026-12-12 for Notes, branch `claude/okayscript-web-8`.) Later, an OkayScript front end compiled to WebAssembly imports the *same* module of message structs and uses the same
   `okay.json` to read and write them; the TypeScript front end and `contract.d.ts` are then deleted (rule 19d: no second
   front end kept). The back end does not change at all.

Known limits of the contract: a 64-bit whole number becomes a JavaScript number (exact only up to 2^53; send larger ids
as strings); `string_view` fields are written but never read; maps need string keys.

## 4. Roadmap: native OkayScript web development

Stages in order; each names what it needs and what proves it. "Owner" is the session doing it. The wasm stages are the
`claude/okayscript-wasm` session's; this page is their design, which that session updates.

| Stage | What | Needs | Proved by |
|---|---|---|---|
| W1 | Back-end libraries (section 2), the Notes application | okay.http | tests above, Notes demo (done 2026-12-12, this branch) |
| W2 | Server streaming: chunked responses written as they are made, Server-Sent Events (server push), a threaded server (all done 2026-12-12) (`ServeThreads`: one connection per worker thread, shared state behind `sync`) | W1; thread-safe stdlib tables (`claude/okayscript-const-array-threads`) | tests with a client reading events as they come; many clients at once |
| W2b | (done 2026-12-12: `websocket.Hub`, test `http_ws_hub`) Idle WebSocket connections without a thread each: the server's workers hand an upgraded connection to a loop on okay.net's readiness poller (`net.Poller`: epoll on Linux, WSAPoll on Windows; it already drives okay.async), which reads frames as they come and calls the site; SSE needs no reading and is done by `sse.Hub` | W2, W3 | hundreds of idle sockets on a handful of threads, each still answered |
| W3 | WebSocket complete: SHA-1 from the crypto module in `AcceptValue`, a `websocket.Client` with masking keys from the secure random source (both done 2026-12-12); wss/https from the TLS branch | the crypto module, TLS | a browser (headless Chromium in CI) connects to an OkayScript WebSocket server |
| W4 | HTML generation and server-side rendering (okay.html, the Notes `/list` page, templates as functions, components copied in with `Page.Insert`, CSS as values and the server's half of hydration done 2026-12-12): an `okay.html` module (escaping by context: text, attribute, URL; elements built as values, never by string joining), templates as OkayScript functions | W1 | escaping tests from the HTML standard's serialisation rules; Notes rendered on the server without JavaScript |
| W5 | (declared rules done 2026-12-12: `okay.validate`) Forms and validation on the server: rules declared on the message structs (`@check(...)` attributes read with okay.meta), one validator used by the API and (later) the wasm front end; multipart/form-data uploads (RFC 7578) and downloads with Content-Disposition (RFC 6266) | W1, W4 | tests; an upload in the Notes app |
| W6 | (done 2026-12-12: `okayscript serve`, `okay.http.dev`) Dev server: `okayscript serve <folder>` (static files, the API program rebuilt and restarted when a `.okay` file changes, the page told to reload through Server-Sent Events) | W2, W4 | a test that edits a file and sees the reload event |
| W7 | WebAssembly back end in OkayCodegen: the module format (WebAssembly core spec 3: types, functions, memory, tables, globals, exports, data, the binary encoding of section 5), the IR's structured control flow mapped to `block`/`loop`/`br_if` (the stackifier), one linear memory with our own heap (okay.mem as it is, `memory.grow` for more), the stack pointer as a global, panics as `unreachable` after writing the message, exceptions (OkayScript's typed errors are return values, so no wasm exception proposal is needed) | OkayCodegen IR | `okayscript build --target wasm` runs the `tests/run/` programs that need no OS under a small wasm interpreter of our own and in headless Chromium, same output |
| W8 | The browser OS layer: `okay.os`'s layer for wasm (print to the console, time from `performance.now`, no files: `okay.fs` refuses with NotSupported, storage instead), the async scheduler on the browser's event loop (one thread; `await` gives control back to the page) | W7 | the async tests pass in the browser |
| W9 | JavaScript interop: `extern "js"` imports and `export "js"` functions; values marshalled as numbers, strings (UTF-8 in linear memory, decoded with TextDecoder), byte arrays (views into memory), and handles to JavaScript objects (a table of references in the glue); a JavaScript promise is awaited as an OkayScript task and an async OkayScript function given to JavaScript returns a promise | W7, W8 | round-trip tests for each kind of value, a promise each way |
| W10 | (done 2026-12-12 but WebGL and WebGPU: fetch as `okay.web.fetch`, branch `claude/okayscript-web-8`; branch `claude/okayscript-web-9`: a WebSocket client `okay.web.websocket` with okay.http.websocket's `Message` and `WsError` (messages to handlers, as a page cannot wait; tested against an echo server on the page's origin made by the test driver), IndexedDB as a key/value store `okay.web.indexeddb` (answers to handlers; one connection a database, a missing store made by a version change), canvas 2D `okay.web.canvas` (rectangles, paths, text, images, pixels; the loader's functions kept in their own JavaScript functions, apart from the interop code); tests `tests/wasm/socket`, `storage`, `canvas`; timers and localStorage were in `okay.web` already) Browser APIs: fetch (as `okay.http`'s client on the web, same `Response`), WebSocket client, storage (localStorage, IndexedDB), timers, canvas 2D, WebGL 2 and later WebGPU through the engine's renderer | W9 | each API's test page in headless Chromium |
| W11 | DOM bindings: typed element and event API generated from the WHATWG DOM and HTML standards' WebIDL, under our own names (rule 19g: plain words, no other framework's API copied); only what a program uses is linked (tree shaking falls out of whole-program compilation) | W9 | generated bindings compile; the Notes page in OkayScript works in headless Chromium |
| W12 | (hydration done 2026-12-12: `Page.Mark`/`Page.State` on the server, `okay.web.hydrate` in the browser; reactive state done 2026-12-12: `Page.Bind`/`Page.BindAttribute` on the server, `hydrate.Patch` and `hydrate.Live` set only the elements bound to fields that changed; client-side routing done 2026-12-12: `okay.web.route` on `okay.http.pattern` (the server router's rules), `web.Go`/`OnNavigate`/`Path` on the History API, `data-okay-link` links; keyed lists done 2026-12-12 (branch `claude/okayscript-web-8`): `Page.KeyedList` on the server, `hydrate.Keyed` in the browser (only the items whose keys came, went or moved change; the items that stay out of order are all but one longest rising run of old places, found by patience sorting), `hydrate.Build` (an `okay.html` piece made in the browser, so one render function draws on both sides); the Notes front end in OkayScript done the same day (`examples/okayscript_web/notes/client.okay`, with `okay.web.fetch`; the TypeScript one and `contract.d.ts` deleted; test `tests/wasm/notes`); all tested in headless Chromium only) Reactive UI and components: state values whose changes update the DOM parts that read them, components as OkayScript structs with a render function, client-side routing on the History API, the same `okay.html` elements as server rendering (hydration of server-rendered pages) | W4, W11 | the Notes front end rewritten in OkayScript; the TypeScript one deleted |
| W13 | (done 2026-12-12, branch `claude/okayscript-web-9`: `--site <folder>` writes app.wasm, app.js and an index page; `--package` (src/package.okay, run on the folder) adds copies named by their content (12 hex digits of FNV-1a), pages naming them, gzip copies from okay.compress, and a list so the next run takes it back; the plain names stay for pages a server draws; `--source-map` writes a Source Map revision 3 file from OkayCodegen's line table (WasmOptions::lines: a row per change of source position, offsets in the module) with the sources inside, and a `sourceMappingURL` section; `--deps` lists the program's own files and `okayscript serve --app` builds the front end again when one changes (`dev.Frontend`); the Notes server writes its page ahead (`notes page`) and the front end loads the notes at the start; exit check `tests/wasm/notes/run_packaged.js`: the packaged Notes app served by `okayscript serve --api` and by a plain static server (written in the test: gzip copies, long caching of hashed names, /api passed on), used in headless Chromium; also `tests/wasm/hotreload`, `tests/wasm/sourcemap`) Tooling: `okayscript build --target wasm` writes `app.wasm`, the JavaScript glue and an index page; source maps (the wasm DWARF/source-map section from our line tables); `okayscript serve` hot reload of the front end; production packaging (content-hashed names, compression, as `scripts/build-web-app.sh` does for the app) | W6, W7 | a packaged app served by the dev server and by a plain static host |

What is decided now so that later stages do not force a rewrite: messages are OkayScript structs (section 3); the server's
handlers are plain functions of `http.Request` (they will run unchanged behind the wasm front end); HTML generation (W4)
builds values, not strings, so the same code renders on the server and drives the DOM in W12.

## 5. Capabilities and their status (for the tracker)

| Capability | Status | Note |
|---|---|---|
| WebAssembly compilation | Not implemented | stage W7, `claude/okayscript-wasm` |
| JavaScript interoperability | Not implemented | W9 |
| Browser API bindings | Partially implemented | `okay.web` (elements, events, timers, frame calls, localStorage, the console, session history), `okay.web.fetch` (fetch as okay.http's client, branch `claude/okayscript-web-8`), `okay.web.websocket` (a WebSocket client), `okay.web.indexeddb` (IndexedDB) and `okay.web.canvas` (canvas 2D) (branch `claude/okayscript-web-9`; tests `tests/wasm/socket`, `storage`, `canvas`); no WebGL or WebGPU (W10); headless Chromium only |
| DOM manipulation | Not implemented | W11 |
| Reactive user interfaces | Partially implemented | state values whose changes update only the DOM parts that show them: the server binds elements to state fields (`Page.Bind`, `Page.BindAttribute`), the browser compares old and new state field by field (`okay.web.hydrate`'s `Patch`, `Live`) and sets only those elements; test `tests/wasm/hydrate` (a MutationObserver sees only the bound nodes change) in headless Chromium; lists of items are keyed lists (`Page.KeyedList`, `hydrate.Keyed`: only the items whose keys came, went or moved change; test `tests/wasm/keyed`, a MutationObserver sees nothing else change); the Notes front end uses all of it (`tests/wasm/notes`); not yet in Firefox, Safari or on a phone (W12) |
| Reusable UI components | Partially implemented | a component is a struct with a server render function (`okay.html`, binding its elements to state fields with `Page.Bind`) and a browser side (`okay.web` + `okay.web.hydrate`: attach, then `Live`/`Patch` on each change) in one module both sides import; the same render function also makes a component in the browser (`hydrate.Build`, used by keyed lists); tests `tests/wasm/hydrate`, `tests/wasm/keyed`, and the Notes front end (`notes_view.okay` drawn by both sides; `tests/wasm/notes`) (W12) |
| HTML and CSS generation | Tested and functional | `okay.html`: pages as values (escaping, unsafe names and URLs refused), templates as functions, components copied in with `Page.Insert`, CSS as values (`html.Style`, `Page.AddStyle`, `Page.SetStyle`: selectors, properties and values checked so nothing leaves its place; test `html_page` on all three targets) |
| Client-side routing | Tested and functional | `okay.web.route`: path patterns with `okay.http.router`'s rules (shared through `okay.http.pattern`), `Go` on `history.pushState`, Back and Forward through `popstate`, `a[data-okay-link]` clicks taken over (`okay.web`'s `Path`, `Go`, `OnNavigate`); test `tests/wasm/route` in headless Chromium only (links, `Go`, Back, Forward, no page load); not yet in Firefox, Safari or on a phone |
| Server-side routing | Tested and functional | `okay.http.router` (linux-x64 tested here; arm64 simulator and Windows stand-ins by run_tests.sh) |
| Server-side rendering | Tested and functional | pages made on the server with `okay.html` (the Notes `/list` page, checked by its demo); templates, components and CSS; hydration: the server marks component roots and writes their state (`Page.Mark`, `Page.State`, test `html_page`) and a wasm32 program attaches to the same elements without drawing them again (`okay.web.hydrate`, test `tests/wasm/hydrate` in headless Chromium; not yet in Firefox, Safari or on a phone) |
| Forms and validation | Tested and functional | form, query and multipart parsing; rules declared on message fields (`okay.validate`: `@range`, `@length`, `@nonblank`, `@oneof`, `@pattern`), rules across fields as code (`validate.Rules`), and `router.Invalid` (422 with each problem); test `validate_rules` on all three targets; the Notes app's input is checked by them too; nested structs checked inside with `@nested` |
| Browser storage | Tested and functional | localStorage (`okay.web`'s `Store`, `Stored`, `Forget`; test `tests/wasm/web`) and IndexedDB as a key/value store (`okay.web.indexeddb`, branch `claude/okayscript-web-9`; test `tests/wasm/storage`: bytes kept and found again by a second visit); headless Chromium only |
| HTTP client | Tested and functional | `okay.http`, `okay.https` (verified TLS, streamed bodies) and `HTTPS_PROXY`/`NO_PROXY` through a CONNECT tunnel (test `tests/tls/https_proxy`); in the browser `okay.web.fetch.Send` (the same `http.Request` and `http.Response` through fetch(), the answer to a handler; Experimental, branch `claude/okayscript-web-8`, tested through the Notes front end in headless Chromium; answer header fields and status 0 not checked by a test yet) |
| HTTP server | Tested and functional | `okay.http` + router, files, limits; `router.ServeThreads` (worker threads, shared state in a shareable class; test `http_threads`, 400 runs with no failure); no https |
| HTTPS server | Tested and functional | `router.ServeThreads` with `Site.Prepare` calling `https.Secure` (the handshake on the worker thread), and `https.Serve`; test `tests/tls/wss_threads` (with a test CA made by openssl) on linux-x64; Windows through SChannel written (a server from a PFX file), its real-Windows test `run/tls_windows` not run yet |
| REST APIs | Tested and functional | router + JSON helpers; Notes app (in-memory store) |
| WebSockets | Tested and functional | server and client (`okay.http.websocket`, `okay.http.websocket.client`); test `http_websocket_e2e`: a real handshake with the accept value from okay.crypto's SHA-1 (RFC 6455's example), a client written by hand, 6 clients through `Dial` on 3 server threads, 50 runs with no failure; idle sockets without a thread each (`websocket.Hub` on `net.Poller`: test `http_ws_hub`, 300 clients on 2 workers and 1 hub thread, each answered on its own socket and every published message read, 50 runs with no failure); linux-x64 only (hosted) |
| Sessions and cookies | Tested and functional | cookies tested on all three targets; sessions with 256-bit secure random ids made by the store, `Renew` on sign-in (test `http_auth_session`, linux-x64 only: it needs okay.crypto) |
| Authentication and authorization | Tested and functional | Bearer/Basic parsing, 401 challenges, middleware checks; Argon2id password storage with rehash and equal-time missing accounts, random tokens, constant-time comparison (test `http_auth_session`, linux-x64); no accounts store (waits on the database work), no OAuth |
| File uploads and downloads | Tested and functional | uploads: `okay.http.multipart` (test `http_multipart`); downloads: `okay.http.files` (304, ETag) and `multipart.Attachment` for Content-Disposition; bodies are held whole in memory (up to `maxBody`), not streamed to disk |
| Middleware | Tested and functional | `Router.Before` and `Router.After` |
| Rate limiting | Tested and functional | `okay.http.limit` |
| Server-sent events and response streaming | Tested and functional | `sse.Hub` keeps idle streams with no thread each (test `http_hub`: 300 browsers on 2 workers, every one gets every event; 1,000 tried once with --release); `http.Connection.StartStream`/`WriteChunk`/`EndStream` (chunked, HTTP/1.0 to the end of the connection, HEAD) and `okay.http.sse`; test `http_stream` on linux-x64, the arm64 simulator and the Windows stand-ins |
| Web development server | Tested and functional | `okayscript serve <folder> [--port N] [--api <server.okay>]`: the folder with live reload, the back end built, restarted on a change (the old one kept when a change does not build) and `/api` forwarded to it (`okay.http.dev`: `Server`, `Backend`, `Forward`; tests `http_dev`, `tests/web_dev/run_dev.sh`); Linux only tested, not run on Windows |
| Hot reload | Partially implemented | front-end pages reload when a file changes (`okay.http.dev`); the back end is rebuilt and restarted (`dev.Backend`); an OkayScript front end is built again when a `.okay` file it uses changes and the page reloads (`okayscript serve --app`, `dev.Frontend`, branch `claude/okayscript-web-9`, test `tests/wasm/hotreload`); no state-keeping module swap |
| Production web application packaging | Tested and functional | `okayscript build --target wasm32 --site <folder> --package`: content-hashed copies, pages naming them, gzip copies (our own DEFLATE); `--source-map` (branch `claude/okayscript-web-9`); the packaged Notes app served by the dev server and by a plain static server in headless Chromium (`tests/wasm/notes/run_packaged.js`); not tried on a real static host (a CDN) yet |
| Shared front/back-end contract (TypeScript declarations) | Tested and functional | `okay.json.typescript`; the generated TypeScript was not run through tsc (a third-party tool, not installed here) |
