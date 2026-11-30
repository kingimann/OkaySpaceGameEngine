#!/usr/bin/env bash
# docs/sql/gateway.sql and docs/sql/gateway_lockdown.sql (OkayGateway) against a LOCAL, throwaway Postgres: never
# Supabase or any live database. tests/sql/supabase_stub.sql and tests/sql/storage_stub.sql stand in for what Supabase
# provides; then every docs/sql file the project has, in the documented order, gateway.sql twice (it must be
# idempotent), and tests/sql/test_gateway.sql. Then rollout step 3: gateway_lockdown.sql twice and
# tests/sql/test_gateway_lockdown.sql. Last, admin.sql run again after the lockdown must show up in gw_rls_audit().
#
#   OKAY_SQL_TEST_PGHOST=/var/run/postgresql OKAY_SQL_TEST_PGPORT=5432 bash tests/scripts/test_gateway_sql.sh
#
# PGHOST must be a unix-socket directory or localhost; the script creates and drops its own database
# (okay_gateway_sqltest). Skipped (exit 77) when unset. Shared steps: tests/scripts/sql_test_lib.sh.
set -uo pipefail
source "$(dirname "$0")/sql_test_lib.sh"
sqltest_begin gateway_sql okay_gateway_sqltest
for f in tests/sql/supabase_stub.sql tests/sql/storage_stub.sql docs/sql/social.sql docs/sql/profile_showcase.sql \
         docs/sql/profile_extras.sql docs/sql/forum_sections.sql docs/sql/follows.sql docs/sql/group_chats.sql \
         docs/sql/admin.sql docs/sql/anticheat.sql docs/sql/anticheat_bans.sql docs/sql/anticheat_incidents.sql \
         docs/sql/app_config.sql docs/sql/blocks.sql docs/sql/chat_extras.sql docs/sql/chat_invites.sql docs/sql/chat_media.sql \
         docs/sql/chat_receipts.sql docs/sql/cloud_saves.sql docs/sql/leaderboards.sql docs/sql/crash_reports.sql \
         docs/sql/game_servers.sql docs/sql/matches.sql docs/sql/matchmaking.sql docs/sql/member_moderation.sql \
         docs/sql/official_game_admin.sql docs/sql/parties.sql docs/sql/public_names.sql docs/sql/reactions_privacy.sql \
         docs/sql/reports.sql docs/sql/gateway.sql docs/sql/gateway.sql; do
    sqltest_load -f "$REPO/$f"
done
sqltest_checks 200 -f "$REPO/tests/sql/test_gateway.sql"
sqltest_load -f "$REPO/docs/sql/gateway_lockdown.sql"
sqltest_load -f "$REPO/docs/sql/gateway_lockdown.sql"
sqltest_checks 14 -f "$REPO/tests/sql/test_gateway_lockdown.sql"
# admin.sql run again after the lockdown puts the client write rules back: the audit must say so
sqltest_load -f "$REPO/docs/sql/admin.sql"
found=$("${PSQL[@]}" -d "$SQLTEST_DB" -At -c "set role service_role; select count(*) from public.gw_rls_audit() where kind = 'policy'" | tail -1)
if [ "${found:-0}" -lt 3 ]; then echo "gateway_sql: FAIL: the audit did not notice admin.sql putting client write rules back (found $found)"; exit 1; fi
echo "gateway_sql: the audit reports $found client write rules put back by admin.sql after the lockdown (expected)"
