-- OkayAntiCheat evidence log: one row per enforcement decision (docs/online/okay_anticheat.md section 12.5; owner request
-- 2026-11-29: "evidence logging ... false-positive protection").
--
-- RUN AFTER docs/sql/anticheat.sql (it uses is_admin, ac_report_servers, admin_log_write and ac_audit).
-- Safe to run more than once. The project owner runs it in the Supabase SQL editor; nothing runs it automatically.
--
-- What it adds:
--   * ac_incidents          what a game server's anti-cheat decided and why: the rule, its category and severity, the
--                           level (log, warn, block, disconnect, ban), where the finding came from (client or server),
--                           the rule-pack version, minimal evidence (at most 4 KiB of text) and the record's hash chain
--                           (record_hash / prev_hash, the same as the server's own okay_anticheat_incidents.log, so an
--                           admin can check one against the other: engine/include/okay/AntiCheat/IncidentLog.hpp).
--                           The player appears only as the server's salted tag ("subject"), never a name, address,
--                           account id or machine id.
--   * ac_purge_incidents()  deletes rows older than 90 days (the SQL editor, pg_cron or an admin).
--
-- Who can read and write (row-level security):
--   * a game server account listed in ac_report_servers may INSERT rows (stamped with its own account id);
--   * admins may read and delete; nobody may change a row (the table is append-only);
--   * players, the anon key and other accounts can do nothing.
-- Written for OkayAntiCheat from the design document and the PostgreSQL documentation; no outside code.

create table if not exists public.ac_incidents (
  id            bigserial primary key,
  created_at    timestamptz not null default now(),
  server_user   uuid not null default auth.uid() references auth.users on delete cascade,
  game          text not null default '' check (char_length(game) <= 64),
  server_id     text not null default '' check (char_length(server_id) <= 64),
  subject       text not null check (subject ~ '^[0-9a-f]{1,64}$'),
  rule          text not null check (rule ~ '^[a-z0-9._-]{1,64}$'),
  category      text not null check (category in ('injection','memory','process','file','automation','driver','debugger','gameplay','other')),
  severity      int  not null check (severity between 1 and 5),
  devtool       boolean not null default false,
  source        text not null check (source in ('client','server')),
  level         text not null check (level in ('log','warn','block','disconnect','ban')),
  ban_hours     numeric(6,2) not null default 0 check (ban_hours between 0 and 24),
  why           text not null default '' check (char_length(why) <= 1000),
  pack_version  bigint not null default 0 check (pack_version >= 0),
  evidence      text not null default '' check (octet_length(evidence) <= 4096),
  record_hash   text not null check (record_hash ~ '^[0-9a-f]{64}$'),
  prev_hash     text not null default '' check (prev_hash = '' or prev_hash ~ '^[0-9a-f]{64}$')
);
-- A ban that came from a client finding, or from a developer tool, is impossible by design: refuse it if a server sends one.
alter table public.ac_incidents drop constraint if exists ac_incidents_no_client_ban;
alter table public.ac_incidents add constraint ac_incidents_no_client_ban check (not (level = 'ban' and (source = 'client' or devtool)));
create index if not exists ac_incidents_created on public.ac_incidents (created_at);
create index if not exists ac_incidents_subject on public.ac_incidents (subject, created_at desc);
alter table public.ac_incidents enable row level security;

-- Is this account a report server? (ac_report_servers is readable by admins only, so the policy asks through this.)
create or replace function public.ac_is_report_server(uid uuid) returns boolean
language sql stable security definer set search_path = public as $$
  select uid is not null and exists (select 1 from public.ac_report_servers s where s.user_id = uid);
$$;
revoke all on function public.ac_is_report_server(uuid) from public, anon;
grant execute on function public.ac_is_report_server(uuid) to authenticated, service_role;

drop policy if exists "report servers file incidents" on public.ac_incidents;
create policy "report servers file incidents" on public.ac_incidents for insert to authenticated
  with check (server_user = auth.uid() and public.ac_is_report_server(auth.uid()));
drop policy if exists "admins read incidents" on public.ac_incidents;
create policy "admins read incidents" on public.ac_incidents for select to authenticated using (public.is_admin(auth.uid()));
drop policy if exists "admins delete incidents" on public.ac_incidents;
create policy "admins delete incidents" on public.ac_incidents for delete to authenticated using (public.is_admin(auth.uid()));
-- No update policy: rows are never changed.
revoke all on public.ac_incidents from anon;
grant select, insert, delete on public.ac_incidents to authenticated;
grant usage, select on sequence public.ac_incidents_id_seq to authenticated;

-- A server may file at most 600 incidents a minute (a broken or hostile server cannot fill the table).
create or replace function public.ac_incidents_guard() returns trigger
language plpgsql security definer set search_path = public as $$
declare n int;
begin
  new.server_user := auth.uid();
  new.created_at := now();
  select count(*) into n from public.ac_incidents where server_user = new.server_user and created_at > now() - interval '1 minute';
  if n >= 600 then
    raise exception 'Too many anti-cheat incidents from this server; try again in a minute' using errcode = 'check_violation';
  end if;
  return new;
end $$;
drop trigger if exists ac_incidents_guard on public.ac_incidents;
create trigger ac_incidents_guard before insert on public.ac_incidents for each row execute function public.ac_incidents_guard();

create or replace function public.ac_purge_incidents() returns bigint
language plpgsql security definer set search_path = public as $$
declare n bigint;
begin
  if auth.uid() is not null and not public.is_admin(auth.uid()) then
    raise exception 'Only admins purge anti-cheat data' using errcode = 'insufficient_privilege';
  end if;
  delete from public.ac_incidents where created_at < now() - interval '90 days';
  get diagnostics n = row_count;
  insert into public.ac_audit (actor, actor_role, action, table_name, detail)
  values (auth.uid(), public.ac_audit_role(), 'purge', 'ac_incidents', jsonb_build_object('incidents', n));
  if auth.uid() is not null then
    perform public.admin_log_write('ac_purge', null, n || ' anti-cheat incidents older than 90 days');
  end if;
  return n;
end $$;
revoke all on function public.ac_purge_incidents() from public, anon;
grant execute on function public.ac_purge_incidents() to authenticated, service_role;
