---
id: ai-chat
row: | ai-chat | AI chat: Connect to Claude's AI Agent tab is a real chat (chats list, bubbles, text as it is written, follow-ups, Retry / Edit / Copy, Allow / Deny card, settings); no more lag; far fewer tokens | **View > Automation Link** > **AI Agent** tab; Settings top right | New in this change; tested on Linux with a fake API server and a fake `claude` program (`ctest -R "automation|ai_chat"`), pictures from a headless OkayUI render of the window (`test_okayui_port_ai_chat`); **not run on Windows, no real API call** (unverified) |
---

## ai-chat. The AI chat in Connect to Claude

**What it is.** The AI Agent tab of the Connect to Claude window was one task box and one output box. It is now a chat:
a list of chats on the left, your messages and Claude's replies as bubbles, the reply shown as it is written, the steps
Claude took folded under each reply, follow-up questions in the same conversation, Retry, Edit, Copy, Copy code, Undo
this reply, a permission card (Allow / Allow all this chat / Deny) and a Settings page. Opening the window and sending a
message no longer freeze the editor, and a question no longer costs hundreds of thousands of tokens. Guide:
`docs/editor/ai_assistant.md`.

**Status.** Tested on Linux: `ctest -R ai_chat` (the stream parser, chats, Markdown, settings) and `ctest -R automation`
(follow-ups, streaming, tool filtering, request sizes, the editor's chats, Claude Code resume / fork through a fake
`claude`; tool search, the cached prefix staying the same between requests, old answers removed in a long chat). The
window's code was drawn headless by OkayUI against a local fake Messages API (`test_okayui_port_ai_chat`); the editor
program itself was not built here. Not run on Windows; no real Anthropic API call and no real Claude Code were used
(unverified).

**Try it (API key).**

1. Start the editor and open a project. Open **View > Automation Link**; the **Connect to Claude** window opens on the
   **AI Agent** tab. (Or start the editor with the environment variable `OKAY_AI_CHAT_OPEN=1` and it opens by itself.)
2. Click **Settings** (top right). Under **Connection** choose **API key**, paste your key (from console.anthropic.com)
   and press **Save key**. The line above says `Key: saved for this user.` Press **Back to chat**.
3. Type `add a cube at 0,2,0` and press **Enter**. Your message appears on the right; Claude's reply on the left fills in
   as it is written.
4. A card appears: `Claude wants to: Create a cube called "Cube" at 0, 2, 0` with **Allow**, **Allow all this chat** and
   **Deny**. Press **Allow**. A cube appears at 0, 2, 0 in the Scene view, and the reply ends with a short summary, a
   `1 step (1 done)` line and a token line.
5. Press **Ctrl+Z**: the cube goes away (each change is one Undo step). Or press **Undo this reply** on the reply.
6. Ask a follow-up: `make it red`. Claude knows which cube you mean (same chat).
7. Ask `write a script that spins an object`. The reply has a code block with a **Copy code** button.
8. Shift+Enter makes a new line in the input box; **Stop** (in place of Send while Claude works) stops at once.
9. **Retry** on the last reply asks again; **Edit** on a question puts it back in the box. Right-click a chat on the
   left to rename or delete it; **New chat** starts a fresh one. Close and reopen the editor: the chats are still there.
10. Settings > **Tools and permissions** > **Only chat**: Claude answers without tools (the cheapest). The token line
    under each reply shows what it used.

**Try it: the token-saving defaults (API key).**

1. Open **Settings**. Under **Model and replies**, **Effort** shows `low`. Under **Tools and permissions**, **Load tools
   only when needed (tool search)** is ticked; **Token limit** shows `200000`, **Cost limit ($)** `1.00` and **Answer
   size (characters)** `8000`.
2. Ask `what is a prefab?`. The token line under the reply should show a small `in` number (a few thousand, not tens
   of thousands): no tool descriptions were loaded for a plain question.
3. Ask `add a cube at 0,2,0`, then a follow-up. From the second request on, the token line shows `cached ...`: the
   tools, the instructions and the earlier messages are read from the cache at a tenth of the price.
4. To go back to the old behaviour: untick **Load tools only when needed**, set **Effort** to `model default` (medium
   on claude-opus-5-5), and raise the limits and the answer size. Settings are saved for your user.

**Try it (your Claude plan).** With Claude Code installed and signed in, the Connection is **Claude Code (your Claude
plan)** by default; the same steps work and the token line says `on your Claude plan`.

**Not done / unverified.** Not run on Windows; real API and real Claude Code untested (no key here). A chat reopened
after a restart on the API key path sends only the text of its earlier turns.
