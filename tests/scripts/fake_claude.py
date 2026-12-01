#!/usr/bin/env python3
# A fake Claude Code for tests/test_automation.cpp (the AI agent's "Claude Code (your Claude plan)" backend). It answers
# `auth status` like Claude Code's CLI reference says (JSON, exit 0 when signed in), and in print mode it checks the
# command line the agent gives it, reaches the editor through the automation link named in OKAY_AUTOMATION_LINK_FILE
# (the same token handshake okay mcp makes; the session tag from its --mcp-config), calls the tools of a recorded run and
# writes stream-json events as Claude Code's print mode does (system init, assistant text and tool_use, user
# tool_result, result). FAKE_CLAUDE_DELAY: seconds before each tool. FAKE_CLAUDE_MODE: signed_out, fail_login, slow (waits after the first tool, for Stop), one (only
# the first tool). Our own test code; nothing of Claude Code is in it.
import json, os, socket, sys, time

MODE = os.environ.get("FAKE_CLAUDE_MODE", "")


def emit(obj):
    sys.stdout.write(json.dumps(obj) + "\n")
    sys.stdout.flush()


def result(ok, text):
    emit({"type": "result", "subtype": "success" if ok else "error_during_execution", "is_error": not ok, "result": text,
          "num_turns": 3, "usage": {"input_tokens": 300, "output_tokens": 40}})
    sys.exit(0 if ok else 1)


args = sys.argv[1:]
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
if os.environ.get("ANTHROPIC_API_KEY") or os.environ.get("ANTHROPIC_AUTH_TOKEN"): problems.append("an API key was handed over")
config = json.loads(arg("--mcp-config") or "{}")
server = config.get("mcpServers", {}).get("okayspace", {})
sargs = server.get("args", [])
if "mcp" not in sargs or "--editor" not in sargs or "--session-tag" not in sargs: problems.append("the MCP server is not okay mcp --editor --session-tag")
if problems:
    result(False, "bad command line: " + "; ".join(problems))
tag = sargs[sargs.index("--session-tag") + 1]

emit({"type": "system", "subtype": "init", "session_id": "fake", "mcp_servers": [{"name": "okayspace", "status": "connected"}]})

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
emit({"type": "assistant", "message": {"content": [{"type": "text", "text": "1. Make a box\n2. Lift it"}], "usage": {"input_tokens": 200, "output_tokens": 30}}})
rid = 10
for i, (tid, tool, inp) in enumerate(calls):
    time.sleep(float(os.environ.get("FAKE_CLAUDE_DELAY", "0")))   # a person watching a run (screenshots) sees it go
    emit({"type": "assistant", "message": {"content": [{"type": "tool_use", "id": tid, "name": "mcp__okayspace__" + tool, "input": inp}]}})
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
emit({"type": "assistant", "message": {"content": [{"type": "text", "text": "Made PlanBox and lifted it."}]}})
result(True, "Made PlanBox and lifted it.")
