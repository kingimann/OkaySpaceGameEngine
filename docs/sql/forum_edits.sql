-- OkaySpace forums: authors edit their own posts and replies (Supabase).
-- Run once in the SQL editor AFTER social.sql and forum_sections.sql.
-- Idempotent: safe to re-run.
--
-- Before this file an author could start a post (forum_threads) or reply
-- (forum_posts) and delete it, but not change it: there was no UPDATE policy
-- for authors (only "mods moderate thread"). This adds:
--   * "edit own thread" / "edit own post": the author may update their row.
--   * forum_threads_owner_rules: an author who is not a moderator of the
--     section (or staff) changes only the title and text; pinned, locked and
--     the section stay as they were, so editing cannot pin your own post or
--     reopen a locked one. Who wrote it and when never change for anyone.
--   * forum_posts_keep_owner: a reply's thread, author and time never change;
--     only the text does.
--   * edited_at on both tables, set by the server whenever the text changes, so
--     the apps can say "edited" (they read it when it is there and work without
--     it).
-- Moderators keep their own rules from forum_sections.sql (pin, lock, remove;
-- never the author's words: forum_threads_mod_only).

alter table public.forum_threads add column if not exists edited_at timestamptz;
alter table public.forum_posts   add column if not exists edited_at timestamptz;

drop policy if exists "edit own thread" on public.forum_threads;
drop policy if exists "edit own post"   on public.forum_posts;
create policy "edit own thread" on public.forum_threads for update
  using (auth.uid() = author) with check (auth.uid() = author);
create policy "edit own post" on public.forum_posts for update
  using (auth.uid() = author) with check (auth.uid() = author);

-- An author's edit changes the words only. Runs after forum_threads_mod_only
-- (triggers run in name order), so a moderator's edit keeps the author's words
-- and an author's edit keeps the moderators' flags.
create or replace function public.forum_threads_owner_rules() returns trigger
language plpgsql as $$
begin
  new.author := old.author; new.created_at := old.created_at;
  if not (old.section_id is not null and public.is_section_mod(old.section_id, auth.uid()))
     and not public.is_staff(auth.uid())
     and current_user::text in ('authenticated', 'anon') then
    new.pinned := old.pinned; new.locked := old.locked; new.section_id := old.section_id;
  end if;
  if new.title is distinct from old.title or new.body is distinct from old.body then
    new.edited_at := now();
  else
    new.edited_at := old.edited_at;
  end if;
  return new;
end $$;
drop trigger if exists forum_threads_owner_rules on public.forum_threads;
create trigger forum_threads_owner_rules before update on public.forum_threads
  for each row execute function public.forum_threads_owner_rules();

create or replace function public.forum_posts_keep_owner() returns trigger
language plpgsql as $$
begin
  new.thread_id := old.thread_id; new.author := old.author; new.created_at := old.created_at;
  if new.body is distinct from old.body then new.edited_at := now(); else new.edited_at := old.edited_at; end if;
  return new;
end $$;
drop trigger if exists forum_posts_keep_owner on public.forum_posts;
create trigger forum_posts_keep_owner before update on public.forum_posts
  for each row execute function public.forum_posts_keep_owner();
