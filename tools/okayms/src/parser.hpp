#pragma once
// The parser: declarations, types, classes, templates and functions. The statement, expression and call
// parts of the parser are in parse_stmt.cpp, parse_expr.cpp and parse_call.cpp.
// Moved out of compile.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "compile_internal.hpp"

namespace okayms {
namespace compiler {
struct Parser {
    std::vector<Token>& tokens;
    size_t at = 0;
    std::string error;
    std::vector<FuncDecl> funcs;
    std::vector<std::string> strings;
    std::vector<StructDef> structs;
    std::vector<Global> globals;
    std::vector<FuncType> func_types;
    std::map<std::string, Type> typedefs;
    std::map<std::string, uint64_t> enum_values;
    std::vector<Local>* cur_locals = nullptr;
    std::string current_fn;
    // The namespaces open at the top level: "a::b" and its decorated form "b@a" (innermost first).
    std::string current_ns;
    // The namespaces named by `using namespace`, in the order written.
    std::vector<std::string> using_namespaces{};
    // Round 47: the lines of the preprocessed text where each of the first using_namespaces is in effect: from the
    // directive to the '}' that closes the block or namespace it is written in ([namespace.udir] 2: to the end of its
    // scope; INT32_MAX at file scope). Only pick_with_using reads them; the other lookups take every directive of the file.
    std::vector<std::pair<int, int>> using_lines{};
    std::pair<int, int> directive_lines(size_t i) const {
        int depth = 0;
        for (size_t k = i; k < tokens.size(); ++k) {
            if (tokens[k].kind == TLBrace) ++depth;
            else if (tokens[k].kind == TRBrace && depth-- == 0) return {tokens[i].line, tokens[k].line};
        }
        return {tokens[i].line, INT32_MAX};
    }
    bool using_in_effect(size_t u) const {
        if (u >= using_lines.size() || at >= tokens.size()) return true;
        const int line = tokens[at].line;
        return line <= 0 || (line >= using_lines[u].first && line <= using_lines[u].second);
    }
    std::string ns_mangled{};
    std::vector<std::string> ns_parts{};
    std::vector<size_t> ns_open{};  // how many names each open brace pushed (0 for an unnamed namespace)
    // extern "C" ([dcl.link]): a function declared under it keeps its plain name as the symbol, also inside a namespace.
    std::map<std::string, std::string> global_alias{};  // variable name -> the internal name of its latest declaration
    std::vector<bool> ns_is_c{};
    std::vector<bool> ns_is_anon{};
    int anon_depth = 0;
    int c_linkage = 0;
    bool c_single = false;
    std::set<std::string> namespaces{};
    void update_ns() {
        current_ns.clear();
        ns_mangled.clear();
        for (size_t i = 0; i < ns_parts.size(); ++i) current_ns += (i == 0 ? "" : "::") + ns_parts[i];
        for (size_t i = ns_parts.size(); i-- > 0;) ns_mangled += (ns_mangled.empty() ? "" : "@") + ns_parts[i];
        rebind_ns_types();
    }
    // Round 33: a type name declared at namespace scope in more than one namespace ([basic.lookup.unqual] 1 and 4,
    // [namespace.qual], [namespace.udecl]). `typedefs` is one flat table, so okay::script's `using Value = variant<...>`
    // replaced okay::js's class `Value` everywhere after it (JavaScriptVM.cpp's `using js::Value; Value::Obj(h)` and the
    // js class's own member functions). For a name declared by a typedef (or alias) at namespace scope, each declaration
    // is kept here with its namespace, and so is each class of that name at namespace scope. When the namespace being
    // read changes, the table gets the declaration that namespace sees: the one in the innermost enclosing namespace,
    // else one in a namespace named by a using-directive (or a using-declaration, which okay-ms reads as a directive),
    // else (no declaration in sight) the last typedef as before. A class wins by leaving the name out of the table (the
    // class lookup then finds it). A typedef of the same name in a class, a template parameter or a local, written into
    // the table over a namespace one, is never replaced: the table is changed only while it still holds what this code
    // put there.
    struct NsTypeDecl {
        std::string ns;
        bool is_class = false;
        int struct_id = -1;
        Type type{};
    };
    std::map<std::string, std::vector<NsTypeDecl>> ns_types_{};
    std::map<std::string, int> ns_types_installed_{};  // name -> index of the declaration the table holds
    size_t ns_types_scanned_ = 0;                       // classes looked at so far for those names
    static bool same_type_(const Type& a, const Type& b) {
        return a.pointers == b.pointers && a.base == b.base && a.array_len == b.array_len && a.more == b.more &&
               a.pdims == b.pdims &&
               a.struct_id == b.struct_id && a.func_id == b.func_id && a.is_unsigned == b.is_unsigned &&
               a.is_const == b.is_const && a.is_ref == b.is_ref && a.rref == b.rref && a.is_bool == b.is_bool &&
               a.wide == b.wide && a.enum_id == b.enum_id && a.memptr == b.memptr && a.memfn == b.memfn && a.tpat == b.tpat;
    }
    void add_ns_type_class(std::vector<NsTypeDecl>& decls, int sid) {
        for (const NsTypeDecl& d : decls)
            if (d.is_class && d.struct_id == sid) return;
        NsTypeDecl d;
        d.ns = structs[static_cast<size_t>(sid)].ns;
        d.is_class = true;
        d.struct_id = sid;
        decls.push_back(d);
    }
    // A typedef (or `using N = T;`) read at namespace scope: into the table, and remembered with its namespace.
    void declare_ns_typedef(const std::string& name, const Type& type) {
        typedefs[name] = type;
        const bool fresh = ns_types_.find(name) == ns_types_.end();
        std::vector<NsTypeDecl>& decls = ns_types_[name];
        int idx = -1;
        for (size_t i = 0; i < decls.size(); ++i)
            if (!decls[i].is_class && decls[i].ns == current_ns) idx = static_cast<int>(i);
        if (idx < 0) {
            NsTypeDecl d;
            d.ns = current_ns;
            decls.push_back(d);
            idx = static_cast<int>(decls.size()) - 1;
        }
        decls[static_cast<size_t>(idx)].type = type;
        if (fresh)
            for (size_t i = 0; i < structs.size(); ++i)
                if (structs[i].name == name && structs[i].parent < 0) add_ns_type_class(decls, static_cast<int>(i));
        ns_types_installed_[name] = idx;
        install_ns_type(name);
    }
    int pick_ns_type(const std::vector<NsTypeDecl>& decls) const {
        int best = -1;
        size_t best_len = 0;
        for (size_t i = 0; i < decls.size(); ++i) {
            if (!ns_encloses(decls[i].ns, current_ns)) continue;
            const size_t len = decls[i].ns.size();
            if (best < 0 || len > best_len || (len == best_len && decls[static_cast<size_t>(best)].is_class && !decls[i].is_class)) {
                best = static_cast<int>(i);
                best_len = len;
            }
        }
        if (best >= 0) return best;
        for (size_t u = using_namespaces.size(); u-- > 0 && best < 0;)
            for (size_t i = 0; i < decls.size(); ++i)
                if (ns_names(decls[i].ns, using_namespaces[u]) &&
                    (best < 0 || (decls[static_cast<size_t>(best)].is_class && !decls[i].is_class)))
                    best = static_cast<int>(i);
        if (best >= 0) return best;
        for (size_t i = decls.size(); i-- > 0;)
            if (!decls[i].is_class) return static_cast<int>(i);
        return -1;
    }
    void install_ns_type(const std::string& name) {
        const auto it = ns_types_.find(name);
        if (it == ns_types_.end() || it->second.size() < 2) return;
        const std::vector<NsTypeDecl>& decls = it->second;
        const int pick = pick_ns_type(decls);
        if (pick < 0) return;
        const auto inst = ns_types_installed_.find(name);
        if (inst != ns_types_installed_.end()) {
            if (inst->second == pick) return;
            const NsTypeDecl& was = decls[static_cast<size_t>(inst->second)];
            const auto td = typedefs.find(name);
            if (was.is_class ? td != typedefs.end() : (td == typedefs.end() || !same_type_(td->second, was.type))) return;
        }
        const NsTypeDecl& now = decls[static_cast<size_t>(pick)];
        if (now.is_class) typedefs.erase(name);
        else typedefs[name] = now.type;
        ns_types_installed_[name] = pick;
    }
    void rebind_ns_types() {
        if (ns_types_.empty()) return;
        for (; ns_types_scanned_ < structs.size(); ++ns_types_scanned_) {
            const StructDef& sd = structs[ns_types_scanned_];
            if (sd.parent >= 0) continue;
            const auto it = ns_types_.find(sd.name);
            if (it != ns_types_.end()) add_ns_type_class(it->second, static_cast<int>(ns_types_scanned_));
        }
        for (const auto& entry : ns_types_)
            if (entry.second.size() >= 2) install_ns_type(entry.first);
    }
    // The type named by the qualified token k (`sc::Value` in an expression), when it is one of those names: true and the
    // type (a class as base 3 and its id).
    bool qualified_ns_type_at(size_t k, Type* out) {
        if (k >= tokens.size() || !tokens[k].nsq) return false;
        const int q = qualified_ns_type(tokens[k].text, tokens[k].qual);
        if (q < 0) return false;
        const NsTypeDecl& d = ns_types_[tokens[k].text][static_cast<size_t>(q)];
        if (d.is_class) {
            *out = Type{};
            out->base = 3;
            out->struct_id = d.struct_id;
        } else {
            *out = d.type;
        }
        return true;
    }
    // `ns::Name` where Name is one of those type names: the declaration in the namespace written (or -1).
    int qualified_ns_type(const std::string& name, const std::string& qual) const {
        const auto it = ns_types_.find(name);
        if (it == ns_types_.end() || it->second.size() < 2 || qual.empty()) return -1;
        int best = -1;
        int best_rank = -1;
        for (size_t i = 0; i < it->second.size(); ++i) {
            const int r = ns_qual_rank(it->second[i].ns, qual);
            if (r < 0) continue;
            if (best < 0 || r > best_rank ||
                (r == best_rank && it->second[static_cast<size_t>(best)].is_class && !it->second[i].is_class)) {
                best = static_cast<int>(i);
                best_rank = r;
            }
        }
        return best;
    }
    // Spellings that only restate what the compiler already does are rewritten before parsing, each from
    // its rule in ISO/IEC 14882:
    //   constexpr -> const; inline, explicit, noexcept (with its operand), override, final, [[attributes]]
    //   are dropped; static_assert(...) is dropped (it is not checked); nullptr -> 0
    //   using Name = type; -> typedef type Name;  using namespace x; is dropped
    //   enum class E : T { } and enum E : T { } -> enum E { } (the underlying type is int)
    //   Scoped enumerators are renamed "E::X" (one token), so two enums may share an enumerator name
    //   static_cast<T>(x), reinterpret_cast and const_cast -> (T)(x)
    // `operator` and the operator symbol become one identifier token ("operator+", "operator[]", "operator()"),
    // so a declaration or a call of an operator function reads like any other function. A conversion function
    // `operator T()` is written the way a function with a return type is read: T moves in front and the name is
    // "operator conv" and T's spelling ([class.conv.fct], [over.oper]).
    // template <class T> using X = type; ([temp.alias]) becomes a class template holding the type,
    //   template <class T> struct X__alias { typedef type type; };
    // and each later X<args> becomes X__alias<args>::type. Own stand-in for alias templates, at the token level.
    void expand_alias_templates() {
        std::set<std::string> names;
        std::vector<Token> out;
        out.reserve(tokens.size());
        auto make = [&](const Token& like, Tok kind, const std::string& text) {
            Token t = like;
            t.kind = kind;
            t.text = text;
            return t;
        };
        // The braces open at this point, each with whether it is a class body; for the outermost class body open, where
        // its declaration starts in `out` (an alias template declared in a class is put there, before the class: a
        // member class template is not read here; Round 29, EventBus::Handler).
        std::vector<bool> brace_is_class;
        size_t class_depth = 0;
        size_t hoist_at = 0;
        for (size_t i = 0; i < tokens.size(); ++i) {
            const Token& t = tokens[i];
            if (t.kind == TLBrace) {
                bool is_class = false;
                size_t decl_start = out.size();
                for (size_t k = out.size(); k-- > 0;) {
                    const Tok kk = out[k].kind;
                    if (kk == TSemi || kk == TLBrace || kk == TRBrace || kk == TRParen || kk == TAssign) break;
                    if (kk == TStruct || kk == TUnion) {
                        is_class = true;
                        decl_start = k;
                        if (k > 0 && out[k - 1].kind == TGt) {
                            // template <...> class X {: the declaration starts at `template`
                            int angle = 0;
                            size_t m = k;
                            while (m-- > 0) {
                                if (out[m].kind == TGt) ++angle;
                                else if (out[m].kind == TLt && --angle == 0) break;
                            }
                            if (m > 0 && m < k && out[m - 1].kind == TIdent && out[m - 1].text == "template") decl_start = m - 1;
                        }
                        break;
                    }
                }
                if (is_class && class_depth == 0) hoist_at = decl_start;
                if (is_class) ++class_depth;
                brace_is_class.push_back(is_class);
            } else if (t.kind == TRBrace && !brace_is_class.empty()) {
                if (brace_is_class.back()) --class_depth;
                brace_is_class.pop_back();
            }
            if (t.kind == TIdent && t.text == "template" && i + 1 < tokens.size() && tokens[i + 1].kind == TLt) {
                // the parameter list
                size_t j = i + 1;
                int angle = 0;
                for (; j < tokens.size(); ++j) {
                    if (tokens[j].kind == TLt) ++angle;
                    else if (tokens[j].kind == TGt && --angle == 0) break;
                }
                if (j + 4 < tokens.size() && tokens[j + 1].kind == TIdent && tokens[j + 1].text == "using" &&
                    tokens[j + 2].kind == TIdent && tokens[j + 3].kind == TAssign) {
                    size_t e = j + 4;
                    while (e < tokens.size() && tokens[e].kind != TSemi && tokens[e].kind != TEnd) ++e;
                    const std::string name = tokens[j + 2].text;
                    const size_t gen_from = out.size();
                    for (size_t k = i; k <= j; ++k) out.push_back(tokens[k]);
                    Token st = make(tokens[j + 1], TStruct, "struct");
                    out.push_back(st);
                    out.push_back(make(tokens[j + 2], TIdent, name + "__alias"));
                    out.push_back(make(tokens[j + 2], TLBrace, "{"));
                    out.push_back(make(tokens[j + 2], TTypedef, "typedef"));
                    // the aliased type, itself with earlier aliases expanded
                    std::vector<Token> body(tokens.begin() + static_cast<std::ptrdiff_t>(j + 4),
                                            tokens.begin() + static_cast<std::ptrdiff_t>(e));
                    std::vector<Token> fixed;
                    expand_alias_uses(body, names, &fixed);
                    for (const Token& b : fixed) out.push_back(b);
                    out.push_back(make(tokens[j + 2], TIdent, "type"));
                    out.push_back(make(tokens[j + 2], TSemi, ";"));
                    out.push_back(make(tokens[j + 2], TRBrace, "}"));
                    out.push_back(make(tokens[j + 2], TSemi, ";"));
                    names.insert(name);
                    if (class_depth > 0 && hoist_at <= gen_from) {
                        // In a class: the made class template goes before the outermost class.
                        std::vector<Token> made(out.begin() + static_cast<std::ptrdiff_t>(gen_from), out.end());
                        out.resize(gen_from);
                        out.insert(out.begin() + static_cast<std::ptrdiff_t>(hoist_at), made.begin(), made.end());
                        hoist_at += made.size();
                    }
                    i = e;  // the ';'
                    continue;
                }
            }
            out.push_back(t);
        }
        std::vector<Token> fixed;
        expand_alias_uses(out, names, &fixed);
        tokens = std::move(fixed);
    }
    // X<args> for an alias template X: X__alias<args>::type.
    static void expand_alias_uses(const std::vector<Token>& in, const std::set<std::string>& names, std::vector<Token>* out) {
        for (size_t i = 0; i < in.size(); ++i) {
            const Token& t = in[i];
            if (t.kind == TIdent && names.count(t.text) > 0 && i + 1 < in.size() && in[i + 1].kind == TLt &&
                !(i > 0 && (in[i - 1].kind == TStruct))) {
                size_t j = i + 1;
                int angle = 0;
                int paren = 0;
                for (; j < in.size(); ++j) {
                    if (in[j].kind == TLParen) ++paren;
                    else if (in[j].kind == TRParen) --paren;
                    else if (paren == 0 && in[j].kind == TLt) ++angle;
                    else if (paren == 0 && in[j].kind == TGt && --angle == 0) break;
                }
                if (j >= in.size()) {
                    out->push_back(t);
                    continue;
                }
                Token n = t;
                n.text = t.text + "__alias";
                out->push_back(n);
                std::vector<Token> inner(in.begin() + static_cast<std::ptrdiff_t>(i + 1),
                                         in.begin() + static_cast<std::ptrdiff_t>(j + 1));
                expand_alias_uses(inner, names, out);
                Token cc = in[j];
                cc.kind = TColonColon;
                cc.text = "::";
                out->push_back(cc);
                Token ty = in[j];
                ty.kind = TIdent;
                ty.text = "type";
                out->push_back(ty);
                i = j;
                continue;
            }
            out->push_back(t);
        }
    }
    void collapse_operators() {
        std::vector<Token> out;
        out.reserve(tokens.size());
        for (size_t i = 0; i < tokens.size(); ++i) {
            const Token& t = tokens[i];
            if (t.kind != TIdent || t.text != "operator" || i + 1 >= tokens.size()) {
                out.push_back(t);
                continue;
            }
            const Token& n = tokens[i + 1];
            std::string name;
            size_t used = 1;
            switch (n.kind) {
            case TPlus: name = "+"; break;
            case TMinus: name = "-"; break;
            case TStar: name = "*"; break;
            case TSlash: name = "/"; break;
            case TPercent: name = "%"; break;
            case TAmp: name = "&"; break;
            case TPipe: name = "|"; break;
            case TCaret: name = "^"; break;
            case TTilde: name = "~"; break;
            case TNot: name = "!"; break;
            case TAssign: name = "="; break;
            case TLt: name = "<"; break;
            case TLe: name = "<="; break;
            case TGe: name = ">="; break;
            case TEq: name = "=="; break;
            case TNe: name = "!="; break;
            case TPlusPlus: name = "++"; break;
            case TMinusMinus: name = "--"; break;
            case TPlusEq: name = "+="; break;
            case TMinusEq: name = "-="; break;
            case TStarEq: name = "*="; break;
            case TSlashEq: name = "/="; break;
            case TPercentEq: name = "%="; break;
            case TAndEq: name = "&="; break;
            case TOrEq: name = "|="; break;
            case TXorEq: name = "^="; break;
            case TShl: name = "<<"; break;
            case TShlEq: name = "<<="; break;
            case TAndAnd: name = "&&"; break;
            case TOrOr: name = "||"; break;
            case TArrow: name = "->"; break;
            case TComma: name = ","; break;
            case TGt:
                name = ">";
                if (i + 2 < tokens.size() && tokens[i + 2].adj && tokens[i + 2].kind == TGt) {
                    name = ">>";
                    used = 2;
                } else if (i + 2 < tokens.size() && tokens[i + 2].adj && tokens[i + 2].kind == TGe) {
                    name = ">>=";
                    used = 2;
                }
                break;
            case TLParen:
                if (i + 2 < tokens.size() && tokens[i + 2].kind == TRParen) {
                    name = "()";
                    used = 2;
                }
                break;
            case TLBrack:
                if (i + 2 < tokens.size() && tokens[i + 2].kind == TRBrack) {
                    name = "[]";
                    used = 2;
                }
                break;
            default: break;
            }
            if (!name.empty()) {
                Token op = t;
                op.text = "operator" + name;
                out.push_back(op);
                i += used;
                continue;
            }
            if (n.kind == TIdent && (n.text == "new" || n.text == "delete")) {
                // `operator new`, `operator delete[]` (Round 42): one name, as the other operators are, so a program can
                // declare and define the global allocation functions ([replacement.functions], [new.delete]). Before,
                // the two words stayed apart and such a definition stopped with "expected ';'".
                Token op = t;
                op.text = "operator " + n.text;
                size_t used_words = 1;
                if (i + 3 < tokens.size() && tokens[i + 2].kind == TLBrack && tokens[i + 3].kind == TRBrack) {
                    op.text += "[]";
                    used_words = 3;
                }
                out.push_back(op);
                i += used_words;
                continue;
            }
            // A conversion function: the type runs up to the '('.
            size_t j = i + 1;
            std::string key;
            while (j < tokens.size() && tokens[j].kind != TLParen && tokens[j].kind != TEnd) {
                key += std::to_string(static_cast<int>(tokens[j].kind)) + tokens[j].text + ",";
                ++j;
            }
            if (j >= tokens.size() || tokens[j].kind != TLParen || j == i + 1 ||
                (!out.empty() && out.back().kind == TColonColon)) {
                out.push_back(t);
                continue;
            }
            for (size_t k = i + 1; k < j; ++k) out.push_back(tokens[k]);
            Token op = t;
            op.text = "operator conv:" + key;
            out.push_back(op);
            i = j - 1;
        }
        tokens = std::move(out);
    }

    void lower_cxx_spellings() {
        const auto is_word = [this](size_t i, const char* w) {
            return i < tokens.size() && tokens[i].kind == TIdent && tokens[i].text == w;
        };
        std::set<std::string> scoped;
        // The enumerators of each scoped enumeration (of every one of that name): State::IkKey, with a class State and
        // an `enum class State` elsewhere, is not an enumerator and stays three tokens (Round 29).
        std::map<std::string, std::set<std::string>> scoped_names;
        for (size_t i = 0; i + 2 < tokens.size(); ++i)
            if (tokens[i].kind == TEnum && (tokens[i + 1].kind == TStruct) && tokens[i + 2].kind == TIdent) {
                scoped.insert(tokens[i + 2].text);
                std::set<std::string>& names = scoped_names[tokens[i + 2].text];
                size_t j = i + 3;
                while (j < tokens.size() && tokens[j].kind != TLBrace && tokens[j].kind != TSemi && tokens[j].kind != TEnd) ++j;
                if (j >= tokens.size() || tokens[j].kind != TLBrace) continue;
                bool want = true;
                int depth = 0;
                for (++j; j < tokens.size() && tokens[j].kind != TEnd; ++j) {
                    const Tok k = tokens[j].kind;
                    if (k == TRBrace && depth == 0) break;
                    if (k == TLParen || k == TLBrace) ++depth;
                    else if (k == TRParen || k == TRBrace) --depth;
                    else if (k == TComma && depth == 0) want = true;
                    else if (want && k == TIdent) {
                        names.insert(tokens[j].text);
                        want = false;
                    } else {
                        want = false;
                    }
                }
            }
        const auto is_enumerator = [&](const std::string& en, const std::string& name) {
            const auto it = scoped_names.find(en);
            return it == scoped_names.end() || it->second.count(name) > 0;
        };
        // using B = Outer::BarStyle; (or typedef Outer::BarStyle B;) for a scoped enumeration: B::Segmented is then read
        // as BarStyle::Segmented ([dcl.typedef] 2, [enum.udecl]). Own simplification: the alias holds for the rest of
        // the file, whatever block it was declared in.
        // Each alias declaration by position: the latest one before a use counts (another `using S = ...;` for a type
        // that is not a scoped enumeration ends the earlier one).
        std::map<std::string, std::vector<std::pair<size_t, std::string>>> scoped_alias;
        for (size_t i = 0; i + 3 < tokens.size(); ++i) {
            if (is_word(i, "using") && tokens[i + 1].kind == TIdent && tokens[i + 2].kind == TAssign) {
                size_t j = i + 3;
                while (j + 2 < tokens.size() && tokens[j].kind == TIdent && tokens[j + 1].kind == TColonColon) j += 2;
                const bool to_enum = j + 1 < tokens.size() && tokens[j].kind == TIdent && scoped.count(tokens[j].text) > 0 &&
                                     tokens[j + 1].kind == TSemi;
                if (scoped.count(tokens[i + 1].text) == 0)
                    scoped_alias[tokens[i + 1].text].push_back({i, to_enum ? tokens[j].text : std::string()});
            } else if (tokens[i].kind == TTypedef) {
                size_t j = i + 1;
                while (j + 2 < tokens.size() && tokens[j].kind == TIdent && tokens[j + 1].kind == TColonColon) j += 2;
                if (j + 2 < tokens.size() && tokens[j].kind == TIdent && scoped.count(tokens[j].text) > 0 &&
                    tokens[j + 1].kind == TIdent && tokens[j + 2].kind == TSemi && scoped.count(tokens[j + 1].text) == 0)
                    scoped_alias[tokens[j + 1].text].push_back({i, tokens[j].text});
            }
        }
        const auto alias_at = [&scoped_alias](const std::string& name, size_t pos) {
            const auto it = scoped_alias.find(name);
            std::string found;
            if (it != scoped_alias.end())
                for (const auto& decl : it->second)
                    if (decl.first < pos) found = decl.second;
            return found;
        };
        std::vector<Token> out;
        out.reserve(tokens.size());
        std::string in_scoped;  // the scoped enum whose braces are open
        std::set<std::string> scoped_seen;  // its enumerators read so far
        int enum_depth = 0;
        bool want_name = false;
        // The closing parentheses of rewritten casts still to be written, by the index of the token after which each
        // goes (innermost last): static_cast<T>(x)->m is ((T)(x))->m, not (T)((x)->m).
        std::vector<size_t> cast_closers;
        std::string pending_enum_owner;  // C of `C::E::X`, for the token E::X that follows
        Token closer;
        closer.kind = TRParen;
        closer.text = ")";
        for (size_t i = 0; i < tokens.size(); ++i) {
            while (!cast_closers.empty() && cast_closers.back() < i) {
                closer.line = tokens[i].line;
                out.push_back(closer);
                cast_closers.pop_back();
            }
            const Token& t = tokens[i];
            if (t.kind == TIdent && t.text == "thread_local") {
                // thread_local ([dcl.stc] 4): at block scope it implies static; here it is a `static` that says so.
                if (!out.empty() && out.back().kind == TStatic) {
                    out.back().tls = true;
                } else {
                    Token st = t;
                    st.kind = TStatic;
                    st.text = "static";
                    st.tls = true;
                    out.push_back(st);
                }
                continue;
            }
            if (t.kind == TStatic && !out.empty() && out.back().kind == TStatic && out.back().tls) continue;  // thread_local static
            if (t.kind == TIdent && t.text == "constexpr") {
                Token c = t;
                c.kind = TConst;
                c.text = "const";
                // A constexpr function is an inline function ([dcl.constexpr] 1): an internal symbol in each file, as
                // for `inline` (Round 36: StringId.hpp's `constexpr StringId operator""_sid` in two objects was
                // "duplicate symbol"). A constexpr variable is const, so internal already.
                c.inl = true;
                out.push_back(c);
                continue;
            }
            // `override` and `final` are identifiers with a special meaning only where a virt-specifier or a
            // class-virt-specifier stands ([lex.name] 2, [class.mem], [class.pre]): after a function declarator (its `)`,
            // a cv or ref qualifier, or another virt-specifier) or after the name of a class in its head, and before
            // `{`, `;`, `=`, `:`, `try` or another virt-specifier. Anywhere else they are plain names (Inflate.hpp's
            // `bool ok = true, final = false;`); Round 31 and before dropped the word everywhere.
            if (t.kind == TIdent && (t.text == "override" || t.text == "final")) {
                const Tok nk = i + 1 < tokens.size() ? tokens[i + 1].kind : TEnd;
                // Before `=` only as `= 0`, `= default` or `= delete` (Round 37: NetworkManager.cpp's
                // `if (m_kicked) final = true;` lost its variable after the `)`).
                const bool assign_ok =
                    nk == TAssign && i + 2 < tokens.size() &&
                    ((tokens[i + 2].kind == TNumber && tokens[i + 2].number == 0) || tokens[i + 2].kind == TDefault ||
                     (tokens[i + 2].kind == TIdent && tokens[i + 2].text == "delete"));
                const bool next_ok = nk == TLBrace || nk == TSemi || assign_ok || nk == TColon ||
                                     (nk == TIdent && (tokens[i + 1].text == "override" || tokens[i + 1].text == "final" ||
                                                       tokens[i + 1].text == "try" || tokens[i + 1].text == "noexcept"));
                bool prev_ok = false;
                if (!out.empty()) {
                    const Token& pv = out.back();
                    prev_ok = pv.kind == TRParen || pv.kind == TConst || pv.kind == TAmp || pv.kind == TAndAnd ||
                              (pv.kind == TIdent && (pv.text == "noexcept" || pv.text == "override" || pv.text == "final"));
                    // class-head: struct/class/union Name final, also with namespace names or template arguments.
                    if (!prev_ok && t.text == "final" && (pv.kind == TIdent || pv.kind == TGt) && (nk == TLBrace || nk == TColon)) {
                        size_t k = out.size();
                        int angle = 0;
                        while (k > 0) {
                            const Token& q = out[k - 1];
                            if (q.kind == TGt) ++angle;
                            else if (q.kind == TLt) --angle;
                            else if (angle == 0 && (q.kind == TStruct || q.kind == TUnion ||
                                                    (q.kind == TIdent && q.text == "class"))) {
                                prev_ok = true;
                                break;
                            } else if (angle == 0 && q.kind != TIdent && q.kind != TColonColon) break;
                            --k;
                        }
                    }
                }
                if (next_ok && prev_ok) continue;
                out.push_back(t);
                continue;
            }
            if (t.kind == TIdent && (t.text == "inline" || t.text == "explicit" || t.text == "mutable" ||
                                      t.text == "consteval" || t.text == "constinit" ||
                                      t.text == "volatile")) {
                if (t.text == "inline" && i + 1 < tokens.size()) tokens[i + 1].inl = true;
                if (t.text == "explicit" && i + 2 < tokens.size() && tokens[i + 1].kind == TIdent &&
                    tokens[i + 2].kind == TLParen)
                    tokens[i + 1].expl = true;  // `explicit C(int)`: the constructor is marked (Round 35)
                if (t.text == "explicit")
                    // `explicit operator bool()`: the conversion function is marked, so an implicit conversion (an
                    // overload's argument, is_convertible) does not use it ([class.conv.fct] 2; Round 34: shared_ptr's
                    // explicit operator bool made `be = make_shared<Q>()` pick operator=(int)).
                    for (size_t k = i + 1; k < tokens.size() && k < i + 8 && tokens[k].kind != TLParen; ++k)
                        if (tokens[k].kind == TIdent && tokens[k].text.compare(0, 14, "operator conv:") == 0) {
                            tokens[k].text = "operator conv:explicit:" + tokens[k].text.substr(14);
                            break;
                        }
                continue;
            }
            // new (std::nothrow) T ([new.delete.single], [expr.new] 20): the tag is dropped and the `new` token is marked
            // (ity 7); parse_new then calls the non-throwing `operator new(size_t, const nothrow_t&)` (the class's own, or
            // the global one) and runs no constructor when it returns null (Round 43; before, it was a plain new that
            // called the throwing function and constructed at whatever came back).
            if (t.kind == TIdent && t.text == "new" && i + 3 < tokens.size() && tokens[i + 1].kind == TLParen) {
                size_t k = i + 2;
                if (k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k].text == "std" && tokens[k + 1].kind == TColonColon)
                    k += 2;
                if (k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k].text == "nothrow" && tokens[k + 1].kind == TRParen) {
                    out.push_back(t);
                    out.back().ity = 7;
                    i = k + 1;
                    continue;
                }
            }
            // Microsoft keywords that change nothing on x64: the calling-convention words (x64 has one convention; the
            // compiler accepts and ignores them, per Microsoft's x64 calling convention documentation), the pointer-size
            // words, and __forceinline / __inline (read as inline).
            if (t.kind == TIdent && t.text == "__attribute__" && i + 1 < tokens.size() && tokens[i + 1].kind == TLParen) {
                // __attribute__((always_inline)) and the other GNU attributes (the plain survey: DecimalToDouble.hpp's
                // OKAY_DECIMAL_INLINE off Windows; Round 39): the words and their parentheses are passed over. None of
                // them changes what the program does here (always_inline is a request about inlining only).
                size_t k = i + 1;
                int depth = 0;
                for (; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
                    if (tokens[k].kind == TLParen) ++depth;
                    else if (tokens[k].kind == TRParen && --depth == 0) break;
                }
                // `inline __attribute__((...)) bool f()`: the word inline marked this token; the next one keeps it.
                if (k + 1 < tokens.size() && (t.inl || (!out.empty() && out.back().kind == TIdent && out.back().text == "inline")))
                    tokens[k + 1].inl = true;
                i = k;
                continue;
            }
            if (t.kind == TIdent && (t.text == "__forceinline" || t.text == "__inline")) {
                if (i + 1 < tokens.size()) tokens[i + 1].inl = true;
                continue;
            }
            if (t.kind == TIdent && (t.text == "__cdecl" || t.text == "__stdcall" || t.text == "__fastcall" ||
                                      t.text == "__thiscall" || t.text == "__ptr64" || t.text == "__ptr32" ||
                                      t.text == "__unaligned" || t.text == "__restrict" || t.text == "__w64"))
                continue;
            if (t.kind == TConst && !out.empty() && out.back().kind == TStar) continue;  // int *const p
            if (t.kind == TIdent && t.text == "nullptr") {
                Token z = t;
                z.kind = TNumber;
                z.number = 0;
                out.push_back(z);
                continue;
            }
            if (is_word(i, "noexcept")) {
                if (i + 1 < tokens.size() && tokens[i + 1].kind == TLParen) {
                    int depth = 0;
                    ++i;
                    do {
                        if (tokens[i].kind == TLParen) ++depth;
                        else if (tokens[i].kind == TRParen) --depth;
                        ++i;
                    } while (i < tokens.size() && depth > 0);
                    --i;
                }
                continue;
            }
            if (t.kind == TLBrack && i + 1 < tokens.size() && tokens[i + 1].kind == TLBrack) {
                size_t j = i + 2;
                while (j + 1 < tokens.size() && !(tokens[j].kind == TRBrack && tokens[j + 1].kind == TRBrack)) ++j;
                if (j + 1 < tokens.size()) {
                    i = j + 1;
                    continue;
                }
            }
            if (is_word(i, "static_assert") && i + 1 < tokens.size() && tokens[i + 1].kind == TLParen) {
                int depth = 0;
                ++i;
                do {
                    if (tokens[i].kind == TLParen) ++depth;
                    else if (tokens[i].kind == TRParen) --depth;
                    ++i;
                } while (i < tokens.size() && depth > 0);
                if (i < tokens.size() && tokens[i].kind == TSemi) ++i;
                --i;
                continue;
            }
            if (is_word(i, "using") && i + 1 < tokens.size()) {
                if (tokens[i + 1].kind == TNamespace) {
                    // using namespace a::b; : the functions of that namespace can be called by their bare names
                    // (names of types and variables are in one table already). The directive is remembered for
                    // the whole file, not only for the block it is written in.
                    std::string ns;
                    size_t j = i + 2;
                    for (; j < tokens.size() && tokens[j].kind != TSemi && tokens[j].kind != TEnd; ++j) {
                        if (tokens[j].kind == TIdent) ns += tokens[j].text;
                        else if (tokens[j].kind == TColonColon) ns += "::";
                    }
                    if (!ns.empty()) {
                        using_lines.resize(using_namespaces.size(), {0, INT32_MAX});
                        using_namespaces.push_back(ns);
                        using_lines.push_back(directive_lines(i));
                    }
                    i = j;
                    continue;
                }
                {
                    // using Base::Base; using ns::Base::Base; using Base<T>::Base; : a using-declaration that names the
                    // constructors of a base inherits them ([namespace.udecl] 3, [class.inhctor.init]; okayscript's
                    // `using ScriptError::ScriptError;`, Round 34). It becomes `__inherit_ctors Base ;` for the class.
                    size_t j = i + 1;
                    std::string prev;
                    std::string last;
                    bool ok = true;
                    while (j < tokens.size() && tokens[j].kind != TSemi && tokens[j].kind != TEnd) {
                        if (tokens[j].kind == TIdent) {
                            prev = last;
                            last = tokens[j].text;
                        } else if (tokens[j].kind == TLt) {
                            int angle = 0;  // the template arguments of Base<T>: stepped over
                            for (; j < tokens.size() && tokens[j].kind != TSemi && tokens[j].kind != TEnd; ++j) {
                                if (tokens[j].kind == TLt) ++angle;
                                else if (tokens[j].kind == TGt && --angle == 0) break;
                            }
                            if (j >= tokens.size() || tokens[j].kind != TGt) ok = false;
                        } else if (tokens[j].kind != TColonColon) {
                            ok = false;
                        }
                        if (!ok) break;
                        ++j;
                    }
                    if (ok && j < tokens.size() && tokens[j].kind == TSemi && !last.empty() && last == prev &&
                        tokens[j - 2].kind == TColonColon) {
                        Token mark = t;
                        mark.kind = TIdent;
                        mark.text = "__inherit_ctors";
                        out.push_back(mark);
                        Token base_name = tokens[j - 1];
                        out.push_back(base_name);
                        out.push_back(tokens[j]);
                        i = j;
                        continue;
                    }
                }
                if (tokens[i + 1].kind == TIdent && i + 3 < tokens.size() && tokens[i + 2].kind == TColonColon) {
                    // using a::b::name; ([namespace.udecl]): read as a directive for the namespace a::b, which is a
                    // little wider than the declaration (every function of it can be called by its bare name).
                    std::string ns;
                    size_t j = i + 1;
                    std::string last;
                    for (; j < tokens.size() && tokens[j].kind != TSemi && tokens[j].kind != TEnd; ++j) {
                        if (tokens[j].kind == TIdent) {
                            if (!last.empty()) ns += (ns.empty() ? "" : "::") + last;
                            last = tokens[j].text;
                        }
                    }
                    if (!ns.empty()) using_namespaces.push_back(ns);
                    i = j;
                    continue;
                }
                if (tokens[i + 1].kind == TIdent && i + 2 < tokens.size() && tokens[i + 2].kind == TAssign) {
                    size_t j = i + 3;
                    while (j < tokens.size() && tokens[j].kind != TSemi && tokens[j].kind != TEnd) ++j;
                    Token td = t;
                    td.kind = TTypedef;
                    td.text = "typedef";
                    out.push_back(td);
                    // The name goes where the declarator would have it ([dcl.typedef], [dcl.name]): after the stars of
                    // `R (*)(A)` (a function pointer), before the first '[' of `T[N]`, else at the end.
                    size_t name_at = j;
                    int angle = 0;
                    for (size_t k = i + 3; k < j; ++k) {
                        if (tokens[k].kind == TLt) ++angle;
                        else if (tokens[k].kind == TGt && angle > 0) --angle;
                        if (angle > 0) continue;
                        if (tokens[k].kind == TLParen && k + 1 < j && tokens[k + 1].kind == TStar) {
                            name_at = k + 1;
                            while (name_at < j && tokens[name_at].kind == TStar) ++name_at;
                            break;
                        }
                        if (tokens[k].kind == TLBrack) {
                            name_at = k;
                            break;
                        }
                    }
                    for (size_t k = i + 3; k < j; ++k) {
                        if (k == name_at) out.push_back(tokens[i + 1]);
                        out.push_back(tokens[k]);
                    }
                    if (name_at == j) out.push_back(tokens[i + 1]);
                    i = j - 1;
                    continue;
                }
            }
            if (t.kind == TEnum) {
                out.push_back(t);
                size_t j = i + 1;
                const bool is_scoped = j < tokens.size() && tokens[j].kind == TStruct;
                if (is_scoped) ++j;
                if (j < tokens.size() && tokens[j].kind == TIdent) {
                    out.push_back(tokens[j]);
                    if (is_scoped) in_scoped = tokens[j].text;
                    ++j;
                }
                if (j < tokens.size() && tokens[j].kind == TColon) {  // : underlying type
                    ++j;
                    while (j < tokens.size() && tokens[j].kind != TLBrace && tokens[j].kind != TSemi && tokens[j].kind != TEnd) ++j;
                }
                if (j < tokens.size() && tokens[j].kind == TLBrace) {
                    out.push_back(tokens[j]);
                    enum_depth = is_scoped ? 1 : 0;
                    want_name = is_scoped;
                    ++j;
                } else {
                    in_scoped.clear();
                }
                i = j - 1;
                continue;
            }
            if (enum_depth > 0) {
                if (t.kind == TRBrace) {
                    enum_depth = 0;
                    in_scoped.clear();
                    scoped_seen.clear();
                } else if (t.kind == TComma) {
                    want_name = true;
                } else if (want_name && t.kind == TIdent) {
                    Token n = t;
                    n.text = in_scoped + "::" + t.text;
                    out.push_back(n);
                    scoped_seen.insert(t.text);
                    want_name = false;
                    continue;
                } else {
                    want_name = false;
                    // World = Pause | Bag: an enumerator named in a later one's value is in scope there ([enum.enum] 12).
                    if (t.kind == TIdent && scoped_seen.count(t.text) > 0 &&
                        !(i > 0 && (tokens[i - 1].kind == TColonColon || tokens[i - 1].kind == TDot ||
                                    tokens[i - 1].kind == TArrow))) {
                        Token n = t;
                        n.text = in_scoped + "::" + t.text;
                        out.push_back(n);
                        continue;
                    }
                }
            }
            if (t.kind == TIdent && scoped.count(t.text) == 0 && i + 4 < tokens.size() && tokens[i + 1].kind == TColonColon &&
                tokens[i + 2].kind == TIdent && scoped.count(tokens[i + 2].text) > 0 && tokens[i + 3].kind == TColonColon &&
                tokens[i + 4].kind == TIdent && is_enumerator(tokens[i + 2].text, tokens[i + 4].text)) {
                // Input::PadFamily::Xbox: a scoped enumerator named through the class (or namespace) that declares the
                // enumeration. Enumerators are kept in one table here, so the outer qualifier is dropped; the joined
                // token keeps it (Token::enum_owner).
                pending_enum_owner = t.text;
                ++i;
                continue;
            }
            if (t.kind == TIdent && i + 4 < tokens.size() && tokens[i + 1].kind == TColonColon &&
                tokens[i + 2].kind == TIdent && scoped_alias.count(tokens[i + 2].text) > 0 && tokens[i + 3].kind == TColonColon &&
                tokens[i + 4].kind == TIdent && !alias_at(tokens[i + 2].text, i).empty() &&
                is_enumerator(alias_at(tokens[i + 2].text, i), tokens[i + 4].text)) {
                // Builder::K::Float with `using K = ParamDef::Kind;` in Builder (GuidedArchitecture.cpp:514; Round 34,
                // [class.qual], [dcl.typedef] 2): the enumerator of the enumeration the class's alias names. Before,
                // "expected '('".
                Token n = tokens[i + 2];
                n.text = alias_at(tokens[i + 2].text, i) + "::" + tokens[i + 4].text;
                out.push_back(n);
                i += 4;
                continue;
            }
            if (t.kind == TIdent && scoped_alias.count(t.text) > 0 && i + 2 < tokens.size() &&
                tokens[i + 1].kind == TColonColon && tokens[i + 2].kind == TIdent &&
                (i == 0 || tokens[i - 1].kind != TColonColon) && !alias_at(t.text, i).empty()) {
                Token n = t;
                n.text = alias_at(t.text, i) + "::" + tokens[i + 2].text;
                out.push_back(n);
                i += 2;
                continue;
            }
            if (t.kind == TIdent && scoped.count(t.text) > 0 && i + 2 < tokens.size() && tokens[i + 1].kind == TColonColon &&
                tokens[i + 2].kind == TIdent && is_enumerator(t.text, tokens[i + 2].text)) {
                Token n = t;
                n.text = t.text + "::" + tokens[i + 2].text;
                n.enum_owner = pending_enum_owner;
                pending_enum_owner.clear();
                out.push_back(n);
                i += 2;
                continue;
            }
            if (t.kind == TIdent && (t.text == "static_cast" || t.text == "reinterpret_cast" || t.text == "const_cast") &&
                i + 1 < tokens.size() && tokens[i + 1].kind == TLt) {
                int angle = 0;
                size_t j = i + 1;
                for (; j < tokens.size() && tokens[j].kind != TEnd; ++j) {
                    if (tokens[j].kind == TLt) ++angle;
                    else if (tokens[j].kind == TGt && --angle == 0) break;
                }
                if (j + 1 < tokens.size() && tokens[j].kind == TGt && tokens[j + 1].kind == TLParen) {
                    {
                        // The whole cast in parentheses (Round 29): find the ')' that closes the operand.
                        int depth = 0;
                        size_t m = j + 1;
                        for (; m < tokens.size() && tokens[m].kind != TEnd; ++m) {
                            if (tokens[m].kind == TLParen) ++depth;
                            else if (tokens[m].kind == TRParen && --depth == 0) break;
                        }
                        Token wrap = tokens[i + 1];
                        wrap.kind = TLParen;
                        wrap.text = "(";
                        out.push_back(wrap);
                        cast_closers.push_back(m);
                    }
                    Token open = tokens[i + 1];
                    open.kind = TLParen;
                    // reinterpret_cast keeps the address as it is (no base adjustment, [expr.reinterpret.cast] 7).
                    open.text = t.text == "reinterpret_cast" ? "(reinterpret" : "(";
                    Token close = tokens[j];
                    close.kind = TRParen;
                    close.text = ")";
                    out.push_back(open);
                    for (size_t k = i + 2; k < j; ++k) {
                        // volatile is dropped here too; `T *const` inside the cast loses its const as above.
                        if (tokens[k].kind == TIdent && tokens[k].text == "volatile") continue;
                        // A calling convention in a function pointer type (`R (__stdcall *)(A)`; Round 37) is dropped
                        // as it is everywhere else (one convention on x64).
                        if (tokens[k].kind == TIdent && (tokens[k].text == "__stdcall" || tokens[k].text == "__cdecl" ||
                                                         tokens[k].text == "__fastcall" || tokens[k].text == "__thiscall"))
                            continue;
                        if (tokens[k].kind == TConst && !out.empty() && out.back().kind == TStar) continue;
                        out.push_back(tokens[k]);
                    }
                    out.push_back(close);
                    i = j;
                    continue;
                }
            }
            out.push_back(t);
        }
        for (; !cast_closers.empty(); cast_closers.pop_back()) out.push_back(closer);
        tokens = std::move(out);
    }

    // A name written with its namespaces in front (geo::unit::kScale, std::uint8_t) is read as the
    // bare name: types, variables and enumerators of a namespace share one table. A call keeps its
    // qualification, because functions are registered with it (and decorated with it).
    // namespace fs = std::filesystem; ([namespace.alias]): the declaration is removed and each later `fs::` is
    // replaced by the namespace it names. Own simplification: the alias holds from its declaration to the end of the
    // file, also when it was declared inside a block.
    void expand_namespace_aliases() {
        std::map<std::string, std::vector<Token>> aliases;
        std::vector<Token> out;
        out.reserve(tokens.size());
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].kind == TNamespace && i + 3 < tokens.size() && tokens[i + 1].kind == TIdent &&
                tokens[i + 2].kind == TAssign) {
                size_t j = i + 3;
                std::vector<Token> target;
                if (j < tokens.size() && tokens[j].kind == TColonColon) ++j;  // namespace x = ::a::b;
                while (j < tokens.size() && (tokens[j].kind == TIdent || tokens[j].kind == TColonColon)) {
                    // an alias of an alias is expanded in place
                    if (tokens[j].kind == TIdent && aliases.count(tokens[j].text) > 0 && target.empty() &&
                        j + 1 < tokens.size() && tokens[j + 1].kind == TColonColon) {
                        const std::vector<Token>& inner = aliases[tokens[j].text];
                        target.insert(target.end(), inner.begin(), inner.end());
                        j += 2;  // the inner alias's `::` is the last token of its replacement
                        continue;
                    }
                    target.push_back(tokens[j]);
                    ++j;
                }
                if (j < tokens.size() && tokens[j].kind == TSemi && !target.empty() && target.back().kind == TIdent) {
                    Token cc = target.back();
                    cc.kind = TColonColon;
                    cc.text = "::";
                    target.push_back(cc);  // the replacement of `fs::` ends in its own `::`
                    aliases[tokens[i + 1].text] = target;
                    i = j;
                    continue;
                }
            }
            if (tokens[i].kind == TIdent && aliases.count(tokens[i].text) > 0 && i + 1 < tokens.size() &&
                tokens[i + 1].kind == TColonColon && !(i > 0 && (tokens[i - 1].kind == TColonColon ||
                                                                 tokens[i - 1].kind == TDot || tokens[i - 1].kind == TArrow))) {
                bool first = true;
                for (Token t : aliases[tokens[i].text]) {
                    t.line = tokens[i].line;
                    // `inline fs::path f()`: the mark of the word inline stays on the name that replaces the alias, so the
                    // function is still inline (Round 42; before, AccountService.hpp's DefaultConfigDir was an external
                    // symbol in every file, "duplicate symbol ?DefaultConfigDir@account@okay@@...").
                    if (first) t.inl = tokens[i].inl;
                    first = false;
                    out.push_back(t);
                }
                ++i;  // the alias's own `::` is in the replacement
                continue;
            }
            out.push_back(tokens[i]);
        }
        tokens = std::move(out);
        // The using-directives and using-declarations were read before the aliases (lower_cxx_spellings): one that
        // starts with an alias names the alias's namespace (Round 34, AntiCheatIntegrity.hpp's `namespace og =
        // okayofficial;` and `using og::json::Escape;`; before, "unknown function Escape").
        for (std::string& u : using_namespaces) {
            const size_t colons = u.find("::");
            const auto al = aliases.find(u.substr(0, colons));
            if (al == aliases.end()) continue;
            std::string full;
            for (const Token& t : al->second)
                if (t.kind == TIdent) full += (full.empty() ? "" : "::") + t.text;
            u = full + (colons == std::string::npos ? std::string() : u.substr(colons));
        }
    }
    // `int gl_render::GpuTextureCategory() { ... }` at namespace scope: the definition of a function declared in a
    // namespace, named with its qualifiers ([namespace.memdef] 2, [dcl.meaning] 1; Round 34, GLRendererResources.cpp:118,
    // before "expected ';'"). The tokens become `namespace gl_render { int GpuTextureCategory() { ... } }`, so the
    // definition is read inside its namespace as if written there. Only where every open brace is a namespace's (or an
    // extern "C" block's), only when each qualifier is a namespace name, and only for a definition (the ')' is followed by
    // a body). Own simplification: names in the return type are looked up inside the namespace too (a wider lookup).
    void open_qualified_namespace_definitions() {
        std::set<std::string> ns_names_seen;
        for (size_t i = 0; i + 1 < tokens.size(); ++i)
            if (tokens[i].kind == TNamespace && tokens[i + 1].kind == TIdent) ns_names_seen.insert(tokens[i + 1].text);
        if (ns_names_seen.empty()) return;
        std::vector<Token> out;
        out.reserve(tokens.size() + 64);
        std::vector<bool> open_is_ns;  // per open brace: a namespace or extern "C" block
        size_t decl_start_out = 0;     // index in `out` where the current declaration starts
        std::vector<std::pair<size_t, int>> closes;  // (index of the body's '}' in tokens, namespaces to close)
        for (size_t i = 0; i < tokens.size(); ++i) {
            const Token& t = tokens[i];
            bool all_ns = true;
            for (bool b : open_is_ns) all_ns = all_ns && b;
            if (all_ns && t.kind == TIdent && ns_names_seen.count(t.text) > 0 && i + 3 < tokens.size() &&
                tokens[i + 1].kind == TColonColon && i > 0 &&
                (tokens[i - 1].kind == TIdent || tokens[i - 1].kind == TStar || tokens[i - 1].kind == TAmp ||
                 tokens[i - 1].kind == TGt || tokens[i - 1].kind == TInt || tokens[i - 1].kind == TVoid ||
                 tokens[i - 1].kind == TChar || tokens[i - 1].kind == TFloat || tokens[i - 1].kind == TDouble ||
                 tokens[i - 1].kind == TLong || tokens[i - 1].kind == TShort || tokens[i - 1].kind == TUnsigned ||
                 tokens[i - 1].kind == TSigned) &&
                !(tokens[i - 1].kind == TIdent && (tokens[i - 1].text == "return" || tokens[i - 1].text == "new" ||
                                                   tokens[i - 1].text == "using" || tokens[i - 1].text == "typename" ||
                                                   tokens[i - 1].text == "namespace"))) {
                // ns1 :: ns2 :: name (
                std::vector<std::string> quals;
                size_t k = i;
                while (k + 2 < tokens.size() && tokens[k].kind == TIdent && ns_names_seen.count(tokens[k].text) > 0 &&
                       tokens[k + 1].kind == TColonColon && tokens[k + 2].kind == TIdent) {
                    quals.push_back(tokens[k].text);
                    k += 2;
                }
                size_t body = 0;
                if (!quals.empty() && k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TLParen) {
                    // The parameter list, then up to a '{' with no '=', ',' or ';' on the way: a definition.
                    int depth = 0;
                    size_t p = k + 1;
                    for (; p < tokens.size() && tokens[p].kind != TEnd; ++p) {
                        if (tokens[p].kind == TLParen) ++depth;
                        else if (tokens[p].kind == TRParen && --depth == 0) break;
                    }
                    for (++p; p < tokens.size(); ++p) {
                        const Tok pk = tokens[p].kind;
                        if (pk == TLBrace) {
                            body = p;
                            break;
                        }
                        if (pk == TAssign || pk == TComma || pk == TSemi || pk == TEnd || pk == TRBrace || pk == TColon) break;
                    }
                }
                if (body != 0) {
                    size_t end = body;
                    for (int depth = 0; end < tokens.size() && tokens[end].kind != TEnd; ++end) {
                        if (tokens[end].kind == TLBrace) ++depth;
                        else if (tokens[end].kind == TRBrace && --depth == 0) break;
                    }
                    if (end < tokens.size() && tokens[end].kind == TRBrace) {
                        std::vector<Token> opener;
                        for (const std::string& q : quals) {
                            Token ns = t;
                            ns.kind = TNamespace;
                            ns.text = "namespace";
                            ns.nsq = false;
                            ns.qual.clear();
                            Token name = ns;
                            name.kind = TIdent;
                            name.text = q;
                            Token lb = ns;
                            lb.kind = TLBrace;
                            lb.text = "{";
                            opener.push_back(ns);
                            opener.push_back(name);
                            opener.push_back(lb);
                        }
                        out.insert(out.begin() + static_cast<std::ptrdiff_t>(decl_start_out), opener.begin(), opener.end());
                        closes.push_back({end, static_cast<int>(quals.size())});
                        for (size_t q = 0; q < quals.size(); ++q) open_is_ns.push_back(true);
                        i = k - 1;  // the qualifiers are dropped; the name is next
                        continue;
                    }
                }
            }
            out.push_back(t);
            if (t.kind == TLBrace) {
                bool ns = false;
                for (size_t h = i; h > 0;) {
                    --h;
                    const Tok hk = tokens[h].kind;
                    if (hk == TNamespace) {
                        ns = true;
                        break;
                    }
                    if (hk == TString && h > 0 && tokens[h - 1].kind == TIdent && tokens[h - 1].text == "extern" && h + 1 == i) {
                        ns = true;
                        break;
                    }
                    if (hk != TIdent && hk != TColonColon) break;
                }
                open_is_ns.push_back(ns);
            } else if (t.kind == TRBrace) {
                if (!open_is_ns.empty()) open_is_ns.pop_back();
                if (!closes.empty() && closes.back().first == i) {
                    for (int q = 0; q < closes.back().second; ++q) {
                        Token rb = t;
                        rb.kind = TRBrace;
                        rb.text = "}";
                        out.push_back(rb);
                        if (!open_is_ns.empty()) open_is_ns.pop_back();
                    }
                    closes.pop_back();
                }
            }
            bool now_ns = true;
            for (bool b : open_is_ns) now_ns = now_ns && b;
            if (now_ns && (t.kind == TSemi || t.kind == TLBrace || t.kind == TRBrace)) decl_start_out = out.size();
        }
        tokens = std::move(out);
    }
    void strip_namespace_qualifiers() {
        for (size_t i = 0; i + 1 < tokens.size(); ++i) {
            if (tokens[i].kind != TNamespace) continue;
            for (size_t j = i + 1; j < tokens.size() && (tokens[j].kind == TIdent || tokens[j].kind == TColonColon); ++j)
                if (tokens[j].kind == TIdent) namespaces.insert(tokens[j].text);
        }
        if (namespaces.empty()) return;
        std::vector<Token> out;
        out.reserve(tokens.size());
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].kind == TNamespace) {
                while (i < tokens.size() && tokens[i].kind != TLBrace && tokens[i].kind != TEnd) out.push_back(tokens[i++]);
                if (i < tokens.size()) out.push_back(tokens[i]);
                continue;
            }
            // ::okay::Scope: a leading :: names the global namespace ([namespace.qual]); it goes with the names.
            const bool global_qual = i > 0 && tokens[i - 1].kind == TColonColon &&
                                     !(i > 1 && (tokens[i - 2].kind == TIdent || tokens[i - 2].kind == TGt));
            if (tokens[i].kind == TIdent && namespaces.count(tokens[i].text) > 0 && i + 1 < tokens.size() &&
                tokens[i + 1].kind == TColonColon && (!(i > 0 && tokens[i - 1].kind == TColonColon) || global_qual)) {
                size_t k = i;
                while (k + 1 < tokens.size() && tokens[k].kind == TIdent && namespaces.count(tokens[k].text) > 0 &&
                       tokens[k + 1].kind == TColonColon)
                    k += 2;
                bool call = k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TLParen;
                // (ns::f)(args): a parenthesized name that may be called keeps its namespace names too, where the '('
                // before it cannot be a call's (Round 31). parse_unary passes them over when the name is a type
                // (a cast), and otherwise reads the call.
                const size_t open = global_qual ? i - 2 : i - 1;
                if (!call && i > 0 && open < tokens.size() && tokens[open].kind == TLParen && k + 2 < tokens.size() &&
                    tokens[k].kind == TIdent && tokens[k + 1].kind == TRParen && tokens[k + 2].kind == TLParen) {
                    const Tok before = open > 0 ? tokens[open - 1].kind : TEnd;
                    call = !(before == TIdent || before == TRParen || before == TRBrack || before == TGt ||
                             before == TNumber || before == TString || before == TIf || before == TWhile ||
                             before == TFor || before == TSwitch || before == TSizeof);
                }
                if (!call && k < tokens.size() && tokens[k].kind == TIdent) {
                    if (global_qual && !out.empty() && out.back().kind == TColonColon) out.pop_back();
                    if (tokens[i].inl) tokens[k].inl = true;  // `inline std::uint32_t f()`: the mark moves to the type name
                    tokens[k].nsq = true;
                    tokens[k].qual.clear();
                    for (size_t q = i; q < k; q += 2) tokens[k].qual += (tokens[k].qual.empty() ? "" : "::") + tokens[q].text;
                    i = k - 1;  // the leading namespace names and their '::' are dropped
                    continue;
                }
            }
            out.push_back(tokens[i]);
        }
        tokens = std::move(out);
    }
    // The class whose member function body is being compiled, or -1.
    int cur_class = -1;
    int scope_depth = 0;
    std::vector<int> scope_parent{0};
    // Objects with destructors, one list per open block. A block end, return, break and
    // continue run the destructors of the blocks they leave, innermost and latest first.
    struct DObj {
        std::string name;
        int sid = -1;
        int count = 0;  // above 0: an array of that many objects
        // 0 object, 1 try frame (popped), 2 handler (ended), 3 the record of a statement's by-value argument or temporary,
        // ended with __okay_eh_end_arg (Round 46: a range for's begin(C) and end(C) argument copies, see parse_range_for)
        int kind = 0;
        std::string rec{};  // its exception record, given back at the end of its block (Round 45; empty: none known)
        // Round 46: its record is taken off the runtime's list by name, not as the top one: a range for's temporaries
        // and iterators are recorded before the statement's by-value arguments (begin(C) and end(C) taking the range by
        // value), whose records stay on the list until the statement ends.
        bool unlink = false;
    };
    // A global or static object whose destructor runs when the program ends.
    struct GlobalObj {
        std::string name;
        int sid = -1;
        int count = 0;
        std::string guard;  // a static local: destroyed only if this flag is set
    };
    std::vector<Local> init_locals{};
    // While a global's initial data is read: where the addresses it holds are recorded.
    std::vector<std::pair<uint32_t, std::string>>* init_relocs = nullptr;
    int gstr_count = 0;
    Node init_body{};
    bool init_used = false;
    std::vector<GlobalObj> global_objs{};
    // The same three for thread_local objects of class type at namespace scope (Round 35): __okay_tls_init and
    // __okay_tls_fini. TlsListSwap exchanges them with the lists above while such an object is read.
    std::vector<Local> tls_locals{};
    Node tls_body{};
    bool tls_used = false;
    std::vector<GlobalObj> tls_objs{};
    struct TlsListSwap {
        Parser& p;
        bool on;
        TlsListSwap(Parser& parser, bool swap) : p(parser), on(swap) { flip(); }
        ~TlsListSwap() { flip(); }
        void flip() {
            if (!on) return;
            std::swap(p.init_locals, p.tls_locals);
            std::swap(p.init_body, p.tls_body);
            std::swap(p.init_used, p.tls_used);
            std::swap(p.global_objs, p.tls_objs);
        }
    };
    std::vector<GlobalObj> static_objs{};
    std::vector<Node> global_init{};
    std::vector<std::vector<DObj>> dscopes{};
    // The local that `return name;` hands to the caller as the result: its destructor does not run ([class.copy.elision]).
    std::string dtor_skip{};
    size_t fn_dbase = 0;
    std::vector<size_t> brk_dbase{};
    std::vector<size_t> cont_dbase{};
    Type cur_ret{};
    int cur_special = 0;
    bool cur_ret_ref = false;
    bool cur_implicit_copy = false;
    bool cur_implicit_move = false;  // the implicit move constructor or move assignment is being made (Round 37)
    // The function whose body is being read is inline and shared by every file (FuncDecl::is_inline), and its symbol:
    // its static locals are COMDAT objects named from it (Round 36).
    bool cur_fn_inline = false;
    int fn_lambda_seq = 0;  // lambdas written so far in the function being read (StructDef::inline_key; Round 37)
    std::string cur_fn_symbol{};
    int cur_inherit_sid = -1;  // the base whose constructor the implicit constructor being made inherits (Round 34)
    int rv_count = 0;
    // The adjustor thunks the secondary tables name (Round 29): made as functions at the end of the file.
    struct Thunk {
        std::string symbol;
        std::string target;
        int adj = 0;
        int vslot = -1;  // a virtual call thunk (Round 31): the slot, and the table pointer's offset in the object
        int vptr = 0;
    };
    std::vector<Thunk> thunks{};

    // At '(': `(C::*name)` or `(ns::C::*)`, the declarator of a pointer to a member function ([dcl.mptr]; Round 31).
    bool memfn_declarator_ahead() const {
        if (!is(TLParen)) return false;
        size_t k = at + 1;
        if (k < tokens.size() && tokens[k].kind == TColonColon) ++k;
        if (!(k < tokens.size() && tokens[k].kind == TIdent)) return false;
        while (k + 2 < tokens.size() && tokens[k + 1].kind == TColonColon && tokens[k + 2].kind == TIdent) k += 2;
        return k + 2 < tokens.size() && tokens[k + 1].kind == TColonColon && tokens[k + 2].kind == TStar;
    }
    // The type `R (C::*)(P...) [const]`: a function pointer whose first parameter is C* (const C* for a const member),
    // marked as a member function pointer (Type::memfn).
    Type memfn_type(const Type& ret, const Type& cls, const std::vector<Type>& params, bool vararg, bool is_const) {
        FuncType ft;
        ft.ret = ret;
        Type self = cls;
        self.pointers = 1;
        self.is_ref = false;
        self.pconst = is_const;
        ft.params.push_back(self);
        for (const Type& p : params) ft.params.push_back(p);
        ft.vararg = vararg;
        ft.member = true;
        Type t;
        t.base = 1;
        t.pointers = 1;
        t.func_id = static_cast<int>(func_types.size());
        func_types.push_back(ft);
        MemFnType mf;
        mf.cls = cls;
        mf.ret = ret;
        mf.params = params;
        mf.is_const = is_const;
        t.memfn = static_cast<int>(memfn_types().size());
        memfn_types().push_back(mf);
        return t;
    }
    // At '(' of `R (C::*name)(P...) [const]`: reads the declarator; name may be empty.
    bool parse_memfn_declarator(Type ret, std::string* name, Type* out) {
        next();  // '('
        accept(TColonColon);
        while (is(TIdent) && namespaces.count(cur().text) > 0 && at + 2 < tokens.size() &&
               tokens[at + 1].kind == TColonColon && tokens[at + 2].kind == TIdent && !class_name_at(at))
            at += 2;
        Type cls;
        bool imp = false;
        bool exp = false;
        if (!parse_type_core(&cls, &imp, &exp)) return false;
        if (!expect(TColonColon, "'::'") || !expect(TStar, "'*'")) return false;
        while (accept(TConst)) {
        }
        if (cls.base != 3 || cls.pointers != 0 || cls.struct_id < 0) {
            error = "a pointer to member function needs a class";
            return false;
        }
        name->clear();
        if (is(TIdent)) {
            *name = cur().text;
            next();
        }
        if (!expect(TRParen, "')'") || !expect(TLParen, "'('")) return false;
        Declarator fd;
        if (!parse_param_list(&fd)) return false;
        bool is_const = false;
        while (is(TConst) || (is(TIdent) && (cur().text == "noexcept" || cur().text == "volatile"))) {
            if (is(TConst)) is_const = true;
            next();
        }
        if (is(TAmp) || is(TAndAnd)) next();  // a ref-qualifier: not kept
        *out = memfn_type(ret, cls, fd.params, fd.vararg, is_const);
        return true;
    }
    // The value of &C::f for a virtual f (Round 31): a thunk that calls the function in f's slot of the object's table,
    // so the pointer calls the final overrider ([expr.mptr.oper] 6, [class.virtual]), as Microsoft's vcall thunks do.
    // Named as Microsoft names them (??_9 class @@ $B, the table offset as a decorated number, AA); one per file.
    std::string vcall_thunk(int sid, const Method& m) {
        const StructDef& def = structs[static_cast<size_t>(sid)];
        const int off = m.slot * 8;
        std::string num;
        if (off >= 1 && off <= 10) {
            num = std::string(1, static_cast<char>('0' + off - 1));
        } else {
            for (unsigned v = static_cast<unsigned>(off); v != 0; v >>= 4) num.insert(num.begin(), static_cast<char>('A' + (v & 15u)));
            num += "@";
            if (off == 0) num = "A@";
        }
        const std::string sym = "??_9" + def.symname() + "@@$B" + num + "AA";
        for (const Thunk& t : thunks)
            if (t.symbol == sym) return sym;
        Thunk t;
        t.symbol = sym;
        t.vslot = m.slot;
        const int vf = find_field_named(def, "__vptr");
        t.vptr = vf >= 0 ? def.fields[static_cast<size_t>(vf)].offset : 0;
        thunks.push_back(t);
        return sym;
    }

    // A constructor template is a constructor too, before any instance of it is made.
    bool has_ctor_template(int sid) const {
        for (const auto& mt : member_tmpls)
            if (mt.first.first == sid && mt.first.second == mt.second.owner) return true;
        return false;
    }
    // A constructor template of class sid that takes n arguments (one for a conversion, [over.ics.user]): string's
    // template <class It> string(It, It) does not make a string from one value.
    bool has_ctor_template_taking(int sid, size_t n) const {
        for (const auto& all : member_tmpl_all) {
            if (all.first.first != sid) continue;
            for (const MemberTmpl& mt : all.second) {
                if (all.first.second != mt.owner) continue;
                size_t fixed = 0;
                bool pack = false;
                for (const Type& t : mt.td.proto) {
                    if (t.pack) pack = true;
                    else ++fixed;
                }
                if (pack ? n >= fixed : n == fixed) return true;
            }
        }
        return false;
    }
    // Whether a one-argument constructor template of class sid can be deduced from an argument of type a
    // ([temp.deduct.call] 4): a parameter written as a class template instance (`const duration<R2, P2>&`) is deduced
    // only from a class, so a number or a pointer is not converted through it ([over.ics.user]). Round 42: before, every
    // constructor template was taken to accept any argument, so with duration's converting constructor `d / 5` chose
    // the member `operator/(const duration&)`. Own simplification: a class argument is still taken to fit.
    bool ctor_template_may_take(int sid, const Type& a) const {
        const bool class_arg = a.base == 3 && a.pointers == 0 && !a.is_array();
        for (const auto& all : member_tmpl_all) {
            if (all.first.first != sid) continue;
            for (const MemberTmpl& mt : all.second) {
                if (all.first.second != mt.owner) continue;
                const Type* first = nullptr;
                size_t fixed = 0;
                bool pack = false;
                for (const Type& t : mt.td.proto) {
                    if (t.pack) {
                        pack = true;
                        if (first == nullptr) first = &t;
                    } else {
                        if (first == nullptr) first = &t;
                        ++fixed;
                    }
                }
                if (!(pack ? 1 >= fixed : 1 == fixed)) continue;
                if (first == nullptr) return true;
                const bool class_pattern = first->tpat >= 0 && first->pointers == 0 && !first->is_array();
                if (class_pattern && !class_arg) continue;
                return true;
            }
        }
        return false;
    }
    bool class_needs_ctor(const StructDef& d) const {
        for (const Method& m : d.methods)
            if (m.name == "<ctor>") return true;
        if (!structs.empty() && &d >= &structs.front() && &d <= &structs.back() &&
            has_ctor_template(static_cast<int>(&d - &structs.front())))
            return true;
        if (d.poly) return true;  // the constructor stores the table pointer
        if (d.base >= 0 && class_needs_ctor(structs[static_cast<size_t>(d.base)])) return true;
        for (const StructDef::BaseInfo& bi : d.bases)
            if (class_needs_ctor(structs[static_cast<size_t>(bi.sid)])) return true;
        if (!d.sec_tables.empty()) return true;  // the constructor stores the bases' table pointers
        if (!d.vbases.empty()) return true;      // and the virtual base table pointers (Round 40)
        for (size_t i = d.base_fields; i < d.fields.size(); ++i) {
            const Type& t = d.fields[i].type;
            if (d.fields[i].vb >= 0) continue;  // a virtual base's member (Round 40): the base makes it
            if (d.fields[i].init_at >= 0 || d.fields[i].init_zero) return true;
            if (t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 &&
                class_needs_ctor(structs[static_cast<size_t>(t.struct_id)]))
                return true;
        }
        return false;
    }
    // The braced list a class's default member initializers amount to, when the class has no constructor of its own, no
    // destructor, no base and no virtual functions, and every member is a scalar or a pointer: then an object of it can
    // be constant-initialized from that list ([dcl.init.aggr], [class.default.ctor]). False otherwise.
    bool dmi_constant_init(int sid, Node* out) {
        if (sid < 0) return false;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        if (d.poly || d.base >= 0 || !d.vbases.empty() || class_needs_dtor(d)) return false;
        for (const Method& m : d.methods)
            if (m.name == "<ctor>" && (!m.implicit || m.inherit_sid >= 0)) return false;
        *out = Node{};
        out->kind = Node::Block;
        out->text = "init";
        for (const Field& f : d.fields) {
            if (f.type.is_array() || f.type.is_ref || (f.type.base == 3 && f.type.pointers == 0) || f.init_aggr) return false;
            Node v;
            if (f.init_at >= 0) {
                const size_t saved = at;
                at = static_cast<size_t>(f.init_at);
                const bool ok = parse_expr(1, &v);
                at = saved;
                if (!ok) return false;
            } else {
                v.kind = Node::IntLit;
                v.type.base = 1;
            }
            if (f.type.memptr >= 0) class_ptr_convert(&v, f.type);  // a null member pointer is -1 (Round 31)
            out->kids.push_back(std::move(v));
        }
        return true;
    }
    bool class_needs_dtor(const StructDef& d) const {
        for (const Method& m : d.methods)
            if (m.name == "<dtor>") return true;
        if (d.base >= 0 && class_needs_dtor(structs[static_cast<size_t>(d.base)])) return true;
        for (const StructDef::BaseInfo& bi : d.bases)
            if (class_needs_dtor(structs[static_cast<size_t>(bi.sid)])) return true;
        for (int w : d.vbases)
            if (class_needs_dtor(structs[static_cast<size_t>(w)])) return true;
        for (size_t i = d.base_fields; i < d.fields.size(); ++i) {
            const Type& t = d.fields[i].type;
            if (d.fields[i].vb >= 0) continue;
            if (t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 &&
                class_needs_dtor(structs[static_cast<size_t>(t.struct_id)]))
                return true;
        }
        return false;
    }
    bool obj_needs_ctor(const Type& t) const {
        return t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 &&
               class_needs_ctor(structs[static_cast<size_t>(t.struct_id)]);
    }
    bool obj_needs_dtor(const Type& t) const {
        return t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 &&
               class_needs_dtor(structs[static_cast<size_t>(t.struct_id)]);
    }

    // A class with no constructor written by the programmer, none of its own bases, and a braced list of members:
    // an aggregate whose members have default initializers.
    // A class template instance made while a class it holds by value was still being defined (VsValue.hpp's
    // `using Map = std::map<std::string, VsValue>;` inside VsValue makes pair<std::string, VsValue> there, [temp.inst] 2
    // would make it only where a complete type is needed): its members were laid out with that class's size unknown.
    // When the class is complete, such instances are laid out again, and the instances that hold them, before any
    // member body of theirs is read (they wait for the outermost class, see define_class). Round 38: sizeof(pair<
    // std::string, VsValue>) was 32, not 64, and std::map<std::string, VsValue> wrote past its storage.
    void relayout_users(int done) {
        std::vector<int> work{done};
        for (size_t w = 0; w < work.size() && w < 4096; ++w) {
            const int c = work[w];
            for (size_t si = 0; si < structs.size(); ++si) {
                StructDef& sd = structs[si];
                if (static_cast<int>(si) == c || sd.targs.empty() || sd.incomplete || sd.is_union || sd.base >= 0 ||
                    !sd.bases.empty() || !sd.vbases.empty())
                    continue;
                bool holds = false;
                for (const Field& f : sd.fields)
                    if (f.type.base == 3 && f.type.pointers == 0 && !f.type.is_ref && f.type.struct_id == c) holds = true;
                if (!holds) continue;
                int offset = 0;
                int align = 1;
                bool bits = false;
                std::vector<int> offsets;
                for (const Field& f : sd.fields) {
                    if (f.type.bits >= 0) bits = true;
                    const int fa = std::max(1, align_of(f.type));
                    const int fs = std::max(1, size_of(f.type));
                    offset = (offset + fa - 1) & ~(fa - 1);
                    offsets.push_back(offset);
                    offset += fs;
                    align = std::max(align, fa);
                }
                if (bits) continue;
                const int size = (offset + align - 1) & ~(align - 1);
                bool changed = size != sd.size || align != sd.align;
                for (size_t fi = 0; fi < sd.fields.size(); ++fi)
                    if (sd.fields[fi].offset != offsets[fi]) changed = true;
                if (!changed) continue;
                for (size_t fi = 0; fi < sd.fields.size(); ++fi) sd.fields[fi].offset = offsets[fi];
                sd.size = size;
                sd.align = align;
                work.push_back(static_cast<int>(si));
            }
        }
    }
    // `slot = value` for an element of type elem made earlier (its default constructor ran): a class with its own
    // operator= assigns through it, anything else is stored (Round 38, brace-elided array members).
    bool element_store(const Type& elem, Node slot, Node value, Node* stmt) {
        if (obj_needs_ctor(elem) || obj_needs_dtor(elem)) {
            Node lhs = slot;
            Node rhs = value;
            bool done = false;
            if (!operator_binary(TAssign, &lhs, &rhs, &done)) return false;
            if (done) {
                stmt->kids.push_back(std::move(lhs));
                return true;
            }
        }
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.number = obj_needs_ctor(elem) || obj_needs_dtor(elem) ? 0 : 1;
        assign.kids.push_back(std::move(slot));
        assign.kids.push_back(std::move(value));
        stmt->kids.push_back(std::move(assign));
        return true;
    }
    bool aggregate_with_defaults(int sid, const std::vector<Node>& args) const {
        const StructDef& sd = structs[static_cast<size_t>(sid)];
        if (sd.poly || sd.base >= 0 || !sd.vbases.empty() || sd.fields.empty() || has_ctor_template(sid)) return false;
        for (const Method& m : sd.methods)
            if (m.name == "<ctor>" && (!m.implicit || m.inherit_sid >= 0)) return false;
        if (args.size() == 1) {
            Type at;
            // A copy, also from an object of a derived class (Round 43: the base part of a derived class's implicit copy
            // constructor, P from the whole M, was read as the aggregate P{m}, so P's first member was assigned the whole
            // object and the others not copied).
            if (static_type(args[0], &at) && at.base == 3 && at.pointers == 0 && !at.is_array() &&
                (at.struct_id == sid || derives_from(at.struct_id, sid)))
                return false;
        }
        return true;
    }
    // A call of a constructor or destructor on the object whose address is 'self'.
    bool special_call(int sid, const char* which, Node self, std::vector<Node> args, Node* out) {
        std::string tctor;
        if (which[1] == 'c' && !args.empty() && aggregate_with_defaults(sid, args)) {
            // C{a, b} for a struct with default member initializers and no constructor written: the default
            // constructor runs (it stores the defaults), then the members are set in order ([dcl.init.aggr]).
            std::vector<Node> steps;
            const Method* dflt = find_method(sid, "<ctor>", 0);
            if (dflt != nullptr) {
                Node call;
                call.kind = Node::Call;
                call.text = dflt->qname;
                call.number = 1;
                call.type = dflt->ret;
                call.kids.push_back(self);
                Node st;
                st.kind = Node::ExprStmt;
                st.kids.push_back(std::move(call));
                steps.push_back(std::move(st));
            }
            const StructDef& sd = structs[static_cast<size_t>(sid)];
            size_t k = 0;
            for (const Field& f : sd.fields) {
                if (f.name.compare(0, 6, "__vptr") == 0) continue;
                if (k >= args.size()) break;
                Node fn;
                fn.kind = Node::Field;
                fn.op = TArrow;
                fn.text = f.name;
                fn.kids.push_back(self);
                if (args[k].kind == Node::Block && args[k].text == "tokbrace") {
                    // A nested braced list for this member (C{a, {b, c}} read as constructor arguments, Round 33): made
                    // for the member's type here. Before, the list was stored as nothing (silent wrong values).
                    const size_t saved_at = at;
                    at = static_cast<size_t>(args[k].number);
                    bool ok = true;
                    if (f.type.is_array() && f.type.more.empty() && f.type.pointers == 0 && f.type.base != 3) {
                        ok = braced_array_stores(fn, f.type, &steps);
                        at = saved_at;
                        if (!ok) return false;
                        ++k;
                        continue;
                    }
                    Node made;
                    if (f.type.base == 3 && f.type.pointers == 0 && !f.type.is_array() && f.type.struct_id >= 0) {
                        ok = is_init_list_class(f.type) ? init_list_temp(f.type, &made) : braced_temp(f.type.struct_id, &made);
                    } else if (!f.type.is_array() && tokens[at + 1].kind == TRBrace) {
                        made.kind = Node::IntLit;
                        made.number = 0;
                        made.type.base = 1;
                    } else if (!f.type.is_array()) {
                        next();
                        ok = parse_expr(1, &made);
                    } else {
                        error = "a nested list for a member of this type is not supported";
                        ok = false;
                    }
                    at = saved_at;
                    if (!ok) return false;
                    args[k] = std::move(made);
                }
                if (f.type.is_array() && f.type.more.empty() && f.type.pointers == 0 && f.type.array_len > 0 &&
                    sd.ref_members.count(f.name) == 0) {
                    // An array member without its own braces (std::array<Vec3, 3>{a, b, c} with a Vec3 that has default
                    // member initializers): the items that follow are its elements ([dcl.init.aggr] 16, brace
                    // elision; Round 38, ColliderShapes3D.cpp:391). Before, the first item was stored into the whole
                    // array.
                    Type whole;
                    if (!(static_type(args[k], &whole) && whole.is_array())) {
                        const Type elem = peel_array(f.type);
                        for (int e = 0; e < f.type.array_len && k < args.size(); ++e, ++k) {
                            Node slot;
                            slot.kind = Node::Index;
                            slot.kids.push_back(fn);
                            slot.kids.push_back(int_node(e));
                            Node st;
                            st.kind = Node::ExprStmt;
                            if (!element_store(elem, std::move(slot), std::move(args[k]), &st)) return false;
                            steps.push_back(std::move(st));
                        }
                        continue;
                    }
                }
                if (sd.ref_members.count(f.name) > 0) {
                    // A reference member is bound to its item: the field keeps the item's address ([dcl.init.aggr] 4.2,
                    // [dcl.init.ref]). Before Round 33 the item was stored through the unset reference (JsLibJson.cpp's
                    // `Reader r{rt, text};`, a class with default member initializers).
                    Node bind;
                    bind.kind = Node::Assign;
                    bind.op = TAssign;
                    bind.kids.push_back(std::move(fn));
                    bind.kids.push_back(node_addr(std::move(args[k])));
                    ++k;
                    Node st;
                    st.kind = Node::ExprStmt;
                    st.kids.push_back(std::move(bind));
                    steps.push_back(std::move(st));
                    continue;
                }
                if (dflt == nullptr && f.type.base == 3 && f.type.pointers == 0 && !f.type.is_ref && !f.type.is_array() &&
                    f.type.struct_id >= 0 && obj_needs_ctor(f.type)) {
                    // No default constructor ran (the class has none: a member has no default constructor), so a
                    // member of class type is made from its item by its own constructor ([dcl.init.aggr] 4.2).
                    std::vector<Node> margs;
                    margs.push_back(std::move(args[k]));
                    ++k;
                    Node mcall;
                    if (!special_call(f.type.struct_id, "<ctor>", node_addr(std::move(fn)), std::move(margs), &mcall))
                        return false;
                    steps.push_back(std::move(mcall));
                    continue;
                }
                if (obj_needs_ctor(f.type) || obj_needs_dtor(f.type)) {
                    // A member of class type set from its item by the class's own operator= (G g{"text"} with a
                    // std::string member; before Round 29 the item's bytes were stored into the member).
                    Node lhs = fn;
                    Node rhs = args[k];
                    bool done = false;
                    if (!operator_binary(TAssign, &lhs, &rhs, &done)) return false;
                    if (done) {
                        ++k;
                        Node st;
                        st.kind = Node::ExprStmt;
                        st.kids.push_back(std::move(lhs));
                        steps.push_back(std::move(st));
                        continue;
                    }
                }
                Node assign;
                assign.kind = Node::Assign;
                assign.op = TAssign;
                assign.number = obj_needs_ctor(f.type) || obj_needs_dtor(f.type) ? 0 : 1;  // an object: its operator=
                assign.kids.push_back(std::move(fn));
                assign.kids.push_back(std::move(args[k]));
                ++k;
                Node st;
                st.kind = Node::ExprStmt;
                st.kids.push_back(std::move(assign));
                steps.push_back(std::move(st));
            }
            Node block;
            block.kind = Node::Block;
            block.kids = std::move(steps);
            *out = std::move(block);
            return true;
        }
        if (which[1] == 'c' && args.size() == 1) retype_const_twin(sid, &args[0]);
        if (which[1] == 'c' && args.size() == 1) {
            // C x = e; / C x(e); / return e; with e an object of an unrelated class that has a conversion function to C
            // and no constructor of C takes e: the conversion function makes the C, which then initializes x
            // ([over.match.copy] 1.2, [dcl.init] 17.6.2; Round 43: before, a constructor that could not take e was
            // called with it anyway, or the bytes of e were copied).
            Type from;
            if (class_object_type(args[0], &from) && from.struct_id != sid && !derives_from(from.struct_id, sid) &&
                !converts_by_any_ctor(sid, args[0], from)) {
                if (const Method* cm = conv_to_class(from.struct_id, sid, true)) {
                    std::vector<Node> none;
                    Node converted;
                    const std::string cname = cm->name;
                    if (!method_call(&converted, std::move(args[0]), false, cname, {}, &none)) return false;
                    args[0] = std::move(converted);
                }
            }
        }
        if (which[1] == 'c' && !ensure_ctor_template(sid, args, &tctor)) return false;
        const Method* m = which[1] == 'c' ? find_ctor(sid, args) : find_method(sid, which, args.size());
        if (!tctor.empty()) m = find_ctor_instance(sid, tctor);
        // A copy: adjust_args can add constructor template instances to a class and move its methods.
        Method m_copy;
        if (m != nullptr) {
            m_copy = *m;
            m = &m_copy;
        }
        if (m != nullptr && which[1] == 'c' && !pad_defaults(m->defaults, m->params.size(), &args)) return false;
        if (m != nullptr && which[1] == 'c' && !adjust_args(m->params, &args)) return false;
        if (m == nullptr && which[1] == 'c' && args.size() == 1 && !class_has_copy(sid)) {
            // C x(other) with no copy constructor written or implied: the members are copied as they are ([class.copy]).
            Type from;
            if (static_type(args[0], &from) && from.base == 3 && from.pointers == 0 && !from.is_array() && from.struct_id == sid) {
                Node target;
                target.kind = Node::Unary;
                target.op = TStar;
                target.kids.push_back(std::move(self));
                Node copy;
                copy.kind = Node::Assign;
                copy.op = TAssign;
                copy.number = 1;
                copy.kids.push_back(std::move(target));
                copy.kids.push_back(std::move(args[0]));
                Node stmt;
                stmt.kind = Node::ExprStmt;
                stmt.kids.push_back(std::move(copy));
                *out = std::move(stmt);
                return true;
            }
        }
        if (m == nullptr) {
            error = std::string("no matching ") + (which[1] == 'c' ? "constructor" : "destructor") + " in " +
                    structs[static_cast<size_t>(sid)].name;
            return false;
        }
        Node call;
        call.kind = Node::Call;
        call.text = m->qname;
        call.number = 1;
        call.type = m->ret;
        call.kids.push_back(std::move(self));
        for (Node& arg : args) call.kids.push_back(std::move(arg));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(call));
        *out = std::move(stmt);
        return true;
    }
    // A call of a function that returns a reference is the pointer it returns, dereferenced.
    static Node reference_result(Node call, bool is_ref, bool rvalue = false) {
        if (!is_ref) return call;
        call.type.is_ref = false;
        call.type.rref = false;
        call.type.pointers += 1;
        Node d;
        d.kind = Node::Unary;
        d.op = TStar;
        if (rvalue) d.text = "xval";  // std::move(x) and the like: an rvalue
        d.kids.push_back(std::move(call));
        return d;
    }
    Node node_name(const std::string& n) const {
        Node name;
        name.kind = Node::Name;
        name.text = n;
        // The locals declared so far (Node::vis): the name means one of them when it can (Round 30).
        name.vis = local_seq + 1;
        return name;
    }
    Node node_addr(Node inner) const {
        Node a;
        a.kind = Node::Unary;
        a.op = TAmp;
        a.kids.push_back(std::move(inner));
        return a;
    }
    // Fills `target` (an lvalue of `type`) from a braced list, element by element; what the list does not name is
    // zero ([dcl.init.aggr]). `item` is null for "nothing named".
    bool lower_aggr(const Type& type, const Node& target, const Node* item, std::vector<Node>* out) {
        const bool list = item != nullptr && item->kind == Node::Block && item->text == "init";
        if (type.is_array()) {
            if (item != nullptr && !list) {
                error = "an array member needs a braced initializer";
                return false;
            }
            const Type elem = peel_array(type);
            for (int i = 0; i < type.array_len; ++i) {
                Node idx;
                idx.kind = Node::IntLit;
                idx.type.base = 1;
                idx.number = static_cast<uint64_t>(i);
                Node at_i;
                at_i.kind = Node::Index;
                at_i.kids.push_back(target);
                at_i.kids.push_back(std::move(idx));
                const Node* kid = list && static_cast<size_t>(i) < item->kids.size() ? &item->kids[static_cast<size_t>(i)] : nullptr;
                if (!lower_aggr(elem, at_i, kid, out)) return false;
            }
            return true;
        }
        if (type.base == 3 && type.pointers == 0 && !type.is_ref && type.struct_id >= 0 && (item == nullptr || list)) {
            const StructDef& sd = structs[static_cast<size_t>(type.struct_id)];
            size_t k = 0;
            for (const Field& f : sd.fields) {
                if (f.name.compare(0, 6, "__vptr") == 0) continue;
                Node fn;
                fn.kind = Node::Field;
                fn.op = TDot;
                fn.text = f.name;
                fn.kids.push_back(target);
                const Node* kid = list && k < item->kids.size() ? &item->kids[k] : nullptr;
                ++k;
                if (!lower_aggr(f.type, fn, kid, out)) return false;
            }
            return true;
        }
        Node value;
        if (list) {
            if (item->kids.empty()) {
                value.kind = Node::IntLit;
                value.type.base = 1;
            } else {
                value = item->kids[0];
            }
        } else if (item != nullptr) {
            value = *item;
        } else {
            value.kind = Node::IntLit;
            value.type.base = 1;
        }
        // A pointer to a data member left out, or given nullptr, is null: -1 ([dcl.init] 9, value-initialization).
        if (type.memptr >= 0 && type.pointers == 0 && !type.is_array()) class_ptr_convert(&value, type);
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        // A class item made by a call (`{Color::FromBytes(1, 2, 3)}`) writes the member itself (Round 34; before,
        // "not an address: a call").
        if (type.base == 3 && type.pointers == 0 && !type.is_ref) assign.number = 1;
        assign.kids.push_back(target);
        assign.kids.push_back(std::move(value));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(assign));
        out->push_back(std::move(stmt));
        return true;
    }
    bool field_is_aggr(const Field& field) const {
        if (!(field.init_aggr || field.init_braced || field.init_zero)) return false;
        if (field.type.is_array()) return !obj_needs_ctor(peel_array(field.type));
        return field.type.base == 3 && field.type.pointers == 0 && !field.type.is_ref && field.type.struct_id >= 0 &&
               !obj_needs_ctor(field.type);
    }
    // `name = value;` as a statement, the value made in place (Assign with number 1: a class returned by a call writes
    // the object itself). Shared by the hidden locals of `return {...}` and of init-captures.
    Node make_in_place_stmt(const std::string& name, Node value) const {
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.number = 1;
        assign.kids.push_back(node_name(name));
        assign.kids.push_back(std::move(value));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(assign));
        return stmt;
    }
    Node node_this_field(const std::string& field) const {
        Node f;
        f.kind = Node::Field;
        f.op = TArrow;
        f.text = field;
        f.kids.push_back(node_name("this"));
        return f;
    }
    // The table pointer stores of a class's constructor and destructor: its own table at offset 0, then (Round 29) the
    // table of each base subobject that is not at offset 0: *(void ***)((char *)this + off) = (void **)&table.
    // which: 0 every table pointer, 1 those of the class's non-virtual part, 2 those inside its virtual bases (Round 40:
    // a constructor or destructor stores those only for a complete object, see vb_entry).
    void vptr_stores(const StructDef& def, std::vector<Node>* out, int which = 0) const {
        if (def.poly && which != 2) out->push_back(vptr_store_this(def.vtable_sym));
        Type pp;
        pp.base = 0;
        pp.pointers = 2;
        for (const StructDef::SecTable& st : def.sec_tables) {
            if ((which == 1 && st.vb >= 0) || (which == 2 && st.vb < 0)) continue;
            Node slot;
            slot.kind = Node::Unary;
            slot.op = TStar;
            Type ppp = pp;
            ppp.pointers = 3;
            Node at_off = offset_ptr(node_name("this"), st.off, st.sid);
            slot.kids.push_back(cast_node(ppp, std::move(at_off)));
            Node store;
            store.kind = Node::Assign;
            store.op = TAssign;
            store.kids.push_back(std::move(slot));
            store.kids.push_back(cast_node(pp, node_addr(node_name(st.sym))));
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(store));
            out->push_back(std::move(stmt));
        }
    }
    // this->__vptr = (void **)&table;
    Node vptr_store_this(const std::string& table_sym) const {
        Node table_addr = node_addr(node_name(table_sym));
        Node as_ptr;
        as_ptr.kind = Node::Unary;
        as_ptr.type.base = 0;
        as_ptr.type.pointers = 2;
        as_ptr.kids.push_back(std::move(table_addr));
        Node store;
        store.kind = Node::Assign;
        store.op = TAssign;
        store.kids.push_back(node_this_field("__vptr"));
        store.kids.push_back(std::move(as_ptr));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(store));
        return stmt;
    }
    // for (i = 0; i < n; i = i + 1) ctor(&name[i]) (or, going down, for the destructors). The
    // counter is a hidden local of the function being compiled.
    bool element_loop(const std::string& name, int count, bool reverse, int sid, const char* which, Node* out,
                      const Node* count_expr = nullptr, const Node* base_ptr = nullptr) {
        if (cur_locals == nullptr) {
            error = "an array of objects needs a function";
            return false;
        }
        // An array of more than one dimension (`Vec3 buf[2][9]`, Round 35): every element, through a pointer to the first
        // one, over count times the other dimensions ([dcl.array] 6: the elements of an array of arrays are contiguous).
        Node flat_base;
        if (base_ptr == nullptr && count_expr == nullptr && !name.empty()) {
            Type whole;
            if (static_type(node_name(name), &whole) && whole.is_array() && !whole.more.empty()) {
                Type elem = whole;
                for (int d : whole.more) count *= d;
                elem.array_len = -1;
                elem.more.clear();
                elem.pointers = 1;
                elem.is_const = false;
                elem.is_ref = false;
                flat_base = cast_node(elem, node_addr(node_name(name)));
                base_ptr = &flat_base;
            }
        }
        Local hidden;
        hidden.name = "__ai" + std::to_string(rv_count++);
        hidden.type.base = 1;
        place_local(cur_locals, hidden);
        auto int_lit = [](int v) {
            Node n;
            n.kind = Node::IntLit;
            n.number = static_cast<uint64_t>(v);
            n.type.base = 1;
            return n;
        };
        auto assign = [&](Node value) {
            Node a;
            a.kind = Node::Assign;
            a.op = TAssign;
            a.kids.push_back(node_name(hidden.name));
            a.kids.push_back(std::move(value));
            return a;
        };
        Node start;
        if (count_expr != nullptr && reverse) {
            start.kind = Node::Binary;
            start.op = TMinus;
            start.kids.push_back(*count_expr);
            start.kids.push_back(int_lit(1));
        } else {
            start = int_lit(reverse ? count - 1 : 0);
        }
        Node init = assign(std::move(start));
        Node cond;
        cond.kind = Node::Binary;
        cond.op = reverse ? TGe : TLt;
        cond.kids.push_back(node_name(hidden.name));
        if (count_expr != nullptr && !reverse) cond.kids.push_back(*count_expr);
        else cond.kids.push_back(int_lit(reverse ? 0 : count));
        Node step_value;
        step_value.kind = Node::Binary;
        step_value.op = reverse ? TMinus : TPlus;
        step_value.kids.push_back(node_name(hidden.name));
        step_value.kids.push_back(int_lit(1));
        Node step = assign(std::move(step_value));
        Node element;
        element.kind = Node::Index;
        element.kids.push_back(base_ptr != nullptr ? *base_ptr : node_name(name));
        element.kids.push_back(node_name(hidden.name));
        Node call;
        if (!special_call(sid, which, node_addr(std::move(element)), {}, &call)) return false;
        Node loop;
        loop.kind = Node::For;
        loop.kids.push_back(std::move(init));
        loop.kids.push_back(std::move(cond));
        loop.kids.push_back(std::move(step));
        loop.kids.push_back(std::move(call));
        *out = std::move(loop);
        return true;
    }

    // A member that is an array of objects (`std::string e[4]`, `Vec3 buf[2][9]`; std::array's elems_): the default
    // constructor or the destructor of every element, the last first for the destructor ([class.base.init] 9,
    // [class.dtor] 13), through a pointer to the first element over all of its dimensions. Before Round 35 only the first
    // element was made or destroyed: `std::array<std::string, 4> a{};` left a[1..3] as whatever the stack held, and a
    // store to a[2] freed that (an access violation in Layers::Names, engine/include/okay/Scene/Layers.hpp).
    bool member_array_loop(const Field& field, bool reverse, const char* which, Node* out) {
        Type ptr = peel_array(field.type);
        int count = field.type.array_len;
        for (int d : field.type.more) {
            ptr = peel_array(ptr);
            count *= d;
        }
        ptr.pointers = 1;
        ptr.is_const = false;
        const Node base = cast_node(ptr, node_addr(node_this_field(field.name)));
        return element_loop(std::string(), count, reverse, field.type.struct_id, which, out, nullptr, &base);
    }

    // Every element of an array lvalue `whole` of type ft (all its dimensions), in order: whole[0][0], whole[0][1], ...
    // (Round 38: the implicit copy and move members take arrays of objects element by element, [class.copy.ctor] 14,
    // [class.copy.assign] 12.)
    static std::vector<Node> array_elements(const Node& whole, const Type& ft) {
        std::vector<int> dims{ft.array_len};
        for (int d : ft.more) dims.push_back(d);
        std::vector<Node> out;
        std::vector<int> ix(dims.size(), 0);
        for (int d : dims)
            if (d <= 0) return out;
        for (;;) {
            Node e = whole;
            for (int k : ix) {
                Node n;
                n.kind = Node::Index;
                n.kids.push_back(std::move(e));
                n.kids.push_back(int_node(k));
                e = std::move(n);
            }
            out.push_back(std::move(e));
            size_t d = dims.size();
            while (d-- > 0) {
                if (++ix[d] < dims[d]) break;
                ix[d] = 0;
                if (d == 0) return out;
            }
        }
    }
    // C a[N] = { x, { y, z } }: element i is built by a constructor given its item (a brace is a
    // list of arguments); elements without an item use the default constructor.
    // An aggregate ([dcl.init.aggr] 1: no constructor written, no base, no virtual function) whose members can be set
    // by plain stores after its implicit default constructor: no reference member, and each member of class type is
    // copied as bytes (no copy constructor, no destructor).
    bool is_list_aggregate(int sid) const {
        if (sid < 0) return false;
        const StructDef& sd = structs[static_cast<size_t>(sid)];
        if (sd.poly || sd.base >= 0 || !sd.vbases.empty() || !sd.ref_members.empty() || has_ctor_template(sid)) return false;
        for (const Method& m : sd.methods)
            if (m.name == "<ctor>" && (!m.implicit || m.inherit_sid >= 0 || m.implicit_copy)) return false;
        if (class_needs_dtor(sd)) return false;
        for (const Field& f : sd.fields) {
            const Type ft = peel_array(f.type);
            if (ft.base == 3 && ft.pointers == 0 && !ft.is_ref && ft.struct_id >= 0 &&
                (ft.struct_id == sid || structs[static_cast<size_t>(ft.struct_id)].poly || class_has_copy(ft.struct_id) ||
                 class_needs_dtor(structs[static_cast<size_t>(ft.struct_id)])))
                return false;
        }
        return true;
    }

    // (`base`, when given, is the array instead of the variable `name`: a member `this->uv`.)
    bool array_init_calls(const std::string& name, const Type& type, Node& init, std::vector<Node>* calls,
                          const Node* base = nullptr) {
        const int count = type.array_len;
        const int sid = type.struct_id;
        if (init.kind != Node::Block || init.text != "init") {
            error = "an array of objects is initialized with a brace list";
            return false;
        }
        if (static_cast<int>(init.kids.size()) > count) {
            error = "too many initializers for the array";
            return false;
        }
        for (int i = 0; i < count; ++i) {
            std::vector<Node> args;
            if (i < static_cast<int>(init.kids.size())) {
                Node& item = init.kids[static_cast<size_t>(i)];
                Type list_type;
                const bool by_list = item.kind == Node::Block && item.text == "init" && item.number > 0 &&
                                     item.number < tokens.size() && tokens[item.number].kind == TLBrace &&
                                     cur_locals != nullptr && !is_list_aggregate(sid) &&
                                     init_list_ctor_at_pos(sid, static_cast<size_t>(item.number), &list_type);
                if (by_list) {
                    // An element `{"idle", "stand"}` of an array of a class with an initializer-list constructor
                    // (std::vector<std::string> kWords[6] = {{...}, ...}; ModelImportCharacter.cpp; Round 39): that
                    // constructor takes the list ([over.match.list] 1, [dcl.init.list] 3.7). Before, the items were the
                    // arguments of a constructor of that many parameters (vector(first, last) for two strings). The
                    // list is read again from its tokens; its temporaries end with the statement.
                    const size_t saved = at;
                    at = static_cast<size_t>(item.number);
                    Node list;
                    const bool ok = init_list_temp(list_type, &list);
                    at = saved;
                    if (!ok) return false;
                    args.push_back(std::move(list));
                } else if (item.kind == Node::Block && item.text == "init") {
                    for (Node& a : item.kids) args.push_back(std::move(a));
                } else {
                    args.push_back(std::move(item));
                }
            }
            Node element;
            element.kind = Node::Index;
            element.kids.push_back(base != nullptr ? *base : node_name(name));
            Node index;
            index.kind = Node::IntLit;
            index.number = static_cast<uint64_t>(i);
            index.type.base = 1;
            element.kids.push_back(std::move(index));
            if (i < static_cast<int>(init.kids.size()) && is_list_aggregate(sid) &&
                init.kids[static_cast<size_t>(i)].kind == Node::Block && init.kids[static_cast<size_t>(i)].text == "init") {
                // An element of an aggregate class whose members need constructors (UIGallery.hpp's local
                // `struct Blob { const char* name; Color col; Vec2 pos, size; }` array; Round 34, before "bad
                // expression"): the implicit default constructor runs (default member initializers, member
                // constructors), then each member given an item is set from it ([dcl.init.aggr] 4).
                if (class_needs_ctor(structs[static_cast<size_t>(sid)])) {
                    Node call;
                    if (!special_call(sid, "<ctor>", node_addr(element), {}, &call)) return false;
                    calls->push_back(std::move(call));
                }
                const StructDef& sd = structs[static_cast<size_t>(sid)];
                size_t k = 0;
                for (const Field& f : sd.fields) {
                    if (f.name.compare(0, 6, "__vptr") == 0) continue;
                    if (k >= args.size()) break;
                    Node member;
                    member.kind = Node::Field;
                    member.op = TDot;
                    member.text = f.name;
                    member.kids.push_back(element);
                    if (!lower_aggr(f.type, member, &args[k], calls)) return false;
                    ++k;
                }
                if (k < args.size()) {
                    error = "too many initializers for " + sd.name;
                    return false;
                }
                continue;
            }
            Node call;
            if (!special_call(sid, "<ctor>", node_addr(std::move(element)), std::move(args), &call)) return false;
            calls->push_back(std::move(call));
        }
        return true;
    }

    // Destructor calls for the open blocks from 'base' up, latest object first.
    bool dtor_nodes(size_t base, std::vector<Node>* out) {
        for (size_t sc = dscopes.size(); sc-- > base;) {
            const std::vector<DObj>& list = dscopes[sc];
            for (size_t i = list.size(); i-- > 0;) {
                Node call;
                if (list[i].kind == 3) {
                    out->push_back(eh_call("__okay_eh_end_arg", {node_name(list[i].rec)}));
                    continue;
                }
                if (list[i].kind != 0) {
                    out->push_back(eh_call(list[i].kind == 1 ? "__okay_eh_pop" : "__okay_eh_end", {}));
                    continue;
                }
                if (list[i].count > 0) {
                    if (!element_loop(list[i].name, list[i].count, true, list[i].sid, "<dtor>", &call)) return false;
                    out->push_back(std::move(call));
                    if (eh_) out->push_back(eh_call("__okay_eh_pop", {}));
                    continue;
                }
                if (list[i].name != dtor_skip) {
                    if (!special_call(list[i].sid, "<dtor>", node_addr(node_name(list[i].name)), {}, &call)) return false;
                    out->push_back(std::move(call));
                }
                if (eh_ && list[i].unlink && !list[i].rec.empty())
                    out->push_back(eh_call("__okay_eh_unlink", {node_name(list[i].rec)}));
                else if (eh_)
                    out->push_back(eh_call("__okay_eh_pop", {}));
            }
        }
        return true;
    }

    // The natural end of the innermost destructor scope (Round 45): the records of its objects are off the runtime's
    // list (dtor_nodes popped them), so later objects can take them.
    void close_dscope(const std::vector<Local>* locals) {
        if (dscopes.empty()) return;
        for (const DObj& d : dscopes.back())
            if (d.kind == 0 || d.kind == 3) eh_free_record(locals, d.rec);
        dscopes.pop_back();
    }
    // The record eh_push_object gave for the object it just recorded, or empty when it gave none.
    std::string record_given_since(long before) const { return eh_records_given_ > before ? last_eh_record_ : std::string(); }
    void push_scope() {
        const int id = static_cast<int>(scope_parent.size());
        scope_parent.push_back(scope_depth);
        scope_depth = id;
    }
    void pop_scope() { scope_depth = scope_parent[static_cast<size_t>(scope_depth)]; }
    bool scope_visible(int local_scope) const {
        int walk = scope_depth;
        while (walk != local_scope) {
            if (walk == 0) return false;
            walk = scope_parent[static_cast<size_t>(walk)];
        }
        return true;
    }

    const Token& cur() const { return tokens[at]; }
    bool is(Tok k) const { return cur().kind == k; }
    void next() {
        if (tokens[at].kind == TStatic && tokens[at].tls) pending_tls = true;
        if (at + 1 < tokens.size()) ++at;
    }
    // A thread_local was read for the declaration being parsed; the variable it makes takes it (and clears it).
    bool pending_tls = false;
    bool local_decl_tls = false;  // the block-scope declaration being read is thread_local
    bool take_tls() {
        const bool t = pending_tls;
        pending_tls = false;
        return t;
    }
    bool accept(Tok k) {
        if (!is(k)) return false;
        next();
        return true;
    }
    bool expect(Tok k, const char* what) {
        if (accept(k)) return true;
        if (error.empty()) error = std::string("expected ") + what;
        return false;
    }

    // typeid ([expr.typeid]): one type information object per type and file, `__okay_ti_` and the decorated name of the
    // type. Its layout is std::type_info's in <typeinfo>: one pointer to the decorated name as text (".?AVC@@" for a
    // class C, "H" for int). Objects of two files for the same type compare equal by that text, not by address. Own
    // model, not the MSVC run-time type information records (no ??_R0 type descriptor, no complete object locator).
    std::string type_info_symbol(int sid, const std::string& decorated) {
        const std::string text = sid >= 0 ? ".?A" + std::string(structs[static_cast<size_t>(sid)].is_union ? "T" :
                                                                structs[static_cast<size_t>(sid)].is_class ? "V" : "U") +
                                                decorated + "@@"
                                          : decorated;
        std::string sym;
        for (char c : text) sym += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '$';
        sym = "__okay_ti_" + sym;
        for (const Global& g : globals)
            if (g.name == sym) return sym;
        Global name;
        name.name = sym + "_name";
        name.is_static = true;
        name.bss = false;
        name.type.base = 2;
        name.type.array_len = static_cast<int>(text.size()) + 1;
        name.init_bytes.assign(text.begin(), text.end());
        name.init_bytes.push_back(0);
        globals.push_back(name);
        // A second pointer (Round 29; Round 26 had one base): to the list of the class's direct bases, each the address
        // of its type information and its offset in the class (8 + 8 bytes), ended by a zero entry; 0 when the class has
        // no base or the type is not a class. dynamic_cast walks these from the dynamic type to the class it wants.
        std::string base_sym;
        if (sid >= 0 && (structs[static_cast<size_t>(sid)].base >= 0 || !structs[static_cast<size_t>(sid)].bases.empty())) {
            std::vector<std::pair<int, int>> list;  // (base, offset)
            for (const StructDef::BaseInfo& bi : structs[static_cast<size_t>(sid)].bases) list.push_back({bi.sid, bi.off});
            if (list.empty()) list.push_back({structs[static_cast<size_t>(sid)].base, 0});
            Global bases;
            bases.name = sym + "_bases";
            bases.is_static = true;
            bases.bss = false;
            bases.type.base = 0;
            bases.type.pointers = 1;
            bases.type.array_len = static_cast<int>(list.size() * 2 + 2);
            bases.init_bytes.assign((list.size() + 1) * 16, 0);
            for (size_t k = 0; k < list.size(); ++k) {
                const std::string bti = type_info_symbol(list[k].first, structs[static_cast<size_t>(list[k].first)].symname());
                bases.addr_relocs.push_back({static_cast<uint32_t>(k * 16), bti});
                for (int b = 0; b < 8; ++b)
                    bases.init_bytes[k * 16 + 8 + static_cast<size_t>(b)] =
                        static_cast<uint8_t>(static_cast<uint64_t>(static_cast<long long>(list[k].second)) >> (8 * b));
            }
            base_sym = bases.name;
            globals.push_back(std::move(bases));
        }
        Global ti;
        ti.name = sym;
        ti.is_static = true;
        ti.bss = false;
        ti.type.base = 0;
        ti.type.pointers = 1;
        ti.type.array_len = 2;
        ti.init_bytes.assign(16, 0);
        ti.addr_relocs.push_back({0u, name.name});
        if (!base_sym.empty()) ti.addr_relocs.push_back({8u, base_sym});
        globals.push_back(ti);
        return sym;
    }
    // The first token at or after k that is not one of the keywords of a built-in type (unsigned long, double).
    size_t after_type_keywords(size_t k) const {
        while (k < tokens.size() && (tokens[k].kind == TInt || tokens[k].kind == TFloat || tokens[k].kind == TDouble ||
                                     tokens[k].kind == TChar || tokens[k].kind == TShort || tokens[k].kind == TUnsigned ||
                                     tokens[k].kind == TSigned || tokens[k].kind == TLong))
            ++k;
        return k;
    }
    // C::name (or ns::C::name) where C is a class and name an enumerator: its value.
    // The value comes from the class's own member table (the flat enum_values keeps only the last enumerator of a
    // name, so A::Size would read B's). A name that is not an enumerator of that class (or its bases) is not taken here.
    // A scoped enumerator `E::X` when more than one enumeration is named E (A::Stance and B::Stance; Round 39): the value
    // of the one the name means, found from the class written in front of it (Token::enum_owner), else from the class
    // being read and the classes around it. Before, the flat table gave the last one read: `FP::Stance::Prone` was
    // TP::Stance::Prone's value (silent wrong code). False when the name is not such an enumerator or no class decides.
    bool scoped_enumerator_value(const std::string& name, size_t name_tok, Node* out) const {
        const size_t colons = name.find("::");
        if (colons == std::string::npos || name.find("::", colons + 2) != std::string::npos) return false;
        const std::string en = name.substr(0, colons);
        int named = 0;
        for (const std::string& e : enum_names())
            if (e == en) ++named;
        if (named < 2) return false;
        std::vector<int> classes;
        if (name_tok < tokens.size() && !tokens[name_tok].enum_owner.empty()) {
            const int owner = find_struct(tokens[name_tok].enum_owner);
            if (owner >= 0) classes.push_back(owner);
            const auto td = typedefs.find(tokens[name_tok].enum_owner);
            if (td != typedefs.end() && td->second.base == 3 && td->second.pointers == 0 && td->second.struct_id >= 0)
                classes.push_back(td->second.struct_id);
        }
        for (int c = cur_class; c >= 0 && c < static_cast<int>(structs.size());) {
            classes.push_back(c);
            const StructDef& d = structs[static_cast<size_t>(c)];
            if (d.lam_scope >= 0 && d.lam_scope != c) classes.push_back(d.lam_scope);
            if (d.lam_outer >= 0 && d.lam_outer != c) classes.push_back(d.lam_outer);
            c = d.parent == c ? -1 : d.parent;
        }
        for (int c : classes) {
            const StructDef& d = structs[static_cast<size_t>(c)];
            const auto td = d.tdefs.find(en);
            if (td == d.tdefs.end() || td->second.enum_id < 0) continue;
            const auto v = enum_by_id.find({td->second.enum_id, name});
            if (v == enum_by_id.end()) continue;
            *out = Node{};
            out->kind = Node::IntLit;
            out->number = v->second;
            out->type.base = 1;
            out->type.enum_id = td->second.enum_id;
            return true;
        }
        return false;
    }
    bool class_enumerator(const std::string& name, uint64_t* value) const {
        const size_t last = name.rfind("::");
        if (last == std::string::npos || local_visible(name)) return false;
        const std::string qual = name.substr(0, last);
        const size_t prev = qual.rfind("::");
        const std::string cls = prev == std::string::npos ? qual : qual.substr(prev + 2);
        const std::string member = name.substr(last + 2);
        if (enum_values.find(member) == enum_values.end()) return false;
        int sid = find_struct(cls);
        if (sid < 0) {
            // K::Key with `using K = BtParamDef::Kind;` (an alias of an unscoped enumeration; Round 30): the enumerator
            // when the flat table says it belongs to that enumeration.
            const auto td = typedefs.find(cls);
            const auto eo = enum_of.find(member);
            if (td == typedefs.end() || !td->second.is_enum() || td->second.pointers != 0 || eo == enum_of.end() ||
                eo->second != td->second.enum_id)
                return false;
            *value = enum_values.at(member);
            return true;
        }
        const auto& statics = structs[static_cast<size_t>(sid)].statics;
        const auto it = statics.find(member);
        if (it == statics.end() || !it->second.has_const) return false;
        *value = static_cast<uint64_t>(it->second.cval);
        return true;
    }
    // A class declared at namespace scope (`struct X;`) when a class of its name exists in another namespace: decorated
    // X@ns as its definition would be (Round 33), so the two never share a decorated name.
    void ns_dup_name(StructDef* fwd) const {
        if (ns_mangled.empty() || cur_locals != nullptr) return;
        for (const StructDef& other : structs)
            if (other.name == fwd->name && other.parent < 0 && other.ns != current_ns) {
                fwd->sym_name = fwd->name + "@" + ns_mangled;
                fwd->ns_dup = true;
                return;
            }
    }
    // The class around class ctx for name lookup: the class it is nested in, or for a lambda's closure class the class of
    // the member function the lambda is written in ([expr.prim.lambda.closure] 13, [basic.lookup.unqual]; Round 33,
    // JsRegExp.cpp's `Entry e = stack.back();` in a lambda found another class's Entry).
    int scope_around(int ctx) const {
        const StructDef& sd = structs[static_cast<size_t>(ctx)];
        return sd.parent >= 0 ? sd.parent : sd.lam_scope;
    }
    // A class of this name nested in a class being read or in the class whose member function is being compiled (or a
    // class around those), or -1.
    int nested_class_in_scope(const std::string& name) const {
        auto search_up = [&](int ctx) {
            for (int depth = 0; ctx >= 0 && static_cast<size_t>(ctx) < structs.size() && depth < 64; ++depth) {
                for (size_t i = 0; i < structs.size(); ++i)
                    if (structs[i].name == name && structs[i].parent == ctx) return static_cast<int>(i);
                ctx = scope_around(ctx);
            }
            return -1;
        };
        for (size_t k = open_structs.size(); k-- > 0;) {
            const int hit = search_up(open_structs[k]);
            if (hit >= 0) return hit;
        }
        return search_up(cur_class);
    }
    // The namespace of each enumeration declared at namespace scope, by enum_id (Round 31).
    std::map<int, std::string> enum_ns_{};
    static bool ns_encloses(const std::string& outer, const std::string& inner) {
        return outer.empty() || outer == inner ||
               (inner.size() > outer.size() && inner.compare(0, outer.size(), outer) == 0 && inner.compare(outer.size(), 2, "::") == 0);
    }
    // How well namespace ns fits the qualifier q written in the namespace being read ([namespace.qual] 1, [basic.lookup]:
    // q is looked up from the innermost enclosing namespace outward): -1 when ns_names fails; 1 + the length of E when
    // ns is E::q for a namespace E around current_ns (so the innermost wins); 0 for a suffix match only. Round 34:
    // okayofficial's `json::Value` was taken for another namespace's json::Value (OfficialGame.hpp:331, 8 files).
    int ns_qual_rank(const std::string& ns, const std::string& q) const {
        if (!ns_names(ns, q)) return -1;
        if (ns == q) return 1;
        const std::string outer = ns.substr(0, ns.size() - q.size() - 2);
        if (ns_encloses(outer, current_ns)) return 1 + static_cast<int>(outer.size()) + 1;
        // Round 44: E::q for a namespace E named by a using-directive ([namespace.udir] 2: its names are found as if
        // declared in an enclosing namespace). Before, `backend::Request` after `using namespace okayac;` could be
        // okay::backend::Request as well as okayac::backend::Request (a suffix match each, the first one won), and the
        // returned okayac::backend::Request then "could not be converted" (tests/test_anticheat_rules.cpp).
        for (const std::string& u : using_namespaces)
            if (ns_names(outer, u)) return 1;
        return 0;
    }
    // The class `name` at namespace scope in the namespace q names (the best by ns_qual_rank), or -1.
    int struct_in_qual(const std::string& name, const std::string& q, bool complete_only) const {
        int best = -1;
        int best_rank = -1;
        for (size_t i = 0; i < structs.size(); ++i) {
            if (structs[i].name != name || structs[i].parent >= 0 || (complete_only && structs[i].incomplete)) continue;
            const int r = ns_qual_rank(structs[i].ns, q);
            if (r > best_rank) {
                best = static_cast<int>(i);
                best_rank = r;
            }
        }
        return best;
    }
    // Whether namespace ns is the one q names: q itself or a suffix of it after "::" (crypto names okay::crypto).
    static bool ns_names(const std::string& ns, const std::string& q) {
        return ns == q || (ns.size() > q.size() && ns.compare(ns.size() - q.size(), q.size(), q) == 0 &&
                           ns.compare(ns.size() - q.size() - 2, 2, "::") == 0);
    }
    // At a type name that is both an enumeration of one namespace and a class of another (okay::scripting's
    // `enum class Result` and okay::http's `struct Result`; AccountService.hpp:1250, 16 files): whether the class is
    // meant ([namespace.qual], [basic.lookup.unqual]). Enumerations and classes are kept in two tables; the
    // enumeration's table had the last word, whatever namespace was written or open (Round 31). Returns the class, or
    // -1 for the enumeration.
    int enum_name_loses(const std::string& name) const {
        const auto td = typedefs.find(name);
        if (td == typedefs.end() || td->second.enum_id < 0 || td->second.pointers != 0) return -1;
        const auto en = enum_ns_.find(td->second.enum_id);
        if (en == enum_ns_.end()) return -1;
        bool any = false;
        for (size_t i = 0; i < structs.size() && !any; ++i) any = structs[i].name == name && structs[i].parent < 0;
        if (!any) return -1;
        const std::string& qual = cur().qual;
        if (cur().nsq && !qual.empty()) {
            if (ns_names(en->second, qual)) return -1;
            return struct_in_qual(name, qual, false);
        }
        // Unqualified: the declaration in the nearest enclosing namespace.
        const int best = find_struct(name);
        if (best < 0 || structs[static_cast<size_t>(best)].parent >= 0) return -1;
        const std::string& cns = structs[static_cast<size_t>(best)].ns;
        const bool class_in = ns_encloses(cns, current_ns);
        const bool enum_in = ns_encloses(en->second, current_ns);
        if ((class_in && !enum_in) || (class_in && enum_in && cns.size() > en->second.size())) return best;
        return -1;
    }
    int find_struct(const std::string& name) const {
        int first = -1;
        int count = 0;
        for (size_t i = 0; i < structs.size(); ++i)
            if (structs[i].name == name) {
                if (first < 0) first = static_cast<int>(i);
                ++count;
            }
        if (count <= 1) return first;
        // The class's own name inside it (the injected-class-name, [class.pre] 2): a local `struct Cell` whose
        // operator== takes `const Cell&` is that Cell, not another file's (Round 38, MeshModifiers.cpp:656; before
        // "unknown field x"). Not for a name written with its namespaces (`a::c::H impl_;` inside a::d::H).
        const bool written_qualified = at < tokens.size() && tokens[at].text == name && tokens[at].nsq;
        for (size_t k = open_structs.size(); k-- > 0 && !written_qualified;) {
            const int c = open_structs[k];
            if (c >= 0 && static_cast<size_t>(c) < structs.size() && structs[static_cast<size_t>(c)].name == name) return c;
        }
        if (!written_qualified && cur_class >= 0 && static_cast<size_t>(cur_class) < structs.size() &&
            structs[static_cast<size_t>(cur_class)].name == name)
            return cur_class;
        // A local class of the function being read, or of a function around the lambda being read ([class.local],
        // [basic.lookup.unqual] 1; Round 34: ShadowSetup.hpp's `struct Cand` named in a sort's lambda was Mesh.hpp's
        // `struct Cand` of another function, "unknown field key"). The latest defined wins (an earlier function's body
        // may have had the same locals vector).
        if (cur_locals != nullptr)
            for (size_t i = structs.size(); i-- > 0;) {
                if (structs[i].name != name || !structs[i].local_fn || structs[i].local_body == nullptr) continue;
                bool mine = structs[i].local_body == cur_locals;
                for (const std::vector<Local>* outer : lam_outer_locals_)
                    if (structs[i].local_body == outer) mine = true;
                if (mine) return static_cast<int>(i);
            }
        // Several classes of this name ([basic.lookup.unqual], [class.nest]): the one nested in the class being read, or
        // in the class whose member function is being compiled, or in a class around those (innermost first); then
        // one at namespace scope; else the first.
        auto nested_in = [&](int ctx) {
            for (size_t i = 0; i < structs.size(); ++i)
                if (structs[i].name == name && structs[i].parent == ctx) return static_cast<int>(i);
            return -1;
        };
        auto search_up = [&](int ctx) {
            for (int depth = 0; ctx >= 0 && static_cast<size_t>(ctx) < structs.size() && depth < 64; ++depth) {
                const int hit = nested_in(ctx);
                if (hit >= 0) return hit;
                ctx = scope_around(ctx);
            }
            return -1;
        };
        for (size_t k = open_structs.size(); k-- > 0;) {
            const int hit = search_up(open_structs[k]);
            if (hit >= 0) return hit;
        }
        const int in_method = search_up(cur_class);
        if (in_method >= 0) return in_method;
        // At namespace scope ([namespace.qual], [basic.lookup.unqual]): the namespace written in front of the name
        // (okay::crypto::Sha256, also as a suffix: crypto::Sha256), else the namespace being read or the nearest one
        // around it.
        const std::string qual = at < tokens.size() && tokens[at].text == name ? tokens[at].qual : std::string();
        if (!qual.empty()) {
            const int q = struct_in_qual(name, qual, false);
            if (q >= 0) return q;
        }
        int best = -1;
        size_t best_len = 0;
        for (size_t i = 0; i < structs.size(); ++i) {
            if (structs[i].name != name || structs[i].parent >= 0) continue;
            const std::string& ns = structs[i].ns;
            const bool encloses = ns_encloses(ns, current_ns);
            if (encloses && (best < 0 || ns.size() > best_len)) {
                best = static_cast<int>(i);
                best_len = ns.size();
            }
        }
        if (best >= 0) return best;
        // A namespace named by a using-directive (or a using-declaration, read as one): `using js::Value;` (Round 33).
        for (size_t u = using_namespaces.size(); u-- > 0;)
            for (size_t i = 0; i < structs.size(); ++i)
                if (structs[i].name == name && structs[i].parent < 0 && ns_names(structs[i].ns, using_namespaces[u]))
                    return static_cast<int>(i);
        const int top = nested_in(-1);
        return top >= 0 ? top : first;
    }
    int size_of(const Type& type) const {
        if (type.is_ref) return 8;
        if (type.array_len >= 0) return type.array_len * size_of(peel_array(type));
        if (type.pointers > 0) return 8;
        if (type.base == 2) return 1;
        if (type.base == 4) return 2;
        if (type.base == 5) return 4;
        if (type.base == 6) return 8;
        if (type.base == 3 && type.struct_id >= 0 && type.struct_id < static_cast<int>(structs.size()))
            return structs[type.struct_id].size;
        if (type.base == 0) return 0;
        return type.wide ? 8 : 4;
    }
    int align_of(const Type& type) const {
        if (type.is_ref) return 8;
        if (type.array_len >= 0) return align_of(peel_array(type));
        if (type.pointers > 0) return 8;
        if (type.base == 2) return 1;
        if (type.base == 4) return 2;
        if (type.base == 5) return 4;
        if (type.base == 6) return 8;
        if (type.base == 3 && type.struct_id >= 0 && type.struct_id < static_cast<int>(structs.size()))
            return std::max(1, structs[type.struct_id].align);
        return type.wide ? 8 : 4;
    }
    bool fits_register(const Type& type) const {
        if (type.array_len >= 0 || type.pointers > 0) return true;
        const int size = size_of(type);
        return size == 1 || size == 2 || size == 4 || size == 8;
    }
    int local_seq = 0;  // locals declared so far, in the whole file (Local::seq)
    // Frame bytes given back by locals whose lifetimes ended (Round 45), per list of locals (one list per function being
    // read): [from, from + size) counted down from the frame pointer. A later local takes the first piece it fits in, so
    // locals and temporaries whose lifetimes do not overlap share stack bytes ([basic.stc.auto] 1: an automatic object
    // lasts until its block exits; [class.temporary] 4: a temporary until the end of its full-expression). Before,
    // every local and temporary had its own bytes for the whole function: tests/test_jobs.cpp's jobs that wait inside
    // jobs overflowed the 1 MB stack at FibJobs(14).
    struct FreeBytes {
        int from = 0;
        int size = 0;
    };
    struct FrameSpace {
        std::vector<FreeBytes> free;
        size_t count = 0;  // the list's length when this was last brought up to date
        int top = 0;       // the frame bytes the list takes (locals_extent)
        // Exception records no longer on the runtime's list, by size (eh_pool_of): a later record takes one. Kept per
        // function (Round 45; before, one list for the file, and a lambda body read inside a statement threw away the
        // enclosing function's free records).
        std::vector<std::string> records[3];
    };
    std::map<const std::vector<Local>*, FrameSpace> frame_space_{};
    // Above 0 while locals that must follow one another in the frame are placed (the elements of an initializer list's
    // array): each goes below the deepest local, not into given-back bytes.
    int place_contiguous_ = 0;
    FrameSpace& frame_space(const std::vector<Local>* locals) {
        FrameSpace& fs = frame_space_[locals];
        if (locals->empty() || fs.count != locals->size()) {
            // A new function's list (a list's address can be used again), or one shortened or grown elsewhere (a
            // speculative parse rolled back): no given-back bytes are trusted.
            fs.free.clear();
            for (std::vector<std::string>& pool : fs.records) pool.clear();
            fs.top = locals_extent(*locals);
            fs.count = locals->size();
        }
        return fs;
    }
    void place_local(std::vector<Local>* locals, Local local) {
        FrameSpace& fs = frame_space(locals);
        int align = align_of(local.type);
        int size = size_of(local.type);
        if (align < 1) align = 1;
        if (size < 1) size = 1;
        int end = -1;  // the local's deepest byte, counted down from the frame pointer (its offset is -end)
        for (size_t i = 0; i < fs.free.size() && end < 0 && place_contiguous_ == 0; ++i) {
            const FreeBytes piece = fs.free[i];
            const int e = (piece.from + size + align - 1) & ~(align - 1);
            if (e - size < piece.from || e > piece.from + piece.size) continue;
            end = e;
            fs.free.erase(fs.free.begin() + static_cast<std::ptrdiff_t>(i));
            if (e - size > piece.from) fs.free.push_back({piece.from, e - size - piece.from});
            if (e < piece.from + piece.size) fs.free.push_back({e, piece.from + piece.size - e});
        }
        if (end < 0) {
            const int aligned = (fs.top + align - 1) & ~(align - 1);
            end = aligned + size;
        }
        if (end > fs.top) fs.top = end;
        local.offset = -end;
        local.bytes = size;
        local.released = false;
        local.scope = scope_depth;
        local.seq = ++local_seq;
        locals->push_back(local);
        fs.count = locals->size();
    }
    // The local's lifetime has ended: its bytes can be given to a later local (Round 45). A static local has no frame
    // bytes; a local is given back once.
    void release_local(std::vector<Local>* locals, Local* local) {
        if (local->released || local->is_static || local->bytes <= 0) return;
        FrameSpace& fs = frame_space(locals);
        local->released = true;
        int from = -local->offset - local->bytes;
        int size = local->bytes;
        // Join it with the pieces next to it, so that a bigger local fits later.
        for (bool joined = true; joined;) {
            joined = false;
            for (size_t i = 0; i < fs.free.size(); ++i) {
                const FreeBytes piece = fs.free[i];
                if (piece.from + piece.size == from || from + size == piece.from) {
                    from = std::min(from, piece.from);
                    size += piece.size;
                    fs.free.erase(fs.free.begin() + static_cast<std::ptrdiff_t>(i));
                    joined = true;
                    break;
                }
            }
        }
        fs.free.push_back({from, size});
    }
    void release_named(std::vector<Local>* locals, const std::string& name) {
        if (locals == nullptr || name.empty()) return;
        for (size_t i = locals->size(); i-- > 0;)
            if ((*locals)[i].name == name) {
                release_local(locals, &(*locals)[i]);
                return;
            }
    }
    // The end of the block scope_depth (Round 45): its locals' bytes are given back, then the scope is left. Only the
    // natural end of a block calls this (a return or break inside it leaves the block in the generated code, but the
    // parser goes on reading the block's later statements, which still see its locals).
    void close_scope(std::vector<Local>* locals) {
        if (locals != nullptr)
            for (Local& l : *locals)
                if (l.scope == scope_depth && scope_depth != 0) release_local(locals, &l);
        pop_scope();
    }

    // After a class type: C::name, where name is a typedef or using declared in the class. While a
    // pattern is read, a name qualified by a template parameter cannot be deduced (tpat -2).
    // ISO/IEC 14882 [temp.res] (typename) and [temp.deduct.type] (non-deduced contexts).
    bool qualify(Type* t, bool must) {
        bool any = false;
        while (is(TColonColon) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent) {
            if (pat_values != nullptr && (t->tpat != -1 || (t->base >= 100 && t->pointers == 0))) {
                next();
                next();
                t->base = 3;
                t->struct_id = -1;
                t->tpat = -2;
                any = true;
                continue;
            }
            if (t->base == 3 && t->struct_id >= 0 && t->pointers == 0) {
                const StructDef& sd = structs[static_cast<size_t>(t->struct_id)];
                auto it = sd.tdefs.find(tokens[at + 1].text);
                if (it != sd.tdefs.end()) {
                    *t = it->second;
                    next();
                    next();
                    any = true;
                    continue;
                }
            }
            bool member_fn_named = false;  // Outer::name( is a call of a member function when Outer has one of that name
            if (t->base == 3 && t->struct_id >= 0 && t->pointers == 0)
                for (const Method& m : structs[static_cast<size_t>(t->struct_id)].methods)
                    if (m.name == tokens[at + 1].text) member_fn_named = true;
            if (t->base == 3 && t->struct_id >= 0 && t->pointers == 0 &&
                !(at + 2 < tokens.size() && tokens[at + 2].kind == TLParen && member_fn_named)) {
                // Character::Bone where Bone is a class nested in Character: that class, also when another namespace
                // has a type of the same name (HumanoidMotion::Bone, an enumeration; Round 29). Also before '(' when
                // Outer has no member function of that name (`new VM::Impl()`, Round 33).
                int nested = -1;
                for (size_t k = 0; k < structs.size(); ++k)
                    if (structs[k].parent == t->struct_id && structs[k].name == tokens[at + 1].text) nested = static_cast<int>(k);
                if (nested >= 0) {
                    t->struct_id = nested;
                    next();
                    next();
                    any = true;
                    continue;
                }
            }
            if (t->base == 3 && t->struct_id >= 0 && t->pointers == 0 && tokens[at + 1].kind == TIdent &&
                typedefs.find(tokens[at + 1].text) != typedefs.end() && find_struct(tokens[at + 1].text) < 0 &&
                !(at + 2 < tokens.size() && (tokens[at + 2].kind == TLParen || tokens[at + 2].kind == TColonColon))) {
                // Input::PadFamily: an enumeration (or typedef) declared in the class. Names of types are kept in one
                // table here, as for namespaces, so the class qualifier is dropped.
                *t = typedefs[tokens[at + 1].text];
                next();
                next();
                any = true;
                continue;
            }
            if (t->base == 3 && t->struct_id >= 0 && t->pointers == 0 && tokens[at + 1].kind == TIdent &&
                typedefs.find(tokens[at + 1].text) == typedefs.end()) {
                // Outer::Nested: nested classes are kept under their plain name.
                const int nested = find_struct(tokens[at + 1].text);
                if (nested >= 0 && nested != t->struct_id &&
                    !(at + 2 < tokens.size() && tokens[at + 2].kind == TLParen)) {
                    t->struct_id = nested;
                    next();
                    next();
                    any = true;
                    continue;
                }
            }
            break;
        }
        if (must && !any) {
            error = "typename names no member type";
            return false;
        }
        return true;
    }

    // A type with the qualifiers around it ([dcl.type.cv]): const T and T const are read and the
    // const is dropped (the type does not record it). The name to look for is after them.
    bool parse_type(Type* type, bool* imported, bool* exported) {
        bool lead_const = false;  // only kept for a member pointer's member type (`const int S::*`)
        while (accept(TConst)) lead_const = true;
        // const ::okay::Vec3&: a type named from the global namespace (see parse_stmt_inner).
        if (is(TColonColon) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent) next();
        // std::string(int, float) in function<std::string(int, float)>: the namespace names were kept because a '('
        // follows; where a type is read they are dropped here.
        // The qualifier goes on the type's name, as strip_namespace_qualifiers gives it (Round 34: `okay::http::Result(...)`
        // in a std::function was the last-declared `Result`, another namespace's enumeration).
        std::string kept_qual;
        while (is(TIdent) && namespaces.count(cur().text) > 0 && at + 2 < tokens.size() &&
               tokens[at + 1].kind == TColonColon && tokens[at + 2].kind == TIdent) {
            kept_qual += (kept_qual.empty() ? "" : "::") + cur().text;
            at += 2;
        }
        if (!kept_qual.empty() && !tokens[at].nsq && !(at + 1 < tokens.size() && tokens[at + 1].kind == TColonColon)) {
            tokens[at].nsq = true;
            tokens[at].qual = kept_qual;
        }
        if (!parse_type_core(type, imported, exported)) return false;
        while (accept(TConst)) lead_const = true;
        if (!memptr_suffix(type, lead_const)) return false;
        return true;
    }
    // After the type T: `C::*` makes it a pointer to a data member of C ([dcl.mptr]; Round 30): float VehicleTuning::*f,
    // const std::string UIFocusHint::*link, I Owner::*m in a template. `T (C::*f)(...)`, a pointer to a member function,
    // is not read.
    bool memptr_suffix(Type* type, bool member_const = false) {
        size_t k = at;
        bool found = false;
        while (k + 2 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TColonColon) {
            if (tokens[k + 2].kind == TStar) {
                found = true;
                break;
            }
            k += 2;
        }
        if (!found) return true;
        Type cls;
        bool imp = false;
        bool exp = false;
        if (!parse_type_core(&cls, &imp, &exp)) return false;
        if (!expect(TColonColon, "'::'") || !expect(TStar, "'*'")) return false;
        while (accept(TConst)) {
        }
        if (!(cls.base == 3 || cls.base >= 100) || cls.pointers != 0) {
            error = "a pointer to member needs a class";
            return false;
        }
        Type member = *type;
        member.is_ref = false;
        member.rref = false;
        if (member_const && member.pointers == 0) member.is_const = true;
        Type mp;
        mp.base = 1;
        mp.memptr = static_cast<int>(memptr_types().size());
        memptr_types().emplace_back(cls, member);
        *type = mp;
        return true;
    }
    bool parse_type_core(Type* type, bool* imported, bool* exported) {
        *imported = false;
        *exported = false;
        while (is(TDeclspec)) {
            next();
            if (!expect(TLParen, "'('")) return false;
            if (!is(TIdent)) {
                error = "expected dllimport or dllexport";
                return false;
            }
            if (cur().text == "dllimport") *imported = true;
            else if (cur().text == "dllexport") *exported = true;
            else if (cur().text == "noinline" || cur().text == "noreturn" || cur().text == "nothrow" ||
                     cur().text == "noalias" || cur().text == "restrict") {
                // Round 44 (AntiCheat/CheatSim.cpp's __declspec(noinline)): hints in Microsoft's "__declspec" page that
                // do not change what a correct program does. okay-cl takes them and does nothing more (its inliner only
                // copies a body into a caller, the function itself stays).
            } else {
                error = "unknown declspec " + cur().text;
                return false;
            }
            next();
            if (!expect(TRParen, "')'")) return false;
            // `__declspec(dllimport) const GLubyte* f(...)`: a cv-qualifier after the declspec (Round 34, our own
            // <GL/gl.h>); dropped like a leading const (parse_type).
            while (accept(TConst)) {
            }
        }
        bool saw = false;
        bool had_typename = false;
        if (is(TIdent) && cur().text == "typename") {
            next();
            had_typename = true;
        }
        type->base = 1;
        type->pointers = 0;
        type->array_len = -1;
        type->struct_id = -1;
        type->func_id = -1;
        type->tpat = -1;
        type->bits = -1;
        type->bit_off = 0;
        type->is_unsigned = false;
        type->is_const = false;
        type->is_bool = false;
        type->wide = false;
        type->deduce = 0;
        if (is(TIdent) && cur().text == "auto") {
            // A placeholder type ([dcl.spec.auto]); only a function's return type is read this way (auto variables are
            // read where they are declared). The type is int until the function's body tells.
            next();
            type->deduce = 1;
            return true;
        }
        if (is(TIdent) && cur().text == "decltype" && at + 3 < tokens.size() && tokens[at + 1].kind == TLParen &&
            tokens[at + 2].kind == TIdent && tokens[at + 2].text == "auto" && tokens[at + 3].kind == TRParen) {
            at += 4;
            type->deduce = 2;
            return true;
        }
        if (is(TIdent) && cur().text == "decltype" && at + 5 < tokens.size() && tokens[at + 1].kind == TLParen &&
            tokens[at + 2].kind == TIdent && tokens[at + 3].kind == TColonColon && tokens[at + 4].kind == TIdent &&
            tokens[at + 5].kind == TRParen) {
            // decltype(C::m) of a non-static data member, outside a member function ([expr.prim.id] 3: allowed in an
            // unevaluated operand; [dcl.type.decltype] 1.3: the member's declared type). OkayScriptVMInternal.hpp's
            // `using BuiltinTable = decltype(Runtime::builtins);` (Round 34).
            int sid = -1;
            auto td = typedefs.find(tokens[at + 2].text);
            if (td != typedefs.end() && td->second.base == 3 && td->second.pointers == 0 && !td->second.is_array())
                sid = td->second.struct_id;
            if (sid < 0) sid = find_struct(tokens[at + 2].text);
            if (sid >= 0) {
                const StructDef& d = structs[static_cast<size_t>(sid)];
                const int fi = find_field_named(d, tokens[at + 4].text);
                if (fi >= 0 && d.ref_members.count(tokens[at + 4].text) == 0) {
                    *type = d.fields[static_cast<size_t>(fi)].type;
                    type->is_ref = false;
                    type->rref = false;
                    at += 6;
                    return true;
                }
            }
        }
        if (is(TIdent) && cur().text == "decltype" && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen) {
            // decltype(expression) ([dcl.type.decltype]): the expression's type as okay-ms knows it. Own simplification:
            // a reference is not added for an lvalue in parentheses, and the expression is not evaluated (its code is
            // dropped; a lambda in it is still made).
            next();
            next();
            Node e;
            const std::vector<Node> keep_pre = stmt_pre;
            const std::vector<Temp> keep_temps = stmt_temps;
            if (!parse_expr(1, &e)) return false;
            stmt_pre = keep_pre;
            stmt_temps = keep_temps;
            if (!expect(TRParen, "')'")) return false;
            Type t;
            bool outer_found = false;
            if (e.kind == Node::Name && !local_visible(e.text))
                for (size_t li = lam_outer_locals_.size(); li-- > 0 && !outer_found;) {
                    const std::vector<Local>* outer = lam_outer_locals_[li];
                    if (outer == nullptr) continue;
                    for (size_t k = outer->size(); k-- > 0;)
                        if ((*outer)[k].name == e.text) {
                            t = (*outer)[k].type;
                            outer_found = true;
                            break;
                        }
                }
            if (!outer_found && !static_type(e, &t)) {
                error = "decltype of an expression whose type is not known";
                return false;
            }
            t.is_ref = false;
            t.rref = false;
            *type = t;
            return true;
        }
        if (is(TStruct) || is(TUnion)) {
            const bool as_union = is(TUnion);
            const bool as_class = is(TStruct) && cur().text == "class";
            next();
            std::string class_uuid;
            while (true) {
                if (is(TIdent) && cur().text == "alignas") {
                    // struct alignas(std::max_align_t) Chunk { ... } (Memory.hpp; Round 39): for the class read next.
                    int a = 0;
                    if (!parse_alignas(&a)) return false;
                    next_class_align_ = a;
                } else if (is(TDeclspec)) {
                    // struct __declspec(uuid("...")) __declspec(novtable) IFoo : IUnknown (Microsoft's "uuid" and
                    // "novtable" declspec pages): the class's interface identifier, read by __uuidof; novtable only
                    // lets a compiler leave out a table, so it changes nothing here.
                    if (!parse_class_declspec(&class_uuid)) return false;
                } else {
                    break;
                }
            }
            std::string name;
            if (is(TIdent)) {
                name = cur().text;
                next();
            }
            if (!class_uuid.empty() && !name.empty()) class_uuids_[name] = class_uuid;
            // struct Outer::Inner { ... }; at namespace scope: the definition of a class declared in Outer ([class.nest]
            // 3). It is read as if inside Outer (its parent), so it completes Outer's declaration of Inner.
            int defined_in = -1;
            if (!name.empty() && is(TColonColon) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent &&
                (tokens[at + 2].kind == TLBrace || tokens[at + 2].kind == TColon) && find_struct(name) >= 0) {
                defined_in = find_struct(name);
                next();
                name = cur().text;
                next();
            }
            // Outer's member types (typedef and using names) are names inside Inner's body too ([class.nest] 1).
            struct OuterOpen {
                Parser& p;
                bool pushed;
                TdefSaves shadowed;
                ~OuterOpen() {
                    if (pushed) p.open_structs.pop_back();
                    p.unbind_class_tdefs(shadowed);
                }
            } outer_open{*this, defined_in >= 0, {}};
            if (defined_in >= 0) {
                open_structs.push_back(defined_in);
                outer_open.shadowed = bind_class_tdefs(defined_in);
            }
            // The base classes ([class.derived] 1): one or more, each with an optional access word; with several,
            // each base is its own subobject (Round 29, [class.mi]).
            std::vector<int> base_ids;
            std::vector<bool> base_virt;  // `virtual` written for the base (Round 40)
            if (accept(TColon)) {
                while (true) {
                    bool virt = false;
                    while (is(TIdent) && (cur().text == "public" || cur().text == "private" ||
                                          cur().text == "protected" || cur().text == "virtual")) {
                        if (cur().text == "virtual") virt = true;
                        next();
                    }
                    int base_id = -1;
                    if (is(TIdent) && (is_template_name_at(at) || (typedefs.count(cur().text) > 0 &&
                                                                     find_struct(cur().text) < 0) ||
                                       (at + 1 < tokens.size() && tokens[at + 1].kind == TColonColon))) {
                        // class X : public Base<X> ([class.derived], [temp.names]): a base named by a template-id, a
                        // typedef or a qualified name. X is declared (incomplete) first, so the base's arguments may name
                        // it (CRTP).
                        if (!name.empty() && find_struct(name) < 0) {
                            StructDef fwd;
                            fwd.name = name;
                            fwd.incomplete = true;
                            fwd.ns = current_ns;
                            if (!open_structs.empty()) {  // class X; inside a class (decorated Inner@Outer, Round 33)
                                fwd.parent = open_structs.back();
                                fwd.sym_name = name + "@" + structs[static_cast<size_t>(fwd.parent)].symname();
                            } else {
                                ns_dup_name(&fwd);
                            }
                            fwd.cxx = true;
                            fwd.is_class = as_class;
                            fwd.is_union = as_union;
                            structs.push_back(fwd);
                        }
                        Type bt;
                        bool imp = false;
                        bool exp = false;
                        if (!parse_type(&bt, &imp, &exp)) return false;
                        if (bt.base != 3 || bt.pointers != 0 || bt.struct_id < 0) {
                            error = "expected a base class";
                            return false;
                        }
                        base_id = bt.struct_id;
                    } else {
                        if (!is(TIdent) || find_struct(cur().text) < 0) {
                            error = "expected a base class";
                            return false;
                        }
                        base_id = find_struct(cur().text);
                        next();
                    }
                    base_ids.push_back(base_id);
                    base_virt.push_back(virt);
                    if (!accept(TComma)) break;
                }
                if (!is(TLBrace)) {
                    error = "expected '{' after the base classes";
                    return false;
                }
            }
            if (is(TLBrace)) {
                int id = -1;
                if (!parse_struct_body(as_union, name, &id, as_class, base_ids, base_virt)) return false;
                type->base = 3;
                type->struct_id = id;
                return true;
            }
            if (name.empty()) {
                error = "expected a struct name";
                return false;
            }
            int id = find_struct(name);
            if (is(TSemi) && (!open_structs.empty() || cur_locals == nullptr)) {
                // `struct Impl;` declares a class of the scope it is written in ([dcl.type.elab] 2): that scope's own class
                // of the name if it has one, else a new one, even when another class or namespace has one (Round 33:
                // Runtime's Impl was taken for JavaScriptVM's, and okay::script's ArrayObj for js's).
                const int scope_parent = open_structs.empty() ? -1 : open_structs.back();
                id = -1;
                for (size_t k = 0; k < structs.size(); ++k)
                    if (structs[k].name == name && structs[k].parent == scope_parent &&
                        (scope_parent >= 0 || structs[k].ns == current_ns))
                        id = static_cast<int>(k);
            }
            if (id < 0) {
                // class X; or struct X *p; before X is defined: an incomplete class, completed by its definition later.
                StructDef fwd;
                fwd.name = name;
                fwd.incomplete = true;
                fwd.ns = current_ns;
                // `class Camera* cam` in a member declaration (not `class X;`) declares X in the namespace around the
                // class ([dcl.type.elab] 2.2, [basic.scope.pdecl] 7; Round 33: Character.hpp's FinishTwoHands made a
                // nested Character::Camera that was never defined, and `Camera* cam` in Character's members found it).
                if (!open_structs.empty() && is(TSemi)) {
                    // class X; inside a class: decorated Inner@Outer already, as its definition will be (Round 33: two
                    // declared nested classes of one name, Runtime::Impl and JavaScriptVM::Impl, were both "Impl", so
                    // unique_ptr<Impl> of one was the instance of the other).
                    fwd.parent = open_structs.back();
                    fwd.sym_name = name + "@" + structs[static_cast<size_t>(fwd.parent)].symname();
                } else {
                    ns_dup_name(&fwd);
                }
                fwd.cxx = true;
                fwd.is_class = as_class;
                fwd.is_union = as_union;
                structs.push_back(fwd);
                id = static_cast<int>(structs.size()) - 1;
                if (fwd.parent < 0) rebind_ns_types();
            }
            type->base = 3;
            type->struct_id = id;
            return true;
        }
        if (is(TEnum)) {
            next();
            if (is(TIdent) && tokens[at + 1].kind != TLBrace) {
                next();
                type->base = 1;
                return true;
            }
            if (is(TIdent)) {
                // The enumeration's name is a type name too, as in C++ ([dcl.enum]); its values are int.
                Type enum_type;
                enum_type.base = 1;
                enum_type.enum_id = static_cast<int>(enum_names().size());
                enum_names().push_back(cur().text);
                {
                    EnumDecl ed;
                    ed.name = cur().text;
                    ed.type = enum_type;
                    const auto old = typedefs.find(ed.name);
                    ed.had = old != typedefs.end();
                    if (ed.had) ed.old = old->second;
                    ed.nest = struct_nest;
                    enum_types_declared.push_back(ed);
                }
                // At namespace scope the name is kept with its namespace, as a typedef's is (Round 37: okay::bindings'
                // `enum class Result` replaced okay::automation's struct Result in every namespace after it; Automation.cpp,
                // "expected ';'" at `Result Result::Fail(...)`).
                if (struct_nest == 0 && cur_locals == nullptr) declare_ns_typedef(cur().text, enum_type);
                else typedefs[cur().text] = enum_type;
                if (struct_nest == 0) enum_ns_[enum_type.enum_id] = current_ns;
                cur_enum_id = enum_type.enum_id;
                next();
            }
            const bool enum_ok = parse_enum_body();
            cur_enum_id = -1;
            if (!enum_ok) return false;
            type->base = 1;
            return true;
        }
        if (is_template_name_at(at) && pat_values != nullptr && cur().text == "void_t__alias" && at + 1 < tokens.size() &&
            tokens[at + 1].kind == TLt) {
            // std::void_t<...> in a specialization's pattern: it is void, and its arguments are checked when the
            // pattern is matched (ClassSpec::checks). They are not read here, where the parameters are only markers.
            next();
            const size_t open = at;
            int angle = 0;
            int parens = 0;
            for (; at < tokens.size() && !is(TEnd); ++at) {
                const Tok k = cur().kind;
                if (k == TLParen || k == TLBrack) ++parens;
                else if (k == TRParen || k == TRBrack) --parens;
                else if (parens == 0 && k == TLt) ++angle;
                else if (parens == 0 && k == TGt && --angle == 0) break;
            }
            if (!is(TGt)) {
                error = "expected '>'";
                return false;
            }
            pat_checks.push_back({open + 1, at});
            next();
            if (is(TColonColon) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent && tokens[at + 1].text == "type")
                at += 2;
            type->base = 0;
            return true;
        }
        if (is_template_name_at(at)) {
            const std::string tname = cur().text;
            next();
            std::vector<TArg> targs;
            if (!parse_template_args(class_templates[tname], &targs, false)) return false;
            if (pat_values != nullptr) {
                // Reading a pattern: keep the name and the arguments, make no instance.
                TPat pattern;
                pattern.name = tname;
                pattern.args = std::move(targs);
                tpats.push_back(std::move(pattern));
                type->base = 3;
                type->struct_id = -1;
                type->tpat = static_cast<int>(tpats.size()) - 1;
                return qualify(type, had_typename);
            }
            if (!instantiate_class(tname, targs, type)) return false;
            return qualify(type, had_typename);
        }
        if (is(TIdent) && cur().nsq && nested_class_in_scope(cur().text) < 0) {
            // script::Value beside js::Value (Round 33): the declaration in the namespace written.
            const int q = qualified_ns_type(cur().text, cur().qual);
            if (q >= 0) {
                const NsTypeDecl& d = ns_types_[cur().text][static_cast<size_t>(q)];
                if (d.is_class) {
                    type->base = 3;
                    type->struct_id = d.struct_id;
                } else {
                    *type = d.type;
                }
                next();
                return qualify(type, had_typename);
            }
        }
        if (is(TIdent) && typedefs.find(cur().text) != typedefs.end() && nested_class_in_scope(cur().text) < 0) {
            const int cls = enum_name_loses(cur().text);
            if (cls >= 0) {
                type->base = 3;
                type->struct_id = cls;
            } else {
                *type = typedefs[cur().text];
            }
            next();
            return qualify(type, had_typename);
        }
        if (is(TIdent) && nested_class_in_scope(cur().text) >= 0) {
            // State inside AnimStateMachine, which has a nested class State, while another class's enumeration State is
            // in the one table of type names: the nested class ([basic.lookup.unqual] 8; Round 29).
            type->base = 3;
            type->struct_id = nested_class_in_scope(cur().text);
            next();
            return qualify(type, had_typename);
        }
        if (is_class_name()) {
            type->base = 3;
            type->struct_id = find_struct(cur().text);
            next();
            return qualify(type, had_typename);
        }
        bool unsign = false;
        bool sign = false;
        int longs = 0;
        bool int64_word = false;
        while (is(TUnsigned) || is(TSigned) || is(TLong) || is(TShort) || is(TInt) || is(TVoid) || is(TChar) ||
               is(TFloat) || is(TDouble) || (is(TIdent) && (cur().text == "__int64" || cur().text == "__int32"))) {
            if (is(TIdent)) {
                // __int64 is long long and __int32 is int (the Microsoft spellings).
                if (cur().text == "__int64") int64_word = true;
                saw = true;
                next();
                continue;
            }
            if (is(TLong)) ++longs;
            if (is(TVoid)) type->base = 0;
            else if (is(TChar)) type->base = 2;
            else if (is(TShort)) type->base = 4;
            else if (is(TFloat)) type->base = 5;
            else if (is(TDouble)) type->base = 6;
            else if (is(TInt) || is(TLong)) {
                if (type->base != 2 && type->base != 4) type->base = 1;
            }
            if (is(TUnsigned)) unsign = true;
            if (is(TSigned)) sign = true;
            saw = true;
            next();
        }
        type->is_unsigned = unsign && !sign;
        if ((longs >= 2 || int64_word) && type->base == 1) type->wide = true;
        if (longs == 1 && !int64_word && type->base == 1) type->long_word = true;
        if (sign && type->base == 2) type->signed_char = true;
        if (!saw) {
            error = "expected a type";
            return false;
        }
        return true;
    }

    bool parse_enum_body() {
        if (!expect(TLBrace, "'{'")) return false;
        uint64_t next_value = 0;
        if (is(TRBrace)) return expect(TRBrace, "'}'");
        while (!is(TEnd)) {
            if (!is(TIdent)) {
                error = "expected an enumerator";
                return false;
            }
            const std::string name = cur().text;
            next();
            if (accept(TAssign)) {
                if (!parse_const(&next_value, "an enumerator value")) return false;
            }
            enum_values[name] = next_value;
            if (cur_enum_id >= 0) enum_by_id[{cur_enum_id, name}] = next_value;
            if (cur_enum_id >= 0) enum_of[name] = cur_enum_id;
            else enum_of.erase(name);
            enums_declared.push_back(name);  // the class being read gets it as a member (parse_struct_body)
            ++next_value;
            if (!accept(TComma)) break;
            if (is(TRBrace)) break;
        }
        return expect(TRBrace, "'}'");
    }

    struct Declarator {
        std::string name;
        Type type{};
        bool is_function = false;
        bool vararg = false;
        std::vector<Type> params;
        std::vector<std::string> param_names;
        std::vector<Node> param_defaults;
    };

    // Default arguments ([dcl.fct.default]): defaults[i] is a real expression only when parameter i has one.
    static bool has_default(const std::vector<Node>& defaults, size_t i) {
        return i < defaults.size() && !(defaults[i].kind == Node::Block && defaults[i].text.empty());
    }
    // How many leading parameters have no default: the fewest arguments a call needs.
    static size_t required_args(const std::vector<Node>& defaults, size_t nparams) {
        for (size_t i = 0; i < nparams; ++i)
            if (has_default(defaults, i)) return i;
        return nparams;
    }
    // The same for a free function: a declaration may give a default that a later definition leaves out.
    bool pad_func_defaults(const std::string& name, std::vector<Node>* args) {
        size_t nparams = 0;
        bool seen = false;
        for (const FuncDecl& f : funcs)
            if (f.name == name) {
                nparams = f.params.size();
                seen = true;
                break;
            }
        if (!seen || args->size() >= nparams) return true;
        std::vector<Node> merged;
        for (const FuncDecl& f : funcs) {
            if (f.name != name) continue;
            for (size_t i = 0; i < f.defaults.size(); ++i) {
                if (!has_default(f.defaults, i)) continue;
                if (merged.size() <= i) merged.resize(i + 1);
                if (!has_default(merged, i)) merged[i] = f.defaults[i];
            }
        }
        return pad_defaults(merged, nparams, args);
    }
    // Appends the default of every parameter a call left out. Returns false (with an error) if one has none.
    bool pad_defaults(const std::vector<Node>& defaults, size_t nparams, std::vector<Node>* args) {
        while (args->size() < nparams) {
            if (!has_default(defaults, args->size())) {
                error = "too few arguments";
                return false;
            }
            const Node& d = defaults[args->size()];
            if (d.kind == Node::Block && d.text == "tokdefm" && d.kids.size() == 2) {
                const int owner = static_cast<int>(d.kids[0].number) - 1;
                bool member = false;
                if (owner >= 0 && owner < static_cast<int>(structs.size()))
                    for (const Method& om : structs[static_cast<size_t>(owner)].methods)
                        if (om.name == tokens[static_cast<size_t>(d.number)].text && om.is_static) member = true;
                if (!member) {
                    args->push_back(d.kids[1]);
                    continue;
                }
                const size_t saved = at;
                const int saved_class = cur_class;
                at = static_cast<size_t>(d.number);
                TdefSaves bound = bind_class_tdefs(owner);
                open_structs.push_back(owner);
                cur_class = owner;
                Node made;
                const bool ok = parse_expr(1, &made);
                cur_class = saved_class;
                open_structs.pop_back();
                unbind_class_tdefs(bound);
                at = saved;
                if (!ok) return false;
                args->push_back(std::move(made));
                continue;
            }
            if (d.kind == Node::Block && d.text == "tokdef") {
                const size_t saved = at;
                at = static_cast<size_t>(d.number);
                const int owner = d.kids.empty() ? -1 : static_cast<int>(d.kids[0].number) - 1;
                TdefSaves bound;
                if (owner >= 0) {
                    bound = bind_class_tdefs(owner);
                    open_structs.push_back(owner);
                }
                Node made;
                const bool ok = tokens[at].kind == TLBrace ? braced_temp(d.type.struct_id, &made) : parse_expr(1, &made);
                if (owner >= 0) {
                    open_structs.pop_back();
                    unbind_class_tdefs(bound);
                }
                at = saved;
                if (!ok) return false;
                args->push_back(std::move(made));
            } else {
                args->push_back(d);
            }
        }
        return true;
    }

    bool add_dim(Type* type, int length) {
        if (type->array_len < 0) type->array_len = length;
        else type->more.push_back(length);
        return true;
    }
    // A constant expression ([expr.const]): read as a conditional-expression and folded by the parser.
    bool parse_const(uint64_t* value, const char* what) {
        Node n;
        if (!parse_expr(2, &n)) return false;
        if (n.kind != Node::IntLit || n.type.base >= 5) {
            error = std::string("expected ") + what;
            return false;
        }
        *value = n.number;
        return true;
    }
    // [] is read as length 0 ("unsized"): the initializer gives the length (fix_unsized), a
    // parameter becomes a pointer, anything else is an error where it is used.
    bool parse_brackets(Type* type) {
        while (accept(TLBrack)) {
            int length = 0;
            uint64_t folded = 0;
            if (is(TRBrack)) {
                if (type->array_len >= 0) {
                    error = "only the first array length may be left out";
                    return false;
                }
            } else if (pat_values != nullptr && is(TIdent) && pat_values->count(cur().text) > 0 && at + 1 < tokens.size() &&
                       tokens[at + 1].kind == TRBrack && type->array_len < 0) {
                type->len_marker = static_cast<int>(pat_values->at(cur().text));  // T (&a)[N] in a pattern
                next();
            } else {
                if (!parse_const(&folded, "an array length")) return false;  // numbers, enumerators, template values
            }
            length = static_cast<int>(folded);
            if (!expect(TRBrack, "']'")) return false;
            if (!add_dim(type, length)) return false;
        }
        return true;
    }
    // T a[] = {...}; and char s[] = "..."; the length comes from the initializer ([dcl.array]).
    bool fix_unsized(Type* type, const Node& init) {
        if (type->array_len != 0) return true;
        if (init.kind == Node::Block && init.text == "init") type->array_len = static_cast<int>(init.kids.size());
        else if (init.kind == Node::StringLit && type->base == 2 && type->pointers == 0)
            type->array_len = static_cast<int>(init.text.size()) + 1;
        else {
            error = "an array without a length needs an initializer list";
            return false;
        }
        return true;
    }
    // Brace elision ([dcl.init.aggr]): in `std::array<int, 4> a = {1, 2, 3, 4};` the list names the elements of the
    // array inside the struct, not the struct's one member. Returns the list written with every level braced.
    bool is_aggregate_type(const Type& t) const {
        if (t.is_ref || t.pointers > 0) return false;
        if (t.is_array()) return true;
        return t.base == 3 && t.struct_id >= 0 && !structs[static_cast<size_t>(t.struct_id)].is_union &&
               !class_needs_ctor(structs[static_cast<size_t>(t.struct_id)]);
    }
    // The types an aggregate's braced list names in order ([dcl.init.aggr] 3): each element of an array, or each
    // member of a class but its table pointer.
    std::vector<Type> aggregate_parts(const Type& t) const {
        std::vector<Type> parts;
        if (t.is_array()) {
            const Type elem = peel_array(t);
            for (int i = 0; i < t.array_len; ++i) parts.push_back(elem);
        } else {
            for (const Field& f : structs[static_cast<size_t>(t.struct_id)].fields)
                if (f.name.compare(0, 6, "__vptr") != 0) parts.push_back(f.type);
        }
        return parts;
    }
    // An initializer that is already an object of the class `part` (a variable, or a call returning one) initializes
    // that element or member itself; braces are elided only for one that is not ([dcl.init.aggr] 4.2, 16). Round 38:
    // `std::array<Vec3, 3> t = {P(i), P(j), P(k)}` put P(i) into the first Vec3's x and P(j) into its y.
    bool same_class_value(const Type& part, const Node& item) const {
        if (!(part.base == 3 && part.pointers == 0 && !part.is_array() && part.struct_id >= 0)) return false;
        Type it;
        if (!static_type(item, &it)) return false;
        return it.base == 3 && it.pointers == 0 && !it.is_array() && it.struct_id == part.struct_id;
    }
    Node fill_aggregate(const Type& t, const std::vector<Node>& items, size_t* pos) const {
        Node list;
        list.kind = Node::Block;
        list.text = "init";
        list.number = 7;  // already regular
        const std::vector<Type> parts = aggregate_parts(t);
        for (const Type& part : parts) {
            if (*pos >= items.size()) break;
            const Node& item = items[*pos];
            const bool braced = item.kind == Node::Block && item.text == "init";
            if (braced) {
                ++*pos;
                list.kids.push_back(is_aggregate_type(part) ? elide_braces(part, item) : item);
            } else if (is_aggregate_type(part) && item.kind != Node::StringLit && !same_class_value(part, item)) {
                list.kids.push_back(fill_aggregate(part, items, pos));
            } else {
                list.kids.push_back(item);
                ++*pos;
            }
        }
        return list;
    }
    Node elide_braces(const Type& t, const Node& list) const {
        if (list.number == 7 || !is_aggregate_type(t)) return list;
        size_t pos = 0;
        return fill_aggregate(t, list.kids, &pos);
    }
    bool parse_init(Node* out);
    bool flatten_init(const Type& type, const Node& node, std::vector<uint8_t>* bytes, int at);
    void memptr_null_bytes(const Type& type, std::vector<uint8_t>* bytes, int at) const;
    int conv_depth = 0;
    // The enumeration being read and, for each enumerator of a named enumeration, its enum_id: an enumerator's type is
    // its enumeration ([dcl.enum] 5), so a template deduces the enumeration from it.
    int cur_enum_id = -1;
    std::map<std::string, int> enum_of{};
    // Each enumeration's own enumerators (Round 39): (its index in enum_names(), the enumerator as enum_values keys it)
    // to the value. The flat tables keep only the last of two enumerations of one name (A::Stance and B::Stance);
    // a name reached through a type (`S::Crouch` with `using S = typename T::Stance;`) reads this one.
    std::map<std::pair<int, std::string>, uint64_t> enum_by_id{};
    int enum_id_of(const std::string& name) const {
        const auto it = enum_of.find(name);
        return it == enum_of.end() ? -1 : it->second;
    }
    // A call through a function pointer of type fpt: the arguments from index `first` are bound as for a direct call
    // (a reference parameter gets an address, a temporary or a converted value).
    bool adjust_fp_args(const Type& fpt, std::vector<Node>* args, size_t first) {
        if (fpt.func_id < 0 || fpt.func_id >= static_cast<int>(func_types.size())) return true;
        const std::vector<Type> params = func_types[static_cast<size_t>(fpt.func_id)].params;
        return adjust_args(params, args, first);
    }
    // A call through a pointer to a function that returns a reference: the call gives an address, read through.
    void fp_reference_result(const Type& fpt, Node* call) {
        if (fpt.func_id < 0 || fpt.func_id >= static_cast<int>(func_types.size())) return;
        FuncType& ft = func_types[static_cast<size_t>(fpt.func_id)];
        if (!ft.ret.is_ref) return;
        const bool rref = ft.ret.rref;
        call->type = ft.ret;
        *call = reference_result(std::move(*call), true, rref);
    }
    // A name an unqualified call can name here (Round 45): a function declared so far, a global (a pointer to a function
    // or an object with operator()), or one of the names the code generator knows itself.
    bool declared_callee(const std::string& name) const {
        if (first_func(name) != nullptr) return true;
        for (const Global& g : globals)
            if (g.name == name) return true;
        return name == "va_start" || name == "va_end" || name == "va_arg" || name == "__okay_setjmp" ||
               name == "__okay_longjmp" || name.compare(0, 2, "__") == 0 || name.compare(0, 12, "_Interlocked") == 0 ||
               name == "_xgetbv";
    }
    // A name that is a function (and not a local or global variable).
    bool names_function(const std::string& name) const {
        if (local_visible(name)) return false;
        for (const Global& g : globals)
            if (g.name == name) return false;
        return first_func(name) != nullptr;
    }
    // The first function of this internal name, or null (Round 33: an index instead of a scan of every function at each
    // name the parser reads; a heavy engine file spent most of its two and a half minutes in those scans). The index
    // follows `funcs` as it grows; when entries were removed or replaced it is built again.
    mutable std::unordered_map<std::string, size_t> func_index_{};
    mutable size_t func_index_size_ = 0;
    mutable std::string func_index_last_{};
    void sync_func_index() const {
        if (func_index_size_ == funcs.size() && (funcs.empty() || funcs.back().name == func_index_last_)) return;
        const bool grown = func_index_size_ > 0 && funcs.size() > func_index_size_ &&
                           funcs[func_index_size_ - 1].name == func_index_last_;
        if (!grown) {
            func_index_.clear();
            func_index_size_ = 0;
        }
        for (size_t i = func_index_size_; i < funcs.size(); ++i) func_index_.emplace(funcs[i].name, i);
        func_index_size_ = funcs.size();
        func_index_last_ = funcs.empty() ? std::string() : funcs.back().name;
    }
    const FuncDecl* first_func(const std::string& name) const {
        for (int attempt = 0; attempt < 2; ++attempt) {
            sync_func_index();
            const auto it = func_index_.find(name);
            if (it == func_index_.end()) return nullptr;
            if (it->second < funcs.size() && funcs[it->second].name == name) return &funcs[it->second];
            func_index_size_ = 0;  // stale (an entry was removed): build again
            func_index_last_.clear();
            func_index_.clear();
        }
        return nullptr;
    }
    // Members of class template instances whose bodies did not compile, with the error: a call of one is an error.
    std::map<std::string, std::string> unusable_members{};
    bool find_unusable_call(const Node& n, std::string* which) const {
        if (n.kind == Node::Call && unusable_members.count(n.text) > 0) {
            *which = n.text;
            return true;
        }
        for (const Node& k : n.kids)
            if (find_unusable_call(k, which)) return true;
        return false;
    }
    // Every enumerator name in the order read; a class body takes the ones declared inside it as members.
    std::vector<std::string> enums_declared{};
    // The named enumerations declared so far, with their types: the class being read keeps those of its body as member
    // types (StructDef::tdefs), so HealthWatch::Event finds the class's enumeration though a class Event exists
    // elsewhere, also in a member defined outside the class (Round 30).
    struct EnumDecl {
        std::string name;
        Type type{};
        bool had = false;  // the type-name table had this name before (put back at the end of the class)
        Type old{};
        int nest = 0;      // struct_nest where it was declared
    };
    std::vector<EnumDecl> enum_types_declared{};
    // The parts of a static initializer that are not constants, while flatten_init runs (see dyn_leaf_stmts).
    std::vector<DynLeaf>* dyn_leaves = nullptr;
    bool static_guard_block(const std::string& symbol, Node* then_block);
    void finish_static_guard(Node* then_block, Node init_stmt, const std::string& symbol, Node* out);

    bool parse_param_list(Declarator* out) {
        if (is(TVoid) && at + 1 < tokens.size() && tokens[at + 1].kind == TRParen) {
            next();
            next();
            return true;
        }
        if (is(TRParen)) {
            next();
            return true;
        }
        do {
            if (accept(TEllipsis)) {
                out->vararg = true;
                break;
            }
            Type pt;
            bool imp = false;
            bool exp = false;
            bool lead_const = accept(TConst);
            const std::string type_name = is(TIdent) ? cur().text : std::string();
            if (!parse_type(&pt, &imp, &exp)) return false;
            if (accept(TConst)) lead_const = true;
            pt.pconst = lead_const;
            {
                // R& (*f)(A): the '*' and '&' before the parenthesis belong to the return type.
                size_t k = at;
                while (k < tokens.size() && (tokens[k].kind == TStar || tokens[k].kind == TAmp || tokens[k].kind == TAndAnd)) ++k;
                if (k > at && k + 1 < tokens.size() && tokens[k].kind == TLParen && tokens[k + 1].kind == TStar) {
                    while (at < k) {
                        if (is(TStar)) ++pt.pointers;
                        else pt.is_ref = true;
                        next();
                    }
                }
            }
            if (memfn_declarator_ahead()) {
                // void (Component::*fn)(const Collision2D&) as a parameter (Physics2D.cpp; Round 31).
                std::string pname;
                Type mt;
                if (!parse_memfn_declarator(pt, &pname, &mt)) return false;
                out->params.push_back(mt);
                out->param_names.push_back(pname);
                continue;
            }
            if (is(TLParen) && at + 3 < tokens.size() && tokens[at + 1].kind == TAmp && tokens[at + 2].kind == TIdent &&
                tokens[at + 3].kind == TRParen && at + 4 < tokens.size() && tokens[at + 4].kind == TLBrack) {
                // T (&a)[N] and T (&a)[M][N]: a reference to an array ([dcl.ref], [dcl.array]; MdlReader.cpp's
                // `const T (&v)[3]`, UVUnwrap.cpp's `const double (&m)[3][3]`; Round 35). Held as a reference to the
                // array, as `T a[M][N]` below: a[i] reads through the address the caller passed.
                next();
                next();
                const std::string pname = cur().text;
                next();
                next();
                if (!parse_brackets(&pt)) return false;
                pt.is_ref = true;
                out->params.push_back(pt);
                out->param_names.push_back(pname);
                continue;
            }
            if (is(TLParen) && at + 1 < tokens.size() && tokens[at + 1].kind == TStar) {
                next();
                int stars = 0;
                while (accept(TStar)) ++stars;
                std::string pname;
                if (!is(TIdent)) {
                    error = "expected a name";
                    return false;
                }
                pname = cur().text;
                next();
                if (!expect(TRParen, "')'")) return false;
                if (is(TLBrack)) {
                    // T (*p)[N]: a pointer to an array of N ([dcl.fct] 5; Round 39: a real pointer, before it was held
                    // as a reference to the array).
                    if (!read_pointer_to_array(stars, &pt)) return false;
                    out->params.push_back(pt);
                    out->param_names.push_back(pname);
                    continue;
                }
                if (!expect(TLParen, "'('")) return false;
                Declarator fp;
                if (!parse_param_list(&fp)) return false;
                FuncType ft;
                ft.ret = pt;
                ft.params = fp.params;
                ft.vararg = fp.vararg;
                pt.is_ref = false;  // a reference result is in ft.ret; the parameter itself is a pointer
                pt.rref = false;
                pt.pointers += stars;
                pt.func_id = static_cast<int>(func_types.size());
                func_types.push_back(ft);
                out->params.push_back(pt);
                out->param_names.push_back(pname);
                continue;
            }
            while (accept(TStar)) ++pt.pointers;
            if (accept(TAmp)) pt.is_ref = true;
            else if (accept(TAndAnd)) {
                pt.is_ref = true;
                if (pt.pointers == 0) pt.rref = true;
            }
            if (is(TEllipsis) && !type_name.empty()) {
                // Rest... rest: a function parameter pack ([temp.variadic]).
                next();
                std::string pack_name;
                if (is(TIdent)) {
                    pack_name = cur().text;
                    next();
                }
                auto tp = type_packs.find(type_name);
                if (tp == type_packs.end()) {
                    pt.pack = true;  // reading the template's parameter types: one entry stands for them all
                    out->params.push_back(pt);
                    out->param_names.push_back(pack_name);
                    continue;
                }
                std::vector<std::string> names;
                for (size_t k = 0; k < tp->second.size(); ++k) {
                    Type elem = tp->second[k];
                    elem.pointers += pt.pointers;
                    if (pt.is_ref) elem.is_ref = true;
                    if (pt.is_const) elem.is_const = true;
                    out->params.push_back(elem);
                    names.push_back(pack_name + "#" + std::to_string(k));
                    out->param_names.push_back(names.back());
                }
                if (!pack_name.empty()) param_packs[pack_name] = names;
                continue;
            }
            std::string pname;
            if (is(TIdent)) {
                pname = cur().text;
                next();
            }
            if (!parse_brackets(&pt)) return false;
            if (pt.array_len >= 0 && pt.more.empty()) {  // T a[] and T a[16] as a parameter are T *a ([dcl.fct])
                pt.array_len = -1;
                ++pt.pointers;
            } else if (pt.array_len >= 0 && pt.pointers == 0 && pt.pdims.empty()) {
                // T a[][N] (and T a[M][N]) as a parameter is T (*a)[N] ([dcl.fct] 5): the argument is the address of the
                // first row (Round 39: a real pointer to an array; Round 32 held it as a reference to the array, so it
                // could not be moved and sizeof(a) was not that of a pointer).
                pt = array_decay(pt);
            } else if (pt.array_len >= 0) {
                pt.array_len = 0;  // an array of pointers of more than one dimension: a reference to the array, as before
                pt.is_ref = true;
            }
            const size_t param_index = out->params.size();
            if (accept(TAssign)) {
                // A default argument: read where it is declared, so its names mean what they mean here.
                Node def_expr;
                // (A class-template type read as a pattern, `const std::vector<T>& v = {}`, has no class yet: tpat.)
                if ((is(TLBrace) && pt.base == 3 && pt.pointers == 0 && (pt.struct_id >= 0 || pt.tpat >= 0)) ||
                    (is(TIdent) && [&]() {
                         // A class named directly, or through a typedef of a class, maybe qualified (`std::string()`,
                         // where string is a typedef of basic_string<char>; Round 31, SaveFramework.hpp's SaveWriter).
                         size_t k = at;
                         while (k + 2 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TColonColon &&
                                tokens[k + 2].kind == TIdent)
                             k += 2;
                         if (!(k + 1 < tokens.size() && (tokens[k + 1].kind == TLParen || tokens[k + 1].kind == TLBrace)))
                             return false;
                         const std::string& tn = tokens[k].text;
                         const auto td = typedefs.find(tn);
                         if (td == typedefs.end()) return find_struct(tn) >= 0;
                         return td->second.base == 3 && td->second.pointers == 0 && !td->second.is_array() &&
                                td->second.struct_id >= 0;
                     }())) {
                    // `= {}`, `= {a, b}` or `= Color(1, 1, 1, 1)`: a class object made for each call. The text is
                    // kept as a position in the token stream and read again at each call, where the temporary
                    // can be made.
                    def_expr.kind = Node::Block;
                    def_expr.text = "tokdef";
                    def_expr.number = at;
                    def_expr.type = pt;
                    // The class it is written in: its member types are names in the default argument at every call
                    // ([dcl.fct.default] 5, [basic.scope.class]; Round 33, PolyMesh.hpp's `const FromMeshOptions& opt =
                    // FromMeshOptions()` called from another file's function). One kid holding the class index + 1.
                    {
                        Node owner;
                        owner.kind = Node::IntLit;
                        owner.number = static_cast<uint64_t>(open_structs.empty() ? 0 : open_structs.back() + 1);
                        def_expr.kids.push_back(owner);
                    }
                    int depth = 0;
                    while (!is(TEnd)) {
                        if (is(TLBrace) || is(TLParen) || is(TLBrack)) ++depth;
                        else if (is(TRBrace) || is(TRParen) || is(TRBrack)) {
                            if (depth == 0) break;
                            --depth;
                        } else if (is(TComma) && depth == 0) break;
                        next();
                    }
                } else {
                    // `file = DefaultFile()` in a class: the name may be a static member function, which the class
                    // does not list until its body ends. The default is read here as before (kids[1]) and its place
                    // is kept: at a call, a static member of that name in the class is called ([dcl.fct.default] 5;
                    // Round 36, SaveData.hpp's `Save::SetFloat(k, v)` from NodesWave4.hpp; before "unknown function
                    // DefaultFile"), otherwise kids[1] is used.
                    const size_t def_at = at;
                    const bool member_form = !open_structs.empty() && is(TIdent) && tokens[at + 1].kind == TLParen;
                    if (!parse_expr(1, &def_expr)) return false;
                    if (member_form && def_expr.kind == Node::Call && def_expr.text == tokens[def_at].text) {
                        Node keep;
                        keep.kind = Node::Block;
                        keep.text = "tokdefm";
                        keep.number = def_at;
                        keep.type = pt;
                        Node owner;
                        owner.kind = Node::IntLit;
                        owner.number = static_cast<uint64_t>(open_structs.back() + 1);
                        keep.kids.push_back(owner);
                        keep.kids.push_back(std::move(def_expr));
                        def_expr = std::move(keep);
                    }
                }
                out->param_defaults.resize(param_index + 1);
                out->param_defaults[param_index] = std::move(def_expr);
            }
            out->params.push_back(pt);
            out->param_names.push_back(pname);
        } while (accept(TComma));
        return expect(TRParen, "')'");
    }

    int next_class_align_ = 0;  // `struct alignas(N) C`: N, for the class body read next (parse_struct_body)
    // `struct __declspec(uuid("...")) C`: the identifier text of each class that has one, by class name (__uuidof).
    std::map<std::string, std::string> class_uuids_{};
    // __declspec(...) after `struct` or `class`, at the word __declspec: uuid("8-4-4-4-12 hex digits") or novtable.
    bool parse_class_declspec(std::string* uuid) {
        next();  // __declspec
        if (!expect(TLParen, "'('")) return false;
        if (!is(TIdent)) {
            error = "expected uuid or novtable";
            return false;
        }
        if (cur().text == "novtable") {
            next();
        } else if (cur().text == "uuid") {
            next();
            if (!expect(TLParen, "'('")) return false;
            if (!is(TString)) {
                error = "uuid needs a string";
                return false;
            }
            uint8_t bytes[16];
            if (!guid_bytes(cur().text, bytes)) {
                error = "bad uuid \"" + cur().text + "\"";
                return false;
            }
            *uuid = cur().text;
            next();
            if (!expect(TRParen, "')'")) return false;
        } else {
            error = "unknown declspec " + cur().text;
            return false;
        }
        return expect(TRParen, "')'");
    }
    // The 16 bytes of a GUID written "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (optionally in braces), as a GUID structure
    // holds them: Data1 (32 bits), Data2 and Data3 (16 bits each) little-endian, then the 8 bytes of Data4 in order.
    static bool guid_bytes(std::string text, uint8_t out[16]) {
        if (text.size() == 38 && text.front() == '{' && text.back() == '}') text = text.substr(1, 36);
        if (text.size() != 36 || text[8] != '-' || text[13] != '-' || text[18] != '-' || text[23] != '-') return false;
        std::string hex;
        for (size_t k = 0; k < text.size(); ++k)
            if (k != 8 && k != 13 && k != 18 && k != 23) {
                if (!std::isxdigit(static_cast<unsigned char>(text[k]))) return false;
                hex.push_back(text[k]);
            }
        uint8_t raw[16];
        for (int k = 0; k < 16; ++k) raw[k] = static_cast<uint8_t>(std::stoi(hex.substr(static_cast<size_t>(k) * 2, 2), nullptr, 16));
        const int order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
        for (int k = 0; k < 16; ++k) out[k] = raw[order[k]];
        return true;
    }
    // alignas(type-id) or alignas(constant-expression) at the word `alignas` ([dcl.align] 2-3; Round 39): the alignment
    // in bytes, a power of two. The C++ syntax only; __declspec(align(N)) is not read here.
    bool parse_alignas(int* out) {
        next();  // alignas
        if (!expect(TLParen, "'('")) return false;
        long long value = 0;
        if (is_decl_start() && !is(TStatic)) {
            Type t;
            bool imp = false;
            bool exp = false;
            if (!parse_type(&t, &imp, &exp)) return false;
            while (accept(TStar)) ++t.pointers;
            if (!parse_brackets(&t)) return false;
            value = align_of(t);
        } else {
            uint64_t v = 0;
            if (!parse_const(&v, "an alignment")) return false;
            value = static_cast<long long>(v);
        }
        if (!expect(TRParen, "')'")) return false;
        if (value < 0 || value > 8192 || (value & (value - 1)) != 0) {
            error = "an alignment must be a power of two up to 8192";
            return false;
        }
        *out = static_cast<int>(value);
        return true;
    }
    // After `T (*name)` (or `T (**name)`) at a '[': the array's dimensions, and the type becomes a pointer to that array.
    bool read_pointer_to_array(int stars, Type* type) {
        Type dims;
        if (!parse_brackets(&dims)) return false;
        if (type->pointers > 0 || type->is_array() || !type->pdims.empty() || type->func_id >= 0 || stars < 1 ||
            dims.array_len <= 0) {
            error = "a pointer to an array of pointers or of unknown length is not supported";
            return false;
        }
        type->pointers = stars;
        type->pdims.push_back(dims.array_len);
        type->pdims.insert(type->pdims.end(), dims.more.begin(), dims.more.end());
        return true;
    }
    bool parse_declarator(Type base, Declarator* out) {
        {
            // R* (*f)(A) and R& (*f)(A): the '*' and '&' before the parenthesis belong to the return type.
            size_t k = at;
            while (k < tokens.size() && (tokens[k].kind == TStar || tokens[k].kind == TAmp || tokens[k].kind == TAndAnd)) ++k;
            if (k > at && k + 1 < tokens.size() && tokens[k].kind == TLParen && tokens[k + 1].kind == TStar) {
                while (at < k) {
                    if (is(TStar)) ++base.pointers;
                    else base.is_ref = true;
                    next();
                }
            }
        }
        out->type = base;
        if (memfn_declarator_ahead()) {
            // R (C::*f)(P...): a pointer to a member function (Round 31).
            Type t;
            if (!parse_memfn_declarator(base, &out->name, &t)) return false;
            if (out->name.empty()) {
                error = "expected a name";
                return false;
            }
            out->type = t;
            return true;
        }
        if (is(TLParen) && at + 1 < tokens.size() && tokens[at + 1].kind == TStar) {
            next();
            int stars = 0;
            while (accept(TStar)) ++stars;
            if (!is(TIdent)) {
                error = "expected a name";
                return false;
            }
            out->name = cur().text;
            next();
            if (is(TRParen) && at + 1 < tokens.size() && tokens[at + 1].kind == TLBrack) {
                // T (*p)[N] (and [N][M]): a pointer to an array ([dcl.ptr], [dcl.array]; Round 39; ImageDecode.cpp's
                // `const std::uint8_t (*pal)[3]`, AseReader.cpp's `const double (*m)[3] = a.m;`).
                next();
                if (!read_pointer_to_array(stars, &out->type)) return false;
                return true;
            }
            if (!parse_brackets(&out->type)) return false;
            if (!expect(TRParen, "')'")) return false;
            if (!expect(TLParen, "'('")) return false;
            if (!parse_param_list(out)) return false;
            FuncType ft;
            ft.ret = base;
            ft.params = out->params;
            ft.vararg = out->vararg;
            out->type.is_ref = false;  // a reference result is in ft.ret
            out->type.rref = false;
            out->type.pointers += stars;
            out->type.func_id = static_cast<int>(func_types.size());
            func_types.push_back(ft);
            out->params.clear();
            out->param_names.clear();
            out->vararg = false;
            return true;
        }
        while (accept(TStar)) ++out->type.pointers;
        if (accept(TAmp)) out->type.is_ref = true;
        else if (accept(TAndAnd)) {
            out->type.is_ref = true;
            if (out->type.pointers == 0) out->type.rref = true;
        }
        // int (max)(int a, int b): a declarator-id in parentheses is the same declarator ([dcl.meaning] 6), written so
        // that a function-like macro of the name is not expanded (Round 31).
        const bool paren_id = is(TLParen) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent &&
                              tokens[at + 2].kind == TRParen;
        if (paren_id) next();
        if (!is(TIdent)) {
            error = "expected a name";
            return false;
        }
        out->name = cur().text;
        next();
        if (paren_id) next();  // ')'
        if (!parse_brackets(&out->type)) return false;
        if (!is(TLParen)) return true;
        next();
        out->is_function = true;
        if (!parse_param_list(out)) return false;
        if (out->type.deduce == 1 && is(TArrow)) {
            // auto f(A) -> R ([dcl.fct]): a trailing return type. Own limit: it must follow the ')' directly.
            next();
            Type r;
            bool imp = false;
            bool exp = false;
            const bool lead_const = accept(TConst);
            // The parameters are in scope in a trailing return type ([basic.scope.param]): -> decltype(f()).
            std::vector<Local> param_locals;
            for (size_t i = 0; i < out->params.size() && i < out->param_names.size(); ++i) {
                if (out->param_names[i].empty()) continue;
                Local pl;
                pl.name = out->param_names[i];
                pl.type = out->params[i];
                param_locals.push_back(pl);
            }
            std::vector<Local>* const saved_locals = cur_locals;
            if (!param_locals.empty()) cur_locals = &param_locals;
            const bool type_ok = parse_type(&r, &imp, &exp);
            cur_locals = saved_locals;
            if (!type_ok) return false;
            if (accept(TConst) || lead_const) r.pconst = true;
            while (accept(TStar)) ++r.pointers;
            if (accept(TAmp)) r.is_ref = true;
            else if (accept(TAndAnd)) {
                r.is_ref = true;
                if (r.pointers == 0) r.rref = true;
            }
            out->type = r;
        }
        return true;
    }

    // At a global declaration: R Box<args>::member( or Box<args>::member = ... where Box is a class
    // template, the definition of a member of an explicit or partial specialization.
    bool explicit_member_def_ahead() const {
        size_t k = at;
        for (; k + 3 < tokens.size() && k < at + 60; ++k) {
            const Tok kind = tokens[k].kind;
            if (kind == TLParen || kind == TAssign || kind == TLBrace || kind == TSemi || kind == TEnd) return false;
            if (kind != TColonColon || tokens[k - 1].kind != TGt) continue;
            size_t m = k + 1;
            if (tokens[m].kind == TTilde) ++m;
            if (tokens[m].kind != TIdent) return false;
            const Tok after = tokens[m + 1].kind;
            if (after != TLParen && after != TAssign && after != TSemi) return false;
            size_t lt = k - 1;
            int angle = 0;
            while (lt > at) {
                if (tokens[lt].kind == TGt) ++angle;
                else if (tokens[lt].kind == TLt && --angle == 0) break;
                --lt;
            }
            return tokens[lt].kind == TLt && lt > at && tokens[lt - 1].kind == TIdent &&
                   class_templates.count(tokens[lt - 1].text) > 0;
        }
        return false;
    }

    // C::name where C is a class and name is not a type of it (a static member or constant): an expression,
    // so a '(' in front of it does not start a cast.
    bool qualified_value_at(size_t i) const {
        if (i + 2 >= tokens.size() || tokens[i].kind != TIdent || tokens[i + 1].kind != TColonColon ||
            tokens[i + 2].kind != TIdent)
            return false;
        int id = find_struct(tokens[i].text);
        if (id < 0) {
            // A typedef (a template parameter bound to a class) names the class too.
            const auto td = typedefs.find(tokens[i].text);
            if (td != typedefs.end() && td->second.base == 3 && td->second.pointers == 0) id = td->second.struct_id;
        }
        if (id < 0) return false;
        const std::string& member = tokens[i + 2].text;
        if (structs[static_cast<size_t>(id)].tdefs.count(member) > 0) return false;
        // UIBind::Mode with Mode an enumeration declared in the class (enumeration names are kept in the one table of
        // type names): a type, unless the class has a member of that name (Round 29, UIWidgetsMore.hpp).
        const StructDef& sd = structs[static_cast<size_t>(id)];
        if (typedefs.count(member) > 0 && sd.statics.count(member) == 0 && find_field_named(sd, member) < 0) {
            bool method = false;
            for (const Method& m : sd.methods)
                if (m.name == member) method = true;
            if (!method) return false;
        }
        return find_struct(member) < 0;
    }

    bool extern_decl_ = false;  // `extern` was read before the declaration being parsed

    // True inside a member function of a class with a data member of this name: the member hides a type of the same
    // name ([basic.scope.hiding]; `duration` in a Tween, `thread` in a watcher, while std::chrono::duration and
    // std::thread are bare type names here).
    // `next` is the kind of the token after the name: a name followed by another name is a declaration (`Grid g;` with a
    // class Grid declared in the function, though the class also has a member function Grid), so it is not hidden.
    bool member_hides(const std::string& name, Tok next = TEnd) const {
        if (cur_class < 0 || static_cast<size_t>(cur_class) >= structs.size()) return false;
        // A type name declared in an enclosing block of the function hides a member of that name (a lambda's capture
        // of an outer `S` is a member of its closure; Round 39).
        if (tdef_hides_seq_.count(name) > 0) return false;
        if (next == TIdent) return false;
        const StructDef& d = structs[static_cast<size_t>(cur_class)];
        if (find_field_named(d, name) >= 0) return true;
        // A member function hides it too when it is called: `Bounds(lo, hi);` in a Mesh member calls Mesh::Bounds,
        // though a struct Bounds exists elsewhere.
        if (next != TLParen) return false;
        for (const Method& m : d.methods)
            if (m.name == name) return true;
        // A member function template hides it as well (Round 34, Log.hpp's static Error<Args...> calling the static
        // member template Emit beside a namespace function okay::Emit; before "wrong number of arguments to okay::Emit").
        int tmpl_owner = -1;
        if (find_member_tmpl(cur_class, name, &tmpl_owner) != nullptr) return true;
        // In a lambda written in a member function, the members of that class hide a namespace function too
        // ([expr.prim.lambda.closure] 12, [basic.lookup.unqual]; Round 34, UITheme.hpp's `Contrast(fg, panel)` in a
        // lambda called the free okay::Contrast()).
        for (int outer = d.lam_scope, depth = 0; outer >= 0 && static_cast<size_t>(outer) < structs.size() && depth < 16;
             outer = structs[static_cast<size_t>(outer)].lam_scope, ++depth)
            for (const Method& m : structs[static_cast<size_t>(outer)].methods)
                if (m.name == name) return true;
        return false;
    }

    // At a statement that starts with a type name, maybe with template arguments, then a parenthesized list whose ')' is
    // followed by '.' or '->': `std::vector<std::uint8_t>().swap(idat);` (ImageDecode.cpp; Round 32). Such a
    // statement cannot be a declaration (a declarator does not continue with those after its parameter list), so it is
    // an expression statement whose first operand is a temporary ([stmt.ambig] 1, [expr.type.conv]). Not '[': `S (a)[3];`
    // declares an array.
    bool temporary_expr_stmt_ahead() const {
        if (!is(TIdent)) return false;
        size_t k = at + 1;
        if (k < tokens.size() && tokens[k].kind == TLt) {
            int angle = 0;
            int parens = 0;
            for (; k < tokens.size() && tokens[k].kind != TEnd && tokens[k].kind != TSemi; ++k) {
                const Tok kk = tokens[k].kind;
                if (kk == TLParen) ++parens;
                else if (kk == TRParen) --parens;
                else if (parens == 0 && kk == TLt) ++angle;
                else if (parens == 0 && kk == TGt && --angle == 0) break;
            }
            if (k >= tokens.size() || tokens[k].kind != TGt) return false;
            ++k;
        }
        // T(args).f() and, from Round 38, T{args}.f() and T{args}(x) (SceneSerializerWrite.cpp:493,
        // `KvOut{out}.b("on", ...)("count", ...)`; before "expected a name"): an expression ([stmt.ambig] 1 decides for a
        // declaration only when the whole statement can be one, and `T{a}.f()` cannot).
        if (k >= tokens.size() || (tokens[k].kind != TLParen && tokens[k].kind != TLBrace)) return false;
        const bool braced = tokens[k].kind == TLBrace;
        const Tok open = braced ? TLBrace : TLParen;
        const Tok close = braced ? TRBrace : TRParen;
        int depth = 0;
        for (; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
            if (tokens[k].kind == open) ++depth;
            else if (tokens[k].kind == close && --depth == 0) break;
        }
        if (k + 1 >= tokens.size()) return false;
        const Tok after = tokens[k + 1].kind;
        if (after != TDot && after != TArrow && !(braced && after == TLParen)) return false;
        return (typedefs.find(cur().text) != typedefs.end()) || is_class_name() || is_template_name_at(at);
    }
    bool is_decl_start() const {
        if (qualified_expr_ahead()) return false;
        // A parameter or local variable hides a type of the same name ([basic.scope.hiding]): `(seconds * rate)` with a
        // parameter `seconds` is not a cast to std::chrono::seconds (namespaces are not kept apart here).
        if (is(TIdent) && !cur().nsq && cur_locals != nullptr && local_visible(cur().text)) return false;
        // A data member hides a type of the same name inside its class's member functions: `thread = CreateThread(...)`
        // with a member `HANDLE thread` assigns to the member (std::thread is a bare type name here).
        if (is(TIdent) && !cur().nsq && member_hides(cur().text, at + 1 < tokens.size() ? tokens[at + 1].kind : TEnd))
            return false;
        if (is(TInt) || is(TVoid) || is(TChar) || is(TUnsigned) || is(TSigned) || is(TLong) || is(TShort) ||
            is(TStruct) || is(TUnion) || is(TEnum) || is(TTypedef) || is(TDeclspec) || is(TStatic) || is(TConst) ||
            is(TFloat) || is(TDouble))
            return true;
        if (is(TIdent) && cur().text == "decltype" && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen) return true;
        return (is(TIdent) && typedefs.find(cur().text) != typedefs.end()) || is_class_name() ||
               is_template_name_at(at) || (is(TIdent) && cur().text == "typename") ||
               (is(TIdent) && cur().text == "auto" && at + 1 < tokens.size() &&
                (tokens[at + 1].kind == TIdent || tokens[at + 1].kind == TAmp || tokens[at + 1].kind == TStar ||
                 tokens[at + 1].kind == TConst || tokens[at + 1].kind == TAndAnd ||
                 tokens[at + 1].kind == TLBrack));  // auto [a, b] = e; (Round 29)
    }

    // A class or struct used by its bare name, as in C++ ("C c;").
    bool class_name_at(size_t i) const {
        if (i >= tokens.size() || tokens[i].kind != TIdent || typedefs.find(tokens[i].text) != typedefs.end())
            return false;
        const int id = find_struct(tokens[i].text);
        if (id < 0) return false;
        if (structs[static_cast<size_t>(id)].cxx) return true;
        // A plain struct named without the word struct, as C++ allows: only where a declaration
        // clearly follows (a name, '*' or '&').
        if (i >= 2 && tokens[i - 1].kind == TLParen && tokens[i - 2].kind == TSizeof && i + 1 < tokens.size() &&
            tokens[i + 1].kind == TRParen)
            return true;  // sizeof(S)
        if (i >= 1 && tokens[i - 1].kind == TIdent && tokens[i - 1].text == "new") return true;  // new S, new S()
        if (i >= 1 && (tokens[i - 1].kind == TLParen || tokens[i - 1].kind == TComma) && i + 1 < tokens.size() &&
            (tokens[i + 1].kind == TRParen || tokens[i + 1].kind == TComma))
            return true;  // f(S) and f(int, S): an unnamed parameter (a class name is no value there; Round 36,
                          // Interpreter.cpp's `operator()(std::monostate)`)
        if (i >= 1 && tokens[i - 1].kind == TArrow && i + 1 < tokens.size() && tokens[i + 1].kind == TLBrace)
            return true;  // [&](int) -> S { ... }: a trailing result type before a body (Round 36, NavGrid3D.hpp)
        if (i >= 2 && tokens[i - 1].kind == TRParen && i + 1 < tokens.size() && tokens[i + 1].kind == TLParen) {
            // new (place) S(args): the '(' of the placement goes back to a `new`
            int depth = 0;
            for (size_t k = i - 1; k > 0; --k) {
                if (tokens[k].kind == TRParen) ++depth;
                else if (tokens[k].kind == TLParen && --depth == 0) {
                    if (tokens[k - 1].kind == TIdent && tokens[k - 1].text == "new") return true;
                    break;
                }
            }
        }
        if (i + 2 < tokens.size() && tokens[i + 1].kind == TColonColon && tokens[i + 2].kind == TStar)
            return true;  // S::* in a pointer to member (Round 30)
        if (i + 3 < tokens.size() && tokens[i + 1].kind == TColonColon && tokens[i + 2].kind == TIdent &&
            (find_struct(tokens[i + 2].text) >= 0 || typedefs.count(tokens[i + 2].text) > 0 ||
             structs[static_cast<size_t>(id)].tdefs.count(tokens[i + 2].text) > 0) &&
            tokens[i + 3].kind != TLParen)
            return true;  // S::Nested names a nested class, enumeration or typedef of a plain struct
        if (i >= 1 && i + 1 < tokens.size() && tokens[i + 1].kind == TLParen) {
            // a function type as a template argument: std::function<S(int)> ([dcl.fct]), also with the namespace names
            // that were kept in front because a '(' follows (std::function<okay::http::Result(int)>, AccountService.hpp;
            // Round 32)
            size_t b = i;
            while (b >= 2 && tokens[b - 1].kind == TColonColon && tokens[b - 2].kind == TIdent &&
                   namespaces.count(tokens[b - 2].text) > 0)
                b -= 2;
            if (b >= 1 && tokens[b - 1].kind == TColonColon) --b;  // ::okay::...
            if (b >= 1 && tokens[b - 1].kind == TLt) return true;
        }
        return i + 1 < tokens.size() &&
               (tokens[i + 1].kind == TIdent || tokens[i + 1].kind == TStar || tokens[i + 1].kind == TAmp ||
                tokens[i + 1].kind == TAndAnd ||
                ((tokens[i + 1].kind == TComma || tokens[i + 1].kind == TGt) && i >= 1 &&
                 (tokens[i - 1].kind == TLt || tokens[i - 1].kind == TComma ||
                  tokens[i - 1].kind == TAssign ||  // a default template argument: template <class H = Tag>
                  (tokens[i - 1].kind == TConst && i >= 2 &&
                   (tokens[i - 2].kind == TLt || tokens[i - 2].kind == TComma)))));  // a template argument: Box<P, 3>, Box<const P>
    }
    bool is_class_name() const {
        if (!is(TIdent) || typedefs.find(cur().text) != typedefs.end()) return false;
        return class_name_at(at);
    }

    bool local_visible(const std::string& name) const;
    bool assign_address(Node* inner);
    bool static_type(const Node& node, Type* out) const;
    bool parse_call_args(std::vector<Node>* args);
    bool expand_pack_arg(Node arg, std::vector<Node>* args);
    bool pack_expansion_items(bool allow_bare, std::vector<Node>* items, bool* done);
    std::vector<std::string> packs_in(size_t from, size_t to) const;
    bool parse_pack_element(size_t from, size_t to, size_t k, bool unary, Node* out);
    bool try_fold(Node* out, bool* folded);
    bool parse_new(Node* out);
    std::string hold_new_pointer(Node made);
    bool call_plain_or_template(const std::string& plain, const std::string& tmpl, Node* out);
    // A function's parameters as declared: a reference parameter, kept as a pointer in FuncDecl::params with
    // param_ref set, is a reference again (what adjust_args wants; Round 44, shared by free_call and
    // call_plain_or_template).
    static std::vector<Type> declared_params(const FuncDecl& fn) {
        std::vector<Type> source = fn.params;
        for (size_t i = 0; i < source.size() && i < fn.param_ref.size(); ++i)
            if (fn.param_ref[i]) {
                source[i].pointers -= 1;
                source[i].is_ref = true;
            }
        return source;
    }
    Node zero_bytes_loop(Node p, int size);
    Node malloc_of(const Type& ty);
    bool ensure_vector_helpers(int sid, bool nothrow = false);
    std::string vector_helper_name(const char* which, int sid) const;
    bool parse_delete(Node* out);
    bool method_call(Node* out, Node object, bool arrow, const std::string& name, std::vector<TArg> targs = {},
                     std::vector<Node>* preparsed = nullptr);
    bool operator_binary(Tok op, Node* left, Node* right, bool* done);
    bool operator_unary(Tok op, bool postfix, Node* operand, bool* done);
    bool operator_call(Node* object, std::vector<Node> args, bool* done);
    bool operator_index(Node* object, Node index, bool* done);
    bool free_call(const std::string& name, std::vector<Node> args, Node* out, bool* found);
    bool convert_class(Node* node, const Type& target);
    bool class_object_type(const Node& node, Type* out) const;
    bool operator_name(Tok op, std::string* name) const;
    static Type bool_type() {
        Type t;
        t.base = 2;
        t.is_bool = true;
        t.is_unsigned = true;
        return t;
    }
    bool qualified_call(Node* out, int cls, const std::string& name, std::vector<TArg> targs = {});
    bool parse_expr(int min_prec, Node* out);
    bool parse_unary(Node* out);
    bool parse_typeid(Node* out);
    bool parse_uuidof(Node* out);
    bool parse_type_or_expr_operand(const char* what, Type* ty, Node* inner, bool* was_expr);
    bool skip_stmt();
    bool parse_type_trait(Node* out);
    bool parse_postfix(Node* out);
    bool member_pointer_ahead() const;
    bool parse_member_pointer(Node* out);
    bool member_function_pointer(int sid, Node* out);
    bool apply_member_pointer(Node object, bool arrow, Node* out);
    // The class a qualifier names: a class, or a typedef (a template parameter) of a class type.
    int scope_class(const std::string& text) const {
        auto td = typedefs.find(text);
        if (td != typedefs.end()) {
            const Type& t = td->second;
            if (t.base == 3 && t.pointers == 0 && !t.is_array() && t.struct_id >= 0) return t.struct_id;
            return -1;
        }
        const int id = find_struct(text);
        if (id < 0) return -1;
        if (structs[static_cast<size_t>(id)].cxx) return id;
        // A plain struct with member types is a scope for them ([class.qual] 1; Round 42, `Plain::num(2.5)`).
        if (!structs[static_cast<size_t>(id)].tdefs.empty()) return id;
        // A plain struct (no base, no member functions) is a scope too when a class is nested in it ([class.nest];
        // Round 33, JsInternal.hpp's MapObj::Entry{k, v, true}).
        for (const StructDef& sd : structs)
            if (sd.parent == id) return id;
        return -1;
    }
    // A static data member or class constant used as an expression: a constant is its value, a
    // data member names its global.
    // C::f or f (inside C) without a call, where f is C's only member function of that name and it is static: a pointer
    // to it ([expr.prim.id.qual], [conv.func]). The node is a cast of the function's name to the pointer type, marked
    // "<static-fn>" so that &C::f gives the same pointer.
    bool static_method_ref(int sid, const std::string& name, Node* out) {
        if (sid < 0 || static_cast<size_t>(sid) >= structs.size()) return false;
        const Method* found = nullptr;
        int count = 0;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods)
            if (m.name == name) {
                ++count;
                found = &m;
            }
        if (count > 1) {
            // C::f of an overloaded static member function without a call ([over.over] 1; Round 39, ScriptApiCore.cpp's
            // `&InputActions::Get` for a `bool (*)(const std::string&, int)` parameter): every overload's address, and
            // the target type picks one (pick_overload).
            Node set;
            set.kind = Node::Block;
            set.text = "<overload-set>";
            for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
                if (m.name != name) continue;
                if (!m.is_static) return false;
                Node one;
                if (!static_fn_node(m, &one)) return false;
                set.kids.push_back(std::move(one));
            }
            *out = std::move(set);
            return true;
        }
        if (count != 1 || !found->is_static) return false;
        return static_fn_node(*found, out);
    }
    bool static_fn_node(const Method& m, Node* out) {
        const Method* found = &m;
        FuncType ft;
        ft.ret = found->ret;
        ft.params = found->params;
        Type fp;
        fp.base = 1;
        fp.pointers = 1;
        fp.func_id = static_cast<int>(func_types.size());
        func_types.push_back(ft);
        Node fn_name;
        fn_name.kind = Node::Name;
        fn_name.text = found->qname;
        *out = Node{};
        out->kind = Node::Unary;
        out->type = fp;
        out->text = "<static-fn>";
        out->kids.push_back(std::move(fn_name));
        return true;
    }

    bool static_member_expr(int sid, const std::string& name, Node* out) const {
        if (sid < 0) return false;
        const StructDef& def = structs[static_cast<size_t>(sid)];
        auto it = def.statics.find(name);
        if (it == def.statics.end()) return false;
        if (it->second.has_const) {
            const_node(it->second, out);
            return true;
        }
        out->kind = Node::Name;
        out->text = it->second.symbol;
        return true;
    }
    // The literal a class constant stands for: integers keep their width and signedness, a float or double
    // its bits.
    static void const_node(const StaticMem& sm, Node* out) {
        out->kind = Node::IntLit;
        out->number = static_cast<uint64_t>(sm.cval);
        out->type = Type{};
        out->type.base = sm.type.base == 5 || sm.type.base == 6 ? sm.type.base : 1;
        if (out->type.base == 1) {
            out->type.wide = sm.type.wide;
            out->type.is_unsigned = sm.type.is_unsigned;
            out->number = const_norm(out->number, out->type);
        }
    }
    // The scalar type a name stands for when it is written like a call, T(x): a typedef of an arithmetic type
    // (also as std::uint64_t); base is -1 when the name is not such a type or a function of that name exists.
    Type functional_cast_type(const std::string& name) const {
        Type none;
        none.base = -1;
        for (const FuncDecl& fd : funcs)
            if (fd.name == name) return none;
        const size_t cc = name.rfind("::");
        const std::string bare = cc == std::string::npos ? name : name.substr(cc + 2);
        const auto td = typedefs.find(bare);
        if (td == typedefs.end()) return none;
        const Type& t = td->second;
        if (t.array_len >= 0 || t.is_ref) return none;
        if (t.pointers != 0) return t.func_id < 0 ? t : none;  // T(x) for a pointer type T
        if (t.base != 1 && t.base != 2 && t.base != 4 && t.base != 5 && t.base != 6) return none;
        return t;
    }
    // True while the operand of & is read: a name there stays a name so its address can be taken.
    bool no_const_subst = false;
    // The integer literal for the stored bits v of a constant of integer type t: bool is 0 or 1, char and short are cut to
    // their width (and sign-extended when signed), int and long long keep their width and signedness.
    static void int_literal_of(uint64_t v, const Type& t, Node* out) {
        *out = Node{};
        out->kind = Node::IntLit;
        out->type.base = 1;
        out->type.wide = t.wide;
        if (t.is_bool) v = v != 0 ? 1 : 0;
        else if (t.base == 2) v = t.is_unsigned ? (v & 0xFFu) : static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(v)));
        else if (t.base == 4) v = t.is_unsigned ? (v & 0xFFFFu) : static_cast<uint64_t>(static_cast<int64_t>(static_cast<int16_t>(v)));
        else {
            out->type.is_unsigned = t.is_unsigned;
            v = const_norm(v, out->type);
        }
        out->number = v;
    }

    // The innermost visible local of this name, when it is a const integer with a constant value: that value as a
    // literal of its type.
    bool local_const_node(const std::string& name, Node* out) const {
        if (cur_locals == nullptr) return false;
        for (size_t i = cur_locals->size(); i-- > 0;) {
            const Local& local = (*cur_locals)[i];
            if (local.name != name || !scope_visible(local.scope)) continue;
            if (!local.has_cval) return false;
            int_literal_of(local.cval, local.type, out);
            return true;
        }
        return false;
    }

    // A global declared const (or constexpr) with a constant initial value, as a literal node.
    bool global_const_node(const std::string& name, Node* out) const {
        for (const Global& g : globals) {
            if (g.name != name) continue;
            const Type& t = g.type;
            if (!t.is_const || g.bss || g.dynamic || g.vtable || t.pointers != 0 || t.array_len >= 0 || t.is_ref) return false;
            if (t.base != 1 && t.base != 2 && t.base != 4 && t.base != 5 && t.base != 6) return false;
            const int width = size_of(t);
            if (width < 1 || width > 8 || g.init_bytes.size() < static_cast<size_t>(width)) return false;
            uint64_t v = 0;
            for (int i = width; i-- > 0;) v = (v << 8) | g.init_bytes[static_cast<size_t>(i)];
            *out = Node{};
            out->kind = Node::IntLit;
            if (t.base == 5 || t.base == 6) {
                out->type.base = t.base;
                out->number = v;
                return true;
            }
            int_literal_of(v, t, out);
            return true;
        }
        return false;
    }
    // A call of a static member function without parameters whose body is just `return <constant>;` is that
    // constant ([expr.const]: a constexpr function called with constant arguments), so
    // std::numeric_limits<float>::infinity() can start a constant initializer.
    bool try_const_call(const Method& m, Node* out) {
        if (!m.params.empty() || !m.has_body || m.tok_body == 0 || m.tok_body + 3 >= tokens.size()) return false;
        if (tokens[m.tok_body].kind != TLBrace || tokens[m.tok_body + 1].kind != TReturn) return false;
        // Only a number can be such a constant here (const_convert below): a class result is never read.
        // Round 47: `static V XY() { return V{s_a[0], s_a[1]}; }` was read here at the call, in the caller, and the
        // temporary's initialization stayed among the caller's statements (`__bt1 = {s_a[0], s_a[1]}` in main: "unknown
        // name s_a", Scripting/ScriptApiCore.cpp through okayinput's Input::AccelerationXY; for a class with a
        // constructor, the constructor ran once more in the caller, silently).
        if (m.ret.base == 3 && m.ret.pointers == 0) return false;
        const size_t saved_at = at;
        const std::string saved_error = error;
        // Whatever the probe makes for the statement (temporaries, their code, hidden locals) is its own and is dropped
        // with it ([expr.const]: the call is replaced by its value; nothing of the body is evaluated).
        struct ProbeRestore {
            Parser* p;
            std::vector<Node> pre;
            std::vector<Temp> temps;
            std::vector<std::string> storage;
            size_t nlocals;
            ~ProbeRestore() {
                p->stmt_pre = std::move(pre);
                p->stmt_temps = std::move(temps);
                p->stmt_storage_ = std::move(storage);
                if (p->cur_locals != nullptr && p->cur_locals->size() > nlocals)
                    p->cur_locals->erase(p->cur_locals->begin() + static_cast<std::ptrdiff_t>(nlocals), p->cur_locals->end());
            }
        } probe_restore{this, stmt_pre, stmt_temps, stmt_storage_, cur_locals != nullptr ? cur_locals->size() : 0};
        // The names in the body mean what they mean in the class: a member of a class template instance is read with
        // the instance's own template arguments bound, not the ones of the code that calls it.
        std::vector<Binding> bound;
        if (m.owner >= 0 && m.owner < static_cast<int>(structs.size()) && !structs[static_cast<size_t>(m.owner)].tmpl.empty()) {
            const StructDef& owner = structs[static_cast<size_t>(m.owner)];
            auto tmpl = class_templates.find(owner.tmpl);
            if (tmpl != class_templates.end()) bound = bind_params(tmpl->second, owner.targs);
        }
        at = m.tok_body + 2;
        Node value;
        bool ok = parse_expr(0, &value) && is(TSemi) && at + 1 < tokens.size() && tokens[at + 1].kind == TRBrace;
        unbind_params(bound);
        at = saved_at;
        error = saved_error;
        if (!ok || value.kind != Node::IntLit) return false;
        uint64_t bits = 0;
        if (!const_convert(value, m.ret, &bits)) return false;
        *out = Node{};
        out->kind = Node::IntLit;
        out->type.base = m.ret.base >= 5 ? m.ret.base : 1;
        out->number = bits;
        if (out->type.base == 1) {
            out->type.wide = m.ret.wide;
            out->type.is_unsigned = m.ret.is_unsigned;
            out->number = const_norm(bits, out->type);
        }
        return true;
    }
    // The StructDef being read by parse_struct_body: a constant declared earlier in the class body can be
    // used by the initializers that follow it.
    StructDef* building = nullptr;
    // At a name, an optional template argument list and '::' name, where what follows is not a
    // declarator: an expression such as Box<int>::count = 1; or P::n + 2; ([class.static.data]).
    bool qualified_expr_ahead() const {
        if (!is(TIdent) || cur().text == "typename") return false;
        size_t i = at + 1;
        if (i < tokens.size() && tokens[i].kind == TLt) {
            int depth = 0;
            for (; i < tokens.size() && tokens[i].kind != TEnd; ++i) {
                if (tokens[i].kind == TLt) ++depth;
                else if (tokens[i].kind == TGt && --depth == 0) break;
                // A ';', '{' or '}' cannot be inside template arguments: this '<' is a less-than (Round 33: `a < b`
                // made this scan run to the end of the file, at every such name).
                else if (tokens[i].kind == TSemi || tokens[i].kind == TLBrace || tokens[i].kind == TRBrace) return false;
            }
            ++i;
        }
        if (i + 2 >= tokens.size() || tokens[i].kind != TColonColon || tokens[i + 1].kind != TIdent) return false;
        const Tok after = tokens[i + 2].kind;
        if (i == at + 1 && after != TLParen && after != TLBrace) {
            // C::E where E is a member type of the class C (an enumeration or a typedef; Round 30): a type.
            const int sid = scope_class(cur().text);
            if (sid >= 0 && structs[static_cast<size_t>(sid)].tdefs.count(tokens[i + 1].text) > 0) return false;
        }
        return after != TIdent && after != TStar && after != TAmp && after != TAndAnd && after != TColonColon;
    }
    // fn(args) where fn is a static data member of class sid holding an object with operator() (a std::function): a
    // call of that object ([expr.call], [over.call]), not of a member function.
    bool static_object_call(int sid, const std::string& name) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return false;
        const StructDef& def = structs[static_cast<size_t>(sid)];
        for (const Method& m : def.methods)
            if (m.name == name) return false;
        const auto st = def.statics.find(name);
        if (st == def.statics.end()) return false;
        const Type& t = st->second.type;
        // A function pointer too (Scene.hpp's `static inline WorldPointerFilter worldPointerFilter`; Round 38): the call
        // goes through the pointer it holds ([expr.call] 1).
        if (t.func_id >= 0 && t.pointers == 1 && !t.is_array() && t.memfn < 0) return true;
        return t.base == 3 && t.pointers == 0 && t.struct_id >= 0 && !st->second.has_const;
    }
    bool class_name_text(const std::string& text) const {
        if (typedefs.find(text) != typedefs.end()) return false;
        const int id = find_struct(text);
        return id >= 0 && structs[static_cast<size_t>(id)].cxx;
    }
    bool parse_stmt(Node* out, std::vector<Local>* locals);
    bool parse_stmt_core(Node* out, std::vector<Local>* locals);
    bool parse_stmt_inner(Node* out, std::vector<Local>* locals, int stmt_line);
    bool parse_local_decl_one(const Type& type, bool is_typedef, bool is_static, bool is_const, Node* out,
                              std::vector<Local>* locals, int stmt_line, bool* more);
    // `auto [a, b]` (with & or && before the '['): a structured binding ([dcl.struct.bind]), Round 29.
    bool binding_ahead() const;
    bool parse_binding_decl(const Type& declared, bool is_const, Node* out, std::vector<Local>* locals, int stmt_line);
    // The end of a declarator: ',' means another follows, otherwise ';'.
    // `auto x = e;` and `for (T x : array)`: the initializer was read before the declaration, to learn its type;
    // the declaration then takes it from here, where it would have read `= e` (or `: e`).
    bool has_preset = false;
    // A namespace-scope `auto x = e;` (Round 46): the initializer was read to learn x's type; parse_init gives this node
    // back when it is asked again at the same token, so the initializer is read once.
    size_t ginit_preset_at_ = static_cast<size_t>(-1);
    size_t ginit_preset_end_ = 0;
    Node ginit_preset_{};

    // auto x = e; at namespace scope ([dcl.spec.auto] 4, [dcl.type.auto.deduct] 2.2: the type is deduced from e as for a
    // function parameter: no reference, no top-level const, an array or function becomes a pointer). Before Round 46 the
    // placeholder stayed int: `auto f = 2.5f;` was the int 2, and a namespace-scope lambda (`const auto kAlways =
    // [](...) { return true; };`, tests/test_lightmap.cpp) was an int that std::function took as its null pointer.
    // A function's placeholder result (`auto f() ...`) is left alone: only a name followed by '=' is a variable here.
    bool deduce_global_auto(Type* type) {
        size_t k = at;
        while (k < tokens.size() && (tokens[k].kind == TAmp || tokens[k].kind == TAndAnd || tokens[k].kind == TStar ||
                                     tokens[k].kind == TConst))
            ++k;
        if (!(k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TAssign)) return true;
        const size_t at_declarator = at;
        at = k + 2;
        const size_t init_at = at;
        Node init;
        if (!parse_init(&init)) return false;
        Type t;
        if (init.kind == Node::Block || !static_type(init, &t)) {
            error = "cannot work out the type of the auto variable";
            return false;
        }
        t.is_ref = false;
        t.rref = false;
        t.pconst = false;
        if (t.is_array()) t = array_decay(t);
        if (tokens[at_declarator].kind == TStar && t.pointers > 0) t.pointers -= 1;
        t.is_const = type->is_const;
        t.deduce = 0;
        *type = t;
        ginit_preset_at_ = init_at;
        ginit_preset_end_ = at;
        ginit_preset_ = std::move(init);
        at = at_declarator;
        return true;
    }
    Node preset_init{};
    size_t preset_end = 0;
    bool range_decl = false;
    int range_count = 0;
    bool end_decl(bool* more) {
        if (range_decl) {
            *more = false;
            return true;
        }
        if (accept(TComma)) {
            *more = true;
            return true;
        }
        *more = false;
        return expect(TSemi, "';'");
    }
    bool parse_block(Node* out, std::vector<Local>* locals);
    // for (declaration : range): a ':' before any ';' at the top level of the parentheses ([stmt.ranged]).
    bool range_for_ahead() const {
        int depth = 0;
        int questions = 0;  // the ':' of c ? a : b in the init is not the range's ([stmt.ranged])
        for (size_t i = at; i < tokens.size() && tokens[i].kind != TEnd; ++i) {
            const Tok k = tokens[i].kind;
            if (k == TLParen || k == TLBrack || k == TLBrace) ++depth;
            else if (k == TRParen || k == TRBrack || k == TRBrace) {
                if (depth == 0) return false;
                --depth;
            } else if (depth == 0 && k == TSemi) return false;
            else if (depth == 0 && k == TQuestion) ++questions;
            else if (depth == 0 && k == TColon) {
                if (questions == 0) return true;
                --questions;
            }
        }
        return false;
    }
    bool parse_range_for(Node* out, std::vector<Local>* locals, int stmt_line);
    bool parse_lambda(Node* out);
    bool braced_temp(int bsid, Node* out);
    bool braced_arg(Node* arg);
    bool braced_array_stores(const Node& target, const Type& array_type, std::vector<Node>* steps);
    // At a '{': is there another '{' inside it, before its matching '}'?
    bool has_nested_braces_ahead() const {
        int depth = 0;
        for (size_t i = at; i < tokens.size() && tokens[i].kind != TEnd; ++i) {
            if (tokens[i].kind == TLBrace) {
                if (depth >= 1) return true;
                ++depth;
            } else if (tokens[i].kind == TRBrace && --depth == 0) return false;
        }
        return false;
    }
    bool parse_condition(Node* cond, Node* decl, bool* scoped, std::vector<Local>* locals);
    bool fold_loop_expr(size_t pre_from, size_t temps_from, Node* e);
    void close_condition_scope(Node* stmt, Node decl, bool scoped);
    bool init_list_temp(const Type& list_type, Node* out);
    bool is_init_list_class(const Type& t) const {
        return t.base == 3 && t.pointers == 0 && t.struct_id >= 0 && structs[static_cast<size_t>(t.struct_id)].tmpl == "initializer_list";
    }
    bool has_init_list_ctor(int sid, Type* list_type) const {
        for (const Method& m : structs[static_cast<size_t>(sid)].methods)
            if (m.name == "<ctor>" && m.params.size() == 1 && is_init_list_class(m.params[0])) {
                *list_type = m.params[0];
                // At the list itself: an item that is plainly an object of another class that E cannot be made from
                // makes the initializer-list constructor not viable ([over.match.list] 1: then every constructor is
                // tried). Round 33, JavaScriptVM.cpp's `return {std::istream_iterator<std::string>(in), {}};` for a
                // vector<string> took the strings' list constructor and crashed.
                if (at < tokens.size() && tokens[at].kind == TLBrace && list_items_misfit(at, m.params[0])) return false;
                return true;
            }
        return false;
    }
    // has_init_list_ctor, and (at the list) every item can become an element: each item is read once to learn its type,
    // and everything the reading made (temporaries, hidden locals) is dropped again ([over.match.list] 1, [over.ics.rank];
    // Round 33: `return {names.begin(), names.end()};` of a set into a vector<string> took the list constructor).
    // init_list_ctor_at for the list at token pos (a default member initializer read in the constructor; Round 34: the
    // engine's `std::vector<Env> scopes{1};` is one element made by vector(1), not a list of the number 1).
    bool init_list_ctor_at_pos(int sid, size_t pos, Type* list_type) {
        const size_t saved = at;
        at = pos;
        const bool r = init_list_ctor_at(sid, list_type);
        at = saved;
        return r;
    }
    bool init_list_ctor_at(int sid, Type* list_type) {
        if (!has_init_list_ctor(sid, list_type)) return false;
        if (at >= tokens.size() || tokens[at].kind != TLBrace) return true;
        const StructDef& ld = structs[static_cast<size_t>(list_type->struct_id)];
        if (ld.targs.empty() || ld.targs[0].is_value) return true;
        const Type e = ld.targs[0].type;
        const size_t saved_at = at;
        const std::string saved_error = error;
        const size_t pre_size = stmt_pre.size();
        const size_t temps_size = stmt_temps.size();
        const size_t locals_size = cur_locals != nullptr ? cur_locals->size() : 0;
        bool viable = true;
        next();
        while (!is(TRBrace) && !is(TEnd) && viable) {
            if (is(TLBrace)) break;  // a nested list: taken as fitting
            Node item;
            if (!parse_expr(1, &item)) break;
            Type it;
            if (static_type(item, &it) && arg_score(item, e) < 0) viable = false;
            if (!accept(TComma)) break;
        }
        at = saved_at;
        error = saved_error;
        stmt_pre.resize(pre_size);
        stmt_temps.resize(temps_size);
        if (cur_locals != nullptr && cur_locals->size() > locals_size) cur_locals->resize(locals_size);
        return viable;
    }
    // Whether an item of the braced list at lbrace is written `C(...)`, `C{...}` or `T<...>(...)` for a class C or a class
    // template T that the list's element type E has no constructor for (by its name; a constructor template of one
    // parameter counts as one), so the item cannot be an E. Items of any other form are taken as fitting.
    bool list_items_misfit(size_t lbrace, const Type& list) const {
        const StructDef& ld = structs[static_cast<size_t>(list.struct_id)];
        if (ld.targs.empty() || ld.targs[0].is_value) return false;
        const Type& e = ld.targs[0].type;
        size_t k = lbrace + 1;
        while (k < tokens.size() && tokens[k].kind != TRBrace && tokens[k].kind != TEnd) {
            // One item: from k to the next ',' or '}' at depth 0.
            const size_t item = k;
            int depth = 0;
            for (; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
                const Tok kk = tokens[k].kind;
                if (kk == TLParen || kk == TLBrace || kk == TLBrack) ++depth;
                else if ((kk == TRParen || kk == TRBrace || kk == TRBrack) && depth > 0) --depth;
                else if (depth == 0 && (kk == TComma || kk == TRBrace)) break;
            }
            {
                // A plain number (`-1`, `2.5`) for a class element: it fits only through a converting constructor of one
                // argument that is not a class ([over.ics.list] 5, [dcl.init.list] 3; Round 39: SceneTextDetail.cpp's
                // `anchors.insert(anchors.begin(), {-1, -1})` for a vector of pairs took the list overload).
                size_t num = item;
                if (num < k && (tokens[num].kind == TMinus || tokens[num].kind == TPlus)) ++num;
                if (num + 1 == k && tokens[num].kind == TNumber && e.base == 3 && e.pointers == 0 && e.struct_id >= 0 &&
                    !e.is_array()) {
                    // A constructor template counts only when a number can be deduced for it (Round 43: pair's
                    // converting constructor from another pair takes no number).
                    Type number;
                    number.base = 1;
                    bool fits = has_ctor_template_taking(e.struct_id, 1) && ctor_template_may_take(e.struct_id, number);
                    for (const Method& c : structs[static_cast<size_t>(e.struct_id)].methods) {
                        if (c.name != "<ctor>" || c.params.empty() || c.is_explicit ||
                            required_args(c.defaults, c.params.size()) > 1)
                            continue;
                        if (c.params[0].base != 3 || c.params[0].pointers > 0) fits = true;
                    }
                    if (!fits) return true;
                }
            }
            if (tokens[item].kind == TIdent && !local_visible(tokens[item].text)) {
                const std::string& n = tokens[item].text;
                size_t after = item + 1;
                const bool tmpl = is_template_name_at(item) && after < tokens.size() && tokens[after].kind == TLt;
                if (tmpl) {
                    int angle = 0;
                    for (; after < k; ++after) {
                        if (tokens[after].kind == TLt) ++angle;
                        else if (tokens[after].kind == TGt && --angle == 0) break;
                    }
                    ++after;
                }
                const bool is_class = tmpl || (typedefs.count(n) == 0 && find_struct(n) >= 0);
                if (is_class && after < k && (tokens[after].kind == TLParen || tokens[after].kind == TLBrace)) {
                    bool fits = false;
                    if (e.base == 3 && e.pointers == 0 && e.struct_id >= 0) {
                        const StructDef& ed = structs[static_cast<size_t>(e.struct_id)];
                        if (ed.name == n || ed.tmpl == n) fits = true;
                        if (has_ctor_template_taking(e.struct_id, 1)) fits = true;
                        for (const Method& c : ed.methods) {
                            if (c.name != "<ctor>" || c.params.size() != 1) continue;
                            const Type& p = c.params[0];
                            if (p.base == 3 && p.struct_id >= 0 &&
                                (structs[static_cast<size_t>(p.struct_id)].name == n || structs[static_cast<size_t>(p.struct_id)].tmpl == n))
                                fits = true;
                        }
                    }
                    if (!fits) return true;
                }
            }
            if (k < tokens.size() && tokens[k].kind == TComma) ++k;
        }
        return false;
    }
    int lambda_count = 0;
    // While a lambda body is read once only to learn the type of its first return.
    bool lam_probe = false;
    bool lam_probe_seen = false;
    Type lam_probe_type{};
    // The function whose returns the probe looks at (a lambda or a function inside it has its own returns), and
    // whether the first return's expression was a reference (for decltype(auto)).
    std::string lam_probe_fn{};
    bool lam_probe_ref = false;

    // ISO/IEC 14882 [expr]: the binary operators from the loosest to the tightest.
    int prec(Tok op) const {
        if (op == TComma) return 0;
        if (is_assign_op(op)) return 1;
        if (op == TQuestion) return 2;
        if (op == TOrOr) return 3;
        if (op == TAndAnd) return 4;
        if (op == TPipe) return 5;
        if (op == TCaret) return 6;
        if (op == TAmp) return 7;
        if (op == TEq || op == TNe) return 8;
        if (op == TLt || op == TGt || op == TLe || op == TGe) return 9;
        if (op == TShl || op == TShr) return 10;
        if (op == TPlus || op == TMinus) return 11;
        if (op == TStar || op == TSlash || op == TPercent) return 12;
        return -1;
    }

    // The binary operator starting at token i and how many tokens it takes. '>' '>' written together
    // is a right shift and '>' '>=' is '>>='; the lexer keeps them apart so that nested template
    // argument lists close.
    Tok op_at(size_t i, size_t* width) const {
        *width = 1;
        if (i >= tokens.size()) return TEnd;
        if (tokens[i].kind == TGt && i + 1 < tokens.size() && tokens[i + 1].adj) {
            if (tokens[i + 1].kind == TGt) {
                *width = 2;
                return TShr;
            }
            if (tokens[i + 1].kind == TGe) {
                *width = 2;
                return TShrEq;
            }
        }
        return tokens[i].kind;
    }
    // The operator whose last token is token i (the one written before a fold's '...').
    Tok op_ending_at(size_t i, size_t* width) const {
        *width = 1;
        if (i >= 1 && tokens[i].kind == TGt && tokens[i].adj && tokens[i - 1].kind == TGt) {
            *width = 2;
            return TShr;
        }
        return tokens[i].kind;
    }

    // Looks ahead from the current token: stars or '&', a name, then '('.
    bool method_ahead() const {
        size_t i = at;
        while (i < tokens.size() && (tokens[i].kind == TStar || tokens[i].kind == TAmp || tokens[i].kind == TAndAnd)) ++i;
        return i + 1 < tokens.size() && tokens[i].kind == TIdent && tokens[i + 1].kind == TLParen;
    }

    bool skip_body() {
        if (!is(TLBrace)) {
            error = "expected a function body";
            return false;
        }
        int depth = 0;
        while (!is(TEnd)) {
            if (is(TLBrace)) ++depth;
            if (is(TRBrace)) {
                --depth;
                if (depth == 0) {
                    next();
                    return true;
                }
            }
            next();
        }
        error = "unterminated function body";
        return false;
    }

    // ---- overload choice (ISO/IEC 14882 [over.match]) ----
    // The rank of converting the argument to a parameter of type p: 0 exact, 1 promotion, 2 conversion, 3 a
    // user-defined conversion; -1 when it cannot be converted. An argument whose type is not known counts as 1.
    bool derives_from(int sid, int base) const {
        int k = 0;
        int rel = 0;
        return base_offset(sid, base) >= 0 || vbase_route(sid, base, &k, &rel);
    }
    // base reached from class sid only through a virtual base (Round 40, [class.mi] 4): the virtual base's index in
    // sid's vbases and base's offset inside that virtual base's subobject. False for a base with a fixed offset.
    bool vbase_route(int sid, int base, int* k, int* rel) const {
        if (sid < 0 || base < 0 || sid == base || static_cast<size_t>(sid) >= structs.size()) return false;
        if (base_offset(sid, base) >= 0) return false;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        for (size_t i = 0; i < d.vbases.size(); ++i) {
            const int r = base_offset(d.vbases[i], base);
            if (r >= 0) {
                *k = static_cast<int>(i);
                *rel = r;
                return true;
            }
        }
        return false;
    }
    // The address of a virtual base subobject (Round 40): p points at an object of class sid; vbases[k] of sid is at
    //   (char*)p + vbptr + ((int*)*(char**)((char*)p + vbptr))[k + 1]
    // (the table entry is the offset from the table pointer), and the class `to` rel bytes into it. A p with side
    // effects is read once, into a hidden local. `checked` keeps a null pointer null ([conv.ptr] 3).
    Node vbase_ptr(Node p, int sid, int k, int rel, int to_sid, bool checked) {
        const StructDef& d = structs[static_cast<size_t>(sid)];
        Type to;
        to.base = 3;
        to.struct_id = to_sid;
        to.pointers = 1;
        Node assign;
        read_once(&p, &assign, "__vbp");
        Type bytes;
        bytes.base = 2;
        bytes.pointers = 1;
        Type bytes2 = bytes;
        bytes2.pointers = 2;
        Type ints;
        ints.base = 1;
        ints.pointers = 1;
        auto plus = [](Node a, Node b) {
            Node n;
            n.kind = Node::Binary;
            n.op = TPlus;
            n.kids.push_back(std::move(a));
            n.kids.push_back(std::move(b));
            return n;
        };
        auto star = [](Node a) {
            Node n;
            n.kind = Node::Unary;
            n.op = TStar;
            n.kids.push_back(std::move(a));
            return n;
        };
        Node table = star(cast_node(bytes2, plus(cast_node(bytes, p), int_node(d.vbptr))));
        // The entry is a signed 32-bit offset (negative for a virtual base placed before the subobject): widened with
        // its sign before it is added.
        Type wide;
        wide.base = 1;
        wide.wide = true;
        Node entry = cast_node(wide, star(cast_node(ints, plus(std::move(table), int_node(4LL * (k + 1))))));
        Node at = cast_node(to, plus(plus(cast_node(bytes, p), int_node(d.vbptr + rel)), std::move(entry)));
        const bool never_null = (p.kind == Node::Unary && p.op == TAmp) || (p.kind == Node::Name && p.text == "this");
        Node result = std::move(at);
        if (checked && !never_null) {
            Node tern;
            tern.kind = Node::Ternary;
            tern.kids.push_back(p);
            tern.kids.push_back(std::move(result));
            tern.kids.push_back(cast_node(to, int_node(0)));
            result = std::move(tern);
        }
        return after_assign(std::move(assign), std::move(result), to);
    }
    // A pointer p to class sid as a pointer to its base `base`, wherever that base is (a fixed offset or through a
    // virtual base); not checked for null. p itself when base is not a base of sid.
    Node base_subobject(Node p, int sid, int base) {
        const int off = base_offset(sid, base);
        if (off > 0) return offset_ptr(std::move(p), off, base);
        int k = 0;
        int rel = 0;
        if (off < 0 && vbase_route(sid, base, &k, &rel)) return vbase_ptr(std::move(p), sid, k, rel, base, false);
        return p;
    }
    // The object a direct call of member function m passes as this, from a pointer `self` to class sid whose methods
    // list holds m: the subobject of the class that declared it (Round 29: this_adj; Round 40: through the virtual base
    // this_vb when the function was reached through one).
    Node method_this(Node self, int sid, const Method& m) {
        if (m.is_static) return self;
        if (m.this_vb >= 0) self = base_subobject(std::move(self), sid, m.this_vb);
        if (m.this_adj != 0 || m.this_vb >= 0)
            self = offset_ptr(std::move(self), m.this_adj, m.this_sid >= 0 ? m.this_sid : m.owner);
        return self;
    }
    // Set by class_ptr_convert for a cast from a virtual base to a class derived from it, which is ill-formed
    // ([expr.static.cast] 11-12); the cast reports it.
    bool vbase_down_cast_ = false;
    // Where a base class's subobject is in an object of class sid (0 for the class itself, [class.mi]), or -1 when
    // base is not a base of it. With one base per class this is always 0.
    int base_offset(int sid, int base) const {
        if (sid == base) return 0;
        if (sid < 0 || sid >= static_cast<int>(structs.size()) || base < 0) return -1;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        if (d.bases.empty()) return d.base >= 0 ? base_offset(d.base, base) : -1;
        for (const StructDef::BaseInfo& bi : d.bases) {
            const int inner = base_offset(bi.sid, base);
            if (inner >= 0) return bi.off + inner;
        }
        return -1;
    }
    // p moved by off bytes, as a pointer to class sid: the address of a base subobject (off > 0) or, from a base, of
    // the whole object (off < 0) ([conv.ptr] 3, [expr.static.cast] 11).
    Node offset_ptr(Node p, int off, int sid) const {
        Type to;
        to.base = 3;
        to.struct_id = sid;
        to.pointers = 1;
        if (off == 0) return cast_node(to, std::move(p));
        Type bytes;
        bytes.base = 2;
        bytes.pointers = 1;
        Node moved;
        moved.kind = Node::Binary;
        moved.op = off > 0 ? TPlus : TMinus;
        moved.kids.push_back(cast_node(bytes, std::move(p)));
        moved.kids.push_back(int_node(off > 0 ? off : -off));
        return cast_node(to, std::move(moved));
    }
    // The same, keeping a null pointer null: p ? p + off : 0. A value with side effects is computed once, into a
    // hidden local (in a comma expression, so it stays where it was written).
    Node offset_ptr_checked(Node p, int off, int sid) {
        if (off == 0) return p;
        const bool never_null = (p.kind == Node::Unary && p.op == TAmp) || (p.kind == Node::Name && p.text == "this");
        if (never_null) return offset_ptr(std::move(p), off, sid);
        Type to;
        to.base = 3;
        to.struct_id = sid;
        to.pointers = 1;
        Node assign;
        read_once(&p, &assign, "__up");
        Node tern;
        tern.kind = Node::Ternary;
        tern.kids.push_back(p);
        tern.kids.push_back(offset_ptr(p, off, sid));
        tern.kids.push_back(cast_node(to, int_node(0)));
        return after_assign(std::move(assign), std::move(tern), to);
    }
    // For a value the caller reads twice: when *p has side effects (and there is a function to hold a local), the store
    // of its value into a hidden local (named from prefix) goes to *assign and *p becomes that local's name, so it is
    // computed once ([expr.call] 7 and the like). *assign is left as it is otherwise.
    void read_once(Node* p, Node* assign, const char* prefix) {
        if (!has_effects(*p) || cur_locals == nullptr) return;
        Type held;
        if (!static_type(*p, &held)) held = void_ptr();
        held.is_ref = false;
        Local hidden;
        hidden.name = prefix + std::to_string(tmp_count++);
        hidden.type = held;
        place_local(cur_locals, hidden);
        assign->kind = Node::Assign;
        assign->op = TAssign;
        assign->kids.push_back(node_name(hidden.name));
        assign->kids.push_back(std::move(*p));
        *p = node_name(hidden.name);
    }
    // `(assign, value)` of type t when read_once made a store, else value.
    static Node after_assign(Node assign, Node value, const Type& t) {
        if (assign.kind != Node::Assign) return value;
        Node comma;
        comma.kind = Node::Binary;
        comma.op = TComma;
        comma.type = t;
        comma.kids.push_back(std::move(assign));
        comma.kids.push_back(std::move(value));
        return comma;
    }
    // True when `value` is a pointer, an array or a string literal and `to` an arithmetic type other than bool (Round 46):
    // no implicit conversion turns a pointer into a number ([conv.integral], [conv.fpint] and [conv.bool]: only to bool;
    // [expr.reinterpret.cast] 4 needs a cast written out). Before, okay-cl took the address as the number:
    // `s.erase(s.begin())` reached string::erase(size_t) with the pointer as the position (Round 45).
    bool ptr_to_number(const Node& value, const Type& to, std::string* what) const {
        if (to.is_ref || to.pointers != 0 || to.is_array() || to.func_id >= 0 || to.memptr >= 0 || to.memfn >= 0 ||
            to.is_bool || to.tpat != -1 || !(to.base == 1 || to.base == 2 || to.base == 4 || to.base == 5 || to.base == 6))
            return false;
        if (value.kind == Node::IntLit) return false;
        Type from;
        if (!static_type(value, &from)) return false;
        from.is_ref = false;
        if (from.tpat != -1 || from.memptr >= 0 || from.memfn >= 0) return false;
        if (from.pointers == 0 && !from.is_array()) return false;
        *what = "a pointer where a number is wanted (no implicit conversion; a cast is needed)";
        return true;
    }
    // True when `value` is a pointer (or an array) to one arithmetic type and `to` a pointer to another, so no implicit
    // conversion exists ([conv.ptr]: only a null pointer constant, to void*, and to a base class; [conv.qual] adds
    // const only). `const char*` for `const wchar_t*` (here unsigned short) or `const int*` is ill-formed (Round 37:
    // before, okay-cl passed the narrow text's address, and SaveFile.cpp's `_wfopen(p.c_str(), L"wb")` with a narrow
    // path compiled). Only pointers to arithmetic types are compared; enumerations, classes, functions and member
    // pointers are left to the other rules. *what names the two types for the message.
    bool arith_ptr_mismatch(const Node& value, const Type& to, std::string* what) const {
        if (ptr_to_number(value, to, what)) return true;
        if (to.is_ref || to.pointers < 1 || to.is_array() || to.func_id >= 0 || to.memptr >= 0 || to.memfn >= 0)
            return false;
        if (value.kind == Node::IntLit) return false;  // 0, NULL, nullptr: a null pointer constant
        Type from;
        if (!static_type(value, &from)) return false;
        from.is_ref = false;
        if (from.is_array()) {
            from = array_decay(from);
        }
        if (from.pointers != to.pointers || from.func_id >= 0 || from.memptr >= 0 || from.memfn >= 0) return false;
        auto arith = [](const Type& t) {
            return (t.base == 1 || t.base == 2 || t.base == 4 || t.base == 5 || t.base == 6) && !t.is_enum() && t.tpat == -1;
        };
        if (!arith(from) || !arith(to)) return false;
        auto size_of = [](const Type& t) {
            if (t.base == 2) return 1;
            if (t.base == 4) return 2;
            if (t.base == 5) return 4;
            if (t.base == 6) return 8;
            return t.wide ? 8 : 4;
        };
        const bool fl_from = from.base >= 5;
        const bool fl_to = to.base >= 5;
        if (size_of(from) == size_of(to) && fl_from == fl_to && from.is_bool == to.is_bool &&
            (fl_from || from.is_unsigned == to.is_unsigned))
            return false;
        auto name = [&](const Type& t) {
            if (t.is_bool) return std::string("bool");
            if (t.base == 5) return std::string("float");
            if (t.base == 6) return std::string("double");
            std::string s = t.is_unsigned ? "unsigned " : "";
            if (t.base == 2) return s + "char";
            if (t.base == 4) return s + "short (wchar_t)";
            return s + (t.wide ? "long long" : "int");
        };
        *what = "a pointer to " + name(from) + " where a pointer to " + name(to) + " is wanted (no implicit conversion)";
        return true;
    }
    // A value converted to `to`, a pointer to a class: when the value is a pointer to a class derived from it and the
    // base is not at offset 0, the address moves to the base subobject ([conv.ptr] 3). With `down`, a pointer to a
    // base converted to a pointer to a derived class moves back ([expr.static.cast] 11).
    // Two closure classes made from one lambda's tokens with the same members (StructDef::lam_tok; the probe read of a
    // function with a deduced result, then the real one): one type for a return statement.
    bool same_lambda_closure(int a, int b) const {
        if (a < 0 || b < 0 || a == b || a >= static_cast<int>(structs.size()) || b >= static_cast<int>(structs.size()))
            return false;
        const StructDef& x = structs[static_cast<size_t>(a)];
        const StructDef& y = structs[static_cast<size_t>(b)];
        if (x.lam_tok < 0 || x.lam_tok != y.lam_tok || x.size != y.size || x.fields.size() != y.fields.size()) return false;
        for (size_t k = 0; k < x.fields.size(); ++k)
            if (x.fields[k].name != y.fields[k].name || x.fields[k].offset != y.fields[k].offset ||
                !same_type_(x.fields[k].type, y.fields[k].type))
                return false;
        return true;
    }
    // [over.over]: an overload set (static_method_ref) converted to a pointer to a function takes the overload of that
    // function type. True when one was picked.
    static bool is_overload_set(const Node& n) { return n.kind == Node::Block && n.text == "<overload-set>"; }
    int overload_for(const Node& set, const Type& to) const {
        Type t = to;
        t.is_ref = false;
        if (!is_overload_set(set) || t.pointers != 1 || t.func_id < 0 || t.memfn >= 0) return -1;
        for (size_t k = 0; k < set.kids.size(); ++k)
            if (set.kids[k].type.func_id >= 0 && same_signature(set.kids[k].type.func_id, t.func_id))
                return static_cast<int>(k);
        return -1;
    }
    // The free function of an overloaded name that has the function type of `to` (a function pointer): its internal
    // name, or "" ([over.over] 1; Round 39: `calc(&twice, twice)` with twice(int) and twice(int, int) passed the first
    // one for both).
    std::string free_overload_for(const Node& value, const Type& to) const {
        Type t = to;
        t.is_ref = false;
        if (value.kind != Node::Name || !value.kids.empty() || t.pointers != 1 || t.func_id < 0 || t.memfn >= 0 ||
            t.func_id >= static_cast<int>(func_types.size()) || local_visible(value.text))
            return std::string();
        const auto it = ovl.find(value.text);
        if (it == ovl.end() || it->second.size() < 2) return std::string();
        const FuncType& want = func_types[static_cast<size_t>(t.func_id)];
        auto norm = [&](Type x) {
            if (x.is_ref) {
                x.is_ref = false;
                x.rref = false;
                x.pointers += 1;
            }
            x.pconst = false;
            x.is_const = false;
            return cxx_type(x, &structs);
        };
        for (const OvFn& f : it->second) {
            if (f.vararg != want.vararg || f.params.size() != want.params.size()) continue;
            bool same = true;
            for (size_t i = 0; i < f.params.size() && same; ++i) same = norm(f.params[i]) == norm(want.params[i]);
            if (same) return f.internal;
        }
        return std::string();
    }
    bool pick_overload(Node* value, const Type& to) const {
        {
            const std::string free = free_overload_for(*value, to);
            if (!free.empty()) {
                value->text = free;
                return true;
            }
        }
        const int k = overload_for(*value, to);
        if (k < 0) return false;
        Node keep = value->kids[static_cast<size_t>(k)];
        *value = std::move(keep);
        return true;
    }
    void class_ptr_convert(Node* value, const Type& to, bool down = false) {
        if (pick_overload(value, to)) return;
        if (to.memptr >= 0 && to.pointers == 0 && !to.is_ref) {
            if (memptr_null_constant(*value)) {
                *value = memptr_null(to);
                return;
            }
            memptr_convert(value, to, down);
            return;
        }
        if (to.pointers != 1 || to.base != 3 || to.struct_id < 0 || to.is_array() || to.is_ref) return;
        Type from;
        if (!static_type(*value, &from)) return;
        from.is_ref = false;
        if (from.pointers != 1 || from.base != 3 || from.struct_id < 0 || from.is_array() || from.struct_id == to.struct_id)
            return;
        if (from.func_id >= 0 || to.func_id >= 0) return;
        const int up = base_offset(from.struct_id, to.struct_id);
        if (up > 0) {
            *value = offset_ptr_checked(std::move(*value), up, to.struct_id);
            return;
        }
        int vk = 0;
        int vrel = 0;
        if (up < 0 && vbase_route(from.struct_id, to.struct_id, &vk, &vrel)) {
            *value = vbase_ptr(std::move(*value), from.struct_id, vk, vrel, to.struct_id, true);  // Round 40
            return;
        }
        if (!down || up == 0) return;
        const int back = base_offset(to.struct_id, from.struct_id);
        if (back > 0) *value = offset_ptr_checked(std::move(*value), -back, to.struct_id);
        if (back < 0 && vbase_route(to.struct_id, from.struct_id, &vk, &vrel)) {
            vbase_down_cast_ = true;
            error = "a cast from the virtual base " + structs[static_cast<size_t>(from.struct_id)].name + " to " +
                    structs[static_cast<size_t>(to.struct_id)].name + " ([expr.static.cast] 11)";
        }
    }
    // `return value;` of an object of class type t: whether the result must be copy-constructed from it (Round 31). Not
    // for a call or another prvalue (it is made in the result's place), a hidden temporary of this statement, or a
    // local object of this function that its destructor list holds (that object becomes the result).
    bool return_needs_copy(const Node& value, const Type& t) const {
        if (value.kind == Node::Call || value.kind == Node::Ternary || value.kind == Node::Block) return false;
        if (value.kind == Node::Name) {
            const std::string& n = value.text;
            if (n.compare(0, 4, "__bt") == 0 || n.compare(0, 4, "__br") == 0 || n.compare(0, 4, "__tn") == 0 ||
                n.compare(0, 5, "__tmp") == 0 || n.compare(0, 4, "__il") == 0)
                return false;
            for (const auto& scope : dscopes)
                for (const DObj& d : scope)
                    if (d.kind == 0 && d.count == 0 && d.name == n) return false;
            // A local object of a class with no destructor: its bytes are its value. (A by-value parameter of a class
            // with one is copied: the caller destroys it.)
            if (cur_locals != nullptr)
                for (const Local& l : *cur_locals)
                    if (l.name == n && !l.type.is_ref && l.symbol.empty() && !l.is_static)
                        return class_needs_dtor(structs[static_cast<size_t>(t.struct_id)]);
            return true;
        }
        // A member, an element, *p, a call's reference result, std::move(x) (made by the move constructor).
        return value.kind == Node::Field || value.kind == Node::Index || value.kind == Node::Unary;
    }
    // A null pointer constant (nullptr or 0, an integer constant that is not itself a member pointer) converted to a
    // pointer to a data member ([conv.mem] 1).
    static bool memptr_null_constant(const Node& value) {
        return value.kind == Node::IntLit && value.type.memptr < 0 && value.type.base < 5 && value.number == 0;
    }
    // The null pointer to a data member of type t: -1 (Microsoft's representation; offset 0 is a real member).
    static Node memptr_null(const Type& t) {
        Node n = int_node(-1);
        n.type = t;
        n.type.is_const = false;
        return n;
    }
    // Whether an object of type t holds a pointer to a data member (in a member or an element, at any depth).
    bool has_memptr(const Type& t, int depth = 0) const {
        if (t.is_ref || t.pointers > 0 || depth > 16) return false;
        if (t.memptr >= 0) return true;
        if (t.is_array()) return has_memptr(peel_array(t), depth + 1);
        if (t.base != 3 || t.struct_id < 0 || t.struct_id >= static_cast<int>(structs.size())) return false;
        for (const Field& f : structs[static_cast<size_t>(t.struct_id)].fields)
            if (has_memptr(f.type, depth + 1)) return true;
        return false;
    }
    // A braced initializer of a local of type t (already regular, every level braced): a member pointer given as
    // nullptr or 0, or left out, is the null value -1 ([dcl.init.aggr] 5: a member left out is initialized from its
    // default member initializer or else from {}, which for a member pointer is its null value). Members left out
    // before the last member pointer are added as `{}` (zero) so the list reaches it.
    void memptr_fix_list(const Type& t, Node* node) {
        if (!has_memptr(t)) return;
        const bool list = node->kind == Node::Block && node->text == "init";
        if (t.memptr >= 0 && !t.is_array()) {
            if (list && node->kids.size() == 1) *node = node->kids[0];
            if (list && node->kids.empty()) *node = memptr_null(t);
            else class_ptr_convert(node, t);
            return;
        }
        if (!list) return;
        const std::vector<Type> parts = aggregate_parts(t);
        size_t last = 0;  // one past the last part that holds a member pointer
        for (size_t i = 0; i < parts.size(); ++i)
            if (has_memptr(parts[i])) last = i + 1;
        while (node->kids.size() < last) {
            Node empty;
            empty.kind = Node::Block;
            empty.text = "init";
            empty.number = 7;
            const Type& part = parts[node->kids.size()];
            if (obj_needs_ctor(part)) break;  // a member with a constructor is left to it (own limit)
            if (part.memptr >= 0 && !part.is_array()) node->kids.push_back(memptr_null(part));
            else if (has_memptr(part) || part.is_array() || part.base == 3) node->kids.push_back(empty);
            else node->kids.push_back(int_node(0));
        }
        for (size_t i = 0; i < node->kids.size() && i < parts.size(); ++i) memptr_fix_list(parts[i], &node->kids[i]);
    }
    // A pointer to a data member used as a condition ([conv.bool]): `pm != -1` (Round 31, with the representation).
    void memptr_truth(Node* value) {
        Type t;
        if (!static_type(*value, &t) || t.memptr < 0 || t.pointers != 0 || t.is_array()) return;
        Node ne;
        ne.kind = Node::Binary;
        ne.op = TNe;
        ne.kids.push_back(std::move(*value));
        ne.kids.push_back(memptr_null(t));
        *value = std::move(ne);
    }
    // A pointer to a member of class B used as a pointer to a member of a class D derived from B ([conv.mem] 2), or
    // back with static_cast ([expr.static.cast] 12): the offset moves by where B is in D, and null (0) stays null
    // (Round 30: VehicleTuning's members as VehicleController's in BuiltinPropertiesGameplay.cpp).
    void memptr_convert(Node* value, const Type& to, bool down) {
        Type from;
        if (!static_type(*value, &from) || from.memptr < 0 || from.pointers != 0 || from.memptr == to.memptr) return;
        const Type fc = memptr_types()[static_cast<size_t>(from.memptr)].first;
        const Type tc = memptr_types()[static_cast<size_t>(to.memptr)].first;
        if (fc.base != 3 || tc.base != 3 || fc.struct_id < 0 || tc.struct_id < 0 || fc.struct_id == tc.struct_id) return;
        int off = base_offset(tc.struct_id, fc.struct_id);  // B's place in D
        if (off < 0 && down) {
            const int back = base_offset(fc.struct_id, tc.struct_id);
            off = back > 0 ? -back : -1;
            if (back <= 0) return;
        }
        if (off <= 0) return;
        if (value->kind == Node::IntLit) {
            if (static_cast<int32_t>(value->number) != -1) value->number += static_cast<uint64_t>(off);
            value->type = to;
            return;
        }
        // v != -1 ? v + off : -1, with v read once: through a hidden local when it is not a plain name.
        Node read = *value;
        if (read.kind != Node::Name && cur_locals != nullptr) {
            Local hidden;
            hidden.name = "__mp" + std::to_string(tmp_count++);
            hidden.type = from;
            place_local(cur_locals, hidden);
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.kids.push_back(node_name(hidden.name));
            assign.kids.push_back(std::move(read));
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(assign));
            stmt_pre.push_back(std::move(stmt));
            read = node_name(hidden.name);
        } else if (read.kind != Node::Name) {
            return;
        }
        Node moved;
        moved.kind = Node::Binary;
        moved.op = TPlus;
        moved.kids.push_back(read);
        moved.kids.push_back(int_node(off));
        Node valid;
        valid.kind = Node::Binary;
        valid.op = TNe;
        valid.kids.push_back(read);
        valid.kids.push_back(int_node(-1));
        Node tern;
        tern.kind = Node::Ternary;
        tern.kids.push_back(std::move(valid));
        tern.kids.push_back(std::move(moved));
        tern.kids.push_back(int_node(-1));
        *value = cast_node(to, std::move(tern));
    }
    static bool arith_type(const Type& t) {
        return t.pointers == 0 && !t.is_array() && t.base != 3 && t.base != 0 && t.func_id < 0;
    }
    // A reference parameter of an arithmetic type that a const or rvalue reference binds through a temporary when the
    // argument (an lvalue) is of another arithmetic type or is a bit-field ([dcl.init.ref] 5.4.2; Round 41).
    bool converted_ref_arg(const Type& pt, const Node& arg) {
        Type want = pt;
        want.is_ref = false;
        want.rref = false;
        Type from;
        if (!arith_type(want) || !(pt.is_const || pt.pconst || pt.rref) || !static_type(arg, &from) || !arith_type(from))
            return false;
        return from.base != want.base || from.wide != want.wide || from.is_unsigned != want.is_unsigned ||
               from.is_bool != want.is_bool || from.bits >= 0;
    }
    // The conversion function of class sid that yields an arithmetic type like p (or a pointer, for bool), or null.
    // implicit_only leaves out an `explicit` one (named "operator conv:explicit:...").
    const Method* conv_for(int sid, const Type& p, bool implicit_only = false) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return nullptr;
        const Method* any = nullptr;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name.compare(0, 13, "operator conv") != 0) continue;
            if (implicit_only && m.name.compare(0, 23, "operator conv:explicit:") == 0) continue;
            Type r = m.ret;
            r.is_ref = false;
            if (arith_type(p) ? arith_type(r) : (p.pointers == r.pointers && p.base == r.base)) {
                if (r.base == p.base && r.wide == p.wide && r.is_unsigned == p.is_unsigned) return &m;
                if (any == nullptr) any = &m;
            } else if (p.is_bool && r.pointers > 0 && any == nullptr) {
                any = &m;
            }
        }
        return any;
    }
    // An rvalue ([basic.lval]): a call that returns a class by value, the result of std::move, or a hidden temporary.
    bool is_rvalue(const Node& arg) const {
        if (arg.kind == Node::Unary && arg.op == TStar && arg.text == "xval") return true;
        if (arg.kind == Node::Name && (arg.text.compare(0, 4, "__bt") == 0 || arg.text.compare(0, 5, "__tmp") == 0 ||
                                       arg.text.compare(0, 4, "__br") == 0 || arg.text.compare(0, 4, "__il") == 0))
            return true;
        if (arg.kind == Node::Call) {
            Type t;
            return static_type(arg, &t) && t.base == 3 && t.pointers == 0 && !t.is_ref && !t.is_array();
        }
        return false;
    }
    // A constructor of class sid that can make an object from one argument of type a: its first parameter takes a by
    // a standard conversion (or is a's own class), and any other parameters have defaults. Copy and move constructors
    // do not count, and a parameter of another class is not tried, so only one user-defined conversion is made
    // ([over.best.ics] 4). An `explicit` constructor does not count ([class.conv.ctor] 1; Round 35: a time point's
    // `operator-(const time_point&)` took `t - period`, the duration made into a time point).
    bool converts_by_ctor(int sid, const Node& arg, const Type& a, bool templates = true) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return false;
        // A constructor template (std::function's) is taken to accept the argument; its instance is made by the call.
        if (templates && has_ctor_template_taking(sid, 1) &&
            !(a.base == 3 && a.pointers == 0 && !a.is_array() && a.struct_id == sid) && ctor_template_may_take(sid, a))
            return true;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name != "<ctor>" || m.params.empty() || required_args(m.defaults, m.params.size()) > 1) continue;
            if (m.is_explicit) continue;
            Type first = m.params[0];
            if (first.base == 3 && first.pointers == 0 && !first.is_array()) {
                if (first.struct_id == sid) continue;  // copy or move
                if (a.base == 3 && a.pointers == 0 && !a.is_array() &&
                    (a.struct_id == first.struct_id || derives_from(a.struct_id, first.struct_id)))
                    return true;
                continue;
            }
            if (a.base == 3 && a.pointers == 0 && !a.is_array()) continue;
            if (arg_score(arg, first) >= 0) return true;
        }
        return false;
    }
    // The conversion function of class sid, or of one of its bases, whose result is an object of class `to` (or of a
    // class derived from it, or a reference to one), or null ([class.conv.fct] 1, [over.match.copy] 1.2: the conversion
    // functions of the argument's class and of its bases are candidates). implicit_only leaves out an `explicit` one
    // (named "operator conv:explicit:...", [class.conv.fct] 2). Round 43.
    const Method* conv_to_class(int sid, int to, bool implicit_only, int depth = 0) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size()) || to < 0 || depth > 16) return nullptr;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        for (const Method& m : d.methods) {
            if (m.name.compare(0, 13, "operator conv") != 0 || !m.params.empty()) continue;
            if (implicit_only && m.name.compare(0, 23, "operator conv:explicit:") == 0) continue;
            if (m.ret.base == 3 && m.ret.pointers == 0 && !m.ret.is_array() && m.ret.struct_id >= 0 &&
                (m.ret.struct_id == to || derives_from(m.ret.struct_id, to)))
                return &m;
        }
        if (d.bases.empty()) return d.base >= 0 ? conv_to_class(d.base, to, implicit_only, depth + 1) : nullptr;
        for (const StructDef::BaseInfo& bi : d.bases)
            if (const Method* m = conv_to_class(bi.sid, to, implicit_only, depth + 1)) return m;
        return nullptr;
    }
    // The common type of two arithmetic operands of `?:` of different types ([expr.cond] 7.2, the usual arithmetic
    // conversions; Round 43). False when they are of one type or not both arithmetic.
    bool ternary_common(Type ta, Type tb, Type* out) const {
        ta.is_ref = false;
        tb.is_ref = false;
        const auto arith = [](const Type& t) {
            return t.pointers == 0 && !t.is_array() && t.base != 3 && t.base != 0 && t.func_id < 0 && t.memptr < 0;
        };
        if (!arith(ta) || !arith(tb)) return false;
        if (ta.base == tb.base && ta.wide == tb.wide && ta.is_unsigned == tb.is_unsigned && ta.is_bool == tb.is_bool)
            return false;
        Type common;
        if (ta.base == 6 || tb.base == 6) {
            common.base = 6;
        } else if (ta.base == 5 || tb.base == 5) {
            common.base = 5;
        } else {
            Type pl = ta;
            pl.base = 1;
            pl.is_bool = false;
            pl.bits = -1;
            if (ta.base != 1) pl.is_unsigned = false;
            Type pr = tb;
            pr.base = 1;
            pr.is_bool = false;
            pr.bits = -1;
            if (tb.base != 1) pr.is_unsigned = false;
            common = const_common(pl, pr);
            common.is_const = false;
            common.pconst = false;
        }
        *out = common;
        return true;
    }
    // Words for a type in a diagnostic: the class's name, else what kind of value it is.
    std::string type_words(const Type& t) const {
        if (t.base == 3 && t.pointers == 0 && !t.is_array() && t.struct_id >= 0 &&
            t.struct_id < static_cast<int>(structs.size()))
            return "'" + structs[static_cast<size_t>(t.struct_id)].name + "'";
        if (t.pointers > 0 || t.is_array()) return "a pointer";
        return "a number";
    }
    // Copy-initialization of a parameter, a variable or a returned object of class type from one expression
    // ([dcl.init] 17.6.3, [over.match.copy], [over.best.ics] 4): an object of the class or of a class derived from it,
    // or one user-defined conversion: a converting (not explicit) constructor of the class whose parameter takes the
    // value by a standard conversion, or a conversion function of the value's class to the class. Anything else is
    // ill-formed. Round 43: before, an object of an unrelated class (or a pointer, or a number with no converting
    // constructor) was accepted and its bytes copied: `current_path(error_code&)` was called with a path, a silent
    // wrong-code bug (Round 42). Also an object of class type for a number or pointer parameter needs a conversion
    // function ([over.ics.user]). `direct` allows explicit constructors ([dcl.init] 17.6.2: `B b(a);`).
    // True when the value is acceptable; false with `error` set when it is not. Values whose type is not known here are
    // let through.
    bool class_copy_init_ok(const Type& target, const Node& value, bool direct = false) {
        if (value.kind == Node::Block) return true;  // braced lists, overload sets: checked where they are made
        Type p = target;
        p.is_ref = false;
        p.rref = false;
        Type a;
        if (!static_type(value, &a)) return true;
        a.is_ref = false;
        a.rref = false;
        if (a.is_func() || p.is_func() || a.func_id >= 0 || p.func_id >= 0) return true;
        const bool class_value = a.base == 3 && a.pointers == 0 && !a.is_array() && a.struct_id >= 0 && !a.is_enum();
        const bool class_target = p.base == 3 && p.pointers == 0 && !p.is_array() && p.struct_id >= 0 && !p.is_enum();
        if (!class_target) {
            if (!class_value) return true;
            if (p.base == 0 && p.pointers == 0) return true;  // a type not known here
            if (a.struct_id >= static_cast<int>(structs.size()) || structs[static_cast<size_t>(a.struct_id)].name.empty())
                return true;
            // A class object for a number or pointer: a conversion function must make it ([over.ics.user]).
            if (conv_for(a.struct_id, p, !direct) != nullptr) return true;
            for (int walk = structs[static_cast<size_t>(a.struct_id)].base; walk >= 0 && walk < static_cast<int>(structs.size());
                 walk = structs[static_cast<size_t>(walk)].base)
                if (conv_for(walk, p, !direct) != nullptr) return true;
            error = "cannot convert from " + type_words(a) + " to " + type_words(p) + " (no conversion function)";
            return false;
        }
        if (a.base == 0 && a.pointers == 0) return true;  // a type not known here
        if (class_value) {
            if (a.struct_id == p.struct_id || derives_from(a.struct_id, p.struct_id)) return true;
            if (same_but_pointee_const(a.struct_id, p.struct_id)) return true;
            if (conv_to_class(a.struct_id, p.struct_id, !direct) != nullptr) return true;
        }
        if (direct ? converts_by_any_ctor(p.struct_id, value, a) : converts_by_ctor(p.struct_id, value, a)) return true;
        error = "cannot convert from " + type_words(a) + " to " + type_words(p) +
                (class_value ? " (no converting constructor or conversion function)" : " (no converting constructor)");
        return false;
    }
    // Two instances of one class template whose arguments differ only in the const of what a pointer or reference
    // argument points to (`tuple<const S*, int>` and `tuple<S*, int>`). okay-ms keeps that const in a deduced argument
    // but drops it in one written out (parse_type), so the same type written two ways can be two instances; they have
    // the same layout and okay-ms copies one into the other as before Round 43. Own simplification, so that the
    // conversion check refuses nothing that names one type two ways.
    bool same_but_pointee_const(int a, int b) const {
        if (a < 0 || b < 0 || a >= static_cast<int>(structs.size()) || b >= static_cast<int>(structs.size())) return false;
        auto norm = [](std::string n) {
            for (size_t k = 0; k + 3 <= n.size(); ++k)
                if ((n[k] == 'P' || n[k] == 'A') && n[k + 1] == 'E' && n[k + 2] == 'B') n[k + 2] = 'A';
            return n;
        };
        const std::string& na = structs[static_cast<size_t>(a)].name;
        const std::string& nb = structs[static_cast<size_t>(b)].name;
        if (na.find('<') == std::string::npos || na == nb) return false;
        return norm(na) == norm(nb) && size_of_sid(a) == size_of_sid(b);
    }
    // An object of such a twin instance used where class sid is wanted: read as an object of sid (`*(sid*)&arg`; a value
    // that is not an object is put in a hidden local first). True when it changed arg.
    bool retype_const_twin(int sid, Node* arg) {
        Type from;
        if (!class_object_type(*arg, &from) || from.struct_id == sid || !same_but_pointee_const(from.struct_id, sid))
            return false;
        const bool object = arg->kind == Node::Name || arg->kind == Node::Field || arg->kind == Node::Index ||
                            (arg->kind == Node::Unary && arg->op == TStar);
        if (!object) {
            if (cur_locals == nullptr) return false;
            Type held = from;
            held.is_ref = false;
            held.rref = false;
            held.is_const = false;
            held.pconst = false;
            *arg = node_name(materialize_temp(held, std::move(*arg), false));
        }
        Type to;
        to.base = 3;
        to.struct_id = sid;
        to.pointers = 1;
        Node d;
        d.kind = Node::Unary;
        d.op = TStar;
        d.kids.push_back(cast_node(to, node_addr(std::move(*arg))));
        *arg = std::move(d);
        return true;
    }
    int size_of_sid(int sid) const {
        Type t;
        t.base = 3;
        t.struct_id = sid;
        return size_of(t);
    }
    // converts_by_ctor, with explicit constructors too (direct-initialization, [dcl.init] 17.6.2).
    bool converts_by_any_ctor(int sid, const Node& arg, const Type& a) const {
        if (converts_by_ctor(sid, arg, a)) return true;
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return false;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name != "<ctor>" || m.params.empty() || required_args(m.defaults, m.params.size()) > 1 || !m.is_explicit)
                continue;
            if (arg_score(arg, m.params[0]) >= 0) return true;
        }
        return false;
    }
    // Two function types with the same result and parameters (a reference and a pointer to the same type count as the
    // same here, as both are passed as an address).
    bool same_signature(int f1, int f2) const {
        if (f1 == f2) return true;
        if (f1 < 0 || f2 < 0 || f1 >= static_cast<int>(func_types.size()) || f2 >= static_cast<int>(func_types.size()))
            return false;
        const FuncType& a = func_types[static_cast<size_t>(f1)];
        const FuncType& b = func_types[static_cast<size_t>(f2)];
        if (a.params.size() != b.params.size() || a.vararg != b.vararg) return false;
        auto norm = [&](Type t) {
            if (t.is_ref) {
                t.is_ref = false;
                t.rref = false;
                t.pointers += 1;
            }
            t.pconst = false;
            t.is_const = false;
            return cxx_type(t, &structs);
        };
        if (norm(a.ret) != norm(b.ret)) return false;
        for (size_t i = 0; i < a.params.size(); ++i)
            if (norm(a.params[i]) != norm(b.params[i])) return false;
        return true;
    }
    // The number of elements of the braced list whose '{' is token `open` (commas at its own level).
    int braced_count(size_t open) const {
        int depth = 0;
        int count = 0;
        bool any = false;
        for (size_t k = open; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
            const Tok t = tokens[k].kind;
            if (t == TLBrace || t == TLParen || t == TLBrack) {
                if (depth == 1) any = true;
                ++depth;
                continue;
            }
            if (t == TRBrace || t == TRParen || t == TRBrack) {
                if (--depth == 0) break;
                continue;
            }
            if (depth == 1) {
                if (t == TComma) {
                    ++count;
                    any = false;
                } else {
                    any = true;
                }
            }
        }
        return count + (any ? 1 : 0);
    }
    // Can an object of class sid be made from a braced list of n elements ([over.ics.list], [dcl.init.list] 3)? By an
    // initializer-list constructor, a constructor that takes n arguments, or as an aggregate with at least n members.
    bool class_takes_list(int sid, int n) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return true;
        Type list;
        if (n > 0 && has_init_list_ctor(sid, &list)) return true;
        bool any_ctor = false;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name != "<ctor>") continue;
            any_ctor = true;
            if (static_cast<int>(m.params.size()) >= n && static_cast<int>(required_args(m.defaults, m.params.size())) <= n)
                return true;
        }
        if (has_ctor_template(sid)) return true;
        if (any_ctor) return n == 0 && !structs[static_cast<size_t>(sid)].poly;
        return n <= aggregate_capacity(sid) || n == 0;
    }
    // How many items a braced list for an aggregate of class sid may hold with brace elision ([dcl.init.aggr] 16): each
    // member counts once, an array member as many as its elements (and an element that is itself an aggregate as its own
    // count). Round 39: std::array<int, 4> (one member `T _M[4]`) took only one item, so `v.assign(n, {0, 0, 0, 0})`
    // found assign(n, const T&) not viable and took the iterator template (GuidedHuman.cpp).
    int aggregate_capacity(int sid, int depth = 0) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return 0;
        long long total = 0;
        for (const Field& f : structs[static_cast<size_t>(sid)].fields) {
            if (f.name.compare(0, 6, "__vptr") == 0) continue;
            long long one = 1;
            if (f.type.is_array() && !f.type.is_ref) {
                one = f.type.array_len < 0 ? 1 : f.type.array_len;
                for (int d : f.type.more) one *= d;
                const Type elem = peel_array(f.type);
                if (depth < 4 && elem.base == 3 && elem.pointers == 0 && elem.struct_id >= 0 && !elem.is_array() &&
                    is_list_aggregate(elem.struct_id))
                    one *= std::max(1, aggregate_capacity(elem.struct_id, depth + 1));
            }
            total += one;
            if (total > 1000000) return 1000000;
        }
        return static_cast<int>(total);
    }
    int arg_score(const Node& arg, Type p) const {
        if (is_overload_set(arg)) return overload_for(arg, p) >= 0 ? 0 : -1;  // [over.over]
        if (!free_overload_for(arg, p).empty()) return 0;
        if (arg.kind == Node::Block && arg.text == "tokbrace") {
            // A braced list argument ([over.ics.list]): a class parameter takes it by a constructor or as an
            // aggregate (a user-defined conversion); a pointer or a number takes {} or {x} only. Before (Round 28),
            // set.erase({a, b}) chose erase(const T*) (Round 29).
            const int n = braced_count(static_cast<size_t>(arg.number));
            Type q = p;
            q.is_ref = false;
            if (q.pointers > 0 || q.is_array() || q.func_id >= 0) return n <= 1 ? 2 : -1;
            if (q.base != 3) return n <= 1 ? 0 : -1;
            // A std::initializer_list<T> parameter takes any braced list ([over.ics.list] 5; Round 37: v.insert(pos, {a,
            // b, c}) was not viable, and a member template insert of the same name was tried instead).
            if (is_init_list_class(q)) return list_items_misfit(static_cast<size_t>(arg.number), q) ? -1 : 0;
            return class_takes_list(q.struct_id, n) ? 4 : -1;
        }
        Type a;
        if (!static_type(arg, &a)) return 1;
        if (arg.kind == Node::IntLit && arg.text == "char" && a.base == 1) a.base = 2;  // a character literal is a char
        if (arg.kind == Node::IntLit && arg.text == "bool" && a.base == 1) a = bool_type();  // true and false are bool
        const bool want_ref = p.is_ref;
        const bool want_rref = p.rref;
        a.is_ref = false;
        p.is_ref = false;
        if (want_rref && p.pointers == 0 && p.base == 3 && !is_rvalue(arg)) return -1;
        if (a.is_array()) {
            a = array_decay(a);
        }
        if (p.pointers > 0) {
            // A function (or pointer to one) for a function pointer parameter: the signatures decide ([over.ics.scs]),
            // so operator<<(ios_base& (*)(ios_base&)) takes std::hex and the const void* overload does not win.
            if (a.func_id >= 0 && p.func_id >= 0) return same_signature(a.func_id, p.func_id) ? 0 : -1;
            {
                // A pointer to another arithmetic type is not viable ([conv.ptr]; Round 37: `char*` for a
                // `const unsigned char*` parameter ranked as an exact match, so vector<uint8_t>::insert(pos, const T*,
                // const T*) hid the iterator template for a string's chars).
                std::string what;
                if (arith_ptr_mismatch(arg, p, &what)) return -1;
            }
            if (a.pointers == p.pointers && a.base == p.base && (p.base != 3 || a.struct_id == p.struct_id) &&
                (a.func_id >= 0) == (p.func_id >= 0))
                return 0;
            if (p.pointers == 1 && p.base == 0 && a.pointers >= 1) return 2;
            if (a.pointers == 1 && p.pointers == 1 && a.base == 3 && p.base == 3 && derives_from(a.struct_id, p.struct_id))
                return 2;
            if (arg.kind == Node::IntLit && arg.number == 0 && a.pointers == 0 && a.base < 5) return 2;
            return -1;
        }
        if (p.base == 3) {
            if (a.pointers == 0 && a.base == 3 && a.struct_id == p.struct_id)
                return want_ref && !want_rref && is_rvalue(arg) ? 1 : 0;
            if (a.pointers == 0 && a.base == 3 && derives_from(a.struct_id, p.struct_id)) return 2;
            // A user-defined conversion by a converting constructor of the parameter's class ([over.ics.user]): it
            // ranks after every standard conversion. Only by value or through a const reference (a temporary).
            if (p.pointers == 0 && p.struct_id >= 0 && (!want_ref || p.is_const || p.pconst || want_rref) &&
                converts_by_ctor(p.struct_id, arg, a, false))
                return 4;
            // Only by a constructor template, taken to accept any argument without deducing it here: it ranks after a
            // conversion that is known to work (Round 36: VsValue{go->active} with ActiveFlag's operator bool chose
            // VsValue(shared_ptr<Array>) through shared_ptr's constructor template, then failed to deduce it).
            if (p.pointers == 0 && p.struct_id >= 0 && (!want_ref || p.is_const || p.pconst || want_rref) &&
                converts_by_ctor(p.struct_id, arg, a))
                return 6;
            // Or by a conversion function of the argument's class to the parameter's class (path to string).
            if (a.pointers == 0 && a.base == 3 && a.struct_id >= 0 && p.struct_id >= 0 && !a.is_array() &&
                (!want_ref || p.is_const || p.pconst || want_rref))
                for (const Method& cm : structs[static_cast<size_t>(a.struct_id)].methods)
                    if (cm.name.compare(0, 13, "operator conv") == 0 && cm.params.empty() && cm.ret.base == 3 &&
                        cm.ret.pointers == 0 && cm.ret.struct_id == p.struct_id)
                        return 4;
            return -1;
        }
        if (a.pointers > 0) return p.is_bool && p.base == 2 ? 3 : -1;
        // A conversion function (operator bool, operator int) is a user-defined conversion too ([over.ics.user]): it
        // ranks with a converting constructor, so a constructor template that takes the class itself is preferred to
        // `S(int)` reached through `operator bool`.
        if (a.base == 3) {
            // The second standard conversion after the conversion function decides between two of them
            // ([over.ics.rank] 3.3): operator bool to a bool parameter is better than to a float or an int one.
            const Method* cm = conv_for(a.struct_id, p, true);
            if (cm == nullptr) return -1;
            Type r = cm->ret;
            r.is_ref = false;
            const bool same = r.base == p.base && r.wide == p.wide && r.is_bool == p.is_bool && r.pointers == p.pointers &&
                              (r.base >= 5 || r.is_unsigned == p.is_unsigned);
            return same ? 4 : 5;
        }
        if (a.base == 0 || p.base == 0) return -1;
        // A reference to a non-const scalar binds only to an lvalue of that same type ([dcl.init.ref] 5): int& does not
        // take a double, so from_chars(first, last, int_value) does not pick the double overload.
        if (want_ref && !want_rref && !p.is_const && !p.pconst &&
            !(a.base == p.base && a.wide == p.wide && a.is_bool == p.is_bool && (a.base >= 5 || a.is_unsigned == p.is_unsigned)))
            return -1;
        if (a.base == p.base && a.wide == p.wide && a.is_bool == p.is_bool && (a.base >= 5 || a.is_unsigned == p.is_unsigned))
            // int and long, char and signed char: the same size here, but other types ([basic.fundamental]; Round 35):
            // the one written the same is the better match.
            return a.base < 5 && (a.long_word != p.long_word || a.signed_char != p.signed_char) ? 1 : 0;
        if (p.base == 6 && a.base == 5) return 1;
        if (p.base == 1 && !p.wide && !p.is_unsigned && (a.base == 2 || a.base == 4)) return 1;
        return 2;
    }
    // The total rank of a call with these arguments, or -1 when one cannot convert.
    int call_score(const std::vector<Type>& params, const std::vector<Node>& args) const {
        int total = 0;
        for (size_t i = 0; i < args.size() && i < params.size(); ++i) {
            const int r = arg_score(args[i], params[i]);
            if (r < 0) return -1;
            total += r;
        }
        return total;
    }

    // The member function name taking these arguments. Among several of the same name the best match by the
    // ranks above wins; obj_const is 1 for a const object, 0 for a non-const one, -1 when not known.
    // True when a member function (not a template) named `name` can take these arguments: find_method falls back to a
    // method that cannot, which must not hide a member template that can ([over.match.viable]).
    bool has_viable_method(int sid, const std::string& name, const std::vector<Node>& args) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return false;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name != name) continue;
            const bool exact = m.params.size() == args.size();
            if (!exact && !(args.size() < m.params.size() && args.size() >= required_args(m.defaults, m.params.size())))
                continue;
            if (call_score(m.params, args) >= 0) return true;
        }
        return false;
    }
    const Method* find_method(int sid, const std::string& name, size_t nargs, const std::vector<Node>* args = nullptr,
                              int obj_const = -1) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return nullptr;
        const StructDef& def = structs[static_cast<size_t>(sid)];
        if (args != nullptr) {
            const Method* best = nullptr;
            int best_score = 1 << 30;
            const Method* fallback = nullptr;
            for (size_t i = def.methods.size(); i-- > 0;) {
                const Method& m = def.methods[i];
                if (m.name != name) continue;
                const bool exact = m.params.size() == nargs;
                if (!exact && !(nargs < m.params.size() && nargs >= required_args(m.defaults, m.params.size()))) continue;
                if (fallback == nullptr || (exact && fallback->params.size() != nargs)) fallback = &m;
                int score = call_score(m.params, *args);
                if (score < 0) continue;
                if (!exact) score += 100;
                if (obj_const == 1 && !m.is_const) score += 50;
                if (obj_const == 0 && m.is_const) score += 1;
                if (score < best_score) {
                    best_score = score;
                    best = &m;
                }
            }
            return best != nullptr ? best : fallback;
        }
        for (size_t i = def.methods.size(); i-- > 0;)
            if (def.methods[i].name == name && def.methods[i].params.size() == nargs) return &def.methods[i];
        // A function whose last parameters have defaults takes fewer arguments than it has parameters.
        for (size_t i = def.methods.size(); i-- > 0;) {
            const Method& m = def.methods[i];
            if (m.name == name && nargs < m.params.size() && nargs >= required_args(m.defaults, m.params.size())) return &m;
        }
        return nullptr;
    }

    // Free functions that share a name, by the full name ("ns::f"). Every free function is entered, so that an
    // operator function or an overload can be found by its arguments; the first signature keeps the plain
    // internal name, a later one is "name#decorated-parameters".
    struct OvFn {
        std::string sig;
        std::string internal;
        std::string symbol;
        std::vector<Type> params;
        size_t required = 0;
        bool vararg = false;
    };
    std::map<std::string, std::vector<OvFn>> ovl{};

    // A tie-break between overloads whose ranks are equal (Round 47, [over.ics.rank] 3.2.6): of two reference bindings
    // that differ only in cv-qualification, the less qualified one is better, so a non-const lvalue argument prefers
    // `T &` to `const T &` (tests/test_project_context_model.cpp's `Tidy(std::vector<Item>&)` against a file's
    // `Tidy(const std::vector<Item>&)`). And a `T &` cannot bind a const lvalue ([dcl.init.ref] 5.1): such a candidate is
    // put last (call_score does not look at the argument's const), as is one given a literal, an arithmetic result or an
    // address. Only lvalues okay-ms can see are counted: a name, an element, a member, *p.
    int ref_cv_penalty(const std::vector<Type>& params, const std::vector<Node>& args) const {
        int total = 0;
        for (size_t i = 0; i < args.size() && i < params.size(); ++i) {
            const Type& p = params[i];
            if (!p.is_ref || p.rref) continue;
            const Node& a = args[i];
            const bool lvalue = a.kind == Node::Name || a.kind == Node::Index || a.kind == Node::Field ||
                                (a.kind == Node::Unary && a.op == TStar);
            const bool par_const0 = p.pointers == 0 ? (p.is_const || p.pconst) : p.pconst;  // a const T& keeps const in either
            if (!lvalue) {
                // A non-const `T &` of a number or a pointer cannot bind a literal or a computed value ([dcl.init.ref]
                // 5.2; `const int y = 3;` reaches here as the literal 3).
                if (!par_const0 && (p.base != 3 || p.pointers > 0) &&
                    (a.kind == Node::IntLit || a.kind == Node::Binary || (a.kind == Node::Unary && a.op == TAmp)))
                    total += 1000;
                continue;
            }
            Type at;
            if (!static_type(a, &at)) continue;
            const bool arg_const = at.pointers == 0 ? (at.is_const || at.pconst) : at.pconst;
            const bool par_const = par_const0;
            if (par_const && !arg_const) total += 1;
            if (!par_const && arg_const) total += 1000;
        }
        return total;
    }
    // The best of these overloads for the arguments: its internal name, or "" when there are none.
    std::string pick_from(const std::vector<const OvFn*>& list, const std::vector<Node>& args, bool strict = false) const {
        if (list.empty()) return std::string();
        if (list.size() == 1 && !strict) return list[0]->internal;
        const OvFn* best = nullptr;
        const OvFn* fallback = nullptr;
        int best_score = 1 << 30;
        int best_cv = 0;
        for (const OvFn* f : list) {
            const bool exact = f->params.size() == args.size();
            if (!exact && !(args.size() < f->params.size() && args.size() >= f->required) &&
                !(f->vararg && args.size() > f->params.size()))
                continue;
            if (fallback == nullptr || (exact && fallback->params.size() != args.size())) fallback = f;
            int score = call_score(f->params, args);
            if (score < 0) continue;
            if (!exact) score += 100;
            const int cv = ref_cv_penalty(f->params, args);
            if (score < best_score || (score == best_score && best != nullptr && cv < best_cv)) {
                best_score = score;
                best_cv = cv;
                best = f;
            }
        }
        if (strict) return best != nullptr ? best->internal : std::string();
        return best != nullptr ? best->internal : fallback != nullptr ? fallback->internal : list[0]->internal;
    }
    // The best overload of `base` (the full name) for these arguments, or "" when base has no entry.
    std::string pick_free(const std::string& base, const std::vector<Node>& args) const {
        const auto it = ovl.find(base);
        if (it == ovl.end()) return std::string();
        std::vector<const OvFn*> list;
        for (const OvFn& f : it->second) list.push_back(&f);
        return pick_from(list, args);
    }
    // A bare call `name(args)` that found a function of its own (so the using-directives were not looked in): the
    // functions of the namespaces named by `using namespace` are candidates too ([namespace.udir] 2: their names are
    // found as if declared in the enclosing namespace, so both sets take part in one overload resolution, [over.match]).
    // Returns the internal name of a function from those namespaces when it is a strictly better match than every
    // function of the own name, else "" (the own name's choice stays). Only the directives in effect at the call count
    // (using_lines): one in a block ends with the block. Round 47.
    std::string pick_with_using(const std::string& name, const std::vector<Node>& args) const {
        if (name.find("::") != std::string::npos || using_namespaces.empty()) return std::string();
        const auto own = ovl.find(name);
        if (own == ovl.end()) return std::string();
        std::vector<const OvFn*> list;
        std::set<std::string> theirs;
        for (size_t u = 0; u < using_namespaces.size(); ++u) {
            if (!using_in_effect(u)) continue;
            const std::string& ns = using_namespaces[u];
            std::string open = current_ns;
            for (;;) {
                const std::string candidate = (open.empty() ? std::string() : open + "::") + ns + "::" + name;
                const auto it = ovl.find(candidate);
                if (it != ovl.end() && candidate != name)
                    for (const OvFn& f : it->second)
                        if (theirs.insert(f.internal).second) list.push_back(&f);
                if (open.empty()) break;
                const size_t cut = open.rfind("::");
                open = cut == std::string::npos ? std::string() : open.substr(0, cut);
            }
        }
        if (list.empty()) return std::string();
        for (const OvFn& f : own->second) list.push_back(&f);
        const std::string best = pick_from(list, args, true);
        return theirs.count(best) != 0 ? best : std::string();
    }
    // The same over every namespace: the functions called `name` (an operator is found in the namespaces of
    // its operands in the standard; here every namespace is looked at).
    std::string pick_any_ns(const std::string& name, const std::vector<Node>& args, bool strict = false) const {
        std::vector<const OvFn*> list;
        for (const auto& entry : ovl) {
            const std::string& key = entry.first;
            if (key == name || (key.size() > name.size() + 2 && key.compare(key.size() - name.size(), name.size(), name) == 0 &&
                                key.compare(key.size() - name.size() - 2, 2, "::") == 0))
                for (const OvFn& f : entry.second) list.push_back(&f);
        }
        return pick_from(list, args, strict);
    }

    static bool same_shape(const Type& a, const Type& b) {
        return a.base == b.base && a.pointers == b.pointers && a.is_ref == b.is_ref && a.rref == b.rref &&
               a.struct_id == b.struct_id;
    }
    static bool is_copy_param(const Method& m, int sid) {
        return m.name == "<ctor>" && m.params.size() == 1 && m.params[0].is_ref && !m.params[0].rref &&
               m.params[0].base == 3 && m.params[0].pointers == 0 && m.params[0].struct_id == sid;
    }
    static bool is_move_param(const Method& m, int sid) {
        return m.name == "<ctor>" && m.params.size() == 1 && m.params[0].is_ref && m.params[0].rref &&
               m.params[0].base == 3 && m.params[0].pointers == 0 && m.params[0].struct_id == sid;
    }
    const Method* copy_ctor(int sid) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return nullptr;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods)
            if (is_copy_param(m, sid)) return &m;
        return nullptr;
    }
    // Chooses among constructors with this many arguments: an argument that is an object of the
    // class picks the copy constructor, anything else the others.
    const Method* find_ctor(int sid, const std::vector<Node>& args) const {
        const StructDef& def = structs[static_cast<size_t>(sid)];
        const Method* best = nullptr;
        int best_score = -1;
        for (const Method& m : def.methods) {
            if (m.name != "<ctor>") continue;
            // A constructor whose last parameters have defaults takes fewer arguments ([dcl.fct.default]).
            const bool exact = m.params.size() == args.size();
            if (!exact && !(args.size() < m.params.size() && required_args(m.defaults, m.params.size()) <= args.size())) continue;
            if (args.size() == 1) {
                Type at;
                bool is_obj = static_type(args[0], &at) && at.base == 3 && at.pointers == 0 && !at.is_array();
                if (is_obj) {
                    // The object is of the class or of a class derived from it.
                    bool related = false;
                    for (int walk = at.struct_id; walk >= 0; walk = structs[static_cast<size_t>(walk)].base)
                        if (walk == sid) related = true;
                    is_obj = related;
                }
                if (is_obj != (is_copy_param(m, sid) || is_move_param(m, sid))) continue;
            }
            // Of several constructors of one arity the best match by the ranks of [over.match] wins; a tie, or no
            // viable one, goes to the one declared last (the order used before).
            int score = args.empty() ? 0 : call_score(m.params, args);
            if (score >= 0 && !exact) score += 1;  // an exact count wins a tie
            if (best == nullptr || best_score < 0 || (score >= 0 && score <= best_score)) {
                best = &m;
                best_score = score;
            }
        }
        if (best == nullptr && args.size() == 1) {
            // An object of the class itself and no copy constructor: not a call of some other one-argument constructor.
            Type at;
            if (static_type(args[0], &at) && at.base == 3 && at.pointers == 0 && !at.is_array() && at.struct_id == sid)
                return nullptr;
        }
        if (best == nullptr) return find_method(sid, "<ctor>", args.size());
        return best;
    }
    bool class_has_copy(int sid) const { return copy_ctor(sid) != nullptr; }
    // operator= of class sid taking `const C&` or `C&` (or C by value), or `C&&` with move (Round 37).
    const Method* assign_op(int sid, bool move) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return nullptr;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods) {
            if (m.name != "operator=" || m.params.size() != 1 || m.is_static) continue;
            if (m.implicit && !m.implicit_assign) continue;
            const Type& p = m.params[0];
            if (p.base != 3 || p.pointers != 0 || p.struct_id != sid) continue;
            if (move ? (p.is_ref && p.rref) : !(p.is_ref && p.rref)) return &m;
        }
        return nullptr;
    }
    bool has_any_assign(int sid) const { return assign_op(sid, false) != nullptr || assign_op(sid, true) != nullptr; }
    // The parts of a class (bases, then members) for the implicit special members: their classes, -1 for a part that is
    // not of class type; arrays of objects count by their element class.
    std::vector<int> part_classes(const StructDef& def, int self) const {
        std::vector<int> out;
        for (int w : def.vbases) out.push_back(w);  // Round 40
        for (const StructDef::BaseInfo& bi : def.bases) out.push_back(bi.sid);
        for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi) {
            const Field& f = def.fields[fi];
            if (f.name.compare(0, 6, "__vptr") == 0 || f.vb >= 0) continue;
            const Type& ft = f.type;
            if (ft.base == 3 && ft.pointers == 0 && !ft.is_ref && ft.struct_id >= 0 && ft.struct_id != self)
                out.push_back(ft.struct_id);
            else
                out.push_back(-1);
        }
        return out;
    }
    // The implicit copy and move assignment operators and the implicit move constructor of a class that declares none
    // ([class.copy.assign] 2, 4; [class.copy.ctor] 8), made only when a base or member has its own operator= or move
    // constructor (otherwise the bytes are copied, as before Round 37) and every part can be assigned or made that way.
    // Before Round 37 `a = b;` for a struct with a std::string member copied the string's bytes (both then owned one
    // buffer), and moving a struct with a unique_ptr member left the source owning the object too.
    bool implicit_special_members(StructDef* def, int self, bool user_copy, bool has_dtor) {
        bool user_copy_assign = false;
        bool user_move_assign = false;
        bool user_move = false;
        for (const Method& m : def->methods) {
            if (m.name == "operator=" && m.params.size() == 1 && m.params[0].base == 3 && m.params[0].pointers == 0 &&
                m.params[0].struct_id == self) {
                if (m.params[0].is_ref && m.params[0].rref) user_move_assign = true;
                else user_copy_assign = true;
            }
            if (is_move_param(m, self)) user_move = true;
        }
        const std::vector<int> parts = part_classes(*def, self);
        // A class with virtual bases is never assigned by its bytes (Round 40): they would overwrite the table pointer
        // and the parts of a larger object that it is a base of.
        bool any_assign = !def->vbases.empty();
        bool copy_assignable = true;
        bool move_assign_needed = false;
        bool any_move_ctor = false;
        bool move_constructible = true;
        for (int sid : parts) {
            if (sid < 0) continue;
            const bool ca = assign_op(sid, false) != nullptr;
            const bool ma = assign_op(sid, true) != nullptr;
            if (ca || ma) any_assign = true;
            if (ma) move_assign_needed = true;
            if (!ca && ma) copy_assignable = false;
            if (has_move_ctor(sid)) any_move_ctor = true;
            if (!has_move_ctor(sid) && !class_has_copy(sid) && class_needs_ctor(structs[static_cast<size_t>(sid)]) &&
                !has_ctor_template(sid))
                move_constructible = false;
        }
        Type self_ref;
        self_ref.base = 3;
        self_ref.struct_id = self;
        self_ref.is_ref = true;
        Type self_rref = self_ref;
        self_rref.rref = true;
        Type result = self_ref;
        auto add_assign = [&](const Type& param) {
            Method m;
            m.name = "operator=";
            m.ret = result;
            m.params.push_back(param);
            m.param_names.push_back("__o");
            m.implicit = true;
            m.implicit_assign = true;
            m.has_body = true;
            m.body_at = 1;
            return add_method(def, self, std::move(m));
        };
        if (!user_copy_assign && any_assign && copy_assignable) {
            Type cref = self_ref;
            cref.is_const = true;
            cref.pconst = true;
            if (!add_assign(cref)) return false;
        }
        const bool no_user_special = !user_copy && !user_copy_assign && !user_move && !user_move_assign && !has_dtor;
        if (no_user_special && move_assign_needed) {
            if (!add_assign(self_rref)) return false;
        }
        if (no_user_special && any_move_ctor && move_constructible) {
            Method m;
            m.name = "<ctor>";
            m.ret.base = 3;
            m.ret.struct_id = self;
            m.ret.pointers = 1;
            m.params.push_back(self_rref);
            m.param_names.push_back("__o");
            m.implicit = true;
            m.implicit_copy = true;
            m.implicit_move = true;
            m.has_body = true;
            m.body_at = 1;
            if (!add_method(def, self, std::move(m))) return false;
        }
        return true;
    }
    // An rvalue of the object p points at (std::move(*p)): what `T&&` parameters bind to.
    static Node xvalue_of(Node p) {
        Node d;
        d.kind = Node::Unary;
        d.op = TStar;
        d.text = "xval";
        d.kids.push_back(std::move(p));
        return d;
    }
    const Method* move_ctor(int sid) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size())) return nullptr;
        for (const Method& m : structs[static_cast<size_t>(sid)].methods)
            if (is_move_param(m, sid)) return &m;
        return nullptr;
    }
    bool has_move_ctor(int sid) const { return move_ctor(sid) != nullptr; }
    // The object (not a pointer or array) is an lvalue expression of a class with a copy constructor.
    bool wants_copy(const Type& t, const Node& arg) const {
        if (!(t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 && !t.is_array())) return false;
        if (!class_has_copy(t.struct_id) && !has_move_ctor(t.struct_id)) return false;
        Type at;
        if (!(arg.kind == Node::Name || arg.kind == Node::Field || arg.kind == Node::Index ||
              (arg.kind == Node::Unary && arg.op == TStar)))
            return false;
        return static_type(arg, &at) && at.base == 3 && at.pointers == 0 && at.struct_id == t.struct_id &&
               !at.is_array();
    }
    // A value of class t that is not an object (a call returning t by value): it initializes an object of t in place.
    bool class_prvalue(const Type& t, const Node& value) const {
        if (!(t.base == 3 && t.pointers == 0 && !t.is_ref && t.struct_id >= 0 && !t.is_array())) return false;
        if (value.kind == Node::Name || value.kind == Node::Field || value.kind == Node::Index ||
            (value.kind == Node::Unary && value.op == TStar))
            return false;
        Type vt;
        return static_type(value, &vt) && vt.base == 3 && vt.pointers == 0 && !vt.is_ref && vt.struct_id == t.struct_id &&
               !vt.is_array();
    }
    struct Temp {
        std::string name;
        int sid = -1;
        // A by-value argument the caller made (Round 37): its exception record. At the end of the statement the record
        // is taken off the list, and the object is destroyed only if the call it was made for was never reached
        // (`c && f(C(1))`); otherwise the callee owns and destroys it.
        // Round 38: every statement temporary with a destructor made in a file that throws or catches has a record
        // (add_stmt_temp), so unwinding destroys it when a later part of the statement throws ([except.ctor] 2).
        std::string rec{};
        bool handed = false;  // the record belongs to a by-value argument that a call takes over
        bool kept = false;    // the object outlives the statement (return of a temporary): only the record ends
    };
    // A temporary of class sid, made by the last statement in stmt_pre, that the end of the statement destroys
    // (stmt_temps). In a file with exceptions it is recorded right after it is made (Round 38; before, `f().g()` with g
    // throwing and `h(C(1), boom())` left the temporary alive).
    void add_stmt_temp(const std::string& name, int sid) {
        Temp t{name, sid};
        if (eh_ && cur_locals != nullptr && find_method(sid, "<dtor>", 0) != nullptr) {
            const long before = eh_records_given_;
            if (!eh_push_object(&stmt_pre, node_addr(node_name(name)), sid, 0, cur_locals)) return;
            if (eh_records_given_ > before) t.rec = last_eh_record_;
        }
        stmt_temps.push_back(std::move(t));
    }
    // The statement's temporaries have ended (Round 45, at the end of the statement that made them, [class.temporary] 4):
    // their records are off the runtime's list and their bytes can be given to later locals; one the statement hands on
    // (kept, a return's object) keeps its bytes.
    void end_stmt_temps(std::vector<Local>* locals, const std::vector<Temp>& temps) {
        for (const Temp& t : temps) {
            eh_free_record(locals, t.rec);
            if (!t.kept) release_named(locals, t.name);
        }
    }
    // The end actions of `temps`, latest first, appended to `out`.
    bool temp_ends(const std::vector<Temp>& temps, std::vector<Node>* out) {
        for (size_t ti = temps.size(); ti-- > 0;) {
            Node end;
            if (!temp_end_call(temps[ti], &end)) return false;
            out->push_back(std::move(end));
        }
        return true;
    }
    // The statement-end action for a temporary: its destructor, or for a handed-over argument the runtime's
    // __okay_eh_end_arg.
    bool temp_end_call(const Temp& t, Node* out) {
        if (!t.rec.empty()) {
            *out = eh_call(t.kept ? "__okay_eh_unlink" : "__okay_eh_end_arg", {node_name(t.rec)});
            return true;
        }
        return special_call(t.sid, "<dtor>", node_addr(node_name(t.name)), {}, out);
    }
    // `arg` names a temporary of this statement made before it (stmt_pre) of the parameter's class: it becomes the
    // by-value argument itself. Without exceptions in the file it only leaves the statement's list (the callee destroys
    // it); with them it gets a record, pushed after it is made, that the call hands over (Node::handoff).
    bool hand_over_temp(const Type& pt, Node* arg) {
        for (size_t i = stmt_temps.size(); i-- > 0;) {
            Temp& t = stmt_temps[i];
            if (t.name != arg->text) continue;
            if (t.sid != pt.struct_id || t.handed) return false;
            if (!t.rec.empty()) {
                // Recorded when it was made (add_stmt_temp): the call takes the same record over.
                t.handed = true;
                arg->handoff = t.rec;
                return true;
            }
            if (!eh_) {
                stmt_temps.erase(stmt_temps.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
            const Method* dm = find_method(t.sid, "<dtor>", 0);
            if (dm == nullptr) return false;
            const std::string rec = eh_record_local(cur_locals, 4);
            stmt_pre.push_back(rec_store(rec, 1, int_node(0)));
            stmt_pre.push_back(rec_store(rec, 2, node_addr(node_name(t.name))));
            stmt_pre.push_back(rec_store(rec, 3, node_name(dm->qname)));
            stmt_pre.push_back(eh_call("__okay_eh_push", {node_name(rec)}));
            t.rec = rec;
            t.handed = true;
            arg->handoff = rec;
            return true;
        }
        return false;
    }
    std::vector<Temp> stmt_temps{};
    // Round 45: temporaries of the statement being read that have nothing to destroy (a closure that captures only
    // references): at the end of the statement their bytes are given back like those of stmt_temps.
    std::vector<std::string> stmt_storage_{};
    std::vector<Node> stmt_pre{};
    bool keep_cond_value(Node* cond, const std::vector<Temp>& temps, std::vector<Local>* locals, std::vector<Node>* stmts,
                         std::string* hidden_name);
    bool branch_ternary(Node* out, Node* mid, Node* els, std::vector<Node>* mid_pre, std::vector<Temp>* mid_temps,
                        std::vector<Node>* els_pre, std::vector<Temp>* els_temps, bool* handled);
    int tmp_count = 0;

    // A hidden local of type t given `value` before the statement (stmt_pre), destroyed after it when its class has a
    // destructor (stmt_temps). Returns its name.
    // destroy = false: the object is handed to a callee as a by-value argument, which destroys it (see adjust_args).
    // `name = value;` as the initialization of a hidden local (Assign with number 1), and that as a statement.
    Node init_assign(const std::string& name, Node value) const {
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.number = 1;
        assign.kids.push_back(node_name(name));
        assign.kids.push_back(std::move(value));
        return assign;
    }
    Node init_stmt(const std::string& name, Node value) const {
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(init_assign(name, std::move(value)));
        return stmt;
    }
    // A hidden local of the block holding a value of t without its reference and const (what a reference is bound to).
    std::string held_local(const char* prefix, const Type& t, std::vector<Local>* locals) {
        Local held;
        held.name = prefix + std::to_string(tmp_count++);
        held.type = t;
        held.type.is_ref = false;
        held.type.rref = false;
        held.type.is_const = false;
        held.type.pconst = false;
        place_local(locals, held);
        return held.name;
    }
    std::string materialize_temp(const Type& t, Node value, bool destroy = true) {
        Local hidden;
        hidden.name = "__bt" + std::to_string(tmp_count++);
        hidden.type = t;
        place_local(cur_locals, hidden);
        stmt_pre.push_back(init_stmt(hidden.name, std::move(value)));
        if (destroy && t.base == 3 && t.pointers == 0 && t.struct_id >= 0 &&
            class_needs_dtor(structs[static_cast<size_t>(t.struct_id)]))
            add_stmt_temp(hidden.name, t.struct_id);
        return hidden.name;
    }
    // Arguments for a call: a reference parameter gets the address of its argument, a class
    // parameter with a copy constructor gets a copy made by that constructor into a hidden local
    // (destroyed after the statement).
    bool adjust_args(const std::vector<Type>& params, std::vector<Node>* args, size_t first = 0) {
        for (size_t i = first; i < args->size() && i - first < params.size(); ++i) {
            const Type& pt = params[i - first];
            Node& arg = (*args)[i];
            const bool from_braces = arg.kind == Node::Block && arg.text == "tokbrace";
            if (from_braces) {
                const size_t saved = at;
                at = static_cast<size_t>(arg.number);
                Node made;
                bool ok;
                if (is_init_list_class(pt)) {
                    ok = init_list_temp(pt, &made);
                } else if (pt.base == 3 && pt.pointers == 0 && pt.struct_id >= 0) {
                    ok = braced_temp(pt.struct_id, &made);
                } else if (tokens[at + 1].kind == TRBrace) {
                    made.kind = Node::IntLit;
                    made.number = 0;
                    made.type.base = 1;
                    ok = true;
                } else {
                    next();
                    ok = parse_expr(1, &made);
                }
                at = saved;
                if (!ok) return false;
                arg = std::move(made);
            }
            pick_overload(&arg, pt);  // &C::f of overloaded static members: the one of the parameter's type
            if (!from_braces && pt.base == 3 && pt.pointers == 0 && !pt.is_array() && pt.struct_id >= 0)
                retype_const_twin(pt.struct_id, &arg);
            if (!from_braces) {
                // The argument must convert to the parameter (Round 43, [over.match.viable] 3, [dcl.init] 17.6.3): a
                // function chosen as the only one of its name, or as the fallback when none was viable, was called
                // with any class object and the bytes copied.
                if (!class_copy_init_ok(pt, arg)) return false;
                // An object of an unrelated class whose conversion function makes the parameter's class: called here,
                // and its result is the argument (by value or bound to a const reference). Before, only a const
                // reference parameter called it (Round 29), and a by-value one read the other class's bytes.
                Type from;
                if (pt.base == 3 && pt.pointers == 0 && !pt.is_array() && pt.struct_id >= 0 && class_object_type(arg, &from) &&
                    from.struct_id != pt.struct_id && !derives_from(from.struct_id, pt.struct_id) &&
                    !converts_by_ctor(pt.struct_id, arg, from)) {
                    if (const Method* cm = conv_to_class(from.struct_id, pt.struct_id, true)) {
                        std::vector<Node> none;
                        Node converted;
                        const std::string cname = cm->name;
                        if (!method_call(&converted, std::move(arg), false, cname, {}, &none)) return false;
                        arg = std::move(converted);
                    }
                }
            }
            {
                // A class object for a number parameter: its conversion function makes the value ([over.ics.user],
                // [class.conv.fct]; Round 34: `take(g)` with `operator int` passed the object's bytes as the int, a
                // silent wrong value).
                Type from;
                Type want = pt;
                want.is_ref = false;
                want.rref = false;
                if (!from_braces && arith_type(want) && (!pt.is_ref || pt.is_const || pt.pconst) &&
                    class_object_type(arg, &from) && conv_for(from.struct_id, want, true) != nullptr) {
                    if (!convert_class(&arg, want)) return false;
                }
            }
            if (pt.pointers > 0 && !pt.is_ref && !pt.is_array() && !(arg.kind == Node::IntLit && arg.number == 0) &&
                arg.kind != Node::Ternary && !from_braces) {
                // An integer is not converted to a pointer parameter ([conv.ptr] 1: only a null pointer constant is);
                // before, f('x') reached a const char* parameter as an address. (c ? 0 : p is a pointer; a braced
                // argument is left as before: see the note on overloads in the plan.)
                Type from;
                if (static_type(arg, &from) && from.pointers == 0 && !from.is_array() && !from.is_ref && !from.is_func() &&
                    (from.base == 1 || from.base == 2 || from.base == 4) && !from.is_enum()) {
                    error = "an integer argument for a pointer parameter (no conversion)";
                    return false;
                }
                std::string what;
                if (arith_ptr_mismatch(arg, pt, &what)) {
                    error = what;
                    return false;
                }
            }
            if (!from_braces) {
                // A pointer for a number parameter (Round 46, [conv.integral]): no conversion. An int& given a pointer is
                // the same mistake.
                Type want = pt;
                want.is_ref = false;
                want.rref = false;
                std::string what;
                if (ptr_to_number(arg, want, &what)) {
                    error = what;
                    return false;
                }
            }
            {
                Type from;
                if (cur_locals != nullptr && (pt.is_ref || !wants_copy(pt, arg)) && pt.base == 3 && pt.pointers == 0 &&
                    !pt.is_array() && pt.struct_id >= 0 &&
                    class_needs_ctor(structs[static_cast<size_t>(pt.struct_id)]) && static_type(arg, &from) &&
                    !(from.base == 3 && from.pointers == 0 && !from.is_array() &&
                      (from.struct_id == pt.struct_id || derives_from(from.struct_id, pt.struct_id) ||
                       !converts_by_ctor(pt.struct_id, arg, from))) &&
                    !(from.base == 0 && from.pointers == 0)) {
                    // const C& given a value that is not a class object ("abc" for a const std::string&): a temporary C
                    // is made from it by a converting constructor ([dcl.init.ref], [over.ics.user]) and bound to the
                    // reference; it is destroyed after the statement.
                    Local hidden;
                    hidden.name = "__bt" + std::to_string(tmp_count++);
                    hidden.type = pt;
                    hidden.type.is_ref = false;
                    hidden.type.rref = false;
                    hidden.type.is_const = false;
                    hidden.type.pconst = false;
                    place_local(cur_locals, hidden);
                    std::vector<Node> cargs;
                    cargs.push_back(std::move(arg));
                    Node call;
                    // Only one user-defined conversion is made for an argument ([over.best.ics] 4): the constructor's
                    // own arguments are not converted again by this path.
                    ++conv_depth;
                    const bool made = conv_depth <= 1 &&
                                      special_call(pt.struct_id, "<ctor>", node_addr(node_name(hidden.name)), std::move(cargs), &call);
                    --conv_depth;
                    if (!made) {
                        if (error.empty()) error = "no conversion to " + structs[static_cast<size_t>(pt.struct_id)].name;
                        return false;
                    }
                    stmt_pre.push_back(std::move(call));
                    // A by-value parameter is destroyed by the callee (see below); a reference's temporary here.
                    const bool dtor = class_needs_dtor(structs[static_cast<size_t>(pt.struct_id)]);
                    if (pt.is_ref && dtor) add_stmt_temp(hidden.name, pt.struct_id);
                    arg = pt.is_ref ? node_addr(node_name(hidden.name)) : node_name(hidden.name);
                    if (!pt.is_ref && dtor && eh_) {
                        // Until the call it belongs to the caller: unwinding destroys it if an argument evaluated
                        // after it throws (Round 37; before, it was never destroyed then).
                        std::vector<Node> rec_nodes;
                        const size_t before = rec_nodes.size();
                        if (!eh_push_object(&rec_nodes, node_addr(node_name(hidden.name)), pt.struct_id, 0, cur_locals))
                            return false;
                        if (rec_nodes.size() > before) {
                            const std::string rec = last_eh_record_;
                            for (Node& n : rec_nodes) stmt_pre.push_back(std::move(n));
                            arg.handoff = rec;
                            stmt_temps.push_back(Temp{hidden.name, pt.struct_id, rec, true});
                        }
                    }
                    continue;
                }
            }
            if (pt.is_ref && pt.base == 3 && pt.pointers == 0 && !pt.is_array() && pt.struct_id >= 0) {
                // const string& given a filesystem::path: the argument's conversion function to the parameter's class
                // ([over.ics.user], [class.conv.fct]) makes the object the reference is bound to (Round 29; before, the
                // path's bytes were taken as a string).
                Type from;
                if (static_type(arg, &from) && from.base == 3 && from.pointers == 0 && !from.is_array() &&
                    from.struct_id >= 0 && from.struct_id != pt.struct_id && !derives_from(from.struct_id, pt.struct_id)) {
                    for (const Method& cm : structs[static_cast<size_t>(from.struct_id)].methods) {
                        if (cm.name.compare(0, 13, "operator conv") != 0 || !cm.params.empty() || cm.ret.base != 3 ||
                            cm.ret.pointers != 0 || cm.ret.struct_id != pt.struct_id)
                            continue;
                        std::vector<Node> none;
                        Node converted;
                        const std::string cname = cm.name;
                        if (!method_call(&converted, std::move(arg), false, cname, {}, &none)) return false;
                        arg = std::move(converted);
                        break;
                    }
                }
            }
            if (pt.is_ref && arg.kind == Node::Binary && arg.op == TComma && arg.kids.size() == 2 &&
                (arg.kids[1].kind == Node::Name || arg.kids[1].kind == Node::Field || arg.kids[1].kind == Node::Index ||
                 (arg.kids[1].kind == Node::Unary && arg.kids[1].op == TStar))) {
                // `(e, obj)` for a reference parameter: the comma's value is obj ([expr.comma] 1), so the reference is
                // bound to obj: (e, &obj). Round 43 (before, the comma had the left operand's type and the int overload
                // was taken: `h((k = 4, std::string("abc")))`).
                Type rt;
                if (static_type(arg.kids[1], &rt)) {
                    Node right = node_addr(std::move(arg.kids[1]));
                    Node both;
                    both.kind = Node::Binary;
                    both.op = TComma;
                    rt.is_ref = false;
                    rt.rref = false;
                    rt.pointers += 1;
                    both.type = rt;
                    both.kids.push_back(std::move(arg.kids[0]));
                    both.kids.push_back(std::move(right));
                    arg = std::move(both);
                    continue;
                }
            }
            if (pt.is_ref) {
                // The name of a function is not an object: a reference to a function pointer is bound to a temporary
                // holding its address.
                const bool object = (arg.kind == Node::Name && !names_function(arg.text)) || arg.kind == Node::Field ||
                                    arg.kind == Node::Index || (arg.kind == Node::Unary && arg.op == TStar);
                if (object && cur_locals != nullptr && converted_ref_arg(pt, arg)) {
                    // `const int&` (or `int&&`) given an lvalue of another arithmetic type, or a bit-field: the reference
                    // is bound to a temporary of its own type made from the value ([dcl.init.ref] 5.4.2). Made where the
                    // argument is evaluated ((__bt = x), &__bt). Round 41: the object's own address was passed, and the
                    // callee read four bytes of a one-byte uint8_t (`std::vector<int>::push_back(b)`, brotli_writer.hpp).
                    const std::string held = held_local("__bt", pt, cur_locals);
                    Node both;
                    both.kind = Node::Binary;
                    both.op = TComma;
                    both.kids.push_back(init_assign(held, std::move(arg)));
                    both.kids.push_back(node_addr(node_name(held)));
                    arg = std::move(both);
                    continue;
                }
                if (!object && cur_locals != nullptr) {
                    // A reference bound to a temporary: the value goes into a hidden local first.
                    Type held = pt;
                    held.is_ref = false;
                    arg = node_addr(node_name(materialize_temp(held, std::move(arg))));
                    continue;
                }
                Node a = node_addr(std::move(arg));
                arg = std::move(a);
                // A reference to a base class bound to an object of a derived class: the base subobject ([dcl.init.ref]).
                Type to_ptr = pt;
                to_ptr.is_ref = false;
                to_ptr.rref = false;
                to_ptr.pointers += 1;
                class_ptr_convert(&arg, to_ptr);
            } else if (pt.pointers == 1 && !pt.is_array() && pt.base == 3) {
                class_ptr_convert(&arg, pt);
            } else if (cur_locals != nullptr && pt.base == 3 && pt.pointers == 0 && !pt.is_array() && pt.struct_id >= 0 &&
                       arg.kind == Node::Call && class_prvalue(pt, arg)) {
                // f(g()) with g returning the parameter's class by value: the result is made in a hidden local (the
                // callee writes it there) and that object is the argument ([class.temporary]); the code generator
                // takes the address of a class argument, which a call is not.
                Type held = pt;
                held.is_const = false;
                held.pconst = false;
                arg = node_name(materialize_temp(held, std::move(arg), false));
            } else if (cur_locals != nullptr && !pt.is_ref && pt.base == 3 && pt.pointers == 0 && !pt.is_array() &&
                       arg.kind == Node::Name && arg.text.compare(0, 4, "__bt") == 0 && hand_over_temp(pt, &arg)) {
                // f(C(4)): the temporary C(4) is the parameter itself ([dcl.init] 17.6.1, guaranteed copy elision in
                // C++17): no copy is made, and the callee destroys it (Round 37; before, a copy was passed and the
                // temporary was destroyed after the statement, and an exception from a later argument left it alive).
            } else if (cur_locals != nullptr && wants_copy(pt, arg)) {
                Local hidden;
                hidden.name = "__tmp" + std::to_string(tmp_count++);
                hidden.type = pt;
                place_local(cur_locals, hidden);
                const Method* cm = is_rvalue(arg) && has_move_ctor(pt.struct_id) ? move_ctor(pt.struct_id) : copy_ctor(pt.struct_id);
                if (cm == nullptr) {
                    error = "this class cannot be copied";
                    return false;
                }
                Node call;
                call.kind = Node::Call;
                call.text = cm->qname;
                call.number = 1;
                call.type = cm->ret;
                call.kids.push_back(node_addr(node_name(hidden.name)));
                call.kids.push_back(node_addr(std::move(arg)));
                Node deref;
                deref.kind = Node::Unary;
                deref.op = TStar;
                const Method* dm = eh_ ? find_method(pt.struct_id, "<dtor>", 0) : nullptr;
                if (dm != nullptr && class_needs_dtor(structs[static_cast<size_t>(pt.struct_id)])) {
                    // The copy is made while the arguments are evaluated: __okay_eh_push_at records it once it is
                    // built, so unwinding destroys it if a later argument throws; the call hands it over (Round 37).
                    const std::string rec = eh_record_local(cur_locals, 4);
                    stmt_pre.push_back(rec_store(rec, 1, int_node(0)));
                    stmt_pre.push_back(rec_store(rec, 3, node_name(dm->qname)));
                    Node pushed = eh_call_value("__okay_eh_push_at", {node_name(rec), std::move(call)}, cm->ret);
                    deref.kids.push_back(std::move(pushed));
                    deref.handoff = rec;
                    stmt_temps.push_back(Temp{hidden.name, pt.struct_id, rec, true});
                } else {
                    deref.kids.push_back(std::move(call));
                }
                arg = std::move(deref);
                // The copy is not destroyed here: the callee owns a by-value parameter and destroys it when it
                // returns ([expr.call] 7 leaves the place to the implementation; the Microsoft x64 convention has the
                // callee destroy it). Before Round 36 the caller destroyed this copy while the callee had worked on a
                // byte copy of it: what the callee moved out of its parameter (`name(std::move(n))`,
                // `v.push_back(std::move(p))`) was freed again by the caller, silent wrong code.
            }
        }
        return true;
    }

    // Adds or replaces a member function. A function with the same name and
    // parameter count that a base class declared is replaced; if that one was
    // virtual, this one is virtual in the same slot.
    // ?count@?$Box@H@@2HA: the decorated name of a static data member.
    std::string static_symbol(const StructDef& owner, const std::string& name, const Type& t) const {
        std::string out = "?" + name + "@" + owner.symname() + "@@2" + cxx_type(t, &structs);
        if (t.pointers > 0 && !t.is_ref) out += "EA";
        out += t.is_const ? 'B' : 'A';
        return out;
    }

    // The parameter types of a function as decorated-name text: two functions of one name are the same function
    // when this and the const-ness agree ([over.load]).
    std::string param_sig(const std::vector<Type>& params) const {
        std::string out;
        for (const Type& t : params) out += cxx_type(t, &structs);
        return out;
    }
    // `using Base::Base;` ([namespace.udecl] 3, [class.inhctor.init], [over.match.funcs] 8): each constructor of the
    // named direct base becomes a constructor of this class, except the copy and move constructors and one whose
    // parameters this class's own constructors already have (those hide it). Own simplification: the inherited ones
    // are made as constructors of this class (the C++11 model; the base's default arguments are kept), which gives
    // the same objects.
    bool inherit_ctors(StructDef* def, int self) {
        for (const std::string& base_name : def->inherit_ctors) {
            int bsid = -1;
            for (const StructDef::BaseInfo& bi : def->bases) {
                const StructDef& b = structs[static_cast<size_t>(bi.sid)];
                if (b.name == base_name || b.tmpl == base_name) bsid = bi.sid;
            }
            if (bsid < 0) {
                error = "using " + base_name + "::" + base_name + ": " + base_name + " is not a direct base";
                return false;
            }
            const std::vector<Method> base_methods = structs[static_cast<size_t>(bsid)].methods;
            for (const Method& bm : base_methods) {
                if (bm.name != "<ctor>" || bm.params.empty() || !bm.tsym.empty()) continue;
                if (bm.implicit && bm.inherit_sid < 0) continue;  // the implicit copy constructor
                if (is_copy_param(bm, bsid) || is_move_param(bm, bsid)) continue;
                bool hidden = false;
                for (const Method& own : def->methods) {
                    if (own.name != "<ctor>" || own.params.size() != bm.params.size()) continue;
                    bool same = true;
                    for (size_t k = 0; k < own.params.size(); ++k)
                        if (!same_shape(own.params[k], bm.params[k])) same = false;
                    if (same) hidden = true;
                }
                if (hidden) continue;
                Method m;
                m.name = "<ctor>";
                m.ret.base = 3;
                m.ret.struct_id = self;
                m.ret.pointers = 1;
                m.params = bm.params;
                m.defaults = bm.defaults;
                for (size_t k = 0; k < bm.params.size(); ++k) m.param_names.push_back("__i" + std::to_string(k));
                m.access = bm.access;
                m.implicit = true;
                m.inherit_sid = bsid;
                m.is_explicit = bm.is_explicit;
                m.has_body = true;
                m.body_at = 1;
                if (!add_method(def, self, std::move(m))) return false;
            }
        }
        return true;
    }

    // ---- virtual bases (Round 40; ISO/IEC 14882 [class.mi] 4-6, [class.base.init] 13, [class.dtor] 13) ----
    // A virtual base is one subobject of the whole object, shared by every base that names it virtual. Layout (own, in the
    // shape of Microsoft's public description): the class's non-virtual part first (its non-virtual bases, then a pointer
    // to its virtual base table, "__vptrvb", then its members), then each virtual base's non-virtual part, in the order
    // they are made. A class derived from this one holds only the non-virtual part (nv_size).
    static int nv_size_of(const StructDef& d) { return d.vbases.empty() ? d.size : d.nv_size; }
    static int nv_align_of(const StructDef& d) { return d.vbases.empty() ? d.align : d.nv_align; }
    bool any_vbases(const std::vector<int>& ids) const {
        for (int id : ids)
            if (id >= 0 && !structs[static_cast<size_t>(id)].vbases.empty()) return true;
        return false;
    }
    static int vb_index(const StructDef& d, int sid) {
        for (size_t k = 0; k < d.vbases.size(); ++k)
            if (d.vbases[k] == sid) return static_cast<int>(k);
        return -1;
    }
    bool has_vbases(int sid) const {
        return sid >= 0 && static_cast<size_t>(sid) < structs.size() && !structs[static_cast<size_t>(sid)].vbases.empty();
    }
    // From the base list: the virtual bases in the order they are made ([class.base.init] 13.1: a depth-first
    // left-to-right walk of the graph of bases, each virtual base where the walk leaves it), the member functions of the
    // direct virtual bases (reached through the virtual base's subobject: this_vb, vt_vb), and one table for each table
    // pointer inside a virtual base, with the overriders the bases already chose.
    bool collect_vbases(StructDef* def, const std::vector<int>& all, const std::vector<bool>& virt) {
        def->cxx = true;
        for (size_t k = 0; k < all.size(); ++k) {
            const StructDef& b = structs[static_cast<size_t>(all[k])];
            if (b.incomplete) {
                error = "base class " + b.name + " is incomplete";
                return false;
            }
            for (int w : b.vbases)
                if (vb_index(*def, w) < 0) def->vbases.push_back(w);
            if (k < virt.size() && virt[k]) {
                for (int had : def->direct_vbases)
                    if (had == all[k]) {
                        error = "the same base class twice";
                        return false;
                    }
                if (vb_index(*def, all[k]) < 0) def->vbases.push_back(all[k]);
                def->direct_vbases.push_back(all[k]);
            }
        }
        for (int xid : def->direct_vbases) {
            const StructDef& x = structs[static_cast<size_t>(xid)];
            for (Method m : x.methods) {
                if (m.name == "<ctor>" || m.name == "<dtor>") continue;
                if (m.this_sid < 0) m.this_sid = m.owner;
                if (m.vt_sid < 0) m.vt_sid = m.owner;
                if (!m.is_static && m.this_vb < 0) m.this_vb = xid;
                if (m.is_virtual && m.vt_vb < 0) {
                    m.vt_vb = xid;
                    m.vt_rel = m.vt_adj;
                    m.vt_adj = 0;
                }
                bool dup = false;
                for (const Method& have : def->methods)
                    if (have.name == m.name && have.params.size() == m.params.size() && have.is_const == m.is_const &&
                        param_sig(have.params) == param_sig(m.params) &&
                        (!(m.is_virtual && have.is_virtual) ||
                         (have.vt_vb == m.vt_vb && have.vt_rel == m.vt_rel && have.slot == m.slot)))
                        dup = true;
                if (dup) continue;
                m.body_at = 0;
                def->methods.push_back(std::move(m));
            }
            for (const auto& st : x.statics) def->statics.insert(st);
        }
        for (int w : def->vbases) {
            const StructDef& ws = structs[static_cast<size_t>(w)];
            if (ws.poly) {
                StructDef::SecTable t;
                t.sid = w;
                t.vb = w;
                t.slots = ws.vtable;
                for (const Method& bm : ws.methods)
                    if (bm.name == "<dtor>" && bm.is_virtual && bm.vt_adj == 0 && bm.vt_vb < 0) t.dtor_slot = bm.slot;
                t.ovr.resize(t.slots.size());
                def->sec_tables.push_back(std::move(t));
            }
            for (const StructDef::SecTable& st : ws.sec_tables) {
                if (st.vb >= 0) continue;  // a table of w's own virtual bases: one of def's vbases, made in its turn
                StructDef::SecTable t = st;
                t.vb = w;
                t.vb_rel = st.off;
                t.off = 0;
                t.ovr.assign(t.slots.size(), StructDef::SecTable::Ovr{});
                def->sec_tables.push_back(std::move(t));
            }
        }
        // The overriders each base already has for a virtual base's slots, moved to this class's frame.
        for (size_t k = 0; k < all.size(); ++k) {
            const bool is_v = k < virt.size() && virt[k];
            const int bid = all[k];
            int boff = 0;
            for (const StructDef::BaseInfo& bi : def->bases)
                if (bi.sid == bid) boff = bi.off;
            for (const StructDef::SecTable& st : structs[static_cast<size_t>(bid)].sec_tables) {
                if (st.vb < 0) continue;
                for (StructDef::SecTable& mine : def->sec_tables) {
                    if (mine.vb != st.vb || mine.vb_rel != st.vb_rel) continue;
                    for (size_t j = 0; j < st.ovr.size() && j < mine.ovr.size(); ++j) {
                        if (st.ovr[j].target.empty()) continue;
                        StructDef::SecTable::Ovr o = st.ovr[j];
                        if (o.x_vb < 0) {
                            if (is_v) o.x_vb = bid;
                            else o.rel += boff;
                        }
                        mine.ovr[j] = o;
                    }
                }
            }
        }
        return true;
    }
    // When the non-virtual part is laid out: each virtual base after it at the next offset its alignment allows, and
    // their members as members of this class (Field::vb) at their places in a complete object.
    void layout_vbases(StructDef* def) {
        def->nv_size = def->size;
        def->nv_align = def->align;
        int align = def->align;
        int at = def->size;
        def->vb_off.clear();
        for (int w : def->vbases) {
            const StructDef& ws = structs[static_cast<size_t>(w)];
            const int a = std::max(1, nv_align_of(ws));
            at = (at + a - 1) / a * a;
            def->vb_off.push_back(at);
            at += std::max(1, nv_size_of(ws));
            if (a > align) align = a;
        }
        def->align = align;
        def->size = (at + align - 1) / align * align;
        for (size_t fi = def->base_fields; fi < def->fields.size(); ++fi)
            if (def->fields[fi].name == "__vptrvb" && def->fields[fi].vb < 0) def->vbptr = def->fields[fi].offset;
        for (size_t k = 0; k < def->vbases.size(); ++k)
            for (Field f : structs[static_cast<size_t>(def->vbases[k])].fields) {
                if (f.vb >= 0) continue;
                f.vb = static_cast<int>(k);
                f.vb_rel = f.offset;
                f.offset += def->vb_off[k];
                if (f.name.compare(0, 6, "__vptr") == 0) f.name = "__vptr" + std::to_string(f.offset) + "@vb";
                def->fields.push_back(f);
            }
    }
    // When every member function is declared: the virtual bases' tables get their places and their overriders' adjustor
    // thunks, and each virtual base table pointer in a complete object gets its table (vbptr_stores, the tables as
    // read-only data of this file).
    void resolve_vb_tables(StructDef* def, int self) {
        auto off_of = [&](int vb) { return def->vb_off[static_cast<size_t>(vb_index(*def, vb))]; };
        for (StructDef::SecTable& st : def->sec_tables) {
            if (st.vb < 0) continue;
            st.off = off_of(st.vb) + st.vb_rel;
            for (size_t j = 0; j < st.ovr.size() && j < st.slots.size(); ++j) {
                const StructDef::SecTable::Ovr& o = st.ovr[j];
                if (o.target.empty()) continue;
                const int obj = (o.x_vb < 0 ? 0 : off_of(o.x_vb)) + o.rel;
                const std::string& owner_sym =
                    o.owner == self ? def->symname() : structs[static_cast<size_t>(o.owner)].symname();
                st.slots[j] = st.off == obj ? o.target : adjustor_thunk_for(owner_sym, o.access, o.target, st.off - obj);
            }
        }
        def->vbptr_stores.clear();
        std::vector<std::pair<int, int>> walk{{self, 0}};  // (class, offset in the complete object)
        for (size_t k = 0; k < def->vbases.size(); ++k) walk.push_back({def->vbases[k], def->vb_off[k]});
        std::set<std::string> names;
        for (size_t i = 0; i < walk.size(); ++i) {
            const int sid = walk[i].first;
            const int so = walk[i].second;
            const StructDef& sd = sid == self ? *def : structs[static_cast<size_t>(sid)];
            for (const StructDef::BaseInfo& bi : sd.bases) walk.push_back({bi.sid, so + bi.off});
            if (sd.vbptr < 0) continue;
            std::vector<int> entries{-sd.vbptr};
            for (int w : sd.vbases) entries.push_back(off_of(w) - (so + sd.vbptr));
            // ??_8C@@7B@ for the class's own table, ??_8C@@7BB@@ for a base's (Microsoft's names for vbtables).
            std::string sym = "??_8" + def->symname() + "@@7B" + (sid == self && so == 0 ? std::string("@") : sd.symname() + "@@");
            if (names.count(sym) > 0) sym += "$" + std::to_string(so);
            names.insert(sym);
            Global table;
            table.name = sym;
            table.type.base = 1;
            table.type.array_len = static_cast<int>(entries.size());
            table.bss = false;
            table.is_static = true;
            table.dynamic = true;
            for (int e : entries)
                for (int b = 0; b < 4; ++b) table.init_bytes.push_back(static_cast<uint8_t>(static_cast<uint32_t>(e) >> (8 * b)));
            globals.push_back(std::move(table));
            def->vbptr_stores.push_back({so + sd.vbptr, sym});
        }
    }

    bool add_method(StructDef* def, int self, Method m) {
        m.owner = self;
        m.this_adj = 0;
        m.this_sid = -1;
        m.vt_adj = 0;
        m.vt_sid = -1;
        size_t found = def->methods.size();
        const std::string new_sig = param_sig(m.params);
        bool collide = false;
        // Virtual functions of the same signature in the bases that are not at offset 0 ([class.virtual] 2: this
        // function overrides each of them): their slots in the secondary tables get an adjustor thunk below.
        std::vector<std::pair<int, int>> sec_overrides;  // (subobject offset, slot)
        // The slots in tables of virtual bases (Round 40): (the virtual base, the table's offset inside it, slot).
        std::vector<std::array<int, 3>> vb_overrides;
        std::vector<size_t> sec_entries;
        for (size_t i = 0; i < def->methods.size(); ++i)
            if (def->methods[i].name == m.name && def->methods[i].params.size() == m.params.size()) {
                bool same = true;
                if (m.name == "<ctor>") {
                    for (size_t k = 0; k < m.params.size(); ++k)
                        if (!same_shape(def->methods[i].params[k], m.params[k])) same = false;
                } else if (m.name != "<dtor>") {
                    same = param_sig(def->methods[i].params) == new_sig && def->methods[i].is_const == m.is_const;
                }
                if (same && def->methods[i].is_virtual && def->methods[i].vt_vb >= 0) {
                    vb_overrides.push_back({def->methods[i].vt_vb, def->methods[i].vt_rel, def->methods[i].slot});
                    sec_entries.push_back(i);
                    if (found < def->methods.size() && def->methods[found].is_virtual) continue;
                }
                else if (same && def->methods[i].is_virtual && def->methods[i].vt_adj != 0) {
                    sec_overrides.push_back({def->methods[i].vt_adj, def->methods[i].slot});
                    sec_entries.push_back(i);
                    if (found < def->methods.size() && def->methods[found].is_virtual) continue;  // keep the first base's
                }
                if (same) found = i;
                else collide = true;
            }
        if (found < def->methods.size() && def->methods[found].is_virtual) {
            m.is_virtual = true;
            m.slot = def->methods[found].slot;
            m.vt_adj = def->methods[found].vt_adj;
            m.vt_sid = def->methods[found].vt_sid;
            m.vt_vb = def->methods[found].vt_vb;
            m.vt_rel = def->methods[found].vt_rel;
        }
        // A destructor overrides the virtual destructor of every base that has one ([class.dtor] 13).
        if (m.name == "<dtor>")
            for (const StructDef::SecTable& st : def->sec_tables)
                if (st.dtor_slot >= 0) {
                    m.is_virtual = true;
                    if (st.vb >= 0) vb_overrides.push_back({st.vb, st.vb_rel, st.dtor_slot});
                    else sec_overrides.push_back({st.off, st.dtor_slot});
                }
        if (m.name == "<dtor>" && m.is_virtual && !def->poly && m.vt_vb < 0 && !vb_overrides.empty()) {
            // Virtual only through a virtual base's table (Round 40): called through that table, and no table of this
            // class's own is made for it (this may run after the layout, which a new table pointer would change).
            m.vt_vb = vb_overrides.front()[0];
            m.vt_rel = vb_overrides.front()[1];
            m.slot = vb_overrides.front()[2];
            for (const StructDef::SecTable& st : def->sec_tables)
                if (st.vb == m.vt_vb && st.vb_rel == m.vt_rel) m.vt_sid = st.sid;
        }
        // The other entries of this signature are replaced by this one (only the entry kept is found by a call).
        for (size_t k = sec_entries.size(); k-- > 0;) {
            const size_t i = sec_entries[k];
            if (i == found) continue;
            def->methods.erase(def->methods.begin() + static_cast<std::ptrdiff_t>(i));
            if (found < def->methods.size() && found > i) --found;
        }
        if (m.is_virtual && m.vt_adj == 0 && m.vt_vb < 0) {
            if (!def->poly) {
                if (def->base >= 0) {
                    error = "a virtual function in a class derived from a class without virtual functions is not supported";
                    return false;
                }
                Field vptr;
                vptr.name = "__vptr";
                vptr.type.base = 0;
                vptr.type.pointers = 2;
                def->fields.insert(def->fields.begin(), vptr);
                def->poly = true;
            }
            if (m.slot < 0) {
                m.slot = static_cast<int>(def->vtable.size());
                def->vtable.push_back("");
            }
        }
        m.qname = (def->parent >= 0 || def->ns_dup ? def->symname() : def->name) + "::" + m.name + "/" +
                  std::to_string(m.params.size());
        if (collide) m.qname += "~" + new_sig + (m.is_const ? "K" : "");
        if (m.name == "<ctor>")
            for (const Type& param : m.params) m.qname += param.is_ref ? "r" : "v";  // constructors overload by type
        if (!m.tsym.empty()) m.qname += "<" + m.tsym + ">";  // a constructor template instance
        m.symbol = cxx_method_symbol(structs, *def, m);
        const std::string target = m.pure ? "" : m.name == "<dtor>" ? sdd_symbol(*def, m) : m.symbol;
        if (m.is_virtual && m.vt_adj == 0 && m.vt_vb < 0)
            def->vtable[static_cast<size_t>(m.slot)] = target;
        for (const auto& ov : vb_overrides)
            for (StructDef::SecTable& st : def->sec_tables)
                if (st.vb == ov[0] && st.vb_rel == ov[1] && ov[2] >= 0 && ov[2] < static_cast<int>(st.ovr.size())) {
                    // Made into an adjustor thunk when the class's layout is known (resolve_vb_tables).
                    StructDef::SecTable::Ovr& o = st.ovr[static_cast<size_t>(ov[2])];
                    o = StructDef::SecTable::Ovr{};
                    o.target = target;
                    o.owner = self;
                    o.access = m.access;
                }
        for (const auto& ov : sec_overrides)
            for (StructDef::SecTable& st : def->sec_tables)
                if (st.off == ov.first && ov.second >= 0 && ov.second < static_cast<int>(st.slots.size()))
                    st.slots[static_cast<size_t>(ov.second)] =
                        target.empty() ? std::string() : adjustor_thunk(*def, m, target, ov.first);
        if (found < def->methods.size()) def->methods[found] = std::move(m);
        else def->methods.push_back(std::move(m));
        return true;
    }

    // An adjustor thunk for a secondary table's slot (Round 29): the slot is called with the address of the base
    // subobject at `adj`; the thunk subtracts adj and jumps to `target`, the function of the whole class. Its name is
    // the target's with the access letter replaced by W (public), O (protected) or G (private) and the adjustment as a
    // decorated number, as Microsoft decorates virtual adjustor thunks. One per file (an internal symbol).
    // `this` is always the first argument (RCX): a member function's hidden result pointer comes after it (Round 41).
    std::string adjustor_thunk(const StructDef& def, const Method& m, const std::string& target, int adj) {
        return adjustor_thunk_for(def.symname(), m.access, target, adj);
    }
    // The same from the parts (Round 40: a virtual base's slot is made again by each class derived further, where only
    // the overrider's class, access and symbol are kept). A negative adjustment (the overrider's object is after the
    // table's subobject, as a virtual base can be) is decorated with '?' in front, as Microsoft writes a negative number.
    std::string adjustor_thunk_for(const std::string& owner_sym, char member_access, const std::string& target, int adj) {
        std::string sym = target;
        const std::string scope = "@" + owner_sym + "@@";
        const size_t at_scope = sym.find(scope);
        size_t letter = at_scope == std::string::npos ? std::string::npos : at_scope + scope.size();
        // ??_GC@@UEAA...: the scalar deleting destructor's name starts with the class itself.
        if (sym.compare(0, 4, "??_G") == 0 && sym.compare(4, owner_sym.size() + 2, owner_sym + "@@") == 0)
            letter = 4 + owner_sym.size() + 2;
        const char access = member_access == 'A' ? 'G' : member_access == 'I' ? 'O' : 'W';
        std::string num;
        const unsigned mag = static_cast<unsigned>(adj < 0 ? -adj : adj);
        if (mag >= 1 && mag <= 10) {
            num = std::string(1, static_cast<char>('0' + mag - 1));
        } else {
            for (unsigned v = mag; v != 0; v >>= 4) num.insert(num.begin(), static_cast<char>('A' + (v & 15u)));
            num += "@";
        }
        if (adj < 0) num.insert(num.begin(), '?');
        if (letter != std::string::npos && letter < sym.size()) sym = sym.substr(0, letter) + access + num + sym.substr(letter + 1);
        else sym = "__okay_thunk" + std::to_string(adj) + "_" + sym;
        for (const Thunk& t : thunks)
            if (t.symbol == sym) return sym;
        Thunk t;
        t.symbol = sym;
        t.target = target;
        t.adj = adj;
        thunks.push_back(t);
        return sym;
    }

    // `= expr` or `{expr}` or `{}` after a member name. The expression is parsed again, where it is
    // used, in the constructor ([class.base.init]); here its tokens are only stepped over.
    bool read_member_init(Field* field) {
        const bool braced = is(TLBrace);
        if (!braced && !accept(TAssign)) return true;
        if (is(TLBrace) && !braced) {
            // `T x = {...};` ([dcl.init.list]): the list is read again where it is used.
            field->init_at = static_cast<int>(at);
            field->init_aggr = true;
            int brace_depth = 0;
            while (!is(TEnd)) {
                const Tok k = cur().kind;
                if (k == TLParen || k == TLBrack || k == TLBrace) ++brace_depth;
                else if (k == TRParen || k == TRBrack || k == TRBrace) {
                    if (--brace_depth == 0) {
                        next();
                        break;
                    }
                }
                next();
            }
            return true;
        }
        if (braced) {
            next();
            if (accept(TRBrace)) {
                field->init_zero = true;
                return true;
            }
        }
        field->init_at = static_cast<int>(at);
        field->init_braced = braced;
        int depth = 0;
        while (!is(TEnd)) {
            const Tok k = cur().kind;
            if (k == TLParen || k == TLBrack || k == TLBrace) ++depth;
            else if (k == TRParen || k == TRBrack || k == TRBrace) {
                if (depth == 0) break;
                --depth;
            } else if (depth == 0 && (k == TSemi || (k == TComma && !braced))) break;
            next();
        }
        if (braced && !expect(TRBrace, "'}'")) return false;
        return true;
    }

    int struct_nest = 0;
    std::vector<std::pair<int, size_t>> deferred_bodies{};
    // Classes whose body is being read: not complete yet ([class.mem] 7).
    std::vector<int> open_structs{};
    // The member bodies of a class template instance made inside the body of a class that one of its arguments names
    // (std::vector<path> in a member declaration of path): they are compiled when the outermost class is complete
    // ([temp.inst] 3, [temp.point]), with the instance's template arguments bound again. Before, they were compiled at
    // once, while the argument had no members and no size (a copy of a path was a plain memory copy, its destructor
    // was never called).
    // Whether a template argument is a class still being defined, or a class template instance whose own arguments
    // name one (Round 38: vector<pair<std::string, VsValue>>, made inside VsValue by its std::map; its members were
    // read while pair's size was not known, and push_back's local `T copy` overlapped another local).
    // With `incomplete_only`, only a class that is declared and not yet defined counts (Round 39: Css.hpp's
    // `struct Selector;` then `std::vector<Selector> list;` in PseudoSel: vector<Selector>'s push_back was read while
    // Selector had no members, "variable moved has the incomplete type Selector", and the member was left out). Such an
    // instance's members wait until the class is defined (deferred_insts), or until the end of the file.
    bool names_open_struct(const std::vector<TArg>& args, int depth = 0, bool incomplete_only = false) const {
        auto open = [&](const Type& t) {
            if (t.base != 3 || t.pointers != 0 || t.struct_id < 0) return false;
            if (static_cast<size_t>(t.struct_id) < structs.size() && structs[static_cast<size_t>(t.struct_id)].incomplete)
                return true;
            if (!incomplete_only &&
                std::find(open_structs.begin(), open_structs.end(), t.struct_id) != open_structs.end())
                return true;
            return depth < 8 && static_cast<size_t>(t.struct_id) < structs.size() &&
                   !structs[static_cast<size_t>(t.struct_id)].targs.empty() &&
                   names_open_struct(structs[static_cast<size_t>(t.struct_id)].targs, depth + 1, incomplete_only);
        };
        for (const TArg& a : args) {
            if (a.is_value) continue;
            if (a.is_pack) {
                for (const Type& t : a.pack)
                    if (open(t)) return true;
                continue;
            }
            if (open(a.type)) return true;
        }
        return false;
    }
    // The member types (typedef and using names) of class sid as plain names, for code that is in the class's scope
    // without being inside its braces (a member defined outside the class, [basic.scope.class]; a nested class defined
    // outside its class). unbind_class_tdefs puts back what they hid.
    using TdefSaves = std::vector<std::pair<std::string, std::pair<bool, Type>>>;
    // The type names a block declared (typedef, using, or a local class hiding one), put back when the block ends
    // (Round 38: a `using Cell = ...;` in one function's block stayed for the rest of the file).
    std::vector<TdefSaves> block_tdefs_{};
    void save_block_tdef(const std::string& name) {
        if (block_tdefs_.empty()) return;
        const auto old = typedefs.find(name);
        block_tdefs_.back().push_back({name, {old != typedefs.end(), old != typedefs.end() ? old->second : Type{}}});
    }
    // A type name a block declared hides the locals of that name declared before it ([basic.scope.hiding] 1;
    // Round 39: `using S = ...;` in a lambda inside a function with a parameter `ParseSession& S`,
    // SceneSerializerParse.cpp, read `(S)(st)` as a call of the parameter). name -> the local count (local_seq) when the
    // type was declared; local_visible does not see a local of that name with a number not above it. Taken back with
    // the block (block_tdef_seqs_ holds what each block replaced).
    std::map<std::string, int> tdef_hides_seq_{};
    std::vector<std::vector<std::pair<std::string, int>>> block_tdef_seqs_{};
    void declare_block_tdef(const std::string& name) {
        save_block_tdef(name);
        if (block_tdef_seqs_.empty()) return;
        const auto old = tdef_hides_seq_.find(name);
        block_tdef_seqs_.back().push_back({name, old == tdef_hides_seq_.end() ? -1 : old->second});
        tdef_hides_seq_[name] = local_seq;
    }
    void end_block_tdef_seqs() {
        if (block_tdef_seqs_.empty()) return;
        auto& saved = block_tdef_seqs_.back();
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            if (it->second < 0) tdef_hides_seq_.erase(it->first);
            else tdef_hides_seq_[it->first] = it->second;
        }
        block_tdef_seqs_.pop_back();
    }
    void hide_block_tdef(const std::string& name) {
        if (block_tdefs_.empty() || typedefs.count(name) == 0) return;
        save_block_tdef(name);
        typedefs.erase(name);
    }
    TdefSaves bind_class_tdefs(int sid) {
        TdefSaves saved;
        if (sid < 0) return saved;
        for (const auto& td : structs[static_cast<size_t>(sid)].tdefs) {
            const auto old = typedefs.find(td.first);
            saved.push_back({td.first, {old != typedefs.end(), old != typedefs.end() ? old->second : Type{}}});
            typedefs[td.first] = td.second;
        }
        return saved;
    }
    void unbind_class_tdefs(const TdefSaves& saved) {
        for (size_t k = saved.size(); k-- > 0;) {
            if (saved[k].second.first) typedefs[saved[k].first] = saved[k].second.second;
            else typedefs.erase(saved[k].first);
        }
    }
    // From a constructor's ':' to the '{' of its body: past the member initializers, whose own braces (m{}, m{a, b},
    // [class.base.init] 3) follow a name or a template-id's '>' and are skipped whole.
    void skip_mem_initializers() {
        int paren = 0;
        while (!is(TEnd) && !is(TSemi)) {
            if (is(TLParen)) ++paren;
            else if (is(TRParen)) --paren;
            else if (is(TLBrace) && paren == 0) {
                const Tok before = at > 0 ? tokens[at - 1].kind : TEnd;
                if (before != TIdent && before != TGt) return;  // the body
                for (int depth = 0; !is(TEnd); next()) {
                    if (is(TLBrace)) ++depth;
                    else if (is(TRBrace) && --depth == 0) break;
                }
            }
            next();
        }
    }
    bool parse_struct_body(bool as_union, std::string name, int* out_id, bool is_class = false,
                           const std::vector<int>& all_base_ids = {}, const std::vector<bool>& base_virt = {}) {
        // The bases written `virtual` (Round 40) are kept apart: `base_ids` are the others, which are laid out in place.
        std::vector<int> base_ids;
        std::vector<int> virt_ids;
        for (size_t k = 0; k < all_base_ids.size(); ++k) {
            if (k < base_virt.size() && base_virt[k]) virt_ids.push_back(all_base_ids[k]);
            else base_ids.push_back(all_base_ids[k]);
        }
        struct NestGuard {
            int& n;
            explicit NestGuard(int& x) : n(x) { ++n; }
            ~NestGuard() { --n; }
        } nest_guard(struct_nest);
        if (name.empty()) name = "__anon" + std::to_string(structs.size());
        // #pragma pack in force at the class's definition (Token::pack): no member is aligned more than this.
        const int pack = at < tokens.size() ? tokens[at].pack : 0;
        StructDef def;
        def.align_req = next_class_align_;
        next_class_align_ = 0;
        struct BuildGuard {
            StructDef** slot;
            StructDef* old;
            ~BuildGuard() { *slot = old; }
        } build_guard{&building, building};
        building = &def;
        def.name = name;
        if (!pending_sym.empty()) {
            def.tmpl = inst_base_name;
            def.targs = inst_args;
        }
        def.sym_name = pending_sym;
        // A class nested in another ([class.nest]): remembered with its outer class, and decorated as Inner@Outer.
        if (pending_sym.empty() && !open_structs.empty() && name.compare(0, 6, "__anon") != 0 &&
            name.compare(0, 5, "__lam") != 0) {
            def.parent = open_structs.back();
            def.sym_name = name + "@" + structs[static_cast<size_t>(def.parent)].symname();
        }
        def.ns = current_ns;
        if (def.parent < 0 && pending_sym.empty() && cur_class >= 0 && cur_locals != nullptr) def.local_in = cur_class;
        if (def.parent < 0 && pending_sym.empty() && cur_locals != nullptr) {
            def.local_fn = true;
            def.local_body = cur_locals;
            // A local class hides a type name of the same spelling from an outer scope for the rest of its block
            // ([basic.scope.block], [basic.lookup.unqual]; Round 38): MeshModifiers.cpp's local `struct Cell` after
            // another function's `using Cell = std::tuple<...>`.
            hide_block_tdef(name);
        }
        def.in_anon = anon_depth > 0;
        if (pending_sym.empty() && def.parent < 0 && name.compare(0, 6, "__anon") != 0 && name.compare(0, 5, "__lam") != 0 &&
            !ns_mangled.empty())
            for (const StructDef& other : structs)
                if (other.name == name && other.parent < 0 && other.ns != current_ns) {
                    // (A declared class counts too, Round 33: script's `struct ArrayObj;` then js's ArrayObj.)
                    // A second class of this name in another namespace: decorated with its namespace, as MSVC decorates
                    // every class (V Name@ns@@), so the two have separate members and symbols.
                    def.sym_name = name + "@" + ns_mangled;
                    def.ns_dup = true;
                    break;
                }
        if (def.local_fn && pending_sym.empty() && name.compare(0, 6, "__anon") != 0 && name.compare(0, 5, "__lam") != 0) {
            // A local class ([class.local]) is its own class in each function: `struct Cand` of two functions are two
            // classes, so each has a decoration of its own (Round 34; before, std::vector<Cand> of the second function
            // was the first one's instance, with the other element size: silent wrong data). Local classes have no
            // linkage, so the form is ours: Name@__l<n>.
            def.sym_name = name + "@__l" + std::to_string(local_class_count_++);
            def.ns_dup = true;
        }
        pending_sym.clear();
        // The instance itself is named by its template (Box<int> has the constructor Box); a class nested in it by its own name.
        const std::string ctor_name = inst_base_name.empty() || def.sym_name.empty() ? name : inst_base_name;
        def.is_union = as_union;
        def.is_class = is_class;
        def.cxx = is_class;
        // The first base (Microsoft x64 layout, Round 29): the first base with virtual functions, else the first one
        // written. It is at offset 0, its table is this class's table, and its members are copied as they are.
        int base_id = -1;
        for (int bid : base_ids)
            if (base_id < 0 && structs[static_cast<size_t>(bid)].poly) base_id = bid;
        if (base_id < 0 && !base_ids.empty()) base_id = base_ids.front();
        if (base_id >= 0) {
            const StructDef& base = structs[static_cast<size_t>(base_id)];
            def.base = base_id;
            def.cxx = true;
            // Only the base's own part (Round 40): the members of its virtual bases are this class's, added at its end.
            for (Field f : base.fields) {
                if (f.vb >= 0) continue;
                if (f.name == "__vptrvb") f.name = "__vptrvb@" + std::to_string(f.offset);  // the base's vbptr
                def.fields.push_back(f);
            }
            def.poly = base.poly;
            def.methods = base.methods;
            // Constructors are not inherited.
            for (size_t i = def.methods.size(); i-- > 0;)
                if (def.methods[i].name == "<ctor>") def.methods.erase(def.methods.begin() + static_cast<std::ptrdiff_t>(i));
            for (Method& inherited : def.methods) inherited.body_at = 0;
            def.vtable = base.vtable;
            def.statics = base.statics;
            for (const StructDef::SecTable& st : base.sec_tables)
                if (st.vb < 0) def.sec_tables.push_back(st);  // the virtual bases' tables are made again below
            def.bases_size = nv_size_of(base);
            def.align = nv_align_of(base);
            StructDef::BaseInfo first;
            first.sid = base_id;
            first.f0 = 0;
            first.f1 = def.fields.size();
            def.bases.push_back(first);
        }
        // The other bases ([class.mi]), in declaration order, each at the next offset its alignment allows after the
        // bases before it. Their fields are copied with that offset added; their member functions are reached through
        // the subobject (this_adj), their virtual functions through the subobject's own table (vt_adj), which this
        // class keeps as a secondary table.
        for (int bid : base_ids) {
            if (bid == base_id) continue;
            const StructDef& base = structs[static_cast<size_t>(bid)];
            if (base.incomplete) {
                error = "base class " + base.name + " is incomplete";
                return false;
            }
            for (const StructDef::BaseInfo& had : def.bases)
                if (had.sid == bid) {
                    error = "the same base class twice";
                    return false;
                }
            const int balign = std::max(1, nv_align_of(base));
            const int off = (def.bases_size + balign - 1) / balign * balign;
            StructDef::BaseInfo info;
            info.sid = bid;
            info.off = off;
            info.f0 = def.fields.size();
            for (Field f : base.fields) {
                if (f.vb >= 0) continue;  // a member of the base's virtual base (Round 40): added with this class's
                f.offset += off;
                // The base's table pointer keeps a name of its own ("__vptr16"): "__vptr" is the class's own, at offset 0.
                if (f.name.compare(0, 6, "__vptr") == 0) f.name = "__vptr" + std::to_string(f.offset);
                def.fields.push_back(f);
            }
            info.f1 = def.fields.size();
            def.bases.push_back(info);
            for (Method m : base.methods) {
                if (m.name == "<ctor>" || m.name == "<dtor>") continue;
                bool dup = false;
                for (const Method& have : def.methods)
                    if (have.name == m.name && have.params.size() == m.params.size() && have.is_const == m.is_const &&
                        param_sig(have.params) == param_sig(m.params) && !(m.is_virtual && have.is_virtual))
                        dup = true;
                if (dup) continue;
                m.body_at = 0;
                if (m.this_sid < 0) m.this_sid = m.owner;
                if (m.vt_sid < 0) m.vt_sid = m.owner;
                // A function reached through a virtual base keeps its place relative to that base (Round 40).
                if (!m.is_static && m.this_vb < 0) m.this_adj += off;
                if (m.is_virtual && m.vt_vb < 0) m.vt_adj += off;
                def.methods.push_back(std::move(m));
            }
            for (const auto& st : base.statics) def.statics.insert(st);
            if (base.poly) {
                StructDef::SecTable table;
                table.off = off;
                table.sid = bid;
                table.slots = base.vtable;
                for (const Method& bm : base.methods)
                    if (bm.name == "<dtor>" && bm.is_virtual) table.dtor_slot = bm.slot;
                def.sec_tables.push_back(std::move(table));
            }
            for (StructDef::SecTable table : base.sec_tables) {
                if (table.vb >= 0) continue;  // made again below (Round 40)
                table.off += off;
                def.sec_tables.push_back(std::move(table));
            }
            def.bases_size = off + nv_size_of(base);
            if (nv_align_of(base) > def.align) def.align = nv_align_of(base);
        }
        if (!virt_ids.empty() || any_vbases(base_ids)) {
            if (!collect_vbases(&def, all_base_ids, base_virt)) return false;
        }
        // Keep the bases in declaration order (construction order, [class.base.init] 13).
        if (base_ids.size() > 1) {
            std::vector<StructDef::BaseInfo> ordered;
            for (int bid : base_ids)
                for (const StructDef::BaseInfo& bi : def.bases)
                    if (bi.sid == bid) ordered.push_back(bi);
            def.bases = ordered;
        }
        def.base_fields = def.fields.size();
        if (!def.vbases.empty()) {
            // The pointer to this class's virtual base table (Round 40): the first of its own members.
            Field vbptr;
            vbptr.name = "__vptrvb";
            vbptr.type.base = 0;
            vbptr.type.pointers = 1;
            def.fields.push_back(vbptr);
        }
        const size_t enums_from = enums_declared.size();
        const size_t enum_types_from = enum_types_declared.size();
        int self = -1;
        for (size_t k = 0; k < structs.size(); ++k)
            if (structs[k].incomplete && structs[k].name == name && (structs[k].parent == def.parent || def.parent < 0) &&
                (structs[k].ns == def.ns || def.parent >= 0))
                self = static_cast<int>(k);
        if (self >= 0) {
            // The definition of a class declared before keeps the declaration's decorated name: types made from the
            // declaration (shared_ptr<ArrayObj>, variant<...>) already carry it (Round 33: the definition took
            // ArrayObj@script@okay after js::ArrayObj appeared, while variant<..., shared_ptr<ArrayObj>> had ArrayObj).
            if (def.parent < 0 && def.tmpl.empty()) {
                def.sym_name = structs[static_cast<size_t>(self)].sym_name;
                def.ns_dup = structs[static_cast<size_t>(self)].ns_dup;
            }
            structs[static_cast<size_t>(self)] = def;  // the definition of a class declared before
        } else {
            structs.push_back(def);
            self = static_cast<int>(structs.size()) - 1;
        }
        if (def.parent < 0) rebind_ns_types();  // a class beside a typedef of its name in another namespace (Round 33)
        struct OpenGuard {
            std::vector<int>& open;
            int id;
            void close() {
                for (size_t k = open.size(); k-- > 0;)
                    if (open[k] == id) {
                        open.erase(open.begin() + static_cast<std::ptrdiff_t>(k));
                        break;
                    }
                id = -2;
            }
            ~OpenGuard() { close(); }
        } open_guard{open_structs, self};
        open_structs.push_back(self);
        if (!expect(TLBrace, "'{'")) return false;
        char access = is_class ? 'A' : 'Q';
        // typedef and using names of this class are visible to the members after them.
        struct ScopedTd {
            std::string name;
            bool had = false;
            Type old{};
        };
        std::vector<ScopedTd> scoped_tds;
        if (!all_base_ids.empty()) {
            // The member types of the base classes are names in this class too ([class.member.lookup]).
            if (base_id >= 0) def.tdefs = structs[static_cast<size_t>(base_id)].tdefs;
            for (int bid : all_base_ids)
                for (const auto& td : structs[static_cast<size_t>(bid)].tdefs) def.tdefs.insert(td);
            for (const auto& td : def.tdefs) {
                ScopedTd saved_td;
                saved_td.name = td.first;
                auto old_td = typedefs.find(td.first);
                if (old_td != typedefs.end()) {
                    saved_td.had = true;
                    saved_td.old = old_td->second;
                }
                scoped_tds.push_back(std::move(saved_td));
                typedefs[td.first] = td.second;
            }
        }
        int member_align = 0;  // `alignas(N)` in front of the member declaration being read
        while (!is(TRBrace) && !is(TEnd)) {
            member_align = 0;
            if (is(TIdent) && cur().text == "alignas" && !parse_alignas(&member_align)) return false;
            if (is(TTypedef) || (is(TIdent) && cur().text == "using" && at + 2 < tokens.size() &&
                                 tokens[at + 1].kind == TIdent && tokens[at + 2].kind == TAssign)) {
                const bool is_using = !is(TTypedef);
                next();
                std::string alias;
                Type aliased;
                bool imp = false;
                bool exp = false;
                if (is_using) {
                    alias = cur().text;
                    next();
                    next();  // =
                }
                if (!parse_type(&aliased, &imp, &exp)) return false;
                if (!is_using) {
                    // typedef T* p; typedef T& r; typedef R (*fn)(A); typedef T arr[N]; : the declarator gives the
                    // name and the rest of the type ([dcl.typedef]).
                    Declarator td;
                    if (!parse_declarator(aliased, &td)) {
                        if (error == "expected a name") error = "expected a typedef name";
                        return false;
                    }
                    if (td.is_function) {
                        error = "a typedef of a function type is not supported";
                        return false;
                    }
                    alias = td.name;
                    aliased = td.type;
                } else {
                    while (accept(TStar)) ++aliased.pointers;
                    if (accept(TAmp)) aliased.is_ref = true;  // using reference = T&;
                    else if (accept(TAndAnd)) {
                        aliased.is_ref = true;
                        if (aliased.pointers == 0) aliased.rref = true;
                    }
                }
                if (!expect(TSemi, "';'")) return false;
                def.tdefs[alias] = aliased;
                ScopedTd saved_td;
                saved_td.name = alias;
                auto old_td = typedefs.find(alias);
                if (old_td != typedefs.end()) {
                    saved_td.had = true;
                    saved_td.old = old_td->second;
                }
                scoped_tds.push_back(std::move(saved_td));
                typedefs[alias] = aliased;
                continue;
            }
            if (is(TIdent) && at + 1 < tokens.size() && tokens[at + 1].kind == TColon &&
                (cur().text == "public" || cur().text == "private" || cur().text == "protected")) {
                access = cur().text == "public" ? 'Q' : cur().text == "private" ? 'A' : 'I';
                next();
                next();
                continue;
            }
            if (is(TIdent) && cur().text == "template" && at + 1 < tokens.size() && tokens[at + 1].kind == TLt) {
                def.cxx = true;
                if (!parse_member_template(self)) return false;
                continue;
            }
            if (is(TIdent) && cur().text == "__inherit_ctors" && at + 2 < tokens.size() && tokens[at + 2].kind == TSemi) {
                def.inherit_ctors.push_back(tokens[at + 1].text);  // using Base::Base; (lower_cxx_spellings)
                at += 3;
                continue;
            }
            bool is_virtual = false;
            if (is(TIdent) && cur().text == "virtual") {
                is_virtual = true;
                next();
            }
            bool static_member = false;
            bool static_const = false;
            if (is(TIdent) && cur().text == "friend") {
                // friend class X; and friend struct X; ([class.friend]): access is not checked here, so nothing to record.
                // (A friend function with a body is not supported.)
                size_t k = at;
                while (k < tokens.size() && tokens[k].kind != TSemi && tokens[k].kind != TLBrace && tokens[k].kind != TEnd) ++k;
                if (k < tokens.size() && tokens[k].kind == TSemi) {
                    at = k + 1;
                    continue;
                }
            }
            if (is(TStatic)) {
                static_member = true;
                next();
                if (is(TConst)) {
                    static_const = true;
                    next();
                }
            }
            // constexpr (read as const) in front of a constructor means nothing here.
            if (is(TConst) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent && tokens[at + 1].text == ctor_name &&
                tokens[at + 2].kind == TLParen)
                next();
            const bool is_dtor = is(TTilde) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent &&
                                 tokens[at + 1].text == ctor_name && tokens[at + 2].kind == TLParen;
            const bool is_ctor = is(TIdent) && cur().text == ctor_name && at + 1 < tokens.size() &&
                                 tokens[at + 1].kind == TLParen;
            const bool ctor_expl = is_ctor && cur().expl;
            if (is_dtor || is_ctor) {
                if (is_dtor) next();
                next();
                next();
                Declarator decl;
                if (!parse_param_list(&decl)) return false;
                if (is_dtor && !decl.params.empty()) {
                    error = "a destructor takes no arguments";
                    return false;
                }
                if (is(TAssign) && at + 2 < tokens.size() &&
                    (tokens[at + 1].kind == TDefault || (tokens[at + 1].kind == TIdent && tokens[at + 1].text == "delete")) &&
                    tokens[at + 2].kind == TSemi) {
                    // `= default` and `= delete` ([dcl.fct.def.default], [dcl.fct.def.delete]). A defaulted
                    // default constructor is the one the compiler makes (it runs the member initializers); a
                    // defaulted copy constructor or destructor is what the compiler makes anyway; a deleted
                    // function is simply not declared (a call of it then finds no such function).
                    const bool want_default = tokens[at + 1].kind == TDefault;
                    next();
                    next();
                    next();
                    def.cxx = true;
                    if (want_default && is_ctor && decl.params.empty()) {
                        Method dm;
                        dm.name = "<ctor>";
                        dm.ret.base = 3;
                        dm.ret.struct_id = self;
                        dm.ret.pointers = 1;
                        dm.implicit = true;
                        dm.has_body = true;
                        dm.body_at = 1;
                        dm.access = access;
                        if (!add_method(&def, self, std::move(dm))) return false;
                    }
                    continue;
                }
                Method m;
                m.name = is_dtor ? "<dtor>" : "<ctor>";
                m.is_explicit = ctor_expl;
                m.ret.base = 0;
                if (is_ctor) {
                    // A constructor returns its object, so that "new C(args)" is one call.
                    m.ret.base = 3;
                    m.ret.struct_id = self;
                    m.ret.pointers = 1;
                }
                m.params = decl.params;
                m.param_names = decl.param_names;
                m.defaults = decl.param_defaults;
                m.is_virtual = is_virtual && is_dtor;
                if (is_virtual && !is_dtor) {
                    error = "a constructor cannot be virtual";
                    return false;
                }
                m.access = access;
                if (is(TColon) && is_ctor) {
                    m.body_at = at;
                    m.has_body = true;
                    skip_mem_initializers();
                    if (!is(TLBrace)) {
                        error = "expected a constructor body";
                        return false;
                    }
                    if (!skip_body()) return false;
                } else if (is(TLBrace)) {
                    m.body_at = at;
                    m.has_body = true;
                    if (!skip_body()) return false;
                } else {
                    if (!expect(TSemi, "';'")) return false;
                    if (!attach_outside(&m, is_dtor ? "<dtor>" : "<ctor>")) return false;
                }
                def.cxx = true;
                if (!add_method(&def, self, std::move(m))) return false;
                continue;
            }
            {
                // `T& operator=(const T&) = default;` and `= delete;`: the compiler's own copy assignment (a
                // plain member copy) is used, or none is declared. Other operators are not read.
                size_t semi = at;
                int paren_depth = 0;
                bool has_operator = false;
                for (; semi < tokens.size() && tokens[semi].kind != TEnd; ++semi) {
                    if (tokens[semi].kind == TIdent && tokens[semi].text.compare(0, 8, "operator") == 0) has_operator = true;
                    if (tokens[semi].kind == TLParen) ++paren_depth;
                    else if (tokens[semi].kind == TRParen) --paren_depth;
                    else if (paren_depth == 0 && (tokens[semi].kind == TSemi || tokens[semi].kind == TLBrace ||
                                                  tokens[semi].kind == TRBrace))
                        break;
                }
                if (has_operator && semi >= at + 3 && semi < tokens.size() && tokens[semi].kind == TSemi &&
                    tokens[semi - 2].kind == TAssign &&
                    (tokens[semi - 1].kind == TDefault || (tokens[semi - 1].kind == TIdent && tokens[semi - 1].text == "delete"))) {
                    at = semi + 1;
                    def.cxx = true;
                    continue;
                }
            }
            Field field;
            bool imp = false;
            bool exp = false;
            if (!parse_type(&field.type, &imp, &exp)) return false;
            if (!static_member && is(TSemi) && field.type.base == 3 && field.type.pointers == 0 && field.type.struct_id >= 0 &&
                structs[static_cast<size_t>(field.type.struct_id)].name.compare(0, 6, "__anon") == 0) {
                // struct { ... }; or union { ... }; as a member: an anonymous member ([class.union.anon]). It is kept as
                // a hidden field; its members are found through it by name (anon_path).
                next();
                field.name = "__anonm" + std::to_string(def.anon_fields.size());
                def.anon_fields.push_back(field.name);
                def.fields.push_back(field);
                continue;
            }
            if (is(TSemi) && !static_member) {  // enum { E = 3 };
                next();
                continue;
            }
            if (method_ahead()) {
                Declarator decl;
                if (!parse_declarator(field.type, &decl)) return false;
                Method m;
                m.name = decl.name;
                m.ret = decl.type;
                m.params = decl.params;
                m.param_names = decl.param_names;
                m.defaults = decl.param_defaults;
                m.is_virtual = is_virtual;
                // A class's allocation and deallocation functions are static members whether or not `static` is written
                // ([class.free] 1; Round 43).
                m.is_static = static_member || m.name.compare(0, 12, "operator new") == 0 ||
                              m.name.compare(0, 15, "operator delete") == 0;
                m.access = access;
                if (accept(TConst)) m.is_const = true;
                if (accept(TAssign)) {
                    if (!is(TNumber) || cur().number != 0) {
                        error = "expected = 0 for a pure virtual function";
                        return false;
                    }
                    next();
                    m.pure = true;
                    if (!m.is_virtual) {
                        error = "only a virtual function can be pure";
                        return false;
                    }
                }
                if (is(TLBrace)) {
                    m.body_at = at;
                    m.has_body = true;
                    if (!skip_body()) return false;
                } else {
                    if (!expect(TSemi, "';'")) return false;
                    if (!m.pure && !attach_outside(&m, m.name)) return false;
                }
                def.cxx = true;
                if (!add_method(&def, self, std::move(m))) return false;
                continue;
            }
            const Type base_type = field.type;
            while (accept(TStar)) ++field.type.pointers;
            // T& name; a reference member ([dcl.ref], [class.base.init]): the field holds the address of what it refers
            // to, set by the constructor's member initializer, and every use of the name goes through it.
            bool ref_member = false;
            if (!static_member && (is(TAmp) || is(TAndAnd)) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent) {
                next();
                ++field.type.pointers;
                ref_member = true;
            }
            if (!ref_member && is(TLParen) && at + 1 < tokens.size() && tokens[at + 1].kind == TStar) {
                // R (*name)(A); a member that points to a function ([dcl.fct], [class.mem]).
                Declarator fd;
                if (!parse_declarator(field.type, &fd)) return false;
                field.name = fd.name;
                field.type = fd.type;
            } else {
                if (!is(TIdent)) {
                    error = "expected a field name";
                    return false;
                }
                field.name = cur().text;
                next();
                if (ref_member) {
                    def.ref_caps.insert(field.name);
                    def.ref_members.insert(field.name);
                }
                if (!parse_brackets(&field.type)) return false;
            }
            if (field.type.array_len == 0 && !static_member) {
                error = "an array member needs a length";
                return false;
            }
            if (static_member) {
                // static T name; static const T name = constant; static inline T name = value; ([class.static.data])
                for (;;) {
                    StaticMem sm;
                    sm.type = field.type;
                    sm.type.is_const = static_const || field.type.is_const;
                    def.cxx = true;
                    const bool scalar = sm.type.pointers == 0 && !sm.type.is_array() && sm.type.base != 3;
                    const bool object_init = (is(TLBrace) || is(TAssign)) && !sm.type.is_array() && sm.type.base == 3 &&
                                             sm.type.pointers == 0 && sm.type.struct_id >= 0 && sm.type.struct_id != self &&
                                             (obj_needs_ctor(sm.type) || obj_needs_dtor(sm.type));
                    if (object_init) {
                        // static inline std::atomic<bool> s_quit{false}; static inline C c = value; ([dcl.inline],
                        // [class.static.data]): an object made by its constructor at startup and destroyed at the end,
                        // like a namespace-scope one. From Round 38 it is one object in the program (a guarded COMDAT
                        // object and guard, shared_static_object), unless the class is local or in an unnamed namespace;
                        // its value is read as start-up code (`std::string("pal") + "ette"` makes a temporary there).
                        std::vector<Node> cargs;
                        std::vector<Local>* arg_saved_locals = cur_locals;
                        const int arg_saved_depth = scope_depth;
                        const size_t arg_pre_base = stmt_pre.size();
                        const size_t arg_temps_base = stmt_temps.size();
                        cur_locals = &init_locals;
                        scope_depth = 0;
                        bool args_ok = true;
                        const bool braced = accept(TAssign) ? is(TLBrace) : true;
                        if (braced) {
                            args_ok = expect(TLBrace, "'{'");
                            while (args_ok && !is(TRBrace) && !is(TEnd)) {
                                Node a;
                                if (!parse_expr(1, &a)) {
                                    args_ok = false;
                                    break;
                                }
                                cargs.push_back(std::move(a));
                                if (!accept(TComma)) break;
                            }
                            if (args_ok) args_ok = expect(TRBrace, "'}'");
                        } else {
                            Node a;
                            args_ok = parse_expr(1, &a);
                            cargs.push_back(std::move(a));
                        }
                        cur_locals = arg_saved_locals;
                        scope_depth = arg_saved_depth;
                        if (!args_ok) return false;
                        std::vector<Node> arg_pre(std::make_move_iterator(stmt_pre.begin() + static_cast<std::ptrdiff_t>(arg_pre_base)),
                                                  std::make_move_iterator(stmt_pre.end()));
                        stmt_pre.resize(arg_pre_base);
                        std::vector<Temp> arg_temps(stmt_temps.begin() + static_cast<std::ptrdiff_t>(arg_temps_base),
                                                    stmt_temps.end());
                        stmt_temps.resize(arg_temps_base);
                        std::vector<Node> arg_ends;
                        if (!temp_ends(arg_temps, &arg_ends)) return false;
                        const bool own_file = class_in_one_file(def);
                        sm.symbol = static_symbol(def, field.name, sm.type);
                        if (!shared_static_object(sm.symbol, sm.type, std::move(cargs), !own_file, std::move(arg_pre),
                                                  std::move(arg_ends)))
                            return false;
                    } else if (accept(TAssign)) {
                        Node init;
                        // A member of a class type is made at startup (below): its value is read as start-up code, so
                        // what it makes before it goes there (Round 38, `static inline std::string name =
                        // std::string("pal") + "ette";`).
                        const bool startup_object = obj_needs_ctor(sm.type) || obj_needs_dtor(sm.type);
                        std::vector<Local>* init_saved_locals = cur_locals;
                        const int init_saved_depth = scope_depth;
                        const size_t init_pre_base = stmt_pre.size();
                        const size_t init_temps_base = stmt_temps.size();
                        if (startup_object) {
                            cur_locals = &init_locals;
                            scope_depth = 0;
                        }
                        const bool init_ok = parse_init(&init);
                        cur_locals = init_saved_locals;
                        scope_depth = init_saved_depth;
                        if (!init_ok) return false;
                        std::vector<Node> member_pre;
                        std::vector<Temp> member_temps;
                        if (startup_object) {
                            member_pre.assign(std::make_move_iterator(stmt_pre.begin() + static_cast<std::ptrdiff_t>(init_pre_base)),
                                              std::make_move_iterator(stmt_pre.end()));
                            stmt_pre.resize(init_pre_base);
                            member_temps.assign(stmt_temps.begin() + static_cast<std::ptrdiff_t>(init_temps_base), stmt_temps.end());
                            stmt_temps.resize(init_temps_base);
                        }
                        if (sm.type.is_const && scalar) {
                            std::vector<uint8_t> bytes;
                            if (!flatten_init(sm.type, init, &bytes, 0)) return false;
                            long long v = 0;
                            for (size_t bi = bytes.size(); bi-- > 0;) v = (v << 8) | bytes[bi];
                            const size_t nb = bytes.size();
                            // A signed char, short or int constant is sign-extended from its width (static_cast<char>(153)
                            // is -103).
                            if (nb > 0 && nb < 8 && (bytes[nb - 1] & 0x80) != 0 && !sm.type.is_unsigned && !sm.type.is_bool &&
                                (sm.type.base == 1 || sm.type.base == 2 || sm.type.base == 4))
                                v -= (1LL << (8 * nb));
                            sm.has_const = true;
                            sm.cval = v;
                        } else {
                            // static inline float s = 1.0f; static inline int a[4] = {...}; static constexpr T t[] = {...}:
                            // a variable with that first value ([dcl.inline]). With a constant first value it is one
                            // object in the program, in a COMDAT section of its decorated name (Round 37; Cursor::visible,
                            // AudioMixer::masterVolume); a value computed at startup, or a member of a local class or of
                            // a class in an anonymous namespace, stays one copy per file (an internal symbol).
                            if (obj_needs_ctor(sm.type) || obj_needs_dtor(sm.type)) {
                                // static inline Vec3 listener = Vec3::Zero; (AudioMixer.hpp; Round 38, before "not
                                // supported"): the object is made at startup from the value by a constructor, once in the
                                // program (a guarded COMDAT object, as an inline variable at namespace scope).
                                const bool own_file = class_in_one_file(def);
                                sm.symbol = static_symbol(def, field.name, sm.type);
                                std::vector<Node> cargs;
                                if (init.kind == Node::Block && init.text == "init") {
                                    for (Node& a : init.kids) cargs.push_back(std::move(a));
                                } else {
                                    cargs.push_back(std::move(init));
                                }
                                std::vector<Node> ends;
                                if (!temp_ends(member_temps, &ends)) return false;
                                if (!shared_static_object(sm.symbol, sm.type, std::move(cargs), !own_file, std::move(member_pre),
                                                          std::move(ends)))
                                    return false;
                            } else {
                            if (!fix_unsized(&sm.type, init)) return false;
                            sm.symbol = static_symbol(def, field.name, sm.type);
                            Global g;
                            g.name = sm.symbol;
                            g.type = sm.type;
                            g.bss = false;
                            g.is_static = true;
                            std::vector<DynLeaf> leaves;
                            if (!flatten_dyn(sm.type, init, &g, &leaves)) return false;
                            const bool own_file = class_in_one_file(def);
                            if (leaves.empty() && !own_file) {
                                g.is_static = false;
                                g.comdat = true;
                            }
                            globals.push_back(g);
                            add_init_stmts(dyn_leaf_stmts(g.name, g.type, &leaves));
                            }
                        }
                    } else {
                        sm.symbol = static_symbol(def, field.name, sm.type);
                        Global g;
                        g.name = sm.symbol;
                        g.type = sm.type;
                        g.bss = true;
                        // `static T name;` in the class is a declaration, not a definition ([class.static.data] 3, [basic.def]
                        // 2.4): the object is defined by `T C::name;` in one file, so here it is an undefined symbol until
                        // such a definition is read (define_static_member). Round 42: before, every file that included the
                        // class defined it, and two objects of one program clashed ("duplicate symbol
                        // ?s_current@Input@@...", Input.hpp in tests/test_action_set.cpp and Input/ActionSet.cpp). A class
                        // local to this file (anonymous namespace, local class) keeps a definition of its own here.
                        g.external = !class_in_one_file(def);
                        globals.push_back(g);
                    }
                    def.statics[field.name] = sm;
                    if (!accept(TComma)) break;
                    // static int a = 0, b = 0; : the next name has the type read before the first one.
                    field = Field{};
                    field.type = base_type;
                    while (accept(TStar)) ++field.type.pointers;
                    if (!is(TIdent)) {
                        error = "expected a field name";
                        return false;
                    }
                    field.name = cur().text;
                    next();
                    if (!parse_brackets(&field.type)) return false;
                }
                if (!expect(TSemi, "';'")) return false;
                continue;
            }
            for (;;) {  // float x, y, z; every name gets the type read before the first one
                if (accept(TColon)) {
                    if (!is(TNumber)) {
                        error = "expected a bitfield width";
                        return false;
                    }
                    field.type.bits = static_cast<int>(cur().number);
                    next();
                }
                if (!read_member_init(&field)) return false;
                if (field.type.base == 3 && field.type.pointers == 0 && !field.type.is_ref && field.type.struct_id >= 0 &&
                    (field.type.struct_id == self || structs[static_cast<size_t>(field.type.struct_id)].incomplete)) {
                    error = "struct field is incomplete";
                    return false;
                }
                field.align_req = member_align;
                def.fields.push_back(field);
                if (!accept(TComma)) break;
                field = Field{};
                field.type = base_type;
                while (accept(TStar)) ++field.type.pointers;
                if (!is(TIdent)) {
                    error = "expected a field name";
                    return false;
                }
                field.name = cur().text;
                next();
                if (!parse_brackets(&field.type)) return false;
            }
            if (!expect(TSemi, "';'")) return false;
        }
        if (!expect(TRBrace, "'}'")) return false;
        // The enumerators declared in this body (nested classes included) are members of the class with their own
        // values: A::Size and B::Size stay apart even though the flat table keeps only the last one.
        for (size_t k = enums_from; k < enums_declared.size(); ++k) {
            const std::string& ename = enums_declared[k];
            StaticMem sm;
            sm.type.base = 1;
            sm.has_const = true;
            sm.cval = static_cast<long long>(enum_values[ename]);
            def.statics[ename] = sm;
        }
        for (size_t k = enum_types_from; k < enum_types_declared.size(); ++k)
            def.tdefs.insert({enum_types_declared[k].name, enum_types_declared[k].type});
        int offset = 0;
        int align = 1;
        int cursor_bits = 0;
        size_t first_field = 0;
        if (def.base >= 0) {
            // A derived class starts after the whole base objects, as the
            // MSVC layout does. The base fields keep their offsets.
            offset = def.bases_size;
            align = def.align < 1 ? 1 : def.align;
            cursor_bits = offset * 8;
            first_field = def.base_fields;
        }
        for (size_t fi = first_field; fi < def.fields.size(); ++fi) {
            Field& field = def.fields[fi];
            int natural_align = align_of(field.type);
            if (pack > 0 && natural_align > pack) natural_align = pack;
            int field_align = std::max(natural_align, field.align_req);
            int field_size = size_of(field.type);
            if (field_align < 1) field_align = 1;
            if (field_size < 1) field_size = 1;
            if (field.type.bits >= 0 && !as_union) {
                const int container = field_size * 8;
                if (field.type.bits > container) {
                    error = "bitfield is wider than its type";
                    return false;
                }
                if (container > 0 && (cursor_bits % container) + field.type.bits > container) {
                    cursor_bits = ((cursor_bits + container - 1) / container) * container;
                }
                field.offset = (cursor_bits / 8) & ~(field_size - 1);
                field.type.bit_off = cursor_bits % container;
                cursor_bits += field.type.bits;
                const int end_byte = (cursor_bits + 7) / 8;
                if (end_byte > offset) offset = end_byte;
                if (field_align > align) align = field_align;
                continue;
            }
            if (as_union) {
                field.offset = 0;
                if (field_size > offset) offset = field_size;
            } else {
                if (cursor_bits > offset * 8) offset = (cursor_bits + 7) / 8;
                offset = (offset + field_align - 1) & ~(field_align - 1);
                field.offset = offset;
                offset += field_size;
                cursor_bits = offset * 8;
            }
            if (field_align > align) align = field_align;
        }
        if (cursor_bits > offset * 8) offset = (cursor_bits + 7) / 8;
        if (def.align_req > align) align = def.align_req;
        def.align = align;
        def.size = (offset + align - 1) & ~(align - 1);
        if (!def.vbases.empty()) layout_vbases(&def);
        // A class that has a base or a member needing construction or destruction, and declares no
        // such function itself, gets one that only runs those of its parts.
        {
            bool has_ctor = false;
            bool has_dtor = false;
            for (const Method& m : def.methods) {
                if (m.name == "<ctor>") has_ctor = true;
                if (m.name == "<dtor>" && m.owner == self) has_dtor = true;
            }
            structs[static_cast<size_t>(self)] = def;
            bool user_copy = false;
            for (const Method& m : def.methods)
                if (is_copy_param(m, self)) user_copy = true;
            // A class with virtual bases is never copied by its bytes (Round 40; see implicit_special_members).
            bool part_copies = (def.base >= 0 && class_has_copy(def.base)) || !def.vbases.empty();
            for (const StructDef::BaseInfo& bi : def.bases)
                if (class_has_copy(bi.sid)) part_copies = true;
            for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi) {
                const Type& ft = def.fields[fi].type;
                if (def.fields[fi].vb >= 0) continue;
                // An array of objects with a copy constructor counts too (Round 38; its bytes were copied before).
                if (ft.base == 3 && ft.pointers == 0 && !ft.is_ref && (!ft.is_array() || ft.array_len > 0) &&
                    ft.struct_id >= 0 && ft.struct_id != self && class_has_copy(ft.struct_id))
                    part_copies = true;
            }
            if (!has_ctor && class_needs_ctor(structs[static_cast<size_t>(self)]) && parts_default_constructible(def, self)) {
                Method m;
                m.name = "<ctor>";
                m.ret.base = 3;
                m.ret.struct_id = self;
                m.ret.pointers = 1;
                m.implicit = true;
                m.has_body = true;
                m.body_at = 1;
                if (!add_method(&def, self, std::move(m))) return false;
            }
            if (!user_copy && part_copies) {
                // The implicit copy constructor: copies the base and each member.
                Method m;
                m.name = "<ctor>";
                m.ret.base = 3;
                m.ret.struct_id = self;
                m.ret.pointers = 1;
                Type self_ref;
                self_ref.base = 3;
                self_ref.struct_id = self;
                self_ref.is_ref = true;
                m.params.push_back(self_ref);
                m.param_names.push_back("__o");
                m.implicit = true;
                m.implicit_copy = true;
                m.has_body = true;
                m.body_at = 1;
                if (!add_method(&def, self, std::move(m))) return false;
            }
            if (!implicit_special_members(&def, self, user_copy, has_dtor)) return false;
            if (!has_dtor && class_needs_dtor(structs[static_cast<size_t>(self)])) {
                Method m;
                m.name = "<dtor>";
                m.ret.base = 0;
                m.implicit = true;
                m.has_body = true;
                m.body_at = 1;
                if (!add_method(&def, self, std::move(m))) return false;
            }
            if (!inherit_ctors(&def, self)) return false;
        }
        if (!def.vbases.empty()) resolve_vb_tables(&def, self);
        if (def.poly) {
            def.vtable_sym = "??_7" + def.symname() + "@@6B@";
            Global table;
            table.name = def.vtable_sym;
            table.type.base = 0;
            table.type.pointers = 1;
            table.type.array_len = static_cast<int>(def.vtable.size());
            table.bss = false;
            table.vtable = true;
            table.slots = def.vtable;
            table.rtti = type_info_symbol(self, def.symname());
            globals.push_back(std::move(table));
        }
        // One table for each base subobject that is not at offset 0 and has virtual functions (Round 29): the slots
        // of that base's table, with this class's overrides as adjustor thunks, the class's type information, and the
        // subobject's offset in the slot before it.
        for (size_t k = 0; k < def.sec_tables.size(); ++k) {
            StructDef::SecTable& st = def.sec_tables[k];
            st.sym = "??_7" + def.symname() + "@@6B" + structs[static_cast<size_t>(st.sid)].symname() + "@@";
            for (size_t j = 0; j < k; ++j)
                if (def.sec_tables[j].sid == st.sid) st.sym += "$" + std::to_string(st.off);
            Global table;
            table.name = st.sym;
            table.type.base = 0;
            table.type.pointers = 1;
            table.type.array_len = static_cast<int>(st.slots.size());
            table.bss = false;
            table.vtable = true;
            table.slots = st.slots;
            table.rtti = type_info_symbol(self, def.symname());
            table.top_off = st.off;
            globals.push_back(std::move(table));
        }
        structs[static_cast<size_t>(self)] = def;
        *out_id = self;
        relayout_users(self);
        open_guard.close();  // complete now: its member bodies may make instances that need it
        // Member function bodies are compiled now that the class is complete,
        // so a body may use members declared after it. A nested class is complete before its enclosing class is, and
        // its bodies may use the enclosing class's members declared later ([class.mem] complete-class context), so
        // they wait until the outermost class ends. A local class ([class.local]) is not nested in that sense: in a member
        // function of a class its bodies are compiled now, while the function's static locals are still in sight (Round
        // 31: VisualScriptComponent.hpp:106's `struct Depth` in SendEvent; they waited for the end of the outer class
        // and then found no `depth`).
        if (struct_nest > 1 && inst_base_name.empty() && !def.local_fn) {
            for (size_t mi = 0; mi < def.methods.size(); ++mi)
                if (def.methods[mi].body_at != 0 && def.methods[mi].owner == self)
                    deferred_bodies.push_back({self, mi});
        } else if (!inst_base_name.empty() && names_open_struct(inst_args)) {
            DeferredInst d;
            d.sid = self;
            for (size_t mi = 0; mi < def.methods.size(); ++mi)
                if (def.methods[mi].body_at != 0 && def.methods[mi].owner == self) d.methods.push_back(mi);
            d.name = inst_base_name;
            d.td = inst_td;
            d.args = inst_args;
            d.bind_args = inst_spec_args;
            d.primary = inst_primary;
            d.spec_key = inst_spec_key;
            deferred_insts.push_back(std::move(d));
        } else {
            for (size_t mi = 0; mi < def.methods.size(); ++mi) {
                if (def.methods[mi].body_at == 0 || def.methods[mi].owner != self) continue;
                const size_t pre_before = stmt_pre.size();
                const size_t temps_before = stmt_temps.size();
                if (define_method(self, mi)) continue;
                if (inst_base_name.empty()) return false;
                // A member of a class template instance is made only when it is used ([temp.inst] 11): one whose body
                // does not compile for these arguments (pair<K, V>'s default constructor when V has none) is an error
                // only if a call of it is made (checked in finish_program).
                unusable_members[def.methods[mi].qname] = error;
                error.clear();
                stmt_pre.resize(std::min(stmt_pre.size(), pre_before));
                stmt_temps.resize(std::min(stmt_temps.size(), temps_before));
            }
            if (struct_nest == 1) {
                while (!deferred_bodies.empty()) {
                    const std::vector<std::pair<int, size_t>> batch = std::move(deferred_bodies);
                    deferred_bodies.clear();
                    for (const auto& item : batch)
                        if (!define_method(item.first, item.second)) return false;
                }
                std::vector<DeferredInst> waiting;  // instances of a class not yet defined: kept for later
                while (!deferred_insts.empty()) {
                    const std::vector<DeferredInst> batch = std::move(deferred_insts);
                    deferred_insts.clear();
                    for (const DeferredInst& d : batch) {
                        if (names_open_struct(d.args, 0, true)) {
                            waiting.push_back(d);
                            continue;
                        }
                        if (!define_deferred_inst(d)) return false;
                    }
                }
                deferred_insts = std::move(waiting);
            }
        }
        for (size_t k = scoped_tds.size(); k-- > 0;) {
            typedefs.erase(scoped_tds[k].name);
            if (scoped_tds[k].had) typedefs[scoped_tds[k].name] = scoped_tds[k].old;
        }
        // The enumerations of this class are its member types (def.tdefs): after the class the name means again what it
        // meant before (Round 30: ModelAnimator's `enum Slot` hid Inventory::Slot in Inventory's members, and
        // HealthWatch::Event hid struct okay::Event). The class's members, derived classes and members defined outside
        // the class get them through def.tdefs (bind_class_tdefs).
        for (size_t k = enum_types_declared.size(); k-- > enum_types_from;) {
            const EnumDecl& ed = enum_types_declared[k];
            if (ed.nest != struct_nest) continue;
            if (ed.had) typedefs[ed.name] = ed.old;
            else typedefs.erase(ed.name);
        }
        return true;
    }

    // A member declared in a class template instance and defined outside it:
    // template <typename T> T Box<T>::get() const { ... }. The definition's parameter names are
    // bound to the instance's arguments, its parameter names are kept and its body is compiled with
    // the others. Only the primary template has such definitions here.
    bool attach_outside(Method* m, const std::string& member) {
        if (inst_base_name.empty()) return true;
        auto defs = ool_defs.find(inst_base_name);
        if (defs == ool_defs.end()) return true;
        for (int pass = 0; pass < 2; ++pass)
        for (const OolDef& ool : defs->second) {
            if (ool.member != member) continue;
            if (pass == 0) {
                if (!ool.explicit_inst || !inst_primary || ool.eargs.size() != inst_args.size()) continue;
                bool same = true;
                for (size_t ai = 0; ai < inst_args.size(); ++ai)
                    if (arg_key(ool.eargs[ai]) != arg_key(inst_args[ai])) same = false;
                if (!same) continue;
            } else if (ool.explicit_inst || ool.spec_key != inst_spec_key) {
                continue;
            }
            const auto bound = bind_params(ool.td, inst_bind_args());
            const size_t saved_at = at;
            at = ool.paren + 1;
            Declarator decl;
            bool ok = parse_param_list(&decl);
            const bool is_const = ok && accept(TConst);
            const bool match = ok && decl.params.size() == m->params.size() && is_const == m->is_const;
            const size_t body = at;
            at = saved_at;
            unbind_params(bound);
            if (!ok) return false;
            if (!match) continue;
            if (m->has_body) {
                error = "member function " + member + " is defined twice";
                return false;
            }
            m->has_body = true;
            m->body_at = body;
            m->param_names = decl.param_names;
            for (const TParam& tp : ool.td.params) m->ool_names.push_back(tp.name);
            return true;
        }
        return true;
    }

    // Compiles the body of a member function from its saved token position.
    bool define_method(int sid, size_t mi) {
        const Method m = structs[static_cast<size_t>(sid)].methods[mi];
        FuncDecl fn;
        fn.name = m.qname;
        fn.symbol = m.symbol;
        fn.ret = m.ret;
        fn.is_static = !m.out_of_class;  // a member written in its class is an inline function: an internal symbol
        {
            // Inline, and shared by every file: not a member of a local class or of a class in an anonymous namespace.
            const StructDef& owner_def = structs[static_cast<size_t>(sid)];
            bool own_file = owner_def.local_fn || owner_def.in_anon;
            for (int up = owner_def.parent; up >= 0; up = structs[static_cast<size_t>(up)].parent)
                if (structs[static_cast<size_t>(up)].in_anon || structs[static_cast<size_t>(up)].local_fn) own_file = true;
            fn.is_inline = !m.out_of_class && !own_file;
        }
        Type self_ptr;
        self_ptr.base = 3;
        self_ptr.struct_id = sid;
        self_ptr.pointers = 1;
        if (!m.is_static) {
            fn.params.push_back(self_ptr);
            fn.param_names.push_back("this");
            fn.member = true;
        }
        for (size_t i = 0; i < m.params.size(); ++i) {
            fn.params.push_back(m.params[i]);
            fn.param_names.push_back(i < m.param_names.size() ? m.param_names[i] : std::string());
        }
        finish_signature(&fn);
        const size_t resume = at;
        at = m.body_at;
        cur_implicit_copy = m.implicit_copy;
        cur_implicit_move = m.implicit_move || (m.implicit_assign && !m.params.empty() && m.params[0].rref);
        cur_inherit_sid = m.inherit_sid;
        // An out-of-class definition may call the class template's parameters by other names.
        TDecl alias;
        for (const std::string& n : m.ool_names) {
            TParam tp;
            tp.name = n;
            alias.params.push_back(tp);
        }
        std::vector<TArg> alias_args;
        for (size_t i = 0; i < alias.params.size() && i < inst_bind_args().size(); ++i) {
            alias.params[i].is_type = !inst_bind_args()[i].is_value;
            alias_args.push_back(inst_bind_args()[i]);
        }
        const auto alias_bound = bind_params(alias, alias_args);
        // The class's member types (typedefs, using names, enumerations) are names in its member functions
        // ([basic.scope.class]), also when the body is read after the class (a nested class's members; Round 30).
        const TdefSaves class_names = bind_class_tdefs(sid);
        const bool ok = parse_function_body(&fn, sid,
                                            m.implicit_assign ? 3 : m.name == "<ctor>" ? 1 : m.name == "<dtor>" ? 2 : 0,
                                            m.implicit);
        unbind_class_tdefs(class_names);
        unbind_params(alias_bound);
        // A failure outside a template instance stops the compile: the error then names the line it happened on, not
        // the end of the class (an instance's member may fail harmlessly and is set aside, see unusable_members).
        if (ok || !inst_base_name.empty()) at = resume;
        if (!ok) return false;
        structs[static_cast<size_t>(sid)].methods[mi].tok_body = m.body_at;
        structs[static_cast<size_t>(sid)].methods[mi].body_at = 0;
        if (m.ret.deduce != 0) {
            // auto: the method's result type is the one its body gave (in the method's own form: a reference is is_ref).
            Type r = fn.ret;
            if (fn.ret_ref) {
                r.pointers -= 1;
                r.is_ref = true;
            }
            structs[static_cast<size_t>(sid)].methods[mi].ret = r;
        }
        funcs.push_back(std::move(fn));
        if (m.name == "<dtor>" && m.is_virtual) return define_scalar_dtor(sid, m);
        return true;
    }

    // void *C::`scalar deleting destructor'(unsigned flags) { this->~C(); if (flags) free(this); return this; }
    bool define_scalar_dtor(int sid, const Method& m) {
        FuncDecl fn;
        fn.name = m.qname + "/sdd";
        fn.symbol = sdd_symbol(structs[static_cast<size_t>(sid)], m);
        // Internal when the destructor is (written in its class): each file that makes it keeps its own copy, as with
        // the destructor itself (Round 35: two objects with <exception> gave "duplicate symbol ??_Gexception@@...").
        fn.is_static = !m.out_of_class;
        fn.ret.base = 0;
        fn.ret.pointers = 1;
        Type self_ptr;
        self_ptr.base = 3;
        self_ptr.struct_id = sid;
        self_ptr.pointers = 1;
        fn.params.push_back(self_ptr);
        fn.param_names.push_back("this");
        fn.member = true;
        Type flag;
        flag.base = 1;
        flag.is_unsigned = true;
        fn.params.push_back(flag);
        fn.param_names.push_back("flags");
        finish_signature(&fn);
        // The parameters belong to this function's outermost scope, whatever block of another function is being read
        // when the destructor is made (Round 33: made at a `return` inside a nested block of a file with try, the
        // parameters took that block's scope number and the body could not see `this`).
        struct ScopeReset {
            int& depth;
            std::vector<int>& parent;
            int saved_depth;
            std::vector<int> saved_parent;
            ~ScopeReset() {
                depth = saved_depth;
                parent = saved_parent;
            }
        } scope_reset{scope_depth, scope_parent, scope_depth, scope_parent};
        scope_depth = 0;
        scope_parent.clear();
        scope_parent.push_back(0);
        std::vector<Local> locals;
        for (size_t p = 0; p < fn.params.size(); ++p) {
            Local local;
            local.name = fn.param_names[p];
            local.type = fn.params[p];
            place_local(&locals, local);
        }
        fn.nparams = static_cast<int>(fn.params.size());
        Node block;
        block.kind = Node::Block;
        block.text = "scope";
        Node call;
        if (!special_call(sid, "<dtor>", node_name("this"), {}, &call)) return false;
        block.kids.push_back(std::move(call));
        Node release;
        release.kind = Node::Call;
        // The deleting destructor frees through operator delete (Round 42), the aligned form for a class aligned to more
        // than 16 bytes.
        Type self_type;
        self_type.base = 3;
        self_type.struct_id = sid;
        const int self_align = align_of(self_type);
        release.text = global_alloc(self_align > 16 ? 6 : 2);
        release.kids.push_back(node_name("this"));
        if (self_align > 16) release.kids.push_back(int_node(self_align));
        {
            // The class's own operator delete, looked up from the destructor's class ([class.free] 4; Round 43).
            bool own_delete = false;
            Node own;
            if (!class_delete_call(sid, false, node_name("this"), &own, &own_delete)) return false;
            if (own_delete) release = std::move(own);
        }
        Node release_stmt;
        release_stmt.kind = Node::ExprStmt;
        release_stmt.kids.push_back(std::move(release));
        Node guard;
        guard.kind = Node::If;
        guard.kids.push_back(node_name("flags"));
        guard.kids.push_back(std::move(release_stmt));
        block.kids.push_back(std::move(guard));
        Node ret;
        ret.kind = Node::Return;
        ret.kids.push_back(node_name("this"));
        block.kids.push_back(std::move(ret));
        fn.body = std::move(block);
        fn.defined = true;
        fn.locals = std::move(locals);
        funcs.push_back(std::move(fn));
        return true;
    }

    // Parses a function body at the current token with the parameters
    // already in fn. cls is the class whose members are visible, or -1.
    // The body of a constructor (initializer list, then the block) or a destructor. A
    // constructor runs the base constructor, stores the table pointer, then each member in
    // declaration order; a destructor stores the table pointer, runs its block, then destroys the
    // members in reverse order and the base. Written from ISO/IEC 14882 [class.base.init] and
    // [class.dtor].
    // Can a class with no constructor written get the implicit default constructor ([class.default.ctor] 2)? Not when
    // its base or a member of class type (without a default member initializer) has constructors and none of them takes
    // no arguments: the implicit one is then deleted, and only aggregate initialization makes such an object.
    bool takes_no_args(int sid) const {
        const StructDef& d = structs[static_cast<size_t>(sid)];
        bool any = false;
        for (const Method& m : d.methods) {
            if (m.name != "<ctor>" || m.owner != sid) continue;
            any = true;
            if (m.implicit && !m.implicit_copy && m.inherit_sid < 0) return true;
            size_t required = m.params.size();
            while (required > 0 && required - 1 < m.defaults.size() &&
                   !(m.defaults[required - 1].kind == Node::Block && m.defaults[required - 1].kids.empty() &&
                     m.defaults[required - 1].text.empty()))
                --required;
            if (required == 0) return true;
        }
        return !any || has_ctor_template_taking(sid, 0);
    }
    bool parts_default_constructible(const StructDef& d, int self) const {
        for (const StructDef::BaseInfo& bi : d.bases)
            if (class_needs_ctor(structs[static_cast<size_t>(bi.sid)]) && !takes_no_args(bi.sid)) return false;
        for (int w : d.vbases)
            if (class_needs_ctor(structs[static_cast<size_t>(w)]) && !takes_no_args(w)) return false;
        if (d.base >= 0 && class_needs_ctor(structs[static_cast<size_t>(d.base)]) && !takes_no_args(d.base)) return false;
        for (size_t fi = d.base_fields; fi < d.fields.size(); ++fi) {
            const Field& f = d.fields[fi];
            const Type& ft = f.type;
            if (f.vb >= 0) continue;
            if (ft.base != 3 || ft.pointers != 0 || ft.is_ref || ft.struct_id < 0 || ft.struct_id == self) continue;
            if (f.init_at >= 0 || f.init_zero) continue;
            if (class_needs_ctor(structs[static_cast<size_t>(ft.struct_id)]) && !takes_no_args(ft.struct_id)) return false;
        }
        return true;
    }

    // The hidden anonymous-member fields to go through to reach `name` in class sid (outermost first), when name is not
    // a direct member but a member of an anonymous struct or union in it (searched depth first). False when none has it.
    bool anon_path(int sid, const std::string& name, std::vector<std::string>* path) const {
        if (sid < 0 || static_cast<size_t>(sid) >= structs.size()) return false;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        for (const std::string& hidden : d.anon_fields) {
            const int k = find_field_named(d, hidden);
            if (k < 0) continue;
            const int inner = d.fields[static_cast<size_t>(k)].type.struct_id;
            if (inner < 0 || static_cast<size_t>(inner) >= structs.size()) continue;
            if (find_field_named(structs[static_cast<size_t>(inner)], name) >= 0) {
                path->push_back(hidden);
                return true;
            }
            path->push_back(hidden);
            if (anon_path(inner, name, path)) return true;
            path->pop_back();
        }
        return false;
    }

    // One argument that is an object of class sid (a copy, not an aggregate's first item), or whose type is not known.
    bool same_class_arg(const std::vector<Node>& args, int sid) {
        Type t;
        if (args.size() != 1) return false;
        if (!static_type(args[0], &t)) return true;
        return t.base == 3 && t.pointers == 0 && !t.is_array() && t.struct_id == sid;
    }

    static int find_field_named(const StructDef& d, const std::string& name) {
        for (size_t i = d.fields.size(); i-- > 0;)  // the last: a member hides a base's member of the same name
            if (d.fields[i].name == name && d.fields[i].vb < 0) return static_cast<int>(i);
        for (size_t i = d.fields.size(); i-- > 0;)  // a member of a virtual base (Round 40), when no other has the name
            if (d.fields[i].name == name) return static_cast<int>(i);
        return -1;
    }

    // The body of an implicit copy or move assignment (Round 37, [class.copy.assign] 12): each base subobject, then
    // each member in declaration order, is assigned from the source's: by its class's operator= (given an rvalue of the
    // source's part in the move form), element by element for an array of such objects, and by its bytes otherwise.
    // The result is *this.
    bool implicit_assign_body(FuncDecl* fn, const StructDef& def, int cls) {
        const bool move = cur_implicit_move;
        Node block;
        block.kind = Node::Block;
        block.text = "scope";
        auto source_part = [&](Node lvalue) { return move ? xvalue_of(node_addr(std::move(lvalue))) : lvalue; };
        // The body may be made while another statement is being read (a class template instance named in it): only
        // what this body's calls put into stmt_pre and stmt_temps is its own.
        const size_t pre_base = stmt_pre.size();
        const size_t temps_base = stmt_temps.size();
        auto call_assign = [&](int sid, Node target, Node source) -> bool {
            std::vector<Node> args;
            args.push_back(std::move(source));
            Node call;
            if (!method_call(&call, std::move(target), false, "operator=", {}, &args)) return false;
            for (size_t h = pre_base; h < stmt_pre.size(); ++h) block.kids.push_back(std::move(stmt_pre[h]));
            stmt_pre.resize(pre_base);
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(call));
            block.kids.push_back(std::move(stmt));
            for (size_t i = stmt_temps.size(); i-- > temps_base;) {
                Node end;
                if (!temp_end_call(stmt_temps[i], &end)) return false;
                block.kids.push_back(std::move(end));
            }
            stmt_temps.resize(temps_base);
            (void)sid;
            return true;
        };
        auto byte_copy = [&](Node target, Node source) {
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;  // a plain copy of the bytes, as an initialization makes it
            assign.kids.push_back(std::move(target));
            assign.kids.push_back(std::move(source));
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(assign));
            block.kids.push_back(std::move(stmt));
        };
        auto other_field = [&](const std::string& f) {
            Node o;
            o.kind = Node::Field;
            o.op = TDot;
            o.text = f;
            o.kids.push_back(node_name("__o"));
            return o;
        };
        auto deref = [](Node p) {
            Node d;
            d.kind = Node::Unary;
            d.op = TStar;
            d.kids.push_back(std::move(p));
            return d;
        };
        // The virtual bases first (Round 40), each found through the object's own table on both sides. A base with
        // virtual bases assigns them again ([class.copy.assign] 12 leaves it unspecified whether a virtual base is
        // assigned more than once).
        for (size_t k = 0; k < def.vbases.size(); ++k) {
            const int w = def.vbases[k];
            if (has_any_assign(w)) {
                Node target = deref(base_subobject(node_name("this"), cls, w));
                Node source = deref(base_subobject(node_addr(node_name("__o")), cls, w));
                if (!call_assign(w, std::move(target), source_part(std::move(source)))) return false;
            } else {
                for (const Field& f : def.fields)
                    if (f.vb == static_cast<int>(k) && f.name.compare(0, 6, "__vptr") != 0)
                        byte_copy(node_this_field(f.name), other_field(f.name));
            }
        }
        for (const StructDef::BaseInfo& bi : def.bases) {
            if (has_any_assign(bi.sid)) {
                Node target = deref(bi.off == 0 ? node_name("this") : offset_ptr(node_name("this"), bi.off, bi.sid));
                Node source = deref(offset_ptr(node_addr(node_name("__o")), bi.off, bi.sid));
                if (!call_assign(bi.sid, std::move(target), source_part(std::move(source)))) return false;
            } else {
                for (size_t fi = bi.f0; fi < bi.f1; ++fi)
                    if (def.fields[fi].name.compare(0, 6, "__vptr") != 0)
                        byte_copy(node_this_field(def.fields[fi].name), other_field(def.fields[fi].name));
            }
        }
        for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi) {
            const Field& field = def.fields[fi];
            if (field.name.compare(0, 6, "__vptr") == 0 || field.vb >= 0) continue;
            const Type& ft = field.type;
            const bool obj = ft.base == 3 && ft.pointers == 0 && !ft.is_ref && ft.struct_id >= 0 && ft.struct_id != cls &&
                             has_any_assign(ft.struct_id);
            if (obj && !ft.is_array()) {
                if (!call_assign(ft.struct_id, node_this_field(field.name), source_part(other_field(field.name)))) return false;
            } else if (obj && ft.array_len > 0) {
                // Each element in order, of every dimension (Round 38; a T a[2][3] member was copied by its bytes).
                std::vector<Node> mine = array_elements(node_this_field(field.name), ft);
                std::vector<Node> theirs = array_elements(other_field(field.name), ft);
                for (size_t k = 0; k < mine.size(); ++k)
                    if (!call_assign(ft.struct_id, std::move(mine[k]), source_part(std::move(theirs[k])))) return false;
            } else {
                byte_copy(node_this_field(field.name), other_field(field.name));
            }
        }
        Node ret;
        ret.kind = Node::Return;
        ret.kids.push_back(node_name("this"));
        block.kids.push_back(std::move(ret));
        fn->body = std::move(block);
        return true;
    }
    // ---- constructors and destructors of a class with virtual bases (Round 40) ----
    // Only the constructor of the complete object makes the virtual bases ([class.base.init] 7, 13.1) and only its
    // destructor destroys them ([class.dtor] 13). Own convention (Microsoft passes a flag argument instead): a class with
    // virtual bases holds a pointer, so its objects are 8-byte aligned, and a constructor or destructor called for a base
    // subobject gets `this` with bit 0 set; every other call (a local, new, a member, an array element, the unwinder, the
    // deleting destructor) passes the plain address and so means the complete object. The function's head takes the bit
    // off into the hidden local __vbm (1: complete object).
    Node tag_base_ptr(Node p, int sid) const {
        if (!has_vbases(sid)) return p;
        Type bytes;
        bytes.base = 2;
        bytes.pointers = 1;
        Type to;
        to.base = 3;
        to.struct_id = sid;
        to.pointers = 1;
        Node sum;
        sum.kind = Node::Binary;
        sum.op = TPlus;
        sum.kids.push_back(cast_node(bytes, std::move(p)));
        sum.kids.push_back(int_node(1));
        return cast_node(to, std::move(sum));
    }
    static Node expr_stmt(Node e) {
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(e));
        return stmt;
    }
    // __vbm = ((long long)this & 1) == 0; this = (C*)((long long)this & -2);
    void vb_entry(int cls, std::vector<Node>* out) const {
        Type wide;
        wide.base = 1;
        wide.wide = true;
        Type self;
        self.base = 3;
        self.struct_id = cls;
        self.pointers = 1;
        auto bit_and = [&](long long mask) {
            Node n;
            n.kind = Node::Binary;
            n.op = TAmp;
            n.kids.push_back(cast_node(wide, node_name("this")));
            Node m = int_node(mask);
            m.type = wide;
            n.kids.push_back(std::move(m));
            return n;
        };
        Node is_whole;
        is_whole.kind = Node::Binary;
        is_whole.op = TEq;
        is_whole.kids.push_back(bit_and(1));
        is_whole.kids.push_back(int_node(0));
        Node set_flag;
        set_flag.kind = Node::Assign;
        set_flag.op = TAssign;
        set_flag.kids.push_back(node_name("__vbm"));
        set_flag.kids.push_back(std::move(is_whole));
        out->push_back(expr_stmt(std::move(set_flag)));
        Node set_this;
        set_this.kind = Node::Assign;
        set_this.op = TAssign;
        set_this.kids.push_back(node_name("this"));
        set_this.kids.push_back(cast_node(self, bit_and(-2)));
        out->push_back(expr_stmt(std::move(set_this)));
    }
    // if (__vbm) { body }
    static Node vb_if(std::vector<Node> body) {
        Node block;
        block.kind = Node::Block;
        block.kids = std::move(body);
        Node cond;
        cond.kind = Node::Name;
        cond.text = "__vbm";
        Node branch;
        branch.kind = Node::If;
        branch.kids.push_back(std::move(cond));
        branch.kids.push_back(std::move(block));
        return branch;
    }
    // The table pointer stores of a constructor or destructor: those inside the virtual bases only for a complete object.
    void vb_vptr_stores(const StructDef& def, std::vector<Node>* out) const {
        if (def.vbases.empty()) {
            vptr_stores(def, out);
            return;
        }
        vptr_stores(def, out, 1);
        std::vector<Node> inside;
        vptr_stores(def, &inside, 2);
        if (!inside.empty()) out->push_back(vb_if(std::move(inside)));
    }
    // *(void**)((char*)this + off) = (void*)&table, for every virtual base table pointer of a complete object.
    void vbptr_store_nodes(const StructDef& def, std::vector<Node>* out) const {
        Type bytes;
        bytes.base = 2;
        bytes.pointers = 1;
        Type slot;
        slot.base = 0;
        slot.pointers = 2;
        Type vp;
        vp.base = 0;
        vp.pointers = 1;
        for (const auto& st : def.vbptr_stores) {
            Node sum;
            sum.kind = Node::Binary;
            sum.op = TPlus;
            sum.kids.push_back(cast_node(bytes, node_name("this")));
            sum.kids.push_back(int_node(st.first));
            Node target;
            target.kind = Node::Unary;
            target.op = TStar;
            target.kids.push_back(cast_node(slot, std::move(sum)));
            Node store;
            store.kind = Node::Assign;
            store.op = TAssign;
            store.kids.push_back(std::move(target));
            store.kids.push_back(cast_node(vp, node_addr(node_name(st.second))));
            out->push_back(expr_stmt(std::move(store)));
        }
    }
    // The virtual base k's subobject of this complete object (its fixed place in a complete object), as the `this` its
    // constructor or destructor takes: with bit 0 set when it has virtual bases itself (those are this class's to make).
    Node vb_subobject_this(const StructDef& def, size_t k) const {
        const int w = def.vbases[k];
        return tag_base_ptr(offset_ptr(node_name("this"), def.vb_off[k], w), w);
    }

    bool parse_special_body(FuncDecl* fn, int cls, int special, bool implicit, std::vector<Local>* locals) {
        // The body is a "scope" block around the user's block (below): the code generator opens a scope for it, so
        // the parser opens one too, first, and the scope numbers of the locals match the generator's (Round 30:
        // they were one apart in constructors and destructors, and of two locals of one name the wrong one was found).
        struct ScopeGuard {
            Parser& p;
            explicit ScopeGuard(Parser& q) : p(q) { p.push_scope(); }
            ~ScopeGuard() { p.pop_scope(); }
        } scope_guard(*this);
        const StructDef def = structs[static_cast<size_t>(cls)];
        if (special == 3) return implicit_assign_body(fn, def, cls);
        std::vector<Node> pre;
        std::vector<Node> post;
        int eh_held = 0;  // sub-objects recorded for unwinding while the constructor runs
        int vb_held = 0;  // of those, the virtual bases (recorded for a complete object only; Round 40)
        // A constructor or destructor of a class with virtual bases starts by reading whether it makes a complete
        // object (Round 40; see tag_base_ptr). The implicit copy constructor and the delegating one need it too.
        const bool vb_head = !def.vbases.empty() && (special == 1 || special == 2);
        if (vb_head) {
            Local flag;
            flag.name = "__vbm";
            flag.type.base = 1;
            place_local(locals, flag);
        }
        // What a base or member constructor's call put before its statement (adjust_args materializes an argument:
        // the temporary that `m(w + "!")` passes to std::string's constructor, the copy of a class argument passed by
        // value) goes right before that call (Round 31). Before, it stayed in stmt_pre and ran after the constructor
        // calls, so the member was made from a temporary that did not exist yet: `m(w + "!")` gave an empty string.
        const size_t ctor_pre_base = stmt_pre.size();
        const size_t ctor_temps_base = stmt_temps.size();
        // The temporaries the member initializers made end once the members are made, before the body (own
        // simplification of [class.temporary] 4, where each initializer is its own full-expression: the initializers'
        // arguments are read before the first member is made). Round 38: they were left in the statement's list and
        // never destroyed; with
        // their records for unwinding (add_stmt_temp) a record of the constructor's frame stayed on the list after it
        // returned (a `filesystem_error("copy", ec)` then hung the program).
        auto end_ctor_temps = [&](std::vector<Node>* into) {
            for (size_t ti = stmt_temps.size(); ti-- > ctor_temps_base;) {
                Node end;
                if (!temp_end_call(stmt_temps[ti], &end)) return false;
                into->push_back(std::move(end));
            }
            if (stmt_temps.size() > ctor_temps_base) stmt_temps.resize(ctor_temps_base);
            return true;
        };
        auto push_ctor_call = [&](Node call) {
            for (size_t h = ctor_pre_base; h < stmt_pre.size(); ++h) pre.push_back(std::move(stmt_pre[h]));
            stmt_pre.resize(ctor_pre_base);
            pre.push_back(std::move(call));
        };
        // Reads a default member initializer's list at token `brace` with `read`, on statement lists of its own: what
        // the reading put before it goes to `pre`, and the ends of its temporaries to `after` (to follow the member's
        // construction). False when `read` failed (or a temporary's end could not be made).
        auto read_list_at = [&](size_t brace, std::vector<Node>* after, const std::function<bool()>& read) {
            const size_t saved_at = at;
            std::vector<Node> keep_pre = std::move(stmt_pre);
            std::vector<Temp> keep_temps = std::move(stmt_temps);
            stmt_pre.clear();
            stmt_temps.clear();
            at = brace;
            bool ok = read();
            at = saved_at;
            for (Node& n : stmt_pre) pre.push_back(std::move(n));
            for (size_t ti = stmt_temps.size(); ok && ti-- > 0;) {
                Node dt;
                if (!temp_end_call(stmt_temps[ti], &dt)) ok = false;
                else after->push_back(std::move(dt));
            }
            stmt_pre = std::move(keep_pre);
            stmt_temps = std::move(keep_temps);
            return ok;
        };
        struct Init {
            std::string name;
            std::vector<Node> args;
            // What the initializer's arguments need before them, and the temporaries they made (Round 39): each
            // mem-initializer is its own full-expression ([class.base.init] 7, [intro.execution] 5, [class.temporary]
            // 4), so they run right before that base or member is made and end right after it. Before, every
            // initializer's statements ran before the first member and all the temporaries ended after the last.
            std::vector<Node> pre;
            std::vector<Temp> temps;
            // stmt_temps' size when its base or member started: what the call made after it (an argument made into a
            // temporary for a `const T&` parameter) ends with it too.
            size_t mark = static_cast<size_t>(-1);
        };
        std::vector<Init> inits;
        auto begin_init = [&](Init* in) {
            if (in == nullptr) return;
            for (Node& n : in->pre) pre.push_back(std::move(n));
            in->pre.clear();
            if (in->mark == static_cast<size_t>(-1)) in->mark = stmt_temps.size();
        };
        auto finish_init = [&](Init* in) {
            if (in == nullptr) return true;
            if (in->mark != static_cast<size_t>(-1) && in->mark >= ctor_temps_base) {
                for (size_t ti = stmt_temps.size(); ti-- > in->mark;) {
                    Node end;
                    if (!temp_end_call(stmt_temps[ti], &end)) return false;
                    pre.push_back(std::move(end));
                }
                if (stmt_temps.size() > in->mark) stmt_temps.resize(in->mark);
            }
            for (size_t ti = in->temps.size(); ti-- > 0;) {
                Node end;
                if (!temp_end_call(in->temps[ti], &end)) return false;
                pre.push_back(std::move(end));
            }
            in->temps.clear();
            return true;
        };
        if (special == 1 && !implicit && accept(TColon)) {
            do {
                if (!is(TIdent)) {
                    error = "expected a member or base class name";
                    return false;
                }
                Init init;
                init.name = cur().text;
                size_t after_ns = at;
                while (after_ns + 2 < tokens.size() && tokens[after_ns].kind == TIdent &&
                       namespaces.count(tokens[after_ns].text) > 0 && tokens[after_ns + 1].kind == TColonColon &&
                       tokens[after_ns + 2].kind == TIdent)
                    after_ns += 2;  // std::string(s): the namespace names were kept because a '(' follows
                const bool type_named = after_ns != at ||
                                        (at + 1 < tokens.size() &&
                                         (tokens[at + 1].kind == TColonColon || tokens[at + 1].kind == TLt ||
                                          (typedefs.count(cur().text) > 0 && find_field_named(def, cur().text) < 0)));
                at = after_ns;
                init.name = cur().text;
                if (type_named && is(TIdent) && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen &&
                    typedefs.count(cur().text) == 0) {
                    next();  // ns::Base(x): the class's own name
                } else if (type_named) {
                    // std::string(s) or Base<T>(x) ([class.base.init]): a base named by a qualified name, a template-id
                    // or a typedef; it is matched to the base by the class it names.
                    Type bt;
                    bool imp = false;
                    bool exp = false;
                    if (!parse_type(&bt, &imp, &exp)) return false;
                    if (bt.base == 3 && bt.pointers == 0 && bt.struct_id >= 0)
                        init.name = structs[static_cast<size_t>(bt.struct_id)].name;
                } else {
                    next();
                }
                const size_t hoist_from = stmt_pre.size();
                const size_t temps_from = stmt_temps.size();
                if (accept(TLBrace)) {
                    // m{} and m{a, b} ([class.base.init] 3, [dcl.init.list]): {} value-initializes (zero for a scalar or
                    // an array), {a, b} passes the values as m(a, b) would. Own simplification: a class's
                    // initializer-list constructor is not chosen here.
                    while (!is(TRBrace) && !is(TEnd)) {
                        Node a;
                        if (!parse_expr(1, &a)) return false;
                        init.args.push_back(std::move(a));
                        if (!accept(TComma)) break;
                    }
                    if (!expect(TRBrace, "'}'")) return false;
                } else {
                    if (!expect(TLParen, "'('")) return false;
                    if (!parse_call_args(&init.args)) return false;
                }
                // Statements an argument needs before it (`p(new int(k))`: the allocation and the store) run right
                // before its base or member is made, and its temporaries end after it (Init::pre, Init::temps).
                for (size_t h = hoist_from; h < stmt_pre.size(); ++h) init.pre.push_back(std::move(stmt_pre[h]));
                stmt_pre.resize(hoist_from);
                for (size_t h = temps_from; h < stmt_temps.size(); ++h) init.temps.push_back(stmt_temps[h]);
                if (stmt_temps.size() > temps_from) stmt_temps.resize(temps_from);
                inits.push_back(std::move(init));
            } while (accept(TComma));
        }
        if (special == 1 && implicit && cur_inherit_sid >= 0 && fn->params.size() >= 1) {
            // An inherited constructor ([class.inhctor.init] 1): the base is made by the base's constructor with this
            // constructor's parameters, the other parts as the implicit default constructor makes them.
            Init init;
            init.name = structs[static_cast<size_t>(cur_inherit_sid)].name;
            for (size_t k = 1; k < fn->param_names.size(); ++k) init.args.push_back(node_name(fn->param_names[k]));
            inits.push_back(std::move(init));
        }
        if (special == 1 && implicit && cur_implicit_copy) {
            // Copy constructor made by the compiler: the base (its copy constructor if it has one,
            // else its fields one by one), the table pointer, then each member.
            auto other_field = [&](const std::string& f) {
                Node o;
                o.kind = Node::Field;
                o.op = TDot;
                o.text = f;
                o.kids.push_back(node_name("__o"));
                return o;
            };
            auto assign_field = [&](const std::string& f) {
                Node assign;
                assign.kind = Node::Assign;
                assign.op = TAssign;
                assign.number = 1;
                assign.kids.push_back(node_this_field(f));
                assign.kids.push_back(other_field(f));
                Node stmt;
                stmt.kind = Node::ExprStmt;
                stmt.kids.push_back(std::move(assign));
                return stmt;
            };
            // The virtual bases first, for a complete object only (Round 40, [class.copy.ctor] 14 with [class.base.init]
            // 13): each from the source's subobject, which is found through the source's own table (the source may be a
            // base of a larger object).
            if (!def.vbases.empty()) {
                std::vector<Node> outer = std::move(pre);
                pre.clear();
                vbptr_store_nodes(def, &pre);
                for (size_t k = 0; k < def.vbases.size(); ++k) {
                    const int w = def.vbases[k];
                    Node from = base_subobject(node_addr(node_name("__o")), cls, w);
                    if ((cur_implicit_move && has_move_ctor(w)) || class_has_copy(w)) {
                        std::vector<Node> args;
                        if (cur_implicit_move && has_move_ctor(w)) {
                            args.push_back(xvalue_of(std::move(from)));
                        } else {
                            Node d;
                            d.kind = Node::Unary;
                            d.op = TStar;
                            d.kids.push_back(std::move(from));
                            args.push_back(std::move(d));
                        }
                        Node call;
                        if (!special_call(w, "<ctor>", vb_subobject_this(def, k), std::move(args), &call)) return false;
                        push_ctor_call(std::move(call));
                    } else {
                        for (const Field& f : def.fields)
                            if (f.vb == static_cast<int>(k) && f.name.compare(0, 6, "__vptr") != 0)
                                pre.push_back(assign_field(f.name));
                    }
                }
                Node made = vb_if(std::move(pre));
                pre = std::move(outer);
                pre.push_back(std::move(made));
            }
            // Each base in declaration order ([class.copy.ctor] 14): by its copy constructor, given the base subobject of
            // the source, or field by field.
            for (const StructDef::BaseInfo& bi : def.bases) {
                if (cur_implicit_move && (has_move_ctor(bi.sid) || class_has_copy(bi.sid))) {
                    // The move constructor: the base from an rvalue of the source's base subobject (Round 37).
                    std::vector<Node> args;
                    args.push_back(xvalue_of(offset_ptr(node_addr(node_name("__o")), bi.off, bi.sid)));
                    Node call;
                    if (!special_call(bi.sid, "<ctor>",
                                      tag_base_ptr(bi.off == 0 ? node_name("this") : offset_ptr(node_name("this"), bi.off, bi.sid),
                                                   bi.sid),
                                      std::move(args), &call))
                        return false;
                    push_ctor_call(std::move(call));
                } else if (class_has_copy(bi.sid)) {
                    std::vector<Node> args;
                    args.push_back(node_name("__o"));
                    Node call;
                    if (!special_call(bi.sid, "<ctor>",
                                      tag_base_ptr(bi.off == 0 ? node_name("this") : offset_ptr(node_name("this"), bi.off, bi.sid),
                                                   bi.sid),
                                      std::move(args), &call))
                        return false;
                    push_ctor_call(std::move(call));
                } else {
                    for (size_t fi = bi.f0; fi < bi.f1; ++fi)
                        if (def.fields[fi].name.compare(0, 6, "__vptr") != 0) pre.push_back(assign_field(def.fields[fi].name));
                }
            }
            vb_vptr_stores(def, &pre);
            for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi) {
                const Field& field = def.fields[fi];
                if (field.name.compare(0, 6, "__vptr") == 0 || field.vb >= 0) continue;
                const Type& ft = field.type;
                if (cur_implicit_move && ft.base == 3 && ft.pointers == 0 && !ft.is_ref && !ft.is_array() &&
                    ft.struct_id >= 0 && (has_move_ctor(ft.struct_id) || class_has_copy(ft.struct_id))) {
                    // The move constructor: the member from an rvalue of the source's member (Round 37).
                    std::vector<Node> args;
                    args.push_back(xvalue_of(node_addr(other_field(field.name))));
                    Node call;
                    if (!special_call(ft.struct_id, "<ctor>", node_addr(node_this_field(field.name)), std::move(args), &call))
                        return false;
                    push_ctor_call(std::move(call));
                } else if (ft.base == 3 && ft.pointers == 0 && !ft.is_ref && ft.is_array() && ft.array_len > 0 &&
                           ft.struct_id >= 0 && (class_has_copy(ft.struct_id) || (cur_implicit_move && has_move_ctor(ft.struct_id)))) {
                    // An array of objects: each element is made from the source's element, by its move constructor
                    // in the implicit move constructor, else by its copy constructor ([class.copy.ctor] 14: "each
                    // element is direct-initialized with the corresponding subobject"). Before Round 38 the array's
                    // bytes were copied: `struct S { std::string s[2]; }` copies then shared their text buffers.
                    std::vector<Node> mine = array_elements(node_this_field(field.name), ft);
                    std::vector<Node> theirs = array_elements(other_field(field.name), ft);
                    const bool by_move = cur_implicit_move && has_move_ctor(ft.struct_id);
                    for (size_t k = 0; k < mine.size(); ++k) {
                        std::vector<Node> args;
                        args.push_back(by_move ? xvalue_of(node_addr(std::move(theirs[k]))) : std::move(theirs[k]));
                        Node call;
                        if (!special_call(ft.struct_id, "<ctor>", node_addr(std::move(mine[k])), std::move(args), &call))
                            return false;
                        push_ctor_call(std::move(call));
                    }
                } else if (ft.base == 3 && ft.pointers == 0 && !ft.is_ref && !ft.is_array() && ft.struct_id >= 0 &&
                    class_has_copy(ft.struct_id)) {
                    std::vector<Node> args;
                    args.push_back(other_field(field.name));
                    Node call;
                    if (!special_call(ft.struct_id, "<ctor>", node_addr(node_this_field(field.name)),
                                      std::move(args), &call))
                        return false;
                    push_ctor_call(std::move(call));
                } else if (obj_needs_ctor(ft) && !class_has_copy(ft.struct_id)) {
                    // A member with only a non-copy constructor is copied bytewise.
                    pre.push_back(assign_field(field.name));
                } else {
                    pre.push_back(assign_field(field.name));
                }
            }
        } else if (special == 1 && inits.size() == 1 && (inits[0].name == def.name || (!def.tmpl.empty() && inits[0].name == def.tmpl))) {
            // C() : C(42) {} : a delegating constructor ([class.base.init] 6): the target constructor makes the whole
            // object (base, table pointer, members), then this body runs.
            Node call;
            begin_init(&inits[0]);
            Node self = node_name("this");
            if (vb_head) {
                // The target makes what this constructor would: a complete object or a base subobject (Round 40).
                Type bytes;
                bytes.base = 2;
                bytes.pointers = 1;
                Type to;
                to.base = 3;
                to.struct_id = cls;
                to.pointers = 1;
                Node not_whole;
                not_whole.kind = Node::Binary;
                not_whole.op = TMinus;
                not_whole.kids.push_back(int_node(1));
                not_whole.kids.push_back(node_name("__vbm"));
                Node sum;
                sum.kind = Node::Binary;
                sum.op = TPlus;
                sum.kids.push_back(cast_node(bytes, std::move(self)));
                sum.kids.push_back(std::move(not_whole));
                self = cast_node(to, std::move(sum));
            }
            if (!special_call(cls, "<ctor>", std::move(self), std::move(inits[0].args), &call)) return false;
            push_ctor_call(std::move(call));
            if (!finish_init(&inits[0])) return false;
        } else if (special == 1) {
            // The virtual bases first, for a complete object only (Round 40, [class.base.init] 13.1): an initializer
            // naming one is used here; in a base subobject's constructor it is not ([class.base.init] 7).
            if (!def.vbases.empty()) {
                std::vector<Node> outer = std::move(pre);
                pre.clear();
                vbptr_store_nodes(def, &pre);
                for (size_t k = 0; k < def.vbases.size(); ++k) {
                    const int w = def.vbases[k];
                    const StructDef& ws = structs[static_cast<size_t>(w)];
                    if (!class_needs_ctor(ws)) continue;
                    std::vector<Node> args;
                    Init* vinit = nullptr;
                    for (Init& init : inits)
                        if (init.name == ws.name || (!ws.tmpl.empty() && init.name == ws.tmpl)) {
                            args = init.args;  // (a copy: a base subobject's constructor ignores it, see below)
                            vinit = &init;
                        }
                    Node call;
                    begin_init(vinit);
                    if (!special_call(w, "<ctor>", vb_subobject_this(def, k), std::move(args), &call)) return false;
                    push_ctor_call(std::move(call));
                    if (!finish_init(vinit)) return false;
                    if (eh_ && class_needs_dtor(ws)) {
                        eh_push_object(&pre, vb_subobject_this(def, k), w, 0, locals);
                        ++vb_held;
                    }
                }
                Node made = vb_if(std::move(pre));
                pre = std::move(outer);
                pre.push_back(std::move(made));
            }
            // The bases in declaration order ([class.base.init] 13), each with the arguments of its initializer.
            for (const StructDef::BaseInfo& bi : def.bases) {
                if (!class_needs_ctor(structs[static_cast<size_t>(bi.sid)])) continue;
                std::vector<Node> args;
                Init* base_init = nullptr;
                for (Init& init : inits)
                    if (init.name == structs[static_cast<size_t>(bi.sid)].name ||
                        (!structs[static_cast<size_t>(bi.sid)].tmpl.empty() && init.name == structs[static_cast<size_t>(bi.sid)].tmpl &&
                         def.bases.size() > 1)) {
                        args = std::move(init.args);
                        base_init = &init;
                    }
                // (A base with virtual bases is told it is a base subobject, Round 40.)
                const Node sub = tag_base_ptr(bi.off == 0 ? node_name("this") : offset_ptr(node_name("this"), bi.off, bi.sid),
                                              bi.sid);
                Node call;
                begin_init(base_init);
                if (!special_call(bi.sid, "<ctor>", sub, std::move(args), &call)) return false;
                push_ctor_call(std::move(call));
                if (!finish_init(base_init)) return false;
                if (eh_ && class_needs_dtor(structs[static_cast<size_t>(bi.sid)])) {
                    eh_push_object(&pre, sub, bi.sid, 0, locals);
                    ++eh_held;
                }
            }
            vb_vptr_stores(def, &pre);
            Init* pending_init = nullptr;  // the member made last: its temporaries end before the next one starts
            for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi) {
                if (!finish_init(pending_init)) return false;
                pending_init = nullptr;
                const Field& field = def.fields[fi];
                if (field.name.compare(0, 6, "__vptr") == 0 || field.vb >= 0) continue;
                Init* init = nullptr;
                for (Init& candidate : inits)
                    if (candidate.name == field.name) init = &candidate;
                begin_init(init);
                pending_init = init;
                if (def.ref_members.count(field.name) > 0) {
                    // r(x) for a reference member: the field is bound to x, it keeps x's address.
                    if (init == nullptr && implicit) {
                        // The implicit default constructor of an aggregate with a reference member and default member
                        // initializers (JsLibJson.cpp's `struct Reader { Runtime& rt; ... int depth = 0; }`; Round 33): it
                        // is deleted ([class.default.ctor] 2.3), but okay-ms runs it to store the other members' defaults
                        // before `Reader r{rt, text};` binds the reference (special_call). The reference is left unset.
                        continue;
                    }
                    if (init == nullptr || init->args.size() != 1) {
                        error = "the reference member " + field.name + " needs a member initializer";
                        return false;
                    }
                    Node assign;
                    assign.kind = Node::Assign;
                    assign.op = TAssign;
                    assign.kids.push_back(node_this_field(field.name));
                    assign.kids.push_back(node_addr(std::move(init->args[0])));
                    Node stmt;
                    stmt.kind = Node::ExprStmt;
                    stmt.kids.push_back(std::move(assign));
                    pre.push_back(std::move(stmt));
                    continue;
                }
                if (init == nullptr && field_is_aggr(field)) {
                    // `float m[16] = {...};` or `P p = {1, 2};`: element by element, then the rest is zero.
                    Node list;
                    const Node* item = nullptr;
                    if (field.init_at >= 0) {
                        const size_t saved_at = at;
                        at = static_cast<size_t>(field.init_at) - (field.init_aggr ? 0 : 1);
                        const bool ok = parse_init(&list);
                        at = saved_at;
                        if (!ok) return false;
                        if (list.kind == Node::Block && list.text == "init") list = elide_braces(field.type, list);
                        item = &list;
                    }
                    if (!lower_aggr(field.type, node_this_field(field.name), item, &pre)) return false;
                    continue;
                }
                if (obj_needs_ctor(field.type)) {
                    std::vector<Node> args;
                    std::vector<Node> after;  // destructors of the list's element temporaries, after the constructor
                    Type list_type;
                    const size_t brace = field.init_at < 0 ? 0 : static_cast<size_t>(field.init_at) - (field.init_aggr ? 0 : 1);
                    if (init == nullptr && field.init_at >= 0 && (field.init_braced || field.init_aggr) &&
                        !field.type.is_array() && tokens[brace].kind == TLBrace && tokens[brace + 1].kind != TRBrace &&
                        init_list_ctor_at_pos(field.type.struct_id, brace, &list_type)) {
                        // std::vector<std::string> options{"a", "b"}; as a default member initializer: the constructor
                        // that takes an initializer_list ([over.match.list], [class.base.init] 9).
                        Node list;
                        if (!read_list_at(brace, &after, [&]() { return init_list_temp(list_type, &list); })) return false;
                        args.push_back(std::move(list));
                    } else if (init == nullptr && field.init_at >= 0 && field.init_aggr && field.type.is_array() &&
                               field.type.more.empty() && field.type.base == 3 && tokens[brace].kind == TLBrace &&
                               tokens[brace + 1].kind != TRBrace) {
                        // `Vec2 uv[3] = {{0, 0}, {0, 0}, {0, 0}};` as a default member initializer (Ac3dReader.cpp's
                        // OTri; Round 39): each element made from its item or its own list, as a local array's are
                        // ([dcl.init.aggr] 4, [class.base.init] 9). Before, "expected an expression" at the inner '{'.
                        std::vector<Node> calls;
                        const Node member = node_this_field(field.name);
                        if (!read_list_at(brace, &after, [&]() {
                                Node list;
                                return parse_init(&list) && array_init_calls(field.name, field.type, list, &calls, &member);
                            }))
                            return false;
                        for (Node& c : calls) push_ctor_call(std::move(c));
                        for (Node& d : after) pre.push_back(std::move(d));
                        continue;
                    } else if (init != nullptr) args = std::move(init->args);
                    else if (field.init_at >= 0) {
                        // A default member initializer of a class member: `T x{a, b};` or `T x = e;`.
                        const size_t saved_at = at;
                        at = static_cast<size_t>(field.init_at);
                        if (field.init_aggr) ++at;  // `T x = {a, b};`: past the '{'
                        bool ok = true;
                        // `T x = {};` and `T a[N] = {};` (Profiler.hpp's `std::atomic<const char*> m_live[kLiveDepth] =
                        // {};`): an empty list is value-initialization, the default constructor of each object
                        // ([dcl.init.list] 3.5, 3.4; Round 32). It read an expression at the '}' before.
                        if (!(field.init_aggr && is(TRBrace))) {
                            do {
                                Node arg;
                                ok = parse_expr(1, &arg);
                                if (ok) args.push_back(std::move(arg));
                            } while (ok && (field.init_braced || field.init_aggr) && accept(TComma));
                        }
                        at = saved_at;
                        if (!ok) return false;
                    }
                    Node call;
                    {
                        // A member made from an object of its own class that has no copy constructor: the bytes are copied.
                        Type at_arg;
                        if (args.size() == 1 && !field.type.is_array() && static_type(args[0], &at_arg) &&
                            at_arg.base == 3 && at_arg.pointers == 0 && !at_arg.is_array() &&
                            at_arg.struct_id == field.type.struct_id && !class_has_copy(field.type.struct_id)) {
                            Node assign;
                            assign.kind = Node::Assign;
                            assign.op = TAssign;
                            assign.kids.push_back(node_this_field(field.name));
                            assign.kids.push_back(std::move(args[0]));
                            Node stmt;
                            stmt.kind = Node::ExprStmt;
                            stmt.kids.push_back(std::move(assign));
                            pre.push_back(std::move(stmt));
                            continue;
                        }
                    }
                    if (field.type.is_array() && args.empty()) {
                        if (!member_array_loop(field, false, "<ctor>", &call)) return false;
                        push_ctor_call(std::move(call));
                        for (Node& n : after) pre.push_back(std::move(n));
                        continue;
                    }
                    if (!special_call(field.type.struct_id, "<ctor>", node_addr(node_this_field(field.name)),
                                      std::move(args), &call))
                        return false;
                    push_ctor_call(std::move(call));
                    for (Node& n : after) pre.push_back(std::move(n));
                    if (eh_ && obj_needs_dtor(field.type)) {
                        eh_push_object(&pre, node_addr(node_this_field(field.name)), field.type.struct_id, 0, locals);
                        ++eh_held;
                    }
                } else if (init == nullptr && (field.init_at >= 0 || field.init_zero)) {
                    // The default member initializer of a member the constructor does not name.
                    Node value;
                    if (field.init_at >= 0) {
                        const size_t saved_at = at;
                        at = static_cast<size_t>(field.init_at);
                        const bool ok = parse_expr(1, &value);
                        at = saved_at;
                        if (!ok) return false;
                    } else {
                        value.kind = Node::IntLit;
                        value.number = 0;
                        value.type.base = 1;
                    }
                    if (field.type.memptr >= 0) class_ptr_convert(&value, field.type);  // `int C::*pm = nullptr;`: -1
                    Node assign;
                    assign.kind = Node::Assign;
                    assign.op = TAssign;
                    assign.kids.push_back(node_this_field(field.name));
                    assign.kids.push_back(std::move(value));
                    Node stmt;
                    stmt.kind = Node::ExprStmt;
                    stmt.kids.push_back(std::move(assign));
                    pre.push_back(std::move(stmt));
                } else if (init != nullptr && init->args.empty()) {
                    // `m()`: value-initialisation, zero for a scalar or an aggregate ([dcl.init]).
                    if (!lower_aggr(field.type, node_this_field(field.name), nullptr, &pre)) return false;
                } else if (init != nullptr && !init->args.empty() && field.type.base == 3 && field.type.pointers == 0 &&
                           !field.type.is_ref && !field.type.is_array() && field.type.struct_id >= 0 &&
                           !same_class_arg(init->args, field.type.struct_id)) {
                    // m{a, b} for a member of an aggregate class ([class.base.init] 7, [dcl.init.aggr] 4; the engine's
                    // BuiltinCtx `findNamed{&r, HostSceneFn{&r}}`, Round 34): each member from its item, the rest
                    // value-initialized.
                    Node list;
                    list.kind = Node::Block;
                    list.text = "init";
                    for (Node& a : init->args) list.kids.push_back(std::move(a));
                    list = elide_braces(field.type, list);
                    if (!lower_aggr(field.type, node_this_field(field.name), &list, &pre)) return false;
                } else if (init != nullptr) {
                    if (init->args.size() != 1) {
                        error = "member " + field.name + " takes one initializer";
                        return false;
                    }
                    Node assign;
                    assign.kind = Node::Assign;
                    assign.op = TAssign;
                    assign.kids.push_back(node_this_field(field.name));
                    if (field.type.memptr >= 0) class_ptr_convert(&init->args[0], field.type);  // pm(nullptr): -1
                    assign.kids.push_back(std::move(init->args[0]));
                    Node stmt;
                    stmt.kind = Node::ExprStmt;
                    stmt.kids.push_back(std::move(assign));
                    pre.push_back(std::move(stmt));
                }
            }
            if (!finish_init(pending_init)) return false;
            for (Init& init : inits) {
                begin_init(&init);  // (an initializer not matched above: its statements before its use below)
                bool known = false;
                for (const StructDef::BaseInfo& bi : def.bases)
                    if (init.name == structs[static_cast<size_t>(bi.sid)].name ||
                        (def.bases.size() > 1 && init.name == structs[static_cast<size_t>(bi.sid)].tmpl))
                        known = true;
                for (int w : def.vbases)  // a virtual base, direct or not ([class.base.init] 2)
                    if (init.name == structs[static_cast<size_t>(w)].name || init.name == structs[static_cast<size_t>(w)].tmpl)
                        known = true;
                for (size_t fi = def.base_fields; fi < def.fields.size(); ++fi)
                    if (def.fields[fi].name == init.name && def.fields[fi].vb < 0) known = true;
                std::vector<std::string> path;
                if (!known && init.args.size() <= 1 && anon_path(cls, init.name, &path)) {
                    // V() : i(0) with i a member of an anonymous union of V ([class.base.init] 2, [class.union.anon]):
                    // stored through the hidden member that holds it.
                    Node target = node_this_field(path[0]);
                    for (size_t pk = 1; pk < path.size(); ++pk) {
                        Node step;
                        step.kind = Node::Field;
                        step.op = TDot;
                        step.text = path[pk];
                        step.kids.push_back(std::move(target));
                        target = std::move(step);
                    }
                    Node member;
                    member.kind = Node::Field;
                    member.op = TDot;
                    member.text = init.name;
                    member.kids.push_back(std::move(target));
                    Node value;
                    if (init.args.empty()) {
                        value.kind = Node::IntLit;
                        value.type.base = 1;
                    } else {
                        value = std::move(init.args[0]);
                    }
                    Node assign;
                    assign.kind = Node::Assign;
                    assign.op = TAssign;
                    assign.kids.push_back(std::move(member));
                    assign.kids.push_back(std::move(value));
                    Node stmt;
                    stmt.kind = Node::ExprStmt;
                    stmt.kids.push_back(std::move(assign));
                    pre.push_back(std::move(stmt));
                    known = true;
                }
                if (!known) {
                    error = "no member or base class named " + init.name;
                    return false;
                }
            }
        } else {
            vb_vptr_stores(def, &pre);
            for (size_t fi = def.fields.size(); fi-- > def.base_fields;) {
                const Field& field = def.fields[fi];
                if (!obj_needs_dtor(field.type) || field.vb >= 0) continue;
                Node call;
                if (field.type.is_array()) {
                    if (!member_array_loop(field, true, "<dtor>", &call)) return false;
                } else if (!special_call(field.type.struct_id, "<dtor>", node_addr(node_this_field(field.name)), {}, &call)) {
                    return false;
                }
                post.push_back(std::move(call));
            }
            // The bases in reverse declaration order ([class.dtor] 13).
            for (size_t bk = def.bases.size(); bk-- > 0;) {
                const StructDef::BaseInfo& bi = def.bases[bk];
                if (!class_needs_dtor(structs[static_cast<size_t>(bi.sid)])) continue;
                Node call;
                if (!special_call(bi.sid, "<dtor>",
                                  tag_base_ptr(bi.off == 0 ? node_name("this") : offset_ptr(node_name("this"), bi.off, bi.sid),
                                               bi.sid),
                                  {}, &call))
                    return false;
                post.push_back(std::move(call));
            }
            // Then the virtual bases, in the reverse of the order they were made, for a complete object only (Round 40).
            if (!def.vbases.empty()) {
                std::vector<Node> vb_post;
                for (size_t k = def.vbases.size(); k-- > 0;) {
                    if (!class_needs_dtor(structs[static_cast<size_t>(def.vbases[k])])) continue;
                    Node call;
                    if (!special_call(def.vbases[k], "<dtor>", vb_subobject_this(def, k), {}, &call)) return false;
                    vb_post.push_back(std::move(call));
                }
                if (!vb_post.empty()) post.push_back(vb_if(std::move(vb_post)));
            }
        }
        // What is still there (an initializer stored without a constructor call: `x(f().y)`) runs and ends before the
        // body.
        for (Init& in : inits) {  // whatever no base or member took (its temporaries still end before the body)
            begin_init(&in);
            if (!finish_init(&in)) return false;
        }
        for (size_t h = ctor_pre_base; h < stmt_pre.size(); ++h) pre.push_back(std::move(stmt_pre[h]));
        if (stmt_pre.size() > ctor_pre_base) stmt_pre.resize(ctor_pre_base);
        if (!end_ctor_temps(&pre)) return false;
        Node block;
        block.kind = Node::Block;
        block.text = "scope";
        if (vb_head) vb_entry(cls, &block.kids);  // (Round 40) before anything reads this
        for (Node& n : pre) block.kids.push_back(std::move(n));
        if (!implicit) {
            Node user;
            if (!parse_block(&user, locals)) return false;
            if ((eh_held > 0 || vb_held > 0) && contains_return(user)) {
                error = "a return in a constructor body is not supported with exceptions";
                return false;
            }
            block.kids.push_back(std::move(user));
        }
        for (int k = 0; k < eh_held; ++k) block.kids.push_back(eh_call("__okay_eh_pop", {}));
        if (vb_held > 0) {
            std::vector<Node> pops;
            for (int k = 0; k < vb_held; ++k) pops.push_back(eh_call("__okay_eh_pop", {}));
            block.kids.push_back(vb_if(std::move(pops)));
        }
        for (Node& n : post) block.kids.push_back(std::move(n));
        if (special == 1) {
            Node ret;
            ret.kind = Node::Return;
            ret.kids.push_back(node_name("this"));
            block.kids.push_back(std::move(ret));
        }
        fn->body = std::move(block);
        return true;
    }

    // special is 1 for a constructor and 2 for a destructor: the parts of the object are
    // constructed before the body and destroyed after it. An implicit one has no body.
    // auto f() { ... } and decltype(auto) f() { ... } ([dcl.spec.auto]): the body is read once with no result type,
    // to learn the type of the first return statement (no return: void), and the function gets that type. `auto` drops
    // a reference and a top-level const and turns an array into a pointer; `auto&` keeps the written reference;
    // `decltype(auto)` keeps a reference when the returned expression is one (a call returning T&, a reference name).
    // Own simplification: only the first return is looked at, and `return (x);` is not made a reference.
    bool deduce_return(FuncDecl* fn, int cls, int special, bool implicit) {
        const int mode = fn->ret.deduce;
        const bool written_ref = fn->ret_ref;
        FuncDecl probe = *fn;
        probe.ret = Type{};
        probe.ret.base = 0;
        probe.ret_ref = false;
        probe.sret = false;
        probe.sret_small = false;
        const bool saved_probe = lam_probe;
        const bool saved_seen = lam_probe_seen;
        const Type saved_type = lam_probe_type;
        const std::string saved_fn = lam_probe_fn;
        const bool saved_ref = lam_probe_ref;
        lam_probe = true;
        lam_probe_seen = false;
        lam_probe_ref = false;
        lam_probe_type = Type{};
        lam_probe_fn = fn->name;
        const size_t funcs_before = funcs.size();
        std::vector<Node> keep_pre = std::move(stmt_pre);
        stmt_pre.clear();
        std::vector<Temp> keep_temps = std::move(stmt_temps);
        stmt_temps.clear();
        const size_t probe_at = at;
        const bool ok = parse_function_body(&probe, cls, special, implicit);
        at = probe_at;
        stmt_pre = std::move(keep_pre);
        stmt_temps = std::move(keep_temps);
        (void)funcs_before;  // what the probe made (template instances, lambdas) is kept: a class records an instance as
                             // made, so it would not be made again when the body is read for real
        Type found = lam_probe_type;
        const bool seen = lam_probe_seen;
        const bool seen_ref = lam_probe_ref;
        lam_probe = saved_probe;
        lam_probe_seen = saved_seen;
        lam_probe_type = saved_type;
        lam_probe_fn = saved_fn;
        lam_probe_ref = saved_ref;
        if (!ok) return false;
        Type r;
        if (seen) {
            r = found;
        } else {
            r.base = 0;
        }
        r.deduce = 0;
        if (written_ref || (mode == 2 && seen_ref)) r.is_ref = true;
        fn->ret = r;
        fn->ret_ref = false;
        if (fn->ret.is_ref) {
            fn->ret_ref = true;
            fn->ret.is_ref = false;
            fn->ret.pointers += 1;
        }
        if (fn->func_id >= 0) {
            Type& fr = func_types[static_cast<size_t>(fn->func_id)].ret;
            fr = fn->ret;
            if (fn->ret_ref) {  // as finish_signature: the pointer's signature keeps the reference (Round 32)
                fr.pointers -= 1;
                fr.is_ref = true;
            }
        }
        fn->set_result(fits_register(fn->ret));
        return true;
    }

    bool parse_function_body(FuncDecl* fn, int cls, int special = 0, bool implicit = false) {
        if (fn->ret.deduce != 0 && !deduce_return(fn, cls, special, implicit)) return false;
        // The function's own parameter packs (`A... args` read as args#0, args#1, ...): a member body compiled later, as
        // function__fn<R, A...>::operator()(A... args) is when first called, saw the pack of the instance read last
        // ([temp.variadic] 5; Round 33: std::function<Value(Runtime&, const std::string&)> expanded three arguments,
        // the count of another std::function's pack). Restored when the body is done.
        struct PackScope {
            std::map<std::string, std::vector<std::string>>& packs;
            std::map<std::string, std::vector<std::string>> saved;
            ~PackScope() { packs = saved; }
        } pack_scope{param_packs, param_packs};
        {
            std::map<std::string, std::vector<std::string>> own;
            for (const std::string& pn : fn->param_names) {
                const size_t hash = pn.rfind('#');
                if (hash == std::string::npos || hash == 0 || hash + 1 >= pn.size()) continue;
                own[pn.substr(0, hash)].push_back(pn);
            }
            for (auto& entry : own) param_packs[entry.first] = entry.second;
        }
        std::vector<Local>* saved_locals = cur_locals;
        const std::vector<std::vector<DObj>> saved_dscopes = dscopes;
        const size_t saved_dbase = fn_dbase;
        const Type saved_ret = cur_ret;
        dscopes.clear();
        fn_dbase = 0;
        cur_ret = fn->ret;
        const int saved_special = cur_special;
        cur_special = special;
        const bool saved_ret_ref = cur_ret_ref;
        cur_ret_ref = fn->ret_ref;
        const std::string saved_fn = current_fn;
        const bool saved_fn_inline = cur_fn_inline;
        const std::string saved_fn_symbol = cur_fn_symbol;
        cur_fn_inline = fn->is_inline;
        cur_fn_symbol = fn->symbol.empty() ? fn->name : fn->symbol;
        const int saved_lambda_seq = fn_lambda_seq;
        fn_lambda_seq = 0;
        if (cls >= 0 && !structs[static_cast<size_t>(cls)].inline_key.empty()) {
            // A lambda's operator() in an inline function: its static locals are shared too (Round 37), named from the
            // enclosing function and the lambda's number (StructDef::inline_key), not from the file's lambda counter.
            const size_t sep = fn->name.find("::");
            cur_fn_inline = true;
            cur_fn_symbol = structs[static_cast<size_t>(cls)].inline_key + "$" +
                            (sep == std::string::npos ? fn->name : fn->name.substr(sep + 2));
        }
        const int saved_depth = scope_depth;
        const std::vector<int> saved_parent = scope_parent;
        const int saved_class = cur_class;
        scope_depth = 0;
        scope_parent.clear();
        scope_parent.push_back(0);
        cur_class = cls;
        std::vector<Local> locals;
        if (fn->sret || fn->sret_small) {
            Local hidden;
            hidden.name = "__sret";
            hidden.type.pointers = 1;
            hidden.type.base = 3;
            hidden.type.struct_id = fn->ret.struct_id;
            place_local(&locals, hidden);
            fn->sret_off = locals.back().offset;
        }
        fn->param_base = static_cast<int>(locals.size());
        for (size_t p = 0; p < fn->param_names.size(); ++p) {
            Local local;
            local.name = fn->param_names[p];
            local.type = fn->params[p];
            if (p < fn->param_ref.size() && fn->param_ref[p]) {
                local.type.pointers -= 1;
                local.type.is_ref = true;
            }
            // An unnamed by-value parameter that the function destroys (below) gets a hidden name.
            if (local.name.empty() && obj_needs_dtor(local.type)) local.name = "__pa" + std::to_string(p);
            place_local(&locals, local);
        }
        fn->nparams = static_cast<int>(fn->params.size());
        // The function destroys its by-value parameters of a class with a destructor when it returns, latest first
        // ([expr.call] 7: implementation-defined; the Microsoft x64 convention has the callee destroy them; Round 36).
        // They are the objects of a scope around the body, so a return and unwinding destroy them too. The caller
        // hands its copy over and does not destroy it (adjust_args).
        dscopes.emplace_back();
        std::vector<Node> param_records;
        for (size_t p = 0; p < fn->param_names.size(); ++p) {
            const Local pl = locals[static_cast<size_t>(fn->param_base) + p];  // a copy: eh_push_object adds locals
            if (pl.type.is_ref || !obj_needs_dtor(pl.type) || pl.type.is_array()) continue;
            if (!eh_push_object(&param_records, node_addr(node_name(pl.name)), pl.type.struct_id, 0, &locals)) return false;
            DObj obj;
            obj.name = pl.name;
            obj.sid = pl.type.struct_id;
            dscopes.back().push_back(std::move(obj));
        }
        if (cls >= 0 && structs[static_cast<size_t>(cls)].local_fn && saved_locals != nullptr &&
            structs[static_cast<size_t>(cls)].name.compare(0, 5, "__lam") != 0) {
            // A class defined in a function body may name the function's static locals ([class.local] 1; Round 30,
            // VisualScriptComponent.hpp's `struct Depth { Depth() { ++depth; } ... }` beside `static int depth`).
            for (const Local& outer : *saved_locals) {
                if (!outer.is_static) continue;
                bool hidden = false;
                for (const Local& own : locals)
                    if (own.name == outer.name) hidden = true;
                if (!hidden) place_local(&locals, outer);
            }
        }
        current_fn = fn->name;
        cur_locals = &locals;
        fn->line = cur().line;
        bool ok = true;
        if (special == 0) {
            ok = parse_block(&fn->body, &locals);
        } else {
            ok = parse_special_body(fn, cls, special, implicit, &locals);
        }
        if (ok && !dscopes.empty() && !dscopes.back().empty()) {
            std::vector<Node> param_dtors;
            ok = dtor_nodes(dscopes.size() - 1, &param_dtors);
            if (ok && fn->body.kind != Node::Block) {
                Node wrap;
                wrap.kind = Node::Block;
                wrap.kids.push_back(std::move(fn->body));
                fn->body = std::move(wrap);
            }
            if (ok) {
                fn->body.kids.insert(fn->body.kids.begin(), std::make_move_iterator(param_records.begin()),
                                     std::make_move_iterator(param_records.end()));
                // A constructor's body ends with its `return this` (parse_special_body): the parameters are destroyed
                // before it (Round 38; before, the destructors came after the return and never ran, so `Keep(shared_ptr
                // p) : k(std::move(p))` left one count too many and a by-value class parameter alive).
                size_t at_end = fn->body.kids.size();
                if (special == 1 && at_end > 0 && fn->body.kids[at_end - 1].kind == Node::Return) --at_end;
                fn->body.kids.insert(fn->body.kids.begin() + static_cast<std::ptrdiff_t>(at_end),
                                     std::make_move_iterator(param_dtors.begin()), std::make_move_iterator(param_dtors.end()));
            }
        }
        fn->end_line = at > 0 ? tokens[at - 1].line : 0;
        dscopes = saved_dscopes;
        fn_dbase = saved_dbase;
        cur_ret = saved_ret;
        cur_special = saved_special;
        cur_ret_ref = saved_ret_ref;
        cur_locals = saved_locals;  // a template instance is parsed in the middle of another function
        for (StructDef& sd : structs)  // this body's local classes are out of scope ([class.local])
            if (sd.local_body == &locals) sd.local_body = nullptr;
        current_fn = saved_fn;
        cur_fn_inline = saved_fn_inline;
        cur_fn_symbol = saved_fn_symbol;
        fn_lambda_seq = saved_lambda_seq;
        scope_depth = saved_depth;
        scope_parent = saved_parent;
        cur_class = saved_class;
        if (!ok) return false;
        fn->defined = true;
        fn->locals = std::move(locals);
        return true;
    }

    void finish_signature(FuncDecl* fn) {
        if (fn->ret.is_ref) {
            fn->ret_ref = true;
            fn->ret.is_ref = false;
            fn->ret.pointers += 1;
        }
        fn->param_ref.assign(fn->params.size(), false);
        for (size_t i = 0; i < fn->params.size(); ++i) {
            if (!fn->params[i].is_ref) continue;
            fn->param_ref[i] = true;
            fn->params[i].is_ref = false;
            fn->params[i].pointers += 1;
        }
        FuncType ft;
        ft.ret = fn->ret;
        if (fn->ret_ref) {
            // A function that returns a reference keeps it in its pointer's signature (Round 32): a call through the
            // pointer, or of a lambda without captures (called by its name), is then an lvalue of the referred type
            // (fp_reference_result), as `[]() -> int& {...}()` must be ([expr.call] 14). It read as a pointer before.
            ft.ret.pointers -= 1;
            ft.ret.is_ref = true;
        }
        ft.params = fn->params;
        // The pointer's signature keeps the reference parameters as references, as a declared function pointer type
        // has them: a call through it binds its arguments the same way (adjust_fp_args), and the code generator passes
        // a reference as an address.
        for (size_t i = 0; i < ft.params.size(); ++i)
            if (fn->param_ref[i]) {
                ft.params[i].pointers -= 1;
                ft.params[i].is_ref = true;
            }
        ft.vararg = fn->vararg;
        ft.member = fn->member;
        fn->func_id = static_cast<int>(func_types.size());
        func_types.push_back(ft);
        fn->set_result(fits_register(fn->ret));
    }


    // ---- templates (ISO/IEC 14882 [temp]) ----
    // A template is kept as a range of tokens and parsed again with its parameters bound: a type
    // parameter is a typedef, a value parameter an enumerator. An instance is named
    // Box<H> (H is the decorated spelling of int) and its symbols use ?$Box@H, the public MSVC
    // decoration of a template instance; a function instance is ??$name@args@@YA<ret><params>@Z.
    struct TParam {
        std::string name;
        bool is_type = true;
        bool has_def = false;
        size_t def_at = 0;
        bool is_pack = false;
    };
    struct TDecl {
        std::vector<TParam> params;
        size_t start = 0;
        size_t end = 0;
        std::vector<Type> proto;  // function templates: parameter types, a parameter T is base 100 + index
        // Function templates: how many leading parameters have no default argument (a call may leave the others out,
        // [dcl.fct.default]; Round 30). -1: every parameter is needed.
        int required = -1;
        bool takes(size_t nargs) const {
            size_t fixed = 0;
            bool has_pack = false;
            for (const Type& pt : proto) {
                if (pt.pack) has_pack = true;
                else ++fixed;
            }
            if (has_pack) return nargs >= fixed;
            return nargs == proto.size() || (required >= 0 && nargs >= static_cast<size_t>(required) && nargs < proto.size());
        }
        // The namespace the template was declared in: a bare call in an instance's body finds the functions of that
        // namespace, wherever the instance is made ([temp.nondep], [basic.lookup.unqual]; Round 29).
        std::string ns;
    };
    struct TPat {
        std::string name;
        std::vector<TArg> args;
    };
    struct ClassSpec {
        TDecl td;
        std::vector<TArg> pattern;
        std::string key;  // the argument list spelled with parameters numbered, to pair definitions
        // The argument lists of std::void_t<...> in the pattern (token ranges, '<' excluded, '>' excluded): the
        // specialization fits only when each of their types can be formed with the deduced arguments ([temp.alias] 2,
        // [temp.deduct] 8, [meta.trans.other] void_t; Round 32, okayscript's HasInt<V, void_t<decltype(...)>>).
        std::vector<std::pair<size_t, size_t>> checks;
    };
    struct OolDef {
        TDecl td;
        std::string member;  // a name, "<ctor>" or "<dtor>"
        size_t paren = 0;
        std::string spec_key;  // empty: the primary template; else the specialization it belongs to
        // template <> int Box<int>::get() { ... }: a member of the instance Box<int> of the primary
        // template, replacing the primary's definition for those arguments only.
        bool explicit_inst = false;
        std::vector<TArg> eargs;
    };
    struct OolStatic {
        TDecl td;
        std::string member;
        size_t init_at = 0;  // the token after '=', or 0 when there is no initializer
        std::string spec_key;
    };
    std::map<std::string, std::vector<OolStatic>> ool_statics{};
    // template <typename U> U conv(U x) { ... } declared inside a class ([temp.mem]): kept as a
    // token range with the class's own parameter values at that point, instantiated at a call.
    struct MemberTmpl {
        TDecl td;
        TDecl ctx;
        std::vector<TArg> ctx_args;
        bool is_static = false;
        std::string owner;      // the class (or class template) name the definition is written with
        bool bodyless = false;  // declared in the class, defined outside it
    };
    // template <typename U> U S::add(U x) { ... } or template <typename T> template <typename U>
    // U B<T>::add(U x) { ... }: the definition of a member function template outside its class.
    struct OolMemberTmpl {
        TDecl outer;  // the class template's parameters (empty for a plain class)
        TDecl td;     // the member template's own parameters; start/end is the definition
    };
    std::map<std::pair<std::string, std::string>, OolMemberTmpl> ool_member_tmpls{};
    std::map<std::pair<int, std::string>, MemberTmpl> member_tmpls{};
    // Every member template of one name, in the order declared (overloaded constructor templates: shared_ptr(Y*) and
    // shared_ptr(const shared_ptr<Y>&)); member_tmpls keeps the last one.
    std::map<std::pair<int, std::string>, std::vector<MemberTmpl>> member_tmpl_all{};
    TDecl inst_td{};
    struct DeferredInst {
        int sid = -1;
        std::vector<size_t> methods;
        std::string name;
        TDecl td;
        std::vector<TArg> args, bind_args;
        bool primary = true;
        std::string spec_key;
    };
    std::vector<DeferredInst> deferred_insts{};
    bool define_deferred_inst(const DeferredInst& d) {
        const auto saved = bind_params(d.td, d.bind_args);
        const std::string saved_base = inst_base_name;
        const std::vector<TArg> saved_inst_args = inst_args;
        const bool saved_primary = inst_primary;
        const std::string saved_spec_key = inst_spec_key;
        const std::vector<TArg> saved_spec_args = inst_spec_args;
        const TDecl saved_inst_td = inst_td;
        inst_base_name = d.name;
        inst_args = d.args;
        inst_primary = d.primary;
        inst_spec_key = d.spec_key;
        inst_spec_args = d.bind_args;
        inst_td = d.td;
        // The injected class name and the member typedefs, as they were inside the class body.
        std::vector<std::pair<std::string, std::pair<bool, Type>>> shadowed;
        auto put = [&](const std::string& n, const Type& t) {
            auto old = typedefs.find(n);
            shadowed.push_back({n, {old != typedefs.end(), old != typedefs.end() ? old->second : Type{}}});
            typedefs[n] = t;
        };
        Type self;
        self.base = 3;
        self.struct_id = d.sid;
        put(d.name, self);
        const std::map<std::string, Type> tds = structs[static_cast<size_t>(d.sid)].tdefs;
        for (const auto& td : tds) put(td.first, td.second);
        for (size_t mi : d.methods) {
            if (structs[static_cast<size_t>(d.sid)].methods[mi].body_at == 0) continue;
            const size_t pre_before = stmt_pre.size();
            const size_t temps_before = stmt_temps.size();
            if (define_method(d.sid, mi)) continue;
            unusable_members[structs[static_cast<size_t>(d.sid)].methods[mi].qname] = error;
            error.clear();
            stmt_pre.resize(std::min(stmt_pre.size(), pre_before));
            stmt_temps.resize(std::min(stmt_temps.size(), temps_before));
        }
        for (size_t k = shadowed.size(); k-- > 0;) {
            if (shadowed[k].second.first) typedefs[shadowed[k].first] = shadowed[k].second.second;
            else typedefs.erase(shadowed[k].first);
        }
        inst_base_name = saved_base;
        inst_args = saved_inst_args;
        inst_primary = saved_primary;
        inst_spec_key = saved_spec_key;
        inst_spec_args = saved_spec_args;
        inst_td = saved_inst_td;
        unbind_params(saved);
        return true;
    }
    std::vector<TPat> tpats{};
    std::map<std::string, std::vector<ClassSpec>> class_specs{};
    std::map<std::string, std::vector<OolDef>> ool_defs{};
    std::map<std::string, size_t> func_specs{};  // key of an explicit specialization -> its declaration
    const std::map<std::string, size_t>* pat_values = nullptr;  // set while a pattern is read
    std::vector<std::pair<size_t, size_t>> pat_checks{};  // the void_t argument lists of the pattern being read
    bool pat_rest_ok = false;  // a class specialization's pattern may end in `Rest...`
    std::vector<TArg> inst_args{};
    std::vector<TArg> inst_spec_args{};
    std::string inst_spec_key{};
    const std::vector<TArg>& inst_bind_args() const { return inst_primary ? inst_args : inst_spec_args; }
    // The tokens from the '<' at lt to its '>', a parameter name replaced by its number, so a
    // specialization and the out-of-class definitions of its members can be matched ([temp.spec]).
    std::string pattern_key(size_t lt, const TDecl& td) const {
        std::string out;
        int depth = 0;
        for (size_t i = lt; i < tokens.size() && tokens[i].kind != TEnd; ++i) {
            if (tokens[i].kind == TLt) ++depth;
            else if (tokens[i].kind == TGt) --depth;
            std::string piece = tokens[i].kind == TIdent ? tokens[i].text : std::to_string(static_cast<int>(tokens[i].kind));
            if (tokens[i].kind == TNumber) piece += "#" + std::to_string(tokens[i].number);
            for (size_t k = 0; k < td.params.size(); ++k)
                if (tokens[i].kind == TIdent && tokens[i].text == td.params[k].name) piece = "$" + std::to_string(k);
            out += piece + " ";
            if (depth == 0) break;
        }
        return out;
    }
    bool match_loose = false;  // deducing from call arguments: a later argument may convert
    bool inst_primary = false;
    std::map<std::string, TDecl> class_templates{};
    std::map<std::string, TDecl> func_templates{};
    // Variable templates by bare name: the template's parameters and the first token of the initializer.
    struct VarTmpl {
        TDecl td;
        size_t init_at = 0;
    };
    std::map<std::string, VarTmpl> var_templates{};
    // The local variables of the functions around the lambda bodies being read (innermost last), for decltype.
    std::vector<const std::vector<Local>*> lam_outer_locals_{};
    int local_class_count_ = 0;  // local classes decorated so far (Name@__l<n>)
    // name<args> for a variable template: the initializer read again with the parameters bound to args, as a value
    // (okay-ms's variable templates are constants: the address of one cannot be taken).
    bool parse_var_template_use(const VarTmpl& vt, Node* out) {
        std::vector<TArg> targs;
        if (!parse_template_args(vt.td, &targs, false)) return false;
        const auto bound = bind_params(vt.td, targs);
        const size_t saved = at;
        at = vt.init_at;
        const bool ok = parse_expr(1, out);
        const bool ended = ok && is(TSemi);
        at = saved;
        unbind_params(bound);
        if (ok && !ended) {
            error = "expected ';' after the initializer of a variable template";
            return false;
        }
        return ok;
    }
    // Further templates of the same name (overloads), told apart by the number of arguments: one
    // with a parameter pack takes any number from its fixed parameters up, and loses to a template
    // with exactly the number of parameters ([temp.func.order], simplified).
    std::map<std::string, std::vector<TDecl>> func_template_extra{};
    // The overloads whose template parameters accept the explicit template arguments of the call being read (f<0>(t)
    // cannot be a template <class X> f overload): set by parse_func_template_args, used once by pick_func_template.
    std::vector<const TDecl*> explicit_fit_{};
    std::string explicit_fit_name_{};
    // Reads f<...> for the function template `name`: the arguments are read against each overload in turn, since an
    // overload set may mix type and value parameters (std::get<0>(tuple) and std::get<T>(variant), [temp.over]); the
    // overloads they fit are remembered for pick_func_template.
    bool parse_func_template_args(const std::string& name, std::vector<TArg>* out) {
        std::vector<const TDecl*> cands{&func_templates[name]};
        auto extra = func_template_extra.find(name);
        if (extra != func_template_extra.end())
            for (const TDecl& cand : extra->second) cands.push_back(&cand);
        const size_t start = at;
        size_t end = start;
        std::string first_error;
        std::vector<const TDecl*> fit;
        for (const TDecl* cand : cands) {
            at = start;
            error.clear();
            std::vector<TArg> args;
            if (!parse_template_args(*cand, &args, true)) {
                if (first_error.empty()) first_error = error;
                continue;
            }
            if (fit.empty()) {
                *out = std::move(args);
                end = at;
            }
            fit.push_back(cand);
            if (cands.size() == 1) break;
        }
        error.clear();
        if (fit.empty()) {
            error = first_error;
            return false;
        }
        at = end;
        explicit_fit_ = fit.size() == cands.size() ? std::vector<const TDecl*>() : fit;
        explicit_fit_name_ = name;
        return true;
    }
    // The number of arguments of the call whose '(' is at `open` (top-level commas; 0 for "()").
    size_t call_arg_count_at(size_t open) const {
        int depth = 0;
        size_t count = 0;
        bool any = false;
        for (size_t k = open; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
            const Tok kk = tokens[k].kind;
            if (kk == TLParen || kk == TLBrack || kk == TLBrace) {
                if (depth++ > 0) any = true;
                continue;
            }
            if (kk == TRParen || kk == TRBrack || kk == TRBrace) {
                if (--depth == 0) break;
                continue;
            }
            any = true;
            if (kk == TComma && depth == 1) ++count;
        }
        return any ? count + 1 : 0;
    }
    // Whether an overload of the function template `name` takes nargs arguments (by its parameters; a pack takes any
    // number from its fixed parameters up). Defaults of function templates are not counted.
    bool func_template_takes(const std::string& name, size_t nargs) {
        std::vector<const TDecl*> cands{&func_templates[name]};
        auto extra = func_template_extra.find(name);
        if (extra != func_template_extra.end())
            for (const TDecl& cand : extra->second) cands.push_back(&cand);
        for (const TDecl* cand : cands)
            if (cand->takes(nargs)) return true;
        return false;
    }
    const TDecl& pick_func_template(const std::string& name, size_t nargs) {
        std::vector<const TDecl*> only;
        if (explicit_fit_name_ == name) only.swap(explicit_fit_);
        explicit_fit_.clear();
        explicit_fit_name_.clear();
        const TDecl* best = &func_templates[name];
        if (!only.empty()) best = only.front();
        bool best_exact = false;
        auto consider = [&](const TDecl& cand) {
            if (!only.empty() && std::find(only.begin(), only.end(), &cand) == only.end()) return;
            bool has_pack = false;
            for (const Type& pt : cand.proto)
                if (pt.pack) has_pack = true;
            if (!cand.takes(nargs)) return;
            if (!has_pack && !best_exact) {
                best = &cand;
                best_exact = true;
            } else if (!best_exact && best == (only.empty() ? &func_templates[name] : only.front())) {
                best = &cand;
            }
        };
        consider(func_templates[name]);
        auto extra = func_template_extra.find(name);
        if (extra != func_template_extra.end())
            for (const TDecl& cand : extra->second) consider(cand);
        return *best;
    }
    std::string pending_sym{};
    std::string inst_base_name{};

    static std::string value_code(long long v) {
        // $0 and the value: 1..10 is one digit, 0 is A@, larger values are hex digits A-P ending in @.
        std::string out = "$0";
        if (v >= 1 && v <= 10) return out + static_cast<char>('0' + (v - 1));
        if (v == 0) return out + "A@";
        std::string hex;
        unsigned long long u = static_cast<unsigned long long>(v);
        while (u > 0) {
            hex.insert(hex.begin(), static_cast<char>('A' + (u & 15)));
            u >>= 4;
        }
        return out + hex + "@";
    }
    // The decorated spelling of a template argument's type. A pointer to a function (a lambda without captures is
    // one here) is P6A, the result, the parameters and @Z, so two lambdas of other signatures make two instances
    // (Round 30: both were PEAH, and the second call used the first one's instance: wrong code).
    std::string targ_type_code(const Type& t) const { return cxx_type(t, &structs); }
    std::string arg_code(const TArg& a) const {
        if (a.is_pack) {  // MSVC writes the elements of a pack one after the other
            std::string out;
            for (const Type& t : a.pack) out += targ_type_code(t);
            return out;
        }
        return a.is_value ? value_code(a.value) : targ_type_code(a.type);
    }
    std::string arg_key(const TArg& a) const {
        if (a.is_pack) {
            std::string out = "{";
            for (const Type& t : a.pack) out += targ_type_code(t) + ";";
            return out + "}";
        }
        return a.is_value ? "$" + std::to_string(a.value) : targ_type_code(a.type);
    }
    // Packs in scope: typename... Ts is a list of types, a function parameter pack names the
    // parameters it was expanded to.
    std::map<std::string, std::vector<Type>> type_packs{};
    std::map<std::string, std::vector<std::string>> param_packs{};

    // At a class template name inside '(': is it `(Box<T>)`, `(Box<T>*)` or `(Box<T>&)`, a cast? Not when the argument list
    // is followed by anything else (`(is_arithmetic<It>::value)`, `(Box<int>(x) + 1)`).
    bool template_id_cast_at(size_t i) const {
        size_t k = i + 1;
        int angle = 0;
        for (; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
            if (tokens[k].kind == TLt) ++angle;
            else if (tokens[k].kind == TGt && --angle == 0) break;
        }
        if (k + 1 >= tokens.size()) return false;
        size_t j = k + 1;
        while (j < tokens.size() && (tokens[j].kind == TStar || tokens[j].kind == TAmp || tokens[j].kind == TAndAnd ||
                                     tokens[j].kind == TConst))
            ++j;
        return j < tokens.size() && tokens[j].kind == TRParen;
    }
    bool is_template_name_at(size_t i) const {
        if (!(i + 1 < tokens.size() && tokens[i].kind == TIdent && tokens[i + 1].kind == TLt &&
              class_templates.count(tokens[i].text) > 0))
            return false;
        // A local variable or a data member of the same name hides the template ([basic.scope.hiding]): `duration < k`
        // in a Tween member compares its `duration`.
        if (!tokens[i].nsq && ((cur_locals != nullptr && local_visible(tokens[i].text)) || member_hides(tokens[i].text, tokens[i + 1].kind)))
            return false;
        return true;
    }

    // At '<': the arguments up to '>', then the defaults. 'partial' lets a function template be
    // given only its first arguments.
    bool parse_template_args(const TDecl& td, std::vector<TArg>* out, bool partial) {
        if (!expect(TLt, "'<'")) return false;
        size_t idx = 0;
        while (!is(TGt) && !is(TEnd)) {
            if (idx >= td.params.size()) {
                error = "too many template arguments";
                return false;
            }
            if (td.params[idx].is_pack) {
                // The rest of the arguments belong to the pack; Rest... splices another pack in.
                TArg pa;
                pa.is_pack = true;
                while (!is(TGt) && !is(TEnd)) {
                    if (is(TIdent) && type_packs.count(cur().text) > 0 && at + 1 < tokens.size() &&
                        tokens[at + 1].kind == TEllipsis) {
                        for (const Type& t : type_packs[cur().text]) pa.pack.push_back(t);
                        next();
                        next();
                    } else if (pat_rest_ok && is(TIdent) && at + 2 < tokens.size() && tokens[at + 1].kind == TEllipsis &&
                               tokens[at + 2].kind == TGt && typedefs.count(cur().text) > 0 &&
                               typedefs[cur().text].base >= 100) {
                        // A specialization's pattern ends in its own pack parameter: Box<T, Rest...>.
                        pa.rest = typedefs[cur().text].base - 100;
                        next();
                        next();
                    } else {
                        TArg one;
                        if (!parse_one_arg(td.params[idx], &one)) return false;
                        pa.pack.push_back(one.type);
                    }
                    if (!accept(TComma)) break;
                }
                out->push_back(std::move(pa));
                ++idx;
                break;
            }
            TArg a;
            if (!parse_one_arg(td.params[idx], &a)) return false;
            out->push_back(std::move(a));
            ++idx;
            if (!accept(TComma)) break;
        }
        if (!expect(TGt, "'>'")) return false;
        for (; idx < td.params.size(); ++idx) {
            if (td.params[idx].is_pack) {
                // f<X>(box) with f's pack not written: it is deduced from the call ([temp.arg.explicit] 4).
                if (partial) break;
                TArg empty;
                empty.is_pack = true;
                out->push_back(std::move(empty));
                continue;
            }
            if (!td.params[idx].has_def) {
                if (partial) break;
                error = "too few template arguments";
                return false;
            }
            // A default argument may name the parameters before it (class C = vector<T>, [temp.param] 14): they are
            // bound to the arguments read so far while it is read.
            TDecl head = td;
            head.params.resize(std::min(idx, out->size()));
            const std::vector<TArg> head_args(out->begin(), out->begin() + static_cast<std::ptrdiff_t>(head.params.size()));
            const auto bound = bind_params(head, head_args);
            const size_t saved = at;
            at = td.params[idx].def_at;
            TArg a;
            const bool ok = parse_one_arg(td.params[idx], &a);
            at = saved;
            unbind_params(bound);
            if (!ok) return false;
            out->push_back(std::move(a));
        }
        return true;
    }
    bool parse_one_arg(const TParam& tp, TArg* a) {
        if (tp.is_type) {
            bool imp = false;
            bool exp = false;
            if (!parse_type(&a->type, &imp, &exp)) return false;
            while (accept(TStar)) ++a->type.pointers;
            if (accept(TAmp)) {
                a->type.is_ref = true;
            } else if (accept(TAndAnd)) {
                a->type.is_ref = true;
                a->type.rref = true;
            }
            if (is(TLParen)) {
                // A function type as a template argument: R(A, B) or a function pointer R(*)(A, B) ([dcl.fct]).
                next();
                int stars = 0;
                if (is(TStar)) {
                    while (accept(TStar)) ++stars;
                    if (!expect(TRParen, "')'") || !expect(TLParen, "'('")) return false;
                }
                Declarator fd;
                if (!parse_param_list(&fd)) return false;
                FuncType ft;
                ft.ret = a->type;
                ft.params = fd.params;
                ft.vararg = fd.vararg;
                // A function pointer is its return type with one more '*' and the signature (as parse_declarator makes
                // it); a function type itself is void with the signature and no '*' (so a function returning a pointer
                // stays apart from a pointer to a function).
                Type fnt;
                if (stars > 0) {
                    fnt = a->type;
                    fnt.pointers += stars;
                } else {
                    fnt.base = 0;
                }
                fnt.func_id = static_cast<int>(func_types.size());
                func_types.push_back(ft);
                a->type = fnt;
            }
            return true;
        }
        if (pat_values != nullptr && is(TIdent) && pat_values->count(cur().text) > 0 && at + 1 < tokens.size() &&
            (tokens[at + 1].kind == TComma || tokens[at + 1].kind == TGt)) {
            a->is_value = true;
            a->marker = static_cast<int>(pat_values->at(cur().text));
            next();
            return true;
        }
        Node value;
        if (!parse_expr(11, &value)) return false;
        if (value.kind != Node::IntLit) {
            error = "a template argument must be a constant";
            return false;
        }
        a->is_value = true;
        a->value = static_cast<long long>(value.number);
        return true;
    }

    struct Binding {
        std::string name;
        bool had_typedef = false;
        Type old_typedef{};
        bool had_enum = false;
        uint64_t old_enum = 0;
        bool had_pack = false;
        std::vector<Type> old_pack;
    };
    // How many template parameter lists are bound now (Round 45): above 0 while a template's instance is read, where an
    // unqualified call names a dependent function found where the template is instantiated ([temp.dep.candidate]).
    int bound_params_ = 0;
    std::vector<Binding> bind_params(const TDecl& td, const std::vector<TArg>& args) {
        ++bound_params_;
        std::vector<Binding> saved;
        for (size_t i = 0; i < td.params.size() && i < args.size(); ++i) {
            Binding b;
            b.name = td.params[i].name;
            auto t = typedefs.find(b.name);
            if (t != typedefs.end()) {
                b.had_typedef = true;
                b.old_typedef = t->second;
            }
            auto e = enum_values.find(b.name);
            if (e != enum_values.end()) {
                b.had_enum = true;
                b.old_enum = e->second;
            }
            auto pk = type_packs.find(b.name);
            if (pk != type_packs.end()) {
                b.had_pack = true;
                b.old_pack = pk->second;
            }
            if (args[i].is_pack) {
                type_packs[b.name] = args[i].pack;
                typedefs[b.name] = Type{};
                enum_values.erase(b.name);
            } else if (args[i].is_value) {
                enum_values[b.name] = static_cast<uint64_t>(args[i].value);
                typedefs.erase(b.name);
                type_packs.erase(b.name);
            } else {
                type_packs.erase(b.name);
                typedefs[b.name] = args[i].type;
                enum_values.erase(b.name);
            }
            saved.push_back(std::move(b));
        }
        return saved;
    }
    void unbind_params(const std::vector<Binding>& saved) {
        if (bound_params_ > 0) --bound_params_;
        for (size_t i = saved.size(); i-- > 0;) {
            const Binding& b = saved[i];
            typedefs.erase(b.name);
            enum_values.erase(b.name);
            if (b.had_typedef) typedefs[b.name] = b.old_typedef;
            if (b.had_enum) enum_values[b.name] = b.old_enum;
            type_packs.erase(b.name);
            if (b.had_pack) type_packs[b.name] = b.old_pack;
        }
    }

    // Deduction by matching a pattern (a parameter type or a specialization's argument) against an
    // actual type or argument; ISO/IEC 14882 [temp.deduct.type]. A template parameter is a marker
    // (base 100 + index); Node<T> is a pattern naming the template. got[i] says parameter i is bound.
    bool match_arg(const TArg& pat, const TArg& act, std::vector<TArg>* args, std::vector<bool>* got) const {
        if (pat.is_pack || act.is_pack) {
            // Box<T, Rest...> against the arguments of a pack: the leading patterns match one type
            // each and Rest takes the others ([temp.class.spec.match], [temp.deduct.type]).
            if (!pat.is_pack || !act.is_pack) return false;
            if (pat.rest < 0 ? act.pack.size() != pat.pack.size() : act.pack.size() < pat.pack.size()) return false;
            for (size_t i = 0; i < pat.pack.size(); ++i)
                if (!match_type(pat.pack[i], act.pack[i], args, got)) return false;
            if (pat.rest >= 0) {
                const size_t idx = static_cast<size_t>(pat.rest);
                if (idx >= args->size()) return false;
                TArg rest;
                rest.is_pack = true;
                rest.pack.assign(act.pack.begin() + static_cast<std::ptrdiff_t>(pat.pack.size()), act.pack.end());
                if ((*got)[idx]) return arg_key((*args)[idx]) == arg_key(rest);
                (*args)[idx] = std::move(rest);
                (*got)[idx] = true;
            }
            return true;
        }
        if (pat.is_value != act.is_value) return false;
        if (pat.is_value) {
            if (pat.marker < 0) return pat.value == act.value;
            const size_t idx = static_cast<size_t>(pat.marker);
            if (idx >= args->size()) return false;
            if ((*got)[idx]) return (*args)[idx].is_value && (*args)[idx].value == act.value;
            (*args)[idx] = act;
            (*got)[idx] = true;
            return true;
        }
        if (pat.type.tpat < 0 && pat.type.base >= 100 && pat.type.pointers == 0 && !pat.type.is_array()) {
            // A specialization pattern T, T& or T&& against a template argument: T& takes only an lvalue reference
            // and T&& only an rvalue reference, and T itself is the argument without that reference
            // ([temp.class.spec.match], [temp.deduct.type] 8). Before, T& matched int as well (is_reference<int>
            // was true).
            if (pat.type.is_ref && (!act.type.is_ref || pat.type.rref != act.type.rref)) return false;
            Type bound = act.type;
            if (pat.type.is_ref) {
                bound.is_ref = false;
                bound.rref = false;
            }
            const size_t idx = static_cast<size_t>(pat.type.base - 100);
            if (idx >= args->size()) return false;
            if ((*got)[idx]) return !(*args)[idx].is_value && arg_key((*args)[idx]) == cxx_type(bound, &structs);
            (*args)[idx].is_value = false;
            (*args)[idx].type = bound;
            (*got)[idx] = true;
            return true;
        }
        return match_type(pat.type, act.type, args, got);
    }
    bool match_type(const Type& pat, const Type& act, std::vector<TArg>* args, std::vector<bool>* got) const {
        if (pat.tpat == -2) return true;
        if (pat.memptr >= 0 && pat.pointers == 0) {
            // I Owner::*m from &C::x: Owner is C and I the member's type ([temp.deduct.type] 8; Round 30).
            if (act.memptr < 0 || act.pointers != 0) return false;
            const std::pair<Type, Type> pm = memptr_types()[static_cast<size_t>(pat.memptr)];
            const std::pair<Type, Type> am = memptr_types()[static_cast<size_t>(act.memptr)];
            Type member = am.second;
            member.is_const = false;
            member.pconst = false;
            return match_type(pm.first, am.first, args, got) && match_type(pm.second, member, args, got);
        }
        if (pat.tpat >= 0) {
            if (act.base != 3 || act.struct_id < 0 || act.pointers != pat.pointers) return false;
            const StructDef& sd = structs[static_cast<size_t>(act.struct_id)];
            const TPat& tp = tpats[static_cast<size_t>(pat.tpat)];
            if (sd.tmpl != tp.name || sd.targs.size() != tp.args.size()) return false;
            for (size_t i = 0; i < tp.args.size(); ++i)
                if (!match_arg(tp.args[i], sd.targs[i], args, got)) return false;
            return true;
        }
        if (pat.base >= 100) {
            const size_t idx = static_cast<size_t>(pat.base - 100);
            if (idx >= args->size() || act.pointers < pat.pointers) return false;
            Type bound = act;
            bound.pointers -= pat.pointers;
            bound.is_ref = false;
            if (bound.is_array()) return false;
            if ((*got)[idx])
                return match_loose || (!(*args)[idx].is_value && arg_key((*args)[idx]) == cxx_type(bound, &structs));
            (*args)[idx].is_value = false;
            (*args)[idx].type = bound;
            (*got)[idx] = true;
            return true;
        }
        if (!(pat.base == act.base && pat.pointers == act.pointers && (pat.base != 3 || pat.struct_id == act.struct_id)))
            return false;
        // A specialization's own type matches only the same type ([temp.class.spec.match] 2, [temp.type] 1): unsigned
        // int is not int, unsigned char not char, long long not int (Round 34: numeric_limits<unsigned>::max() was
        // numeric_limits<int>'s 2147483647, silent wrong values). Deduction from a call keeps the loose rule.
        if (match_loose) return true;
        // long is not int and signed char not char either (Round 35).
        return pat.is_unsigned == act.is_unsigned && pat.wide == act.wide && pat.is_bool == act.is_bool &&
               pat.enum_id == act.enum_id && pat.long_word == act.long_word && pat.signed_char == act.signed_char;
    }

    // Box<int>: the class instance, made the first time it is named.
    // template <typename T> int Box<T>::count = 10; gives the instance's static data member its
    // initial value; the parameter names of the definition are bound to the instance's arguments.
    bool apply_ool_statics(const std::string& name, int id) {
        auto defs = ool_statics.find(name);
        if (defs == ool_statics.end()) return true;
        for (const OolStatic& os : defs->second) {
            auto it = structs[static_cast<size_t>(id)].statics.find(os.member);
            if (os.spec_key != inst_spec_key) continue;
            if (it == structs[static_cast<size_t>(id)].statics.end() || it->second.has_const) continue;
            // `template <class T> X C<T>::m;` defines the member of every instance ([temp.static] 1); an instance's member
            // may be made in many files, so it is one object in the program (a COMDAT, as an inline variable; Round 42).
            const bool one_file = class_in_one_file(structs[static_cast<size_t>(id)]);
            for (Global& g : globals)
                if (g.name == it->second.symbol) {
                    g.external = false;
                    if (!one_file) g.comdat = true;
                }
            if (os.init_at == 0) continue;
            const auto bound = bind_params(os.td, inst_bind_args());
            const size_t saved_at = at;
            at = os.init_at;
            Node init;
            const bool ok = parse_init(&init);
            at = saved_at;
            unbind_params(bound);
            if (!ok) return false;
            for (Global& g : globals)
                if (g.name == it->second.symbol) {
                    g.bss = false;
                    g.init_bytes.clear();
                    if (!flatten_init(g.type, init, &g.init_bytes, 0)) return false;
                }
        }
        return true;
    }

    // Whether every type in the void_t argument lists of a specialization can be formed with its deduced arguments: a
    // type that cannot (a member that does not exist, a decltype of a call that does not compile) is a deduction failure
    // and the specialization is set aside ([temp.deduct] 8). Own simplification: any error while forming the type counts
    // as such a failure, also one inside a class template instance made on the way (the standard calls that ill-formed).
    bool void_t_checks_hold(const ClassSpec& spec, const std::vector<TArg>& deduced) {
        const auto bound = bind_params(spec.td, deduced);
        const size_t saved_at = at;
        const std::string saved_error = error;
        const std::vector<Node> keep_pre = stmt_pre;
        const std::vector<Temp> keep_temps = stmt_temps;
        bool ok = true;
        for (const auto& range : spec.checks) {
            at = range.first;
            while (ok && at < range.second) {
                Type t;
                bool imp = false;
                bool exp = false;
                if (!parse_type(&t, &imp, &exp)) {
                    ok = false;
                    break;
                }
                while (accept(TStar) || accept(TConst)) {
                }
                if (!accept(TAmp)) accept(TAndAnd);
                if (at < range.second && !accept(TComma)) ok = false;
            }
            if (!ok) break;
        }
        stmt_pre = keep_pre;
        stmt_temps = keep_temps;
        error = saved_error;
        at = saved_at;
        unbind_params(bound);
        return ok;
    }

    bool instantiate_class(const std::string& name, const std::vector<TArg>& args_in, Type* out) {
        if (args_in.size() == 1 && !args_in[0].is_value && !args_in[0].is_pack && args_in[0].type.func_id >= 0 &&
            args_in[0].type.pointers == 0 && args_in[0].type.base == 0 && class_templates.count(name + "__fn") > 0) {
            // function<R(A...)>: a class template given a function type, with a companion template name__fn<R, A...>.
            // Own stand-in for the partial specialization `template <class R, class... A> class function<R(A...)>`
            // ([temp.class.spec]); okay-ms does not match patterns made of function types.
            const FuncType ft = func_types[static_cast<size_t>(args_in[0].type.func_id)];
            std::vector<TArg> split(2);
            split[0].type = ft.ret;
            split[1].is_pack = true;
            split[1].pack = ft.params;
            return instantiate_class(name + "__fn", split, out);
        }
        const TDecl* tdp = &class_templates[name];
        std::vector<TArg> args = args_in;
        // A specialization that matches the arguments replaces the primary template: the one with
        // the fewest parameters is the most specialized here.
        bool primary = true;
        std::string spec_key_now;
        std::vector<TArg> spec_args_now;
        {
            const ClassSpec* best = nullptr;
            std::vector<TArg> best_args;
            auto specs = class_specs.find(name);
            if (specs != class_specs.end())
                for (const ClassSpec& spec : specs->second) {
                    if (spec.pattern.size() != args.size()) continue;
                    std::vector<TArg> deduced(spec.td.params.size());
                    std::vector<bool> got(spec.td.params.size(), false);
                    bool fits = true;
                    for (size_t i = 0; i < args.size() && fits; ++i)
                        fits = match_arg(spec.pattern[i], args[i], &deduced, &got);
                    for (size_t i = 0; i < got.size() && fits; ++i) fits = got[i];
                    if (fits && !spec.checks.empty()) fits = void_t_checks_hold(spec, deduced);
                    if (!fits) continue;
                    if (best == nullptr || spec.td.params.size() < best->td.params.size()) {
                        best = &spec;
                        best_args = deduced;
                    }
                }
            if (best != nullptr) {
                tdp = &best->td;
                primary = false;
                spec_args_now = best_args;
                spec_key_now = best->key;
            }
        }
        const TDecl& td = *tdp;
        const std::vector<TArg> bind_args = primary ? args : spec_args_now;
        std::string key = name + "<";
        std::string sym = "?$" + name + "@";
        for (size_t i = 0; i < args.size(); ++i) {
            if (i) key += ",";
            key += arg_key(args[i]);
            sym += arg_code(args[i]);
        }
        key += ">";
        int id = find_struct(key);
        if (id < 0) {
            const size_t saved_at = at;
            const std::string saved_base = inst_base_name;
            const std::vector<TArg> saved_inst_args = inst_args;
            const bool saved_primary = inst_primary;
            const std::string saved_spec_key = inst_spec_key;
            const std::vector<TArg> saved_spec_args = inst_spec_args;
            const auto saved = bind_params(td, bind_args);
            inst_base_name = name;
            inst_args = args;
            inst_primary = primary;
            inst_spec_key = spec_key_now;
            inst_spec_args = bind_args;
            const TDecl saved_inst_td = inst_td;
            inst_td = td;
            pending_sym = sym;
            Type self;
            self.base = 3;
            self.struct_id = static_cast<int>(structs.size());
            auto old = typedefs.find(name);
            const bool had = old != typedefs.end();
            const Type old_type = had ? old->second : Type{};
            typedefs[name] = self;  // the class names itself inside its body
            at = td.start;
            bool ok = true;
            const bool as_class = is(TStruct) && cur().text == "class";
            next();
            if (is(TIdent)) next();
            if (is(TLt)) {  // the argument list of a specialization
                int angle = 0;
                while (!is(TEnd)) {
                    if (is(TLt)) ++angle;
                    else if (is(TGt) && --angle == 0) {
                        next();
                        break;
                    }
                    next();
                }
            }
            std::vector<int> base_ids;
            std::vector<bool> base_virt;
            if (accept(TColon)) {
                while (ok) {
                    bool virt = false;
                    while (is(TIdent) && (cur().text == "public" || cur().text == "private" ||
                                          cur().text == "protected" || cur().text == "virtual")) {
                        // Round 40: a template's `virtual` base was read as a plain one before.
                        if (cur().text == "virtual") virt = true;
                        next();
                    }
                    Type bt;
                    bool imp = false;
                    bool exp = false;
                    if (!parse_type(&bt, &imp, &exp) || bt.base != 3) {
                        if (error.empty()) error = "expected a base class";
                        ok = false;
                    } else {
                        base_ids.push_back(bt.struct_id);
                        base_virt.push_back(virt);
                    }
                    if (!accept(TComma)) break;
                }
            }
            if (ok && !is(TLBrace)) {
                error = "expected a class template body";
                ok = false;
            }
            // The base class may itself be an instance made just now (A<T> : B<T>), which used and cleared pending_sym.
            pending_sym = sym;
            if (ok) ok = parse_struct_body(false, key, &id, as_class, base_ids, base_virt);
            if (ok) ok = apply_ool_statics(name, id);
            if (had) typedefs[name] = old_type;
            else typedefs.erase(name);
            inst_args = saved_inst_args;
            inst_primary = saved_primary;
            inst_spec_key = saved_spec_key;
            inst_spec_args = saved_spec_args;
            inst_td = saved_inst_td;
            inst_base_name = saved_base;
            unbind_params(saved);
            at = saved_at;
            pending_sym.clear();
            if (!ok) return false;
        }
        out->base = 3;
        out->struct_id = id;
        return true;
    }

    // template <typename T, int N = 3> ... : remember the declaration as a token range.
    // The parameters of template <...>, from after '<' up to (not including) '>'.
    bool parse_tparams(TDecl* tdp) {
        TDecl& td = *tdp;
        while (!is(TGt) && !is(TEnd)) {
            TParam tp;
            if (is(TStruct) && cur().text == "class") {
                next();
            } else if (is(TIdent) && cur().text == "typename") {
                next();
            } else {
                tp.is_type = false;
                // The parameter's type (int, unsigned, size_t, std::size_t, bool ...) is skipped; its name is the last
                // identifier before ',', '=' or '>'.
                size_t k = at;
                size_t last_ident = 0;
                bool seen_ident = false;
                while (k < tokens.size() && tokens[k].kind != TComma && tokens[k].kind != TGt && tokens[k].kind != TAssign &&
                       tokens[k].kind != TEnd) {
                    if (tokens[k].kind == TIdent) {
                        last_ident = k;
                        seen_ident = true;
                    }
                    ++k;
                }
                if (seen_ident && tokens[last_ident].text != "typename") {
                    while (at < last_ident) next();
                } else {
                    while (!is(TIdent) && !is(TComma) && !is(TGt) && !is(TEnd)) next();
                }
            }
            if (tp.is_type && accept(TEllipsis)) tp.is_pack = true;
            if (tp.is_type && (is(TAssign) || is(TComma) || is(TGt))) {
                // template <class T, class = enable_if_t<...>>: a parameter without a name ([temp.param]).
                tp.name = "__tparam" + std::to_string(td.params.size());
            } else if (!is(TIdent)) {
                error = "expected a template parameter name";
                return false;
            } else {
                tp.name = cur().text;
                next();
            }
            if (accept(TAssign)) {
                tp.has_def = true;
                tp.def_at = at;
                int depth = 0;
                while (!is(TEnd)) {
                    if (is(TLt)) ++depth;
                    else if (is(TGt)) {
                        if (depth == 0) break;
                        --depth;
                    } else if (is(TComma) && depth == 0) break;
                    next();
                }
            }
            td.params.push_back(tp);
            if (!accept(TComma)) break;
        }
        return true;
    }

    // 'headless': a member of an explicitly specialized class defined outside it, which is written
    // without the template<> prefix (int Box<char>::get() const { ... }, [temp.expl.spec]).
    // The token after a template's declaration, which starts at k: after its first top-level body (and the ';' after a
    // class body when class_semi), or after its ';'. Braces inside a top-level parenthesis (a default argument
    // `const V3& grow = V3{}`, Round 30) do not start the body.
    size_t template_decl_end(size_t k, bool class_semi) const {
        int depth = 0;
        int parens = 0;
        bool body = false;
        while (k < tokens.size() && tokens[k].kind != TEnd) {
            const Tok kk = tokens[k].kind;
            if (depth == 0 && kk == TLParen) {
                ++parens;
            } else if (depth == 0 && kk == TRParen) {
                if (parens > 0) --parens;
            } else if (parens > 0) {
                // inside the parameter list (or another top-level parenthesis)
            } else if (kk == TLBrace) {
                ++depth;
                body = true;
            } else if (kk == TRBrace) {
                if (--depth == 0) {
                    ++k;
                    if (class_semi && k < tokens.size() && tokens[k].kind == TSemi) ++k;
                    break;
                }
            } else if (kk == TSemi && depth == 0 && !body) {
                ++k;
                break;
            }
            ++k;
        }
        return k;
    }
    bool parse_template_decl(bool headless = false) {
        TDecl td;
        td.ns = current_ns;
        if (!headless) {
            next();  // template
            if (!expect(TLt, "'<'")) return false;
        }
        if (!headless && !parse_tparams(&td)) return false;
        if (!headless && !expect(TGt, "'>'")) return false;
        // template <typename T> template <typename U> ... B<T>::f(...): the class's parameters, then
        // the member template's own ([temp.mem]).
        TDecl outer;
        bool has_outer = false;
        if (!headless && is(TIdent) && cur().text == "template" && at + 1 < tokens.size() && tokens[at + 1].kind == TLt) {
            next();
            next();
            outer = td;
            td = TDecl();
            if (!parse_tparams(&td)) return false;
            if (!expect(TGt, "'>'")) return false;
            has_outer = true;
        }
        // template <typename T> static T f(...) at namespace scope: an instance has an internal symbol here anyway, so
        // the `static` is dropped (in a class it means a static member function and stays).
        if (struct_nest == 0 && is(TStatic)) next();
        td.start = at;
        // The declaration ends after its first top-level body or semicolon.
        td.end = template_decl_end(at, tokens[td.start].kind == TStruct);
        // template <class T> struct tm *f(...): a function template whose result type is written with `struct`
        // ([dcl.type.elab]), not a class template: '*', '&' or a name and '(' follow the class name (Round 29).
        const bool elaborated_fn =
            tokens[td.start].kind == TStruct && td.start + 3 < tokens.size() && tokens[td.start + 1].kind == TIdent &&
            (tokens[td.start + 2].kind == TStar || tokens[td.start + 2].kind == TAmp ||
             (tokens[td.start + 2].kind == TIdent && tokens[td.start + 3].kind == TLParen));
        if (tokens[td.start].kind == TStruct && !elaborated_fn) {
            if (td.start + 1 >= tokens.size() || tokens[td.start + 1].kind != TIdent) {
                error = "expected a class template name";
                return false;
            }
            const std::string cname = tokens[td.start + 1].text;
            if (td.start + 2 < tokens.size() && tokens[td.start + 2].kind == TLt) {
                // template <> struct Box<char> { ... } or template <typename T> struct Box<T *> { ... }
                auto primary = class_templates.find(cname);
                if (primary == class_templates.end()) {
                    error = "specialization of " + cname + ", which is not a class template";
                    return false;
                }
                ClassSpec spec;
                spec.td = td;
                spec.key = pattern_key(td.start + 2, td);
                std::map<std::string, size_t> values;
                for (size_t i = 0; i < td.params.size(); ++i)
                    if (!td.params[i].is_type) values[td.params[i].name] = i;
                const auto bound = bind_params(td, make_markers(td));
                const size_t was_at = at;
                at = td.start + 2;
                pat_values = &values;
                pat_rest_ok = true;
                pat_checks.clear();
                const bool ok = parse_template_args(primary->second, &spec.pattern, false);
                spec.checks = pat_checks;
                pat_checks.clear();
                pat_rest_ok = false;
                pat_values = nullptr;
                at = was_at;
                unbind_params(bound);
                if (!ok) return false;
                class_specs[cname].push_back(std::move(spec));
                at = td.end;
                return true;
            }
            class_templates[cname] = td;
            at = td.end;
            return true;
        }
        if (struct_nest == 0 && !td.params.empty()) {
            // template <class T> constexpr bool name = e; a variable template ([temp.pre] 1): a name, then '=' at the
            // top level before any '(' or '{'. Kept as the token range of its initializer; a use name<args> reads that
            // expression again with the parameters bound (parse_var_template_use).
            int nest = 0;
            for (size_t k = td.start; k < td.end; ++k) {
                const Tok kk = tokens[k].kind;
                if (kk == TLParen || kk == TLBrace) break;
                if (kk == TLt) ++nest;
                else if (kk == TGt) --nest;
                else if (kk == TAssign && nest == 0) {
                    if (k > td.start && tokens[k - 1].kind == TIdent &&
                        !(k > td.start + 1 && tokens[k - 2].kind == TColonColon)) {  // not X<T>::member = v
                        VarTmpl vt;
                        vt.td = td;
                        vt.init_at = k + 1;
                        var_templates[tokens[k - 1].text] = vt;
                        at = td.end;
                        return true;
                    }
                    break;
                }
            }
        }
        // A function template: its name is the identifier before the first '('. The parameter
        // types are read once with each type parameter standing for itself (base 100 + index), so
        // a call can deduce them.
        {
            // template <typename T> int Box<T>::count = 10; a static data member of a class template.
            size_t cc = td.start;
            while (cc < td.end && tokens[cc].kind != TColonColon && tokens[cc].kind != TLParen &&
                   tokens[cc].kind != TLBrace)
                ++cc;
            if (cc < td.end && tokens[cc].kind != TColonColon) cc = td.end;
            if (cc > td.start + 2 && cc + 2 < td.end && tokens[cc - 1].kind == TGt && tokens[cc + 1].kind == TIdent &&
                (tokens[cc + 2].kind == TAssign || tokens[cc + 2].kind == TSemi)) {
                size_t lt = cc - 1;
                int angle = 0;
                while (lt > td.start) {
                    if (tokens[lt].kind == TGt) ++angle;
                    else if (tokens[lt].kind == TLt && --angle == 0) break;
                    --lt;
                }
                if (tokens[lt].kind == TLt && lt > td.start && tokens[lt - 1].kind == TIdent &&
                    class_templates.count(tokens[lt - 1].text) > 0) {
                    OolStatic os;
                    os.td = td;
                    os.member = tokens[cc + 1].text;
                    {
                        bool plain = (cc - 1 - lt - 1) == td.params.size() * 2 - (td.params.empty() ? 0 : 1);
                        for (size_t i = 0; plain && i < td.params.size(); ++i)
                            plain = tokens[lt + 1 + i * 2].kind == TIdent &&
                                    tokens[lt + 1 + i * 2].text == td.params[i].name;
                        if (!plain) os.spec_key = pattern_key(lt, td);
                    }
                    if (tokens[cc + 2].kind == TAssign) os.init_at = cc + 3;
                    ool_statics[tokens[lt - 1].text].push_back(std::move(os));
                    at = td.end;
                    return true;
                }
            }
        }
        size_t paren = first_decl_paren(td.start, td.end);
        if (paren == td.start || paren >= td.end) {
            error = "expected a function template";
            return false;
        }
        // template <typename U> R S::name(...) { ... }: the definition of a member function template
        // declared in a class (a class template when the class's own parameters came first).
        if (paren >= td.start + 3 && tokens[paren - 1].kind == TIdent && tokens[paren - 2].kind == TColonColon) {
            std::string owner;
            if (has_outer && tokens[paren - 3].kind == TGt) {
                size_t lt = paren - 3;
                int angle = 0;
                while (lt > td.start) {
                    if (tokens[lt].kind == TGt) ++angle;
                    else if (tokens[lt].kind == TLt && --angle == 0) break;
                    --lt;
                }
                if (tokens[lt].kind == TLt && lt > td.start && tokens[lt - 1].kind == TIdent) owner = tokens[lt - 1].text;
            } else if (!has_outer && tokens[paren - 3].kind == TIdent && class_templates.count(tokens[paren - 3].text) == 0) {
                owner = tokens[paren - 3].text;
            }
            if (!owner.empty()) {
                OolMemberTmpl om;
                om.outer = outer;
                om.td = td;
                ool_member_tmpls[std::make_pair(owner, tokens[paren - 1].text)] = std::move(om);
                at = td.end;
                return true;
            }
        }
        // template <typename T> R Box<T>::member(...) { ... }: a member of a class template.
        {
            size_t m = paren - 1;
            bool dtor = false;
            if (tokens[m].kind == TIdent) {
                size_t q = m;
                if (q >= 1 && tokens[q - 1].kind == TTilde) {
                    dtor = true;
                    --q;
                }
                if (q >= 3 && tokens[q - 1].kind == TColonColon && tokens[q - 2].kind == TGt) {
                    size_t gt = q - 2;
                    size_t lt = gt;
                    int angle = 0;
                    while (lt > td.start) {
                        if (tokens[lt].kind == TGt) ++angle;
                        else if (tokens[lt].kind == TLt && --angle == 0) break;
                        --lt;
                    }
                    if (tokens[lt].kind == TLt && lt > td.start && tokens[lt - 1].kind == TIdent &&
                        class_templates.count(tokens[lt - 1].text) > 0) {
                        const std::string cname = tokens[lt - 1].text;
                        // The argument list must be the definition's own parameters, in order.
                        bool plain = (gt - lt - 1) == td.params.size() * 2 - (td.params.empty() ? 0 : 1);
                        for (size_t i = 0; plain && i < td.params.size(); ++i)
                            plain = tokens[lt + 1 + i * 2].kind == TIdent &&
                                    tokens[lt + 1 + i * 2].text == td.params[i].name;
                        OolDef ool;
                        ool.td = td;
                        if (!plain) ool.spec_key = pattern_key(lt, td);  // int Box<char>::get()
                        if (!plain && td.params.empty()) {
                            bool is_spec = false;
                            for (const ClassSpec& cs : class_specs[cname])
                                if (cs.key == ool.spec_key) is_spec = true;
                            if (!is_spec) {
                                const size_t was_at = at;
                                at = lt;
                                const bool args_ok = parse_template_args(class_templates[cname], &ool.eargs, false);
                                at = was_at;
                                if (!args_ok) return false;
                                ool.explicit_inst = true;
                            }
                        }
                        ool.member = dtor ? "<dtor>" : tokens[m].text == cname ? "<ctor>" : tokens[m].text;
                        ool.paren = paren;
                        ool_defs[cname].push_back(std::move(ool));
                        at = td.end;
                        return true;
                    }
                }
            }
        }
        if (tokens[paren - 1].kind != TIdent && tokens[paren - 1].kind != TGt) {
            error = "expected a function template";
            return false;
        }
        // template <> int twice<int>(int x) { ... } or template <> int twice(int x): an explicit
        // specialization, used instead of the instance the template would make.
        if (td.params.empty()) {
            std::string fname;
            std::vector<TArg> given_args;
            size_t erased = 0;
            if (tokens[paren - 1].kind == TGt) {
                size_t lt = paren - 1;
                int angle = 0;
                while (lt > td.start) {
                    if (tokens[lt].kind == TGt) ++angle;
                    else if (tokens[lt].kind == TLt && --angle == 0) break;
                    --lt;
                }
                if (tokens[lt].kind != TLt || lt == td.start || tokens[lt - 1].kind != TIdent) {
                    error = "expected a function template";
                    return false;
                }
                fname = tokens[lt - 1].text;
                if (func_templates.count(fname) == 0) {
                    error = "specialization of " + fname + ", which is not a function template";
                    return false;
                }
                at = lt;
                if (!parse_template_args(func_templates[fname], &given_args, true)) return false;
                erased = paren - lt;
                tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(lt),
                             tokens.begin() + static_cast<std::ptrdiff_t>(paren));
                paren = lt;
            } else {
                fname = tokens[paren - 1].text;
                if (func_templates.count(fname) == 0) {
                    error = "specialization of " + fname + ", which is not a function template";
                    return false;
                }
            }
            td.end -= erased;
            const TDecl& primary = func_templates[fname];
            std::vector<TArg> deduced(primary.params.size());
            std::vector<bool> got(primary.params.size(), false);
            for (size_t i = 0; i < given_args.size() && i < deduced.size(); ++i) {
                deduced[i] = given_args[i];
                got[i] = true;
            }
            at = paren + 1;
            Declarator pd;
            if (!parse_param_list(&pd)) return false;
            for (size_t i = 0; i < primary.proto.size() && i < pd.params.size(); ++i) {
                Type actual = pd.params[i];
                actual.is_ref = false;
                if (!match_type(primary.proto[i], actual, &deduced, &got)) {
                    error = "specialization does not match the template " + fname;
                    return false;
                }
            }
            std::string key = fname + "<";
            for (size_t i = 0; i < deduced.size(); ++i) {
                if (!got[i]) {
                    error = "cannot deduce template argument " + primary.params[i].name;
                    return false;
                }
                if (i) key += ",";
                key += arg_key(deduced[i]);
            }
            key += ">";
            func_specs[key] = td.start;
            at = td.end;
            return true;
        }
        if (tokens[paren - 1].kind != TIdent) {
            error = "expected a function template";
            return false;
        }
        const std::string fname = tokens[paren - 1].text;
        std::vector<Binding> saved;
        std::map<std::string, size_t> values;
        for (size_t i = 0; i < td.params.size(); ++i)
            if (!td.params[i].is_type) values[td.params[i].name] = i;
        saved = bind_params(td, make_markers(td));
        const size_t resume = td.end;
        const size_t was_at = at;
        at = paren + 1;
        Declarator pd;
        pat_values = &values;
        pat_rest_ok = true;  // a parameter of type Box<T...> deduces the pack T ([temp.deduct.type] 9)
        const bool ok = parse_param_list(&pd);
        pat_rest_ok = false;
        pat_values = nullptr;
        td.proto = pd.params;
        td.required = static_cast<int>(required_args(pd.param_defaults, pd.params.size()));
        at = was_at;
        unbind_params(saved);
        if (!ok) return false;
        if (func_templates.count(fname) > 0) func_template_extra[fname].push_back(std::move(td));  // an overload
        else func_templates[fname] = td;
        at = resume;
        return true;
    }

    // In a class body, at 'template': a member function template. Its declaration is kept as a token
    // range together with the class's own template arguments at this point ([temp.mem]).
    // The '(' that opens a declared function's parameters: the first one that is not part of a decltype(...) in the
    // return type (decltype(auto) f(...)).
    size_t first_decl_paren(size_t from, size_t end) const {
        size_t k = from;
        int angle = 0;  // inside template arguments: std::function<void(A, B)> as the result (Round 33, AssetManager.hpp)
        while (k < end && (tokens[k].kind != TLParen || angle > 0)) {
            if (tokens[k].kind == TLt) ++angle;
            else if (tokens[k].kind == TGt && angle > 0) --angle;
            else if (tokens[k].kind == TLParen && angle > 0) {  // a function type inside the arguments: skip it whole
                int depth = 0;
                for (; k < end; ++k) {
                    if (tokens[k].kind == TLParen) ++depth;
                    else if (tokens[k].kind == TRParen && --depth == 0) break;
                }
            }
            if (tokens[k].kind == TIdent && tokens[k].text == "decltype" && k + 1 < end && tokens[k + 1].kind == TLParen) {
                int depth = 0;
                for (++k; k < end; ++k) {
                    if (tokens[k].kind == TLParen) ++depth;
                    else if (tokens[k].kind == TRParen && --depth == 0) break;
                }
            }
            ++k;
        }
        return k;
    }

    bool parse_member_template(int self) {
        next();  // template
        if (!expect(TLt, "'<'")) return false;
        MemberTmpl mt;
        if (!parse_tparams(&mt.td)) return false;
        if (!expect(TGt, "'>'")) return false;
        mt.td.start = at;
        if ((is(TStruct) || is(TUnion)) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent &&
            (tokens[at + 2].kind == TLBrace || tokens[at + 2].kind == TColon || tokens[at + 2].kind == TSemi)) {
            // A member class template (`template <class U> struct rebind { using other = A<U>; };`, FbxReader.hpp's
            // UninitAllocator; [temp.mem]). Own limit (Round 32): it is stepped over and not made; a use of it is an
            // error (an unknown name), never a wrong type.
            at = template_decl_end(at, true);
            return true;
        }
        mt.td.end = template_decl_end(at, false);
        size_t paren = first_decl_paren(mt.td.start, mt.td.end);
        if (paren == mt.td.start || paren >= mt.td.end || tokens[paren - 1].kind != TIdent) {
            error = "expected a member function template";
            return false;
        }
        const std::string mname = tokens[paren - 1].text;
        mt.is_static = tokens[mt.td.start].kind == TStatic;
        mt.bodyless = tokens[mt.td.end - 1].kind == TSemi;
        mt.owner = inst_base_name.empty() ? structs[static_cast<size_t>(self)].name : inst_base_name;
        if (!inst_base_name.empty()) {
            mt.ctx = inst_td;
            mt.ctx_args = inst_bind_args();
        }
        std::map<std::string, size_t> values;
        for (size_t i = 0; i < mt.td.params.size(); ++i)
            if (!mt.td.params[i].is_type) values[mt.td.params[i].name] = i;
        const auto saved = bind_params(mt.td, make_markers(mt.td));
        const size_t was_at = at;
        at = paren + 1;
        Declarator pd;
        pat_values = &values;
        pat_rest_ok = true;
        const bool ok = parse_param_list(&pd);
        pat_rest_ok = false;
        pat_values = nullptr;
        mt.td.proto = pd.params;
        at = was_at;
        unbind_params(saved);
        if (!ok) return false;
        at = mt.td.end;
        member_tmpl_all[std::make_pair(self, mname)].push_back(mt);
        member_tmpls[std::make_pair(self, mname)] = std::move(mt);
        return true;
    }

    // The member function template name of class sid or of a base of it.
    const MemberTmpl* find_member_tmpl(int sid, const std::string& name, int* owner) const {
        while (sid >= 0) {
            auto it = member_tmpls.find(std::make_pair(sid, name));
            if (it != member_tmpls.end()) {
                *owner = sid;
                return &it->second;
            }
            sid = structs[static_cast<size_t>(sid)].base;
        }
        return nullptr;
    }

    const Method* find_ctor_instance(int sid, const std::string& tsym) const {
        for (const Method& m : structs[static_cast<size_t>(sid)].methods)
            if (m.name == "<ctor>" && m.tsym == tsym) return &m;
        return nullptr;
    }

    // A constructor template (template <typename T> S(T x) { ... }, [temp.mem]) is instantiated
    // when a constructor call has its number of arguments, is not a copy of the class, and no
    // ordinary constructor takes that many arguments. Returns the instance's tsym, or empty.
    bool ensure_ctor_template(int sid, const std::vector<Node>& args, std::string* tsym_out) {
        tsym_out->clear();
        int owner = -1;
        const StructDef& def = structs[static_cast<size_t>(sid)];
        // The constructor templates of the class that take this many arguments, in the order declared.
        std::vector<MemberTmpl> cands;
        for (auto it = member_tmpl_all.begin(); it != member_tmpl_all.end(); ++it) {
            if (it->first.first != sid) continue;
            for (const MemberTmpl& c : it->second)
                if (it->first.second == c.owner && c.td.proto.size() == args.size()) cands.push_back(c);
        }
        (void)owner;
        if (cands.empty()) return true;
        if (args.size() == 1) {
            Type at;
            if (static_type(args[0], &at) && at.base == 3 && at.pointers == 0 && !at.is_array()) {
                for (int walk = at.struct_id; walk >= 0; walk = structs[static_cast<size_t>(walk)].base)
                    if (walk == sid) return true;  // a copy
            }
        }
        // A constructor that is not a template and takes the arguments without a user-defined conversion is the
        // better match ([over.match.best]: a non-template wins a tie); otherwise the template is tried.
        for (const Method& m : def.methods) {
            // A constructor whose last parameters have defaults counts too (string(const string&, size_t pos,
            // size_t n = npos) for std::string(s, 5); Round 29).
            if (m.name != "<ctor>" || !m.tsym.empty() || m.params.size() < args.size() ||
                required_args(m.defaults, m.params.size()) > args.size())
                continue;
            const int score = call_score(m.params, args);
            if (score >= 0 && score < 4) return true;
        }
        // The first template whose arguments can be deduced from the call ([temp.deduct.call]; own simplification: no
        // partial ordering between two that both deduce, the one declared first is taken).
        size_t pick = 0;
        std::vector<TArg> targs;
        bool deduced = false;
        std::string first_error;
        for (size_t ci = 0; ci < cands.size() && !deduced; ++ci) {
            targs.clear();
            const std::string keep_error = error;
            if (deduce_args(cands[ci].td, cands[ci].owner, &targs, args)) {
                deduced = true;
                pick = ci;
            } else {
                if (first_error.empty()) first_error = error;
                error = keep_error;
            }
        }
        if (!deduced) {
            // A template whose arguments cannot be deduced is not a candidate ([temp.deduct] 8, [over.match.funcs] 7;
            // Round 43): a constructor that is not a template and takes the arguments, by any conversion, is used
            // (`v.insert(pos, {-1, -1})` for a pair, once pair had its converting constructor template).
            for (const Method& m : def.methods) {
                if (m.name != "<ctor>" || !m.tsym.empty() || m.params.size() < args.size() ||
                    required_args(m.defaults, m.params.size()) > args.size())
                    continue;
                if (call_score(m.params, args) >= 0) return true;
            }
            error = first_error;
            return false;
        }
        const MemberTmpl mt = cands[pick];
        std::string codes;
        for (const TArg& a : targs) codes += arg_code(a);
        // Two templates deduced with the same arguments are different instances: the later ones get their position.
        size_t index = 0;
        for (size_t ci = 0; ci < cands.size(); ++ci)
            if (cands[ci].td.start == mt.td.start) index = ci;
        const std::string tsym = "?$?0" + codes + (index > 0 ? "@" + std::to_string(index) : std::string());
        *tsym_out = tsym;
        if (find_ctor_instance(sid, tsym) != nullptr) return true;
        const auto ctx_bound = bind_params(mt.ctx, mt.ctx_args);
        const auto bound = bind_params(mt.td, targs);
        const size_t saved_at = at;
        at = mt.td.start;
        bool ok = true;
        Method m;
        m.name = "<ctor>";
        m.ret.base = 3;
        m.ret.struct_id = sid;
        m.ret.pointers = 1;
        next();  // the class name
        next();  // (
        Declarator decl;
        ok = parse_param_list(&decl);
        if (ok) {
            m.params = decl.params;
            m.param_names = decl.param_names;
            m.defaults = decl.param_defaults;
            if (is(TColon)) {
                m.body_at = at;
                m.has_body = true;
                skip_mem_initializers();
                if (!is(TLBrace)) {
                    error = "expected a constructor body";
                    ok = false;
                }
            } else if (is(TLBrace)) {
                m.body_at = at;
                m.has_body = true;
            } else {
                error = "a constructor template needs a body in the class";
                ok = false;
            }
        }
        size_t mi = 0;
        if (ok) {
            m.tsym = tsym;
            ok = add_method(&structs[static_cast<size_t>(sid)], sid, std::move(m));
            const StructDef& od = structs[static_cast<size_t>(sid)];
            for (size_t i = 0; i < od.methods.size(); ++i)
                if (od.methods[i].name == "<ctor>" && od.methods[i].tsym == tsym) mi = i;
        }
        at = saved_at;
        if (ok) ok = define_method(sid, mi);
        unbind_params(bound);
        unbind_params(ctx_bound);
        return ok;
    }

    // obj.name<args>(call_args): makes the instance of a member function template the first time
    // it is called, as a member named name<args> of the class that declared the template. Its
    // symbol follows the public MSVC decoration ??$name@args@@QEAA... Returns the member's name.
    bool instantiate_member(int sid, const std::string& name, std::vector<TArg> targs,
                            const std::vector<Node>& call_args, std::string* out, int* owner_out) {
        int owner = -1;
        const MemberTmpl* found = find_member_tmpl(sid, name, &owner);
        if (found == nullptr) {
            error = "no member function template " + name;
            return false;
        }
        MemberTmpl mt = *found;  // a copy: the map may change while the instance is compiled
        size_t overload = 0;
        auto all = member_tmpl_all.find(std::make_pair(owner, name));
        if (all != member_tmpl_all.end() && all->second.size() > 1) {
            // Overloaded member templates (wait_for(lk, d) and wait_for(lk, d, pred)): the first, in the order declared,
            // that takes this many arguments and whose arguments can be deduced ([temp.over]; own simplification: no
            // partial ordering). The first pass wants the exact number of parameters, the second allows defaults and packs.
            const std::vector<TArg> given = targs;
            bool picked = false;
            std::string first_error;
            for (int pass = 0; pass < 2 && !picked; ++pass)
                for (size_t ci = 0; ci < all->second.size() && !picked; ++ci) {
                    const MemberTmpl& c = all->second[ci];
                    bool pack = false;
                    for (const Type& t : c.td.proto)
                        if (t.pack) pack = true;
                    if (pass == 0 && (pack || c.td.proto.size() != call_args.size())) continue;
                    if (pass == 1 && !pack && c.td.proto.size() < call_args.size()) continue;
                    std::vector<TArg> trial = given;
                    const std::string keep_error = error;
                    if (deduce_args(c.td, name, &trial, call_args)) {
                        mt = c;
                        targs = trial;
                        overload = ci;
                        picked = true;
                    } else {
                        if (first_error.empty()) first_error = error;
                        error = keep_error;
                    }
                }
            if (!picked) {
                error = first_error.empty() ? "cannot deduce the arguments of " + name : first_error;
                return false;
            }
        } else if (!deduce_args(mt.td, name, &targs, call_args)) {
            return false;
        }
        std::string key = name + "<";
        std::string codes;
        for (size_t i = 0; i < targs.size(); ++i) {
            if (i) key += ",";
            key += arg_key(targs[i]);
            codes += arg_code(targs[i]);
        }
        key += ">";
        if (overload > 0) {
            key += "#" + std::to_string(overload);
            codes += "@" + std::to_string(overload);
        }
        *out = key;
        *owner_out = owner;
        for (const Method& m : structs[static_cast<size_t>(owner)].methods)
            if (m.name == key) return true;
        TDecl ctx_decl = mt.ctx;
        TDecl body_decl = mt.td;
        if (mt.bodyless) {
            auto def = ool_member_tmpls.find(std::make_pair(mt.owner, name));
            if (def == ool_member_tmpls.end()) {
                error = "the member function template " + name + " has no definition";
                return false;
            }
            body_decl = def->second.td;
            if (!def->second.outer.params.empty()) ctx_decl = def->second.outer;
        }
        const auto ctx_bound = bind_params(ctx_decl, mt.ctx_args);
        const auto bound = bind_params(body_decl, targs);
        // The injected-class-name of a class template instance ([temp.local] 1): `B&` in `template <class O> B& F(...)`
        // of `template <class C> class B` names B<C> when the member template is made later (Round 34,
        // PropertyBuilder.hpp's AddString returning PropertyBuilder&; before "expected a type").
        struct InjectedName {
            Parser& p;
            std::string name;
            bool had = false;
            Type old{};
            ~InjectedName() {
                if (name.empty()) return;
                if (had) p.typedefs[name] = old;
                else p.typedefs.erase(name);
            }
        } injected{*this, std::string()};
        {
            const StructDef& od = structs[static_cast<size_t>(owner)];
            if (!od.tmpl.empty() && od.parent < 0) {
                injected.name = od.tmpl;
                const auto prev = typedefs.find(od.tmpl);
                if (prev != typedefs.end()) {
                    injected.had = true;
                    injected.old = prev->second;
                }
                Type self;
                self.base = 3;
                self.struct_id = owner;
                typedefs[od.tmpl] = self;
            }
        }
        const size_t saved_at = at;
        at = body_decl.start;
        bool ok = true;
        // The declaration is read with the class's member types bound ([basic.scope.class], [class.mem] 7;
        // bind_class_tdefs): a result or parameter type that names a member type by its bare name (`Step Update(...)` of UITouchPress, okay/Components/UITouchScroll.hpp)
        // is the class's, also when the instance is made from a function of another class or at namespace scope (Round 47;
        // before, "expected a type" at the call). The caller's class comes back after the declaration.
        struct ClassTypesAt {
            Parser& p;
            TdefSaves saved;
            bool on = true;
            void end() {
                if (on) p.unbind_class_tdefs(saved);
                on = false;
            }
            ~ClassTypesAt() { end(); }
        } class_types_at{*this, bind_class_tdefs(owner)};
        if (is(TStatic)) next();
        bool imported = false;
        bool exported = false;
        Type type;
        ok = parse_type(&type, &imported, &exported);
        if (ok && mt.bodyless) {
            // T* S::f() or T& S::f(): the '*' and '&' of the result come before the class name.
            while (accept(TStar)) ++type.pointers;
            if (accept(TAmp)) type.is_ref = true;
            else if (accept(TAndAnd)) {
                type.is_ref = true;
                if (type.pointers == 0) type.rref = true;
            }
        }
        if (ok && mt.bodyless && is(TIdent)) {
            // S :: or B<T> :: of the definition outside the class
            size_t q = at + 1;
            if (q < tokens.size() && tokens[q].kind == TLt) {
                int angle = 0;
                for (; q < tokens.size() && tokens[q].kind != TEnd; ++q) {
                    if (tokens[q].kind == TLt) ++angle;
                    else if (tokens[q].kind == TGt && --angle == 0) {
                        ++q;
                        break;
                    }
                }
            }
            if (q < tokens.size() && tokens[q].kind == TColonColon) at = q + 1;
        }
        Declarator decl;
        if (ok) ok = parse_declarator(type, &decl);
        if (ok && !decl.is_function) {
            error = "expected a member function template";
            ok = false;
        }
        size_t mi = 0;
        if (ok) {
            Method m;
            m.name = key;
            m.tsym = "?$" + name + "@" + codes;
            m.ret = decl.type;
            m.params = decl.params;
            m.param_names = decl.param_names;
            m.defaults = decl.param_defaults;
            m.is_static = mt.is_static;
            if (accept(TConst)) m.is_const = true;
            if (mt.bodyless) {
                // Defined outside the class: the default arguments are the ones written in the class
                // ([dcl.fct.default] 4), read from that declaration with the same parameters bound.
                const size_t def_at = at;
                at = mt.td.start;
                if (is(TStatic)) next();
                Type in_type;
                bool imp2 = false;
                bool exp2 = false;
                Declarator in_decl;
                if (parse_type(&in_type, &imp2, &exp2) && parse_declarator(in_type, &in_decl) &&
                    in_decl.params.size() == m.params.size()) {
                    for (size_t di = 0; di < m.params.size(); ++di)
                        if (!has_default(m.defaults, di) && has_default(in_decl.param_defaults, di)) {
                            if (m.defaults.size() < m.params.size()) m.defaults.resize(m.params.size());
                            m.defaults[di] = in_decl.param_defaults[di];
                        }
                }
                error.clear();
                at = def_at;
            }
            if (!is(TLBrace)) {
                error = "a member function template needs a body in the class";
                ok = false;
            } else {
                m.body_at = at;
                m.has_body = true;
                ok = add_method(&structs[static_cast<size_t>(owner)], owner, std::move(m));
                if (ok) {
                    const StructDef& od = structs[static_cast<size_t>(owner)];
                    for (size_t i = 0; i < od.methods.size(); ++i)
                        if (od.methods[i].name == key) mi = i;
                }
            }
        }
        at = saved_at;
        class_types_at.end();  // define_method binds the class's types itself; the caller's names are back first
        if (ok) ok = define_method(owner, mi);
        unbind_params(bound);
        unbind_params(ctx_bound);
        return ok;
    }

    // Each type parameter standing for itself (base 100 + index), each value parameter for 0.
    static std::vector<TArg> make_markers(const TDecl& td) {
        std::vector<TArg> markers;
        for (size_t i = 0; i < td.params.size(); ++i) {
            TArg m;
            if (td.params[i].is_type) {
                m.type.base = static_cast<int>(100 + i);
            } else {
                m.is_value = true;
                m.value = 0;
            }
            markers.push_back(m);
        }
        return markers;
    }

    // Fills the template arguments that were not given from the types of the call arguments
    // ([temp.deduct.call]); args holds the explicitly given ones on entry.
    // f(true) deduces T = bool ([lex.bool]) and f('a') T = char ([lex.ccon]); their nodes are int constants here.
    static void literal_type(const Node& arg, Type* t) {
        if (arg.kind != Node::IntLit) return;
        if (arg.text == "bool") {
            *t = bool_type();
        } else if (arg.text == "char") {
            *t = Type{};
            t->base = 2;
        }
    }
    bool deduce_args(const TDecl& td, const std::string& name, std::vector<TArg>* args_io,
                     const std::vector<Node>& call_args) {
        std::vector<TArg>& args = *args_io;
        std::vector<bool> given(td.params.size(), false);
        for (size_t i = 0; i < args.size(); ++i) given[i] = true;
        const std::vector<bool> explicit_given = given;
        args.resize(td.params.size());
        for (size_t i = 0; i < td.proto.size() && i < call_args.size() + 1; ++i) {
            const Type& pt = td.proto[i];
            if (pt.pack && pt.tpat < 0 && pt.base >= 100) {
                // Rest... rest takes every remaining argument ([temp.deduct.call], [temp.variadic]).
                const size_t pi = static_cast<size_t>(pt.base - 100);
                if (!explicit_given[pi]) {
                    TArg pa;
                    pa.is_pack = true;
                    for (size_t j = i; j < call_args.size(); ++j) {
                        Type t;
                        if (!static_type(call_args[j], &t)) {
                            error = "cannot deduce template arguments of " + name;
                            return false;
                        }
                        literal_type(call_args[j], &t);
                        if (t.is_array()) {
                            t = array_decay(t);
                            t.array_len = -1;
                        }
                        t.is_ref = false;
                        pa.pack.push_back(t);
                    }
                    args[pi] = std::move(pa);
                    given[pi] = true;
                }
                break;
            }
            if (i >= call_args.size()) break;
            if (pt.tpat == -2 || (pt.base < 100 && pt.tpat < 0 && pt.memptr < 0)) continue;
            if (pt.tpat < 0 && pt.base >= 100 && explicit_given[static_cast<size_t>(pt.base - 100)]) continue;
            {
                // Every template parameter given explicitly (Reg<int>(name, lambda) for a std::function<shared_ptr<T>(...)>
                // parameter): the explicit arguments are substituted and nothing is deduced from this argument
                // ([temp.deduct.call] 1, [temp.arg.explicit] 6; Round 29).
                bool all_given = !explicit_given.empty();
                for (bool g : explicit_given) all_given = all_given && g;
                if (all_given) continue;
            }
            if (pt.tpat >= 0 && call_args[i].kind == Node::Block && call_args[i].text == "tokbrace" &&
                tpats[static_cast<size_t>(pt.tpat)].name == "initializer_list" &&
                tpats[static_cast<size_t>(pt.tpat)].args.size() == 1) {
                // max({a, b, c}) for a parameter initializer_list<T> ([temp.deduct.call] 1): T is deduced from each
                // element of the list, and they must agree. The list is read here only for its types (what reading it
                // made is dropped; adjust_args reads it again for the call).
                const TArg elem_pat = tpats[static_cast<size_t>(pt.tpat)].args[0];
                Node list;
                {
                    const size_t keep_at = at;
                    const size_t keep_pre = stmt_pre.size();
                    const size_t keep_temps = stmt_temps.size();
                    at = static_cast<size_t>(call_args[i].number);
                    const bool read = parse_init(&list);
                    at = keep_at;
                    stmt_pre.resize(keep_pre);
                    stmt_temps.resize(keep_temps);
                    if (!read || list.kids.empty()) {
                        error = "cannot deduce template arguments of " + name;
                        return false;
                    }
                }
                for (const Node& kid : list.kids) {
                    Type et;
                    if (!static_type(kid, &et)) {
                        error = "cannot deduce template arguments of " + name;
                        return false;
                    }
                    literal_type(kid, &et);
                    et.is_ref = false;
                    et.is_const = false;
                    et.pconst = false;
                    TArg ea;
                    ea.type = et;
                    if (!match_arg(elem_pat, ea, &args, &given)) {
                        error = "cannot deduce template arguments of " + name + " (the list's elements differ)";
                        return false;
                    }
                }
                continue;
            }
            // Any other braced list is a non-deduced context ([temp.deduct.call] 1; Round 34, PropertyBuilder.hpp's
            // AddEnum("projection", &Camera::projection, {"Orthographic", "Perspective"}) for a vector<string>
            // parameter; before "cannot deduce template arguments of AddEnum").
            if (call_args[i].kind == Node::Block && call_args[i].text == "tokbrace") continue;
            Type at_type;
            if (!static_type(call_args[i], &at_type)) {
                error = "cannot deduce template arguments of " + name;
                return false;
            }
            literal_type(call_args[i], &at_type);
            Type pat = pt;
            if (pt.is_ref && pt.is_array() && at_type.is_array() && pt.more.size() == at_type.more.size()) {
                // `const T (&v)[3]` given an int[3] ([temp.deduct.call] 3, [dcl.array]; Round 35, MdlReader.cpp): the
                // array is not turned into a pointer, and T is deduced from the element type. A length written as a
                // value parameter (`T (&a)[N]`) is deduced from the argument's length (Round 39).
                if (pt.len_marker >= 0 && static_cast<size_t>(pt.len_marker) < args.size()) {
                    const size_t m = static_cast<size_t>(pt.len_marker);
                    if (given[m] && (!args[m].is_value || args[m].value != at_type.array_len)) {
                        error = "cannot deduce template arguments of " + name + " (two array lengths)";
                        return false;
                    }
                    args[m].is_value = true;
                    args[m].value = at_type.array_len;
                    given[m] = true;
                }
                pat.array_len = -1;
                pat.more.clear();
                pat.is_ref = false;
                at_type.array_len = -1;
                at_type.more.clear();
            } else if (at_type.is_array()) {
                at_type = array_decay(at_type);
                at_type.array_len = -1;
            }
            at_type.is_ref = false;
            match_loose = true;
            const bool fits = match_type(pat, at_type, &args, &given);
            match_loose = false;
            if (!fits && pt.tpat >= 0 && at_type.base == 3 && at_type.pointers == 0 && at_type.struct_id >= 0 &&
                structs[static_cast<size_t>(at_type.struct_id)].name.compare(0, 5, "__lam") == 0)
                continue;  // a lambda for a std::function<...> parameter: converted later, the parameters come from elsewhere
            if (!fits) {
                error = "cannot deduce template arguments of " + name + " from argument " + std::to_string(i + 1);
                return false;
            }
        }
        for (size_t i = 0; i < td.params.size(); ++i)
            if (!given[i] && td.params[i].is_pack) {
                args[i].is_pack = true;  // a pack with no arguments
                given[i] = true;
            }
        for (size_t i = 0; i < td.params.size(); ++i) {
            if (given[i] || !td.params[i].has_def) continue;
            // A default template argument ([temp.deduct] 5), read with the parameters before it bound. Own
            // simplification: one that does not compile is an error (no SFINAE: the template is not set aside).
            bool all_before = true;
            for (size_t k = 0; k < i; ++k)
                if (!given[k]) all_before = false;
            if (!all_before) continue;
            TDecl head = td;
            head.params.resize(i);
            std::vector<TArg> head_args(args.begin(), args.begin() + static_cast<std::ptrdiff_t>(i));
            const auto bound = bind_params(head, head_args);
            const size_t saved = at;
            at = td.params[i].def_at;
            TArg a;
            const bool ok = parse_one_arg(td.params[i], &a);
            at = saved;
            unbind_params(bound);
            if (!ok) return false;
            args[i] = a;
            given[i] = true;
        }
        for (size_t i = 0; i < td.params.size(); ++i)
            if (!given[i]) {
                error = "cannot deduce template argument " + td.params[i].name;
                return false;
            }
        return true;
    }

    // name<args>(...) or name(...): the instance of a function template, made the first time it is
    // called. Returns its name through *out.
    bool instantiate_function(const std::string& name, std::vector<TArg> args, const std::vector<Node>& call_args,
                              std::string* out) {
        const TDecl* tdp = &pick_func_template(name, call_args.size());
        {
            // The template picked by its parameter count, else (Round 39) the first other one of that name and count
            // whose arguments deduce ([over.match.funcs] 7, [temp.deduct] 8: a template that does not deduce is not a
            // candidate): std::begin(T (&)[N]) declared before std::begin(C&) for a vector argument.
            std::vector<TArg> trial = args;
            if (!deduce_args(*tdp, name, &trial, call_args)) {
                const std::string first_error = error;
                const TDecl* fit = nullptr;
                std::vector<const TDecl*> cands{&func_templates[name]};
                auto extra = func_template_extra.find(name);
                if (extra != func_template_extra.end())
                    for (const TDecl& cand : extra->second) cands.push_back(&cand);
                for (const TDecl* cand : cands) {
                    if (cand == tdp || !cand->takes(call_args.size())) continue;
                    error.clear();
                    std::vector<TArg> again = args;
                    if (deduce_args(*cand, name, &again, call_args)) {
                        fit = cand;
                        trial = std::move(again);
                        break;
                    }
                }
                if (fit == nullptr) {
                    error = first_error;
                    return false;
                }
                error.clear();
                tdp = fit;
            }
            args = std::move(trial);
        }
        const TDecl& td = *tdp;
        std::string key = name + "<";
        std::string codes;
        for (size_t i = 0; i < args.size(); ++i) {
            if (i) key += ",";
            key += arg_key(args[i]);
            codes += arg_code(args[i]);
        }
        key += ">";
        {
            // Overloads of one template name (next(It) and next(It, n)) are separate instances ([temp.over]).
            auto extra = func_template_extra.find(name);
            if (extra != func_template_extra.end())
                for (size_t k = 0; k < extra->second.size(); ++k)
                    if (&extra->second[k] == &td) key += "#" + std::to_string(k + 1);
        }
        *out = key;
        for (const FuncDecl& fn : funcs)
            if (fn.name == key) return true;
        if (in_instance.count(key)) return true;  // a call inside its own body
        in_instance.insert(key);
        const size_t saved_at = at;
        const std::string saved_ns = current_ns;
        current_ns = td.ns;
        rebind_ns_types();
        // An explicit specialization is an ordinary function: no parameters are bound.
        const auto spec = func_specs.find(key);
        const auto saved = bind_params(td, spec != func_specs.end() ? std::vector<TArg>() : args);
        at = spec != func_specs.end() ? spec->second : td.start;
        bool imported = false;
        bool exported = false;
        Type type;
        bool ok = parse_type(&type, &imported, &exported);
        Declarator decl;
        if (ok) ok = parse_declarator(type, &decl);
        if (ok && !decl.is_function) {
            error = "expected a function template";
            ok = false;
        }
        if (ok) {
            FuncDecl fn;
            fn.name = key;
            fn.symbol = "??$" + name + "@" + codes + "@@YA" + cxx_type(decl.type, &structs);
            if (decl.params.empty()) fn.symbol += "X";
            else {
                for (const Type& param : decl.params) fn.symbol += cxx_type(param, &structs);
                fn.symbol += "@";
            }
            fn.symbol += "Z";
            fn.ret = decl.type;
            fn.params = decl.params;
            fn.param_names = decl.param_names;
            fn.vararg = decl.vararg;
            fn.defaults = decl.param_defaults;  // the call pads the arguments it left out (Round 30)
            finish_signature(&fn);
            // A call of the instance inside its own body (FindInTree<T> calling itself, Round 29) needs its
            // signature: a declaration first, merged with the definition at the end of the file (finish_program).
            if (fn.ret.deduce == 0) {
                FuncDecl early = fn;
                early.defined = false;
                funcs.push_back(std::move(early));
            }
            if (is(TSemi)) {
                // A function template declared without a body (`template <class T> T&& declval();`, [declval]; Round 32):
                // the instance is a declaration only. A call in an unevaluated operand (decltype) is dropped; any other
                // call needs a definition from another file.
                if (fn.ret.deduce != 0) {
                    error = "a function template with a deduced result type and no body";
                    ok = false;
                } else {
                    next();
                }
            } else if (!parse_function_body(&fn, -1)) ok = false;
            else funcs.push_back(std::move(fn));
        }
        unbind_params(saved);
        at = saved_at;
        current_ns = saved_ns;
        rebind_ns_types();
        in_instance.erase(key);
        return ok;
    }
    std::set<std::string> in_instance{};


    // ---- exceptions (ISO/IEC 14882 [except]; not the MSVC C++ exception model) ----
    // A stack of records in the runtime (runtime/eh.c), the same scheme as tools/okaycc: an object
    // with a destructor pushes a record when it is built and pops it when it is destroyed; a try
    // block pushes a frame holding the registers saved by __okay_setjmp; throw copies the object into
    // runtime memory and unwinds the records, destroying objects, until a try frame is entered; its
    // handlers test the type name and continue the unwinding when none fits. It does not use .pdata
    // and cannot interoperate with code that throws through SEH or __CxxFrameHandler.
    bool eh_ = false;
    // `::new` / `::delete` was read (Round 43): the next new- or delete-expression uses the global functions only.
    bool global_scope_new_ = false;
    int eh_count = 0;

    Node eh_call(const std::string& fn, std::vector<Node> args) const {
        Node call;
        call.kind = Node::Call;
        call.text = fn;
        for (Node& a : args) call.kids.push_back(std::move(a));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(call));
        return stmt;
    }
    Node eh_call_value(const std::string& fn, std::vector<Node> args, const Type& ret) const {
        Node call;
        call.kind = Node::Call;
        call.text = fn;
        call.type = ret;
        for (Node& a : args) call.kids.push_back(std::move(a));
        return call;
    }
    static Node int_node(long long v) {
        Node n;
        n.kind = Node::IntLit;
        n.number = static_cast<uint64_t>(v);
        n.type.base = 1;
        return n;
    }
    // The global allocation function a new- or delete-expression calls ([expr.new] 9, [expr.delete] 10): kind 0
    // `operator new(size_t)`, 1 `operator new[](size_t)`, 2 `operator delete(void*)`, 3 `operator delete[](void*)`.
    // Round 42: before, the expressions called malloc and free themselves, so a program that replaced the allocation
    // functions ([replacement.functions]; the engine's memory hooks and the allocation-budget tests) was never called.
    // The call goes to an internal declaration whose symbol is Microsoft's decorated name (??2@YAPEAX_K@Z, ...),
    // written as a weak external with malloc or free as its alternate: a program that defines the function (in any of
    // its objects) gets its own, and every other program keeps calling malloc and free, also one without a C runtime.
    // Kinds 4 to 7 are the aligned forms of the same four, `operator new(size_t, align_val_t)` and so on, called for a
    // type aligned to more than 16 bytes ([expr.new] 19, [expr.delete] 10); their alternates are the runtime's aligned
    // block functions (runtime/mem.c). The alignment is passed as a 64-bit number.
    // Kinds 8 and 9 (Round 43) are the non-throwing `operator new(size_t, const nothrow_t&)` and its array form, called
    // by `new (std::nothrow) T`; the tag's reference is passed as a null pointer (the default, malloc, does not read it,
    // and the tag has no members to read).
    std::string global_alloc(int kind) {
        static const char* const names[10] = {"__okay_global_new",         "__okay_global_new_array",
                                              "__okay_global_delete",      "__okay_global_delete_array",
                                              "__okay_global_new_aligned", "__okay_global_new_array_aligned",
                                              "__okay_global_delete_aligned", "__okay_global_delete_array_aligned",
                                              "__okay_global_new_nothrow", "__okay_global_new_array_nothrow"};
        static const char* const symbols[10] = {"??2@YAPEAX_K@Z",
                                                "??_U@YAPEAX_K@Z",
                                                "??3@YAXPEAX@Z",
                                                "??_V@YAXPEAX@Z",
                                                "??2@YAPEAX_KW4align_val_t@@@Z",
                                                "??_U@YAPEAX_KW4align_val_t@@@Z",
                                                "??3@YAXPEAXW4align_val_t@@@Z",
                                                "??_V@YAXPEAXW4align_val_t@@@Z",
                                                "??2@YAPEAX_KAEBUnothrow_t@@@Z",
                                                "??_U@YAPEAX_KAEBUnothrow_t@@@Z"};
        const std::string name = names[kind];
        if (first_func(name) != nullptr) return name;
        FuncDecl fn;
        fn.name = name;
        fn.symbol = symbols[kind];
        const bool nothrow = kind >= 8;
        const bool alloc = nothrow || kind % 4 < 2;
        const bool aligned = kind >= 4 && !nothrow;
        fn.weak_default = aligned ? (alloc ? "__okay_aligned_alloc" : "__okay_aligned_free") : (alloc ? "malloc" : "free");
        Type size;
        size.base = 1;
        size.wide = true;
        size.is_unsigned = true;
        if (alloc) {
            fn.ret = void_ptr();
            fn.params.push_back(size);
            fn.param_names.push_back("n");
        } else {
            fn.ret = Type{};
            fn.ret.base = 0;
            fn.params.push_back(void_ptr());
            fn.param_names.push_back("p");
        }
        if (aligned) {
            fn.params.push_back(size);
            fn.param_names.push_back("al");
        }
        if (nothrow) {
            fn.params.push_back(void_ptr());
            fn.param_names.push_back("tag");
        }
        finish_signature(&fn);
        fn.nparams = static_cast<int>(fn.params.size());
        funcs.push_back(std::move(fn));
        return name;
    }
    // The allocation or deallocation function `name` ("operator new", "operator delete[]", ...) of class sid, looked
    // up in the class and then its bases ([expr.new] 12, [expr.delete] 10, [class.free]; Round 43): the class that
    // declares one of that name, or -1.
    int class_alloc_owner(int sid, const std::string& name, int depth = 0) const {
        if (sid < 0 || sid >= static_cast<int>(structs.size()) || depth > 16) return -1;
        const StructDef& d = structs[static_cast<size_t>(sid)];
        for (const Method& m : d.methods)
            if (m.name == name) return sid;
        if (d.bases.empty()) return d.base >= 0 ? class_alloc_owner(d.base, name, depth + 1) : -1;
        for (const StructDef::BaseInfo& bi : d.bases) {
            const int o = class_alloc_owner(bi.sid, name, depth + 1);
            if (o >= 0) return o;
        }
        return -1;
    }
    // A call of the class's own allocation or deallocation function `name` with these arguments (the size or the
    // pointer first), into *out. False with `error` set when the class declares the name but no overload takes the
    // arguments ([expr.new] 22: ill-formed); *found false when the class (and its bases) declares none.
    bool class_alloc_call(int sid, const std::string& name, std::vector<Node> args, Node* out, bool* found) {
        *found = false;
        const int owner = class_alloc_owner(sid, name);
        if (owner < 0) return true;
        *found = true;
        const Method* m = find_method(owner, name, args.size(), &args);
        if (m == nullptr || call_score(m->params, args) < 0) {
            error = "no " + name + " of class " + structs[static_cast<size_t>(owner)].name + " takes these arguments";
            return false;
        }
        const Method mc = *m;
        if (!pad_defaults(mc.defaults, mc.params.size(), &args)) return false;
        if (!adjust_args(mc.params, &args)) return false;
        Node call;
        call.kind = Node::Call;
        call.text = mc.qname;
        call.number = 1;
        call.type = mc.ret;
        for (Node& a : args) call.kids.push_back(std::move(a));
        *out = std::move(call);
        return true;
    }
    // The class's own `operator delete` (or `operator delete[]`) for an object of class sid at p: the one-parameter form,
    // or the sized form `(void*, size_t)` given the size ([class.free] 3, [expr.delete] 10). *found false when the class
    // has none.
    bool class_delete_call(int sid, bool vec, Node p, Node* out, bool* found) {
        const std::string name = vec ? "operator delete[]" : "operator delete";
        *found = false;
        const int owner = class_alloc_owner(sid, name);
        if (owner < 0) return true;
        const Method* one = nullptr;
        const Method* sized = nullptr;
        for (const Method& m : structs[static_cast<size_t>(owner)].methods) {
            if (m.name != name) continue;
            if (m.params.size() == 1) one = &m;
            if (m.params.size() == 2 && m.params[1].base == 1 && m.params[1].pointers == 0) sized = &m;
        }
        const Method* use = one != nullptr ? one : sized;
        if (use == nullptr) return true;  // only placement forms: the global one is used
        *found = true;
        Node call;
        call.kind = Node::Call;
        call.text = use->qname;
        call.number = 1;
        call.type = use->ret;
        call.kids.push_back(cast_node(void_ptr(), std::move(p)));
        if (use == sized) {
            Type t;
            t.base = 3;
            t.struct_id = sid;
            call.kids.push_back(int_node(size_of(t)));
        }
        *out = std::move(call);
        return true;
    }
    static Type void_ptr() {
        Type t;
        t.base = 0;
        t.pointers = 1;
        return t;
    }
    static Node cast_node(const Type& t, Node inner) {
        Node c;
        c.kind = Node::Unary;
        c.type = t;
        c.kids.push_back(std::move(inner));
        return c;
    }
    // A hidden record (14 pointers) in the current function; returns its name.
    // The records of try statements that have ended (Round 44): a later try or catch in the same function takes one
    // instead of a new 128-byte local, as a record is linked into the runtime's frame list only while its try block or
    // handler runs. Before, a function with five try statements (Core/Jobs.cpp's Execute) had ten records in its frame.
    // A name is taken only when it is a local of the function being read (names are unique in the file).
    std::string last_eh_record_{};  // the record eh_record_local gave last
    long eh_records_given_ = 0;     // how many it has given
    static int eh_pool_of(int slots) { return slots == 16 ? 1 : slots == 4 ? 0 : 2; }
    // A record (runtime/eh.c): 16 pointers for a try frame (slots 6 to 15 keep its registers), 6 for an array or a handler
    // (slots 0 to 5; Round 44, they were 16 too), 4 for one object or a handed-over argument (Round 45: runtime/eh.c reads
    // slots 4 and 5 only of an array, kind 1, and a handler, kind 3).
    std::string eh_record_local(std::vector<Local>* locals, int slots = 6) {
        std::vector<std::string>& pool = frame_space(locals).records[eh_pool_of(slots)];
        ++eh_records_given_;
        while (!pool.empty()) {
            const std::string name = pool.back();
            pool.pop_back();
            for (const Local& l : *locals)
                if (l.name == name) return last_eh_record_ = name;
        }
        Local rec;
        rec.name = "__eh" + std::to_string(eh_count++);
        rec.type = void_ptr();
        rec.type.array_len = slots;
        place_local(locals, rec);
        locals->back().scope = 0;  // seen in the whole function, so a later block can take it from the pool
        return last_eh_record_ = rec.name;
    }
    // A record that is no longer on the runtime's list (Round 45): the end of its object's block, or of the statement
    // whose temporary it recorded. A later object takes it instead of a new record. Its size is read from the local.
    void eh_free_record(const std::vector<Local>* locals, const std::string& name) {
        if (name.empty() || locals == nullptr) return;
        for (const Local& l : *locals)
            if (l.name == name) {
                frame_space(locals).records[eh_pool_of(l.type.array_len)].push_back(name);
                return;
            }
    }
    Node rec_slot(const std::string& rec, int i) const {
        Node ix;
        ix.kind = Node::Index;
        ix.kids.push_back(node_name(rec));
        ix.kids.push_back(int_node(i));
        return ix;
    }
    Node rec_store(const std::string& rec, int i, Node value) const {
        Node a;
        a.kind = Node::Assign;
        a.op = TAssign;
        a.kids.push_back(rec_slot(rec, i));
        a.kids.push_back(cast_node(void_ptr(), std::move(value)));
        Node st;
        st.kind = Node::ExprStmt;
        st.kids.push_back(std::move(a));
        return st;
    }
    // After an object of class sid is built (count elements when count > 0): record it so that
    // unwinding destroys it. The nodes go to 'out'.
    // `given`: a record taken before (Round 46: one that must be placed before a loop body is read, so the body's own
    // locals and temporaries do not share its bytes while it is on the list), else a new one.
    bool eh_push_object(std::vector<Node>* out, Node obj_addr, int sid, int count, std::vector<Local>* locals,
                        const std::string& given = std::string()) {
        if (!eh_ || locals == nullptr) return true;
        const Method* dm = find_method(sid, "<dtor>", 0);
        if (dm == nullptr) return true;
        if (!given.empty()) {
            ++eh_records_given_;
            last_eh_record_ = given;
        }
        const std::string rec = !given.empty() ? given : eh_record_local(locals, count > 0 ? 6 : 4);
        out->push_back(rec_store(rec, 1, int_node(count > 0 ? 1 : 0)));
        out->push_back(rec_store(rec, 2, std::move(obj_addr)));
        out->push_back(rec_store(rec, 3, node_name(dm->qname)));
        if (count > 0) {
            out->push_back(rec_store(rec, 4, int_node(count)));
            Type elem;
            elem.base = 3;
            elem.struct_id = sid;
            out->push_back(rec_store(rec, 5, int_node(size_of(elem))));
        }
        out->push_back(eh_call("__okay_eh_push", {node_name(rec)}));
        return true;
    }
    // The names a thrown type can be caught as: a class and then its bases, or the decorated type.
    std::string eh_type_names(const Type& t) const {
        if (t.base == 3 && t.pointers == 0 && t.struct_id >= 0) {
            std::string out;
            for (int walk = t.struct_id; walk >= 0; walk = structs[static_cast<size_t>(walk)].base) {
                Type one;
                one.base = 3;
                one.struct_id = walk;
                out += cxx_type(one, &structs) + "\n";
            }
            return out;
        }
        Type plain = t;
        plain.is_ref = false;
        plain.is_const = false;
        return cxx_type(plain, &structs);
    }
    void declare_eh_builtins() {
        auto add = [&](const std::string& name, Type ret, std::vector<Type> params) {
            for (const FuncDecl& fn : funcs)
                if (fn.name == name) return;
            FuncDecl fn;
            fn.name = name;
            fn.ret = ret;
            fn.params = params;
            fn.param_names.assign(params.size(), "");
            finish_signature(&fn);
            funcs.push_back(std::move(fn));
        };
        Type v;
        v.base = 0;
        Type i;
        i.base = 1;
        Type p = void_ptr();
        Type cp;
        cp.base = 2;
        cp.pointers = 1;
        add("__okay_eh_push", v, {p});
        add("__okay_eh_pop", v, {});
        add("__okay_eh_begin", v, {p});
        add("__okay_eh_end", v, {});
        add("__okay_eh_match", i, {cp});
        add("__okay_eh_obj", p, {});
        add("__okay_eh_resume", v, {});
        add("__okay_eh_rethrow", v, {});
        add("__okay_throw", v, {p, i, cp, p});
        add("__okay_eh_alloc", p, {i});
        add("__okay_throw_built", v, {p, i, cp, p});
        add("__okay_eh_push_at", p, {p, p});
        add("__okay_eh_end_arg", v, {p});
        add("__okay_eh_unlink", v, {p});
    }

    static bool contains_return(const Node& n) {
        if (n.kind == Node::Return) return true;
        for (const Node& k : n.kids)
            if (contains_return(k)) return true;
        return false;
    }

    // try { } catch (T e) { } catch (...) { }
    bool parse_try(Node* out, std::vector<Local>* locals, int stmt_line) {
        next();  // try
        const std::string tr = eh_record_local(locals, 16);
        Node block;
        block.kind = Node::Block;
        block.line = stmt_line;
        block.kids.push_back(rec_store(tr, 1, int_node(2)));
        block.kids.push_back(eh_call("__okay_eh_push", {node_name(tr)}));
        dscopes.emplace_back();
        DObj frame;
        frame.kind = 1;
        dscopes.back().push_back(frame);
        Node body;
        const bool body_ok = parse_block(&body, locals);
        dscopes.pop_back();
        if (!body_ok) return false;
        body.kids.push_back(eh_call("__okay_eh_pop", {}));
        // The frame is off the runtime's list once the body ends or a throw reaches it (runtime/eh.c's unwind takes it
        // off before it jumps), and its saved registers are not read again: a try statement inside a handler can take
        // it (Round 45; before, Core/Jobs.cpp's Execute had two 128-byte frames, one for the try in its catch).
        eh_free_record(locals, tr);
        struct Handler {
            bool all = false;
            std::string name;
            Node block;
        };
        std::vector<Handler> handlers;
        std::vector<std::string> done_handlers;
        if (!(is(TIdent) && cur().text == "catch")) {
            error = "a try block needs a handler";
            return false;
        }
        while (is(TIdent) && cur().text == "catch") {
            next();
            if (!expect(TLParen, "'('")) return false;
            Handler h;
            dscopes.emplace_back();
            DObj hv;
            hv.kind = 2;
            dscopes.back().push_back(hv);
            Node hb;
            hb.kind = Node::Block;
            const std::string cr = eh_record_local(locals);
            done_handlers.push_back(cr);
            hb.kids.push_back(rec_store(cr, 1, int_node(3)));
            hb.kids.push_back(eh_call("__okay_eh_begin", {node_name(cr)}));
            if (accept(TEllipsis)) {
                h.all = true;
            } else {
                accept(TConst);
                Type t;
                bool imp = false;
                bool exp = false;
                if (!parse_type(&t, &imp, &exp)) return false;
                accept(TConst);
                while (accept(TStar)) ++t.pointers;
                if (accept(TAmp)) t.is_ref = true;
                h.name = eh_type_names(t);
                if (!h.name.empty() && h.name.back() == '\n') h.name.pop_back();
                // Only the first name (the class itself) is the handler's type.
                const size_t nl = h.name.find('\n');
                if (nl != std::string::npos) h.name = h.name.substr(0, nl);
                if (is(TIdent)) {
                    Local var;
                    var.name = cur().text;
                    var.type = t;
                    next();
                    place_local(locals, var);
                    Type ptr = t;
                    ptr.is_ref = false;
                    ptr.pointers += 1;
                    Node obj = cast_node(ptr, eh_call_value("__okay_eh_obj", {}, void_ptr()));
                    Node deref;
                    deref.kind = Node::Unary;
                    deref.op = TStar;
                    deref.kids.push_back(std::move(obj));
                    Node assign;
                    assign.kind = Node::Assign;
                    assign.op = TAssign;
                    assign.number = 1;
                    assign.kids.push_back(node_name(var.name));
                    assign.kids.push_back(std::move(deref));
                    Node st;
                    st.kind = Node::ExprStmt;
                    st.kids.push_back(std::move(assign));
                    hb.kids.push_back(std::move(st));
                    if (obj_needs_dtor(t) && !t.is_ref) {
                        std::vector<Node> rec_nodes;
                        const long rec_before = eh_records_given_;
                        eh_push_object(&rec_nodes, node_addr(node_name(var.name)), t.struct_id, 0, locals);
                        for (Node& n : rec_nodes) hb.kids.push_back(std::move(n));
                        DObj obj_d;
                        obj_d.rec = record_given_since(rec_before);
                        obj_d.name = var.name;
                        obj_d.sid = t.struct_id;
                        dscopes.back().push_back(std::move(obj_d));
                    }
                }
            }
            if (!expect(TRParen, "')'")) return false;
            Node hbody;
            if (!parse_block(&hbody, locals)) return false;
            hb.kids.push_back(std::move(hbody));
            std::vector<Node> dt;
            if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
            for (Node& n : dt) hb.kids.push_back(std::move(n));
            close_dscope(locals);
            h.block = std::move(hb);
            handlers.push_back(std::move(h));
        }
        // The chain: the first handler whose type fits, else keep unwinding.
        Node chain = eh_call("__okay_eh_resume", {});
        for (size_t i = handlers.size(); i-- > 0;) {
            Node iff;
            iff.kind = Node::If;
            if (handlers[i].all) {
                iff.kids.push_back(int_node(1));
            } else {
                Node str;
                str.kind = Node::StringLit;
                str.text = handlers[i].name;
                str.type.pointers = 1;
                str.type.base = 2;
                Type ir;
                ir.base = 1;
                iff.kids.push_back(eh_call_value("__okay_eh_match", {std::move(str)}, ir));
            }
            iff.kids.push_back(std::move(handlers[i].block));
            iff.kids.push_back(std::move(chain));
            chain = std::move(iff);
        }
        Node top;
        top.kind = Node::If;
        {
            Type ir;
            ir.base = 1;
            Node sj = eh_call_value("__okay_setjmp", {node_addr(rec_slot(tr, 6))}, ir);
            Node not_c;
            not_c.kind = Node::Unary;
            not_c.op = TNot;
            not_c.kids.push_back(std::move(sj));
            top.kids.push_back(std::move(not_c));
        }
        top.kids.push_back(std::move(body));
        top.kids.push_back(std::move(chain));
        block.kids.push_back(std::move(top));
        *out = std::move(block);
        // After the whole statement neither the frame nor the handlers' records are read again: their bytes go back to
        // the function's free space, where any later local can take them (Round 46; before, only a later try frame or
        // handler record could, and Core/Jobs.cpp's Execute kept 176 bytes of them below its later locals while it ran a
        // job; every level of tests/test_jobs.cpp's jobs that wait inside jobs goes through Execute).
        for (const std::string& r : done_handlers) eh_free_record(locals, r);
        done_handlers.push_back(tr);
        FrameSpace& fs = frame_space(locals);
        for (const std::string& r : done_handlers) {
            for (std::vector<std::string>& pool : fs.records)
                for (size_t i = pool.size(); i-- > 0;)
                    if (pool[i] == r) pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(i));
            release_named(locals, r);
        }
        return true;
    }

    // throw e;  throw;
    bool parse_throw(Node* out, std::vector<Local>* locals) {
        next();  // throw
        if (accept(TSemi)) {
            *out = eh_call("__okay_eh_rethrow", {});
            return true;
        }
        Node value;
        if (!parse_expr(0, &value)) return false;
        if (!expect(TSemi, "';'")) return false;
        return build_throw(std::move(value), locals, out);
    }

    // The statements that throw 'value': the exception object is a copy of it ([except.throw]).
    // A named class object with a copy constructor is copied by that constructor into storage from
    // the runtime; anything else is copied byte by byte (a temporary is built where it is used, as
    // C++17 requires, so it is not copied twice).
    bool build_throw(Node value, std::vector<Local>* locals, Node* out, bool force_prvalue = false) {
        Type t;
        if (!static_type(value, &t)) {
            error = "cannot tell the type of the thrown value";
            return false;
        }
        if (t.is_array()) {
            t = array_decay(t);
            t.array_len = -1;
        }
        t.is_ref = false;
        Node block;
        block.kind = Node::Block;
        const bool named = value.kind == Node::Name || value.kind == Node::Field || value.kind == Node::Index ||
                           (value.kind == Node::Unary && value.op == TStar);
        const bool is_obj = t.base == 3 && t.pointers == 0 && t.struct_id >= 0;
        Node str;
        str.kind = Node::StringLit;
        str.text = eh_type_names(t);
        str.type.pointers = 1;
        str.type.base = 2;
        Node dtor = int_node(0);
        if (is_obj) {
            const Method* dm = find_method(t.struct_id, "<dtor>", 0);
            if (dm != nullptr) dtor = node_name(dm->qname);
        }
        // A temporary made by C(args) (hidden name __bt) is the exception object itself: no copy.
        const bool prvalue = force_prvalue || (value.kind == Node::Name && value.text.compare(0, 4, "__bt") == 0);
        if (prvalue && value.kind == Node::Name) {
            // The temporary becomes the exception object (its bytes are thrown): its statement record, if it has one
            // (add_stmt_temp, Round 38), is marked handed over, so unwinding does not destroy it (before this,
            // `throw invalid_argument("stod")` left the caught object with freed text).
            for (Temp& tp : stmt_temps)
                if (tp.name == value.text && !tp.rec.empty() && !tp.handed) {
                    block.kids.push_back(rec_store(tp.rec, 1, int_node(5)));
                    tp.handed = true;
                }
        }
        if (named && !prvalue && is_obj && class_has_copy(t.struct_id)) {
            // __okay_eh_alloc, then the copy constructor builds the object in that storage.
            Type obj_ptr = t;
            obj_ptr.pointers = 1;
            Local mem;
            mem.name = "__thm" + std::to_string(eh_count++);
            mem.type = obj_ptr;
            place_local(locals, mem);
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;
            assign.kids.push_back(node_name(mem.name));
            assign.kids.push_back(cast_node(obj_ptr, eh_call_value("__okay_eh_alloc", {int_node(std::max(1, size_of(t)))}, void_ptr())));
            Node st;
            st.kind = Node::ExprStmt;
            st.kids.push_back(std::move(assign));
            block.kids.push_back(std::move(st));
            Node ctor_call;
            std::vector<Node> ctor_args;
            ctor_args.push_back(std::move(value));
            if (!special_call(t.struct_id, "<ctor>", node_name(mem.name), std::move(ctor_args), &ctor_call)) return false;
            block.kids.push_back(std::move(ctor_call));
            block.kids.push_back(eh_call("__okay_throw_built", {cast_node(void_ptr(), node_name(mem.name)),
                                                                int_node(std::max(1, size_of(t))), std::move(str),
                                                                cast_node(void_ptr(), std::move(dtor))}));
            *out = std::move(block);
            return true;
        }
        // The object to copy: an object that has a name is used where it is, anything else goes
        // into a hidden local first.
        Node addr;
        if (named) {
            addr = node_addr(std::move(value));
        } else {
            Local tmp;
            tmp.name = "__th" + std::to_string(eh_count++);
            tmp.type = t;
            place_local(locals, tmp);
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;
            assign.kids.push_back(node_name(tmp.name));
            assign.kids.push_back(std::move(value));
            Node st;
            st.kind = Node::ExprStmt;
            st.kids.push_back(std::move(assign));
            block.kids.push_back(std::move(st));
            addr = node_addr(node_name(tmp.name));
        }
        block.kids.push_back(eh_call("__okay_throw", {cast_node(void_ptr(), std::move(addr)),
                                                      int_node(std::max(1, size_of(t))), std::move(str),
                                                      cast_node(void_ptr(), std::move(dtor))}));
        *out = std::move(block);
        return true;
    }

    // throw as an expression (c ? 1 : throw E(); [expr.throw]): a call of a small function made once
    // per thrown type that throws its argument. A class object is passed by reference, so the copy
    // that becomes the exception object is made once.
    bool ensure_throw_helper(const Type& t, bool prvalue, std::string* name) {
        const bool is_obj = t.base == 3 && t.pointers == 0 && t.struct_id >= 0;
        *name = "__throwx_" + std::to_string(t.base) + "_" + std::to_string(t.struct_id) + "_" +
                std::to_string(t.pointers) + (t.is_unsigned ? "u" : "") + (prvalue ? "p" : "");
        for (const FuncDecl& known : funcs)
            if (known.name == *name) return true;
        FuncDecl fn;
        fn.name = *name;
        fn.ret.base = 0;
        Type pt = t;
        if (is_obj) pt.is_ref = true;
        fn.params.push_back(pt);
        fn.param_names.push_back("v");
        finish_signature(&fn);
        std::vector<Local> locals;
        Local lv;
        lv.name = "v";
        lv.type = fn.params[0];
        if (fn.param_ref[0]) {
            lv.type.pointers -= 1;
            lv.type.is_ref = true;
        }
        const int saved_depth = scope_depth;
        std::vector<Local>* saved_locals = cur_locals;
        scope_depth = 0;
        place_local(&locals, lv);
        cur_locals = &locals;
        Node body;
        body.kind = Node::Block;
        Node th;
        const bool ok = build_throw(node_name("v"), &locals, &th, prvalue);
        cur_locals = saved_locals;
        scope_depth = saved_depth;
        if (!ok) return false;
        body.kids.push_back(std::move(th));
        fn.body = std::move(body);
        fn.locals = std::move(locals);
        fn.nparams = static_cast<int>(fn.params.size());
        fn.defined = true;
        funcs.push_back(std::move(fn));
        return true;
    }

    // A variable with static storage whose initializer is not a constant expression ([basic.start.static],
    // [basic.start.dynamic]): flatten_init keeps the constant parts in the bytes and records each part that is not a
    // constant (a call, a variable) as a leaf: its offset, its type and its expression. The leaves become stores that
    // run before main (__okay_init) or, for a static local, the first time its declaration is reached.
    std::vector<Node> dyn_leaf_stmts(const std::string& name, const Type& whole, std::vector<DynLeaf>* leaves) {
        std::vector<Node> out;
        for (DynLeaf& leaf : *leaves) {
            Node target;
            if (leaf.at == 0 && !whole.is_array() && leaf.type.base == whole.base && leaf.type.pointers == whole.pointers &&
                leaf.type.struct_id == whole.struct_id) {
                target = node_name(name);
            } else {
                // *(T *)((char *)&name + at)
                Node bytes;
                bytes.kind = Node::Unary;
                bytes.type.base = 2;
                bytes.type.pointers = 1;
                bytes.kids.push_back(node_addr(node_name(name)));
                Node off;
                off.kind = Node::IntLit;
                off.type.base = 1;
                off.number = static_cast<uint64_t>(leaf.at);
                Node sum;
                sum.kind = Node::Binary;
                sum.op = TPlus;
                sum.kids.push_back(std::move(bytes));
                sum.kids.push_back(std::move(off));
                Node typed;
                typed.kind = Node::Unary;
                typed.type = leaf.type;
                typed.type.is_const = false;
                typed.type.pointers += 1;
                typed.kids.push_back(std::move(sum));
                target.kind = Node::Unary;
                target.op = TStar;
                target.kids.push_back(std::move(typed));
            }
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;
            assign.kids.push_back(std::move(target));
            assign.kids.push_back(std::move(leaf.value));
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(assign));
            out.push_back(std::move(stmt));
        }
        leaves->clear();
        return out;
    }
    // flatten_init with leaves allowed: false only for a real error.
    bool flatten_dyn(const Type& type, const Node& init, Global* g, std::vector<DynLeaf>* leaves) {
        init_relocs = &g->addr_relocs;
        dyn_leaves = leaves;
        const size_t before = leaves->size();
        const bool ok = flatten_init(type, init, &g->init_bytes, 0);
        dyn_leaves = nullptr;
        init_relocs = nullptr;
        if (leaves->size() > before) g->dynamic = true;
        return ok;
    }
    // The symbol of an inline variable at namespace scope: the same in every object (Round 37).
    std::string inline_var_symbol(const std::string& name) const {
        std::string cname = "__okay_iv_";
        for (char c : ns_mangled + "@" + name)
            cname += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '$';
        return cname;
    }
    // An inline variable with a startup value or a constructor (Round 38, [dcl.inline] 6, [basic.start.dynamic] 1: its
    // initialization is "partially-ordered", once in the program): the object and a guard flag are both COMDAT symbols
    // ("any"), and what init_body got from `from` on runs only while the flag is 0, then sets it. Each file's startup
    // code has the test, so whichever file starts first makes the object and the others leave it alone.
    void guard_inline_init(size_t from, const std::string& symbol) {
        Global guard;
        guard.name = symbol + "_guard";
        guard.type.base = 1;
        guard.bss = true;
        guard.comdat = true;
        globals.push_back(guard);
        if (init_body.kids.size() <= from) return;
        Node then_block;
        then_block.kind = Node::Block;
        Node set;
        set.kind = Node::Assign;
        set.op = TAssign;
        set.kids.push_back(node_name(guard.name));
        set.kids.push_back(int_node(1));
        Node set_stmt;
        set_stmt.kind = Node::ExprStmt;
        set_stmt.kids.push_back(std::move(set));
        then_block.kids.push_back(std::move(set_stmt));
        for (size_t i = from; i < init_body.kids.size(); ++i) then_block.kids.push_back(std::move(init_body.kids[i]));
        init_body.kids.resize(from);
        Node not_set;
        not_set.kind = Node::Unary;
        not_set.op = TNot;
        not_set.kids.push_back(node_name(guard.name));
        Node test;
        test.kind = Node::If;
        test.kids.push_back(std::move(not_set));
        test.kids.push_back(std::move(then_block));
        init_body.kind = Node::Block;
        init_body.kids.push_back(std::move(test));
        init_used = true;
    }
    // A class whose static members stay one copy per file: a local class, one in an unnamed namespace, or one nested in
    // such a class.
    bool class_in_one_file(const StructDef& def) const {
        if (def.local_fn || def.in_anon || anon_depth > 0) return true;
        for (int up = def.parent; up >= 0; up = structs[static_cast<size_t>(up)].parent)
            if (structs[static_cast<size_t>(up)].in_anon || structs[static_cast<size_t>(up)].local_fn) return true;
        return false;
    }
    // The out-of-class definition of a static data member of a class type, made at startup from `args`. Written
    // `inline` (`inline const V V::Zero{0, 0};`, Vec2.hpp, Round 38; `inline Log::Sink Log::sink = nullptr;`, Log.hpp,
    // Round 41 (before "duplicate symbol ?sink@Log@@...")): one object in the program, whatever the initializer.
    bool static_member_object(const std::string& symbol, const Type& type, std::vector<Node> args, size_t decl_begin) {
        if (!written_inline(decl_begin)) return register_global_object(symbol, type, std::move(args));
        for (size_t gi = globals.size(); gi-- > 0;)
            if (globals[gi].name == symbol) globals.erase(globals.begin() + static_cast<std::ptrdiff_t>(gi));
        return shared_static_object(symbol, type, std::move(args), true);
    }
    // A static data member of a class type made at startup by its constructor from `args`: one per file, or with
    // `shared` one in the program (Round 38: a COMDAT object and guard, guard_inline_init; the destructor runs once).
    // `before` runs first (what the arguments need) and `after` once the object is made (their temporaries' ends).
    bool shared_static_object(const std::string& symbol, const Type& type, std::vector<Node> args, bool shared,
                              std::vector<Node> before = {}, std::vector<Node> after = {}) {
        Global g;
        g.name = symbol;
        g.type = type;
        g.bss = true;
        g.is_static = !shared;
        g.comdat = shared;
        globals.push_back(g);
        const size_t init_from = init_body.kids.size();
        const size_t objs_from = global_objs.size();
        add_init_stmts(std::move(before));
        if (args.size() == 1 && class_prvalue(type, args[0])) {
            // A value of the class that is not an object (a call, `std::string("pal") + "ette"`): it is made in place
            // ([dcl.init] 17.6.1), and only the destructor is registered, as for `C g = f();` at namespace scope.
            std::vector<DynLeaf> one(1);
            one[0].type = type;
            one[0].value = std::move(args[0]);
            add_init_stmts(dyn_leaf_stmts(symbol, type, &one));
            if (obj_needs_dtor(type)) {
                GlobalObj go;
                go.name = symbol;
                go.sid = type.struct_id;
                global_objs.push_back(std::move(go));
            }
        } else if (!register_global_object(symbol, type, std::move(args))) {
            return false;
        }
        add_init_stmts(std::move(after));
        if (shared) {
            guard_inline_init(init_from, symbol);
            for (size_t i = objs_from; i < global_objs.size(); ++i)
                if (global_objs[i].name == symbol) global_objs[i].guard = symbol + "_guard";
        }
        return true;
    }
    void add_init_stmts(std::vector<Node> stmts) {
        if (stmts.empty()) return;
        init_body.kind = Node::Block;
        for (Node& n : stmts) init_body.kids.push_back(std::move(n));
        init_used = true;
    }

    // The constructor calls of the global objects, in declaration order, go into __okay_init; the
    // destructors (globals, then static locals, latest first) into __okay_fini. main (or entry)
    // calls them. Written from ISO/IEC 14882 [basic.start.init] and [basic.start.term].
    bool register_global_object(const std::string& name, const Type& type, std::vector<Node> args,
                                Node* array_init = nullptr) {
        std::vector<Local>* saved_locals = cur_locals;
        const int saved_depth = scope_depth;
        cur_locals = &init_locals;
        scope_depth = 0;
        const int sid = type.struct_id;
        bool ok = true;
        if (array_init != nullptr && ok) {
            std::vector<Node> calls;
            ok = array_init_calls(name, type, *array_init, &calls);
            if (ok) {
                for (Node& c : calls) init_body.kids.push_back(std::move(c));
                init_body.kind = Node::Block;
                init_used = true;
            }
        } else if (obj_needs_ctor(type)) {
            Node call;
            if (type.is_array()) {
                if (!args.empty()) {
                    error = "a global array of objects takes no arguments";
                    ok = false;
                } else {
                    ok = element_loop(name, type.array_len, false, sid, "<ctor>", &call);
                }
            } else {
                ok = special_call(sid, "<ctor>", node_addr(node_name(name)), std::move(args), &call);
            }
            if (ok) {
                if (init_body.kind != Node::Block) init_body.kind = Node::Block;
                init_body.kids.push_back(std::move(call));
                init_used = true;
            }
        }
        cur_locals = saved_locals;
        scope_depth = saved_depth;
        if (ok && obj_needs_dtor(type)) {
            GlobalObj g;
            g.name = name;
            g.sid = sid;
            g.count = type.is_array() ? type.array_len : 0;
            global_objs.push_back(std::move(g));
        }
        return ok;
    }

    // Wraps every return of fn so that __okay_fini runs after the value is computed.
    // `inline` was written in the declaration that starts at token `begin` and is being read (the word itself is dropped
    // from the tokens; the token after it is marked). An out-of-class member definition written inline ([dcl.inline] 6,
    // `inline string_view::string_view(const string&)` in <string>) is an inline function: an internal symbol in each file
    // that includes it, as a member defined in its class (Round 35: two objects that both included <string> could not be
    // linked together, "duplicate symbol ??0string_view@@QEAA@AEBVstring@@@Z").
    bool written_inline(size_t begin) const {
        for (size_t k = begin; k < at && k < tokens.size(); ++k)
            if (tokens[k].inl) return true;
        return false;
    }
    void rewrite_returns(Node& n, FuncDecl& fn, const std::vector<const char*>& fini_names) {
        if (n.kind == Node::Return) {
            Node call_stmt;
            call_stmt.kind = Node::Block;
            for (const char* fini_name : fini_names) {
                Node call;
                call.kind = Node::Call;
                call.text = fini_name;
                Node one;
                one.kind = Node::ExprStmt;
                one.kids.push_back(std::move(call));
                call_stmt.kids.push_back(std::move(one));
            }
            Node block;
            block.kind = Node::Block;
            block.line = n.line;
            if (!n.kids.empty()) {
                Local hidden;
                hidden.name = "__rv" + std::to_string(rv_count++);
                hidden.type = fn.ret;
                const int saved_depth = scope_depth;
                scope_depth = 0;
                place_local(&fn.locals, hidden);
                scope_depth = saved_depth;
                Node assign;
                assign.kind = Node::Assign;
                assign.op = TAssign;
                assign.number = 1;
                assign.kids.push_back(node_name(hidden.name));
                assign.kids.push_back(std::move(n.kids[0]));
                Node assign_stmt;
                assign_stmt.kind = Node::ExprStmt;
                assign_stmt.kids.push_back(std::move(assign));
                block.kids.push_back(std::move(assign_stmt));
                block.kids.push_back(std::move(call_stmt));
                Node ret;
                ret.kind = Node::Return;
                ret.kids.push_back(node_name(hidden.name));
                block.kids.push_back(std::move(ret));
            } else {
                block.kids.push_back(std::move(call_stmt));
                Node ret;
                ret.kind = Node::Return;
                block.kids.push_back(std::move(ret));
            }
            n = std::move(block);
            return;
        }
        for (Node& kid : n.kids) rewrite_returns(kid, fn, fini_names);
    }

    // A member function that is declared in its class and defined in another file (the engine's Sha512::Update): a call of
    // it needs the function's signature and an undefined symbol with its decorated name for the linker to find.
    void declare_external_methods() {
        for (size_t sid = 0; sid < structs.size(); ++sid) {
            for (size_t mi = 0; mi < structs[sid].methods.size(); ++mi) {
                const Method& m = structs[sid].methods[mi];
                if (m.has_body || m.pure || m.implicit || m.owner != static_cast<int>(sid) || m.qname.empty()) continue;
                bool known = false;
                for (const FuncDecl& f : funcs)
                    if (f.name == m.qname) known = true;
                if (known) continue;
                FuncDecl fn;
                fn.name = m.qname;
                fn.symbol = m.symbol;
                fn.ret = m.ret;
                Type self_ptr;
                self_ptr.base = 3;
                self_ptr.struct_id = static_cast<int>(sid);
                self_ptr.pointers = 1;
                if (!m.is_static) {
                    fn.params.push_back(self_ptr);
                    fn.param_names.push_back("this");
                    fn.member = true;
                }
                for (size_t i = 0; i < m.params.size(); ++i) {
                    fn.params.push_back(m.params[i]);
                    fn.param_names.push_back(std::string());
                }
                finish_signature(&fn);
                fn.defined = false;
                funcs.push_back(std::move(fn));
            }
        }
    }

    bool finish_program() {
        {
            // Instances still waiting for a class that was declared and never defined in this file: their members are
            // read now (one that needs the class's members is left out, as before; Round 39).
            for (int round = 0; round < 64 && !deferred_insts.empty(); ++round) {
                const std::vector<DeferredInst> batch = std::move(deferred_insts);
                deferred_insts.clear();
                for (const DeferredInst& d : batch)
                    if (!define_deferred_inst(d)) return false;
            }
        }
        // A template instance's function that calls one of them is not made either (vector<pair<K, V>>::resize when
        // pair<K, V>() cannot be); any other function that calls one is an error.
        for (bool changed = !unusable_members.empty(); changed;) {
            changed = false;
            for (size_t i = 0; i < funcs.size(); ++i) {
                std::string which;
                if (!funcs[i].defined || funcs[i].symbol.find("?$") == std::string::npos ||
                    !find_unusable_call(funcs[i].body, &which))
                    continue;
                unusable_members[funcs[i].name] = unusable_members[which];
                funcs.erase(funcs.begin() + static_cast<std::ptrdiff_t>(i));
                --i;
                changed = true;
            }
        }
        for (const FuncDecl& f : funcs) {
            std::string which;
            if (f.defined && find_unusable_call(f.body, &which)) {
                error = which + " (called in " + f.name + ") cannot be made for these template arguments: " + unusable_members[which];
                return false;
            }
        }
        {
            // static int f(int); ... static int f(int p) { ... }: the declaration and the definition are one function
            // ([basic.link]); a declaration left beside an internal definition would ask the linker for an external f.
            // The linkage of the first declaration holds for the definition ([dcl.stc] 4).
            for (size_t i = 0; i < funcs.size(); ++i) {
                if (funcs[i].defined) continue;
                for (FuncDecl& d : funcs) {
                    if (!d.defined || d.name != funcs[i].name || d.symbol != funcs[i].symbol) continue;
                    if (funcs[i].is_static) d.is_static = true;
                    funcs[i].name.clear();  // marked for removal
                    break;
                }
            }
            funcs.erase(std::remove_if(funcs.begin(), funcs.end(), [](const FuncDecl& f) { return f.name.empty(); }),
                        funcs.end());
        }
        declare_external_methods();
        for (const Thunk& t : thunks) {
            FuncDecl fn;
            fn.name = t.symbol;
            fn.symbol = t.symbol;
            fn.defined = true;
            fn.is_static = true;
            fn.thunk_target = t.target;
            fn.thunk_adj = t.adj;
            fn.thunk_vslot = t.vslot;
            fn.thunk_vptr = t.vptr;
            funcs.push_back(std::move(fn));
        }
        // What a header can make in every file that includes it has an internal symbol here (each file keeps its own copy,
        // so two files can both use vector<int> or the same inline function): template instances and virtual tables.
        // A template instance is told by its decorated name: a template-id in the qualified name, before the first "@@"
        // (`??$make_unique@...`, `?get@?$Box@H@@...`). Round 36: before, any "?$" counted, also in a parameter's type, so
        // `CommandLine::Parse(const std::vector<std::string>&)` (`...@@QEAA_NAEBV?$vector@...`) became internal and
        // another object could not call it ("undefined symbol").
        auto template_instance = [](const std::string& sym) {
            const size_t end = sym.find("@@");
            return sym.compare(0, 1, "?") == 0 && sym.substr(0, end).find("?$") != std::string::npos;
        };
        for (FuncDecl& f : funcs)
            if (f.defined && template_instance(f.symbol)) f.is_static = true;
        for (Global& g : globals)
            if (!g.comdat && (g.vtable || template_instance(g.name))) g.is_static = true;
        for (GlobalObj& g : static_objs) global_objs.push_back(std::move(g));
        static_objs.clear();
        // The start-up tables (Round 35; PE/COFF "Grouped Sections"). A file without main (or entry) puts the address of
        // its start-up function in .CRT$XCU and of its end function in .CRT$XTU; okay-ms's runtime (runtime/startup.c)
        // runs them before main and after it, through its markers .CRT$XCA, .CRT$XCZ, .CRT$XTA and .CRT$XTZ (the linker
        // puts every file's entries between them). The file with main runs its own two functions from main, as before.
        // thread_local objects of class type go into .CRT$XDU and .okaytd$U in every file (see kThreadLocalText).
        static const std::pair<const char*, const char*> kMarkers[] = {
            {"__okay_xc_a", ".CRT$XCA"}, {"__okay_xc_z", ".CRT$XCZ"}, {"__okay_xd_a", ".CRT$XDA"},
            {"__okay_xd_z", ".CRT$XDZ"}, {"__okay_xt_a", ".CRT$XTA"}, {"__okay_xt_z", ".CRT$XTZ"},
            {"__okay_td_a", ".okaytd$A"}, {"__okay_td_z", ".okaytd$Z"}};
        for (Global& g : globals)
            for (const auto& m : kMarkers)
                if (g.name == m.first && !g.external) {
                    g.section = m.second;
                    g.bss = false;
                    g.init_bytes.assign(8, 0);
                }
        auto find_start = [&]() -> FuncDecl* {
            for (FuncDecl& fn : funcs)
                if (fn.name == "main" && fn.defined) return &fn;
            for (FuncDecl& fn : funcs)
                if (fn.name == "entry" && fn.defined) return &fn;
            return nullptr;
        };
        bool tls_text = false;  // the thread_local text was added to this file (it has main)
        for (const FuncDecl& fn : funcs)
            if (fn.name == "__okay_run_td" && fn.defined) tls_text = true;
        const bool has_start = find_start() != nullptr;
        const bool need_fini = !global_objs.empty();
        const bool need_tls_fini = !tls_objs.empty();
        auto make_fn = [&](const std::string& name, Node body, std::vector<Local> locals) {
            FuncDecl fn;
            fn.name = name;
            fn.ret.base = 0;
            finish_signature(&fn);
            fn.body = std::move(body);
            fn.locals = std::move(locals);
            fn.defined = true;
            // Reached through a table or a call in this file only (each file has its own).
            fn.is_static = true;
            funcs.push_back(std::move(fn));
            return funcs.back().symbol.empty() ? funcs.back().name : funcs.back().symbol;
        };
        // One table entry: an 8-byte pointer to fn in a section of its own.
        auto table_entry = [&](const std::string& gname, const char* section, const std::string& fn) {
            Global g;
            g.name = gname;
            g.type.base = 0;
            g.type.pointers = 1;
            g.is_static = true;
            g.bss = false;
            g.init_bytes.assign(8, 0);
            g.addr_relocs.push_back({0, fn});
            g.section = section;
            globals.push_back(std::move(g));
        };
        // The destructors of objs, latest first, as the body of one function ([basic.start.term] 1, 3).
        auto make_fini = [&](const std::vector<GlobalObj>& objs, const std::string& name, std::string* symbol) {
            std::vector<Local> fini_locals;
            std::vector<Local>* saved_locals = cur_locals;
            const int saved_depth = scope_depth;
            cur_locals = &fini_locals;
            scope_depth = 0;
            Node body;
            body.kind = Node::Block;
            for (size_t i = objs.size(); i-- > 0;) {
                const GlobalObj& g = objs[i];
                Node call;
                if (g.count > 0) {
                    if (!element_loop(g.name, g.count, true, g.sid, "<dtor>", &call)) return false;
                } else if (!special_call(g.sid, "<dtor>", node_addr(node_name(g.name)), {}, &call)) {
                    return false;
                }
                if (!g.guard.empty()) {
                    // The flag is cleared before the destructor runs (Round 38): a shared static local or inline
                    // variable (COMDAT, one object for the program) is in every file's list, and only the first
                    // file's __okay_fini destroys it. Before, each file that used it destroyed it again.
                    Node clear;
                    clear.kind = Node::Assign;
                    clear.op = TAssign;
                    clear.kids.push_back(node_name(g.guard));
                    clear.kids.push_back(int_node(0));
                    Node clear_stmt;
                    clear_stmt.kind = Node::ExprStmt;
                    clear_stmt.kids.push_back(std::move(clear));
                    Node then_block;
                    then_block.kind = Node::Block;
                    then_block.kids.push_back(std::move(clear_stmt));
                    then_block.kids.push_back(std::move(call));
                    Node test;
                    test.kind = Node::If;
                    test.kids.push_back(node_name(g.guard));
                    test.kids.push_back(std::move(then_block));
                    call = std::move(test);
                }
                body.kids.push_back(std::move(call));
            }
            cur_locals = saved_locals;
            scope_depth = saved_depth;
            *symbol = make_fn(name, std::move(body), std::move(fini_locals));
            return true;
        };
        if (tls_used) {
            tls_body.kind = Node::Block;
            table_entry("__okay_xdu", ".CRT$XDU", make_fn("__okay_tls_init", std::move(tls_body), tls_locals));
        }
        if (need_tls_fini) {
            std::string sym;
            if (!make_fini(tls_objs, "__okay_tls_fini", &sym)) return false;
            table_entry("__okay_tdu", ".okaytd$U", sym);
        }
        if (!init_used && !need_fini && !tls_text) return true;
        if (init_used) {
            init_body.kind = Node::Block;
            const std::string sym = make_fn("__okay_init", std::move(init_body), init_locals);
            if (!has_start) table_entry("__okay_xcu", ".CRT$XCU", sym);
        }
        if (need_fini) {
            std::string sym;
            if (!make_fini(global_objs, "__okay_fini", &sym)) return false;
            if (!has_start) table_entry("__okay_xtu", ".CRT$XTU", sym);
        }
        // Found after make_fn (which may have moved the functions).
        FuncDecl* start = find_start();
        if (start == nullptr) return true;
        // main runs its file's start-up function first, and at each return and at its end the destructors of its
        // thread's thread_local objects, then its file's end function ([basic.start.term] 1: thread_locals first).
        std::vector<const char*> at_end;
        if (tls_text) at_end.push_back("__okay_run_td");
        if (need_fini) at_end.push_back("__okay_fini");
        if (!at_end.empty()) {
            rewrite_returns(start->body, *start, at_end);
            for (const char* name : at_end) {
                Node call;
                call.kind = Node::Call;
                call.text = name;
                Node call_stmt;
                call_stmt.kind = Node::ExprStmt;
                call_stmt.kids.push_back(std::move(call));
                start->body.kids.push_back(std::move(call_stmt));
            }
        }
        if (init_used) {
            Node call;
            call.kind = Node::Call;
            call.text = "__okay_init";
            Node call_stmt;
            call_stmt.kind = Node::ExprStmt;
            call_stmt.kids.push_back(std::move(call));
            start->body.kids.insert(start->body.kids.begin(), std::move(call_stmt));
        }
        return true;
    }

    // A friend function defined in its class ([class.friend] 6, a "hidden friend": friend bool operator==(S a, S b)
    // { ... }) is a function of the namespace around the class. Its tokens are moved to just after the outermost
    // enclosing class (`};`), marked inline, and read there as any namespace-scope function. Own simplifications: one in a
    // class template (or a class inside one) stays where it is and is not supported; a type nested in the class must be
    // named with its class.
    void hoist_friend_functions() {
        // From the last friend to the first (Round 31): each is put right after its class, so the earlier ones end up
        // in front of the later ones, in the order they were written; a later friend's body may call an earlier one
        // (operator!= calling operator==). Read first to last, the second was put in front of the first, and the call
        // found no function.
        for (size_t i = tokens.size(); i-- > 0;) {
            if (!(tokens[i].kind == TIdent && tokens[i].text == "friend")) continue;
            // The declaration: to the first ';' or '{' at this level; a function body follows a ')' (or `const`).
            size_t k = i + 1;
            int paren = 0;
            while (k < tokens.size() && tokens[k].kind != TEnd) {
                if (tokens[k].kind == TLParen) ++paren;
                else if (tokens[k].kind == TRParen) --paren;
                else if (paren == 0 && (tokens[k].kind == TSemi || tokens[k].kind == TLBrace)) break;
                ++k;
            }
            if (k >= tokens.size() || tokens[k].kind != TLBrace || k == i + 1) continue;
            if (!(tokens[k - 1].kind == TRParen || tokens[k - 1].kind == TConst)) continue;  // friend class X { ...: no
            size_t body_end = k;
            for (int depth = 0; body_end < tokens.size() && tokens[body_end].kind != TEnd; ++body_end) {
                if (tokens[body_end].kind == TLBrace) ++depth;
                else if (tokens[body_end].kind == TRBrace && --depth == 0) break;
            }
            if (body_end >= tokens.size() || tokens[body_end].kind != TRBrace) continue;
            // The braces open around the friend: for each, whether it is a class body and whether a template is in front.
            std::vector<std::pair<size_t, bool>> open;  // (index of '{', class body)
            bool in_template = false;
            for (size_t q = 0; q < i; ++q) {
                if (tokens[q].kind == TLBrace) {
                    // A class body: `struct|class|union Name [final] [: bases] {` (the head goes back to the keyword).
                    bool cls = false;
                    size_t h = q;
                    int angle = 0;
                    while (h > 0) {
                        --h;
                        const Tok hk = tokens[h].kind;
                        if (hk == TGt) ++angle;
                        else if (hk == TLt) --angle;
                        if (angle > 0) continue;
                        if (hk == TStruct || hk == TUnion) {
                            cls = true;
                            break;
                        }
                        if (hk == TSemi || hk == TLBrace || hk == TRBrace || hk == TRParen || hk == TAssign ||
                            hk == TNamespace)
                            break;
                    }
                    open.push_back({q, cls});
                } else if (tokens[q].kind == TRBrace && !open.empty()) {
                    open.pop_back();
                }
            }
            size_t outer_class = 0;
            bool found = false;
            for (const auto& o : open)
                if (o.second) {
                    outer_class = o.first;
                    found = true;
                    break;
                }
            if (!found) continue;
            // A template in front of the outermost class (template <...> struct X {): not moved.
            for (size_t h = outer_class; h > 0 && !in_template;) {
                --h;
                if (tokens[h].kind == TSemi || tokens[h].kind == TLBrace || tokens[h].kind == TRBrace) break;
                if (tokens[h].kind == TIdent && tokens[h].text == "template") in_template = true;
            }
            if (in_template) continue;
            size_t class_end = outer_class;
            for (int depth = 0; class_end < tokens.size() && tokens[class_end].kind != TEnd; ++class_end) {
                if (tokens[class_end].kind == TLBrace) ++depth;
                else if (tokens[class_end].kind == TRBrace && --depth == 0) break;
            }
            if (class_end + 1 >= tokens.size() || tokens[class_end + 1].kind != TSemi) continue;
            std::vector<Token> fn(tokens.begin() + static_cast<std::ptrdiff_t>(i + 1),
                                  tokens.begin() + static_cast<std::ptrdiff_t>(body_end + 1));
            if (!fn.empty()) fn.front().inl = true;
            const size_t insert_at = class_end + 2;
            tokens.insert(tokens.begin() + static_cast<std::ptrdiff_t>(insert_at), fn.begin(), fn.end());
            tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.begin() + static_cast<std::ptrdiff_t>(body_end + 1));
        }
    }

    bool parse() {
        hoist_friend_functions();
        collapse_operators();
        expand_alias_templates();
        lower_cxx_spellings();
        expand_namespace_aliases();
        open_qualified_namespace_definitions();
        strip_namespace_qualifiers();
        // Room for the call operators of generic lambdas, which are added after the end (parse_lambda): the vector must
        // not move while it is read.
        tokens.reserve(tokens.size() + tokens.size() / 2 + 4096);
        for (const Token& t : tokens)
            if (t.kind == TIdent && (t.text == "try" || t.text == "throw")) eh_ = true;
        while (!is(TEnd)) {
            if (!ns_open.empty() && accept(TRBrace)) {
                for (size_t n = 0; n < ns_open.back(); ++n) ns_parts.pop_back();
                ns_open.pop_back();
                if (!ns_is_c.empty()) {
                    if (ns_is_c.back()) --c_linkage;
                    ns_is_c.pop_back();
                }
                if (!ns_is_anon.empty()) {
                    if (ns_is_anon.back()) --anon_depth;
                    ns_is_anon.pop_back();
                }
                update_ns();
                continue;
            }
            if (is(TIdent) && cur().text == "extern" && at + 1 < tokens.size() && tokens[at + 1].kind != TString) {
                // extern T name; ([dcl.stc] 5): a declaration of a variable defined elsewhere (or of a function, where it
                // changes nothing). The next declaration reads it (extern_decl_).
                next();
                extern_decl_ = true;
                continue;
            }
            if (is(TIdent) && cur().text == "extern" && at + 1 < tokens.size() && tokens[at + 1].kind == TString) {
                // extern "C" { ... } and extern "C" declaration ([dcl.link]).
                const bool c_lang = tokens[at + 1].text == "C";
                next();
                next();
                if (is(TLBrace)) {
                    next();
                    ns_open.push_back(0);
                    ns_is_c.push_back(c_lang);
                    ns_is_anon.push_back(false);
                    if (c_lang) ++c_linkage;
                } else if (c_lang) {
                    ++c_linkage;
                    c_single = true;
                }
                continue;
            }
            if (is(TNamespace)) {
                const bool inline_ns = cur().inl;  // inline namespace X { } ([namespace.def] 5)
                next();
                size_t pushed = 0;
                if (is(TIdent)) {
                    do {  // namespace a::b { } ([namespace.def])
                        if (!is(TIdent)) {
                            error = "expected a namespace name";
                            return false;
                        }
                        ns_parts.push_back(cur().text);
                        ++pushed;
                        next();
                    } while (accept(TColonColon));
                }
                if (!expect(TLBrace, "'{'")) return false;
                ns_open.push_back(pushed);
                ns_is_c.push_back(false);
                ns_is_anon.push_back(pushed == 0);
                if (pushed == 0) ++anon_depth;
                update_ns();
                // The members of an inline namespace are members of the namespace around it too: its functions can be
                // called by their bare names, as after a using-directive (Round 29; StringId.hpp's literals).
                if (inline_ns && pushed > 0) using_namespaces.push_back(current_ns);
                continue;
            }
            if (is(TIdent) && cur().text == "template" && at + 1 < tokens.size() && tokens[at + 1].kind == TLt) {
                if (!parse_template_decl()) return false;
                continue;
            }
            if (is(TIdent) && cur().text == "template" && at + 1 < tokens.size() &&
                tokens[at + 1].kind == TStruct) {
                // template class X<A>; an explicit instantiation definition ([temp.explicit]; Round 36,
                // OkayScriptVM.cpp's `template class okayscript::BasicRuntime<okay::vs::VsValue>;`): the class is made
                // here, with its member functions, as when it is first named. Own difference: members written in the
                // class stay internal symbols of this file (as for every template instance in okay-ms).
                next();
                next();
                Type inst;
                bool imp = false;
                bool exp = false;
                if (!parse_type(&inst, &imp, &exp)) return false;
                if (!expect(TSemi, "';'")) return false;
                continue;
            }
            if (explicit_member_def_ahead()) {
                if (!parse_template_decl(true)) return false;
                continue;
            }
            bool is_typedef = false;
            bool is_static = false;
            bool is_const = false;
            const size_t decl_begin = at;
            pending_tls = false;
            while (is(TTypedef) || is(TStatic) || is(TConst)) {
                if (accept(TTypedef)) is_typedef = true;
                else if (accept(TStatic)) is_static = true;
                else if (accept(TConst)) is_const = true;
            }
            const bool decl_tls = take_tls();
            bool imported = false;
            bool exported = false;
            Type type;
            if (!parse_type(&type, &imported, &exported)) return false;
            if (!is_typedef && type.deduce == 1 && !deduce_global_auto(&type)) return false;
            {
                // T* C::f() and `const char* const* C::f()` (Round 37, Mcp.cpp's McpServer::SupportedVersions): the
                // stars, and the const after a star, of a member function's result written outside the class. The
                // result type is the one the class declared.
                size_t k = at;
                int stars = 0;
                while (k < tokens.size() && (tokens[k].kind == TStar || (stars > 0 && tokens[k].kind == TConst))) {
                    if (tokens[k].kind == TStar) ++stars;
                    ++k;
                }
                if (!is_typedef && stars > 0 && k + 1 < tokens.size() && tokens[k].kind == TIdent &&
                    tokens[k + 1].kind == TColonColon) {
                    type.pointers += stars;
                    at = k;
                }
            }
            if (!is_typedef && (is(TAmp) || is(TAndAnd)) && at + 2 < tokens.size() && tokens[at + 1].kind == TIdent &&
                tokens[at + 2].kind == TColonColon && class_name_at(at + 1)) {
                // R& C::f() { ... }: a member function returning a reference, defined outside its class (the result type
                // is the one declared in the class).
                type.is_ref = true;
                next();
            }
            if (!is_typedef && type.base == 3 && type.pointers == 0 && !type.is_ref && type.struct_id >= 0 && is(TColonColon) &&
                at + 3 < tokens.size() &&
                ((tokens[at + 1].kind == TIdent && tokens[at + 2].kind == TLParen) ||
                 (tokens[at + 1].kind == TTilde && tokens[at + 2].kind == TIdent && tokens[at + 3].kind == TLParen))) {
                // C::C(args) : members { ... } and C::~C() { ... }: a constructor or destructor declared in the
                // class and defined here.
                const int sid = type.struct_id;
                next();
                const bool is_dtor = accept(TTilde);
                if (cur().text != structs[static_cast<size_t>(sid)].name &&
                    cur().text != (structs[static_cast<size_t>(sid)].tmpl.empty() ? std::string() : structs[static_cast<size_t>(sid)].tmpl)) {
                    error = "expected the class name after ::";
                    return false;
                }
                next();
                next();
                Declarator decl;
                // The class's member types are names in the parameter list ([basic.scope.class]; Round 36,
                // GpuTimer.cpp's `CpuFenceGpuTimer::CpuFenceGpuTimer(Fence fence, Clock clock)`), as for a member
                // function defined outside the class.
                const TdefSaves ctor_names = bind_class_tdefs(sid);
                open_structs.push_back(sid);
                const bool ctor_params_ok = parse_param_list(&decl);
                open_structs.pop_back();
                unbind_class_tdefs(ctor_names);
                if (!ctor_params_ok) return false;
                StructDef& owner = structs[static_cast<size_t>(sid)];
                size_t mi = owner.methods.size();
                for (size_t i = 0; i < owner.methods.size(); ++i) {
                    const Method& cand = owner.methods[i];
                    if (cand.name != (is_dtor ? "<dtor>" : "<ctor>") || cand.owner != sid || cand.has_body ||
                        cand.params.size() != decl.params.size())
                        continue;
                    bool same = true;
                    for (size_t k = 0; k < cand.params.size(); ++k)
                        if (!same_shape(cand.params[k], decl.params[k])) same = false;
                    if (same) mi = i;
                }
                if (mi == owner.methods.size()) {
                    error = std::string("no matching ") + (is_dtor ? "destructor" : "constructor") + " declared in the class";
                    return false;
                }
                if (is(TAssign) && at + 2 < tokens.size() && tokens[at + 1].kind == TDefault &&
                    tokens[at + 2].kind == TSemi) {
                    // C::~C() = default; and C::C() = default; outside the class ([dcl.fct.def.default] 5): the body the
                    // compiler would have made (bases and members), defined here (Round 29; ClockCheck.cpp with a
                    // unique_ptr to an incomplete class).
                    Method& dm = owner.methods[mi];
                    dm.has_body = true;
                    dm.out_of_class = true;
                    dm.implicit = true;
                    dm.implicit_copy = !is_dtor && dm.params.size() == 1 && is_copy_param(dm, sid);
                    dm.body_at = 1;
                    dm.param_names = decl.param_names;
                    if (dm.implicit_copy) dm.param_names = {"__o"};
                    next();
                    next();
                    next();
                    const size_t resume = at;
                    if (!define_method(sid, mi)) return false;
                    at = resume;
                    continue;
                }
                owner.methods[mi].has_body = true;
                owner.methods[mi].out_of_class = !written_inline(decl_begin);
                owner.methods[mi].body_at = at;
                owner.methods[mi].param_names = decl.param_names;
                skip_mem_initializers();
                if (!is(TLBrace)) {
                    error = "expected a constructor body";
                    return false;
                }
                if (!skip_body()) return false;
                const size_t resume = at;
                if (!define_method(sid, mi)) return false;
                at = resume;
                continue;
            }
            if (!is_typedef && is(TIdent) && at + 3 < tokens.size() && tokens[at + 1].kind == TColonColon &&
                class_name_at(at)) {
                // int C::f(int x) { ... } for a function declared in class C.
                int sid = find_struct(cur().text);
                next();
                next();
                // void Outer::Inner::f() { ... }: a member of a class nested in C ([class.nest] 3; Round 30,
                // RoomReverb::Ring::Resize in SpatialFx.cpp).
                while (is(TIdent) && at + 2 < tokens.size() && tokens[at + 1].kind == TColonColon &&
                       (tokens[at + 2].kind == TIdent || tokens[at + 2].kind == TTilde)) {
                    int nested = -1;
                    for (size_t k = 0; k < structs.size(); ++k)
                        if (structs[k].name == cur().text && structs[k].parent == sid && !structs[k].incomplete)
                            nested = static_cast<int>(k);
                    if (nested < 0) break;
                    sid = nested;
                    next();
                    next();
                }
                if (!is(TIdent)) {
                    error = "expected a member function name";
                    return false;
                }
                std::string mname = cur().text;
                if (mname.compare(0, 14, "operator conv:") == 0) {
                    // The definition of an `explicit` conversion function outside its class: the class's declaration
                    // carries the mark (lower_cxx_spellings), the definition does not repeat `explicit`.
                    const std::string marked = "operator conv:explicit:" + mname.substr(14);
                    for (const Method& em : structs[static_cast<size_t>(sid)].methods)
                        if (em.name == marked) mname = marked;
                }
                next();
                if (!is(TLParen)) {
                    // int P::n = 7; the definition of a static data member.
                    auto sm = structs[static_cast<size_t>(sid)].statics.find(mname);
                    if (sm == structs[static_cast<size_t>(sid)].statics.end()) {
                        error = "no static member " + mname + " in the class";
                        return false;
                    }
                    // This is the member's definition ([class.static.data] 3): the symbol is defined in this file.
                    if (!sm->second.has_const)
                        for (Global& g : globals)
                            if (g.name == sm->second.symbol) g.external = false;
                    // T C::a[N] = {...}; an array member: the bounds were given in the class ([class.static.data] 3;
                    // Round 36, Input.cpp's `Input::s_padFamily[Input::kMaxGamepads] = {};`), so they are passed over.
                    while (is(TLBrack)) {
                        int depth = 0;
                        do {
                            if (is(TLBrack)) ++depth;
                            else if (is(TRBrack)) --depth;
                            next();
                        } while (depth > 0 && !is(TEnd));
                    }
                    Node sinit;
                    bool has_init = false;
                    if (is(TLBrace) && !sm->second.has_const && obj_needs_ctor(sm->second.type)) {
                        // inline const V V::Zero {0, 0}; the braces are the constructor's arguments.
                        next();
                        std::vector<Node> sargs;
                        if (!is(TRBrace)) {
                            do {
                                Node a;
                                if (!parse_expr(1, &a)) return false;
                                sargs.push_back(std::move(a));
                            } while (accept(TComma));
                        }
                        if (!expect(TRBrace, "'}'") || !expect(TSemi, "';'")) return false;
                        if (!static_member_object(sm->second.symbol, sm->second.type, std::move(sargs), decl_begin))
                            return false;
                        continue;
                    }
                    if (accept(TAssign) || is(TLBrace)) {
                        if (!parse_init(&sinit)) return false;
                        has_init = true;
                    }
                    if (!expect(TSemi, "';'")) return false;
                    if (sm->second.has_const) continue;  // const P::k; the value is already known
                    if (!has_init && obj_needs_ctor(sm->second.type) && !sm->second.type.is_array()) {
                        // std::string C::name; : the default constructor runs at startup.
                        if (!static_member_object(sm->second.symbol, sm->second.type, {}, decl_begin)) return false;
                        continue;
                    }
                    if (has_init && obj_needs_ctor(sm->second.type) && !sm->second.type.is_array() &&
                        !(sinit.kind == Node::Block && sinit.text == "init")) {
                        // std::string C::name = "x"; : a constructor with that value.
                        std::vector<Node> sargs;
                        sargs.push_back(std::move(sinit));
                        if (!static_member_object(sm->second.symbol, sm->second.type, std::move(sargs), decl_begin))
                            return false;
                        continue;
                    }
                    std::vector<DynLeaf> leaves;
                    Type gtype;
                    const bool shared = written_inline(decl_begin);
                    for (Global& g : globals)
                        if (g.name == sm->second.symbol && (has_init || shared)) {
                            if (has_init) {
                                g.bss = false;
                                g.init_bytes.clear();
                                gtype = g.type;
                                if (!flatten_dyn(g.type, sinit, &g, &leaves)) return false;
                            }
                            if (shared) {
                                // `inline T C::m = v;` (Log.hpp's `inline Log::Level Log::minLevel = ...`, included by
                                // many files; Round 41, before "duplicate symbol ?minLevel@Log@@2W4Level@@A"): one
                                // object in the program when the value is a constant (COMDAT), one per file when it is
                                // computed at startup, as for an inline variable ([dcl.inline] 6, Round 37).
                                g.comdat = leaves.empty();
                                g.is_static = !leaves.empty();
                            }
                        }
                    add_init_stmts(dyn_leaf_stmts(sm->second.symbol, gtype, &leaves));
                    continue;
                }
                next();
                Declarator decl;
                // The class's nested classes are names in the parameter list too ([basic.scope.class] 1; Round 38,
                // TimerDebug.cpp's `TimerDebug::Capture(const Scheduler&, const Options&)` took Scheduler::Options for
                // Options and so defined the other overload).
                const TdefSaves class_names = bind_class_tdefs(sid);
                open_structs.push_back(sid);
                const bool params_ok = parse_param_list(&decl);
                open_structs.pop_back();
                unbind_class_tdefs(class_names);
                if (!params_ok) return false;
                const bool def_const = accept(TConst);
                const Method* found = nullptr;
                {
                    const std::string def_sig = param_sig(decl.params);
                    for (const Method& cand : structs[static_cast<size_t>(sid)].methods)
                        if (cand.name == mname && cand.owner == sid && !cand.has_body && cand.is_const == def_const &&
                            param_sig(cand.params) == def_sig)
                            found = &cand;
                    if (found == nullptr)
                        for (const Method& cand : structs[static_cast<size_t>(sid)].methods)
                            if (cand.name == mname && cand.owner == sid && !cand.has_body &&
                                cand.params.size() == decl.params.size())
                                found = &cand;
                    if (found == nullptr) found = find_method(sid, mname, decl.params.size());
                }
                if (found == nullptr || found->owner != sid) {
                    error = "no member function " + mname + " in the class";
                    return false;
                }
                size_t mi = 0;
                StructDef& owner = structs[static_cast<size_t>(sid)];
                for (size_t i = 0; i < owner.methods.size(); ++i)
                    if (&owner.methods[i] == found) mi = i;
                if (owner.methods[mi].has_body) {
                    error = "member function " + mname + " is defined twice";
                    return false;
                }
                if (mname == "operator=" && is(TAssign) && at + 2 < tokens.size() && tokens[at + 1].kind == TDefault &&
                    tokens[at + 2].kind == TSemi) {
                    // C& C::operator=(C&&) noexcept = default; outside the class ([dcl.fct.def.default] 5; Round 36,
                    // WavDecoder.cpp): the assignment the compiler makes, as for `= default` in the class: the method is
                    // marked implicit, so an assignment copies member by member (operator_binary) and nothing calls it.
                    owner.methods[mi].implicit = true;
                    next();
                    next();
                    next();
                    continue;
                }
                owner.methods[mi].has_body = true;
                owner.methods[mi].out_of_class = !written_inline(decl_begin);
                owner.methods[mi].body_at = at;
                owner.methods[mi].param_names = decl.param_names;
                if (!skip_body()) return false;
                const size_t resume = at;
                if (!define_method(sid, mi)) return false;
                at = resume;
                continue;
            }
            if (!is_typedef && is(TSemi)) {
                next();
                continue;
            }
            Declarator decl;
            std::vector<Node> gargs;
            bool gctor_args = false;
            if (!is_typedef && (obj_needs_ctor(type) || obj_needs_dtor(type)) && is(TIdent) && at + 2 < tokens.size() &&
                tokens[at + 1].kind == TLParen) {
                const Tok after = tokens[at + 2].kind;
                const bool type_start = after == TRParen || after == TInt || after == TVoid || after == TChar ||
                                        after == TUnsigned || after == TSigned || after == TLong || after == TShort ||
                                        after == TStruct || after == TUnion || after == TEnum || after == TFloat ||
                                        after == TDouble || after == TConst;
                // `Ease e`, `Vec3 v`, `const Name& n`: a type name and a parameter name are a parameter list.
                const bool named_type_start =
                    after == TIdent && at + 3 < tokens.size() &&
                    (tokens[at + 3].kind == TIdent ||
                     ((tokens[at + 3].kind == TAmp || tokens[at + 3].kind == TStar) && at + 4 < tokens.size() &&
                      tokens[at + 4].kind == TIdent &&
                      (typedefs.count(tokens[at + 2].text) > 0 || class_name_text(tokens[at + 2].text) ||
                       find_struct(tokens[at + 2].text) >= 0)));  // `Vec3 f(PlainStruct& s)` is a function too
                const bool template_type_start = after == TIdent && is_template_name_at(at + 2);  // `Foo(vector<int>& n)`
                // `Input::StickSettings StickWith(Input::StickSettings s, ...)` (Round 46, Input/PadRemap.cpp): a class
                // nested in a class, named with its class, starts a parameter too when a name, `&`, `&&`, `*`, `,` or
                // `)` follows it ([dcl.ambig.res] 1). Before, the declaration was read as an object made with
                // arguments ("expected '('").
                bool nested_type_start = false;
                if (after == TIdent && at + 5 < tokens.size() && tokens[at + 3].kind == TColonColon &&
                    tokens[at + 4].kind == TIdent) {
                    const Tok then = tokens[at + 5].kind;
                    const int outer = find_struct(tokens[at + 2].text);
                    if (outer >= 0 && (then == TIdent || then == TAmp || then == TAndAnd || then == TStar ||
                                       then == TComma || then == TRParen))
                        for (const StructDef& nested : structs)
                            if (nested.parent == outer && nested.name == tokens[at + 4].text) nested_type_start = true;
                }
                // `std::string Text(js::Runtime&, js::HostObj* h)`: a type name followed by `&`, `&&` or `*` and then `,`
                // or `)`, or by `,` or `)` itself, is an unnamed parameter ([dcl.ambig.res] 1: what can be a
                // declaration is one; Round 33, JavaScriptVM.cpp).
                const bool unnamed_param_start =
                    after == TIdent && at + 3 < tokens.size() &&
                    (typedefs.count(tokens[at + 2].text) > 0 || class_name_text(tokens[at + 2].text) ||
                     find_struct(tokens[at + 2].text) >= 0) &&
                    !local_visible(tokens[at + 2].text) &&
                    (((tokens[at + 3].kind == TAmp || tokens[at + 3].kind == TAndAnd || tokens[at + 3].kind == TStar) &&
                      at + 4 < tokens.size() && (tokens[at + 4].kind == TComma || tokens[at + 4].kind == TRParen)) ||
                     tokens[at + 3].kind == TComma || tokens[at + 3].kind == TRParen);
                if (!type_start && !named_type_start && !template_type_start && !unnamed_param_start && !nested_type_start) {
                    // C g(args); a global object, the arguments go to a constructor.
                    decl.name = cur().text;
                    decl.type = type;
                    next();
                    next();
                    if (!parse_call_args(&gargs)) return false;
                    gctor_args = true;
                }
            }
            if (!gctor_args && !parse_declarator(type, &decl)) return false;
            const bool decl_extern = extern_decl_;
            extern_decl_ = false;
            if (decl_extern && !decl.is_function && !is(TAssign) && !is(TLBrace)) {
                // extern T a, b; : names only. Not when the file already defines the variable.
                for (;;) {
                    bool defined_here = false;
                    for (const Global& earlier : globals)
                        if (earlier.name == decl.name) defined_here = true;
                    if (!defined_here) {
                        Global global;
                        global.name = decl.name;
                        global.type = decl.type;
                        global.type.is_const = is_const || decl.type.is_const;
                        global.external = true;
                        globals.push_back(global);
                    }
                    if (!accept(TComma)) break;
                    decl = Declarator{};
                    if (!parse_declarator(type, &decl)) return false;
                }
                if (!expect(TSemi, "';'")) return false;
                continue;
            }
            if (is_typedef) {
                decl.type.is_const = is_const;
                declare_ns_typedef(decl.name, decl.type);
                // typedef struct _X { ... } X, *PX, *LPX; ([dcl.typedef]): every declarator names the type read first.
                while (accept(TComma)) {
                    Declarator more;
                    if (!parse_declarator(type, &more)) return false;
                    more.type.is_const = is_const;
                    declare_ns_typedef(more.name, more.type);
                }
                if (!expect(TSemi, "';'")) return false;
                continue;
            }
            decl.type.is_const = is_const;
            // An inline variable ([dcl.inline]): one object in the program when its first value is a constant (Round 37:
            // a COMDAT section, see below); one with a constructor, or a value computed at startup, stays one copy per
            // file (an internal symbol), so two files that include it link.
            bool inline_var = false;
            if (!decl.is_function)
                for (size_t k = decl_begin; k < at && k < tokens.size(); ++k)
                    if (tokens[k].inl) inline_var = true;
            if (inline_var) is_static = true;
        next_class_object:  // C a{1}, b{2}; : each declarator after a comma comes back here (Round 32)
            if (!decl.is_function && (obj_needs_ctor(decl.type) || obj_needs_dtor(decl.type))) {
                // An inline variable of a class type (`inline std::atomic<int> g_done{0};`, `inline Config g_cfg;`):
                // one object in the program (Round 38, [dcl.inline] 6; before, one per file). Its name becomes the
                // shared symbol, and when this declarator is finished (any way out of this branch) the object and its
                // guard are COMDAT and the startup code it added runs once (guard_inline_init); the destructor runs
                // once too (the guard is cleared by the first __okay_fini).
                struct SharedInline {
                    Parser* p = nullptr;
                    std::string symbol;
                    size_t init_from = 0;
                    size_t objs_from = 0;
                    ~SharedInline() {
                        if (p == nullptr) return;
                        for (Global& g : p->globals)
                            if (g.name == symbol) {
                                g.comdat = true;
                                g.is_static = false;
                            }
                        p->guard_inline_init(init_from, symbol);
                        for (size_t i = objs_from; i < p->global_objs.size(); ++i)
                            if (p->global_objs[i].name == symbol) p->global_objs[i].guard = symbol + "_guard";
                    }
                } shared_inline;
                if (inline_var && anon_depth == 0 && !decl_tls && cur_class < 0) {
                    shared_inline.symbol = inline_var_symbol(decl.name);
                    global_alias[decl.name] = shared_inline.symbol;
                    decl.name = shared_inline.symbol;
                    shared_inline.init_from = init_body.kids.size();
                    shared_inline.objs_from = global_objs.size();
                    shared_inline.p = this;
                }
                if (decl_tls) {
                    // thread_local C t; for a class whose only constructor is the implicit one and whose default member
                    // initializers are constants (Jobs.cpp's ThreadCtx): constant initialization ([basic.start.static]
                    // 2), so each thread's copy starts from the image in the TLS section and nothing runs at thread start.
                    Node tls_init;
                    Global global;
                    std::vector<DynLeaf> leaves;
                    if (is(TSemi) && !decl.type.is_array() && dmi_constant_init(decl.type.struct_id, &tls_init)) {
                        global.name = decl.name;
                        global.type = decl.type;
                        global.is_static = is_static || anon_depth > 0;
                        global.tls = true;
                        global.bss = false;
                        if (!flatten_dyn(decl.type, tls_init, &global, &leaves)) return false;
                    }
                    if (!global.name.empty() && leaves.empty()) {
                        global.dynamic = false;
                        globals.push_back(global);
                        next();  // ';'
                        continue;
                    }
                }
                // Any other thread_local object of a class type ([basic.stc.thread], [basic.start.dynamic] 7, Round 35):
                // its constructor runs in each thread before the thread's code (main's thread before main), from the
                // file's __okay_tls_init, and its destructor when the thread ends (main's thread: at the end of main),
                // from __okay_tls_fini (see finish_program). The rest of this branch is the one for global objects; while
                // it runs, the statements and destructors it records go to the thread_local lists.
                TlsListSwap tls_swap(*this, decl_tls);
                Node ginit;
                bool has_ginit = false;
                std::vector<Temp> gvalue_temps;  // `C g = value;`: the value's temporaries, ended after the constructor
                Type gil_type;
                if (!decl.type.is_array() && !gctor_args && is(TLBrace) &&
                    !(tokens[at + 1].kind != TRBrace && has_init_list_ctor(decl.type.struct_id, &gil_type))) {
                    // C g{a, b}; ([dcl.init.list] 3.7): the constructor that takes the arguments runs at startup.
                    next();
                    while (!is(TRBrace) && !is(TEnd)) {
                        Node a;
                        if (!parse_expr(1, &a)) return false;
                        gargs.push_back(std::move(a));
                        if (!accept(TComma)) break;
                    }
                    if (!expect(TRBrace, "'}'")) return false;
                    gctor_args = true;
                }
                if (!decl.type.is_array() && !gctor_args && decl.type.struct_id >= 0 &&
                    (is(TLBrace) || (is(TAssign) && at + 1 < tokens.size() && tokens[at + 1].kind == TLBrace)) &&
                    has_init_list_ctor(decl.type.struct_id, &gil_type)) {
                    // std::vector<std::pair<float, float>> g = {{0, 1}, {2, 3}}; and C g{a, b}; for a class with an
                    // initializer-list constructor ([dcl.init.list] 3.6, [over.match.list]; Round 36, GuidedHuman.cpp's
                    // kUpperArm): the list's array and the constructor call are made in the start-up function, and the
                    // array's elements are destroyed there after the call. Before: "a global object with a constructor
                    // takes arguments in parentheses".
                    accept(TAssign);
                    std::vector<Local>* saved_locals = cur_locals;
                    const int saved_depth = scope_depth;
                    cur_locals = &init_locals;
                    scope_depth = 0;
                    const size_t pre_base = stmt_pre.size();
                    const size_t temps_base = stmt_temps.size();
                    Node list;
                    const bool list_ok = init_list_temp(gil_type, &list);
                    cur_locals = saved_locals;
                    scope_depth = saved_depth;
                    if (!list_ok) return false;
                    if (init_body.kind != Node::Block) init_body.kind = Node::Block;
                    for (size_t h = pre_base; h < stmt_pre.size(); ++h) init_body.kids.push_back(std::move(stmt_pre[h]));
                    stmt_pre.resize(pre_base);
                    std::vector<Temp> list_temps(stmt_temps.begin() + static_cast<std::ptrdiff_t>(temps_base), stmt_temps.end());
                    stmt_temps.resize(temps_base);
                    if (!is(TComma) && !expect(TSemi, "';'")) return false;
                    Global global;
                    global.name = decl.name;
                    global.type = decl.type;
                    global.bss = true;
                    global.is_static = is_static || anon_depth > 0 || (decl.type.is_const && !decl_extern);
                    global.tls = decl_tls;
                    globals.push_back(global);
                    std::vector<Node> largs;
                    largs.push_back(std::move(list));
                    const size_t call_at = init_body.kids.size();
                    if (!register_global_object(decl.name, decl.type, std::move(largs))) return false;
                    cur_locals = &init_locals;
                    // What the constructor call's arguments put before it (a copy of the list) goes before the call.
                    init_body.kids.insert(init_body.kids.begin() + static_cast<std::ptrdiff_t>(call_at),
                                          std::make_move_iterator(stmt_pre.begin() + static_cast<std::ptrdiff_t>(pre_base)),
                                          std::make_move_iterator(stmt_pre.end()));
                    stmt_pre.resize(pre_base);
                    for (size_t ti = list_temps.size(); ti-- > 0;) {
                        Node dcall;
                        if (!temp_end_call(list_temps[ti], &dcall))
                            return false;
                        init_body.kids.push_back(std::move(dcall));
                    }
                    cur_locals = saved_locals;
                    if (accept(TComma)) {
                        error = "a declaration of several objects after an initializer list is not supported";
                        return false;
                    }
                    continue;
                }
                if (!decl.type.is_array() && !gctor_args && is(TAssign) && at + 1 < tokens.size() &&
                    tokens[at + 1].kind != TLBrace) {
                    // C g = value; ([dcl.init]): the constructor that takes the value (a converting or copy
                    // constructor) runs at startup.
                    next();
                    Node value;
                    // Read as start-up code (Round 38): what the value makes before it (`std::string("a") + "b"`
                    // takes the left operand's temporary) goes into __okay_init, and those temporaries are destroyed
                    // there once g is made. Before, "not an address: a binary operator (in __okay_init)".
                    std::vector<Local>* value_saved_locals = cur_locals;
                    const int value_saved_depth = scope_depth;
                    cur_locals = &init_locals;
                    scope_depth = 0;
                    const size_t value_pre_base = stmt_pre.size();
                    const size_t value_temps_base = stmt_temps.size();
                    const bool value_ok = parse_expr(1, &value);
                    cur_locals = value_saved_locals;
                    scope_depth = value_saved_depth;
                    if (!value_ok) return false;
                    std::vector<Node> value_pre(std::make_move_iterator(stmt_pre.begin() + static_cast<std::ptrdiff_t>(value_pre_base)),
                                                std::make_move_iterator(stmt_pre.end()));
                    stmt_pre.resize(value_pre_base);
                    std::vector<Temp> value_temps(stmt_temps.begin() + static_cast<std::ptrdiff_t>(value_temps_base),
                                                  stmt_temps.end());
                    stmt_temps.resize(value_temps_base);
                    if (!class_prvalue(decl.type, value)) {
                        // A constructor argument: its statements run first, its temporaries end after the constructor.
                        add_init_stmts(std::move(value_pre));
                        value_pre.clear();
                        gvalue_temps = std::move(value_temps);
                        value_temps.clear();
                    }
                    if (class_prvalue(decl.type, value)) {
                        // C g = f(); : f writes g at startup; only the destructor is registered.
                        if (!expect(TSemi, "';'")) return false;
                        Global global;
                        global.name = decl.name;
                        global.type = decl.type;
                        global.bss = true;
                        global.is_static = is_static || anon_depth > 0;
                        global.tls = decl_tls;
                        globals.push_back(global);
                        {
                            add_init_stmts(std::move(value_pre));
                            std::vector<DynLeaf> one(1);
                            one[0].type = decl.type;
                            one[0].value = std::move(value);
                            add_init_stmts(dyn_leaf_stmts(decl.name, decl.type, &one));
                            std::vector<Node> ends;
                            if (!temp_ends(value_temps, &ends)) return false;
                            add_init_stmts(std::move(ends));
                        }
                        if (obj_needs_dtor(decl.type)) {
                            GlobalObj g;
                            g.name = decl.name;
                            g.sid = decl.type.struct_id;
                            global_objs.push_back(std::move(g));
                        }
                        continue;
                    }
                    gargs.clear();
                    gargs.push_back(std::move(value));
                } else if (accept(TAssign)) {
                    if (!decl.type.is_array() || !decl.type.more.empty() || !parse_init(&ginit)) {
                        error = error.empty() ? "a global object with a constructor takes arguments in parentheses" : error;
                        return false;
                    }
                    // C a[] = {...}: the list gives the length ([dcl.init.aggr] 5; Round 38, DisplaySettings.cpp's
                    // kStandard of a struct with default member initializers; before "too many initializers").
                    if (decl.type.array_len == 0 && ginit.kind == Node::Block && ginit.text == "init")
                        decl.type.array_len = static_cast<int>(ginit.kids.size());
                    has_ginit = true;
                }
                if (!is(TComma) && !expect(TSemi, "';'")) return false;
                Global global;
                global.name = decl.name;
                global.type = decl.type;
                global.bss = true;
                global.is_static = is_static || anon_depth > 0;
                global.tls = decl_tls;
                globals.push_back(global);
                if (!register_global_object(decl.name, decl.type, std::move(gargs), has_ginit ? &ginit : nullptr))
                    return false;
                if (!gvalue_temps.empty()) {
                    std::vector<Node> ends;
                    if (!temp_ends(gvalue_temps, &ends)) return false;
                    add_init_stmts(std::move(ends));
                    gvalue_temps.clear();
                }
                if (accept(TComma)) {
                    // `std::atomic<int> g_pending{0}, g_finished{0};` (MatchResults.cpp): every declarator of a class
                    // type is an object of its own, made at startup in order ([dcl.decl] 3, [basic.start.dynamic]).
                    decl = Declarator{};
                    gargs.clear();
                    gctor_args = false;
                    if (is(TIdent) && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen) {
                        decl.name = cur().text;  // b(args): the arguments go to a constructor
                        decl.type = type;
                        next();
                        next();
                        if (!parse_call_args(&gargs)) return false;
                        gctor_args = true;
                    } else if (!parse_declarator(type, &decl)) {
                        return false;
                    }
                    decl.type.is_const = is_const;
                    if (decl.is_function) {
                        error = "a function after a comma in a declaration of objects";
                        return false;
                    }
                    goto next_class_object;
                }
                continue;
            }
            if (!decl.is_function) {
                for (;;) {  // int a = 1, *b, c[2]; : every name gets the type read before the first one
                    Global global;
                    std::vector<DynLeaf> dyn_leaves_here;
                    global.name = decl.name;
                    global.type = decl.type;
                    // A const object at namespace scope and anything in an unnamed namespace has internal linkage
                    // ([basic.link]): every file keeps its own copy, so two files may use the same name.
                    global.is_static = is_static || decl.type.is_const || anon_depth > 0;
                    global.tls = decl_tls;
                    if (accept(TAssign) || is(TLBrace)) {
                        // T g = init; or T g{init}; ([dcl.init.list] 3: for an aggregate or a scalar, list-initialization
                        // of a namespace-scope variable is its aggregate or scalar initialization; Round 32).
                        Node init;
                        if (!parse_init(&init)) return false;
                        if (init.kind == Node::Block && init.text == "init" && !decl.type.is_array() &&
                            !(decl.type.base == 3 && decl.type.pointers == 0) && init.kids.size() <= 1) {
                            // int n{5}; int z{}; : a scalar takes the one value, or zero ([dcl.init.list] 3.9, 3.11).
                            if (init.kids.empty()) {
                                Node zero;
                                zero.kind = Node::IntLit;
                                zero.type.base = 1;
                                init = std::move(zero);
                            } else {
                                Node only = std::move(init.kids[0]);
                                init = std::move(only);
                            }
                        }
                        global.bss = false;
                        if (!fix_unsized(&decl.type, init)) return false;
                        global.type = decl.type;
                        if (!flatten_dyn(decl.type, init, &global, &dyn_leaves_here)) return false;
                    }
                    {
                        // The same variable name in two namespaces (Sha256.hpp's kK and Sha512.cpp's kK): names of
                        // variables are not kept apart by namespace here, so the later one gets its own internal name
                        // and what is read after it means that one.
                        bool taken = false;
                        for (size_t gi = globals.size(); gi-- > 0;)
                            if (globals[gi].name == global.name && globals[gi].external) {
                                // The definition of a variable declared extern above: it takes the declaration's place
                                // and has external linkage, also when it is const ([basic.link] 3.2).
                                globals.erase(globals.begin() + static_cast<std::ptrdiff_t>(gi));
                                global.is_static = is_static || anon_depth > 0;
                            }
                        if (decl_extern) global.is_static = false;
                        for (const Global& earlier : globals)
                            if (earlier.name == global.name) taken = true;
                        if (inline_var && anon_depth == 0 && !decl_tls) {
                            // [dcl.inline] 6: an inline variable with external linkage is the same object in every
                            // file. A COMDAT section ("any") named from its namespaces and name, the same in every
                            // object, so the linker keeps one (Round 37; before, each file had its own copy and a change
                            // made by one file was not seen by another).
                            // A value computed at startup is guarded (guard_inline_init, Round 38).
                            const std::string cname = inline_var_symbol(decl.name);
                            global.name = cname;
                            global.is_static = false;
                            global.comdat = true;
                            global_alias[decl.name] = global.name;
                        } else if (taken) {
                            global.name = decl.name + "@" + std::to_string(globals.size());
                            global_alias[decl.name] = global.name;
                        } else {
                            global_alias.erase(decl.name);
                        }
                    }
                    globals.push_back(global);
                    {
                        const bool shared_dyn = global.comdat && !dyn_leaves_here.empty();
                        const size_t init_from = init_body.kids.size();
                        add_init_stmts(dyn_leaf_stmts(global.name, global.type, &dyn_leaves_here));
                        if (shared_dyn) guard_inline_init(init_from, global.name);
                    }
                    if (!accept(TComma)) break;
                    decl = Declarator{};
                    if (!parse_declarator(type, &decl)) return false;
                    decl.type.is_const = is_const;
                    if (decl.is_function || obj_needs_ctor(decl.type) || obj_needs_dtor(decl.type)) {
                        error = "only plain data can follow a comma in a global declaration";
                        return false;
                    }
                }
                if (!expect(TSemi, "';'")) return false;
                continue;
            }
            FuncDecl fn;
            fn.name = current_ns.empty() ? decl.name : current_ns + "::" + decl.name;
            if (!current_ns.empty()) fn.symbol = cxx_symbol(ns_mangled, decl.name, decl.type, decl.params, &structs);
            if (c_linkage > 0) fn.symbol = decl.name;  // extern "C": the plain name
            {
                // Overloads ([over.load]): a second signature under one name gets its own internal name, and
                // every function of an overloaded name is decorated (?f@@YAHH@Z), as an operator always is.
                const std::string base_name = fn.name;
                OvFn entry;
                entry.sig = param_sig(decl.params) + (decl.vararg ? "Z" : "");
                entry.params = decl.params;
                entry.required = required_args(decl.param_defaults, decl.params.size());
                entry.vararg = decl.vararg;
                entry.symbol = c_linkage > 0 ? decl.name : cxx_symbol(ns_mangled, decl.name, decl.type, decl.params, &structs);
                std::vector<OvFn>& list = ovl[base_name];
                OvFn* hit = nullptr;
                for (OvFn& e : list)
                    if (e.sig == entry.sig) hit = &e;
                if (hit != nullptr) {
                    hit->required = std::min(hit->required, entry.required);
                    fn.name = hit->internal;
                } else {
                    entry.internal = list.empty() ? base_name : base_name + "#" + entry.sig;
                    fn.name = entry.internal;
                    list.push_back(entry);
                    hit = &list.back();
                }
                const bool is_op = decl.name.compare(0, 8, "operator") == 0;
                if ((list.size() > 1 || is_op) && !imported) {
                    fn.symbol = hit->symbol;
                    for (const OvFn& e : list)
                        for (FuncDecl& earlier : funcs)
                            if (earlier.name == e.internal && earlier.symbol.empty() && !earlier.imported)
                                earlier.symbol = e.symbol;
                }
                // A second declaration of an imported function with other parameter types (<chrono>'s
                // `QueryPerformanceCounter(long long*)` beside <windows.h>'s `QueryPerformanceCounter(LARGE_INTEGER*)`)
                // still imports the function by its own name. Round 42: before, it was imported as
                // "__imp_QueryPerformanceCounter#PEA_J" (the internal overload name) and did not link (Core/Jobs.cpp).
                if (imported && fn.symbol.empty() && fn.name != decl.name && current_ns.empty()) fn.symbol = decl.name;
            }
            fn.ret = decl.type;
            fn.params = decl.params;
            fn.param_names = decl.param_names;
            fn.defaults = decl.param_defaults;
            fn.vararg = decl.vararg;
            fn.imported = imported;
            fn.exported = exported;
            bool inline_fn = false;
            for (size_t k = decl_begin; k < at && k < tokens.size(); ++k)
                if (tokens[k].inl) inline_fn = true;
            fn.is_static = is_static || anon_depth > 0 || inline_fn;
            fn.is_inline = inline_fn && !is_static && anon_depth == 0;
            finish_signature(&fn);
            if (c_single) {
                --c_linkage;
                c_single = false;
            }
            if (accept(TSemi)) {
                fn.defined = false;
                funcs.push_back(std::move(fn));
                continue;
            }
            if (fn.ret.deduce == 0) {
                // A function of a namespace that calls itself (Round 29): its name is known in its own body
                // ([basic.scope.pdecl] 1, the point of declaration is before the body). The declaration made here is
                // merged with the definition at the end of the file (finish_program). Round 44: a function at global
                // scope too. Before, its call from a lambda in its own body (tests/test_jobs.cpp's FibJobs) was a call
                // of an unknown function, and a captured reference given to its reference parameter passed the
                // object's bytes instead of its address (a hang or an access violation).
                bool known = false;
                for (const FuncDecl& f : funcs)
                    if (f.name == fn.name) known = true;
                if (!known) {
                    FuncDecl early = fn;
                    early.defined = false;
                    funcs.push_back(std::move(early));
                }
            }
            if (!parse_function_body(&fn, -1)) return false;
            funcs.push_back(std::move(fn));
        }
        if (!error.empty()) return false;
        if (eh_) declare_eh_builtins();
        return finish_program();
    }
};


}  // namespace compiler
}  // namespace okayms
