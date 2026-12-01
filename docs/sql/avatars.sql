-- Avatar pictures stored on our own server (okay::Friends::UploadAvatar; Apple guideline 1.2 asks that user content can be
-- moderated, which an outside link cannot be). Run after social.sql. Idempotent: safe to run again.
--
-- A PUBLIC Storage bucket "avatars": anyone can read a picture by its address (nobody lists other players' folders); a signed-in player writes only into their
-- own folder (avatars/<their auth uuid>/...), at most 1 MB per picture, PNG, JPEG or WebP only, and at most 10 pictures
-- kept. profiles.avatar_url keeps working with any address as before (an older outside link still shows); the client
-- prefers our own addresses (Friends::IsOwnAvatarUrl).
--
-- Written from Supabase Storage's public documentation (storage.buckets with file_size_limit and allowed_mime_types,
-- policies on storage.objects, storage.foldername) and the PostgreSQL documentation. Our own SQL.

create schema if not exists okay_private;
grant usage on schema okay_private to anon, authenticated, service_role;

-- Fewer than 10 avatar pictures stored by the caller (the client replaces the old one; this caps a misbehaving client).
create or replace function okay_private.avatar_slots_left() returns boolean
  language sql stable security definer set search_path = public, pg_temp as $$
  select (select count(*) from storage.objects o where o.bucket_id = 'avatars' and o.name like auth.uid()::text || '/%') < 10
$$;
grant execute on function okay_private.avatar_slots_left() to authenticated;

do $$
begin
  if to_regclass('storage.buckets') is not null then
    insert into storage.buckets (id, name, public, file_size_limit, allowed_mime_types)
      values ('avatars', 'avatars', true, 1048576, array['image/png', 'image/jpeg', 'image/webp'])   -- 1 MB per picture
      on conflict (id) do update set public = true, file_size_limit = 1048576,
                                     allowed_mime_types = array['image/png', 'image/jpeg', 'image/webp'];

    drop policy if exists "avatars readable"     on storage.objects;
    drop policy if exists "upload own avatar"    on storage.objects;
    drop policy if exists "replace own avatar"   on storage.objects;
    drop policy if exists "delete own avatar"    on storage.objects;
    -- Read by address (a public bucket serves /object/public/ without a policy); a player lists only their own folder.
    create policy "avatars readable" on storage.objects for select to authenticated
      using (bucket_id = 'avatars' and auth.uid()::text = (storage.foldername(name))[1]);
    create policy "upload own avatar" on storage.objects for insert
      with check (bucket_id = 'avatars' and auth.uid()::text = (storage.foldername(name))[1]
                  and array_length(storage.foldername(name), 1) = 1 and okay_private.avatar_slots_left());
    create policy "replace own avatar" on storage.objects for update
      using (bucket_id = 'avatars' and auth.uid()::text = (storage.foldername(name))[1])
      with check (bucket_id = 'avatars' and auth.uid()::text = (storage.foldername(name))[1]);
    create policy "delete own avatar" on storage.objects for delete
      using (bucket_id = 'avatars' and auth.uid()::text = (storage.foldername(name))[1]);
  end if;
end $$;
