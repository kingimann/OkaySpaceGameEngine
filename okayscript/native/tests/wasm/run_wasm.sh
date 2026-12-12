#!/usr/bin/env bash
# The wasm32 target's test (docs/design/okayscript_wasm.md): the native compiler's own test programs built with
# `okayscript build --target wasm32`, every module checked by our own validator (check_wasm), then all of them run in
# the pre-installed headless Chromium (browser_run.js) and their output compared with what the native programs print.
#   run_wasm.sh <okayscript> <check_wasm> [name-filter]
# Also: ir_programs (the back end on hand-written IR, when build.sh built wasm_ir_programs beside check_wasm), the
# JavaScript interop test (interop/), the okay.web page test (web/), hydration (hydrate/), the calls that wait (wait/)
# okay.http through the page's fetch (fetch/), TCP sockets (net/), a server run as an Edge Function (edge/), secure random bytes (random/)
# okay.crypto through Web Crypto (crypto/) and okay.tls through the host's TLS (tls/).
# The programs: both/agree (output = .out, exit 0), run/ (output = .out, exit = .code or 0; a NAME.out.wasm32 beside it
# is the wasm32 answer where the target shows, as build_values prints os and arch), and panic/ of both/ (exit 70, the
# output without its "  at" lines = .out).
# expect_fail.txt lists the programs that are known not to work on wasm32 yet, each with the reason (threads, files,
# sockets, SIMD ...): they must still fail (a listed program that passes is reported, so the list only shrinks).
# WASM_KEEP=<folder> keeps the modules and outputs there. WASM_BUILD_FLAGS adds flags to the programs' builds (for
# example --no-jspi, to run every program through the stop-and-go-on rewrite). Our own code.
set -u
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
CHECK="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
FILTER="${3:-}"
HERE="$(cd "$(dirname "$0")" && pwd)"
TESTS="$(cd "$HERE/.." && pwd)"
if [[ -n "${WASM_KEEP:-}" ]]; then W="$WASM_KEEP"; mkdir -p "$W"; else W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT; fi
declare -A expectFail
while read -r name _; do
  [[ -z "$name" || "$name" == \#* ]] && continue
  expectFail["$name"]=1
done < "$HERE/expect_fail.txt"

pass=0; fail=0; known=0; fixed=0
progs=()        # module files to run
declare -A kind expect wantCode
add() {  # add <id> <source dir> <file> <expected output file> <expected code> <kind>
  local id="$1" dir="$2" file="$3" out="$4" code="$5" k="$6"
  [[ -n "$FILTER" && "$id" != *"$FILTER"* ]] && return
  local flags=()
  local base="${file%.okay}"
  [[ -f "$dir/$base.flags" ]] && read -r -a flags < "$dir/$base.flags"
  local more=()
  read -r -a more <<< "${WASM_BUILD_FLAGS:-}"
  flags+=("${more[@]}")
  local mod="$W/${id//\//_}.wasm"
  if ! (cd "$dir" && timeout 120 "$OK" build --target wasm32 "${flags[@]}" "$file" -o "$mod" > "$W/build.txt" 2>&1); then
    result "$id" "build: $(grep -m1 -E 'error|wasm32|could not' "$W/build.txt" | cut -c1-200)"
    return
  fi
  if ! "$CHECK" "$mod" > "$W/check.txt"; then
    result "$id" "invalid module: $(cut -c1-200 "$W/check.txt")"
    return
  fi
  progs+=("$mod"); kind["$mod"]="$k"; expect["$mod"]="$out"; wantCode["$mod"]="$code"; ids["$mod"]="$id"
}
declare -A ids errs
result() {  # result <id> [why it failed]
  local id="$1" why="${2:-}"
  if [[ -z "$why" ]]; then
    if [[ -n "${expectFail[$id]:-}" ]]; then echo "FIXED wasm $id (passes now: take it off expect_fail.txt)"; fixed=$((fixed + 1)); fail=$((fail + 1))
    else pass=$((pass + 1)); fi
  elif [[ -n "${expectFail[$id]:-}" ]]; then known=$((known + 1))
  else echo "FAIL wasm $id: $why"; fail=$((fail + 1)); fi
}

for src in "$TESTS"/both/agree/*.okay; do
  f="$(basename "$src")"; n="${f%.okay}"
  out="$TESTS/both/agree/$n.out"; [[ -f "$out.wasm32" ]] && out="$out.wasm32"
  add "agree/$n" "$TESTS/both/agree" "$f" "$out" 0 exact
done
for src in "$TESTS"/both/panic/*.okay; do
  f="$(basename "$src")"; n="${f%.okay}"
  add "bothpanic/$n" "$TESTS/both/panic" "$f" "$TESTS/both/panic/$n.out" 70 notrace
done
for src in "$TESTS"/run/*.okay "$TESTS"/run/*/main.okay; do
  [[ -f "$src" ]] || continue
  if [[ "$(basename "$src")" == main.okay ]]; then dir="$(dirname "$src")"; n="$(basename "$dir")"; f=main.okay; stem="$dir/main"
  else dir="$TESTS"; f="run/$(basename "$src")"; n="$(basename "$src" .okay)"; stem="$TESTS/run/$n"; fi
  if [[ -f "$stem.only" ]] && ! grep -qx wasm32 "$stem.only"; then continue; fi
  if [[ -f "$stem.targets" ]] && ! grep -qx wasm32 "$stem.targets"; then continue; fi
  out="$stem.out"; [[ -f "$stem.out.wasm32" ]] && out="$stem.out.wasm32"
  [[ -f "$out" ]] || out=/dev/null
  code=0; [[ -f "$stem.code" ]] && code="$(cat "$stem.code")"
  errs["run/$n"]=/dev/null; [[ -f "$stem.err" ]] && errs["run/$n"]="$stem.err"
  add "run/$n" "$dir" "$f" "$out" "$code" split
done

if (( ${#progs[@]} > 0 )); then
  cp "$(dirname "${progs[0]}")/$(basename "${progs[0]}" .wasm).js" "$W/okay_loader.js"
  if ! (cd "$W" && timeout 1200 node "$HERE/browser_run.js" "$W/okay_loader.js" "${progs[@]}" > "$W/browser.txt" 2>&1); then
    echo "FAIL wasm: the browser run did not finish:"; head -n 20 "$W/browser.txt"
    exit 1
  fi
fi
for mod in "${progs[@]}"; do
  id="${ids[$mod]}"
  got="$(cat "$mod.code" 2>/dev/null)"
  if [[ "$got" != "${wantCode[$mod]}" ]]; then
    result "$id" "exit $got, want ${wantCode[$mod]}; output: $(head -c 300 "$mod.out" | tr '\n' '|')"
    continue
  fi
  if [[ "${kind[$mod]}" == notrace ]]; then grep -v '^  at ' "$mod.out" > "$mod.cmp"
  elif [[ "${kind[$mod]}" == split ]]; then
    # run/: standard output is .out; standard error is .err (its "  at" lines left out on both sides: the wasm32 trace
    # has only the failed check's own position) or empty
    cp "$mod.stdout" "$mod.cmp"
    if ! cmp -s <(grep -v '^  at ' "$mod.stderr") <(grep -v '^  at ' "${errs[$id]}"); then
      result "$id" "standard error differs: $(diff <(grep -v '^  at ' "$mod.stderr") <(grep -v '^  at ' "${errs[$id]}") | head -n 4 | tr '\n' '|' | cut -c1-300)"
      continue
    fi
  else cp "$mod.out" "$mod.cmp"; fi
  if cmp -s "$mod.cmp" "${expect[$mod]}"; then result "$id"
  else result "$id" "output differs: $(diff "$mod.cmp" "${expect[$mod]}" | head -n 4 | tr '\n' '|' | cut -c1-300)"; fi
done
# the back end on hand-written IR (ir_programs.cpp, built beside check_wasm by build.sh)
IRP="$(dirname "$CHECK")/wasm_ir_programs"
if [[ -x "$IRP" && ( -z "$FILTER" || "ir_programs" == *"$FILTER"* ) ]]; then
  if "$IRP" "$W/ir.wasm" "$W/ir.calls" > /dev/null && timeout 300 node "$HERE/ir_run.js" "$W/ir.wasm" "$W/ir.calls"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm ir_programs"; fail=$((fail + 1))
  fi
fi
# JavaScript interop (interop/): the exports called from JavaScript, the imports given by it
if [[ -z "$FILTER" || "interop" == *"$FILTER"* ]]; then
  if (cd "$HERE/interop" && "$OK" build --target wasm32 numbers.okay -o "$W/numbers.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/numbers.wasm" > /dev/null &&
     timeout 300 node "$HERE/interop/run_interop.js" "$W/numbers.js" "$W/numbers.wasm" "$HERE/interop/numbers.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm interop/numbers: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# okay.web on a page (web/): clicks, typing, a timer, frame calls, the title, the page's storage
if [[ -z "$FILTER" || "web" == *"$FILTER"* ]]; then
  if (cd "$HERE/web" && "$OK" build --target wasm32 counter.okay -o "$W/counter.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/counter.wasm" > /dev/null &&
     timeout 300 node "$HERE/web/run_web.js" "$W/counter.js" "$W/counter.wasm" "$HERE/web/counter.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm web/counter: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# hydration (hydrate/, W12): a page made on the server by okay.html (page.okay, built for this machine), hydrated in the
# browser by the same component module built for wasm32 (client.okay, okay.web.hydrate)
if [[ -z "$FILTER" || "hydrate" == *"$FILTER"* ]]; then
  if (cd "$HERE/hydrate" && "$OK" build page.okay -o "$W/hydrate_page" > "$W/build.txt" 2>&1 &&
      "$W/hydrate_page" > "$W/hydrate_body.html" &&
      "$OK" build --target wasm32 client.okay -o "$W/hydrate_client.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/hydrate_client.wasm" > /dev/null &&
     timeout 300 node "$HERE/hydrate/run_hydrate.js" "$W/hydrate_client.js" "$W/hydrate_client.wasm" \
       "$W/hydrate_body.html" "$HERE/hydrate/client.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm hydrate: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# the reference web application (examples/okayscript_web/todo) with its own page
if [[ -z "$FILTER" || "todo" == *"$FILTER"* ]]; then
  TODO="$(cd "$HERE/../../../../examples/okayscript_web/todo" && pwd)"
  if (cd "$TODO" && "$OK" build --target wasm32 todo.okay -o "$W/todo.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/todo.wasm" > /dev/null &&
     timeout 300 node "$HERE/web/run_todo.js" "$W/todo.js" "$W/todo.wasm" "$TODO/index.html"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm web/todo: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# the calls that wait (wait/): a sleep and standard input given later, with the page running meanwhile (JSPI)
if [[ -z "$FILTER" || "wait" == *"$FILTER"* ]]; then
  if (cd "$HERE/wait" && "$OK" build --target wasm32 wait.okay -o "$W/wait.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/wait.wasm" > /dev/null &&
     timeout 300 node "$HERE/wait/run_wait.js" "$W/wait.js" "$W/wait.wasm" "$HERE/wait/wait.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm wait: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# okay.http and okay.https in a page through its fetch (fetch/): GET, POST, 404, another origin, a closed port
if [[ -z "$FILTER" || "fetch" == *"$FILTER"* ]]; then
  if (cd "$HERE/fetch" && "$OK" build --target wasm32 fetch.okay -o "$W/fetch.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/fetch.wasm" > /dev/null &&
     timeout 300 node "$HERE/fetch/run_fetch.js" "$W/fetch.js" "$W/fetch.wasm" "$HERE/fetch/fetch.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm fetch: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# TCP sockets through the loader's provider (net/): a client, a refused connection, a server, a waiting export
if [[ -z "$FILTER" || "net" == *"$FILTER"* ]]; then
  if (cd "$HERE/net" && "$OK" build --target wasm32 tcp.okay -o "$W/tcp.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/tcp.wasm" > /dev/null &&
     timeout 300 node "$HERE/net/run_net.js" "$W/tcp.js" "$W/tcp.wasm" "$HERE/net/tcp.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm net: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# the same socket program built with --no-threads (net/ again): plain memory (no shared env.memory import, which hosts
# such as Supabase's Edge Runtime refuse), and every check still passes
if [[ -z "$FILTER" || "nothreads" == *"$FILTER"* ]]; then
  if (cd "$HERE/net" && "$OK" build --target wasm32 --no-threads tcp.okay -o "$W/tcp1.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/tcp1.wasm" > /dev/null &&
     node -e 'const m = new WebAssembly.Module(require("fs").readFileSync(process.argv[1]));
              process.exit(WebAssembly.Module.imports(m).some((i) => i.kind === "memory") ? 1 : 0)' "$W/tcp1.wasm" &&
     timeout 300 node "$HERE/net/run_net.js" "$W/tcp1.js" "$W/tcp1.wasm" "$HERE/net/tcp.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm nothreads: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# a server program as an Edge Function (edge/): requests handed in as connections, its answers as Responses
if [[ -z "$FILTER" || "edge" == *"$FILTER"* ]]; then
  if (cd "$HERE/edge" && "$OK" build --target wasm32 server.okay -o "$W/server.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/server.wasm" > /dev/null &&
     timeout 300 node "$HERE/edge/run_edge.js" "$W/server.js" "$W/server.wasm"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm edge: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# okay.crypto through the host's Web Crypto (crypto/): the same bytes as libsodium and OpenSSL on linux-x64
if [[ -z "$FILTER" || "crypto" == *"$FILTER"* ]]; then
  if (cd "$HERE/crypto" && "$OK" build --target wasm32 crypto.okay -o "$W/crypto.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/crypto.wasm" > /dev/null &&
     timeout 300 node "$HERE/browser_run.js" "$W/crypto.js" "$W/crypto.wasm" &&
     cmp -s "$W/crypto.wasm.out" "$HERE/crypto/crypto.expect" && [[ "$(cat "$W/crypto.wasm.code")" == 0 ]]; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm crypto: $(head -c 300 "$W/build.txt") $(head -c 300 "$W/crypto.wasm.out" 2>/dev/null)"; fail=$((fail + 1))
  fi
fi
# okay.tls through the host's TLS (tls/): a verified connection, STARTTLS, a wrong name refused
if [[ -z "$FILTER" || "tls" == *"$FILTER"* ]]; then
  if (cd "$HERE/tls" && "$OK" build --target wasm32 tls.okay -o "$W/tls.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/tls.wasm" > /dev/null &&
     timeout 300 node "$HERE/tls/run_tls.js" "$W/tls.js" "$W/tls.wasm" "$HERE/tls/tls.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm tls: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# a panic's stack (panic/): the failed check's position, then the WebAssembly frames by function name
if [[ -z "$FILTER" || "trace" == *"$FILTER"* ]]; then
  if (cd "$HERE/panic" && "$OK" build --target wasm32 trace.okay -o "$W/trace.wasm" > "$W/build.txt" 2>&1) &&
     timeout 300 node "$HERE/browser_run.js" "$W/trace.js" "$W/trace.wasm" &&
     cmp -s "$W/trace.wasm.stderr" "$HERE/panic/trace.expect" && [[ "$(cat "$W/trace.wasm.code")" == 70 ]]; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm trace: $(head -c 300 "$W/build.txt") $(head -c 400 "$W/trace.wasm.stderr" 2>/dev/null)"; fail=$((fail + 1))
  fi
fi
# the platform's secure random source (random/): getrandom answered by crypto.getRandomValues
if [[ -z "$FILTER" || "random" == *"$FILTER"* ]]; then
  if (cd "$HERE/random" && "$OK" build --target wasm32 random.okay -o "$W/random.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/random.wasm" > /dev/null &&
     timeout 300 node "$HERE/browser_run.js" "$W/random.js" "$W/random.wasm" &&
     cmp -s "$W/random.wasm.out" "$HERE/random/random.expect" && [[ "$(cat "$W/random.wasm.code")" == 0 ]]; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm random: $(head -c 300 "$W/build.txt") $(head -c 300 "$W/random.wasm.out" 2>/dev/null)"; fail=$((fail + 1))
  fi
fi
# the same page tests built for a host without JSPI and without shared memory (Supabase's Edge Runtime): --no-threads
# --no-jspi, run on pages whose WebAssembly.Suspending and promising are removed (OKAY_TEST_NO_JSPI, browser_page.js)
if [[ -z "$FILTER" || "nojspi" == *"$FILTER"* ]]; then
  nojspi() {  # nojspi <name> <folder> <file.okay> <runner> [expect]
    local n="$1" dir="$2" src="$3" runner="$4" exp="${5:-}"
    if (cd "$HERE/$dir" && "$OK" build --target wasm32 --no-threads --no-jspi "$src" -o "$W/nj_$n.wasm" > "$W/build.txt" 2>&1) &&
       "$CHECK" "$W/nj_$n.wasm" > /dev/null &&
       OKAY_TEST_NO_JSPI=1 timeout 300 node "$HERE/$runner" "$W/nj_$n.js" "$W/nj_$n.wasm" ${exp:+"$HERE/$exp"}; then
      pass=$((pass + 1))
    else
      echo "FAIL wasm nojspi/$n: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
    fi
  }
  nojspi wait wait wait.okay wait/run_wait.js wait/wait.expect
  nojspi net net tcp.okay net/run_net.js net/tcp.expect
  nojspi edge edge server.okay edge/run_edge.js
  nojspi tls tls tls.okay tls/run_tls.js tls/tls.expect
  nojspi fetch fetch fetch.okay fetch/run_fetch.js fetch/fetch.expect
  if (cd "$HERE/crypto" && "$OK" build --target wasm32 --no-threads --no-jspi crypto.okay -o "$W/nj_crypto.wasm" > "$W/build.txt" 2>&1) &&
     "$CHECK" "$W/nj_crypto.wasm" > /dev/null &&
     timeout 300 node "$HERE/browser_run.js" "$W/nj_crypto.js" "$W/nj_crypto.wasm" &&
     cmp -s "$W/nj_crypto.wasm.out" "$HERE/crypto/crypto.expect"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm nojspi/crypto: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
# the same modules in plain Node, which has no JSPI at all (node/): no browser between our loader and the module
if [[ -z "$FILTER" || "node" == *"$FILTER"* ]]; then
  mkdir -p "$W/node"
  if (cd "$HERE/wait" && "$OK" build --target wasm32 --no-threads --no-jspi wait.okay -o "$W/node/wait.wasm" > "$W/build.txt" 2>&1) &&
     (cd "$HERE/crypto" && "$OK" build --target wasm32 --no-threads --no-jspi crypto.okay -o "$W/node/crypto.wasm" >> "$W/build.txt" 2>&1) &&
     (cd "$HERE/node" && "$OK" build --target wasm32 --no-threads --no-jspi clock.okay -o "$W/node/clock.wasm" >> "$W/build.txt" 2>&1) &&
     timeout 300 node "$HERE/node/run_node.mjs" "$W/node/wait.js" "$W/node" "$HERE"; then
    pass=$((pass + 1))
  else
    echo "FAIL wasm node: $(head -c 300 "$W/build.txt")"; fail=$((fail + 1))
  fi
fi
echo "wasm32: $pass passed, $fail failed, $known known not to work yet (expect_fail.txt)"
[[ "$fail" == 0 ]]
