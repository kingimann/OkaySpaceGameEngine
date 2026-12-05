#!/bin/sh
# OkayInput's watchdog as a real process (okayinputapp/Watchdog.hpp, stage 7). A stand-in for the app (a `sleep`) is
# watched; it is killed while the held file lists Space, A and the left mouse button; the watchdog must release all three
# (the Linux build prints them through the fake sink) and remove the file. Then a clean exit: no held file, nothing sent.
#   watchdog_process.sh <okay-input program> <scratch folder>
set -u
app="$1"
dir="$2"
rm -rf "$dir"
mkdir -p "$dir" || exit 1
fail() { echo "FAIL: $*"; cat "$dir"/out*.txt 2>/dev/null; exit 1; }

# 1. Killed with keys held.
sleep 30 &
pid=$!
printf 'okayinput-held 1\nkeys 20 61\nbuttons 1\n' > "$dir/held-$pid.txt"
"$app" --watchdog "$pid" "$dir/held-$pid.txt" > "$dir/out1.txt" 2>&1 &
wd=$!
sleep 0.3
kill -0 "$wd" 2>/dev/null || fail "the watchdog ended while the app was still running"
kill -9 "$pid"
wait "$pid" 2>/dev/null
i=0
while kill -0 "$wd" 2>/dev/null && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
kill -0 "$wd" 2>/dev/null && { kill "$wd"; fail "the watchdog did not end after the app was killed"; }
wait "$wd" || fail "the watchdog's exit code was not 0"
grep -q "would send: key up space" "$dir/out1.txt" || fail "Space was not released"
grep -q "would send: key up a" "$dir/out1.txt" || fail "A was not released"
grep -q "would send: button up left" "$dir/out1.txt" || fail "the left button was not released"
grep -q "released 3 key(s) and button(s)" "$dir/out1.txt" || fail "no summary line"
[ -e "$dir/held-$pid.txt" ] && fail "the held file was not removed"
grep -q "released 3" "$dir/watchdog.log" || fail "watchdog.log was not written"

# 2. A clean exit: the app removed its file before ending.
sleep 30 &
pid=$!
"$app" --watchdog "$pid" "$dir/held-$pid.txt" > "$dir/out2.txt" 2>&1 &
wd=$!
sleep 0.3
kill "$pid"
wait "$pid" 2>/dev/null
i=0
while kill -0 "$wd" 2>/dev/null && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
kill -0 "$wd" 2>/dev/null && { kill "$wd"; fail "the watchdog did not end after a clean exit"; }
grep -q "would send" "$dir/out2.txt" && fail "something was sent after a clean exit"
grep -q "closed normally" "$dir/out2.txt" || fail "no clean-exit line"

# 3. Bad arguments.
"$app" --watchdog 12 > "$dir/out3.txt" 2>&1 && fail "bad watchdog arguments were accepted"

rm -rf "$dir"
echo "watchdog process: 3 cases passed"
exit 0
