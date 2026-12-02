-- LOCAL test of docs/sql/forum_edits.sql (authors edit their own posts and
-- replies). Each check prints "PASS <name>" or "FAIL <name>: <why>" as a
-- WARNING. alice writes a post and a reply in bob's section (bob is its admin:
-- he made it), carol is another player, dave is staff.
\ir four_players.sql
insert into public.profile_badges (owner, badge) values (:'D', 'staff');

select t.as_user(:'B'); set role authenticated;
insert into public.forum_sections (slug, name) values ('maps', 'Maps');
reset role;
select t.as_user(:'A'); set role authenticated;
insert into public.forum_threads (title, body, author_name, section_id)
  values ('Snow map', 'Made in an evening', 'alice', (select id from public.forum_sections where slug = 'maps'));
insert into public.forum_posts (thread_id, body, author_name)
  values ((select id from public.forum_threads where title = 'Snow map'), 'first reply', 'alice');
reset role;
select t.as_user(:'C'); set role authenticated;
insert into public.forum_posts (thread_id, body, author_name)
  values ((select id from public.forum_threads where title = 'Snow map'), 'carol was here', 'carol');
reset role;

-- ======================= the author edits =====================================
select t.as_user(:'A'); set role authenticated;
select t.ok('author edits the title and text', t.try($$update public.forum_threads set title = 'Snow map v2', body = 'Now with trees' where title = 'Snow map'$$) = 'ok'
  and t.val($$select title || '|' || body from public.forum_threads$$) = 'Snow map v2|Now with trees');
select t.ok('the edit is marked with edited_at', t.val($$select edited_at is not null from public.forum_threads$$) = 'true');
select t.ok('author cannot pin their own post', t.try($$update public.forum_threads set pinned = true$$) = 'ok'
  and t.val($$select pinned from public.forum_threads$$) = 'false');
select t.ok('author cannot move it to another section', t.try($$update public.forum_threads set section_id = null$$) = 'ok'
  and t.val($$select section_id is not null from public.forum_threads$$) = 'true');
select t.ok('author cannot change who wrote it', t.try($$update public.forum_threads set author = '00000000-0000-0000-0000-0000000000c3'$$) like '42501:%'
  or t.val($$select author::text from public.forum_threads$$) = '00000000-0000-0000-0000-0000000000a1');
select t.ok('author edits their reply', t.try($$update public.forum_posts set body = 'first reply (fixed)' where body = 'first reply'$$) = 'ok'
  and t.cnt($$select 1 from public.forum_posts where body = 'first reply (fixed)' and edited_at is not null$$) = 1);
select t.ok('a reply cannot move to another thread or author', t.try($$update public.forum_posts set thread_id = 999999 where author = '00000000-0000-0000-0000-0000000000a1'$$) = 'ok'
  and t.cnt($$select 1 from public.forum_posts where thread_id = 999999$$) = 0);
select t.ok('author cannot edit someone else''s reply (no row changes)', t.try($$update public.forum_posts set body = 'hacked' where body = 'carol was here'$$) = 'ok'
  and t.cnt($$select 1 from public.forum_posts where body = 'carol was here'$$) = 1);
reset role;

-- ======================= others ===============================================
select t.as_user(:'C'); set role authenticated;
select t.ok('another player cannot edit the post (no row changes)', t.try($$update public.forum_threads set title = 'mine now'$$) = 'ok'
  and t.val($$select title from public.forum_threads$$) = 'Snow map v2');
reset role;
select t.as_user(:'B'); set role authenticated;
select t.ok('the section admin pins it', t.try($$update public.forum_threads set pinned = true, locked = true$$) = 'ok'
  and t.val($$select pinned and locked from public.forum_threads$$) = 'true');
select t.ok('the admin cannot change the author''s words', t.try($$update public.forum_threads set title = 'renamed by mod'$$) = 'ok'
  and t.val($$select title from public.forum_threads$$) = 'Snow map v2');
select t.ok('the admin cannot edit someone''s reply (no row changes)', t.try($$update public.forum_posts set body = 'mod words' where body = 'carol was here'$$) = 'ok'
  and t.cnt($$select 1 from public.forum_posts where body = 'carol was here'$$) = 1);
reset role;
select t.as_user(:'A'); set role authenticated;
select t.ok('the author cannot unlock or unpin it', t.try($$update public.forum_threads set locked = false, pinned = false, body = 'still trees'$$) = 'ok'
  and t.val($$select (pinned and locked)::text || '|' || body from public.forum_threads$$) = 'true|still trees');
reset role;
select t.as_user(:'D'); set role authenticated;
select t.ok('staff unlocks it', t.try($$update public.forum_threads set locked = false$$) = 'ok'
  and t.val($$select locked from public.forum_threads$$) = 'false');
reset role;
select t.as_anon(); set role anon;
select t.ok('signed out: no edits', t.try($$update public.forum_threads set title = 'anon'$$) <> 'ok'
  or t.val($$select title from public.forum_threads$$) = 'Snow map v2');
reset role;
select t.ok('re-running forum_edits.sql keeps one policy each',
  (select count(*) from pg_policies where tablename = 'forum_posts' and policyname = 'edit own post') = 1);
