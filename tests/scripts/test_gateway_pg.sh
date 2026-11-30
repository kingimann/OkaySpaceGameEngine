#!/usr/bin/env bash
# OkayGateway end to end against a LOCAL, throwaway Postgres (never Supabase or any live database): the gateway's
# TypeScript (supabase/functions/okay-gateway) with every database call going to the real docs/sql files through psql.
# Makes its own database (okay_gateway_pgtest) with the same files as test_gateway_sql.sh, then runs gateway_pg_test.ts
# with Node 22+ (or Deno when OKAY_DENO points at one).
#
#   OKAY_SQL_TEST_PGHOST=/var/run/postgresql bash tests/scripts/test_gateway_pg.sh
#
# Skipped (exit 77) without OKAY_SQL_TEST_PGHOST, psql or Node 22+.
set -uo pipefail
source "$(dirname "$0")/sql_test_lib.sh"
sqltest_begin gateway_pg okay_gateway_pgtest
for f in tests/sql/supabase_stub.sql tests/sql/storage_stub.sql docs/sql/social.sql docs/sql/profile_showcase.sql \
         docs/sql/profile_extras.sql docs/sql/forum_sections.sql docs/sql/follows.sql docs/sql/group_chats.sql \
         docs/sql/admin.sql docs/sql/anticheat.sql docs/sql/anticheat_bans.sql docs/sql/app_config.sql \
         docs/sql/leaderboards.sql docs/sql/game_servers.sql docs/sql/gateway.sql; do
    sqltest_load -f "$REPO/$f"
done
export OKAY_GW_PG_DB="$SQLTEST_DB" OKAY_SQL_TEST_PGHOST OKAY_SQL_TEST_PGPORT="${OKAY_SQL_TEST_PGPORT:-5432}" OKAY_SQL_TEST_PGUSER="${OKAY_SQL_TEST_PGUSER:-postgres}"
cd "$REPO/supabase/functions/okay-gateway" || exit 1
if [ -n "${OKAY_DENO:-}" ]; then
    "$OKAY_DENO" test --allow-all gateway_pg_test.ts; exit $?
fi
command -v node >/dev/null || { echo "gateway_pg: skipped (no node)"; exit 77; }
major=$(node -p 'process.versions.node.split(".")[0]')
if [ "$major" -lt 22 ]; then echo "gateway_pg: skipped (Node $major; needs 22+)"; exit 77; fi
node --experimental-strip-types --test gateway_pg_test.ts
