-- OkaySpace friend extras: how many friends you have in common with someone ("3 mutual friends" on their profile).
-- Run once in your Supabase project's SQL editor, AFTER social.sql (it needs public.friendships). Idempotent.
-- Until it has run, the launcher simply does not show the mutual-friends count (it hides when the call is missing).
--
-- Used by engine/include/okay/Platform/Profiles.hpp (Profiles::Load, rpc "mutual_friend_count").
-- It returns only a NUMBER, never the other person's friend list: the people in common are your own friends, and a
-- stranger's friends stay private. It is a SECURITY DEFINER function because row-level security on friendships only lets
-- you read rows that involve you, so you could not count someone else's friendships yourself.
-- Signed out (no auth.uid()) or asking about yourself it returns 0.
create or replace function public.mutual_friend_count(p_uid uuid) returns int
  language sql security definer stable set search_path = public as $$
    select count(*)::int from (
      select case when requester = auth.uid() then addressee else requester end as friend
        from public.friendships
       where status = 'accepted' and auth.uid() is not null and p_uid <> auth.uid()
         and (requester = auth.uid() or addressee = auth.uid())
      intersect
      select case when requester = p_uid then addressee else requester end
        from public.friendships
       where status = 'accepted' and (requester = p_uid or addressee = p_uid)
    ) both_friends
    where friend <> p_uid and friend <> auth.uid();
  $$;
revoke all on function public.mutual_friend_count(uuid) from public, anon;
grant execute on function public.mutual_friend_count(uuid) to authenticated;
