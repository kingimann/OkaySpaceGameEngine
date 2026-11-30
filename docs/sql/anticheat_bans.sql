-- OkaySpace anti-cheat: address (IP) bans and fuzzy device bans (owner request 2026-11-29:
-- "for anti cheat allow hardware bans, ip bans, account bans").
--
-- RUN AFTER docs/sql/anticheat.sql (it adds to ac_bans and uses is_admin, admin_log_write and ac_audit).
-- Safe to run more than once. The project owner runs it in the Supabase SQL editor; nothing runs it automatically.
--
-- What it adds:
--   * ac_bans.hw_parts   a device ban that still holds when one part of the machine changes (a new disk):
--                        three salted, one-way hashes made on the player's machine (machine id, system volume,
--                        CPU), never the raw values. See engine/include/okay/AntiCheat/AntiCheatHardware.hpp
--                        (DeviceId) and docs/online/anticheat.md "Bans: account, address, device".
--   * ac_ip_bans         bans of one address or a whole range, IPv4 or IPv6 (CIDR), timed by default (7 days):
--                        addresses are shared (home routers, cafes, schools, mobile carriers), so a permanent
--                        address ban is a deliberate choice (until = null).
--   * ac_ban_check       for the session-ticket Edge function and admins: is this account, device or address
--                        banned now, and why / until when (a clear message for the player).
--   * ac_device_match    the fuzzy rule (same machine id, or at least two of the three parts the same).
--
-- Who can read and write: admins only (public.is_admin, docs/sql/admin.sql) through row-level security, and the
-- service key (the ticket function). Players and game clients can't read either list. Account bans stay in ac_bans.

-- ---------------------------------------------------------------------------
-- Device parts on ac_bans
-- ---------------------------------------------------------------------------
-- Three entries in a fixed order: machine id, system volume, CPU. Each is 32 lower-case hex digits (a truncated
-- HMAC-SHA256 made on the device with the game's salt) or '' when the machine didn't have that part.
create or replace function public.ac_valid_hw_parts(p text[]) returns boolean
language sql immutable as $$
  select p is not null and array_length(p, 1) = 3 and array_ndims(p) = 1
     and (select bool_and(x is not null and (x = '' or x ~ '^[0-9a-f]{32}$')) from unnest(p) as x)
     -- a usable id needs the machine id, or two other parts: a CPU model alone is shared by thousands of machines
     and (p[1] <> '' or (p[2] <> '' and p[3] <> ''));
$$;

-- Same machine: the machine id is the same, or at least two of the three parts are. One part may change (a new
-- system disk, a CPU swap) and the ban still holds. Empty parts never count.
create or replace function public.ac_device_match(a text[], b text[]) returns boolean
language sql immutable as $$
  select public.ac_valid_hw_parts(a) and public.ac_valid_hw_parts(b) and (
           (a[1] <> '' and a[1] = b[1])
        or ((case when a[1] <> '' and a[1] = b[1] then 1 else 0 end)
          + (case when a[2] <> '' and a[2] = b[2] then 1 else 0 end)
          + (case when a[3] <> '' and a[3] = b[3] then 1 else 0 end)) >= 2);
$$;

alter table public.ac_bans add column if not exists hw_parts text[];
alter table public.ac_bans drop constraint if exists ac_bans_hw_parts_ok;
alter table public.ac_bans add constraint ac_bans_hw_parts_ok check (hw_parts is null or public.ac_valid_hw_parts(hw_parts));
-- A ban names an account, a machine hash or device parts (the old rule didn't know hw_parts).
alter table public.ac_bans drop constraint if exists ac_bans_check;
alter table public.ac_bans drop constraint if exists ac_bans_who;
alter table public.ac_bans add constraint ac_bans_who check (user_id is not null or hw_hash is not null or hw_parts is not null);

-- Like user_id and hw_hash, the device parts of a ban never change after it is made (anticheat.sql's ac_bans_guard
-- keeps the others).
create or replace function public.ac_bans_parts_guard() returns trigger
language plpgsql as $$
begin
  new.hw_parts := old.hw_parts;
  return new;
end $$;
drop trigger if exists ac_bans_parts_guard on public.ac_bans;
create trigger ac_bans_parts_guard before update on public.ac_bans
  for each row execute function public.ac_bans_parts_guard();

-- ---------------------------------------------------------------------------
-- Address bans
-- ---------------------------------------------------------------------------
create table if not exists public.ac_ip_bans (
  id          bigint generated always as identity primary key,
  net         cidr not null,                                   -- 203.0.113.7/32, 198.51.100.0/24, 2001:db8::/32
  reason      text not null check (char_length(reason) between 1 and 300),
  until       timestamptz default (now() + interval '7 days'), -- null = permanent (on purpose only: addresses are shared)
  banned_by   uuid default auth.uid(),
  created_at  timestamptz not null default now(),
  lifted      boolean not null default false,
  lifted_at   timestamptz,
  lifted_by   uuid,
  lift_reason text check (char_length(lift_reason) <= 300),
  -- a ban on most of the internet is a typo: at least /8 for IPv4 and /16 for IPv6
  check ((family(net) = 4 and masklen(net) >= 8) or (family(net) = 6 and masklen(net) >= 16))
);
create index if not exists ac_ip_bans_live on public.ac_ip_bans using gist (net inet_ops) where not lifted;
alter table public.ac_ip_bans enable row level security;

drop policy if exists "admins read ip bans"   on public.ac_ip_bans;
drop policy if exists "admins add ip bans"    on public.ac_ip_bans;
drop policy if exists "admins edit ip bans"   on public.ac_ip_bans;
drop policy if exists "admins delete ip bans" on public.ac_ip_bans;
create policy "admins read ip bans"   on public.ac_ip_bans for select using (public.is_admin(auth.uid()));
create policy "admins add ip bans"    on public.ac_ip_bans for insert to authenticated with check (public.is_admin(auth.uid()));
create policy "admins edit ip bans"   on public.ac_ip_bans for update using (public.is_admin(auth.uid())) with check (public.is_admin(auth.uid()));
create policy "admins delete ip bans" on public.ac_ip_bans for delete using (public.is_admin(auth.uid()));
revoke all on public.ac_ip_bans from anon;

-- dup-allow: a trigger function edits its own table's NEW row, and plpgsql can't share that code with ac_bans_guard (another table's row type)
create or replace function public.ac_ip_bans_guard() returns trigger
language plpgsql security definer set search_path = public as $$
begin
  if tg_op = 'INSERT' then
    new.banned_by := coalesce(auth.uid(), new.banned_by); new.created_at := now();
    new.lifted := false; new.lifted_at := null; new.lifted_by := null; new.lift_reason := null;
    if new.until is not null and new.until <= now() then
      raise exception 'The ban would already be over' using errcode = 'check_violation';
    end if;
    if auth.uid() is not null then
      perform public.admin_log_write('ac_ip_ban', null, new.reason || ' (' || new.net::text || ')'
        || case when new.until is null then ' (permanent)'
                else ' (until ' || to_char(new.until at time zone 'utc', 'YYYY-MM-DD HH24:MI') || ' UTC)' end);
    end if;
    return new;
  end if;
  -- UPDATE: who, what and when it was made stay; lifting is stamped once and stays. The one change to the issuer: the service
  -- key (no auth.uid()) may clear it, which the delete-account Edge function does when that admin deletes their account.
  new.net := old.net; new.created_at := old.created_at;
  new.banned_by := case when auth.uid() is null and new.banned_by is null then null else old.banned_by end;
  if old.lifted then
    new.lifted := true; new.lifted_at := old.lifted_at; new.lifted_by := old.lifted_by;
  elsif new.lifted then
    new.lifted_at := now(); new.lifted_by := auth.uid();
    if auth.uid() is not null then
      perform public.admin_log_write('ac_ip_unban', null, 'address ban #' || new.id || coalesce(': ' || nullif(new.lift_reason, ''), ''));
    end if;
  end if;
  return new;
end $$;
drop trigger if exists ac_ip_bans_guard on public.ac_ip_bans;
create trigger ac_ip_bans_guard before insert or update on public.ac_ip_bans
  for each row execute function public.ac_ip_bans_guard();

-- Every change goes to the append-only ac_audit (anticheat.sql), like the other ban changes.
create or replace function public.ac_ip_bans_audit() returns trigger
language plpgsql security definer set search_path = public as $$
begin
  if tg_op = 'UPDATE' and to_jsonb(new) = to_jsonb(old) then return new; end if;
  insert into public.ac_audit (actor, actor_role, action, table_name, row_id, target, detail)
  values (auth.uid(), public.ac_audit_role(), 'ip_ban_' || lower(tg_op), 'ac_ip_bans', coalesce(new.id, old.id), null,
          case tg_op when 'INSERT' then jsonb_build_object('new', to_jsonb(new))
                     when 'DELETE' then jsonb_build_object('old', to_jsonb(old))
                     else jsonb_build_object('old', to_jsonb(old), 'new', to_jsonb(new)) end);
  return coalesce(new, old);
end $$;
drop trigger if exists ac_ip_bans_audit on public.ac_ip_bans;
create trigger ac_ip_bans_audit after insert or update or delete on public.ac_ip_bans
  for each row execute function public.ac_ip_bans_audit();

-- ---------------------------------------------------------------------------
-- The check the ticket service makes
-- ---------------------------------------------------------------------------
-- Is this account, machine (old single hash or the new device parts) or any of these addresses banned now?
-- Returns {"banned": false} or {"banned": true, "kind": "account" | "machine" | "address", "reason": "...",
-- "until": "<ISO time>" | null}. Addresses that don't parse are skipped (the caller passes every address its
-- proxies reported: a player can add a fake one but can't remove its real one). Same permission rule as
-- ac_is_banned: admins and the service key only.
create or replace function public.ac_ban_check(p_user uuid, p_hw_hash text default null, p_hw_parts text[] default null,
                                               p_ips text[] default null) returns jsonb
language plpgsql stable security definer set search_path = public as $$
declare b record; ip inet; s text; addrs inet[] := '{}';
begin
  if auth.uid() is not null and not public.is_admin(auth.uid()) then
    raise exception 'Only admins and game servers can look up bans' using errcode = 'insufficient_privilege';
  end if;
  select x.reason, x.until, case when p_user is not null and x.user_id = p_user then 'account' else 'machine' end as kind
    into b from public.ac_bans x
   where not x.lifted and (x.until is null or x.until > now())
     and ((p_user is not null and x.user_id = p_user)
          or (p_hw_hash ~ '^[0-9a-f]{64}$' and x.hw_hash = p_hw_hash)
          or (x.hw_parts is not null and p_hw_parts is not null and public.ac_device_match(x.hw_parts, p_hw_parts)))
   order by (x.until is null) desc, x.until desc
   limit 1;
  if found then
    return jsonb_build_object('banned', true, 'kind', b.kind, 'reason', b.reason, 'until', b.until);
  end if;
  foreach s in array coalesce(p_ips, '{}'::text[]) loop
    exit when array_length(addrs, 1) >= 8;
    begin ip := s::inet; addrs := addrs || ip; exception when others then null; end;
  end loop;
  if array_length(addrs, 1) > 0 then
    select x.reason, x.until into b from public.ac_ip_bans x
     where not x.lifted and (x.until is null or x.until > now()) and exists (select 1 from unnest(addrs) a where a <<= x.net)
     order by (x.until is null) desc, x.until desc
     limit 1;
    if found then
      return jsonb_build_object('banned', true, 'kind', 'address', 'reason', b.reason, 'until', b.until);
    end if;
  end if;
  return jsonb_build_object('banned', false);
end $$;
revoke execute on function public.ac_ban_check(uuid, text, text[], text[]) from public, anon, authenticated;
grant execute on function public.ac_ban_check(uuid, text, text[], text[]) to authenticated, service_role;
