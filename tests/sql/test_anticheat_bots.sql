-- LOCAL test of docs/sql/anticheat_bots.sql (anti-bot review cases). Runs after tests/sql/test_anticheat_incidents.sql in
-- the same throwaway database (its t.* helpers, its admin ...0a, its report server f1 and its other account 2a2 are reused).
-- Each check prints "PASS <name>" or "FAIL <name>: <why>" as a WARNING.
\set QUIET on
set client_min_messages = warning;
reset role;
select set_config('request.jwt.claims', '', false);

-- A report server files a case; its account is stamped and the admin's columns are reset whatever it sends.
select t.as_user('00000000-0000-0000-0000-0000000000f1');
set role authenticated;
insert into public.ac_bot_cases (game, server_id, case_id, subject, rule, step, risk, evidence, status, permanent, review_note, server_user)
  values ('mygame', 'eu-1', 7, '3fa9c21b07', 'bot.reaction', 'restrict', 83.5, '{"v":1}', 'actioned', false, 'self-approved', '00000000-0000-0000-0000-0000000002a1');
do $$
declare refused boolean;
begin
  perform t.ok('bots: a report server files a case', true);
  perform t.ok('bots: a report server reads back only its own cases', (select count(*) from public.ac_bot_cases where server_user <> auth.uid()) = 0
               and (select count(*) from public.ac_bot_cases) = 1);
  refused := false;
  begin
    insert into public.ac_bot_cases (case_id, subject, rule, step) values (8, 'Alice Smith', 'bot.timing', 'warn');
  exception when check_violation then refused := true; end;
  perform t.ok('bots: a name instead of the salted tag is refused', refused);
  refused := false;
  begin
    insert into public.ac_bot_cases (case_id, subject, rule, step, evidence) values (9, '3fa9c21b07', 'bot.timing', 'warn', repeat('x', 17000));
  exception when check_violation then refused := true; end;
  perform t.ok('bots: evidence over 16 KiB is refused', refused);
  refused := false;
  begin
    insert into public.ac_bot_cases (case_id, subject, rule, step) values (10, '3fa9c21b07', 'bot.timing', 'permaban');
  exception when check_violation then refused := true; end;
  perform t.ok('bots: an unknown step is refused', refused);
  -- The server updates its own case (newer evidence, an appeal) but cannot decide it.
  update public.ac_bot_cases set risk = 91, step = 'ban', appeal_text = 'I use a switch device', appeal_status = 'open', status = 'dismissed'
   where case_id = 7;
end $$;
reset role;

-- Another account (not a report server): cannot file.
select t.as_user('00000000-0000-0000-0000-0000000002a2');
set role authenticated;
do $$
declare refused boolean := false;
begin
  begin
    insert into public.ac_bot_cases (case_id, subject, rule, step) values (11, '3fa9c21b07', 'bot.timing', 'warn');
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('bots: an account that is not a report server cannot file', refused);
  perform t.ok('bots: an account that is not a report server reads nothing', (select count(*) from public.ac_bot_cases) = 0);
  refused := false;
  begin
    perform public.ac_bot_case_decide((select max(id) from public.ac_bot_cases), 'dismissed', 'x');
  exception when insufficient_privilege then refused := true; end;
  perform t.ok('bots: a non-admin cannot decide', refused);
end $$;
reset role;

-- The admin reads the case as the server left it (stamped account, status still open, the appeal), decides it.
select t.as_user('00000000-0000-0000-0000-00000000000a');
set role authenticated;
do $$
declare r record; refused boolean := false;
begin
  select * into r from public.ac_bot_cases where case_id = 7;
  perform t.ok('bots: an admin reads cases', r.id is not null);
  perform t.ok('bots: the filing account is stamped', r.server_user = '00000000-0000-0000-0000-0000000000f1');
  perform t.ok('bots: a server cannot set the status', r.status = 'open' and r.review_note = '');
  perform t.ok('bots: the server updated its own columns', r.risk = 91 and r.step = 'ban' and r.appeal_status = 'open');
  begin
    perform public.ac_bot_case_decide(r.id, 'dismissed', 'x', true);
  exception when check_violation then refused := true; end;
  perform t.ok('bots: permanent only with a confirmed case', refused);
  perform public.ac_bot_case_decide(r.id, 'dismissed', 'switch device confirmed');
  select * into r from public.ac_bot_cases where id = r.id;
  perform t.ok('bots: the decision is recorded', r.status = 'dismissed' and r.reviewer = '00000000-0000-0000-0000-00000000000a' and r.decided_at is not null);
  perform t.ok('bots: an open appeal is answered with the decision', r.appeal_status = 'accepted');
  perform public.ac_bot_case_decide(r.id, 'actioned', 'on second look', true);
  perform t.ok('bots: an admin can confirm and make it permanent', (select permanent from public.ac_bot_cases where id = r.id));
end $$;
reset role;
