#pragma once
// The AI chat's model (the Connect to Claude window's chat, editor/AutomationPanel.cpp, over the AI agent of Agent.hpp):
// everything the chat needs that is not drawing and not the network, so it is tested on its own (tests/test_ai_chat.cpp):
//
//   SseParser        server-sent events: split a streamed answer into events, whatever the chunk boundaries are.
//   StreamAssembler  the Messages API's stream events (message_start, content_block_start / _delta / _stop,
//                    message_delta, message_stop, ping, error) put back together into the same message a non-streamed
//                    answer gives: content blocks (text, tool_use with its input, thinking with its signature), the
//                    stop reason and the usage; plus the text so far, for the window to show while it arrives.
//   UsageTally       token counts that count each request once (Claude Code repeats a message's usage on every block
//                    of it, and its final result carries the session's total).
//   Conversation /   the chats: messages (the person's, Claude's with the steps it took and its token use, notices),
//   ChatStore        new chat, rename, delete, retry, edit and resend; saved one file per chat as JSON in a per-user folder.
//   ParseMarkdown    the little Markdown Claude writes (headings, lists, quotes, code blocks, bold, italic, `code`) as
//                    blocks and spans the window draws.
//   ChatSettings     the chat's options (reply length, custom instructions, temperature, font size, send key, history,
//                    tool mode and tool groups, steps shown, usage shown, effort), saved as "key=value" lines.
//
// The API key is never part of any of this: nothing here stores or sees it, and the tests check that a saved chat and the
// saved settings do not contain it.
//
// Written from: the WHATWG HTML standard's "Server-sent events" section (the event stream format: lines ending in CR, LF
// or CRLF; "event", "data", "id" fields; a blank line dispatches; ':' starts a comment); the Anthropic Messages API's
// public streaming documentation (the event names and their fields as listed above); CommonMark's description of the
// constructs listed above (our own small subset, not a CommonMark parser). Our own code; no SDK and no Markdown library.
#include "okay/Core/Json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace okay::automation::chat {

// ---- Server-sent events ------------------------------------------------------------------------------------------------

struct SseEvent {
    std::string event;   ///< the "event:" field ("" when the stream sent none: the default "message")
    std::string data;    ///< the "data:" lines joined with '\n'
};

class SseParser {
public:
    /// Feed the next piece of the stream; complete events are appended to `out`.
    void Feed(std::string_view chunk, std::vector<SseEvent>& out);
    /// The stream ended: a last event without its blank line is dispatched (servers usually end with one).
    void Finish(std::vector<SseEvent>& out);
    void Reset() { *this = SseParser(); }

private:
    void Line(std::string_view line, std::vector<SseEvent>& out);
    std::string m_line;
    std::string m_event, m_data;
    bool m_haveData = false;
    bool m_lastCR = false;
};

// ---- The Messages API stream -------------------------------------------------------------------------------------------

class StreamAssembler {
public:
    /// Take one event. Unknown events are ignored (the API may add new ones).
    void Take(const SseEvent& e);
    void Reset() { *this = StreamAssembler(); }

    bool started() const { return m_started; }
    bool done() const { return m_done; }      ///< message_stop (or "[DONE]") arrived
    bool failed() const { return !m_error.empty(); }
    const std::string& error() const { return m_error; }   ///< an "error" event's message ("overloaded_error: ...")
    /// All the text blocks so far, joined (the window shows it while the answer streams).
    const std::string& text() const { return m_text; }
    /// The answer in the shape of a non-streamed one: {"id", "model", "content": [...], "stop_reason", "usage"}.
    json::Value Message() const;
    /// tool_use blocks whose input was not valid JSON (cut off at max_tokens, or malformed): their ids. Message() gives
    /// them an empty input; the agent answers them with an error instead of running them.
    const std::vector<std::string>& badToolInputs() const { return m_badInputs; }
    long long inputTokens() const;    ///< input + cache creation + cache read
    long long outputTokens() const;

private:
    struct Block {
        json::Value value;      ///< the content block as it is built
        std::string partial;    ///< tool_use: the input JSON so far
        bool open = false;
    };
    Block& At(std::size_t index);
    std::vector<Block> m_blocks;
    json::Value m_usage = json::Value::Obj();
    std::string m_id, m_model, m_stop, m_error, m_text;
    std::vector<std::string> m_badInputs;
    bool m_started = false, m_done = false;
};

// ---- Token counts ------------------------------------------------------------------------------------------------------   // lint-allow: secret (a heading, not a secret)

struct Usage {
    long long input = 0;        ///< input tokens billed at the full price
    long long cacheWrite = 0;   ///< input tokens written to the prompt cache
    long long cacheRead = 0;    ///< input tokens read from the cache (a tenth of the price)
    long long output = 0;
    long long AllInput() const { return input + cacheWrite + cacheRead; }
    long long Total() const { return AllInput() + output; }
    static Usage From(const json::Value* usageObject);   ///< the API's usage object (missing fields are 0)
    Usage& operator+=(const Usage& o) { input += o.input; cacheWrite += o.cacheWrite; cacheRead += o.cacheRead; output += o.output; return *this; }
};

/// Counts each request once. AddMessage(id, usage): Claude Code's stream-json sends one "assistant" event per content
/// block, each with the whole message's usage, so a message seen again replaces its earlier count instead of adding.
/// SetTotal(usage): the final "result" event's usage is the run's own total; once it is there it is the answer.
class UsageTally {
public:
    void AddMessage(const std::string& messageId, const Usage& u);
    void SetTotal(const Usage& u) { m_total = u; m_haveTotal = true; }
    Usage Get() const;
    void Reset() { *this = UsageTally(); }

private:
    std::vector<std::pair<std::string, Usage>> m_messages;
    Usage m_total;
    bool m_haveTotal = false;
};

/// The estimated price in US dollars of `u` on a model priced `inPerMTok` / `outPerMTok` per million tokens (cache writes
/// at 1.25 times the input price, cache reads at 0.1 times: Anthropic's published prompt-caching prices).
double CostUsd(const Usage& u, double inPerMTok, double outPerMTok);

// ---- Chats -------------------------------------------------------------------------------------------------------------

struct StepView {
    std::string plain;      ///< what the step did, in plain words
    std::string command;
    int state = 0;          ///< AgentStep::State as a number (0 waiting, 1 running, 2 done, 3 failed, 4 skipped)
    std::string detail;     ///< why it failed, or ""
};

struct Message {
    enum class Role : std::uint8_t { User, Assistant, Notice };
    Role role = Role::User;
    std::string text;
    std::int64_t time = 0;          ///< seconds since 1970 (UTC)
    std::vector<StepView> steps;    ///< Claude's: the commands it ran for this reply
    Usage usage;                    ///< Claude's: the tokens this reply used
    double costUsd = 0.0;           ///< API key: the estimated price; 0 on the Claude plan
    std::string model;
    bool onPlan = false;            ///< answered through Claude Code on the person's plan
    bool streaming = false;         ///< still arriving (not saved)
    bool failed = false;            ///< the turn ended with an error (text holds it)
    int undoSteps = 0;              ///< undo steps the reply made
    std::uint64_t revision = 0;     ///< bumped whenever the text changes (the window's layout cache uses it)
};

struct Conversation {
    std::string id;                 ///< file name stem: "c" + creation time + a random suffix
    std::string title;              ///< the first words of the first question until renamed
    bool titleSet = false;          ///< the person renamed it (the automatic title no longer changes)
    std::int64_t created = 0, updated = 0;
    std::vector<Message> messages;
    /// Claude Code: the session to resume for the next message ("" = start a new one). The API key path keeps its
    /// history in the agent while the editor runs, and rebuilds it from the messages after a restart.
    std::string claudeSession;
    /// Claude Code: the session as it was before each user message (index into messages -> session id), so Retry and
    /// Edit can go back to the point before that message.
    std::vector<std::pair<std::size_t, std::string>> sessionBefore;
    bool allowAll = false;          ///< "Allow all this chat" was chosen (not saved: a reopened chat asks again)

    json::Value ToJson() const;
    static bool FromJson(const json::Value& v, Conversation& out);
    /// The chat as plain user / assistant text turns (no tools, no thinking): what the API key path sends after a restart.
    json::Value TextHistory(std::size_t upTo = static_cast<std::size_t>(-1)) const;
    /// The index of the last message of the person (npos when none).
    std::size_t LastUserIndex() const;
    std::string SessionBefore(std::size_t userIndex) const;
};

/// A short title from the first question: its first line, at most `maxChars` characters, cut at a word.
std::string TitleFrom(const std::string& text, std::size_t maxChars = 48);

class ChatStore {
public:
    /// The folder the chats are saved in ("" = not saved). Load() reads every chat there.
    void SetFolder(const std::string& folder) { m_folder = folder; }
    const std::string& folder() const { return m_folder; }
    std::size_t Load();
    /// Save one chat (its own file, written whole and then renamed into place). False when it could not be written.
    bool Save(const Conversation& c) const;
    void SaveAll() const;

    Conversation& New(std::int64_t now);
    std::vector<Conversation>& all() { return m_chats; }
    const std::vector<Conversation>& all() const { return m_chats; }
    Conversation* Find(const std::string& id);
    Conversation* Current();
    const std::string& currentId() const { return m_current; }
    void Select(const std::string& id) { m_current = id; }
    bool Rename(const std::string& id, const std::string& title);
    /// Remove the chat and its file. The current chat moves to the newest one left.
    bool Delete(const std::string& id);
    /// Remove every chat and every chat file in the folder.
    void Clear();
    /// The chats newest first (by their last change), for the sidebar.
    std::vector<const Conversation*> Ordered() const;

private:
    std::string m_folder;
    std::vector<Conversation> m_chats;
    std::string m_current;
};

/// Retry: drop everything after the last question and give the question back (to send again). False when there is none.
bool PrepareRetry(Conversation& c, std::string& question);
/// Edit and resend: drop the message at `userIndex` (a question) and everything after it, and give its text back for the
/// input box. False when that message is not a question.
bool PrepareEdit(Conversation& c, std::size_t userIndex, std::string& question);

// ---- Markdown ----------------------------------------------------------------------------------------------------------

struct Span {
    std::string text;
    bool bold = false, italic = false, code = false;
};

struct MdBlock {
    enum class Kind : std::uint8_t { Paragraph, Heading, Bullet, Numbered, Quote, Code, Rule };
    Kind kind = Kind::Paragraph;
    int level = 0;          ///< Heading: 1 to 6; Bullet / Numbered: the indent (0, 1, 2 ...)
    std::string marker;     ///< Numbered: "3."
    std::string lang;       ///< Code: the word after the opening fence
    std::string text;       ///< Code: the code as it is; other kinds: the raw line text
    bool open = false;      ///< Code: the closing fence has not arrived yet (still streaming)
    std::vector<Span> spans;   ///< every kind but Code and Rule: the text with its emphasis
};

std::vector<MdBlock> ParseMarkdown(std::string_view text);
std::vector<Span> ParseInline(std::string_view text);
/// The code blocks of a reply, in order (the window's "Copy code" and "Apply to script").
std::vector<std::string> CodeBlocks(std::string_view text);

// ---- Settings ----------------------------------------------------------------------------------------------------------

/// The groups the editor's automation commands fall into, so the person can choose which ones Claude is offered (a
/// smaller list costs fewer tokens on every request).
enum ToolGroup : unsigned {
    kGroupScene = 1u << 0,       ///< scene, object, transform, component, prefab, selection, light, material, viewport, undo
    kGroupPlay = 1u << 1,        ///< play, physics, nav, test
    kGroupAnimation = 1u << 2,   ///< anim, animgraph, timeline, model
    kGroupScripts = 1u << 3,     ///< script, vs, api
    kGroupProject = 1u << 4,     ///< project, asset, file, build, package
    kGroupUi = 1u << 5,          ///< ui
    kGroupOther = 1u << 6,       ///< everything else (terrain, op, log, job, automation, editor ...)
    kGroupAll = (1u << 7) - 1,
};
unsigned ToolGroupOf(const std::string& command);
const char* ToolGroupName(unsigned group);

enum class ToolMode : std::uint8_t {
    ChatOnly,      ///< no tools: Claude only answers (the cheapest: no tool list is sent)
    LookOnly,      ///< read-only commands only: it can look at the scene and files, never change them
    LookAndChange, ///< every allowed command (changes still ask first unless "Auto")
};

struct ChatSettings {
    int style = 1;                     ///< reply length: 0 short, 1 normal, 2 detailed
    std::string instructions;          ///< custom instructions, added to the system prompt
    bool useTemperature = false;       ///< API key only; Claude 4.7 and newer models refuse it (so it is off by default)
    float temperature = 1.0f;
    float fontScale = 1.0f;            ///< the chat's text size (0.8 to 1.6)
    bool enterSends = true;            ///< Enter sends and Shift+Enter is a new line; false: Ctrl+Enter sends
    bool saveHistory = true;           ///< keep chats on disk (per user)
    bool showSteps = true;             ///< the steps under each reply open (false: folded)
    bool showUsage = true;             ///< the token line under each reply
    bool showTimes = true;             ///< the time on each message
    ToolMode toolMode = ToolMode::LookAndChange;
    unsigned toolGroups = kGroupAll;
    /// API key: "" (the model's default: medium on claude-opus-5-5), low, medium, high, xhigh, max. "low" by default:
    /// most chat questions need little thinking, and the person can raise it in Settings.
    std::string effort = "low";
    /// API key: the allowed tools go with "defer_loading" and the tool search tool, so Claude loads only the tools it
    /// looks up (on by default; off sends every allowed tool's whole description on every request).
    bool toolSearch = true;
    bool stream = true;                ///< API key: text appears as it is written

    /// Whether `command` (with its Mutates flag) is offered to Claude under these settings.
    bool ToolAllowed(const std::string& command, bool mutates) const;
    /// The lines added to the agent's system prompt for the reply length, the tool mode and the custom instructions.
    std::string PromptAddendum() const;
};

/// "key=value" lines (the instructions with \n written as "\\n"). Unknown keys are skipped on load.
std::string SaveSettingsText(const ChatSettings& s);
void LoadSettingsText(const std::string& text, ChatSettings& s);
bool SaveSettingsFile(const std::string& path, const ChatSettings& s);
bool LoadSettingsFile(const std::string& path, ChatSettings& s);

/// "12,345"
std::string Grouped(long long n);
/// "in 1,200 · cached 30,000 · out 300 · about $0.01" (or "on your Claude plan").
std::string UsageLine(const Message& m);

} // namespace okay::automation::chat
