-- LOCAL test of the mobile app's server side: docs/sql/project_sync.sql, test_sessions.sql, notifications.sql,
-- avatars.sql and workshop_platforms.sql. Each check prints "PASS <name>" or "FAIL <name>: <why>" as a WARNING.
-- alice = the developer, bob = her friend (a tester), carol = a stranger, dave = blocked by alice.
\ir four_players.sql
\set P1 '11111111-1111-1111-1111-111111111111'
\set H1 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'
\set H2 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb'
insert into public.friendships (requester, addressee, status)
  values ('00000000-0000-0000-0000-0000000000a1', '00000000-0000-0000-0000-0000000000b2', 'accepted');
insert into public.blocks (blocker, blocked) values ('00000000-0000-0000-0000-0000000000a1', '00000000-0000-0000-0000-0000000000d4');

-- ======================= cloud_projects ======================================
select t.as_user(:'A'); set role authenticated;
select t.ok('alice creates a project', t.try($$insert into public.cloud_projects (id, name) values ('11111111-1111-1111-1111-111111111111', '  My Game ')$$) = 'ok');
select t.ok('owner is filled from the JWT', t.val($$select owner from public.cloud_projects$$) = :'A');
select t.ok('the name is trimmed', t.val($$select name from public.cloud_projects$$) = 'My Game');
select t.ok('a project cannot start at another revision', t.try($$insert into public.cloud_projects (name, revision) values ('x', 7)$$) like '42501:%');
select t.ok('a project cannot be made for someone else',
  t.try($$insert into public.cloud_projects (owner, name) values ('00000000-0000-0000-0000-0000000000b2', 'x')$$) like '42501:%');
select t.ok('an empty name is refused', t.try($$insert into public.cloud_projects (name) values ('   ')$$) like '23514:%');
select t.ok('alice renames her project', t.try($$update public.cloud_projects set name = 'Space Game'$$) = 'ok');
select t.ok('the revision cannot be set by a client', t.try($$update public.cloud_projects set revision = 99$$) like '42501:%');
select t.ok('files cannot be written directly',
  t.try($$insert into public.cloud_project_files (project_id, path, revision) values ('11111111-1111-1111-1111-111111111111', 'a', 1)$$) like '42501:%');
reset role;
select t.as_user(:'C'); set role authenticated;
select t.ok('a stranger sees no projects', t.cnt($$select 1 from public.cloud_projects$$) = 0);
select t.ok('a stranger cannot rename it', (select t.try($$update public.cloud_projects set name = 'mine'$$) = 'ok')
  and (select name from public.cloud_projects where id = '11111111-1111-1111-1111-111111111111') is null);
select t.ok('a stranger cannot commit to it',
  t.try($$select public.project_commit('11111111-1111-1111-1111-111111111111', 0, 'x', '[{"path":"a","deleted":true}]')$$) like 'PT404:%');
reset role;
select t.as_anon(); set role anon;
select t.ok('anon cannot read projects', t.try($$select * from public.cloud_projects$$) like '42501:%');
select t.ok('anon cannot commit', t.try($$select public.project_commit('11111111-1111-1111-1111-111111111111', 0, 'x', '[]')$$) like '42501:%');
reset role;
select t.ok('stranger''s rename did nothing', (select name from public.cloud_projects) = 'Space Game');

-- ======================= the projects bucket =================================
select t.as_user(:'A'); set role authenticated;
select t.ok('alice stores a content under her project',
  t.try(format($q$insert into storage.objects (bucket_id, name) values ('projects', %L)$q$, :'A' || '/' || :'P1' || '/' || :'H1')) = 'ok');
select t.ok('a name that is not a SHA-256 is refused',
  t.try(format($q$insert into storage.objects (bucket_id, name) values ('projects', %L)$q$, :'A' || '/' || :'P1' || '/notahash')) like '42501:%');
select t.ok('a project that is not hers is refused',
  t.try(format($q$insert into storage.objects (bucket_id, name) values ('projects', %L)$q$, :'A' || '/22222222-2222-2222-2222-222222222222/' || :'H2')) like '42501:%');
select t.ok('alice reads her stored content', t.cnt($$select 1 from storage.objects where bucket_id = 'projects'$$) = 1);
reset role;
select t.ok('the projects bucket is private', (select not public from storage.buckets where id = 'projects'));
select t.ok('the projects bucket caps a file at 50 MB', (select file_size_limit from storage.buckets where id = 'projects') = 52428800);
select t.as_user(:'C'); set role authenticated;
select t.ok('carol cannot store into alice''s folder',
  t.try(format($q$insert into storage.objects (bucket_id, name) values ('projects', %L)$q$, :'A' || '/' || :'P1' || '/' || :'H2')) like '42501:%');
select t.ok('carol cannot read alice''s contents', t.cnt($$select 1 from storage.objects where bucket_id = 'projects'$$) = 0);
select t.ok('carol cannot delete alice''s contents', (select t.try($$delete from storage.objects where bucket_id = 'projects'$$) = 'ok'));
reset role;
select t.ok('alice''s content survived carol''s delete', (select count(*) from storage.objects where bucket_id = 'projects') = 1);

-- ======================= project_commit ======================================
select t.as_user(:'A'); set role authenticated;
select t.ok('commit from revision 0 gives revision 1', t.val(format($q$select public.project_commit(%L, 0, 'phone',
  %L::jsonb)$q$, :'P1', '[{"path":"Assets/Scenes/Main.okayscene","sha256":"' || :'H1' || '","size":120}]')) = '1');
select t.ok('the file row has the revision and device', t.val($$select revision || '/' || device from public.cloud_project_files$$) = '1/phone');
select t.ok('the project revision went up', t.val($$select revision from public.cloud_projects$$) = '1');
select t.ok('a commit from an old revision is refused as stale', t.try(format($q$select public.project_commit(%L, 0, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"b.txt","sha256":"' || :'H1' || '","size":1}]')) like 'PT409:okay_rule:stale_revision');
select t.ok('a content that was never stored is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"b.txt","sha256":"' || :'H2' || '","size":1}]')) like 'PT409:okay_rule:content_missing');
select t.ok('a path with .. is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"../evil","sha256":"' || :'H1' || '","size":1}]')) like 'PT400:okay_rule:bad_path');
select t.ok('an absolute path is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"/etc/x","sha256":"' || :'H1' || '","size":1}]')) like 'PT400:okay_rule:bad_path');
select t.ok('a backslash path is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"a\\\\b","sha256":"' || :'H1' || '","size":1}]')) like 'PT400:okay_rule:bad_path');
select t.ok('a file over 50 MB is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc',
  %L::jsonb)$q$, :'P1', '[{"path":"big.bin","sha256":"' || :'H1' || '","size":52428801}]')) like 'PT413:okay_rule:file_too_big');
select t.ok('a refused commit changed nothing', t.val($$select revision from public.cloud_projects$$) = '1');
select t.ok('an empty commit is refused', t.try(format($q$select public.project_commit(%L, 1, 'pc', '[]')$q$, :'P1')) like 'PT400:%');
select t.ok('a deletion is a tombstone at the next revision', t.val(format($q$select public.project_commit(%L, 1, 'pc',
  '[{"path":"Assets/Scenes/Main.okayscene","deleted":true}]')$q$, :'P1')) = '2');
select t.ok('the tombstone stays in the list', t.val($$select deleted::text || '/' || revision from public.cloud_project_files$$) = 'true/2');
select t.ok('the file comes back at revision 3', t.val(format($q$select public.project_commit(%L, 2, 'phone',
  %L::jsonb)$q$, :'P1', '[{"path":"Assets/Scenes/Main.okayscene","sha256":"' || :'H1' || '","size":120},{"path":"a.txt","sha256":"' || :'H1' || '","size":120}]')) = '3');
reset role;
-- the per-project limits
select t.as_user(:'A'); set role authenticated;
select t.ok('more than 5000 changes in one commit are refused', t.try(format($q$select public.project_commit(%L, 3, 'pc', %L::jsonb)$q$, :'P1',
  (select jsonb_agg(jsonb_build_object('path', 'f' || i, 'deleted', true)) from generate_series(1, 5001) i)::text)) like 'PT413:%');
reset role;
-- 50 projects per player
select t.as_user(:'C'); set role authenticated;
select t.ok('a player can make 50 projects', (select count(*) from generate_series(1, 50) i
  where t.try(format($q$insert into public.cloud_projects (name) values ('p%s')$q$, i)) = 'ok') = 50);
select t.ok('the 51st project is refused', t.try($$insert into public.cloud_projects (name) values ('one too many')$$) like 'PT403:okay_rule:too_many_projects');
select t.ok('a player can delete a project', t.try($$delete from public.cloud_projects where name = 'p1'$$) = 'ok' and t.cnt($$select 1 from public.cloud_projects$$) = 49);
reset role;

-- ======================= test sessions =======================================
select t.as_user(:'A'); set role authenticated;
select set_config('t.pub', public.test_session_publish(:'P1', 'Beta 1', 'friends', 48)::text, false);
select t.ok('alice publishes a test session', current_setting('t.pub')::jsonb ? 'code');
select t.ok('the code is 8 easy-to-read characters', (current_setting('t.pub')::jsonb->>'code') ~ '^[A-HJ-NP-Z2-9]{8}$');
select t.ok('the snapshot is the current revision', (current_setting('t.pub')::jsonb->>'revision') = '3');
select t.ok('the snapshot froze the live files', t.cnt($$select 1 from public.test_session_files$$) = 2);
select t.ok('a bad access word is refused', t.try(format($q$select public.test_session_publish(%L, 'x', 'everyone', 1)$q$, :'P1')) like 'PT400:%');
select t.ok('an expiry over 30 days is refused', t.try(format($q$select public.test_session_publish(%L, 'x', 'code', 721)$q$, :'P1')) like 'PT400:%');
select t.ok('sessions cannot be inserted directly', t.try(format($q$insert into public.test_sessions (project_id, revision, code, expires_at) values (%L, 3, 'ABCDEFGH', now() + interval '1 day')$q$, :'P1')) like '42501:%');
select t.ok('a session cannot be un-revoked by update', t.try($$update public.test_sessions set expires_at = now() + interval '9 days'$$) like '42501:%');
reset role;
select set_config('t.code', current_setting('t.pub')::jsonb->>'code', false);
select set_config('t.sid', current_setting('t.pub')::jsonb->>'id', false);
-- alice keeps working: the live project moves on, the snapshot does not
select t.as_user(:'A'); set role authenticated;
select t.ok('alice commits after publishing', t.val(format($q$select public.project_commit(%L, 3, 'pc', '[{"path":"a.txt","deleted":true}]')$q$, :'P1')) = '4');
reset role;
select t.ok('the snapshot still lists a.txt', (select count(*) from public.test_session_files where path = 'a.txt') = 1);

-- a stranger with the code (friends-only session)
select t.as_user(:'C'); set role authenticated;
select t.ok('a stranger cannot join a friends-only session', t.val(format($q$select public.test_session_join(%L)$q$, current_setting('t.code'))) = '<null>');
select t.ok('a stranger cannot read the snapshot', t.cnt($$select 1 from public.test_session_files$$) = 0);
select t.ok('a wrong code reads the same as a refusal', t.val($$select public.test_session_join('ZZZZZZZZ')$$) = '<null>');
select t.ok('a stranger cannot send feedback', t.try(format($q$insert into public.test_feedback (session_id, note) values (%s, 'hi')$q$, current_setting('t.sid'))) like '42501:%');
reset role;
-- bob, alice's friend
select t.as_user(:'B'); set role authenticated;
select t.ok('bob sees nothing before joining', t.cnt($$select 1 from public.test_sessions$$) = 0 and t.cnt($$select 1 from public.test_session_files$$) = 0);
select t.ok('bob joins with the code (lower case, spaces)', t.val(format($q$select public.test_session_join(%L)->>'title'$q$, '  ' || lower(current_setting('t.code')) || ' ')) = 'Beta 1');
select t.ok('the join says whose session it is', t.val(format($q$select public.test_session_join(%L)->>'owner_name'$q$, current_setting('t.code'))) = 'alice');
select t.ok('bob reads the snapshot''s file list', t.cnt($$select 1 from public.test_session_files$$) = 2);
select t.ok('bob reads the snapshot''s stored content', t.cnt($$select 1 from storage.objects where bucket_id = 'projects'$$) = 1);
select t.ok('bob still cannot read the live project', t.cnt($$select 1 from public.cloud_projects$$) = 0 and t.cnt($$select 1 from public.cloud_project_files$$) = 0);
select t.ok('bob cannot store into alice''s folder',
  t.try(format($q$insert into storage.objects (bucket_id, name) values ('projects', %L)$q$, :'A' || '/' || :'P1' || '/' || :'H2')) like '42501:%');
select t.ok('bob sends feedback', t.try(format($q$insert into public.test_feedback (session_id, note, log, crashed, device) values (%s, 'jump is floaty', 'stack: main', true, 'Pixel')$q$, current_setting('t.sid'))) = 'ok');
select t.ok('empty feedback is refused', t.try(format($q$insert into public.test_feedback (session_id) values (%s)$q$, current_setting('t.sid'))) like '23514:%');
select t.ok('feedback cannot be sent in someone else''s name',
  t.try(format($q$insert into public.test_feedback (session_id, tester, note) values (%s, %L, 'x')$q$, current_setting('t.sid'), :'C')) like '42501:%');
select t.ok('feedback is not edited', t.try($$update public.test_feedback set note = 'changed'$$) like '42501:%');
select t.ok('bob cannot revoke alice''s session', t.val(format($q$select public.test_session_revoke(%s)$q$, current_setting('t.sid'))) = 'false');
reset role;
select t.as_user(:'C'); set role authenticated;
select t.ok('a stranger reads no feedback', t.cnt($$select 1 from public.test_feedback$$) = 0);
reset role;
select t.as_user(:'A'); set role authenticated;
select t.ok('alice reads the feedback', t.val($$select note || '|' || crashed from public.test_feedback$$) = 'jump is floaty|true');
select t.ok('alice sees who joined', t.cnt($$select 1 from public.test_session_testers where joined_at is not null$$) = 1);
select t.ok('alice cannot invite a stranger', t.try(format($q$select public.test_session_invite(%s, %L)$q$, current_setting('t.sid'), :'C')) like 'PT403:%');
select t.ok('alice cannot invite someone she blocked', t.try(format($q$select public.test_session_invite(%s, %L)$q$, current_setting('t.sid'), :'D')) like 'PT403:%');
-- a code session: anyone holding the code
select set_config('t.pub2', public.test_session_publish(:'P1', 'Open beta', 'code', 1)::text, false);
reset role;
select t.as_user(:'C'); set role authenticated;
select t.ok('a stranger joins a code session', t.val(format($q$select public.test_session_join(%L)->>'title'$q$, current_setting('t.pub2')::jsonb->>'code')) = 'Open beta');
reset role;
select t.as_user(:'D'); set role authenticated;
select t.ok('someone alice blocked cannot join even with the code', t.val(format($q$select public.test_session_join(%L)$q$, current_setting('t.pub2')::jsonb->>'code')) = '<null>');
reset role;
-- revoke
select t.as_user(:'A'); set role authenticated;
select t.ok('alice revokes the first session', t.val(format($q$select public.test_session_revoke(%s)$q$, current_setting('t.sid'))) = 'true');
reset role;
select t.as_user(:'B'); set role authenticated;
select t.ok('after a revoke bob reads no files', t.cnt(format($q$select 1 from public.test_session_files where session_id = %s$q$, current_setting('t.sid'))) = 0);
select t.ok('after a revoke bob reads no stored content', t.cnt($$select 1 from storage.objects where bucket_id = 'projects'$$) = 0);
select t.ok('after a revoke the code no longer joins', t.val(format($q$select public.test_session_join(%L)$q$, current_setting('t.code'))) = '<null>');
select t.ok('after a revoke no feedback is taken', t.try(format($q$insert into public.test_feedback (session_id, note) values (%s, 'late')$q$, current_setting('t.sid'))) like '42501:%');
reset role;
-- expiry (moved into the past by the test, as the server's clock would)
update public.test_sessions set expires_at = now() - interval '1 minute' where title = 'Open beta';
select t.as_user(:'C'); set role authenticated;
select t.ok('an expired session shows no files', t.cnt($$select 1 from public.test_session_files$$) = 0);
reset role;
-- joining is rate limited (a code cannot be guessed)
select t.as_user(:'C'); set role authenticated;
select t.ok('20 join tries per 10 minutes, then refused', (select count(*) from generate_series(1, 25) i
  where t.try($$select public.test_session_join('QQQQQQQQ')$$) <> 'ok') >= 1);
reset role;

-- ======================= notifications =======================================
delete from public.notifications;
select t.as_user(:'C'); set role authenticated;
select t.ok('carol sends alice a friend request', t.try(format($q$insert into public.friendships (addressee) values (%L)$q$, :'A')) = 'ok');
reset role;
select t.ok('alice got a friend_request row', (select count(*) from public.notifications where recipient = :'A' and kind = 'friend_request' and actor_name = 'carol') = 1);
select t.as_user(:'A'); set role authenticated;
select t.ok('alice accepts', t.try(format($q$update public.friendships set status = 'accepted' where requester = %L$q$, :'C')) = 'ok');
reset role;
select t.ok('carol got a friend_accepted row', (select count(*) from public.notifications where recipient = :'C' and kind = 'friend_accepted') = 1);
select t.as_user(:'B'); set role authenticated;
select t.ok('bob sends alice two messages', t.try(format($q$insert into public.messages (recipient, body) values (%L, 'hi'), (%L, 'you there?')$q$, :'A', :'A')) = 'ok');
select t.ok('bob invites alice to a game', t.try(format($q$insert into public.game_invites (recipient, kind, title, link) values (%L, 'game', 'Space', 'okay://join?code=K')$q$, :'A')) = 'ok');
reset role;
select t.ok('two messages from one sender fold into one unread row', (select (payload->>'count')::int from public.notifications where recipient = :'A' and kind = 'message') = 2);
select t.ok('alice got a game_invite row', (select payload->>'title' from public.notifications where recipient = :'A' and kind = 'game_invite') = 'Space');
select t.as_user(:'A'); set role authenticated;
select set_config('t.pub3', public.test_session_publish(:'P1', 'Beta 2', 'friends', 24)::text, false);
select t.ok('alice invites bob to a test session', t.try(format($q$select public.test_session_invite(%s, %L)$q$, current_setting('t.pub3')::jsonb->>'id', :'B')) = 'ok');
reset role;
select t.ok('bob got a test_invite row with the code', (select payload->>'code' from public.notifications where recipient = :'B' and kind = 'test_invite') = current_setting('t.pub3')::jsonb->>'code');
select t.as_user(:'B'); set role authenticated;
select t.ok('bob joins and sends feedback', t.try(format($q$select public.test_session_join(%L)$q$, current_setting('t.pub3')::jsonb->>'code')) = 'ok'
  and t.try(format($q$insert into public.test_feedback (session_id, note) values (%s, 'great')$q$, current_setting('t.pub3')::jsonb->>'id')) = 'ok');
reset role;
select t.ok('alice got a test_feedback row', (select count(*) from public.notifications where recipient = :'A' and kind = 'test_feedback') = 1);
-- recipient-only access
select t.as_user(:'B'); set role authenticated;
select t.ok('bob reads only his own notifications', t.cnt($$select 1 from public.notifications$$) = (select count(*) from public.notifications where recipient = :'B'));
select t.ok('bob cannot mark alice''s read', t.val($$select public.notifications_mark_read(null)$$) = '1');
select t.ok('bob cannot insert a notification', t.try(format($q$insert into public.notifications (recipient, kind) values (%L, 'message')$q$, :'A')) like '42501:%');
select t.ok('bob cannot rewrite a notification', t.try($$update public.notifications set payload = '{}'$$) like '42501:%');
reset role;
select t.ok('alice''s rows are still unread', (select count(*) from public.notifications where recipient = :'A' and read_at is null) = 4);
select t.as_user(:'A'); set role authenticated;
select t.ok('alice marks one read', t.val(format($q$select public.notifications_mark_read(array[%s]::bigint[])$q$,
  (select id from public.notifications where recipient = '00000000-0000-0000-0000-0000000000a1' and kind = 'game_invite'))) = '1');
select t.ok('alice marks the rest read', t.val($$select public.notifications_mark_read()$$) = '3');
select t.ok('alice deletes one', t.try($$delete from public.notifications where kind = 'friend_request'$$) = 'ok' and t.cnt($$select 1 from public.notifications$$) = 3);
reset role;
select t.as_anon(); set role anon;
select t.ok('anon reads no notifications', t.try($$select * from public.notifications$$) like '42501:%');
reset role;
-- a read message notification is not folded into: a new one starts
select t.as_user(:'B'); set role authenticated;
select t.ok('bob sends another message', t.try(format($q$insert into public.messages (recipient, body) values (%L, 'again')$q$, :'A')) = 'ok');
reset role;
select t.ok('a new unread message row starts at 1', (select (payload->>'count')::int from public.notifications where recipient = :'A' and kind = 'message' and read_at is null) = 1);
-- blocks: nothing between blocked players (dave blocks carol)
insert into public.blocks (blocker, blocked) values (:'D', :'C');
select okay_private.notify(:'D', 'message', :'C', '{}'::jsonb);
select t.ok('no notification across a block', (select count(*) from public.notifications where recipient = :'D') = 0);
-- at most 200 kept
select okay_private.notify(:'C', 'friend_request', :'B', '{}'::jsonb) from generate_series(1, 210);
select t.ok('at most 200 notifications are kept', (select count(*) from public.notifications where recipient = :'C') = 200);
-- a broken notification never breaks the action
alter table public.notifications add constraint t_break check (kind <> 'message') not valid;
select t.as_user(:'B'); set role authenticated;
select t.ok('a message still sends when its notification fails', t.try(format($q$insert into public.messages (recipient, body) values (%L, 'still works')$q$, :'C')) = 'ok');
reset role;
alter table public.notifications drop constraint t_break;

-- ======================= avatars =============================================
select t.ok('the avatars bucket is public', (select public from storage.buckets where id = 'avatars'));
select t.ok('the avatars bucket caps a picture at 1 MB', (select file_size_limit from storage.buckets where id = 'avatars') = 1048576);
select t.ok('the avatars bucket takes only pictures', (select allowed_mime_types from storage.buckets where id = 'avatars') = array['image/png', 'image/jpeg', 'image/webp']);
select t.as_user(:'A'); set role authenticated;
select t.ok('alice uploads her avatar', t.try(format($q$insert into storage.objects (bucket_id, name) values ('avatars', %L)$q$, :'A' || '/a1.png')) = 'ok');
select t.ok('not into a sub-folder', t.try(format($q$insert into storage.objects (bucket_id, name) values ('avatars', %L)$q$, :'A' || '/x/a.png')) like '42501:%');
select t.ok('not into someone else''s folder', t.try(format($q$insert into storage.objects (bucket_id, name) values ('avatars', %L)$q$, :'B' || '/a.png')) like '42501:%');
select t.ok('alice lists her own avatar folder', t.cnt($$select 1 from storage.objects where bucket_id = 'avatars'$$) = 1);
select t.ok('ten pictures at most', (select count(*) from generate_series(2, 12) i
  where t.try(format($q$insert into storage.objects (bucket_id, name) values ('avatars', %L)$q$, :'A' || '/a' || i || '.png')) = 'ok') = 9);
reset role;
select t.as_anon(); set role anon;
select t.ok('anon cannot list avatar files (pictures are read by address)', t.cnt($$select 1 from storage.objects where bucket_id = 'avatars'$$) = 0);
select t.ok('anon cannot upload an avatar', t.try(format($q$insert into storage.objects (bucket_id, name) values ('avatars', %L)$q$, :'A' || '/z.png')) like '42501:%');
reset role;
select t.as_user(:'B'); set role authenticated;
select t.ok('bob cannot delete alice''s avatar', (select t.try($$delete from storage.objects where bucket_id = 'avatars'$$) = 'ok'));
select t.ok('bob cannot list alice''s avatar folder', t.cnt($$select 1 from storage.objects where bucket_id = 'avatars'$$) = 0);
reset role;
select t.ok('alice''s avatars survived', (select count(*) from storage.objects where bucket_id = 'avatars') = 10);
select t.as_user(:'A'); set role authenticated;
select t.ok('an outside avatar link still saves', t.try($$update public.profiles set avatar_url = 'https://example.com/me.png' where username = 'alice'$$) = 'ok');
reset role;
select t.ok('the outside link was kept', (select avatar_url from public.profiles where username = 'alice') = 'https://example.com/me.png');

-- ======================= workshop platforms ==================================
select t.ok('older listings default to Windows programs', (select column_default from information_schema.columns
  where table_name = 'workshop_items' and column_name = 'package_kind') like '%windows_exe%');
select t.as_user(:'A'); set role authenticated;
select t.try(format($q$insert into storage.objects (bucket_id, name) values ('workshop', %L), ('workshop', %L)$q$, :'A' || '/game.zip', :'A' || '/game.EXE'));
select set_config('t.zip', 'http://h/storage/v1/object/public/workshop/' || :'A' || '/game.zip', false);
select t.ok('a data-folder game for phones is accepted', t.try(format($q$insert into public.workshop_items (title, kind, platforms, package_kind, storage_path)
  values ('Phone game', 'game', array['android', 'ios', 'windows'], 'data', %L)$q$, current_setting('t.zip'))) = 'ok');
select t.ok('a Windows program cannot claim Android', t.try(format($q$insert into public.workshop_items (title, kind, platforms, package_kind, storage_path)
  values ('Exe', 'game', array['android'], 'windows_exe', %L)$q$, current_setting('t.zip'))) like '23514:%workshop_items_mobile_data_only%');
select t.ok('an .exe file cannot be listed for phones even as data', t.try(format($q$insert into public.workshop_items (title, kind, platforms, package_kind, storage_path)
  values ('Exe2', 'game', array['ios'], 'data', %L)$q$, 'http://h/storage/v1/object/public/workshop/' || :'A' || '/game.EXE')) like '23514:%workshop_items_mobile_data_only%');
select t.ok('an unknown platform is refused', t.try(format($q$insert into public.workshop_items (title, platforms, storage_path) values ('X', array['switch'], %L)$q$,
  current_setting('t.zip'))) like '23514:%workshop_items_platforms_check%');
select t.ok('no platform at all is refused', t.try(format($q$insert into public.workshop_items (title, platforms, storage_path) values ('X', array[]::text[], %L)$q$,
  current_setting('t.zip'))) like '23514:%workshop_items_platforms_check%');
select t.ok('an unknown package kind is refused', t.try(format($q$insert into public.workshop_items (title, package_kind, storage_path) values ('X', 'apk', %L)$q$,
  current_setting('t.zip'))) like '23514:%package_kind_check%');
select t.ok('a Windows game with a Windows program is accepted', t.try(format($q$insert into public.workshop_items (title, storage_path) values ('PC game', %L)$q$,
  current_setting('t.zip'))) = 'ok');
reset role;
select t.ok('an Android listing is found by platform', (select count(*) from public.workshop_items where platforms @> array['android']) = 1);
