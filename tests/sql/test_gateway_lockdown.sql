-- LOCAL test of docs/sql/gateway_lockdown.sql (OkayGateway rollout step 3), run after test_gateway.sql on the same
-- database with gateway_lockdown.sql loaded twice. Admin actions now go ONLY through the gateway's functions.
\set QUIET on
set client_min_messages = warning;
reset role;
\set A '00000000-0000-0000-0000-0000000000a1'
\set C '00000000-0000-0000-0000-0000000000c3'
\set D '00000000-0000-0000-0000-0000000000d4'
\set OW '00000000-0000-0000-0000-0000000000f1'
\set AD '00000000-0000-0000-0000-0000000000f2'
\set ST '00000000-0000-0000-0000-0000000000f3'
\set MO '00000000-0000-0000-0000-0000000000f4'

select t.as_user(:'MO'); set role authenticated;
select t.ok('lockdown: a moderator can no longer ban directly', t.try(format($q$insert into public.site_bans (user_id, reason) values (%L, 'direct')$q$, :'D')) like '42501:%');
reset role;
select t.as_user(:'OW'); set role authenticated;
select t.ok('lockdown: not even the owner bans directly', t.try(format($q$insert into public.site_bans (user_id, reason) values (%L, 'direct')$q$, :'D')) like '42501:%');
select t.ok('lockdown: the owner cannot unban directly', t.try($q$delete from public.site_bans$q$) like '42501:%');
select t.ok('lockdown: the owner cannot give badges directly', t.try(format($q$insert into public.profile_badges (owner, badge) values (%L, 'beta')$q$, :'D')) like '42501:%');
select t.ok('lockdown: the owner cannot change settings directly', t.try($q$update public.app_config set value = 'x' where key = 'voice_relay'$q$) like '42501:%');
select t.ok('lockdown: reads still work (badges, settings)', t.cnt('select * from public.profile_badges') > 0 and t.cnt('select * from public.app_config') > 0);
reset role;
select t.as_user(:'ST'); set role authenticated;
select t.ok('lockdown: staff can no longer verify directly (no rows change)',
  t.try(format($q$update public.profiles set verified = true where id = %L$q$, :'C')) = 'ok');
reset role;
select t.ok('…carol is still not verified', not (select verified from public.profiles where id = :'C'));
select t.as_user(:'A'); set role authenticated;
select t.ok('lockdown: a player still edits their own profile', t.try(format($q$update public.profiles set bio = 'still mine' where id = %L$q$, :'A')) = 'ok');
select t.ok('lockdown: a player still reads their own ban state', t.try('select * from public.site_bans') = 'ok');
reset role;
select t.ok('…alice''s bio changed', (select bio from public.profiles where id = :'A') = 'still mine');

select t.as_service(); set role service_role;
select t.ok('lockdown: the gateway still bans (service role, checked function)', public.gw_admin_ban(:'MO', :'D', 'through the gateway', 1, null, null) = 'ok');
select t.ok('lockdown: the gateway still verifies', public.gw_admin_set_verified(:'ST', :'C', true, null, null) = 'ok');
select t.ok('lockdown: the gateway still sets a free setting', public.gw_admin_set_config(:'AD', 'voice_relay', 'relay2.example.test:7777', null, null) = 'ok');
select t.ok('lockdown: the audit is clean', t.cnt('select * from public.gw_rls_audit()') = 0,
  (select string_agg(kind || ' ' || name || ': ' || problem, '; ') from public.gw_rls_audit()));
reset role;
