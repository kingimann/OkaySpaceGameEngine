# Source me: the bucket settings the release publishers share (scripts/publish-supabase.sh, publish-supabase-dev.sh,
# publish-supabase-downloads.sh). Never prints a key. Written from Supabase Storage's public API reference ("Update bucket":
# PUT /storage/v1/bucket/<id> with the bucket's settings as JSON); no SDK.
#
#   okay_raise_bucket_limit <project url> <bucket> <bytes> <service key>
#       sets the bucket's own file size limit (and keeps it public). 0 = the server took it; 1 = it did not (the caller warns and goes on:
#       the project-wide upload limit, set in Supabase > Settings > Storage, may still be lower, and only the owner can change that).
okay_raise_bucket_limit() {
    local code
    code=$(curl -sS -o /dev/null -w '%{http_code}' --max-time 60 -X PUT "$1/storage/v1/bucket/$2" \
        -H "Authorization: Bearer $4" -H "apikey: $4" -H "Content-Type: application/json" \
        -d "{\"id\":\"$2\",\"name\":\"$2\",\"public\":true,\"file_size_limit\":$3}" 2>/dev/null) || code=000
    [ "$code" = 200 ]
}
# okay_installer_refused_note <installer name> <size in bytes> : the one warning every publisher prints when the server refuses the installer
okay_installer_refused_note() {
    echo "WARNING: the server refused $1 ($(( $2 / 1048576 )) MB): raise the project's upload limit in Supabase > Settings > Storage, or the launcher offers Repair. Published without it." >&2
}
