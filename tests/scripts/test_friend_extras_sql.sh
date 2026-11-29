#!/usr/bin/env bash
# docs/sql/friend_extras.sql (mutual_friend_count) against a LOCAL, throwaway Postgres: never Supabase or any live
# database.
#
#   OKAY_SQL_TEST_PGHOST=/var/run/postgresql bash tests/scripts/test_friend_extras_sql.sh
#
# Skipped (exit 77) unless OKAY_SQL_TEST_PGHOST names a local Postgres. The file is loaded twice: it must be
# idempotent. Shared steps: sql_test_lib.sh.
set -uo pipefail
source "$(dirname "$0")/sql_test_lib.sh"
sqltest_begin friend_extras_sql okay_fe_sqltest
for f in tests/sql/supabase_stub.sql docs/sql/social.sql docs/sql/friend_extras.sql docs/sql/friend_extras.sql; do
    sqltest_load -f "$REPO/$f"
done
sqltest_checks 8 -f "$REPO/tests/sql/test_friend_extras.sql"
