-- LOCAL test of docs/sql/anticheat_bans.sql (address bans, fuzzy device bans, ac_ban_check). Runs after
-- tests/sql/test_anticheat.sql in the same throwaway database (its t.* helpers and users are reused).
-- Each check prints "PASS <name>" or "FAIL <name>: <why>" as a WARNING.
\set QUIET on
set client_min_messages = warning;
reset role;
select set_config('request.jwt.claims', '', false);
insert into auth.users (id, email) values
  ('00000000-0000-0000-0000-0000000001a1', 'ipcheater@x'),
  ('00000000-0000-0000-0000-0000000001a2', 'devcheater@x'),
  ('00000000-0000-0000-0000-0000000001a3', 'clean@x');

-- The fuzzy rule.
do $$
declare g text := repeat('1', 32); v text := repeat('2', 32); c text := repeat('3', 32); o text := repeat('9', 32);
begin
  perform t.ok('device: same three parts match', public.ac_device_match(array[g, v, c], array[g, v, c]));
  perform t.ok('device: a new disk still matches (machine id the same)', public.ac_device_match(array[g, v, c], array[g, o, c]));
  perform t.ok('device: a new machine id but same disk and CPU matches (two of three)', public.ac_device_match(array[g, v, c], array[o, v, c]));
  perform t.ok('device: only the CPU the same does not match', not public.ac_device_match(array[g, v, c], array[o, o, c]));
  perform t.ok('device: empty parts never count', not public.ac_device_match(array['', v, ''], array['', v, '']));
  perform t.ok('device: a raw serial is not a valid part', not public.ac_valid_hw_parts(array['C:-1234-ABCD', '', '']));
  perform t.ok('device: a CPU alone is not an id', not public.ac_valid_hw_parts(array['', '', c]));
end $$;

-- An admin bans an address range, a single IPv6 address and a device.
select t.as_user('00000000-0000-0000-0000-00000000000a');
set role authenticated;
insert into public.ac_ip_bans (net, reason) values ('198.51.100.0/24', 'cheat farm');
insert into public.ac_ip_bans (net, reason, until) values ('2001:db8:abcd::/48', 'v6 range', null);
insert into public.ac_ip_bans (net, reason, until) values ('203.0.113.7/32', 'lifted later', now() + interval '1 hour');
insert into public.ac_bans (hw_parts, reason) values (array[repeat('a', 32), repeat('b', 32), repeat('c', 32)], 'aimbot (device)');
do $$
declare r jsonb; refused boolean := false;
begin
  r := public.ac_ban_check(null, null, null, array['198.51.100.77']);
  perform t.ok('ip: an address in a banned IPv4 range is banned', (r->>'banned')::boolean and r->>'kind' = 'address' and r->>'reason' = 'cheat farm', r::text);
  perform t.ok('ip: the default address ban is timed (7 days)', (r->>'until')::timestamptz between now() + interval '6 days' and now() + interval '8 days', r::text);
  r := public.ac_ban_check(null, null, null, array['198.51.101.1']);
  perform t.ok('ip: an address next to the range is not', not (r->>'banned')::boolean, r::text);
  r := public.ac_ban_check(null, null, null, array['2001:db8:abcd:12::5']);
  perform t.ok('ip: an IPv6 address in a banned /48 is banned', (r->>'banned')::boolean and r->'until' = 'null'::jsonb, r::text);
  r := public.ac_ban_check(null, null, null, array['2001:db8:abce::5']);
  perform t.ok('ip: an IPv6 address outside it is not', not (r->>'banned')::boolean, r::text);
  r := public.ac_ban_check(null, null, null, array['not an ip', '10.0.0.1', '198.51.100.9']);
  perform t.ok('ip: a fake first address does not hide the real one', (r->>'banned')::boolean, r::text);
  begin insert into public.ac_ip_bans (net, reason) values ('0.0.0.0/0', 'everyone'); exception when check_violation then refused := true; end;
  perform t.ok('ip: banning the whole internet is refused', refused);
  r := public.ac_ban_check(null, null, array[repeat('a', 32), repeat('0', 32), repeat('c', 32)], null);
  perform t.ok('device: a ban holds after a new disk', (r->>'banned')::boolean and r->>'kind' = 'machine' and r->>'reason' = 'aimbot (device)', r::text);
  r := public.ac_ban_check(null, null, array[repeat('d', 32), repeat('0', 32), repeat('c', 32)], null);
  perform t.ok('device: another machine with the same CPU is not banned', not (r->>'banned')::boolean, r::text);
  r := public.ac_ban_check('00000000-0000-0000-0000-0000000001a3', null, null, array['192.0.2.1']);
  perform t.ok('account: a clean account on a clean address is not banned', not (r->>'banned')::boolean, r::text);
end $$;

-- Lifting, expiry and the account ban with its reason and end time.
update public.ac_ip_bans set lifted = true, lift_reason = 'shared cafe' where net = '203.0.113.7/32';
insert into public.ac_bans (user_id, reason, until) values ('00000000-0000-0000-0000-0000000001a1', 'speed hack', now() + interval '2 hours');
do $$
declare r jsonb;
begin
  r := public.ac_ban_check(null, null, null, array['203.0.113.7']);
  perform t.ok('ip: a lifted address ban no longer applies', not (r->>'banned')::boolean, r::text);
  r := public.ac_ban_check('00000000-0000-0000-0000-0000000001a1', null, null, null);
  perform t.ok('account: a timed account ban answers with its reason and end', (r->>'banned')::boolean and r->>'kind' = 'account'
               and r->>'reason' = 'speed hack' and (r->>'until')::timestamptz > now(), r::text);
end $$;
reset role;
select set_config('request.jwt.claims', '', false);
update public.ac_ip_bans set until = now() - interval '1 minute' where net = '198.51.100.0/24';   -- (the SQL editor can backdate)
do $$
declare r jsonb;
begin
  r := public.ac_ban_check(null, null, null, array['198.51.100.77']);
  perform t.ok('ip: an expired address ban no longer applies', not (r->>'banned')::boolean, r::text);
  perform t.ok('audit: address bans are in ac_audit', (select count(*) from public.ac_audit where table_name = 'ac_ip_bans') >= 4);
end $$;

-- Who may read and check.
select t.as_user('00000000-0000-0000-0000-0000000001a3');
set role authenticated;
do $$
declare n int; refused boolean := false;
begin
  select count(*) into n from public.ac_ip_bans;
  perform t.ok('rls: a player can not read the address bans', n = 0, n::text);
  begin perform public.ac_ban_check(null, null, null, array['198.51.100.1']); exception when insufficient_privilege then refused := true; end;
  perform t.ok('rls: a player can not call ac_ban_check', refused);
  refused := false;
  begin insert into public.ac_ip_bans (net, reason) values ('192.0.2.0/24', 'me'); exception when insufficient_privilege then refused := true; end;
  perform t.ok('rls: a player can not add an address ban', refused);
end $$;
reset role;
select t.as_service();
set role service_role;
do $$
declare r jsonb;
begin
  r := public.ac_ban_check(null, null, array[repeat('a', 32), repeat('b', 32), repeat('c', 32)], null);
  perform t.ok('service key: the ticket function can check', (r->>'banned')::boolean, r::text);
end $$;
reset role;

-- An admin deletes their account: the delete-account Edge function (service key) clears banned_by on the bans they issued
-- (supabase/functions/delete-account, steps ac_bans.banned_by and ac_ip_bans.banned_by). The bans stay; only the link to
-- the admin goes. The guards used to put the old value back on every update, so the clear did nothing.
select t.as_service();
set role service_role;
update public.ac_ip_bans set banned_by = null where banned_by = '00000000-0000-0000-0000-00000000000a';
update public.ac_bans set banned_by = null where banned_by = '00000000-0000-0000-0000-00000000000a';
reset role;
select set_config('request.jwt.claims', '', false);
do $$
begin
  perform t.ok('delete account: the service key clears banned_by on address bans',
               not exists (select 1 from public.ac_ip_bans where banned_by = '00000000-0000-0000-0000-00000000000a'));
  perform t.ok('delete account: the service key clears banned_by on account and device bans',
               not exists (select 1 from public.ac_bans where banned_by = '00000000-0000-0000-0000-00000000000a'));
  perform t.ok('delete account: the address bans themselves stay', (select count(*) from public.ac_ip_bans) >= 3);
  perform t.ok('delete account: a ban on the device stays, still in force',
               (public.ac_ban_check(null, null, array[repeat('a', 32), repeat('b', 32), repeat('c', 32)], null)->>'banned')::boolean);
end $$;
-- An admin still can not rewrite who issued a ban.
select t.as_user('00000000-0000-0000-0000-00000000000a');
set role authenticated;
update public.ac_ip_bans set banned_by = '00000000-0000-0000-0000-0000000001a3' where net = '2001:db8:abcd::/48';
reset role;
select set_config('request.jwt.claims', '', false);
do $$
begin
  perform t.ok('delete account: an admin can not set banned_by on an address ban',
               (select banned_by from public.ac_ip_bans where net = '2001:db8:abcd::/48') is null);
end $$;
