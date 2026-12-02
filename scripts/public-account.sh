# Source me: reads config/public-account.json (docs/online/accounts.md). Plain sed, no jq. Never prints a value.
#   okay_public_account url|key    prints the value (empty if the file or the field is missing)
okay_public_account() {
    local f="${OKAY_PUBLIC_ACCOUNT_FILE:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/config/public-account.json}"
    [ -f "$f" ] || return 0
    sed -n -E 's/^[[:space:]]*"'"$1"'"[[:space:]]*:[[:space:]]*"([^"]*)".*/\1/p' "$f" | head -n1
}
# okay_publish_url : the project a publisher writes to: SUPABASE_URL, else OKAY_DEFAULT_ACCOUNT_URL, else this file's url, without a
#   trailing '/' (publish-supabase-downloads.sh, publish-app-build.sh).
okay_publish_url() {
    local u="${SUPABASE_URL:-${OKAY_DEFAULT_ACCOUNT_URL:-$(okay_public_account url)}}"
    printf '%s' "${u%/}"
}
