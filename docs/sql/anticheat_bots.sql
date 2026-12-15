-- OkayAntiCheat anti-bot review cases: what a game server's anti-bot flagged and why, for admins to review (docs/status/
-- anti_bot.md; owner request 2026-12-14: "manual review and appeal processes", "detailed evidence explaining why an
-- account was flagged").
--
-- RUN AFTER docs/sql/anticheat.sql and docs/sql/anticheat_incidents.sql (it uses is_admin, ac_is_report_server,
-- admin_log_write, ac_audit and ac_audit_role). Safe to run more than once. The project owner runs it in the Supabase SQL
-- editor; nothing runs it automatically.
--
-- What it adds:
--   * ac_bot_cases            one row per review case of a game server's anti-bot (okay/AntiCheat/Enforcement.hpp
--                             ReviewQueue): the step it reached (watch .. ban), the risk (0-100), the evidence record
--                             (signals with values and thresholds, linked accounts, recent transactions, the timeline of
--                             steps and the measures; at most 16 KiB), the player's appeal, and the admin's decision.
--                             Players appear only as the server's salted tags, never a name, address or account id
--                             (okayac::backend::FileBotCase rewrites every subject in the evidence before sending).
--   * ac_bot_case_decide()    an admin's decision: reviewing, actioned (optionally permanent) or dismissed, with a note.
--   * ac_purge_bot_cases()    deletes closed cases older than 180 days.
--
-- Who can read and write (row-level security):
--   * a game server account listed in ac_report_servers may insert its cases, read them back, and update the server's own
--     columns of them (an upsert keyed by server_id and case_id: step, risk, evidence, findings, the appeal); never
--     another server's cases;
--   * admins may read, and decide through ac_bot_case_decide (status, reviewer, note, permanent);
--   * players, the anon key and other accounts can do nothing.
-- Written for OkayAntiCheat from the design document and the PostgreSQL documentation; no outside code.

create table if not exists public.ac_bot_cases (
  id            bigserial primary key,
  created_at    timestamptz not null default now(),
  updated_at    timestamptz not null default now(),
  server_user   uuid not null default auth.uid() references auth.users on delete cascade,
  game          text not null default '' check (char_length(game) <= 64),
  server_id     text not null default '' check (char_length(server_id) <= 64),
  case_id       bigint not null check (case_id > 0),
  subject       text not null check (subject ~ '^[0-9a-f]{1,64}$'),
  rule          text not null check (rule ~ '^[a-z0-9._-]{1,64}$'),
  step          text not null check (step in ('none','watch','warn','throttle','challenge','restrict','ban')),
  risk          numeric(6,2) not null default 0 check (risk between 0 and 100),
  findings      int not null default 1 check (findings between 1 and 1000000),
  evidence      text not null default '' check (octet_length(evidence) <= 16384),
  appeal_text   text not null default '' check (char_length(appeal_text) <= 2000),
  appeal_status text not null default '' check (appeal_status in ('','open','accepted','rejected')),
  status        text not null default 'open' check (status in ('open','reviewing','actioned','dismissed')),
  reviewer      uuid references auth.users on delete set null,
  review_note   text not null default '' check (char_length(review_note) <= 1000),
  permanent     boolean not null default false,
  decided_at    timestamptz,
  unique (server_user, server_id, case_id)
);
-- Only a person makes a ban permanent, and only by confirming a case.
alter table public.ac_bot_cases drop constraint if exists ac_bot_cases_permanent_needs_action;
alter table public.ac_bot_cases add constraint ac_bot_cases_permanent_needs_action check (not permanent or (status = 'actioned' and reviewer is not null));
create index if not exists ac_bot_cases_status on public.ac_bot_cases (status, updated_at desc);
create index if not exists ac_bot_cases_subject on public.ac_bot_cases (subject, updated_at desc);
alter table public.ac_bot_cases enable row level security;

drop policy if exists "report servers file bot cases" on public.ac_bot_cases;
create policy "report servers file bot cases" on public.ac_bot_cases for insert to authenticated
  with check (server_user = auth.uid() and public.ac_is_report_server(auth.uid()));
drop policy if exists "report servers update their bot cases" on public.ac_bot_cases;
create policy "report servers update their bot cases" on public.ac_bot_cases for update to authenticated
  using (server_user = auth.uid() and public.ac_is_report_server(auth.uid()))
  with check (server_user = auth.uid());
-- (Postgres only updates rows the account can read, so a server reads its own cases; never another server's.)
drop policy if exists "report servers read their bot cases" on public.ac_bot_cases;
create policy "report servers read their bot cases" on public.ac_bot_cases for select to authenticated
  using (server_user = auth.uid() and public.ac_is_report_server(auth.uid()));
drop policy if exists "admins read bot cases" on public.ac_bot_cases;
create policy "admins read bot cases" on public.ac_bot_cases for select to authenticated using (public.is_admin(auth.uid()));
revoke all on public.ac_bot_cases from anon;
grant select, insert, update on public.ac_bot_cases to authenticated;
grant usage, select on sequence public.ac_bot_cases_id_seq to authenticated;

-- A server's insert or update keeps the admin's columns as they were (a server can't decide its own cases), stamps the
-- time, and is rate-limited (300 a minute).
create or replace function public.ac_bot_cases_guard() returns trigger
language plpgsql security definer set search_path = public as $$
declare n int;
begin
  if tg_op = 'INSERT' then
    new.server_user := auth.uid();
    new.created_at := now();
    new.status := 'open'; new.reviewer := null; new.review_note := ''; new.permanent := false; new.decided_at := null;
    select count(*) into n from public.ac_bot_cases where server_user = new.server_user and updated_at > now() - interval '1 minute';
    if n >= 300 then
      raise exception 'Too many anti-bot cases from this server; try again in a minute' using errcode = 'check_violation';
    end if;
  elsif current_setting('okay.ac_bot_decide', true) is distinct from 'on' then
    new.server_user := old.server_user; new.created_at := old.created_at; new.case_id := old.case_id; new.server_id := old.server_id;
    new.status := old.status; new.reviewer := old.reviewer; new.review_note := old.review_note; new.permanent := old.permanent;
    new.decided_at := old.decided_at;
  end if;
  new.updated_at := now();
  return new;
end $$;
drop trigger if exists ac_bot_cases_guard on public.ac_bot_cases;
create trigger ac_bot_cases_guard before insert or update on public.ac_bot_cases for each row execute function public.ac_bot_cases_guard();

create or replace function public.ac_bot_case_decide(p_id bigint, p_status text, p_note text, p_permanent boolean default false)
returns void language plpgsql security definer set search_path = public as $$
begin
  if not public.is_admin(auth.uid()) then
    raise exception 'Only admins decide anti-bot cases' using errcode = 'insufficient_privilege';
  end if;
  if p_status not in ('reviewing','actioned','dismissed') then
    raise exception 'Unknown status' using errcode = 'check_violation';
  end if;
  if p_permanent and p_status <> 'actioned' then
    raise exception 'Only a confirmed case can be made permanent' using errcode = 'check_violation';
  end if;
  perform set_config('okay.ac_bot_decide', 'on', true);
  update public.ac_bot_cases set status = p_status, reviewer = auth.uid(), review_note = left(coalesce(p_note, ''), 1000),
         permanent = coalesce(p_permanent, false), decided_at = now(),
         appeal_status = case when appeal_status = 'open' then (case when p_status = 'dismissed' then 'accepted' else 'rejected' end) else appeal_status end
   where id = p_id;
  perform set_config('okay.ac_bot_decide', 'off', true);
  if not found then
    raise exception 'No such case' using errcode = 'no_data_found';
  end if;
  insert into public.ac_audit (actor, actor_role, action, table_name, detail)
  values (auth.uid(), public.ac_audit_role(), 'decide', 'ac_bot_cases', jsonb_build_object('id', p_id, 'status', p_status, 'permanent', p_permanent));
  perform public.admin_log_write('ac_bot_case', null, 'anti-bot case ' || p_id || ': ' || p_status);
end $$;
revoke all on function public.ac_bot_case_decide(bigint, text, text, boolean) from public, anon;
grant execute on function public.ac_bot_case_decide(bigint, text, text, boolean) to authenticated;

create or replace function public.ac_purge_bot_cases() returns bigint
language plpgsql security definer set search_path = public as $$
declare n bigint;
begin
  if auth.uid() is not null and not public.is_admin(auth.uid()) then
    raise exception 'Only admins purge anti-cheat data' using errcode = 'insufficient_privilege';
  end if;
  delete from public.ac_bot_cases where status in ('actioned','dismissed') and not permanent and updated_at < now() - interval '180 days';
  get diagnostics n = row_count;
  insert into public.ac_audit (actor, actor_role, action, table_name, detail)
  values (auth.uid(), public.ac_audit_role(), 'purge', 'ac_bot_cases', jsonb_build_object('cases', n));
  return n;
end $$;
revoke all on function public.ac_purge_bot_cases() from public, anon;
grant execute on function public.ac_purge_bot_cases() to authenticated, service_role;
