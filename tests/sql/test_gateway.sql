-- LOCAL test of docs/sql/gateway.sql and docs/sql/gateway_lockdown.sql (OkayGateway, docs/online/okay_gateway.md).
-- Each check prints "PASS <name>" or "FAIL <name>: <why>" as a WARNING. Players: alice (A), bob (B), carol (C), dave (D)
-- from four_players.sql, plus an owner, an admin, a staff member and a moderator. Only made-up values.
-- Every "cannot" check talks to the tables and functions DIRECTLY, as a client with the public key would, to show the
-- rules hold without the gateway in front.
\ir four_players.sql

reset role;
\set OW '00000000-0000-0000-0000-0000000000f1'
\set AD '00000000-0000-0000-0000-0000000000f2'
\set ST '00000000-0000-0000-0000-0000000000f3'
\set MO '00000000-0000-0000-0000-0000000000f4'
\set DV '00000000-0000-0000-0000-0000000000f5'
insert into auth.users (id, email) values (:'OW', 'own@x'), (:'AD', 'adm@x'), (:'ST', 'stf@x'), (:'MO', 'mod@x'), (:'DV', 'dev@x');
update public.profiles set username = split_part((select email from auth.users u where u.id = profiles.id), '@', 1)
 where id in (:'OW', :'AD', :'ST', :'MO', :'DV');
insert into public.profile_badges (owner, badge) values (:'OW', 'owner'), (:'AD', 'admin'), (:'ST', 'staff'), (:'MO', 'moderator'),
  (:'DV', 'developer');
\set H1 '1111111111111111111111111111111111111111111111111111111111111111'
\set H2 '2222222222222222222222222222222222222222222222222222222222222222'

-- =============================================================================
-- 1. The gateway's own tables: no client reaches them (anon, a player, a developer, an admin)
-- =============================================================================
select t.as_service(); set role service_role;
select t.ok('service role creates a developer key',
  (public.gw_key_create(:'DV', 'aaaaaaaaaaaa', :'H1', 'site', array['leaderboards.read'], 30) ->> 'ok')::boolean);
reset role;

create or replace function pg_temp.client_blocked(who text) returns void language plpgsql as $$
declare tbl text;
begin
  foreach tbl in array array['gw_api_keys', 'gw_scopes', 'gw_rate_buckets', 'gw_nonces', 'gw_security_log', 'gw_incidents'] loop
    perform t.ok(who || ' cannot read ' || tbl, t.try(format('select * from public.%I', tbl)) like '42501:%', 'read was allowed');
    perform t.ok(who || ' cannot delete from ' || tbl, t.try(format('delete from public.%I', tbl)) like '42501:%');
  end loop;
  perform t.ok(who || ' cannot add an API key',
    t.try(format($q$insert into public.gw_api_keys (id, owner, name, secret_hash, scopes, expires_at)
                    values ('bbbbbbbbbbbb', %L, 'x', %L, '{leaderboards.read}', now() + interval '1 day')$q$,
                 '00000000-0000-0000-0000-0000000000a1', repeat('3', 64))) like '42501:%');
  perform t.ok(who || ' cannot revoke a key by updating it', t.try($q$update public.gw_api_keys set revoked_at = now()$q$) like '42501:%');
  perform t.ok(who || ' cannot unblock itself', t.try($q$update public.gw_rate_buckets set blocked_until = null$q$) like '42501:%');
  perform t.ok(who || ' cannot write the security log',
    t.try($q$insert into public.gw_security_log (kind) values ('key_use')$q$) like '42501:%');
  perform t.ok(who || ' cannot close an incident', t.try($q$update public.gw_incidents set status = 'closed'$q$) like '42501:%');
  -- and none of the gateway's functions
  perform t.ok(who || ' cannot look up a key hash', t.try($q$select public.gw_key_lookup('aaaaaaaaaaaa')$q$) like '42501:%');
  perform t.ok(who || ' cannot create a key through the function',
    t.try(format($q$select public.gw_key_create(%L, 'cccccccccccc', %L, 'x', '{leaderboards.read}', 30)$q$,
                 '00000000-0000-0000-0000-0000000000f5', repeat('4', 64))) like '42501:%');
  perform t.ok(who || ' cannot ban through the gateway''s admin function',
    t.try(format($q$select public.gw_admin_ban(%L, %L, 'x', 1, null, null)$q$,
                 '00000000-0000-0000-0000-0000000000f1', '00000000-0000-0000-0000-0000000000a1')) like '42501:%');
  perform t.ok(who || ' cannot take rate-limit tokens', t.try($q$select public.gw_rate_take('[]'::jsonb)$q$) like '42501:%');
  perform t.ok(who || ' cannot write log events', t.try($q$select public.gw_log('[]'::jsonb)$q$) like '42501:%');
  perform t.ok(who || ' cannot burn nonces', t.try($q$select public.gw_nonce_use('x', repeat('a', 16), 600)$q$) like '42501:%');
  perform t.ok(who || ' cannot raise or block', t.try($q$select public.gw_block('ip:1.2.3.4', 1)$q$) like '42501:%');
  perform t.ok(who || ' cannot run the audit', t.try($q$select * from public.gw_rls_audit()$q$) like '42501:%');
  perform t.ok(who || ' cannot read user state', t.try(format($q$select public.gw_user_state(%L)$q$, '00000000-0000-0000-0000-0000000000a1')) like '42501:%');
end $$;
grant execute on function pg_temp.client_blocked(text) to anon, authenticated;

select t.as_anon(); set role anon;            select pg_temp.client_blocked('anon');
reset role; select t.as_user(:'A'); set role authenticated; select pg_temp.client_blocked('a player');
reset role; select t.as_user(:'DV'); set role authenticated; select pg_temp.client_blocked('the key''s own developer');
reset role; select t.as_user(:'OW'); set role authenticated; select pg_temp.client_blocked('the owner with a session');
reset role;
select t.ok('the key is still there and unrevoked', (select revoked_at is null from public.gw_api_keys where id = 'aaaaaaaaaaaa'));

-- =============================================================================
-- 2. API keys (service role, as the gateway calls them)
-- =============================================================================
select t.as_service(); set role service_role;
select t.ok('a plain player may not hold keys', public.gw_key_create(:'A', 'dddddddddddd', :'H2', 'x', array['leaderboards.read'], 30) ->> 'error' = 'not_allowed');
select t.ok('an admin may hold keys', (public.gw_key_create(:'AD', 'eeeeeeeeeeee', :'H2', 'ops', array['servers.read'], 30) ->> 'ok')::boolean);
select t.ok('an unknown scope is refused', public.gw_key_create(:'DV', 'ffffffffffff', :'H2', 'x', array['db.write'], 30) ->> 'error' = 'bad_scope');
select t.ok('no scopes is refused', public.gw_key_create(:'DV', 'ffffffffffff', :'H2', 'x', array[]::text[], 30) ->> 'error' = 'bad_scope');
select t.ok('more than a year is refused', public.gw_key_create(:'DV', 'ffffffffffff', :'H2', 'x', array['servers.read'], 366) ->> 'error' = 'bad_days');
select t.ok('a name with a newline is refused', public.gw_key_create(:'DV', 'ffffffffffff', :'H2', E'a\nb', array['servers.read'], 3) ->> 'error' = 'bad_name');
select t.ok('a bad id is refused by the table', t.try(format($q$select public.gw_key_create(%L, 'NOT-AN-ID', %L, 'x', '{servers.read}', 3)$q$, :'DV', :'H2')) like '23514:%');
select t.ok('a non-hash is refused by the table', t.try(format($q$select public.gw_key_create(%L, 'gggggggggggg', 'plaintextsecret', 'x', '{servers.read}', 3)$q$, :'DV')) like '23514:%');
-- (an action and the check of what it wrote are two statements: a statement does not see rows its own function call added)
select public.gw_key_create(:'DV', 'hhhhhhhhhhhh', :'H2', 'dup', array['servers.read', 'servers.read', 'leaderboards.read'], 3) ->> 'ok' as r \gset
select t.ok('duplicate scopes are stored once', :'r' = 'true'
  and (select scopes = array['leaderboards.read', 'servers.read'] from public.gw_api_keys where id = 'hhhhhhhhhhhh'));
do $$ begin for i in 1..8 loop perform public.gw_key_create('00000000-0000-0000-0000-0000000000f5', lpad(i::text, 12, 'k'),
  repeat('5', 64), 'k' || i, array['servers.read'], 3); end loop; end $$;
select t.ok('at most ten active keys per developer',
  public.gw_key_create(:'DV', 'zzzzzzzzzzzz', :'H2', 'one too many', array['servers.read'], 3) ->> 'error' = 'too_many'
  and (select count(*) from public.gw_api_keys where owner = :'DV') = 10);
select t.ok('lookup gives the hash, scopes and state',
  (select k ->> 'secret_hash' = :'H1' and k -> 'scopes' = '["leaderboards.read"]'::jsonb and not (k ->> 'revoked')::boolean
          and not (k ->> 'expired')::boolean and (k ->> 'owner_allowed')::boolean
     from (select public.gw_key_lookup('aaaaaaaaaaaa') k) x));
select t.ok('lookup of an unknown key is null', public.gw_key_lookup('nnnnnnnnnnnn') is null);
select t.ok('the list never contains a hash', public.gw_key_list(:'DV')::text not like '%secret_hash%' and public.gw_key_list(:'DV')::text not like '%' || :'H1' || '%'
  and jsonb_array_length(public.gw_key_list(:'DV')) = 10);
select t.ok('another user''s key cannot be revoked (looks like no key)', public.gw_key_revoke(:'A', 'aaaaaaaaaaaa', 'mine now') = 'not_found'
  and (select revoked_at is null from public.gw_api_keys where id = 'aaaaaaaaaaaa'));
select t.ok('a player cannot revoke as an admin', public.gw_key_revoke(:'A', 'aaaaaaaaaaaa', 'x', true) = 'forbidden');
select t.ok('a moderator cannot revoke as an admin (gateway.keys is owner and admin)', public.gw_key_revoke(:'MO', 'aaaaaaaaaaaa', 'x', true) = 'forbidden');
select public.gw_key_rotate(:'DV', 'aaaaaaaaaaaa', 'rrrrrrrrrrrr', :'H2') ->> 'ok' as r \gset
select t.ok('rotate makes a new key and revokes the old one', :'r' = 'true'
  and (select revoked_at is not null and revoke_reason = 'rotated' from public.gw_api_keys where id = 'aaaaaaaaaaaa')
  and (select scopes = array['leaderboards.read'] and rotated_from = 'aaaaaaaaaaaa' and secret_hash = :'H2' from public.gw_api_keys where id = 'rrrrrrrrrrrr'));
select t.ok('a revoked key cannot be rotated again', public.gw_key_rotate(:'DV', 'aaaaaaaaaaaa', 'ssssssssssss', :'H2') ->> 'error' = 'not_active');
select t.ok('someone else cannot rotate my key', public.gw_key_rotate(:'A', 'rrrrrrrrrrrr', 'ssssssssssss', :'H2') ->> 'error' = 'not_found');
select t.ok('lookup reports a revoked key', (public.gw_key_lookup('aaaaaaaaaaaa') ->> 'revoked')::boolean);
select public.gw_key_revoke(:'DV', 'rrrrrrrrrrrr', 'leaked') as r \gset
select t.ok('the owner revokes their key', :'r' = 'ok'
  and (select revoked_at is not null and revoked_by = :'DV' from public.gw_api_keys where id = 'rrrrrrrrrrrr'));
select public.gw_key_revoke(:'AD', 'hhhhhhhhhhhh', 'abuse', true) as r \gset
select t.ok('an admin revokes any key, and it is logged', :'r' = 'ok'
  and exists (select 1 from public.admin_log where action = 'api_key_revoke' and actor = :'AD' and target = :'DV' and permission = 'gateway.keys'));
reset role;
update public.gw_api_keys set expires_at = now() - interval '1 second' where id = 'k0000000000k' or id = lpad('1', 12, 'k');
select t.as_service(); set role service_role;
select t.ok('lookup reports an expired key', (public.gw_key_lookup(lpad('1', 12, 'k')) ->> 'expired')::boolean);
reset role;
insert into public.site_bans (user_id, reason) values (:'DV', 'test');
select t.as_service(); set role service_role;
select t.ok('a banned developer''s keys stop working (owner_allowed false)', not (public.gw_key_lookup(lpad('2', 12, 'k')) ->> 'owner_allowed')::boolean);
select t.ok('a banned developer cannot make keys', public.gw_key_create(:'DV', 'yyyyyyyyyyyy', :'H2', 'x', array['servers.read'], 3) ->> 'error' = 'not_allowed');
reset role;
delete from public.site_bans where user_id = :'DV';

-- =============================================================================
-- 3. Rate limits with backoff, nonces
-- =============================================================================
select t.as_service(); set role service_role;
select t.ok('first three requests pass', (select bool_and((public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":3,"window":60}]') ->> 'allowed')::boolean) from generate_series(1, 3)));
select t.ok('the fourth is refused with a retry time of one window',
  (select r ->> 'allowed' = 'false' and (r ->> 'retry_after')::int = 60 and (r ->> 'strikes')::int = 1 and r ->> 'denied_key' = 'r|ip:203.0.113.9'
     from (select public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":3,"window":60}]') r) x));
select t.ok('while blocked, still refused (no new strike)',
  (select r ->> 'allowed' = 'false' and (r ->> 'strikes')::int = 1 from (select public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":3,"window":60}]') r) x));
reset role;
update public.gw_rate_buckets set blocked_until = now() - interval '1 second', window_start = now() - interval '2 minutes' where key = 'r|ip:203.0.113.9';
select t.as_service(); set role service_role;
select t.ok('after the block a new window starts', (select bool_and((public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":3,"window":60}]') ->> 'allowed')::boolean) from generate_series(1, 3)));
select t.ok('going over again doubles the block (backoff)',
  (select (r ->> 'retry_after')::int = 120 and (r ->> 'strikes')::int = 2 from (select public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":3,"window":60}]') r) x));
reset role;
update public.gw_rate_buckets set blocked_until = null, window_start = now() - interval '2 minutes', hits = 0 where key = 'r|ip:203.0.113.9';
select t.as_service(); set role service_role;
select t.ok('a third time: four times the window, and abusive',
  (select (r ->> 'retry_after')::int = 240 and (r ->> 'abusive')::boolean
     from (select public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":1,"window":60}]') x0, public.gw_rate_take('[{"key":"r|ip:203.0.113.9","limit":1,"window":60}]') r) x));
select public.gw_rate_take('[{"key":"r|user:x","limit":100,"window":60},{"key":"r|ip:203.0.113.9","limit":100,"window":60}]') as r \gset
select t.ok('one subject over its limit refuses the request, other keys still count',
  (:'r'::jsonb) ->> 'allowed' = 'false' and (:'r'::jsonb) ->> 'denied_key' = 'r|ip:203.0.113.9'
  and (select hits = 1 from public.gw_rate_buckets where key = 'r|user:x'));
select t.ok('an IPv6 address is one bucket however it is spelled',
  (public.gw_rate_take('[{"key":"v6|ip:2001:DB8:0::1","limit":1,"window":60}]') ->> 'allowed')::boolean
  and public.gw_rate_take('[{"key":"v6|ip:2001:db8::1","limit":1,"window":60}]') ->> 'allowed' = 'false');
select t.ok('more than 8 checks is refused', t.try($q$select public.gw_rate_take((select jsonb_agg(jsonb_build_object('key', 'k' || i, 'limit', 1, 'window', 1)) from generate_series(1, 9) i))$q$) like '22023:%');
select t.ok('a check without a limit is refused', t.try($q$select public.gw_rate_take('[{"key":"k","window":1}]')$q$) like '22023:%');
select t.ok('gw_block blocks the global bucket',
  t.try($q$select public.gw_block('ip:198.51.100.4', 900)$q$) = 'ok'
  and public.gw_rate_take('[{"key":"*|ip:198.51.100.4","limit":1000,"window":60}]') ->> 'allowed' = 'false');

select t.ok('a nonce is accepted once', public.gw_nonce_use('relay', 'nonce-aaaaaaaaaaaa', 600));
select t.ok('the same nonce again is a replay', not public.gw_nonce_use('relay', 'nonce-aaaaaaaaaaaa', 600));
select t.ok('the same nonce from another caller is its own', public.gw_nonce_use('matchmaker', 'nonce-aaaaaaaaaaaa', 600));
select t.ok('a malformed nonce is refused by the table', t.try($q$select public.gw_nonce_use('relay', 'short', 600)$q$) like '23514:%');
reset role;
update public.gw_nonces set seen_at = now() - interval '20 minutes' where nonce = 'nonce-aaaaaaaaaaaa' and caller = 'relay';
select t.as_service(); set role service_role;
select t.ok('a nonce older than its lifetime is forgotten (the timestamp check refuses such old requests first)', public.gw_nonce_use('relay', 'nonce-aaaaaaaaaaaa', 600));

-- =============================================================================
-- 4. Security log and incident detection
-- =============================================================================
select t.ok('nine failed sign-ins raise nothing',
  (select bool_and(public.gw_log('[{"kind":"auth_failed","route":"auth.session","grp":"auth","status":401,"ip":"192.0.2.50"}]') = '[]'::jsonb) from generate_series(1, 9)));
select t.ok('the tenth raises auth_bruteforce for the address',
  public.gw_log('[{"kind":"auth_failed","route":"auth.session","grp":"auth","status":401,"ip":"192.0.2.50"}]') -> 0 ->> 'kind' = 'auth_bruteforce');
select t.ok('the incident is stored once and open', (select count(*) = 1 and bool_and(status = 'open' and events = 10)
  from public.gw_incidents where kind = 'auth_bruteforce' and subject = 'ip:192.0.2.50'));
select t.ok('an eleventh does not raise a second one', public.gw_log('[{"kind":"auth_failed","ip":"192.0.2.50"}]') = '[]'::jsonb
  and (select count(*) from public.gw_incidents where kind = 'auth_bruteforce') = 1);
select t.ok('the incident is in the admin log', exists (select 1 from public.admin_log where action = 'security_incident'
  and detail like 'auth_bruteforce ip:192.0.2.50%' and permission = 'gateway.security'));
select t.ok('the address is blocked at the gateway for 15 minutes',
  (select blocked_until between now() + interval '14 minutes' and now() + interval '16 minutes' from public.gw_rate_buckets where key = '*|ip:192.0.2.50'));
select t.ok('four refused uses of one key raise nothing',
  (select bool_and(public.gw_log('[{"kind":"key_revoked","key_id":"kkkkkkkkkkk1","ip":"192.0.2.60"}]') = '[]'::jsonb) from generate_series(1, 4)));
select t.ok('the fifth raises key_misuse for the key',
  public.gw_log('[{"kind":"key_scope","key_id":"kkkkkkkkkkk1","ip":"192.0.2.61"}]') @> '[{"kind":"key_misuse","subject":"key:kkkkkkkkkkk1"}]'::jsonb);
select t.ok('ten bad keys from one address raise key_misuse for the address',
  (select bool_or(public.gw_log(format('[{"kind":"key_invalid","key_id":"guess%s","ip":"192.0.2.70"}]', i)::jsonb) @> '[{"subject":"ip:192.0.2.70"}]'::jsonb)
     from generate_series(1, 10) i));
select t.ok('one replay is an incident at once', public.gw_log('[{"kind":"replay","caller":"relay","ip":"192.0.2.80"}]') -> 0 ->> 'kind' = 'replay');
select t.ok('five bad signatures from one address raise signature_probe',
  (select bool_or(public.gw_log('[{"kind":"signature_invalid","caller":"relay","ip":"192.0.2.90"}]') @> '[{"kind":"signature_probe"}]'::jsonb) from generate_series(1, 5)));
select t.ok('five refused admin requests by one account raise admin_probe',
  (select bool_or(public.gw_log(format('[{"kind":"admin_denied","user_id":"%s","ip":"192.0.2.91"}]', '00000000-0000-0000-0000-0000000000a1')::jsonb)
                  @> '[{"kind":"admin_probe"}]'::jsonb) from generate_series(1, 5)));
select t.ok('an abusive subject raises burst', public.gw_log('[{"kind":"abusive","key_id":"kkkkkkkkkkk2","ip":"192.0.2.92"}]') -> 0 ->> 'kind' = 'burst');
do $$ begin for i in 1..50 loop perform public.gw_log('[{"kind":"invalid_request","ip":"192.0.2.99"}]'); end loop; end $$;
select t.ok('a flood of one kind from one address keeps 30 rows a minute',
  (select count(*) from public.gw_security_log where ip = '192.0.2.99') = 30);
select public.gw_log('[{"kind":"key_use","key_id":"eeeeeeeeeeee","ip":"192.0.2.100"}]') as r \gset
select t.ok('a key use updates the key''s last use', :'r' = '[]'
  and (select last_used_at is not null and use_count = 1 and last_used_ip = '192.0.2.100' from public.gw_api_keys where id = 'eeeeeeeeeeee'));
select t.ok('more than 20 events at once is refused', t.try($q$select public.gw_log((select jsonb_agg(jsonb_build_object('kind', 'key_use')) from generate_series(1, 21)))$q$) like '22023:%');
select t.ok('an unknown kind is refused by the table', t.try($q$select public.gw_log('[{"kind":"made_up"}]')$q$) like '23514:%');
select t.ok('the log is append-only, even for the service role',
  t.try($q$update public.gw_security_log set detail = 'x'$q$) like '42501:%' and t.try($q$delete from public.gw_security_log$q$) like '42501:%');
select t.ok('…but an account''s id and address can be emptied (delete-account)',
  t.try(format($q$update public.gw_security_log set user_id = null, ip = null where user_id = %L$q$, :'A')) = 'ok'
  and t.try($q$update public.gw_security_log set user_id = '00000000-0000-0000-0000-0000000000a1' where user_id is null$q$) like '42501:%');
reset role;
select t.ok('the log is append-only for the database owner too', t.try($q$delete from public.gw_security_log$q$) like '42501:%'
  and t.try($q$truncate public.gw_security_log$q$) like '42501:%');
select t.ok('gw_purge_log keeps rows younger than 90 days', public.gw_purge_log() = 0 and (select count(*) > 30 from public.gw_security_log));

-- =============================================================================
-- 5. Admin actions through the gateway's functions (service role, actor from the verified session)
-- =============================================================================
select t.as_service(); set role service_role;
select public.gw_admin_ban(:'MO', :'A', 'spam', 24, null, '192.0.2.1') as r \gset
select t.ok('a moderator bans a player', :'r' = 'ok'
  and (select until > now() + interval '23 hours' and banned_by = :'MO' from public.site_bans where user_id = :'A'));
select t.ok('the ban is in the admin log with the address the gateway saw',
  exists (select 1 from public.admin_log where action = 'ban' and actor = :'MO' and target = :'A' and outcome = 'ok' and ip = '192.0.2.1'));
select public.gw_admin_ban(:'MO', :'ST', 'x', 1, null, null) as r \gset
select t.ok('a moderator cannot ban staff (rank)', :'r' = 'forbidden'
  and not exists (select 1 from public.site_bans where user_id = :'ST'));
select t.ok('the refusal is logged', exists (select 1 from public.admin_log where action = 'ban' and actor = :'MO' and target = :'ST' and outcome = 'refused'));
select t.ok('nobody bans themselves', public.gw_admin_ban(:'AD', :'AD', 'x', 1, null, null) = 'forbidden');
select public.gw_admin_ban(:'B', :'C', 'x', 1, null, null) as r \gset
select t.ok('a player cannot ban (permission)', :'r' = 'forbidden'
  and not exists (select 1 from public.site_bans where user_id = :'C'));
select t.ok('a developer badge gives no admin power', public.gw_admin_ban(:'DV', :'C', 'x', 1, null, null) = 'forbidden');
select t.ok('an unknown target is not_found', public.gw_admin_ban(:'AD', '00000000-0000-0000-0000-00000000dead', 'x', 1, null, null) = 'not_found');
select t.ok('a too-long reason is bad_value', public.gw_admin_ban(:'AD', :'B', repeat('x', 301), 1, null, null) = 'bad_value');
select public.gw_admin_ban(:'AD', :'B', 'cheating', 0, null, null) as r \gset
select t.ok('a permanent ban has no end', :'r' = 'ok'
  and (select until is null from public.site_bans where user_id = :'B'));
reset role;
insert into public.site_bans (user_id, reason) values (:'MO', 'mod banned');
select t.as_service(); set role service_role;
select public.gw_admin_unban(:'MO', :'MO', null, null) as r \gset
select t.ok('a banned moderator cannot lift their own ban', :'r' = 'forbidden'
  and exists (select 1 from public.site_bans where user_id = :'MO'));
select public.gw_admin_unban(:'ST', :'A', null, null) as r \gset
select t.ok('staff lifts a ban', :'r' = 'ok' and not exists (select 1 from public.site_bans where user_id = :'A'));
select t.ok('lifting a ban that is not there is not_found', public.gw_admin_unban(:'ST', :'A', null, null) = 'not_found');
select public.gw_admin_set_badge(:'ST', :'C', 'moderator', true, null, null) as r \gset
select t.ok('staff makes a moderator', :'r' = 'ok'
  and exists (select 1 from public.profile_badges where owner = :'C' and badge = 'moderator'));
select t.ok('staff cannot make an admin', public.gw_admin_set_badge(:'ST', :'C', 'admin', true, null, null) = 'forbidden');
select t.ok('nobody makes an owner through the gateway', public.gw_admin_set_badge(:'OW', :'C', 'owner', true, null, null) = 'forbidden');
select public.gw_admin_set_badge(:'AD', :'AD', 'admin', false, null, null) as r \gset
select t.ok('an admin cannot remove their own admin badge', :'r' = 'forbidden'
  and exists (select 1 from public.profile_badges where owner = :'AD' and badge = 'admin'));
select t.ok('an unknown badge is bad_value', public.gw_admin_set_badge(:'OW', :'C', 'god', true, null, null) = 'bad_value');
select t.ok('a moderator cannot hand out badges', public.gw_admin_set_badge(:'MO', :'D', 'beta', true, null, null) = 'forbidden');
select public.gw_admin_set_badge(:'ST', :'C', 'moderator', false, null, null) as r \gset
select t.ok('staff removes a badge, logged', :'r' = 'ok'
  and exists (select 1 from public.admin_log where action = 'role_remove' and actor = :'ST' and target = :'C' and outcome = 'ok'));
select public.gw_admin_set_verified(:'ST', :'D', true, null, null) as r \gset
select t.ok('staff verifies a player, logged with before and after', :'r' = 'ok'
  and (select verified from public.profiles where id = :'D')
  and exists (select 1 from public.admin_log where action = 'verify' and target = :'D' and before = '{"verified": false}'::jsonb));
select public.gw_admin_set_verified(:'MO', :'C', true, null, null) as r \gset
select t.ok('a moderator cannot verify', :'r' = 'forbidden'
  and not (select verified from public.profiles where id = :'C'));
select public.gw_admin_set_config(:'AD', 'voice_relay', 'relay.example.test:7777', null, null) as r \gset
select t.ok('an admin sets a free setting', :'r' = 'ok'
  and (select value from public.app_config where key = 'voice_relay') = 'relay.example.test:7777');
select t.ok('a controlled setting is not a free one', public.gw_admin_set_config(:'AD', 'maintenance', 'on', null, null) = 'controlled'
  and (select value from public.app_config where key = 'maintenance') = 'off');
select public.gw_admin_set_config(:'ST', 'voice_relay', 'evil:1', null, null) as r \gset
select t.ok('staff cannot change settings', :'r' = 'forbidden'
  and (select value from public.app_config where key = 'voice_relay') = 'relay.example.test:7777');
select t.ok('a bad setting name is bad_value', public.gw_admin_set_config(:'AD', 'Bad Key!', 'x', null, null) = 'bad_value');
select t.ok('an admin reads the gateway incidents', jsonb_array_length(public.gw_admin_security(:'AD', 'incidents', 100, null, null) -> 'rows') >= 6);
select t.ok('the incident rows carry kind and subject', public.gw_admin_security(:'AD', 'incidents', 100, null, null) -> 'rows' @> '[{"kind":"replay"}]'::jsonb);
select t.ok('a moderator cannot read them', public.gw_admin_security(:'MO', 'log', 10, null, null) ->> 'error' = 'forbidden');
select public.gw_admin_close_incident(:'AD', (select min(id) from public.gw_incidents), null, null) as r \gset
select t.ok('an admin closes an incident', :'r' = 'ok'
  and (select status = 'closed' and closed_by = :'AD' from public.gw_incidents where id = (select min(id) from public.gw_incidents)));
select t.ok('closing it again is not_found', public.gw_admin_close_incident(:'AD', (select min(id) from public.gw_incidents), null, null) = 'not_found');
select t.ok('gw_user_state reports a site ban', (public.gw_user_state(:'B') ->> 'site_banned')::boolean
  and public.gw_user_state(:'B') ->> 'ban_reason' = 'cheating' and (public.gw_user_state(:'AD') ->> 'rank')::int = 3
  and not (public.gw_user_state(:'C') ->> 'site_banned')::boolean);
select t.ok('gw_user_state says when an account does not exist', not (public.gw_user_state('00000000-0000-0000-0000-00000000dead') ->> 'exists')::boolean);
select t.ok('public info shows maintenance and versions only',
  (select x ? 'maintenance' and not x ? 'voice_relay' from (select public.gw_public_info() x) y));
select t.ok('developer reads: a leaderboard without user ids', t.try($q$select public.gw_dev_leaderboard('arcade', 10)$q$) = 'ok');
select t.ok('developer reads: servers without addresses',
  (select public.gw_dev_servers('', 10)::text not like '%host_addr%' and public.gw_dev_servers('', 10)::text not like '%host_id%'));
reset role;

-- =============================================================================
-- 6. Direct table access: a normal user, an anonymous user and a user using another user's id
-- =============================================================================
select t.as_anon(); set role anon;
select t.ok('anon cannot ban', t.try(format($q$insert into public.site_bans (user_id, reason) values (%L, 'x')$q$, :'C')) like '42501:%');
select t.ok('anon cannot read cloud saves', t.cnt('select * from public.cloud_saves') = 0);
select t.ok('anon cannot write a cloud save', t.try(format($q$insert into public.cloud_saves (user_id, key, data) values (%L, 'k', 'v')$q$, :'C')) like '42501:%');
select t.ok('anon cannot give a badge', t.try(format($q$insert into public.profile_badges (owner, badge) values (%L, 'beta')$q$, :'C')) like '42501:%');
select t.ok('anon cannot read the admin log', t.try('select id from public.admin_log') like '42501:%');
select t.ok('anon cannot change a setting', t.try($q$insert into public.app_config (key, value) values ('voice_relay', 'x')$q$) like '42501:%'
  or t.try($q$update public.app_config set value = 'x' where key = 'voice_relay'$q$) = 'ok');
reset role;
select t.ok('…and voice_relay is unchanged', (select value from public.app_config where key = 'voice_relay') = 'relay.example.test:7777');
insert into public.cloud_saves (user_id, key, data) values (:'C', 'slot1', 'carol-save');
select t.as_user(:'A'); set role authenticated;
select t.ok('a player cannot read another player''s cloud save', t.cnt('select * from public.cloud_saves') = 0);
select t.ok('a player cannot write a save under another player''s id',
  t.try(format($q$insert into public.cloud_saves (user_id, key, data) values (%L, 'slot1', 'evil')$q$, :'C')) like '42501:%');
select t.ok('a player cannot overwrite another player''s save', t.try($q$update public.cloud_saves set data = 'evil'$q$) = 'ok');
select t.ok('a player cannot ban anyone', t.try(format($q$insert into public.site_bans (user_id, reason) values (%L, 'x')$q$, :'C')) like '42501:%');
select t.ok('a player cannot give themselves a badge', t.try(format($q$insert into public.profile_badges (owner, badge) values (%L, 'admin')$q$, :'A')) like '42501:%');
select t.ok('a player cannot verify themselves', t.try(format($q$update public.profiles set verified = true where id = %L$q$, :'A')) = 'ok');
select t.ok('a player cannot edit another profile', t.try(format($q$update public.profiles set bio = 'pwned' where id = %L$q$, :'C')) = 'ok');
select t.ok('a player cannot post a score under another id',
  t.try(format($q$insert into public.leaderboards (user_id, board, name, score) values (%L, 'arcade', 'carol', 999999)$q$, :'C')) like '42501:%');
reset role;
select t.ok('…carol''s save is untouched', (select data from public.cloud_saves where user_id = :'C') = 'carol-save');
select t.ok('…alice is not verified and carol''s bio is not changed',
  not (select verified from public.profiles where id = :'A') and (select coalesce(bio, '') <> 'pwned' from public.profiles where id = :'C'));

-- =============================================================================
-- 7. Storage
-- =============================================================================
insert into storage.objects (bucket_id, name, owner) values ('chat', :'C' || '/stickers/c.png', :'C'), ('workshop', :'C' || '/abc-map.okaypack', :'C'),
  ('releases', 'versions.json', null);
select t.as_user(:'A'); set role authenticated;
select t.ok('chat: a player uploads into their own folder', t.try(format($q$insert into storage.objects (bucket_id, name) values ('chat', %L)$q$, :'A' || '/a.png')) = 'ok');
select t.ok('chat: not into another player''s folder', t.try(format($q$insert into storage.objects (bucket_id, name) values ('chat', %L)$q$, :'C' || '/x.png')) like '42501:%');
select t.ok('chat: not at the top of the bucket', t.try($q$insert into storage.objects (bucket_id, name) values ('chat', 'x.png')$q$) like '42501:%');
select t.ok('chat: a player lists only their own files', t.cnt($q$select name from storage.objects where bucket_id = 'chat'$q$) = 1);
select t.ok('chat: cannot delete another player''s file', t.try($q$delete from storage.objects where bucket_id = 'chat'$q$) = 'ok');
select t.ok('workshop: a player uploads into their own folder', t.try(format($q$insert into storage.objects (bucket_id, name) values ('workshop', %L)$q$, :'A' || '/m.okaypack')) = 'ok');
select t.ok('workshop: not into another player''s folder (was allowed before)', t.try(format($q$insert into storage.objects (bucket_id, name) values ('workshop', %L)$q$, :'C' || '/evil.okaypack')) like '42501:%');
select t.ok('workshop: cannot list or replace another player''s file',
  t.cnt($q$select name from storage.objects where bucket_id = 'workshop'$q$) = 1 and t.try($q$update storage.objects set name = name || 'x' where bucket_id = 'workshop' and owner <> auth.uid()$q$) = 'ok');
select t.ok('releases: a player cannot upload a release file', t.try($q$insert into storage.objects (bucket_id, name) values ('releases', 'OkaySpace.exe')$q$) like '42501:%');
select t.ok('releases: a player cannot replace versions.json', t.try($q$update storage.objects set metadata = '{"x":1}' where bucket_id = 'releases'$q$) = 'ok');
select t.ok('game-content: a player cannot upload', t.try($q$insert into storage.objects (bucket_id, name) values ('game-content', 'g/x')$q$) like '42501:%');
select t.ok('a player cannot make or change a bucket', t.try($q$insert into storage.buckets (id, name, public) values ('mine', 'mine', true)$q$) like '42501:%'
  and t.try($q$update storage.buckets set public = false where id = 'releases'$q$) like '42501:%');
reset role;
select t.as_anon(); set role anon;
select t.ok('anon lists nothing in any bucket', t.cnt('select name from storage.objects') = 0);
select t.ok('anon uploads nothing', t.try($q$insert into storage.objects (bucket_id, name) values ('chat', 'x/y.png')$q$) like '42501:%');
reset role;
select t.ok('…carol''s files and versions.json are untouched',
  (select count(*) from storage.objects where (owner = :'C' and name not like '%x') or (bucket_id = 'releases' and metadata is null)) = 3);
select t.ok('releases and game-content are public (served by address, no gateway)', (select bool_and(public) from storage.buckets where id in ('releases', 'game-content'))
  and (select count(*) from storage.buckets where id in ('releases', 'game-content')) = 2);

-- =============================================================================
-- 8. The audit, then rollout step 3 (gateway_lockdown.sql)
-- =============================================================================
select t.as_service(); set role service_role;
select t.ok('audit: every table has row-level security and every bucket has rules', t.cnt('select * from public.gw_rls_audit()') = 0,
  (select string_agg(kind || ' ' || name || ': ' || problem, '; ') from public.gw_rls_audit()));
reset role;

-- before step 3, a moderator can still ban directly (what released launchers do)
select t.as_user(:'MO'); set role authenticated;
select t.ok('before the lockdown a moderator bans directly (old launchers keep working)',
  t.try(format($q$insert into public.site_bans (user_id, reason) values (%L, 'direct')$q$, :'D')) = 'ok');
reset role;
delete from public.site_bans where user_id = :'D';
