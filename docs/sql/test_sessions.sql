-- Private test sessions: a developer shares one revision of a cloud project (docs/sql/project_sync.sql) with testers, who
-- join with a short code, play that exact snapshot and send feedback (okay/Platform/TestSessions.hpp). Run after
-- project_sync.sql (and social.sql, admin.sql, blocks.sql). Idempotent: safe to run again.
--
--   test_sessions         one shared snapshot: project, revision, title, an 8-character code, who may join ('friends': the
--                         owner's friends and people they invited; 'code': anyone holding the code), an expiry, revoked_at
--   test_session_files    the snapshot's file list, frozen when it was published (path, SHA-256, size, stored object)
--   test_session_testers  who was invited and who joined
--   test_feedback         a tester's note, with optional log or crash text
--
-- Testers read only the snapshot: its file list, and the stored contents it names (the "projects" bucket's read rule,
-- okay_private.project_object_readable), and only while the session is neither revoked nor expired. They never see the
-- live project. Everything that changes a session goes through the functions below; the tables take no direct writes
-- except feedback (by a joined tester) and deletes.
--
-- Written from the PostgreSQL documentation (row-level security, SECURITY DEFINER functions, gen_random_uuid, bytea
-- functions) and Supabase's public documentation of PostgREST RPC. Our own SQL.

create table if not exists public.test_sessions (
  id         bigint generated always as identity primary key,
  owner      uuid not null default auth.uid() references auth.users on delete cascade,
  project_id uuid not null references public.cloud_projects on delete cascade,
  revision   bigint not null,
  title      text not null default '' check (char_length(title) <= 120),
  code       text not null unique check (code ~ '^[A-HJ-NP-Z2-9]{8}$'),
  access     text not null default 'friends' check (access in ('friends', 'code')),
  created_at timestamptz not null default now(),
  expires_at timestamptz not null,
  revoked_at timestamptz
);
create index if not exists test_sessions_owner_idx on public.test_sessions (owner, created_at desc);

create table if not exists public.test_session_files (
  session_id  bigint not null references public.test_sessions on delete cascade,
  path        text not null,
  sha256      text not null,
  size        bigint not null,
  object_path text not null,
  primary key (session_id, path)
);
create index if not exists test_session_files_object_idx on public.test_session_files (object_path);

create table if not exists public.test_session_testers (
  session_id bigint not null references public.test_sessions on delete cascade,
  tester     uuid not null references auth.users on delete cascade,
  invited    boolean not null default false,
  joined_at  timestamptz,
  created_at timestamptz not null default now(),
  primary key (session_id, tester)
);
create index if not exists test_session_testers_tester_idx on public.test_session_testers (tester);

create table if not exists public.test_feedback (
  id         bigint generated always as identity primary key,
  session_id bigint not null references public.test_sessions on delete cascade,
  tester     uuid not null default auth.uid() references auth.users on delete cascade,
  note       text not null default '' check (char_length(note) <= 4000),
  log        text not null default '' check (char_length(log) <= 65536),
  crashed    boolean not null default false,
  device     text not null default '' check (char_length(device) <= 120),
  created_at timestamptz not null default now(),
  constraint test_feedback_not_empty check (char_length(note) > 0 or char_length(log) > 0 or crashed)
);
create index if not exists test_feedback_session_idx on public.test_feedback (session_id, id);

alter table public.test_sessions enable row level security;
alter table public.test_session_files enable row level security;
alter table public.test_session_testers enable row level security;
alter table public.test_feedback enable row level security;
revoke all on public.test_sessions, public.test_session_files, public.test_session_testers, public.test_feedback from anon;
revoke insert, update on public.test_sessions from authenticated;
revoke insert, update, delete on public.test_session_files from authenticated;
revoke insert, update on public.test_session_testers from authenticated;
revoke update on public.test_feedback from authenticated;

-- Is the session live (not revoked, not expired)?
create or replace function okay_private.test_session_live(p_session bigint) returns boolean
  language sql stable security definer set search_path = public, pg_temp as $$
  select exists (select 1 from public.test_sessions s where s.id = p_session and s.revoked_at is null and s.expires_at > now())
$$;
create or replace function okay_private.test_session_owner(p_session bigint) returns uuid
  language sql stable security definer set search_path = public, pg_temp as $$
  select owner from public.test_sessions where id = p_session
$$;
-- Is p_user on the session's list (invited, or joined when p_joined)?
create or replace function okay_private.test_session_member(p_session bigint, p_user uuid, p_joined boolean) returns boolean
  language sql stable security definer set search_path = public, pg_temp as $$
  select exists (select 1 from public.test_session_testers t where t.session_id = p_session and t.tester = p_user
                    and (not p_joined or t.joined_at is not null))
$$;
grant execute on function okay_private.test_session_live(bigint), okay_private.test_session_owner(bigint),
  okay_private.test_session_member(bigint, uuid, boolean) to authenticated;

drop policy if exists "test sessions - owner or tester reads" on public.test_sessions;
drop policy if exists "test sessions - owner deletes"         on public.test_sessions;
create policy "test sessions - owner or tester reads" on public.test_sessions for select
  using (owner = auth.uid() or okay_private.test_session_member(id, auth.uid(), false));
create policy "test sessions - owner deletes" on public.test_sessions for delete using (owner = auth.uid());

drop policy if exists "test files - owner or joined tester reads" on public.test_session_files;
create policy "test files - owner or joined tester reads" on public.test_session_files for select using (
  okay_private.test_session_owner(session_id) = auth.uid()
  or (okay_private.test_session_member(session_id, auth.uid(), true) and okay_private.test_session_live(session_id)));

drop policy if exists "testers - owner or self reads"   on public.test_session_testers;
drop policy if exists "testers - owner removes or leave" on public.test_session_testers;
create policy "testers - owner or self reads" on public.test_session_testers for select
  using (tester = auth.uid() or okay_private.test_session_owner(session_id) = auth.uid());
create policy "testers - owner removes or leave" on public.test_session_testers for delete
  using (tester = auth.uid() or okay_private.test_session_owner(session_id) = auth.uid());

drop policy if exists "feedback - joined tester sends"  on public.test_feedback;
drop policy if exists "feedback - owner or sender reads" on public.test_feedback;
drop policy if exists "feedback - owner or sender deletes" on public.test_feedback;
create policy "feedback - joined tester sends" on public.test_feedback for insert with check (
  tester = auth.uid() and okay_private.test_session_member(session_id, auth.uid(), true)
  and okay_private.test_session_live(session_id));
create policy "feedback - owner or sender reads" on public.test_feedback for select
  using (tester = auth.uid() or okay_private.test_session_owner(session_id) = auth.uid());
create policy "feedback - owner or sender deletes" on public.test_feedback for delete
  using (tester = auth.uid() or okay_private.test_session_owner(session_id) = auth.uid());

-- Feedback: at most 30 per tester an hour; the server owns the time.
create or replace function okay_private.test_feedback_rules() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  if (select count(*) from public.test_feedback where tester = new.tester and created_at > now() - interval '1 hour') >= 30 then
    raise exception 'okay_rule:rate_limited' using errcode = 'PT429';
  end if;
  new.created_at := now();
  return new;
end $$;
drop trigger if exists okay_test_feedback_rules on public.test_feedback;
create trigger okay_test_feedback_rules before insert on public.test_feedback
  for each row execute function okay_private.test_feedback_rules();

-- A new 8-character share code: letters and digits without the ones that look alike (0 O 1 I), 32 symbols = 40 bits.
create or replace function okay_private.new_share_code() returns text language plpgsql volatile as $$
declare
  alphabet constant text := 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
  b bytea := decode(replace(gen_random_uuid()::text, '-', ''), 'hex');
  out text := '';
begin
  for i in 0..7 loop out := out || substr(alphabet, (get_byte(b, i) % 32) + 1, 1); end loop;
  return out;
end $$;

-- Publish the project's current revision as a test session. p_access 'friends' or 'code'; p_hours 1..720 (30 days).
-- Returns {"id":..,"code":..,"revision":..,"expires_at":..}. At most 20 live sessions per developer.
create or replace function public.test_session_publish(p_project uuid, p_title text, p_access text, p_hours int)
  returns jsonb language plpgsql security definer set search_path = public, pg_temp as $$
declare me uuid := auth.uid(); proj public.cloud_projects; sid bigint; v_code text; v_exp timestamptz;
begin
  if me is null then raise exception 'okay_rule:sign_in' using errcode = 'PT401'; end if;
  select * into proj from public.cloud_projects where id = p_project;
  if not found or proj.owner <> me then raise exception 'okay_rule:no_such_project' using errcode = 'PT404'; end if;
  if proj.revision = 0 then raise exception 'okay_rule:nothing_synced' using errcode = 'PT409'; end if;
  if coalesce(p_access, '') not in ('friends', 'code') then raise exception 'okay_rule:bad_access' using errcode = 'PT400'; end if;
  if p_hours is null or p_hours < 1 or p_hours > 720 then raise exception 'okay_rule:bad_expiry' using errcode = 'PT400'; end if;
  if char_length(coalesce(p_title, '')) > 120 then raise exception 'okay_rule:bad_title' using errcode = 'PT400'; end if;
  if (select count(*) from public.test_sessions where owner = me and revoked_at is null and expires_at > now()) >= 20 then
    raise exception 'okay_rule:too_many_sessions' using errcode = 'PT403';
  end if;
  v_exp := now() + make_interval(hours => p_hours);
  for i in 1..8 loop
    v_code := okay_private.new_share_code();
    exit when not exists (select 1 from public.test_sessions where code = v_code);
  end loop;
  insert into public.test_sessions (owner, project_id, revision, title, code, access, expires_at)
    values (me, p_project, proj.revision, coalesce(p_title, ''), v_code, p_access, v_exp)
    returning id into sid;
  insert into public.test_session_files (session_id, path, sha256, size, object_path)
    select sid, f.path, f.sha256, f.size, okay_private.project_object_name(me, p_project, f.sha256)
      from public.cloud_project_files f where f.project_id = p_project and not f.deleted;
  return jsonb_build_object('id', sid, 'code', v_code, 'revision', proj.revision, 'expires_at', v_exp);
end $$;

-- Stop a session now (its files become unreadable for testers at once). True when it was live.
create or replace function public.test_session_revoke(p_session bigint) returns boolean
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  update public.test_sessions set revoked_at = now()
   where id = p_session and owner = auth.uid() and revoked_at is null;
  return found;
end $$;

-- Invite a friend (they get a notification with the code once docs/sql/notifications.sql has run).
create or replace function public.test_session_invite(p_session bigint, p_user uuid) returns boolean
  language plpgsql security definer set search_path = public, pg_temp as $$
declare me uuid := auth.uid();
begin
  if me is null or okay_private.test_session_owner(p_session) is distinct from me then
    raise exception 'okay_rule:no_such_session' using errcode = 'PT404';
  end if;
  if not okay_private.test_session_live(p_session) then raise exception 'okay_rule:session_over' using errcode = 'PT409'; end if;
  if p_user is null or p_user = me or not okay_private.are_friends(me, p_user) or okay_private.is_blocked_between(me, p_user) then
    raise exception 'okay_rule:invite_friends' using errcode = 'PT403';
  end if;
  insert into public.test_session_testers (session_id, tester, invited) values (p_session, p_user, true)
    on conflict (session_id, tester) do update set invited = true;
  return true;
end $$;

-- Join with a code. The same answer (null) for a wrong, expired, revoked or not-allowed code, so a code cannot be probed;
-- 20 tries per 10 minutes. Returns {"id":..,"title":..,"revision":..,"expires_at":..,"owner_name":..}.
create or replace function public.test_session_join(p_code text) returns jsonb
  language plpgsql security definer set search_path = public, pg_temp as $$
declare me uuid := auth.uid(); s public.test_sessions; ok boolean;
begin
  if me is null then raise exception 'okay_rule:sign_in' using errcode = 'PT401'; end if;
  perform public.ac_rate_hit('test-join:' || me::text, 20, interval '10 minutes');
  select * into s from public.test_sessions where code = upper(btrim(coalesce(p_code, '')));
  ok := found and s.revoked_at is null and s.expires_at > now() and not okay_private.is_blocked_between(s.owner, me);
  if ok and s.owner <> me and s.access = 'friends' then
    ok := okay_private.are_friends(s.owner, me) or okay_private.test_session_member(s.id, me, false);
  end if;
  if not ok then return null; end if;   -- (no error: the try must still count against the limit)
  if s.owner <> me then
    insert into public.test_session_testers (session_id, tester, joined_at) values (s.id, me, now())
      on conflict (session_id, tester) do update set joined_at = coalesce(public.test_session_testers.joined_at, now());
  end if;
  return jsonb_build_object('id', s.id, 'title', s.title, 'revision', s.revision, 'expires_at', s.expires_at,
                            'owner_name', coalesce((select username from public.profiles where id = s.owner), ''));
end $$;

revoke execute on function public.test_session_publish(uuid, text, text, int), public.test_session_revoke(bigint),
  public.test_session_invite(bigint, uuid), public.test_session_join(text) from public, anon;
grant execute on function public.test_session_publish(uuid, text, text, int), public.test_session_revoke(bigint),
  public.test_session_invite(bigint, uuid), public.test_session_join(text) to authenticated;
