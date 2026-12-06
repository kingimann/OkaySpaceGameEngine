#!/usr/bin/env python3
# A fake Claude Code for tests/test_automation.cpp (the AI agent's "Claude Code (your Claude plan)" backend). It answers
# `auth status` like Claude Code's CLI reference says (JSON, exit 0 when signed in), and in print mode it checks the
# command line the agent gives it, reaches the editor through the automation link named in OKAY_AUTOMATION_LINK_FILE
# (the same token handshake okay mcp makes; the session tag from its --mcp-config), calls the tools of a recorded run and
# writes stream-json events as Claude Code's print mode does (system init, assistant text and tool_use, user
# tool_result, result). FAKE_CLAUDE_DELAY: seconds before each tool. FAKE_CLAUDE_MODE: signed_out, fail_login, slow (waits after the first tool, for Stop), one (only
# the first tool). Like Claude Code it sends one "assistant" event per content block, each with the whole message's usage
# (so a client that adds them all counts too much), the text first as stream_event deltas (--include-partial-messages),
# a session id in init and result (--resume keeps it, --fork-session makes a new one), and the run's total in the result.
# With no okayspace MCP server (the chat's "Only chat" setting) it answers in text only. FAKE_CLAUDE_LOG: a file each
# command line is appended to (one JSON array per line). Our own test code; nothing of Claude Code is in it.
import json, os, socket, sys, time

MODE = os.environ.get("FAKE_CLAUDE_MODE", "")


def emit(obj):
    sys.stdout.write(json.dumps(obj) + "\n")
    sys.stdout.flush()


SESSION = "fake-%d" % os.getpid()
TOTAL = {"input_tokens": 300, "output_tokens": 40}


def result(ok, text):
    emit({"type": "result", "subtype": "success" if ok else "error_during_execution", "is_error": not ok, "result": text,
          "num_turns": 3, "session_id": SESSION, "usage": TOTAL})
    sys.exit(0 if ok else 1)


def say(msg_id, text, usage, extra_blocks=()):
    """Text as Claude Code's print mode sends it: stream_event deltas, then one assistant event per block (each with the
    message's whole usage)."""
    emit({"type": "stream_event", "session_id": SESSION, "event": {"type": "message_start", "message": {"id": msg_id, "usage": usage}}})
    emit({"type": "stream_event", "session_id": SESSION, "event": {"type": "content_block_start", "index": 0, "content_block": {"type": "text", "text": ""}}})
    for k in range(0, len(text), 5):
        emit({"type": "stream_event", "session_id": SESSION,
              "event": {"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": text[k:k + 5]}}})
    emit({"type": "stream_event", "session_id": SESSION, "event": {"type": "content_block_stop", "index": 0}})
    emit({"type": "assistant", "session_id": SESSION, "message": {"id": msg_id, "content": [{"type": "text", "text": text}], "usage": usage}})
    for b in extra_blocks:
        emit({"type": "assistant", "session_id": SESSION, "message": {"id": msg_id, "content": [b], "usage": usage}})


args = sys.argv[1:]
if os.environ.get("FAKE_CLAUDE_LOG"):
    with open(os.environ["FAKE_CLAUDE_LOG"], "a") as lf:
        lf.write(json.dumps(args) + "\n")
if args[:2] == ["auth", "status"]:
    if MODE == "signed_out":
        print(json.dumps({"loggedIn": False, "authMethod": "none"}))
        sys.exit(1)
    print(json.dumps({"loggedIn": True, "authMethod": "claude.ai"}))
    sys.exit(0)

if MODE == "fail_login":
    result(False, "Invalid API key - Please run /login")


def arg(name):
    return args[args.index(name) + 1] if name in args else None


# The command line the agent must give: print mode, stream-json, only our MCP server, no built-in tools, only our tools.
problems = []
if arg("-p") is None: problems.append("no -p task")
if arg("--output-format") != "stream-json" or "--verbose" not in args: problems.append("not stream-json with --verbose")
if "--strict-mcp-config" not in args: problems.append("no --strict-mcp-config")
if arg("--tools") != "": problems.append("built-in tools not turned off")
if arg("--allowedTools") != "mcp__okayspace": problems.append("allowed tools are not only ours")
if arg("--permission-mode") != "dontAsk": problems.append("not dontAsk")
if arg("--max-turns") is None: problems.append("no --max-turns")
if "--include-partial-messages" not in args: problems.append("no --include-partial-messages")
if os.environ.get("ANTHROPIC_API_KEY") or os.environ.get("ANTHROPIC_AUTH_TOKEN"): problems.append("an API key was handed over")
if arg("--resume") is not None and "--fork-session" not in args:
    SESSION = arg("--resume")   # the same conversation goes on
config = json.loads(arg("--mcp-config") or "{}")
server = config.get("mcpServers", {}).get("okayspace", {})
sargs = server.get("args", [])
if not server and not problems:   # "Only chat": no tools at all, an answer in text
    emit({"type": "system", "subtype": "init", "session_id": SESSION, "mcp_servers": []})
    if MODE == "fail_login":
        result(False, "Invalid API key - Please run /login")
    reply = "You asked: " + arg("-p") + (" (resumed " + arg("--resume") + ")" if arg("--resume") else "")
    use = {"input_tokens": 120, "output_tokens": 12, "cache_read_input_tokens": 0}
    say("msg_chat", reply, use)
    TOTAL = use
    result(True, reply)
if "mcp" not in sargs or "--editor" not in sargs or "--session-tag" not in sargs: problems.append("the MCP server is not okay mcp --editor --session-tag")
if problems:
    result(False, "bad command line: " + "; ".join(problems))
tag = sargs[sargs.index("--session-tag") + 1]

emit({"type": "system", "subtype": "init", "session_id": SESSION, "mcp_servers": [{"name": "okayspace", "status": "connected"}]})

# Reach the editor through its automation link, as okay mcp --editor --session-tag does.
info = json.load(open(os.environ["OKAY_AUTOMATION_LINK_FILE"]))
s = socket.create_connection(("127.0.0.1", info["port"]), timeout=60)
f = s.makefile("rw")


def send(obj):
    f.write(json.dumps(obj) + "\n")
    f.flush()


def recv():
    line = f.readline()
    if not line:
        result(False, "the editor closed the link")
    return json.loads(line)


send({"okay_link": 1, "token": info["token"]})
if not recv().get("ok"):
    result(False, "the link refused the token")
send({"jsonrpc": "2.0", "method": "notifications/okay/session", "params": {"tag": tag}})
send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "fake-claude"}}})
recv()

calls = [("t1", "object_create", {"kind": "cube", "name": "PlanBox"}),
         ("t2", "transform_set", {"object": "PlanBox", "position": {"x": 0, "y": 2, "z": 0}})]
if MODE == "one":
    calls = calls[:1]
# Message m0 holds the plan and the first tool; each later tool is a message of its own; the summary is the last one.
# Unique usage: m0 200+30, m1 250+20, m2 300+40 = 750 in, 90 out (the result's total). Counted per block it would be more.
USAGE = [{"input_tokens": 200, "output_tokens": 30}, {"input_tokens": 250, "output_tokens": 20}, {"input_tokens": 300, "output_tokens": 40}]
TOTAL = {"input_tokens": 750, "output_tokens": 90}
rid = 10
for i, (tid, tool, inp) in enumerate(calls):
    time.sleep(float(os.environ.get("FAKE_CLAUDE_DELAY", "0")))   # a person watching a run (screenshots) sees it go
    block = {"type": "tool_use", "id": tid, "name": "mcp__okayspace__" + tool, "input": inp}
    if i == 0:
        say("m0", "1. Make a box\n2. Lift it", USAGE[0], [block])
    else:
        emit({"type": "assistant", "session_id": SESSION, "message": {"id": "m%d" % i, "content": [block], "usage": USAGE[min(i, 1)]}})
    rid += 1
    send({"jsonrpc": "2.0", "id": rid, "method": "tools/call", "params": {"name": tool, "arguments": inp}})
    while True:
        a = recv()
        if a.get("id") == rid:
            break
    res = a.get("result", {})
    text = res.get("content", [{}])[0].get("text", json.dumps(a))
    emit({"type": "user", "message": {"content": [{"type": "tool_result", "tool_use_id": tid, "content": [{"type": "text", "text": text}],
                                                    "is_error": bool(res.get("isError"))}]}})
    if MODE == "slow" and i == 0:
        time.sleep(60)
say("m2", "Made PlanBox and lifted it.", USAGE[2])
result(True, "Made PlanBox and lifted it.")
