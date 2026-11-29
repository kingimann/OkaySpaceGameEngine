-- LOCAL test of docs/sql/friend_extras.sql (mutual_friend_count). Each check prints "PASS <name>" or "FAIL <name>: <why>".
-- People: a, b, c, d, e, f. Accepted friendships: a-c, a-d, a-e, b-c, b-d, b-f, a-b (a and b are friends too),
-- and a pending request e-b (must not count). So a and b have c and d in common; e is only a pending friend of b.
\set QUIET on
set client_min_messages = warning;
reset role;
\ir test_helpers.sql
insert into auth.users (id, email) values
  ('00000000-0000-0000-0000-00000000000a', 'a@x'), ('00000000-0000-0000-0000-00000000000b', 'b@x'),
  ('00000000-0000-0000-0000-00000000000c', 'c@x'), ('00000000-0000-0000-0000-00000000000d', 'd@x'),
  ('00000000-0000-0000-0000-00000000000e', 'e@x'), ('00000000-0000-0000-0000-00000000000f', 'f@x');
insert into public.friendships (requester, addressee, status) values
  ('00000000-0000-0000-0000-00000000000a', '00000000-0000-0000-0000-00000000000c', 'accepted'),
  ('00000000-0000-0000-0000-00000000000d', '00000000-0000-0000-0000-00000000000a', 'accepted'),
  ('00000000-0000-0000-0000-00000000000a', '00000000-0000-0000-0000-00000000000e', 'accepted'),
  ('00000000-0000-0000-0000-00000000000c', '00000000-0000-0000-0000-00000000000b', 'accepted'),
  ('00000000-0000-0000-0000-00000000000b', '00000000-0000-0000-0000-00000000000d', 'accepted'),
  ('00000000-0000-0000-0000-00000000000b', '00000000-0000-0000-0000-00000000000f', 'accepted'),
  ('00000000-0000-0000-0000-00000000000a', '00000000-0000-0000-0000-00000000000b', 'accepted'),
  ('00000000-0000-0000-0000-00000000000e', '00000000-0000-0000-0000-00000000000b', 'pending');

select t.as_user('00000000-0000-0000-0000-00000000000a');
set role authenticated;
select t.ok('a and b share c and d (either direction of the request; a and b themselves are not counted)',
            public.mutual_friend_count('00000000-0000-0000-0000-00000000000b') = 2,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000b'));
select t.ok('a pending request does not make a mutual friend (e is only a pending friend of b)',
            public.mutual_friend_count('00000000-0000-0000-0000-00000000000e') = 0,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000e'));
select t.ok('a and f share b', public.mutual_friend_count('00000000-0000-0000-0000-00000000000f') = 1,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000f'));
select t.ok('a and c share b', public.mutual_friend_count('00000000-0000-0000-0000-00000000000c') = 1,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000c'));
select t.ok('asking about yourself is 0', public.mutual_friend_count('00000000-0000-0000-0000-00000000000a') = 0,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000a'));
select t.ok('a person nobody knows is 0', public.mutual_friend_count('00000000-0000-0000-0000-0000000000ff') = 0, 'not 0');
reset role;

select t.as_user('00000000-0000-0000-0000-00000000000f');
set role authenticated;
select t.ok('f and a share b (the same answer from the other side)', public.mutual_friend_count('00000000-0000-0000-0000-00000000000a') = 1,
            'got ' || public.mutual_friend_count('00000000-0000-0000-0000-00000000000a'));
select t.ok('the function returns a number, not a list',
            pg_typeof(public.mutual_friend_count('00000000-0000-0000-0000-00000000000a'))::text = 'integer', 'wrong type');
reset role;

select t.as_anon();
set role anon;
select t.ok('anonymous callers may not run it', t.try($q$select public.mutual_friend_count('00000000-0000-0000-0000-00000000000a')$q$) like '42501%',
            t.try($q$select public.mutual_friend_count('00000000-0000-0000-0000-00000000000a')$q$));
reset role;
