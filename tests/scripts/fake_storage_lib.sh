# Source me (the publisher tests): start tests/scripts/fake_storage.py on loopback.
#   start_fake_storage <work dir> <key> : objects under <work dir>/store, requests logged to <work dir>/requests.log; sets SERVER_PID and
#   exports SUPABASE_URL (http://127.0.0.1:<port>). Exits the test when the server does not start. The caller kills SERVER_PID.
start_fake_storage() {
    python3 -I "$(dirname "${BASH_SOURCE[0]}")/fake_storage.py" --root "$1/store" --log "$1/requests.log" --key "$2" --port-file "$1/port" &
    SERVER_PID=$!
    local _
    for _ in $(seq 1 100); do [ -s "$1/port" ] && break; sleep 0.1; done
    [ -s "$1/port" ] || { echo "FAIL: the fake storage server did not start"; exit 1; }
    export SUPABASE_URL="http://127.0.0.1:$(cat "$1/port")"
}
