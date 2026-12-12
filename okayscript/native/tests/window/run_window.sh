#!/usr/bin/env bash
# okay.window (docs/design/okayscript_capabilities.md, section 2): programs that open windows, run against a private
# Xvfb display that listens on TCP (okay.window speaks the X11 protocol itself; Unix domain sockets come later).
#   bash tests/window/run_window.sh <okayscript>
# 1. events.okay: a window shows a canvas, the server's pixels are read back; simulated mouse and keys (XTEST) arrive
#    as events with the right button, place, key and text; a resize; a second window closed through its close
#    message; the clipboard through the server in UTF-8; text drawn by the server's font. Compared with events.out.
# 2. controls.okay (okay.window.controls): a form with a label, a text field, a button and a check box; simulated
#    clicks and keys press the button, focus the field, type (with Backspace and Enter in order), tick the box, and a
#    click elsewhere takes the focus away. Compared with controls.out.
# 3. errors.okay: bad display names, and a display where nothing listens (negative cases). Compared with errors.out.
# 4. auth.okay: a display that needs MIT-MAGIC-COOKIE-1: the right cookie opens it, a wrong one is refused.
# 5. widgets.okay: a list, a multi-line text area, a context menu, a menu bar, a scroll area, the status line and the
#    file dialog, driven by simulated clicks, the wheel and keys. Compared with widgets.out.
# 6. unicode.okay: text beyond Latin-1 with a Unicode server font named by $OKAY_WINDOW_FONT (the Type1 Courier 10
#    Pitch the X server ships, when it is there; skipped otherwise), and a font the server lacks falling back to "fixed".
# 7. The reference text editor (examples/okayscript_desktop/text_editor) as its own program on an 800x600 display,
#    driven from outside by editor_driver.okay: a file opened through the file dialog, typing, Ctrl+S, undo, a double
#    click and copy and paste, the context menu, find, Save as, File > New window with the mouse, closing both
#    windows; the files it saved are compared on disk and it must exit with 0. With OKAY_SHOT_DIR set the driver
#    writes four screenshots there (PPM; never into the repository).
# Skipped (exit 0, says so) when Xvfb is not installed. Prints "window: N checks" and exits 1 on a failure. Our own code.
set -uo pipefail
OK="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
if ! command -v Xvfb > /dev/null; then echo "window: skipped (no Xvfb)"; exit 0; fi
tmp="$(mktemp -d)"
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2> /dev/null; done; rm -rf "$tmp"; }
trap cleanup EXIT
fail=0
checks=0
bad() { echo "FAIL window: $*"; fail=1; }

# A display number with no server: no lock file, and nothing on its TCP port.
free_number() {
  python3 -I -c 'import os, socket, sys
for n in range(int(sys.argv[1]), 1000):
    if os.path.exists("/tmp/.X%d-lock" % n) or os.path.exists("/tmp/.X11-unix/X%d" % n):
        continue
    s = socket.socket()
    try:
        s.connect(("127.0.0.1", 6000 + n))
        s.close()
    except OSError:
        print(n)
        break' "$1"
}

# A private display listening on TCP; its number goes to $1.
start_x() {
  local var="$1"; shift
  local n
  n=$(free_number $((100 + RANDOM % 200)))
  Xvfb ":$n" -listen tcp -screen 0 "${SCREEN:-320x200}x24" "$@" > "$tmp/xvfb.$var.log" 2>&1 &
  pids+=($!)
  for _ in $(seq 1 100); do
    if python3 -I -c 'import socket, sys; socket.create_connection(("127.0.0.1", 6000 + int(sys.argv[1])), 1).close()' "$n" 2> /dev/null; then
      printf -v "$var" '%s' "$n"
      return
    fi
    sleep 0.1
  done
  printf -v "$var" '%s' ""
}

for prog in events controls errors auth widgets editor_driver unicode; do
  "$OK" build "$HERE/$prog.okay" -o "$tmp/$prog" > "$tmp/$prog.build" 2>&1 || bad "$prog does not build: $(head -n 3 "$tmp/$prog.build")"
done

start_x open -ac
if [[ -z "$open" ]]; then echo "FAIL window: Xvfb did not start: $(head -n 3 "$tmp/xvfb.open.log")"; exit 1; fi
DISPLAY="127.0.0.1:$open" timeout 60 "$tmp/events" > "$tmp/events.got" 2>&1
if diff -u "$HERE/events.out" "$tmp/events.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "events: $(cat "$tmp/diff")"; fi
DISPLAY="127.0.0.1:$open" timeout 60 "$tmp/controls" > "$tmp/controls.got" 2>&1
if diff -u "$HERE/controls.out" "$tmp/controls.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "controls: $(cat "$tmp/diff")"; fi
mkdir -p "$tmp/files/sub"
echo a > "$tmp/files/a.txt"
DISPLAY="127.0.0.1:$open" timeout 60 "$tmp/widgets" "$tmp/files" > "$tmp/widgets.got" 2>&1
if diff -u "$HERE/widgets.out" "$tmp/widgets.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "widgets: $(cat "$tmp/diff")"; fi

# text beyond Latin-1: a Unicode font when the server has one to name (its Type1 Courier 10 Pitch), and the fallback
if [[ -f /usr/share/fonts/X11/Type1/c0419bt_.pfb ]]; then
  DISPLAY="127.0.0.1:$open" OKAY_WINDOW_FONT="-bitstream-courier 10 pitch-medium-r-normal--13-*-*-*-m-*-iso10646-1" \
    timeout 60 "$tmp/unicode" > "$tmp/unicode.got" 2>&1
  if diff -u "$HERE/unicode.out" "$tmp/unicode.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "unicode: $(cat "$tmp/diff")"; fi
else
  echo "window: the Unicode font check skipped (no /usr/share/fonts/X11/Type1/c0419bt_.pfb)"
fi
DISPLAY="127.0.0.1:$open" OKAY_WINDOW_FONT="-nobody-no-such-font-iso10646-1" timeout 60 "$tmp/unicode" > "$tmp/unicode.got" 2>&1
if diff -u "$HERE/unicode_fallback.out" "$tmp/unicode.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "unicode fallback: $(cat "$tmp/diff")"; fi

# the text editor, as its own program, driven from outside
ROOT="$(cd "$HERE/../../../.." && pwd)"
"$OK" build "$ROOT/examples/okayscript_desktop/text_editor/text_editor.okay" -o "$tmp/text_editor" > "$tmp/editor.build" 2>&1 || bad "the text editor does not build: $(head -n 3 "$tmp/editor.build")"
SCREEN=800x600 start_x big -ac
if [[ -z "$big" ]]; then bad "Xvfb 800x600 did not start: $(head -n 3 "$tmp/xvfb.big.log")"; else
  mkdir -p "$tmp/edit"
  printf 'Hello\nworld\n' > "$tmp/edit/hello.txt"
  (cd "$tmp/edit" && DISPLAY="127.0.0.1:$big" timeout 120 "$tmp/text_editor" > "$tmp/editor.log" 2>&1; echo "exit $?" >> "$tmp/editor.log") &
  editor=$!
  DISPLAY="127.0.0.1:$big" timeout 120 "$tmp/editor_driver" "$tmp/edit" > "$tmp/driver.got" 2>&1
  wait "$editor"
  if diff -u "$HERE/editor_driver.out" "$tmp/driver.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "text editor: $(cat "$tmp/diff")"; fi
  if [[ "$(cat "$tmp/editor.log")" == "exit 0" ]]; then checks=$((checks + 1)); else bad "text editor: $(cat "$tmp/editor.log")"; fi
  if [[ "$(cat "$tmp/edit/copy.txt" 2> /dev/null)" == $'Hello\nworld\nmore text\nline 3 TYPED\nworld' ]]; then
    checks=$((checks + 1)); else bad "text editor: copy.txt is '$(cat "$tmp/edit/copy.txt" 2>&1)'"; fi
fi

# a display number whose TCP port nothing listens on
free=$(free_number 400 2> /dev/null || true)
[[ -n "$free" ]] || free=$(free_number 90)
timeout 60 "$tmp/errors" ":$free" > "$tmp/errors.got" 2>&1
sed "s/NUMBER/$free/g; s/PORT/$((6000 + free))/g" "$HERE/errors.out" > "$tmp/errors.want"
if diff -u "$tmp/errors.want" "$tmp/errors.got" > "$tmp/diff"; then checks=$((checks + 1)); else bad "errors: $(cat "$tmp/diff")"; fi

# MIT-MAGIC-COOKIE-1: an authority file (family 0xffff "any", address "", the display number, the name, 16 bytes)
python3 -I - "$tmp" << 'PY'
import struct, sys
def entry(number, cookie):
    out = struct.pack(">H", 0xffff)
    for part in (b"", number, b"MIT-MAGIC-COOKIE-1", cookie):
        out += struct.pack(">H", len(part)) + part
    return out
d = sys.argv[1]
open(d + "/good.auth", "wb").write(entry(b"", bytes(range(16))))
open(d + "/wrong.auth", "wb").write(entry(b"", bytes(range(16, 32))))
PY
start_x locked -auth "$tmp/good.auth"
got=$(DISPLAY="127.0.0.1:$locked" XAUTHORITY="$tmp/good.auth" timeout 30 "$tmp/auth" 2>&1)
if [[ "$got" == "opened 320x200" ]]; then checks=$((checks + 1)); else bad "the right cookie: $got"; fi
got=$(DISPLAY="127.0.0.1:$locked" XAUTHORITY="$tmp/wrong.auth" timeout 30 "$tmp/auth" 2>&1)
if [[ "$got" == "the window server refused the connection: "* ]]; then checks=$((checks + 1)); else bad "a wrong cookie: $got"; fi
got=$(DISPLAY="127.0.0.1:$locked" XAUTHORITY="$tmp/none.auth" HOME="$tmp" timeout 30 "$tmp/auth" 2>&1)
if [[ "$got" == "the window server refused the connection: "* ]]; then checks=$((checks + 1)); else bad "no cookie: $got"; fi

echo "window: $checks checks"
exit $fail
