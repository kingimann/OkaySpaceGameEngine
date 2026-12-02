#!/usr/bin/env bash
# docs/sql/forum_edits.sql (authors edit their own forum posts and replies)
# against a LOCAL, throwaway Postgres: never Supabase or any live database.
# tests/sql/supabase_stub.sql stands in for what Supabase provides, then the
# prerequisites (social.sql, the profile files, forum_sections.sql, admin.sql,
# public_names.sql), forum_edits.sql twice (it must be idempotent), and
# tests/sql/test_forum_edits.sql.
#
#   OKAY_SQL_TEST_PGHOST=/var/run/postgresql OKAY_SQL_TEST_PGPORT=5432 bash tests/scripts/test_forum_edits_sql.sh
#
# Makes and drops its own database (okay_fe_sqltest). Skipped (exit 77) when
# OKAY_SQL_TEST_PGHOST is unset. Shared steps: tests/scripts/sql_test_lib.sh.
set -uo pipefail
source "$(dirname "$0")/sql_test_lib.sh"
sqltest_begin forum_edits_sql okay_fe_sqltest
for f in tests/sql/supabase_stub.sql docs/sql/social.sql docs/sql/profile_showcase.sql docs/sql/profile_extras.sql \
         docs/sql/forum_sections.sql docs/sql/follows.sql docs/sql/group_chats.sql docs/sql/admin.sql docs/sql/blocks.sql \
         docs/sql/public_names.sql docs/sql/forum_edits.sql docs/sql/forum_edits.sql; do
    sqltest_load -f "$REPO/$f"
done
sqltest_checks 16 -f "$REPO/tests/sql/test_forum_edits.sql"
