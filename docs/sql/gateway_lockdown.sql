-- OkayGateway rollout step 3 of 3 (docs/online/okay_gateway.md, "Rollout order"): take away the direct table writes
-- that admin actions used, so they go ONLY through the gateway's admin routes (gw_admin_* in gateway.sql, which re-check
-- the permission and rank in the database and log every action). Run it only after a released launcher sends these
-- actions to the gateway (the release that carries engine/include/okay/Platform/Admin.hpp's gateway path) and the old
-- launchers have had time to update: an older launcher's Admin page can no longer ban, unban, change roles, verify or
-- change free settings once this has run (its reads keep working). Run after gateway.sql. Safe to run more than once.
-- To undo it, run admin.sql, forum_sections.sql and app_config.sql again (they put the client write rules back).
--
-- What changes:
--   * site_bans          players and staff may still READ (their own ban; users.read holders all); no client writes.
--   * profile_badges     readable by everyone as before; no client writes (roles change through the gateway).
--   * profiles           a player still edits their own profile; the "staff verify players" policy goes (verification
--                        goes through the gateway).
--   * app_config         readable by everyone as before; no client writes (free keys through the gateway; controlled keys
--                        were already only through admin_set_config).
-- The service role and SECURITY DEFINER functions are not affected by row-level security, so the gateway keeps working.
-- Written for OkaySpace from the PostgreSQL row security documentation; no outside code.

do $$
begin
  if to_regprocedure('public.gw_admin_ban(uuid, uuid, text, integer, uuid, inet)') is null then
    raise exception 'Run docs/sql/gateway.sql first: without the gateway''s admin functions nobody could ban or change roles';
  end if;
end $$;

drop policy if exists "ban players" on public.site_bans;
drop policy if exists "edit bans"   on public.site_bans;
drop policy if exists "unban"       on public.site_bans;
revoke insert, update, delete, truncate on public.site_bans from anon, authenticated;

drop policy if exists "staff award badges"  on public.profile_badges;
drop policy if exists "staff remove badges" on public.profile_badges;
revoke insert, update, delete, truncate on public.profile_badges from anon, authenticated;

drop policy if exists "staff verify players" on public.profiles;

drop policy if exists "app_config admin insert" on public.app_config;
drop policy if exists "app_config admin update" on public.app_config;
drop policy if exists "app_config admin delete" on public.app_config;
revoke insert, update, delete, truncate on public.app_config from anon, authenticated;

-- Remember that it ran, so gw_rls_audit() can report a later re-run of admin.sql that put the client write rules back.
insert into public.app_config (key, value) values ('gateway.lockdown', 'on') on conflict (key) do update set value = 'on';
