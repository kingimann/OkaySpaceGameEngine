-- Server notifications: one row per thing a player should hear about, written by the server itself when it happens, so a
-- phone that was off still sees it next time (okay/Platform/Notifications.hpp reads them; the launcher's bell,
-- shared/NotificationFeed.hpp, shows them). Run after social.sql and blocks.sql; the triggers for game invites, test
-- sessions and test feedback are added only when chat_invites.sql / test_sessions.sql have run (run this file again
-- after them). Idempotent: safe to run again.
--
--   kind             written when
--   friend_request   someone sends you a friend request          (friendships insert, pending)
--   friend_accepted  someone accepts your friend request         (friendships update to accepted)
--   game_invite      someone invites you to a game              (game_invites insert)
--   message          someone sends you a direct message         (messages insert; one unread row per sender, counted)
--   test_invite      a developer invites you to a test session  (test_session_testers insert with invited)
--   test_feedback    a tester sends feedback on your session    (test_feedback insert)
--
-- Only the recipient reads, marks read or deletes their rows; nobody inserts them directly. A notification never makes
-- the action fail: an error while writing one is swallowed. Nothing is written between two players with a block.
-- At most 200 rows are kept per player (the oldest go). Push delivery (APNs / FCM) is NOT part of this: it needs keys.
--
-- Written from the PostgreSQL documentation (row-level security, column privileges, trigger functions, exception
-- blocks). Our own SQL.

create schema if not exists okay_private;
grant usage on schema okay_private to anon, authenticated, service_role;

create table if not exists public.notifications (
  id         bigint generated always as identity primary key,
  recipient  uuid not null references auth.users on delete cascade,
  kind       text not null check (kind in ('friend_request', 'friend_accepted', 'game_invite', 'message', 'test_invite', 'test_feedback')),
  actor      uuid references auth.users on delete cascade,
  actor_name text not null default '',
  payload    jsonb not null default '{}'::jsonb,
  created_at timestamptz not null default now(),
  read_at    timestamptz
);
create index if not exists notifications_recipient_idx on public.notifications (recipient, id desc);

alter table public.notifications enable row level security;
revoke all on public.notifications from anon;
revoke insert, update on public.notifications from authenticated;
grant update (read_at) on public.notifications to authenticated;

drop policy if exists "own notifications - read"   on public.notifications;
drop policy if exists "own notifications - mark"   on public.notifications;
drop policy if exists "own notifications - delete" on public.notifications;
create policy "own notifications - read"   on public.notifications for select using (recipient = auth.uid());
create policy "own notifications - mark"   on public.notifications for update using (recipient = auth.uid()) with check (recipient = auth.uid());
create policy "own notifications - delete" on public.notifications for delete using (recipient = auth.uid());

-- Write one notification. A "message" from a sender who already has an unread one is folded into it (count + 1).
create or replace function okay_private.notify(p_recipient uuid, p_kind text, p_actor uuid, p_payload jsonb)
  returns void language plpgsql security definer set search_path = public, pg_temp as $$
declare v_name text; folded bigint;
begin
  if p_recipient is null or p_recipient = p_actor then return; end if;
  begin
    if p_actor is not null and to_regclass('public.blocks') is not null
       and okay_private.is_blocked_between(p_recipient, p_actor) then return; end if;
    v_name := coalesce((select username from public.profiles where id = p_actor), '');
    if p_kind = 'message' then
      update public.notifications
         set payload = coalesce(p_payload, '{}'::jsonb)
                       || jsonb_build_object('count', coalesce((payload->>'count')::int, 1) + 1),
             created_at = now(), actor_name = v_name
       where recipient = p_recipient and kind = 'message' and actor = p_actor and read_at is null
       returning id into folded;
      if folded is not null then return; end if;
    end if;
    insert into public.notifications (recipient, kind, actor, actor_name, payload)
      values (p_recipient, p_kind, p_actor, v_name,
              case when p_kind = 'message' then coalesce(p_payload, '{}'::jsonb) || '{"count":1}'::jsonb
                   else coalesce(p_payload, '{}'::jsonb) end);
    delete from public.notifications where recipient = p_recipient and id in (
      select id from public.notifications where recipient = p_recipient order by id desc offset 200);
  exception when others then
    return;   -- a notification never makes the action itself fail
  end;
end $$;
revoke execute on function okay_private.notify(uuid, text, uuid, jsonb) from public, anon, authenticated;

-- Mark notifications read: the ids given, or all of mine when p_ids is null. Returns how many changed.
create or replace function public.notifications_mark_read(p_ids bigint[] default null) returns integer
  language plpgsql security definer set search_path = public, pg_temp as $$
declare n integer;
begin
  update public.notifications set read_at = now()
   where recipient = auth.uid() and read_at is null and (p_ids is null or id = any (p_ids));
  get diagnostics n = row_count;
  return n;
end $$;
revoke execute on function public.notifications_mark_read(bigint[]) from public, anon;
grant execute on function public.notifications_mark_read(bigint[]) to authenticated;

-- ---- the triggers ------------------------------------------------------------------------------------------------------
create or replace function okay_private.notify_friendships() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  if tg_op = 'INSERT' and new.status = 'pending' then
    perform okay_private.notify(new.addressee, 'friend_request', new.requester, jsonb_build_object('friendship_id', new.id));
  elsif tg_op = 'UPDATE' and new.status = 'accepted' and old.status is distinct from 'accepted' then
    perform okay_private.notify(new.requester, 'friend_accepted', new.addressee, jsonb_build_object('friendship_id', new.id));
  end if;
  return null;
end $$;
drop trigger if exists okay_notify_friendships on public.friendships;
create trigger okay_notify_friendships after insert or update of status on public.friendships
  for each row execute function okay_private.notify_friendships();

create or replace function okay_private.notify_messages() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  perform okay_private.notify(new.recipient, 'message', new.sender, jsonb_build_object('message_id', new.id));
  return null;
end $$;
drop trigger if exists okay_notify_messages on public.messages;
create trigger okay_notify_messages after insert on public.messages
  for each row execute function okay_private.notify_messages();

create or replace function okay_private.notify_game_invites() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  perform okay_private.notify(new.recipient, 'game_invite', new.sender,
                              jsonb_build_object('invite_id', new.id, 'invite_kind', new.kind, 'title', new.title));
  return null;
end $$;

create or replace function okay_private.notify_test_testers() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
declare s record;
begin
  if not new.invited or (tg_op = 'UPDATE' and old.invited) then return null; end if;
  select id, owner, title, code into s from public.test_sessions where id = new.session_id;
  perform okay_private.notify(new.tester, 'test_invite', s.owner,
                              jsonb_build_object('session_id', s.id, 'title', s.title, 'code', s.code));
  return null;
end $$;

create or replace function okay_private.notify_test_feedback() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
declare s record;
begin
  select id, owner, title into s from public.test_sessions where id = new.session_id;
  perform okay_private.notify(s.owner, 'test_feedback', new.tester,
                              jsonb_build_object('session_id', s.id, 'title', s.title, 'feedback_id', new.id, 'crashed', new.crashed));
  return null;
end $$;

do $$
begin
  if to_regclass('public.game_invites') is not null then
    drop trigger if exists okay_notify_game_invites on public.game_invites;
    create trigger okay_notify_game_invites after insert on public.game_invites
      for each row execute function okay_private.notify_game_invites();
  end if;
  if to_regclass('public.test_session_testers') is not null then
    drop trigger if exists okay_notify_test_testers on public.test_session_testers;
    create trigger okay_notify_test_testers after insert or update of invited on public.test_session_testers
      for each row execute function okay_private.notify_test_testers();
  end if;
  if to_regclass('public.test_feedback') is not null then
    drop trigger if exists okay_notify_test_feedback on public.test_feedback;
    create trigger okay_notify_test_feedback after insert on public.test_feedback
      for each row execute function okay_private.notify_test_feedback();
  end if;
end $$;
