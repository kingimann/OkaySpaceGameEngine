# Source me from a test's stub `curl` (a fake on PATH, so a publish script's requests never leave the machine):
#   . "$CURL_STUB_ARGS"; curl_stub_parse "$@"
# sets out (-o), fmt (-w), data (-d / --data-binary), method (-X, default GET) and url (the query string cut off); other options are skipped.
curl_stub_parse() {
    out="" fmt="" data="" method=GET url=""
    while [ $# -gt 0 ]; do
        case "$1" in
            -o) out="$2"; shift ;;
            -w) fmt="$2"; shift ;;
            -d|--data-binary) data="$2"; shift ;;
            -X) method="$2"; shift ;;
            -H|--retry|--max-time) shift ;;
            -*) ;;
            *) url="${1%%\?*}" ;;
        esac
        shift
    done
}
