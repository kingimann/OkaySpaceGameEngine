-- OkayGateway (docs/online/okay_gateway.md): the tables and checked functions behind our own API gateway, the
-- supabase/functions/okay-gateway Edge Function. Run AFTER admin.sql and app_config.sql (and, for the anti-cheat ban
-- check and the developer reads, after anticheat.sql, anticheat_bans.sql, leaderboards.sql and game_servers.sql if you
-- use them: missing ones are skipped). Safe to run more than once. Rollout step 1 of 3: nothing here takes anything
-- away from released clients.
--
-- What it adds:
--   * gw_api_keys          developer API keys: only an HMAC of the secret is stored, with scopes, an expiry, revocation
--                          and the last use. Created, listed, revoked and rotated through the gateway's auth routes.
--   * gw_scopes            the scopes a key can carry (a fixed list).
--   * gw_rate_buckets      rate-limit counters per subject (an address, an account, a key, a service), with strikes and
--                          a growing block time (backoff) for subjects that keep going over.
--   * gw_nonces            the nonces signed service-to-service requests used (replay protection).
--   * gw_security_log      every refused request, admin action and key use the gateway saw (append-only).
--   * gw_incidents         suspicious activity found in that log (bursts, many failed sign-ins, key misuse, replays,
--                          admin probing). Each new incident also writes an admin_log row (action 'security_incident')
--                          and blocks the subject for 15 minutes.
--   * gw_admin_*           the admin actions the gateway's admin routes perform, each re-checking the actor's permission
--                          (admin_can), rank and target in the database, and logging to admin_log.
--   * storage rules        chat and workshop: a player writes, replaces, deletes and lists only their own folder;
--                          releases and game-content: public read by address, no client writes (the release scripts
--                          use the service role; official/ keeps its admin rules from official_game_admin.sql).
--   * gw_rls_audit()       lists every table in public without row-level security and every bucket without known rules.
--
-- Who can use what: every gw_ table has row-level security on and NO policy, and no grant to anon or authenticated, so
-- only the service role (the gateway function's environment) reaches them. Every gw_ function is SECURITY DEFINER and
-- executable by the service role only. The actor of an admin function is the account the gateway verified from the
-- caller's own session token; a client can never call these functions itself.
--
-- Written for OkaySpace from the PostgreSQL documentation (row security, SECURITY DEFINER, advisory locks, INSERT ... ON
-- CONFLICT) and Supabase's documentation of its roles and Storage policies; no outside code.

-- ---------------------------------------------------------------------------
-- Scopes and API keys
-- ---------------------------------------------------------------------------
create table if not exists public.gw_scopes (
  scope       text primary key check (scope ~ '^[a-z_]+\.[a-z_]+$'),
  description text not null check (char_length(description) <= 200)
);
alter table public.gw_scopes enable row level security;
revoke all on public.gw_scopes from public, anon, authenticated;
insert into public.gw_scopes (scope, description) values
  ('leaderboards.read', 'Read a leaderboard''s top scores (names and scores only)'),
  ('servers.read',      'Read the public server browser list (no addresses or host accounts)'),
  ('profile.read',      'Read the key owner''s own public profile')
on conflict (scope) do update set description = excluded.description;

create table if not exists public.gw_api_keys (
  id           text primary key check (id ~ '^[a-z0-9]{12}$'),            -- the public part of the key (okk_<id>_<secret>)
  owner        uuid not null references auth.users on delete cascade,
  name         text not null check (char_length(name) between 1 and 60),
  secret_hash  text not null check (secret_hash ~ '^[0-9a-f]{64}$'),      -- HMAC-SHA256 of the key under the gateway's pepper
  scopes       text[] not null check (cardinality(scopes) between 1 and 16),
  created_at   timestamptz not null default now(),
  expires_at   timestamptz not null,
  revoked_at   timestamptz,
  revoked_by   uuid,
  revoke_reason text check (char_length(revoke_reason) <= 200),
  last_used_at timestamptz,
  last_used_ip inet,
  use_count    bigint not null default 0,
  rotated_from text
);
create index if not exists gw_api_keys_owner on public.gw_api_keys (owner, created_at desc);
alter table public.gw_api_keys enable row level security;
revoke all on public.gw_api_keys from public, anon, authenticated;
grant all on public.gw_api_keys, public.gw_scopes to service_role;

-- Who may hold developer keys: an account with the 'developer' badge, or admin and above. Not banned.
create or replace function public.gw_can_hold_keys(p_user uuid) returns boolean
language sql stable security definer set search_path = public as $$
  select p_user is not null
     and not public.is_site_banned(p_user)
     and (public.role_rank(p_user) >= 3
          or exists (select 1 from public.profile_badges where owner = p_user and badge = 'developer'));
$$;

-- Create a key. The gateway made the id and the secret and sends only the hash; the secret is shown once to the caller.
-- Answers {"ok":true,"id":..,"expires_at":..} or {"ok":false,"error":"not_allowed"|"too_many"|"bad_scope"|"bad_days"|"bad_name"}.
create or replace function public.gw_key_create(p_owner uuid, p_id text, p_hash text, p_name text, p_scopes text[],
                                                p_days int, p_rotated_from text default null) returns jsonb
language plpgsql security definer set search_path = public as $$
declare v_exp timestamptz; s text;
begin
  if not public.gw_can_hold_keys(p_owner) then return jsonb_build_object('ok', false, 'error', 'not_allowed'); end if;
  if p_days is null or p_days < 1 or p_days > 365 then return jsonb_build_object('ok', false, 'error', 'bad_days'); end if;
  if p_name is null or char_length(btrim(p_name)) < 1 or char_length(p_name) > 60 or p_name ~ '[[:cntrl:]]' then
    return jsonb_build_object('ok', false, 'error', 'bad_name');
  end if;
  if p_scopes is null or cardinality(p_scopes) < 1 or cardinality(p_scopes) > 16 then
    return jsonb_build_object('ok', false, 'error', 'bad_scope');
  end if;
  foreach s in array p_scopes loop
    if not exists (select 1 from public.gw_scopes where scope = s) then
      return jsonb_build_object('ok', false, 'error', 'bad_scope');
    end if;
  end loop;
  perform pg_advisory_xact_lock(hashtext('gw_keys:' || p_owner));
  if (select count(*) from public.gw_api_keys where owner = p_owner and revoked_at is null and expires_at > now()) >= 10 then
    return jsonb_build_object('ok', false, 'error', 'too_many');
  end if;
  v_exp := now() + make_interval(days => p_days);
  insert into public.gw_api_keys (id, owner, name, secret_hash, scopes, expires_at, rotated_from)
  values (p_id, p_owner, btrim(p_name), p_hash, (select array_agg(distinct x order by x) from unnest(p_scopes) x), v_exp, p_rotated_from);
  return jsonb_build_object('ok', true, 'id', p_id, 'expires_at', v_exp);
end $$;

-- A key by its public id, for the gateway's check (it compares the hash itself, in constant time).
create or replace function public.gw_key_lookup(p_id text) returns jsonb
language sql stable security definer set search_path = public as $$
  select jsonb_build_object('id', k.id, 'owner', k.owner, 'secret_hash', k.secret_hash, 'scopes', to_jsonb(k.scopes),
                            'expires_at', k.expires_at, 'revoked', k.revoked_at is not null,
                            'expired', k.expires_at <= now(), 'owner_allowed', public.gw_can_hold_keys(k.owner))
    from public.gw_api_keys k where k.id = p_id;
$$;

-- The owner's keys, never the hash.
create or replace function public.gw_key_list(p_owner uuid) returns jsonb
language sql stable security definer set search_path = public as $$
  select coalesce(jsonb_agg(jsonb_build_object('id', id, 'name', name, 'scopes', to_jsonb(scopes), 'created_at', created_at,
                                               'expires_at', expires_at, 'revoked_at', revoked_at, 'last_used_at', last_used_at,
                                               'use_count', use_count, 'rotated_from', rotated_from)
                            order by created_at desc), '[]'::jsonb)
    from public.gw_api_keys where owner = p_owner;
$$;

-- Revoke: the owner their own key; with p_as_admin, a holder of 'gateway.keys' any key (logged in admin_log).
-- Answers 'ok', 'not_found' or 'forbidden'. Revoking twice is 'ok' (the first time stays recorded).
create or replace function public.gw_key_revoke(p_actor uuid, p_id text, p_reason text, p_as_admin boolean default false)
returns text language plpgsql security definer set search_path = public as $$
declare k record;
begin
  select * into k from public.gw_api_keys where id = p_id for update;
  if not found then return 'not_found'; end if;
  if p_as_admin then
    if not public.admin_can(p_actor, 'gateway.keys') then return 'forbidden'; end if;
  elsif k.owner is distinct from p_actor then
    return 'not_found';   -- someone else's key looks the same as no key
  end if;
  if k.revoked_at is null then
    update public.gw_api_keys set revoked_at = now(), revoked_by = p_actor, revoke_reason = left(p_reason, 200) where id = p_id;
    if p_as_admin then
      perform public.admin_log_record(p_actor, 'api_key_revoke', k.owner, 'key ' || p_id || coalesce(': ' || left(p_reason, 200), ''),
                                      null, null, null, null, 'gateway.keys', 'ok', null, null);
    end if;
  end if;
  return 'ok';
end $$;

-- Rotate: a new key with the old one's name, scopes and remaining lifetime (at least a day); the old one is revoked.
create or replace function public.gw_key_rotate(p_owner uuid, p_old_id text, p_new_id text, p_new_hash text) returns jsonb
language plpgsql security definer set search_path = public as $$
declare k record; r jsonb; d int;
begin
  select * into k from public.gw_api_keys where id = p_old_id and owner = p_owner for update;
  if not found then return jsonb_build_object('ok', false, 'error', 'not_found'); end if;
  if k.revoked_at is not null or k.expires_at <= now() then return jsonb_build_object('ok', false, 'error', 'not_active'); end if;
  update public.gw_api_keys set revoked_at = now(), revoked_by = p_owner, revoke_reason = 'rotated' where id = p_old_id;
  d := greatest(1, least(365, ceil(extract(epoch from (k.expires_at - now())) / 86400.0)::int));
  r := public.gw_key_create(p_owner, p_new_id, p_new_hash, k.name, k.scopes, d, p_old_id);
  if not (r ->> 'ok')::boolean then raise exception 'rotate failed: %', r ->> 'error'; end if;   -- undoes the revoke
  return r;
end $$;

-- ---------------------------------------------------------------------------
-- Rate limits with backoff
-- ---------------------------------------------------------------------------
create table if not exists public.gw_rate_buckets (
  key           text primary key check (char_length(key) <= 200),
  window_start  timestamptz not null default now(),
  hits          int not null default 0,
  strikes       int not null default 0,       -- times this subject went over; doubles the block each time
  last_strike   timestamptz,
  blocked_until timestamptz
);
create index if not exists gw_rate_buckets_window on public.gw_rate_buckets (window_start);
alter table public.gw_rate_buckets enable row level security;
revoke all on public.gw_rate_buckets from public, anon, authenticated;
grant all on public.gw_rate_buckets to service_role;

-- Take one request from every bucket in p_checks ([{"key":..,"limit":..,"window":<seconds>}, ...]) in one call.
-- A subject over its limit gets a strike and is blocked for window * 2^(strikes-1) seconds (at most an hour); strikes
-- fade after an hour without one. Answers {"allowed":bool,"retry_after":<seconds>,"strikes":<max>,"abusive":bool,
-- "denied_key":<key or null>}. "abusive" = 3 or more strikes: the gateway logs it, and the log raises a 'burst' incident.
create or replace function public.gw_rate_take(p_checks jsonb) returns jsonb
language plpgsql security definer set search_path = public as $$
declare c jsonb; k text; lim int; win int; b record; now_ timestamptz := clock_timestamp();
        allowed boolean := true; retry int := 0; maxs int := 0; denied text := null; blk int;
begin
  if jsonb_typeof(p_checks) is distinct from 'array' or jsonb_array_length(p_checks) > 8 then
    raise exception 'p_checks must be an array of at most 8 checks' using errcode = 'invalid_parameter_value';
  end if;
  for c in select value from jsonb_array_elements(p_checks) order by value ->> 'key' loop   -- one lock order: no deadlocks
    k := c ->> 'key'; lim := (c ->> 'limit')::int; win := (c ->> 'window')::int;
    if k like '%|ip:%' then   -- one spelling per address, the same as host(inet) in the log and gw_block
      begin k := split_part(k, '|ip:', 1) || '|ip:' || host(split_part(k, '|ip:', 2)::inet); exception when others then null; end;
    end if;
    if k is null or char_length(k) > 200 or lim is null or lim < 1 or win is null or win < 1 or win > 86400 then
      raise exception 'bad rate check' using errcode = 'invalid_parameter_value';
    end if;
    insert into public.gw_rate_buckets (key, window_start, hits) values (k, now_, 0) on conflict (key) do nothing;
    select * into b from public.gw_rate_buckets where key = k for update;
    if b.last_strike is not null and b.last_strike < now_ - interval '1 hour' then b.strikes := 0; end if;
    if b.blocked_until is not null and b.blocked_until > now_ then
      allowed := false; denied := coalesce(denied, k);
      retry := greatest(retry, ceil(extract(epoch from (b.blocked_until - now_)))::int);
    else
      if b.window_start + make_interval(secs => win) <= now_ then b.window_start := now_; b.hits := 0; end if;
      if b.hits + 1 > lim then
        b.strikes := b.strikes + 1; b.last_strike := now_;
        blk := least(3600, win * (2 ^ least(b.strikes - 1, 12))::int);
        b.blocked_until := now_ + make_interval(secs => blk);
        allowed := false; denied := coalesce(denied, k); retry := greatest(retry, blk);
      else
        b.hits := b.hits + 1;
      end if;
    end if;
    maxs := greatest(maxs, b.strikes);
    update public.gw_rate_buckets set window_start = b.window_start, hits = b.hits, strikes = b.strikes,
                                      last_strike = b.last_strike, blocked_until = b.blocked_until where key = k;
  end loop;
  if random() < 0.01 then   -- old rows go now and then
    delete from public.gw_rate_buckets where window_start < now_ - interval '1 day'
                                         and (blocked_until is null or blocked_until < now_);
  end if;
  return jsonb_build_object('allowed', allowed, 'retry_after', retry, 'strikes', maxs, 'abusive', maxs >= 3, 'denied_key', denied);
end $$;

-- Block a subject's global bucket ("*|<subject>") for p_seconds (incidents do this; admins can too through SQL).
create or replace function public.gw_block(p_subject text, p_seconds int) returns void
language plpgsql security definer set search_path = public as $$
begin
  insert into public.gw_rate_buckets (key, blocked_until, strikes, last_strike)
  values ('*|' || p_subject, now() + make_interval(secs => p_seconds), 1, now())
  on conflict (key) do update set blocked_until = greatest(coalesce(gw_rate_buckets.blocked_until, now()), excluded.blocked_until),
                                  strikes = gw_rate_buckets.strikes + 1, last_strike = now();
end $$;

-- ---------------------------------------------------------------------------
-- Replay protection for signed service-to-service requests
-- ---------------------------------------------------------------------------
create table if not exists public.gw_nonces (
  caller  text not null check (caller ~ '^[a-z0-9_-]{1,32}$'),
  nonce   text not null check (nonce ~ '^[A-Za-z0-9_-]{16,64}$'),
  seen_at timestamptz not null default now(),
  primary key (caller, nonce)
);
create index if not exists gw_nonces_seen on public.gw_nonces (seen_at);
alter table public.gw_nonces enable row level security;
revoke all on public.gw_nonces from public, anon, authenticated;
grant all on public.gw_nonces to service_role;

-- true the first time (caller, nonce) is seen within p_ttl_s seconds; false for a replay.
create or replace function public.gw_nonce_use(p_caller text, p_nonce text, p_ttl_s int) returns boolean
language plpgsql security definer set search_path = public as $$
declare n int;
begin
  delete from public.gw_nonces where seen_at < now() - make_interval(secs => greatest(p_ttl_s, 60));
  insert into public.gw_nonces (caller, nonce) values (p_caller, p_nonce) on conflict do nothing;
  get diagnostics n = row_count;
  return n = 1;
end $$;

-- ---------------------------------------------------------------------------
-- Security log and incidents
-- ---------------------------------------------------------------------------
create table if not exists public.gw_security_log (
  id       bigint generated always as identity primary key,
  at       timestamptz not null default now(),
  kind     text not null check (kind in ('auth_failed', 'forbidden', 'banned', 'rate_limited', 'abusive', 'invalid_request',
                                         'payload_too_large', 'key_invalid', 'key_revoked', 'key_expired', 'key_scope',
                                         'key_use', 'signature_invalid', 'replay', 'internal_call', 'admin_action',
                                         'admin_denied', 'internal_report', 'blocked')),
  route    text check (char_length(route) <= 100),
  grp      text check (grp in ('public', 'auth', 'developer', 'internal', 'admin')),
  status   int,
  user_id  uuid,
  key_id   text check (char_length(key_id) <= 32),
  caller   text check (char_length(caller) <= 32),
  ip       inet,
  detail   text check (char_length(detail) <= 300)
);
create index if not exists gw_security_log_at on public.gw_security_log (at desc);
create index if not exists gw_security_log_ip on public.gw_security_log (ip, kind, at desc);
create index if not exists gw_security_log_user on public.gw_security_log (user_id, kind, at desc);
create index if not exists gw_security_log_key on public.gw_security_log (key_id, kind, at desc);
alter table public.gw_security_log enable row level security;
revoke all on public.gw_security_log from public, anon, authenticated;
grant select, insert on public.gw_security_log to service_role;
grant update (user_id, ip) on public.gw_security_log to service_role;   -- emptied when the account is deleted (delete-account)
-- Append-only, the same trigger as admin_log and ac_audit (admin.sql); gw_purge_log is the one way rows leave, and the
-- account id and address are the only columns that may be emptied (delete-account does it when the account goes).
drop trigger if exists gw_security_log_immutable on public.gw_security_log;
create trigger gw_security_log_immutable before update or delete on public.gw_security_log
  for each row execute function public.audit_append_only('The gateway security log', 'okay.gw_log_maintenance', 'user_id', 'ip');
drop trigger if exists gw_security_log_no_truncate on public.gw_security_log;
create trigger gw_security_log_no_truncate before truncate on public.gw_security_log
  for each statement execute function public.audit_append_only('The gateway security log', 'okay.gw_log_maintenance');

create table if not exists public.gw_incidents (
  id        bigint generated always as identity primary key,
  at        timestamptz not null default now(),
  kind      text not null check (kind in ('auth_bruteforce', 'key_misuse', 'burst', 'replay', 'signature_probe',
                                          'admin_probe', 'reported')),
  subject   text not null check (char_length(subject) <= 100),     -- ip:<addr>, user:<uuid>, key:<id> or caller:<id>
  events    int not null default 1,
  detail    text check (char_length(detail) <= 300),
  status    text not null default 'open' check (status in ('open', 'closed')),
  closed_by uuid,
  closed_at timestamptz
);
create index if not exists gw_incidents_open on public.gw_incidents (kind, subject, at desc);
alter table public.gw_incidents enable row level security;
revoke all on public.gw_incidents from public, anon, authenticated;
grant select, insert, update on public.gw_incidents to service_role;

-- Raise an incident unless the same (kind, subject) already has one from the last hour. A new one writes an admin_log
-- row (so admins see it with the rest of the audit trail) and blocks the subject at the gateway for 15 minutes.
-- Returns the new incident's id, or null when it was already open.
create or replace function public.gw_incident_raise(p_kind text, p_subject text, p_events int, p_detail text) returns bigint
language plpgsql security definer set search_path = public as $$
declare v_id bigint;
begin
  perform pg_advisory_xact_lock(hashtext('gw_incident:' || p_kind || ':' || p_subject));
  if exists (select 1 from public.gw_incidents where kind = p_kind and subject = p_subject and at > now() - interval '1 hour') then
    update public.gw_incidents set events = greatest(events, p_events)
     where id = (select max(id) from public.gw_incidents where kind = p_kind and subject = p_subject);
    return null;
  end if;
  insert into public.gw_incidents (kind, subject, events, detail) values (p_kind, left(p_subject, 100), p_events, left(p_detail, 300))
  returning id into v_id;
  perform public.admin_log_record(null, 'security_incident', null, left(p_kind || ' ' || p_subject || ': ' || coalesce(p_detail, ''), 500),
                                  null, jsonb_build_object('incident', v_id, 'kind', p_kind, 'events', p_events), null, null,
                                  'gateway.security', 'ok', null, null);
  if p_subject ~ '^(ip|user|key|caller):' then perform public.gw_block(p_subject, 900); end if;
  return v_id;
end $$;

-- Write the gateway's events ([{kind, route, grp, status, user_id, key_id, caller, ip, detail}, ...], at most 20) and look
-- for suspicious activity in the last 10 minutes. The thresholds (written down in docs/online/okay_gateway.md):
--   auth_bruteforce  10 failed sign-ins (auth_failed) from one address
--   key_misuse       5 refused uses of one key (invalid secret, revoked, expired, wrong scope), or 10 bad keys from one address
--   signature_probe  5 bad signatures from one address or caller
--   replay           1 replayed signed request
--   burst            a subject the rate limiter calls abusive (3 strikes), or 20 rate_limited events from one address
--   admin_probe      5 refused admin requests from one account
-- So probing cannot flood the table, at most 30 events of one kind from one address are kept per minute (the counts
-- above still reach their thresholds). Key uses update the key's last use. Answers the incidents raised: [{kind, subject, id}].
create or replace function public.gw_log(p_events jsonb) returns jsonb
language plpgsql security definer set search_path = public as $$
declare e jsonb; v_ip inet; v_kind text; v_user uuid; v_key text; v_caller text; n int; out_ jsonb := '[]'::jsonb; id_ bigint;
begin
  if jsonb_typeof(p_events) is distinct from 'array' or jsonb_array_length(p_events) > 20 then
    raise exception 'p_events must be an array of at most 20 events' using errcode = 'invalid_parameter_value';
  end if;
  for e in select value from jsonb_array_elements(p_events) loop
    v_kind := e ->> 'kind';
    begin v_ip := nullif(e ->> 'ip', '')::inet; exception when others then v_ip := null; end;
    begin v_user := nullif(e ->> 'user_id', '')::uuid; exception when others then v_user := null; end;
    v_key := left(e ->> 'key_id', 32); v_caller := left(e ->> 'caller', 32);
    if v_ip is not null and v_kind <> 'admin_action' and
       (select count(*) from public.gw_security_log where ip = v_ip and kind = v_kind and at > now() - interval '1 minute') >= 30 then
      continue;
    end if;
    insert into public.gw_security_log (kind, route, grp, status, user_id, key_id, caller, ip, detail)
    values (v_kind, left(e ->> 'route', 100), e ->> 'grp', (e ->> 'status')::int, v_user, v_key, v_caller, v_ip, left(e ->> 'detail', 300));
    if v_kind = 'key_use' and v_key is not null then
      update public.gw_api_keys set last_used_at = now(), last_used_ip = v_ip, use_count = use_count + 1 where id = v_key;
    end if;

    -- detection
    id_ := null;
    if v_kind = 'auth_failed' and v_ip is not null then
      select count(*) into n from public.gw_security_log where ip = v_ip and kind = 'auth_failed' and at > now() - interval '10 minutes';
      if n >= 10 then id_ := public.gw_incident_raise('auth_bruteforce', 'ip:' || host(v_ip), n, 'failed sign-ins at the gateway');
        if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'auth_bruteforce', 'subject', 'ip:' || host(v_ip), 'id', id_); end if; end if;
    elsif v_kind in ('key_invalid', 'key_revoked', 'key_expired', 'key_scope') then
      if v_key is not null then
        select count(*) into n from public.gw_security_log where key_id = v_key
           and kind in ('key_invalid', 'key_revoked', 'key_expired', 'key_scope') and at > now() - interval '10 minutes';
        if n >= 5 then id_ := public.gw_incident_raise('key_misuse', 'key:' || v_key, n, 'refused uses of one API key');
          if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'key_misuse', 'subject', 'key:' || v_key, 'id', id_); end if; end if;
      end if;
      if v_ip is not null then
        select count(*) into n from public.gw_security_log where ip = v_ip
           and kind in ('key_invalid', 'key_revoked', 'key_expired', 'key_scope') and at > now() - interval '10 minutes';
        if n >= 10 then id_ := public.gw_incident_raise('key_misuse', 'ip:' || host(v_ip), n, 'many refused API keys from one address');
          if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'key_misuse', 'subject', 'ip:' || host(v_ip), 'id', id_); end if; end if;
      end if;
    elsif v_kind = 'signature_invalid' then
      select count(*) into n from public.gw_security_log where kind = 'signature_invalid' and at > now() - interval '10 minutes'
         and ((v_ip is not null and ip = v_ip) or (v_ip is null and caller = v_caller));
      if n >= 5 then
        id_ := public.gw_incident_raise('signature_probe', case when v_ip is not null then 'ip:' || host(v_ip) else 'caller:' || coalesce(v_caller, '?') end,
                                        n, 'bad service signatures');
        if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'signature_probe', 'id', id_); end if;
      end if;
    elsif v_kind = 'replay' then
      id_ := public.gw_incident_raise('replay', 'caller:' || coalesce(v_caller, '?'), 1, 'a signed request was sent twice' ||
                                      coalesce(' from ' || host(v_ip), ''));
      if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'replay', 'subject', 'caller:' || coalesce(v_caller, '?'), 'id', id_); end if;
    elsif v_kind = 'abusive' then
      id_ := public.gw_incident_raise('burst', coalesce('user:' || v_user::text, 'key:' || v_key, 'ip:' || host(v_ip), 'unknown'), 3,
                                      'went over a rate limit three times within an hour');
      if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'burst', 'id', id_); end if;
    elsif v_kind = 'rate_limited' and v_ip is not null then
      select count(*) into n from public.gw_security_log where ip = v_ip and kind = 'rate_limited' and at > now() - interval '10 minutes';
      if n >= 20 then id_ := public.gw_incident_raise('burst', 'ip:' || host(v_ip), n, 'many rate-limited requests');
        if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'burst', 'subject', 'ip:' || host(v_ip), 'id', id_); end if; end if;
    elsif v_kind = 'admin_denied' and v_user is not null then
      select count(*) into n from public.gw_security_log where user_id = v_user and kind = 'admin_denied' and at > now() - interval '10 minutes';
      if n >= 5 then id_ := public.gw_incident_raise('admin_probe', 'user:' || v_user, n, 'refused admin requests');
        if id_ is not null then out_ := out_ || jsonb_build_object('kind', 'admin_probe', 'subject', 'user:' || v_user, 'id', id_); end if; end if;
    end if;
  end loop;
  return out_;
end $$;

-- Retention: log rows older than 90 days go (the SQL editor, pg_cron or the gateway's maintenance).
create or replace function public.gw_purge_log() returns bigint
language plpgsql security definer set search_path = public as $$
declare n bigint;
begin
  perform set_config('okay.gw_log_maintenance', 'on', true);
  delete from public.gw_security_log where at < now() - interval '90 days';
  get diagnostics n = row_count;
  perform set_config('okay.gw_log_maintenance', 'off', true);
  delete from public.gw_nonces where seen_at < now() - interval '1 day';
  delete from public.gw_rate_buckets where window_start < now() - interval '1 day' and (blocked_until is null or blocked_until < now());
  return n;
end $$;

-- ---------------------------------------------------------------------------
-- What the auth routes need about an account, in one call
-- ---------------------------------------------------------------------------
create or replace function public.gw_user_state(p_user uuid) returns jsonb
language plpgsql stable security definer set search_path = public as $$
declare b record; banned boolean;
begin
  select reason, until into b from public.site_bans where user_id = p_user and (until is null or until > now());
  banned := found;
  return jsonb_build_object('rank', public.role_rank(p_user), 'site_banned', banned,
                            'ban_reason', b.reason, 'ban_until', b.until, 'can_hold_keys', public.gw_can_hold_keys(p_user),
                            'exists', exists (select 1 from auth.users where id = p_user));
end $$;

-- ---------------------------------------------------------------------------
-- Admin actions (the gateway's admin routes). Each re-checks here: the permission through admin_gate_as (which also rate
-- limits per admin and logs refusals), the rank (you act only on people ranked below you, never on yourself), then
-- writes and logs to admin_log with the address the gateway saw. Answers 'ok', 'not_found', 'forbidden', 'bad_value',
-- or admin_gate_as's answer ('rate_limited', 'signed_out').
-- ---------------------------------------------------------------------------
create or replace function public.gw_admin_ban(p_actor uuid, p_target uuid, p_reason text, p_hours int,
                                               p_request_id uuid, p_ip inet) returns text
language plpgsql security definer set search_path = public as $$
declare g text; v_until timestamptz; old_ jsonb;
begin
  g := public.admin_gate_as(p_actor, 'users.ban', 'ban', p_target, null, p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  if not exists (select 1 from auth.users where id = p_target) then return 'not_found'; end if;
  if p_target = p_actor or public.role_rank(p_actor) <= public.role_rank(p_target) then
    perform public.admin_log_record(p_actor, 'ban', p_target, 'refused: target is not ranked below the actor', null, null, null,
                                    p_request_id, 'users.ban', 'refused', p_ip, 'okay-gateway');
    return 'forbidden';
  end if;
  if p_reason is null or char_length(p_reason) > 300 or p_hours is null or p_hours < 0 or p_hours > 87600 then return 'bad_value'; end if;
  v_until := case when p_hours = 0 then null else now() + make_interval(hours => p_hours) end;
  select to_jsonb(b) - 'user_id' into old_ from public.site_bans b where user_id = p_target;
  insert into public.site_bans (user_id, reason, until, banned_by) values (p_target, p_reason, v_until, p_actor)
  on conflict (user_id) do update set reason = excluded.reason, until = excluded.until, banned_by = excluded.banned_by, created_at = now();
  perform public.admin_log_record(p_actor, 'ban', p_target,
    p_reason || case when v_until is null then ' (permanent)' else ' (until ' || to_char(v_until at time zone 'utc', 'YYYY-MM-DD HH24:MI') || ' UTC)' end,
    old_, jsonb_build_object('reason', p_reason, 'until', v_until), null, p_request_id, 'users.ban', 'ok', p_ip, 'okay-gateway');
  return 'ok';
end $$;

create or replace function public.gw_admin_unban(p_actor uuid, p_target uuid, p_request_id uuid, p_ip inet) returns text
language plpgsql security definer set search_path = public as $$
declare g text; old_ jsonb;
begin
  g := public.admin_gate_as(p_actor, 'users.ban', 'unban', p_target, null, p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  if p_target = p_actor then   -- a banned moderator cannot lift their own ban
    perform public.admin_log_record(p_actor, 'unban', p_target, 'refused: own ban', null, null, null, p_request_id, 'users.ban',
                                    'refused', p_ip, 'okay-gateway');
    return 'forbidden';
  end if;
  select to_jsonb(b) - 'user_id' into old_ from public.site_bans b where user_id = p_target;
  if old_ is null then return 'not_found'; end if;
  delete from public.site_bans where user_id = p_target;
  perform public.admin_log_record(p_actor, 'unban', p_target, null, old_, null, null, p_request_id, 'users.ban', 'ok', p_ip, 'okay-gateway');
  return 'ok';
end $$;

create or replace function public.gw_admin_set_badge(p_actor uuid, p_target uuid, p_badge text, p_on boolean,
                                                     p_request_id uuid, p_ip inet) returns text
language plpgsql security definer set search_path = public as $$
declare g text;
begin
  g := public.admin_gate_as(p_actor, 'roles.manage', case when p_on then 'role_add' else 'role_remove' end, p_target, null,
                            p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  if p_badge is null or p_badge not in ('owner', 'admin', 'staff', 'moderator', 'support', 'developer', 'beta', 'partner') then
    return 'bad_value';
  end if;
  if not exists (select 1 from public.profiles where id = p_target) then return 'not_found'; end if;
  -- the same rules as the profile_badges policies: can_manage_badge, and nobody removes their own admin or owner badge
  if not public.can_manage_badge(p_actor, p_badge) or (not p_on and p_target = p_actor and p_badge in ('admin', 'owner')) then
    perform public.admin_log_record(p_actor, case when p_on then 'role_add' else 'role_remove' end, p_target,
                                    'refused: may not manage ' || p_badge, null, null, null, p_request_id, 'roles.manage',
                                    'refused', p_ip, 'okay-gateway');
    return 'forbidden';
  end if;
  if p_on then
    insert into public.profile_badges (owner, badge) values (p_target, p_badge) on conflict do nothing;
  else
    delete from public.profile_badges where owner = p_target and badge = p_badge;
  end if;
  perform public.admin_log_record(p_actor, case when p_on then 'role_add' else 'role_remove' end, p_target, p_badge, null,
                                  jsonb_build_object('badge', p_badge, 'on', p_on), null, p_request_id, 'roles.manage', 'ok',
                                  p_ip, 'okay-gateway');
  return 'ok';
end $$;

create or replace function public.gw_admin_set_verified(p_actor uuid, p_target uuid, p_on boolean, p_request_id uuid, p_ip inet)
returns text language plpgsql security definer set search_path = public as $$
declare g text; old_ boolean;
begin
  g := public.admin_gate_as(p_actor, 'users.verify', case when p_on then 'verify' else 'unverify' end, p_target, null,
                            p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  select verified into old_ from public.profiles where id = p_target for update;
  if not found then return 'not_found'; end if;
  update public.profiles set verified = p_on where id = p_target;
  perform public.admin_log_record(p_actor, case when p_on then 'verify' else 'unverify' end, p_target, null,
                                  jsonb_build_object('verified', old_), jsonb_build_object('verified', p_on), null,
                                  p_request_id, 'users.verify', 'ok', p_ip, 'okay-gateway');
  return 'ok';
end $$;

-- A free app_config key (controlled keys go through app_config.sql's admin_set_config, which the gateway calls).
create or replace function public.gw_admin_set_config(p_actor uuid, p_key text, p_value text, p_request_id uuid, p_ip inet)
returns text language plpgsql security definer set search_path = public as $$
declare g text; old_ text;
begin
  if p_key is null or p_key !~ '^[a-z0-9_.]{1,64}$' or p_value is null or char_length(p_value) > 2000 then return 'bad_value'; end if;
  if public.app_config_is_controlled(p_key) then return 'controlled'; end if;
  g := public.admin_gate_as(p_actor, 'config.write', 'config_set', null, null, p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  select value into old_ from public.app_config where key = p_key for update;
  insert into public.app_config (key, value) values (p_key, p_value) on conflict (key) do update set value = excluded.value;
  perform public.admin_log_record(p_actor, 'config_set', null, p_key, jsonb_build_object(p_key, old_), jsonb_build_object(p_key, p_value),
                                  null, p_request_id, 'config.write', 'ok', p_ip, 'okay-gateway');
  return 'ok';
end $$;

-- Read the gateway's security log or incidents (admins with gateway.security, after the gateway's gate).
create or replace function public.gw_admin_security(p_actor uuid, p_what text, p_limit int, p_request_id uuid, p_ip inet)
returns jsonb language plpgsql security definer set search_path = public as $$
declare g text; lim int := least(greatest(coalesce(p_limit, 50), 1), 500);
begin
  g := public.admin_gate_as(p_actor, 'gateway.security', 'gateway_' || coalesce(p_what, '?'), null, null, p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return jsonb_build_object('error', g); end if;
  if p_what = 'log' then
    return jsonb_build_object('rows', coalesce((select jsonb_agg(to_jsonb(l) order by l.id desc) from
      (select id, at, kind, route, grp, status, user_id, key_id, caller, host(ip) as ip, detail
         from public.gw_security_log order by id desc limit lim) l), '[]'::jsonb));
  elsif p_what = 'incidents' then
    return jsonb_build_object('rows', coalesce((select jsonb_agg(to_jsonb(i) order by i.id desc) from
      (select * from public.gw_incidents order by id desc limit lim) i), '[]'::jsonb));
  end if;
  return jsonb_build_object('error', 'bad_value');
end $$;

create or replace function public.gw_admin_close_incident(p_actor uuid, p_id bigint, p_request_id uuid, p_ip inet) returns text
language plpgsql security definer set search_path = public as $$
declare g text;
begin
  g := public.admin_gate_as(p_actor, 'gateway.security', 'incident_close', null, null, p_request_id, p_ip, 'okay-gateway');
  if g <> 'ok' then return g; end if;
  update public.gw_incidents set status = 'closed', closed_by = p_actor, closed_at = now() where id = p_id and status = 'open';
  if not found then return 'not_found'; end if;
  perform public.admin_log_record(p_actor, 'incident_close', null, 'incident ' || p_id, null, null, null, p_request_id,
                                  'gateway.security', 'ok', p_ip, 'okay-gateway');
  return 'ok';
end $$;

-- The two gateway permissions, in admin.sql's model: owner and admin hold them. Only added the first time, so a
-- later change by the owner (which roles hold them) stays when this file runs again.
do $$
begin
  if not exists (select 1 from public.admin_permissions where permission = 'gateway.keys') then
    insert into public.admin_permissions (permission, kind, description)
      values ('gateway.keys', 'write', 'Revoke any developer API key at the gateway');
    insert into public.admin_role_permissions (role, permission) values ('owner', 'gateway.keys'), ('admin', 'gateway.keys');
  end if;
  if not exists (select 1 from public.admin_permissions where permission = 'gateway.security') then
    insert into public.admin_permissions (permission, kind, description)
      values ('gateway.security', 'read', 'Read the gateway''s security log and incidents; close them');
    insert into public.admin_role_permissions (role, permission) values ('owner', 'gateway.security'), ('admin', 'gateway.security');
  end if;
end $$;

-- ---------------------------------------------------------------------------
-- Developer reads (API keys with a scope): narrow columns only.
-- ---------------------------------------------------------------------------
create or replace function public.gw_dev_leaderboard(p_board text, p_limit int) returns jsonb
language plpgsql stable security definer set search_path = public as $$
declare r jsonb;
begin
  if to_regclass('public.leaderboards') is null then return '[]'::jsonb; end if;
  execute 'select coalesce(jsonb_agg(jsonb_build_object(''rank'', rn, ''name'', name, ''score'', score) order by rn), ''[]''::jsonb)
             from (select row_number() over (order by score desc, updated_at) as rn, name, score
                     from public.leaderboards where board = $1 order by score desc, updated_at limit $2) x'
    into r using p_board, least(greatest(coalesce(p_limit, 10), 1), 100);
  return r;
end $$;

create or replace function public.gw_dev_servers(p_game text, p_limit int) returns jsonb
language plpgsql stable security definer set search_path = public as $$
declare r jsonb;
begin
  if to_regclass('public.game_sessions') is null then return '[]'::jsonb; end if;
  execute 'select coalesce(jsonb_agg(jsonb_build_object(''name'', name, ''game'', game, ''map'', map, ''region'', region,
                                     ''players'', players, ''max_players'', max_players, ''dedicated'', dedicated,
                                     ''has_password'', has_password, ''updated_at'', updated_at) order by updated_at desc), ''[]''::jsonb)
             from (select * from public.game_sessions where updated_at > now() - interval ''5 minutes''
                      and ($1 = '''' or game = $1) order by updated_at desc limit $2) s'
    into r using coalesce(p_game, ''), least(greatest(coalesce(p_limit, 50), 1), 200);
  return r;
end $$;

create or replace function public.gw_dev_profile(p_user uuid) returns jsonb
language sql stable security definer set search_path = public as $$
  select coalesce((select jsonb_build_object('id', id, 'username', username) from public.profiles where id = p_user), '{}'::jsonb);
$$;

-- What the public routes may show from app_config (no account needed): maintenance and minimum versions.
create or replace function public.gw_public_info() returns jsonb
language sql stable security definer set search_path = public as $$
  select coalesce(jsonb_object_agg(key, value), '{}'::jsonb) from public.app_config
   where key in ('maintenance', 'maintenance.message', 'min_version.launcher', 'min_version.game', 'announcement', 'announcement.level');
$$;

-- Every gw_ function: the service role only.
do $$
declare f record;
begin
  for f in select p.oid::regprocedure as sig from pg_proc p join pg_namespace n on n.oid = p.pronamespace
            where n.nspname = 'public' and p.proname like 'gw\_%' loop
    execute format('revoke all on function %s from public, anon, authenticated', f.sig);
    execute format('grant execute on function %s to service_role', f.sig);
  end loop;
end $$;

-- ---------------------------------------------------------------------------
-- Storage rules (rollout step 1: what current clients already do keeps working)
-- ---------------------------------------------------------------------------
do $$
begin
  if to_regclass('storage.objects') is null then
    raise notice 'gateway.sql: Storage is not set up in this project yet; run this file again once it is';
    return;
  end if;
  -- releases and game-content: readable by address (public buckets), written only by the release scripts (service role).
  insert into storage.buckets (id, name, public) values ('releases', 'releases', true)
    on conflict (id) do update set public = true;
  insert into storage.buckets (id, name, public) values ('game-content', 'game-content', true)
    on conflict (id) do update set public = true;

  -- chat: was "anyone may list every file"; now a player lists only their own folder. Files stay readable by their
  -- public address (a public bucket serves /object/public/ without a policy), which is how chat shows them.
  drop policy if exists "chat files readable" on storage.objects;
  drop policy if exists "list own chat files" on storage.objects;
  create policy "list own chat files" on storage.objects for select to authenticated
    using (bucket_id = 'chat' and auth.uid()::text = (storage.foldername(name))[1]);

  -- workshop: uploads went anywhere in the bucket for any signed-in player; now only into their own folder (the
  -- launcher already uploads to <uid>/...), and they may replace, delete and list only their own files.
  drop policy if exists "workshop files readable" on storage.objects;
  drop policy if exists "upload own workshop file" on storage.objects;
  drop policy if exists "replace own workshop file" on storage.objects;
  drop policy if exists "delete own workshop file" on storage.objects;
  drop policy if exists "list own workshop files" on storage.objects;
  create policy "upload own workshop file" on storage.objects for insert to authenticated
    with check (bucket_id = 'workshop' and auth.uid()::text = (storage.foldername(name))[1]);
  create policy "replace own workshop file" on storage.objects for update to authenticated
    using (bucket_id = 'workshop' and auth.uid()::text = (storage.foldername(name))[1])
    with check (bucket_id = 'workshop' and auth.uid()::text = (storage.foldername(name))[1]);
  create policy "delete own workshop file" on storage.objects for delete to authenticated
    using (bucket_id = 'workshop' and auth.uid()::text = (storage.foldername(name))[1]);
  create policy "list own workshop files" on storage.objects for select to authenticated
    using (bucket_id = 'workshop' and auth.uid()::text = (storage.foldername(name))[1]);

  -- Nobody but the service role touches the bucket list.
  revoke insert, update, delete, truncate on storage.buckets from anon, authenticated;
end $$;

-- ---------------------------------------------------------------------------
-- The audit: tables without row-level security, buckets nobody wrote rules for, and SECURITY DEFINER functions the anon
-- key may run that are not on the reviewed list. An empty answer is the goal (tests/sql/test_gateway.sql checks it).
-- ---------------------------------------------------------------------------
create or replace function public.gw_rls_audit() returns table (kind text, name text, problem text)
language plpgsql stable security definer set search_path = public as $$
begin
  return query
    select 'table'::text, c.relname::text, 'row-level security is off'::text
      from pg_class c join pg_namespace n on n.oid = c.relnamespace
     where n.nspname = 'public' and c.relkind in ('r', 'p') and not c.relrowsecurity;
  if to_regclass('storage.buckets') is not null then
    return query
      execute 'select ''bucket''::text, id::text, ''no rules in docs/sql for this bucket''::text from storage.buckets
                where id not in (''releases'', ''game-content'', ''chat'', ''workshop'', ''projects'', ''avatars'')';   -- projects: project_sync.sql; avatars: avatars.sql
    return query
      execute 'select ''bucket''::text, id::text, ''must be public (read by address)''::text from storage.buckets
                where id in (''releases'', ''game-content'') and not public';
    -- a rule that lets anyone list a user bucket (social.sql and chat_media.sql had them: run gateway.sql after those)
    return query
      select 'storage policy'::text, p.policyname::text, 'lets anyone list every file in the bucket'::text
        from pg_policies p
       where p.schemaname = 'storage' and p.tablename = 'objects' and p.cmd in ('SELECT', 'ALL')
         and p.qual in ('(bucket_id = ''chat''::text)', '(bucket_id = ''workshop''::text)', '(bucket_id = ''avatars''::text)',
                        '(bucket_id = ''projects''::text)');
    -- any client write rule on the release buckets
    return query
      select 'storage policy'::text, p.policyname::text, 'a client may write the releases or game-content bucket'::text
        from pg_policies p
       where p.schemaname = 'storage' and p.tablename = 'objects' and p.cmd in ('INSERT', 'UPDATE', 'DELETE', 'ALL')
         and (coalesce(p.qual, '') || coalesce(p.with_check, '')) ~ 'game-content'
          or (p.schemaname = 'storage' and p.tablename = 'objects' and p.cmd in ('INSERT', 'UPDATE', 'DELETE', 'ALL')
              and (coalesce(p.qual, '') || coalesce(p.with_check, '')) ~ '''releases''' and p.policyname not like 'admins % official game');
  end if;
  -- after gateway_lockdown.sql: no client write rule may come back on the tables admin actions use
  if exists (select 1 from public.app_config where key = 'gateway.lockdown' and value = 'on') then
    return query
      select 'policy'::text, (p.tablename || ': ' || p.policyname)::text, 'a client write rule is back after gateway_lockdown.sql'::text
        from pg_policies p
       where p.schemaname = 'public' and p.cmd <> 'SELECT'
         and (p.tablename in ('site_bans', 'profile_badges', 'app_config') or (p.tablename = 'profiles' and p.policyname = 'staff verify players'));
  end if;
  return query
    select 'function'::text, p.oid::regprocedure::text, 'SECURITY DEFINER and callable with the anon key'::text
      from pg_proc p join pg_namespace n on n.oid = p.pronamespace
     where n.nspname = 'public' and p.prosecdef and has_function_privilege('anon', p.oid, 'execute')
       and p.proname like 'gw\_%';
end $$;
revoke all on function public.gw_rls_audit() from public, anon, authenticated;
grant execute on function public.gw_rls_audit() to service_role;
