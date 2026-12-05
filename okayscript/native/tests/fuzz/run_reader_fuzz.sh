#!/usr/bin/env bash
# Fuzz the readers of okay.json, okay.dynamic and okay.binary (design note 68; CLAUDE.md rule 2b: input from outside
# is untrusted). The program is tests/run/json_fuzz.okay (which the test run runs at 1,500 rounds); this builds it with
# more rounds and other seeds, as a debug build (every index checked: a read outside the input is a panic) and with
# --release, and runs each. A panic or any exit code but 0, or a round trip that differs, is a finding.
#   tests/fuzz/run_reader_fuzz.sh [okayscript]       200,000 rounds for each of 3 seeds
#   READER_ROUNDS=20000 READER_SEEDS="1 2" tests/fuzz/run_reader_fuzz.sh
set -u
cd "$(dirname "$0")/../.."
OK="${1:-build/okayscript}"
ROUNDS="${READER_ROUNDS:-200000}"
SEEDS="${READER_SEEDS:-1 2 3}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
status=0
for seed in $SEEDS; do
  sed -e "s/^const long kRounds = 1500$/const long kRounds = $ROUNDS/" \
      -e "s/state = 88172645463325252 }/state = 88172645463325252 +% ${seed}000003 }/" tests/run/json_fuzz.okay > "$T/fuzz.okay"
  if ! grep -q "kRounds = $ROUNDS" "$T/fuzz.okay"; then echo "FAIL: json_fuzz.okay no longer has its kRounds line"; exit 1; fi
  for flags in "" "--release"; do
    # shellcheck disable=SC2086
    if ! "$OK" build "$T/fuzz.okay" -o "$T/fuzz" $flags; then echo "FAIL: build (seed $seed $flags)"; status=1; continue; fi
    if ! "$T/fuzz" > "$T/out" 2> "$T/err"; then
      echo "FAIL: seed $seed $flags: exit code $?"; cat "$T/err"; status=1; continue
    fi
    if [[ "$(sed -n '5p;10p;11p' "$T/out" | tr '\n' ' ')" != "0 0 0 " ]]; then
      echo "FAIL: seed $seed $flags: a round trip differs or memory was left"; cat "$T/out"; status=1; continue
    fi
    echo "ok seed $seed ${flags:-debug}: $(sed -n '2,4p;7,9p' "$T/out" | tr '\n' ' ')"
  done
done
exit $status
