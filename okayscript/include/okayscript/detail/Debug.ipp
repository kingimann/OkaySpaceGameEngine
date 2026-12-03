#pragma once
// What a debugger can see of a running OkayScript program: its call stack, each frame's locals, the globals, and an
// expression worked out where the program stopped. Written for this project from the general idea of a source-line
// debugger (frames of calls, their variables, watches); no other debugger's code. The stops themselves (breakpoints,
// stepping, errors) are the host's (BasicDebugHook in Runtime.hpp); the machine calls it at every statement (Op::Line).
#include "okayscript/Lexer.hpp"
#include "okayscript/Parser.hpp"
#include <algorithm>
#include <map>

namespace okayscript {

namespace detail {
/// The names a variable list leaves out: the machine's own entries in a closure box.
inline bool DebugHidden(const std::string& n) { return n == "__up" || n == "__k" || n.rfind("__item", 0) == 0; }
} // namespace detail

template <class V> std::vector<DebugFrame> BasicRuntime<V>::DebugStack() const {
    std::vector<DebugFrame> out;
    int line = curLine, col = curCol;
    for (int i = (int)scopes.size() - 1; i >= 1; --i) {
        const Env& e = scopes[(std::size_t)i];
        if (!e.fnName) continue;   // a scope that is not a call (none today, kept for hosts that push their own)
        DebugFrame f;
        f.function = *e.fnName;
        f.line = line;
        f.column = col;
        f.scope = i;
        out.push_back(f);
        line = e.callerLine;
        col = e.callerCol;
    }
    if (topRuns > 0 || out.empty()) {
        DebugFrame f;
        f.function = "(top level)";
        f.line = line;
        f.column = col;
        f.scope = 0;
        out.push_back(f);
    }
    return out;
}

template <class V> std::vector<std::pair<std::string, V>> BasicRuntime<V>::DebugLocals(int frame) const {
    std::map<std::string, V> found;
    const std::vector<DebugFrame> stack = DebugStack();
    if (frame < 0 || frame >= (int)stack.size() || stack[(std::size_t)frame].scope == 0) return {};
    const Env& e = scopes[(std::size_t)stack[(std::size_t)frame].scope];
    if (e.chunk && e.slots && e.slotState)
        for (std::size_t i = 0; i < e.chunk->slotNames.size(); ++i)
            if (e.slotState[i] & kDeclared) found.emplace(e.chunk->slotNames[i], e.slots[i]);
    for (const auto& kv : e.vars) found.emplace(kv.first, kv.second);
    // the variables its lambdas share (this call's box, then the boxes it was made in)
    for (auto m = e.env.AsMap(); m;) {
        for (const auto& kv : *m) if (!detail::DebugHidden(kv.first)) found.emplace(kv.first, kv.second);
        auto up = m->find("__up");
        if (up == m->end()) break;
        m = up->second.AsMap();
    }
    std::vector<std::pair<std::string, V>> out;
    for (auto& kv : found) if (!detail::DebugHidden(kv.first)) out.emplace_back(kv.first, kv.second);
    return out;
}

template <class V> std::vector<std::pair<std::string, V>> BasicRuntime<V>::DebugGlobals() const {
    std::map<std::string, V> found;
    for (const auto& kv : scopes.front().vars) if (!detail::DebugHidden(kv.first)) found.emplace(kv.first, kv.second);
    if (statics) for (const auto& kv : statics->vars) found.emplace(kv.first, kv.second);
    return std::vector<std::pair<std::string, V>>(found.begin(), found.end());
}

template <class V>
bool BasicRuntime<V>::DebugEvaluate(const std::string& expression, int frame, V& out, std::string& error) {
    const std::vector<DebugFrame> stack = DebugStack();
    if (frame < 0 || frame >= (int)stack.size()) { error = "there is no frame " + std::to_string(frame); return false; }
    ExprPtr e;
    try {
        Lexer lx(expression);
        Parser p(lx.Scan());
        e = p.ParseExpression();
        if (!p.AtEnd()) { error = "only one expression can be watched"; return false; }
    } catch (const ScriptError& ex) {
        error = ex.what();
        return false;
    }
    // The frames inside the one asked for step aside while it runs, so its names are found first; they come back
    // after (their slots stay where they are: only the scope records move).
    const std::size_t keep = (std::size_t)stack[(std::size_t)frame].scope + 1;
    std::vector<Env> inner;
    for (std::size_t i = keep; i < scopes.size(); ++i) inner.push_back(std::move(scopes[i]));
    scopes.resize(keep);
    BumpVars();
    BasicDebugHook<V>* const hook = debug;
    debug = nullptr;   // no stops inside a watch
    const int line = curLine, col = curCol;
    const V savedRet = retVal;
    bool ok = true;
    // A watch of a name that does not exist here is an error (in a running program it would read as 0).
    try {
        Lexer lx(expression);
        const std::vector<Token> toks = lx.Scan();
        for (std::size_t i = 0; i < toks.size(); ++i) {
            const Token& t = toks[i];
            if (t.type != Tok::Ident || t.text == "null" || t.text == "this" || t.text == "new") continue;
            if (i > 0 && (toks[i - 1].type == Tok::Dot || toks[i - 1].type == Tok::QuestionDot)) continue;
            if (toks[i + 1].type == Tok::LParen || toks[i + 1].type == Tok::Arrow) continue;   // a call, a lambda
            const std::string head = t.text.substr(0, t.text.find('.'));
            if (head == "this" || Lookup(head) || functions.count(head) || classes.count(head) || SelfField(head)) continue;
            V hostValue;
            if (hooks && (hooks->ReadName(*this, t.text, hostValue) || head != t.text)) continue;   // the host's name
            error = "'" + head + "' isn't a variable here";
            ok = false;
            break;
        }
    } catch (const ScriptError&) {}
    if (ok) try {
        ChunkPtr code = CompileExpr(*e);
        RunChunk(*code);
        out = std::move(retVal);
    } catch (const std::exception& ex) {
        error = ex.what();
        ok = false;
    }
    retVal = savedRet;
    curLine = line;
    curCol = col;
    debug = hook;
    scopes.resize(keep);   // a failed watch may leave a scope behind
    for (Env& env : inner) scopes.push_back(std::move(env));
    BumpVars();
    return ok;
}

} // namespace okayscript
