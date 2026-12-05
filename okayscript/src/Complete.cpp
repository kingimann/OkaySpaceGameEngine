// Autocomplete from the language (Complete.hpp). Written for this project: it reads the token stream (so half-typed
// code still gives names), finds the declarations OkayScript has (function, class and its members, var and typed
// declarations, event, import, foreach and catch names, parameters) and keeps the ones visible at the caret.
#include "okayscript/Complete.hpp"
#include "okayscript/Lexer.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

namespace okayscript {

const std::vector<std::string>& LanguageKeywords() {
    static const std::vector<std::string> k = {
        "var", "const", "static", "public", "function", "return", "if", "else", "while", "do", "for", "foreach", "in",
        "break", "continue", "switch", "case", "default", "try", "catch", "finally", "throw", "class", "constructor",
        "destructor", "new", "this",
        "super", "enum", "event", "import", "as", "is", "yield", "true", "false", "null", "int", "float", "bool",
        "string", "void", "long", "short", "double", "char", "signed", "unsigned", "string_view"};
    return k;
}

namespace {

using Kind = CompletionItem::Kind;

bool StartsWithNoCase(const std::string& s, const std::string& p) {
    if (p.size() > s.size()) return false;
    for (std::size_t i = 0; i < p.size(); ++i)
        if (std::tolower((unsigned char)s[i]) != std::tolower((unsigned char)p[i])) return false;
    return true;
}

// Tokens of text that may not compile: a line the lexer can't read (a string still being typed) is blanked out.
std::vector<Token> TolerantTokens(const std::string& source) {
    std::string text = source;
    for (int tries = 0; tries < 64; ++tries) {
        try {
            Lexer lx(text);
            return lx.Scan();
        } catch (const ScriptError& e) {
            std::size_t at = 0;
            for (int l = 1; l < e.line && at != std::string::npos; ++l) {
                at = text.find('\n', at);
                if (at != std::string::npos) ++at;
            }
            if (e.line < 1 || at == std::string::npos || at >= text.size()) break;
            std::size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            bool changed = false;
            for (std::size_t k = at; k < end; ++k) if (text[k] != ' ') { text[k] = ' '; changed = true; }
            if (!changed) break;
        }
    }
    return {Token{Tok::End, "", 0, 1}};
}

struct ClassInfo {
    std::string base;
    std::vector<CompletionItem> members, statics;
    std::size_t open = 0, close = 0;   // token indexes of its braces
};
struct FunctionInfo {
    std::string name;
    std::vector<std::string> params;
    std::size_t open = 0, close = 0;   // its body's braces
};

bool IsDeclWordBefore(const std::string& w) {
    static const std::set<std::string> no = {"return", "new", "else", "throw", "yield", "in", "is", "as", "case",
                                             "import", "using", "namespace", "goto"};
    return !no.count(w);
}

const std::vector<std::string>& ValueMethods() {
    static const std::vector<std::string> m = {
        "Count", "Length", "Add", "Remove", "RemoveAt", "Insert", "Contains", "IndexOf", "Clear", "Sort", "Reverse",
        "ContainsKey", "Keys", "Values", "ToUpper", "ToLower", "Substring", "Split", "Trim", "Replace", "StartsWith",
        "EndsWith", "map", "filter", "reduce", "find", "find_index", "any", "all", "for_each", "push", "pop", "slice",
        "join", "keys", "values", "items", "has", "get", "set", "split", "replace", "trim", "upper", "lower", "format",
        "repeat", "chars", "contains", "starts_with", "ends_with", "next", "done", "to_list"};
    return m;
}

} // namespace

std::vector<CompletionItem> CompleteAt(const std::string& source, int line, int column,
                                       const std::vector<std::string>& hostNames) {
    // ---- What is being typed: `pre` after an optional `receiver.` ----
    std::string lineText;
    {
        std::size_t at = 0;
        for (int l = 1; l < line && at != std::string::npos; ++l) {
            at = source.find('\n', at);
            if (at != std::string::npos) ++at;
        }
        if (at != std::string::npos && at <= source.size()) {
            const std::size_t end = source.find('\n', at);
            lineText = source.substr(at, end == std::string::npos ? std::string::npos : end - at);
        }
    }
    if (column - 1 < (int)lineText.size()) lineText.resize(column > 0 ? (std::size_t)column - 1 : 0);
    std::size_t w = lineText.size();
    while (w > 0 && (std::isalnum((unsigned char)lineText[w - 1]) || lineText[w - 1] == '_' || lineText[w - 1] == '.')) --w;
    std::string typed = lineText.substr(w), receiver, pre = typed;
    const std::size_t dot = typed.rfind('.');
    const bool member = dot != std::string::npos;
    if (member) { receiver = typed.substr(0, dot); pre = typed.substr(dot + 1); }
    if (!receiver.empty() && receiver.find('.') != std::string::npos) receiver = receiver.substr(receiver.rfind('.') + 1);

    // ---- The declarations, from the tokens ----
    const std::vector<Token> t = TolerantTokens(source);
    auto before = [&](std::size_t i) { return t[i].line < line || (t[i].line == line && t[i].column < column - (int)typed.size()); };
    std::size_t caret = 0;   // first token at or after the caret
    while (caret + 1 < t.size() && before(caret)) ++caret;

    std::map<std::string, ClassInfo> classes;
    std::vector<FunctionInfo> functions;
    std::vector<CompletionItem> globals;
    std::unordered_map<std::string, std::string> varClass;   // var e = new Enemy(...)
    // matching braces
    std::vector<std::size_t> match(t.size(), 0), stack;
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i].type == Tok::LBrace) stack.push_back(i);
        else if (t[i].type == Tok::RBrace && !stack.empty()) { match[stack.back()] = i; match[i] = stack.back(); stack.pop_back(); }
    }
    for (std::size_t s : stack) match[s] = t.size() - 1;   // unclosed (still being typed): to the end
    // Parameters of `( ... )` starting at token p (the '('); returns the index after ')'.
    auto params = [&](std::size_t p, std::vector<std::string>& out) {
        int depth = 0;
        std::size_t i = p;
        for (; i < t.size() && t[i].type != Tok::End; ++i) {
            if (t[i].type == Tok::LParen) ++depth;
            else if (t[i].type == Tok::RParen) { if (--depth == 0) { ++i; break; } }
            else if (depth == 1 && t[i].type == Tok::Ident &&
                     (t[i + 1].type == Tok::Comma || t[i + 1].type == Tok::RParen || t[i + 1].type == Tok::Assign))
                out.push_back(t[i].text);
        }
        return i;
    };
    // A function or method header at i: `function name(`, `name(...) {`, `Type name(...) {`. Fills f and returns true.
    auto header = [&](std::size_t i, FunctionInfo& f) {
        std::size_t n = i;
        if (t[i].type == Tok::Function) n = i + 1;
        else {
            while (t[n].type == Tok::Ident && t[n + 1].type == Tok::Ident && t[n + 1].line == t[n].line) ++n;
        }
        if (t[n].type != Tok::Ident || t[n + 1].type != Tok::LParen || t[n].text.find('.') != std::string::npos) return false;
        if (t[i].type != Tok::Function && n > 0 && (t[n - 1].type == Tok::Dot || t[n - 1].type == Tok::Assign)) return false;
        static const std::set<std::string> stmt = {"if", "while", "for", "foreach", "switch", "catch", "using", "return", "new"};
        if (stmt.count(t[n].text)) return false;
        std::vector<std::string> ps;
        const std::size_t after = params(n + 1, ps);
        if (t[after].type != Tok::LBrace) return false;
        f.name = t[n].text;
        f.params = ps;
        f.open = after;
        f.close = match[after];
        return true;
    };

    std::size_t i = 0;
    while (i < t.size() && t[i].type != Tok::End) {
        // class Name [: Base] { members }
        if (t[i].type == Tok::Ident && (t[i].text == "class" || t[i].text == "struct") && t[i + 1].type == Tok::Ident) {
            ClassInfo c;
            const std::string name = t[i + 1].text;
            std::size_t j = i + 2;
            if (t[j].type == Tok::Colon && t[j + 1].type == Tok::Ident) { c.base = t[j + 1].text; j += 2; }
            while (t[j].type != Tok::LBrace && t[j].type != Tok::End) ++j;
            if (t[j].type != Tok::LBrace) break;
            c.open = j;
            c.close = match[j];
            for (std::size_t k = j + 1; k < c.close;) {
                bool isStatic = false;
                std::size_t s = k;
                while (t[s].type == Tok::Ident && (t[s].text == "public" || t[s].text == "private" || t[s].text == "static")) {
                    if (t[s].text == "static") isStatic = true;
                    ++s;
                }
                FunctionInfo f;
                if (header(s, f)) {
                    if (f.name != name) {
                        std::string sig = f.name + "(";
                        for (std::size_t q = 0; q < f.params.size(); ++q) sig += (q ? ", " : "") + f.params[q];
                        (isStatic ? c.statics : c.members).push_back({f.name, Kind::Method, "method " + sig + ") of " + name});
                    }
                    if (f.open < c.close && f.close > f.open) { k = f.close + 1; continue; }
                }
                if (t[s].type == Tok::Var && t[s + 1].type == Tok::Ident)
                    (isStatic ? c.statics : c.members).push_back({t[s + 1].text, Kind::Field, "field of " + name});
                else if (t[s].type == Tok::Ident && t[s + 1].type == Tok::Ident && t[s + 1].line == t[s].line &&
                         (t[s + 2].type == Tok::Assign || t[s + 2].type == Tok::Semicolon || t[s + 2].type == Tok::LBrace ||
                          t[s + 2].type == Tok::RBrace || t[s + 2].line != t[s + 1].line))
                    (isStatic ? c.statics : c.members).push_back({t[s + 1].text, t[s + 2].type == Tok::LBrace ? Kind::Field : Kind::Field,
                                                                  (t[s + 2].type == Tok::LBrace ? "property of " : "field of ") + name});
                if (t[k].type == Tok::LBrace) { k = match[k] + 1; continue; }
                ++k;
            }
            classes[name] = c;
            globals.push_back({name, Kind::Class, "class " + name + (c.base.empty() ? "" : " : " + c.base)});
            i = c.close + 1;
            continue;
        }
        FunctionInfo f;
        if ((t[i].type == Tok::Function || t[i].type == Tok::Ident) && header(i, f)) {
            std::string sig = "function " + f.name + "(";
            for (std::size_t q = 0; q < f.params.size(); ++q) sig += (q ? ", " : "") + f.params[q];
            globals.push_back({f.name, Kind::Function, sig + ")"});
            functions.push_back(f);
            i = f.close + 1;
            continue;
        }
        // top-level declarations
        if (t[i].type == Tok::Var && t[i + 1].type == Tok::Ident) {
            globals.push_back({t[i + 1].text, Kind::Variable, "global"});
            if (t[i + 2].type == Tok::Assign && t[i + 3].type == Tok::Ident && t[i + 3].text == "new" && t[i + 4].type == Tok::Ident)
                varClass[t[i + 1].text] = t[i + 4].text;
        } else if (t[i].type == Tok::Ident && t[i].text == "event" && t[i + 1].type == Tok::Ident) {
            std::size_t n = i + 1;
            while (t[n + 1].type == Tok::Ident && t[n + 1].line == t[n].line) ++n;
            globals.push_back({t[n].text, Kind::Event, "event (raise it with " + t[n].text + "(...), listen with +=)"});
            i = n + 1;
            continue;
        } else if (t[i].type == Tok::Ident && t[i].text == "import" && t[i + 1].type == Tok::String) {
            std::string alias;
            if (t[i + 2].type == Tok::Ident && t[i + 2].text == "as" && t[i + 3].type == Tok::Ident) alias = t[i + 3].text;
            else {
                alias = t[i + 1].text;
                const std::size_t sl = alias.find_last_of("/\\");
                if (sl != std::string::npos) alias = alias.substr(sl + 1);
                const std::size_t d = alias.find('.');
                if (d != std::string::npos) alias.resize(d);
            }
            if (!alias.empty()) globals.push_back({alias, Kind::Module, "module \"" + t[i + 1].text + "\""});
        } else if (t[i].type == Tok::Ident && t[i + 1].type == Tok::Ident && t[i + 1].line == t[i].line &&
                   IsDeclWordBefore(t[i].text) && t[i + 1].text.find('.') == std::string::npos &&
                   (t[i + 2].type == Tok::Assign || t[i + 2].type == Tok::Semicolon || t[i + 2].line != t[i + 1].line)) {
            globals.push_back({t[i + 1].text, Kind::Variable, t[i].text + " (global)"});
        }
        if (t[i].type == Tok::LBrace) { i = match[i] + 1; continue; }
        ++i;
    }

    // ---- The function (or method) the caret is in: its parameters and the locals declared before the caret ----
    std::vector<CompletionItem> locals;
    std::string inClass;
    auto collectLocals = [&](const FunctionInfo& f) {
        for (const std::string& p : f.params) locals.push_back({p, Kind::Parameter, "parameter of " + f.name});
        for (std::size_t k = f.open + 1; k < f.close && k < caret; ++k) {
            if (t[k].type == Tok::Var && t[k + 1].type == Tok::Ident) {
                locals.push_back({t[k + 1].text, Kind::Variable, "local"});
                if (t[k + 2].type == Tok::Assign && t[k + 3].type == Tok::Ident && t[k + 3].text == "new" && t[k + 4].type == Tok::Ident)
                    varClass[t[k + 1].text] = t[k + 4].text;
            } else if ((t[k].type == Tok::Var || t[k].type == Tok::LBracket || t[k].type == Tok::Comma) &&
                       t[k + 1].type == Tok::Ident && (t[k + 2].type == Tok::Comma || t[k + 2].type == Tok::RBracket) && k > 0 &&
                       (t[k].type == Tok::Var || t[k - 1].type == Tok::Var || t[k - 1].type == Tok::Ident || t[k - 1].type == Tok::For)) {
                locals.push_back({t[k + 1].text, Kind::Variable, "local"});   // var [a, b] = ...
            } else if (t[k].type == Tok::Function && t[k + 1].type == Tok::Ident && t[k + 2].type == Tok::LParen) {
                locals.push_back({t[k + 1].text, Kind::Function, "local function"});
            } else if (t[k].type == Tok::Ident && t[k + 1].type == Tok::In && (t[k - 1].type == Tok::For || t[k - 1].type == Tok::Var)) {
                locals.push_back({t[k].text, Kind::Variable, "loop variable"});
            } else if (t[k].type == Tok::Ident && t[k].text == "catch" && t[k + 1].type == Tok::LParen) {
                std::size_t n = k + 2;
                while (t[n + 1].type == Tok::Ident) ++n;
                if (t[n].type == Tok::Ident) locals.push_back({t[n].text, Kind::Variable, "the caught error"});
            } else if (t[k].type == Tok::Ident && t[k + 1].type == Tok::Ident && t[k + 1].line == t[k].line &&
                       IsDeclWordBefore(t[k].text) && t[k + 1].text.find('.') == std::string::npos &&
                       (t[k + 2].type == Tok::Assign || t[k + 2].type == Tok::Semicolon)) {
                locals.push_back({t[k + 1].text, Kind::Variable, t[k].text + " (local)"});
            }
        }
    };
    for (const FunctionInfo& f : functions)
        if (caret > f.open && caret <= f.close) collectLocals(f);
    for (const auto& kv : classes) {
        const ClassInfo& c = kv.second;
        if (caret <= c.open || caret > c.close) continue;
        inClass = kv.first;
        for (std::size_t k = c.open + 1; k < c.close; ++k) {
            FunctionInfo f;
            std::size_t s = k;
            while (t[s].type == Tok::Ident && (t[s].text == "public" || t[s].text == "private" || t[s].text == "static")) ++s;
            if (header(s, f)) {
                if (caret > f.open && caret <= f.close) collectLocals(f);
                k = f.close;
            }
        }
    }

    // ---- The answer ----
    std::vector<CompletionItem> out;
    std::set<std::string> seen;
    auto add = [&](const CompletionItem& it) {
        if (it.label.empty() || !StartsWithNoCase(it.label, pre)) return;
        if (it.label == pre && member) return;
        if (seen.insert(it.label).second) out.push_back(it);
    };
    auto classMembers = [&](const std::string& cls, bool statics) {
        for (std::string c = cls; !c.empty();) {
            auto it = classes.find(c);
            if (it == classes.end()) break;
            for (const auto& m : statics ? it->second.statics : it->second.members) add(m);
            c = it->second.base;
        }
    };
    if (member) {
        if (receiver == "this" && !inClass.empty()) classMembers(inClass, false);
        else if (classes.count(receiver)) classMembers(receiver, true);
        else if (varClass.count(receiver)) classMembers(varClass[receiver], false);
        else for (const std::string& m : ValueMethods()) add({m, Kind::Method, "method of a text, list, map or generator"});
        return out;
    }
    for (const auto& it : locals) add(it);
    if (!inClass.empty()) classMembers(inClass, false);
    for (const auto& it : globals) add(it);
    for (const std::string& k : LanguageKeywords()) add({k, Kind::Keyword, "keyword"});
    for (const std::string& h : hostNames) add({h, Kind::Host, "engine"});
    return out;
}

} // namespace okayscript
