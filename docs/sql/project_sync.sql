-- Project cloud sync: a player's game projects backed up to the server and kept the same on every device, offline first
-- (okay/Platform/ProjectSync.hpp; docs/platform/okay_backend_audit.md). Run after social.sql, admin.sql and blocks.sql.
-- Idempotent: safe to run again.
--
--   cloud_projects       one row per project: owner, name, a revision counter that goes up by one per commit
--   cloud_project_files  the project's file list at its latest revision: path, SHA-256, size, deleted (a tombstone, so a
--                        removal reaches the other devices), the revision that last changed it
--   bucket "projects"    PRIVATE. File contents, stored once per content: <owner>/<project id>/<sha256>. A file that did
--                        not change is never uploaded again, and an old revision's contents stay (test sessions read them).
--
-- Only the owner reads or writes a project. Files change only through project_commit(), which refuses a commit made from an
-- older revision (the client pulls first), checks every content is really in the bucket, and keeps the limits:
--   a file at most 50 MB (also the bucket's own limit), 5000 live files and 2 GB per project, 50 projects per player,
--   20000 stored contents per player.
-- Collaborators are not part of this yet (owner only).
--
-- Written from the PostgreSQL documentation (row-level security, SECURITY DEFINER functions, jsonb_array_elements,
-- SELECT ... FOR UPDATE) and Supabase Storage's public documentation (storage.buckets with file_size_limit, policies on
-- storage.objects, storage.foldername). Our own SQL.

create schema if not exists okay_private;
grant usage on schema okay_private to anon, authenticated, service_role;

create table if not exists public.cloud_projects (
  id         uuid primary key default gen_random_uuid(),
  owner      uuid not null default auth.uid() references auth.users on delete cascade,
  name       text not null check (char_length(btrim(name)) between 1 and 80),
  revision   bigint not null default 0,
  created_at timestamptz not null default now(),
  updated_at timestamptz not null default now()
);
create index if not exists cloud_projects_owner_idx on public.cloud_projects (owner, updated_at desc);

create table if not exists public.cloud_project_files (
  project_id uuid not null references public.cloud_projects on delete cascade,
  path       text not null,
  sha256     text not null default '',
  size       bigint not null default 0,
  deleted    boolean not null default false,
  revision   bigint not null,
  device     text not null default '' check (char_length(device) <= 64),
  updated_at timestamptz not null default now(),
  primary key (project_id, path)
);

alter table public.cloud_projects enable row level security;
alter table public.cloud_project_files enable row level security;
-- Clients may create, rename and delete their projects; the revision and the file list change only in project_commit().
revoke update on public.cloud_projects from anon, authenticated;
grant update (name) on public.cloud_projects to authenticated;
revoke insert, update, delete on public.cloud_project_files from anon, authenticated;
revoke all on public.cloud_projects, public.cloud_project_files from anon;

drop policy if exists "own projects - read"   on public.cloud_projects;
drop policy if exists "own projects - create" on public.cloud_projects;
drop policy if exists "own projects - rename" on public.cloud_projects;
drop policy if exists "own projects - delete" on public.cloud_projects;
create policy "own projects - read"   on public.cloud_projects for select using (auth.uid() = owner);
create policy "own projects - create" on public.cloud_projects for insert with check (auth.uid() = owner and revision = 0);
create policy "own projects - rename" on public.cloud_projects for update using (auth.uid() = owner) with check (auth.uid() = owner);
create policy "own projects - delete" on public.cloud_projects for delete using (auth.uid() = owner);

drop policy if exists "own project files - read" on public.cloud_project_files;
create policy "own project files - read" on public.cloud_project_files for select using (
  exists (select 1 from public.cloud_projects p where p.id = project_id and p.owner = auth.uid()));

-- At most 50 projects per player; the server owns the times.
create or replace function okay_private.cloud_projects_rules() returns trigger
  language plpgsql security definer set search_path = public, pg_temp as $$
begin
  if tg_op = 'INSERT' then
    if (select count(*) from public.cloud_projects where owner = new.owner) >= 50 then
      raise exception 'okay_rule:too_many_projects' using errcode = 'PT403';
    end if;
    new.created_at := now();
  end if;
  new.name := btrim(new.name);
  new.updated_at := now();
  return new;
end $$;
drop trigger if exists okay_cloud_projects_rules on public.cloud_projects;
create trigger okay_cloud_projects_rules before insert or update on public.cloud_projects
  for each row execute function okay_private.cloud_projects_rules();

-- A project path: relative, forward slashes, no empty / "." / ".." parts, no backslash, colon or control character, at
-- most 400 bytes (the client's okayofficial::SafeRelPath says the same).
create or replace function okay_private.project_path_ok(p text) returns boolean language sql immutable as $$
  select p is not null and octet_length(p) between 1 and 400 and left(p, 1) <> '/' and right(p, 1) <> '/'
     and p !~ '[\\:<>"|?*[:cntrl:]]'
     and not exists (select 1 from unnest(string_to_array(p, '/')) s(part) where part in ('', '.', '..'))
$$;

-- The object name a content is stored under.
create or replace function okay_private.project_object_name(p_owner uuid, p_project uuid, p_sha text) returns text
  language sql immutable as $$ select p_owner::text || '/' || p_project::text || '/' || p_sha $$;

-- Commit the changes made from p_base_revision: [{"path":..,"sha256":..,"size":..}, {"path":..,"deleted":true}, ...].
-- Returns the new revision. Refuses (PT409 okay_rule:stale_revision) when someone else committed first.
create or replace function public.project_commit(p_project uuid, p_base_revision bigint, p_device text, p_changes jsonb)
  returns bigint language plpgsql security definer set search_path = public, pg_temp as $$
declare
  me uuid := auth.uid();
  proj public.cloud_projects;
  c jsonb;
  v_path text; v_sha text; v_size bigint; v_deleted boolean;
  next_rev bigint;
  live bigint; total numeric;
begin
  if me is null then raise exception 'okay_rule:sign_in' using errcode = 'PT401'; end if;
  select * into proj from public.cloud_projects where id = p_project for update;
  if not found or proj.owner <> me then raise exception 'okay_rule:no_such_project' using errcode = 'PT404'; end if;
  if proj.revision <> p_base_revision then raise exception 'okay_rule:stale_revision' using errcode = 'PT409'; end if;
  if p_changes is null or jsonb_typeof(p_changes) <> 'array' or jsonb_array_length(p_changes) = 0 then
    raise exception 'okay_rule:no_changes' using errcode = 'PT400';
  end if;
  if jsonb_array_length(p_changes) > 5000 then raise exception 'okay_rule:too_many_files' using errcode = 'PT413'; end if;
  if char_length(coalesce(p_device, '')) > 64 then raise exception 'okay_rule:bad_device' using errcode = 'PT400'; end if;
  next_rev := proj.revision + 1;
  for c in select * from jsonb_array_elements(p_changes) loop
    v_path := c->>'path';
    v_deleted := coalesce((c->>'deleted')::boolean, false);
    if not okay_private.project_path_ok(v_path) then raise exception 'okay_rule:bad_path' using errcode = 'PT400'; end if;
    if v_deleted then
      update public.cloud_project_files set deleted = true, sha256 = '', size = 0, revision = next_rev,
             device = coalesce(p_device, ''), updated_at = now()
       where project_id = p_project and path = v_path;
      continue;
    end if;
    v_sha := c->>'sha256';
    v_size := (c->>'size')::bigint;
    if v_sha is null or v_sha !~ '^[0-9a-f]{64}$' then raise exception 'okay_rule:bad_hash' using errcode = 'PT400'; end if;
    if v_size is null or v_size < 0 then raise exception 'okay_rule:bad_size' using errcode = 'PT400'; end if;
    if v_size > 52428800 then raise exception 'okay_rule:file_too_big' using errcode = 'PT413'; end if;
    if not exists (select 1 from storage.objects o where o.bucket_id = 'projects'
                    and o.name = okay_private.project_object_name(me, p_project, v_sha)) then
      raise exception 'okay_rule:content_missing' using errcode = 'PT409';
    end if;
    insert into public.cloud_project_files (project_id, path, sha256, size, deleted, revision, device, updated_at)
      values (p_project, v_path, v_sha, v_size, false, next_rev, coalesce(p_device, ''), now())
      on conflict (project_id, path) do update
        set sha256 = excluded.sha256, size = excluded.size, deleted = false, revision = excluded.revision,
            device = excluded.device, updated_at = excluded.updated_at;
  end loop;
  select count(*), coalesce(sum(size), 0) into live, total
    from public.cloud_project_files where project_id = p_project and not deleted;
  if live > 5000 then raise exception 'okay_rule:too_many_files' using errcode = 'PT413'; end if;
  if total > 2147483648 then raise exception 'okay_rule:project_too_big' using errcode = 'PT413'; end if;
  update public.cloud_projects set revision = next_rev where id = p_project;
  return next_rev;
end $$;
revoke execute on function public.project_commit(uuid, bigint, text, jsonb) from public, anon;
grant execute on function public.project_commit(uuid, bigint, text, jsonb) to authenticated;

-- May the caller read the stored content `p_name` ("<owner>/<project>/<sha256>")? The owner always; a tester only while a
-- test session they joined holds that content (docs/sql/test_sessions.sql; checked only once that file has run).
create or replace function okay_private.project_object_readable(p_name text) returns boolean
  language plpgsql stable security definer set search_path = public, pg_temp as $$
declare me uuid := auth.uid();
begin
  if me is null or p_name is null then return false; end if;
  if split_part(p_name, '/', 1) = me::text then return true; end if;
  if to_regclass('public.test_session_files') is null then return false; end if;
  return exists (
    select 1 from public.test_session_files f
      join public.test_sessions s on s.id = f.session_id
      join public.test_session_testers t on t.session_id = s.id
     where f.object_path = p_name and t.tester = me and t.joined_at is not null
       and s.revoked_at is null and s.expires_at > now());
end $$;

-- May the caller store `p_name`? Only under their own id, in one of their projects, named by a SHA-256, and while they
-- have fewer than 20000 stored contents.
create or replace function okay_private.project_object_writable(p_name text) returns boolean
  language plpgsql stable security definer set search_path = public, pg_temp as $$
declare me uuid := auth.uid(); parts text[] := string_to_array(p_name, '/');
begin
  if me is null or p_name is null or array_length(parts, 1) <> 3 then return false; end if;
  if parts[1] <> me::text or parts[3] !~ '^[0-9a-f]{64}$' then return false; end if;
  if not exists (select 1 from public.cloud_projects p where p.id::text = parts[2] and p.owner = me) then return false; end if;
  return (select count(*) from storage.objects o where o.bucket_id = 'projects'
           and o.name like me::text || '/%') < 20000;
end $$;
grant execute on function okay_private.project_object_readable(text), okay_private.project_object_writable(text)
  to authenticated;

do $$
begin
  if to_regclass('storage.buckets') is not null then
    insert into storage.buckets (id, name, public, file_size_limit)
      values ('projects', 'projects', false, 52428800)          -- private; 50 MB per file
      on conflict (id) do update set public = false, file_size_limit = 52428800;

    drop policy if exists "project files - read"    on storage.objects;
    drop policy if exists "project files - upload"  on storage.objects;
    drop policy if exists "project files - replace" on storage.objects;
    drop policy if exists "project files - delete"  on storage.objects;
    create policy "project files - read" on storage.objects for select
      using (bucket_id = 'projects' and okay_private.project_object_readable(name));
    create policy "project files - upload" on storage.objects for insert
      with check (bucket_id = 'projects' and okay_private.project_object_writable(name));
    create policy "project files - replace" on storage.objects for update
      using (bucket_id = 'projects' and split_part(name, '/', 1) = auth.uid()::text)
      with check (bucket_id = 'projects' and split_part(name, '/', 1) = auth.uid()::text);
    create policy "project files - delete" on storage.objects for delete
      using (bucket_id = 'projects' and split_part(name, '/', 1) = auth.uid()::text);
  end if;
end $$;
