#!/usr/bin/env bash
# The mobile app's server side (docs/sql/project_sync.sql, test_sessions.sql, notifications.sql, avatars.sql,
# workshop_platforms.sql) against a LOCAL, throwaway Postgres: never Supabase or any live database.
# tests/sql/supabase_stub.sql and storage_stub.sql stand in for what Supabase provides, then the prerequisites, each new
# file twice (they must be idempotent), notifications.sql once more after test_sessions.sql (its test-session triggers),
# and tests/sql/test_mobile_backend.sql.
#
#   OKAY_SQL_TEST_PGHOST=/var/run/postgresql OKAY_SQL_TEST_PGPORT=5432 bash tests/scripts/test_mobile_backend_sql.sh
#
# Skipped (exit 77) when OKAY_SQL_TEST_PGHOST is unset. Shared steps: tests/scripts/sql_test_lib.sh.
set -uo pipefail
source "$(dirname "$0")/sql_test_lib.sh"
sqltest_begin mobile_backend_sql okay_mb_sqltest
for f in tests/sql/supabase_stub.sql tests/sql/storage_stub.sql docs/sql/social.sql docs/sql/profile_showcase.sql \
         docs/sql/profile_extras.sql docs/sql/forum_sections.sql docs/sql/follows.sql docs/sql/group_chats.sql \
         docs/sql/admin.sql docs/sql/blocks.sql docs/sql/chat_invites.sql \
         docs/sql/notifications.sql \
         docs/sql/project_sync.sql docs/sql/project_sync.sql docs/sql/test_sessions.sql docs/sql/test_sessions.sql \
         docs/sql/notifications.sql docs/sql/notifications.sql docs/sql/avatars.sql docs/sql/avatars.sql \
         docs/sql/workshop_platforms.sql docs/sql/workshop_platforms.sql; do
    sqltest_load -f "$REPO/$f"
done
sqltest_checks 120 -f "$REPO/tests/sql/test_mobile_backend.sql"
