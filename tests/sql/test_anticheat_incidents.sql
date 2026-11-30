-- LOCAL test of docs/sql/anticheat_incidents.sql (the OkayAntiCheat evidence log). Runs after tests/sql/test_anticheat.sql
-- in the same throwaway database (its t.* helpers, its admin and its report server f1 are reused).
-- Each check prints "PASS <name>" or "FAIL <name>: <why>" as a WARNING.
\set QUIET on
set client_min_messages = warning;
reset role;
select set_config('request.jwt.claims', '', false);
insert into auth.users (id, email) values ('00000000-0000-0000-0000-0000000002a1', 'incplayer@x'), ('00000000-0000-0000-0000-0000000002a2', 'incserver2@x');

-- A report server files an incident; its account is stamped whatever it sends.
select t.as_user('00000000-0000-0000-0000-0000000000f1');
set role authenticated;
insert into public.ac_incidents (game, subject, rule, category, severity, source, level, why, pack_version, evidence, record_hash, prev_hash, server_user)
  values ('mygame', '3fa9c21b07', 'srv.teleport', 'gameplay', 4, 'server', 'disconnect', 'test', 2, 'moved 91 units in 50 ms', repeat('a', 64), '', '00000000-0000-0000-0000-0000000002a1');
do $$
declare refused boolean;
begin
  perform t.ok('incidents: a report server files one', true);
  -- It cannot read them back.
  perform t.ok('incidents: a report server cannot read them', (select count(*) from public.ac_incidents) = 0);
  -- Malformed rows are refused by the checks.
  refused := false;
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash)
      values ('Alice Smith', 'srv.teleport', 'gameplay', 4, 'server', 'log', repeat('a', 64));
  exception when check_violation then refused := true; end;
  perform t.ok('incidents: a name instead of the salted tag is refused', refused);
  refused := false;
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash, evidence)
      values ('3fa9c21b07', 'srv.teleport', 'gameplay', 4, 'server', 'log', repeat('a', 64), repeat('x', 5000));
  exception when check_violation then refused := true; end;
  perform t.ok('incidents: evidence over 4 KiB is refused', refused);
  refused := false;
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash, ban_hours)
      values ('3fa9c21b07', 'ac.memory.code_patched', 'memory', 4, 'client', 'ban', repeat('a', 64), 24);
  exception when check_violation then refused := true; end;
  perform t.ok('incidents: a ban from a client finding is refused', refused);
  refused := false;
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash, ban_hours, devtool)
      values ('3fa9c21b07', 'devtool.debugger', 'debugger', 2, 'server', 'ban', repeat('a', 64), 24, true);
  exception when check_violation then refused := true; end;
  perform t.ok('incidents: a ban from a developer tool is refused', refused);
  refused := false;
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash, ban_hours)
      values ('3fa9c21b07', 'srv.teleport', 'gameplay', 4, 'server', 'ban', repeat('a', 64), 168);
  exception when check_violation then refused := true; end;
  perform t.ok('incidents: an automatic ban over 24 hours is refused', refused);
  refused := false;
  begin
    update public.ac_incidents set level = 'log';
    refused := not found;
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('incidents: a server cannot change a row', refused);
end $$;

-- Another account (not a report server) and a player: cannot file.
select t.as_user('00000000-0000-0000-0000-0000000002a2');
do $$
declare refused boolean := false;
begin
  begin
    insert into public.ac_incidents (subject, rule, category, severity, source, level, record_hash)
      values ('3fa9c21b07', 'srv.teleport', 'gameplay', 4, 'server', 'log', repeat('b', 64));
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('incidents: an account that is not a report server cannot file', refused);
end $$;
reset role;
select t.as_anon();
set role anon;
do $$
declare refused boolean := false;
begin
  begin
    perform count(*) from public.ac_incidents;
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('incidents: the anon key cannot read', refused);
end $$;

-- An admin reads, sees the stamped server account, cannot update, and purges old rows.
reset role;
select t.as_user('00000000-0000-0000-0000-00000000000a');
set role authenticated;
do $$
declare r record; refused boolean := false; n bigint;
begin
  select * into r from public.ac_incidents where rule = 'srv.teleport' limit 1;
  perform t.ok('incidents: an admin reads them', r.id is not null);
  perform t.ok('incidents: the server account is stamped (not what the server sent)', r.server_user = '00000000-0000-0000-0000-0000000000f1', r.server_user::text);
  begin
    update public.ac_incidents set level = 'log' where id = r.id;
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('incidents: even an admin cannot change a row', (select level from public.ac_incidents where id = r.id) = 'disconnect');
  n := public.ac_purge_incidents();
  perform t.ok('incidents: purge keeps new rows', n = 0 and (select count(*) from public.ac_incidents) = 1);
end $$;
reset role;
select set_config('request.jwt.claims', '', false);
update public.ac_incidents set created_at = now() - interval '91 days';
do $$
declare n bigint;
begin
  n := public.ac_purge_incidents();
  perform t.ok('incidents: purge removes rows older than 90 days', n = 1 and (select count(*) from public.ac_incidents) = 0, n::text);
end $$;
-- A player cannot purge.
select t.as_user('00000000-0000-0000-0000-0000000002a1');
set role authenticated;
do $$
declare refused boolean := false;
begin
  begin perform public.ac_purge_incidents(); exception when insufficient_privilege then refused := true; end;
  perform t.ok('incidents: a player cannot purge', refused);
end $$;
reset role;
