-- Which devices a workshop game runs on (okay::Workshop: WorkshopItem::platforms / packageKind, ListFor). Run after
-- social.sql and admin.sql. Idempotent: safe to run again.
--
--   platforms     one or more of windows, android, ios, web
--   package_kind  windows_exe  a Windows program (an exported .exe folder): Windows only
--                 data         a data-folder game (the player runs it; no program inside): any platform
--                 scene / template  editor content, not a game to run
-- A phone or the web lists only rows whose platforms name it, and those must be data-folder games whose file is not an
-- .exe. Listings from before this file are Windows programs (games) or their own kind (scenes, templates).
--
-- Written from the PostgreSQL documentation (arrays and their operators, check constraints). Our own SQL.

alter table public.workshop_items add column if not exists platforms text[] not null default array['windows'];
alter table public.workshop_items add column if not exists package_kind text not null default 'windows_exe';
update public.workshop_items set package_kind = kind
 where package_kind = 'windows_exe' and kind in ('scene', 'template');

do $$
begin
  if not exists (select 1 from pg_constraint where conname = 'workshop_items_platforms_check') then
    alter table public.workshop_items add constraint workshop_items_platforms_check check (
      cardinality(platforms) between 1 and 4 and platforms <@ array['windows', 'android', 'ios', 'web']);
  end if;
  if not exists (select 1 from pg_constraint where conname = 'workshop_items_package_kind_check') then
    alter table public.workshop_items add constraint workshop_items_package_kind_check check (
      package_kind in ('windows_exe', 'data', 'scene', 'template'));
  end if;
  -- Phones and the web run only data-folder games, never a Windows program.
  if not exists (select 1 from pg_constraint where conname = 'workshop_items_mobile_data_only') then
    alter table public.workshop_items add constraint workshop_items_mobile_data_only check (
      not (platforms && array['android', 'ios', 'web'])
      or (package_kind = 'data' and lower(coalesce(storage_path, '')) not like '%.exe'));
  end if;
end $$;
create index if not exists workshop_items_platforms_idx on public.workshop_items using gin (platforms);
