// The parser: initializers, blocks, statements, local declarations and range-for.
// Moved out of compile.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "compile_internal.hpp"
#include "parser.hpp"

#include <iterator>

namespace okayms {
namespace compiler {
bool Parser::parse_init(Node* out) {
    if (at == ginit_preset_at_) {  // read already (deduce_global_auto, Round 46)
        *out = std::move(ginit_preset_);
        at = ginit_preset_end_;
        ginit_preset_at_ = static_cast<size_t>(-1);
        return true;
    }
    if (is(TLBrace)) {
        out->number = static_cast<uint64_t>(at);  // where the list starts (array_init_calls may read it again)
        next();
        out->kind = Node::Block;
        out->text = "init";
        while (!is(TRBrace) && !is(TEnd)) {
            Node item;
            if (!parse_init(&item)) return false;
            out->kids.push_back(std::move(item));
            if (!accept(TComma)) break;
        }
        return expect(TRBrace, "'}'");
    }
    return parse_expr(1, out);
}

// The bytes of an object left out of a constant initializer are zero, except a pointer to a data member, whose null
// value is -1 ([dcl.init] 6, zero-initialization of a member pointer gives its null value; Round 31): those are set
// here, in members and elements of any depth.
void Parser::memptr_null_bytes(const Type& type, std::vector<uint8_t>* bytes, int at) const {
    if (type.is_ref || type.pointers > 0) return;
    if (type.is_array()) {
        const Type elem = peel_array(type);
        const int step = std::max(1, size_of(elem));
        for (int i = 0; i < type.array_len; ++i) memptr_null_bytes(elem, bytes, at + i * step);
        return;
    }
    if (type.memptr >= 0) {
        if (static_cast<int>(bytes->size()) < at + 4) bytes->resize(static_cast<size_t>(at + 4), 0);
        for (int i = 0; i < 4; ++i) (*bytes)[static_cast<size_t>(at + i)] = 0xFF;
        return;
    }
    if (type.base == 3 && type.struct_id >= 0 && type.struct_id < static_cast<int>(structs.size()))
        for (const Field& f : structs[static_cast<size_t>(type.struct_id)].fields)
            if (f.type.bits < 0) memptr_null_bytes(f.type, bytes, at + f.offset);
}

bool Parser::flatten_init(const Type& type, const Node& node_given, std::vector<uint8_t>* bytes, int at) {
    auto ensure = [&](int n) {
        if (static_cast<int>(bytes->size()) < n) bytes->resize(static_cast<size_t>(n), 0);
    };
    const Node regular = node_given.kind == Node::Block && node_given.text == "init" && type.array_len != 0
                             ? elide_braces(type, node_given)
                             : node_given;
    const Node& node = regular;
    if (node.kind == Node::Block && node.text == "init") {
        if (type.array_len >= 0) {
            const Type elem = peel_array(type);
            const int step = std::max(1, size_of(elem));
            for (size_t i = 0; i < node.kids.size(); ++i) {
                if (!flatten_init(elem, node.kids[i], bytes, at + static_cast<int>(i) * step)) return false;
            }
            ensure(at + type.array_len * step);
            for (int i = static_cast<int>(node.kids.size()); i < type.array_len; ++i) memptr_null_bytes(elem, bytes, at + i * step);
            return true;
        }
        if (type.base == 3 && type.pointers == 0 && type.struct_id >= 0 &&
            type.struct_id < static_cast<int>(structs.size())) {
            const StructDef& def = structs[static_cast<size_t>(type.struct_id)];
            for (size_t i = 0; i < node.kids.size() && i < def.fields.size(); ++i) {
                const Field& field = def.fields[i];
                if (!flatten_init(field.type, node.kids[i], bytes, at + field.offset)) return false;
            }
            ensure(at + def.size);
            for (size_t i = node.kids.size(); i < def.fields.size(); ++i)
                memptr_null_bytes(def.fields[i].type, bytes, at + def.fields[i].offset);
            return true;
        }
        error = "initializer does not match the type";
        return false;
    }
    if (node.kind == Node::StringLit && type.array_len < 0 && type.pointers == 1 && type.base == 2 && init_relocs != nullptr) {
        // const char *p = "text": the text becomes a hidden global and the pointer an ADDR64 slot.
        Global text;
        text.name = "__gstr" + std::to_string(gstr_count++);
        text.is_static = true;
        text.bss = false;
        text.type.base = 2;
        text.type.array_len = static_cast<int>(node.text.size()) + 1;
        text.init_bytes.assign(node.text.begin(), node.text.end());
        text.init_bytes.push_back(0);
        globals.push_back(text);
        ensure(at + 8);
        init_relocs->push_back({static_cast<uint32_t>(at), globals.back().name});
        return true;
    }
    if (node.kind == Node::StringLit && type.array_len >= 0 && type.base == 2 && type.pointers == 0) {
        // char s[N] = "text"
        ensure(at + type.array_len);
        for (size_t i = 0; i < node.text.size() && static_cast<int>(i) < type.array_len; ++i)
            (*bytes)[static_cast<size_t>(at) + i] = static_cast<uint8_t>(node.text[i]);
        return true;
    }
    if (node.kind != Node::IntLit) {
        if (dyn_leaves != nullptr && type.bits < 0 && !type.is_array() && (!type.is_ref || at == 0)) {
            // Not a constant: zero here, stored at run time ([basic.start.dynamic]). A whole reference (`static T& r =
            // f();`, CameraStack.hpp; Round 32) is bound there, by the initializing assignment of dyn_leaf_stmts
            // ([dcl.init.ref], [stmt.dcl] 3); a reference inside an aggregate is still refused.
            ensure(at + std::max(1, size_of(type)));
            DynLeaf leaf;
            leaf.at = at;
            leaf.type = type;
            leaf.value = node;
            dyn_leaves->push_back(std::move(leaf));
            return true;
        }
        error = "global initializer must be a constant";
        return false;
    }
    const int width = std::max(1, size_of(type));
    ensure(at + width);
    if (type.memptr >= 0 && type.pointers == 0 && memptr_null_constant(node)) {
        memptr_null_bytes(type, bytes, at);  // `nullptr` for a pointer to a data member: -1 (Round 31)
        return true;
    }
    uint64_t value = type.is_bool && type.pointers == 0 ? (node.number != 0 ? 1u : 0u) : node.number;
    if (!(type.is_bool && type.pointers == 0)) const_convert(node, type, &value);
    for (int i = 0; i < width && i < 8; ++i)
        (*bytes)[static_cast<size_t>(at + i)] = static_cast<uint8_t>(value >> (8 * i));
    return true;
}

bool Parser::parse_block(Node* out, std::vector<Local>* locals) {
    if (!expect(TLBrace, "'{'")) return false;
    out->kind = Node::Block;
    out->text = "scope";
    push_scope();
    dscopes.emplace_back();
    block_tdefs_.emplace_back();
    block_tdef_seqs_.emplace_back();
    struct TdefScope {
        Parser& p;
        ~TdefScope() {
            p.unbind_class_tdefs(p.block_tdefs_.back());
            p.block_tdefs_.pop_back();
            p.end_block_tdef_seqs();
        }
    } tdef_scope{*this};
    while (!is(TRBrace) && !is(TEnd)) {
        Node stmt;
        if (!parse_stmt(&stmt, locals)) return false;
        out->kids.push_back(std::move(stmt));
    }
    {
        // Destroy this block's objects, latest first.
        std::vector<Node> dt;
        if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
        for (Node& n : dt) out->kids.push_back(std::move(n));
        close_dscope(locals);
    }
    close_scope(locals);
    return expect(TRBrace, "'}'");
}

// The guard of a static local with a dynamic initializer ([stmt.dcl]): a hidden flag, and the block that runs the first
// time control reaches the declaration. The block starts with what the initializer needs before it (hidden temporaries
// made for reference arguments), so those are made only once too; they are destroyed at the end of the block.
bool Parser::static_guard_block(const std::string& symbol, Node* then_block) {
    Global guard;
    guard.name = symbol + "_guard";
    guard.type.base = 1;
    guard.bss = true;
    guard.is_static = true;
    for (const Global& g : globals) {
        if (g.name != symbol) continue;
        guard.tls = g.tls;  // each thread initializes its own copy once ([stmt.dcl] 3)
        if (g.comdat) {
            // The guard of a shared static local is shared too (Round 36): it is made once in the program.
            guard.comdat = true;
            guard.is_static = false;
        }
    }
    globals.push_back(guard);
    then_block->kind = Node::Block;
    for (Node& n : stmt_pre) then_block->kids.push_back(std::move(n));
    stmt_pre.clear();
    return true;
}

void Parser::finish_static_guard(Node* then_block, Node init_stmt, const std::string& symbol, Node* out) {
    if (!(init_stmt.kind == Node::Block && init_stmt.kids.empty())) then_block->kids.push_back(std::move(init_stmt));
    for (size_t i = stmt_temps.size(); i-- > 0;) {
        Node call;
        if (temp_end_call(stmt_temps[i], &call))
            then_block->kids.push_back(std::move(call));
    }
    stmt_temps.clear();
    // The flag is set once the value is there ([stmt.dcl] 4).
    Node set;
    set.kind = Node::Assign;
    set.op = TAssign;
    set.kids.push_back(node_name(symbol + "_guard"));
    Node one;
    one.kind = Node::IntLit;
    one.number = 1;
    one.type.base = 1;
    set.kids.push_back(std::move(one));
    Node set_stmt;
    set_stmt.kind = Node::ExprStmt;
    set_stmt.kids.push_back(std::move(set));
    then_block->kids.push_back(std::move(set_stmt));
    Node not_g;
    not_g.kind = Node::Unary;
    not_g.op = TNot;
    not_g.kids.push_back(node_name(symbol + "_guard"));
    Node test;
    test.kind = Node::If;
    test.kids.push_back(std::move(not_g));
    test.kids.push_back(std::move(*then_block));
    out->kids.push_back(std::move(test));
}

// Steps over one statement without compiling it (the branch an if constexpr does not take).
bool Parser::skip_stmt() {
    auto skip_group = [&](Tok open, Tok close) {
        int depth = 0;
        do {
            if (is(open)) ++depth;
            else if (is(close)) --depth;
            next();
        } while (depth > 0 && !is(TEnd));
    };
    if (is(TLBrace)) {
        skip_group(TLBrace, TRBrace);
        return true;
    }
    if (is(TIf)) {
        next();
        if (is(TConst)) next();
        if (!is(TLParen)) return expect(TLParen, "'('");
        skip_group(TLParen, TRParen);
        if (!skip_stmt()) return false;
        if (accept(TElse)) return skip_stmt();
        return true;
    }
    if (is(TFor) || is(TWhile) || is(TSwitch)) {
        next();
        if (!is(TLParen)) return expect(TLParen, "'('");
        skip_group(TLParen, TRParen);
        return skip_stmt();
    }
    if (is(TDo)) {
        next();
        if (!skip_stmt()) return false;
        if (!accept(TWhile)) return expect(TWhile, "'while'");
        skip_group(TLParen, TRParen);
        return expect(TSemi, "';'");
    }
    int depth = 0;
    while (!is(TEnd)) {
        if (is(TLParen) || is(TLBrace) || is(TLBrack)) ++depth;
        else if (is(TRParen) || is(TRBrace) || is(TRBrack)) --depth;
        else if (is(TSemi) && depth == 0) {
            next();
            return true;
        }
        next();
    }
    return expect(TSemi, "';'");
}

// A statement, preceded by the assignments that give hidden locals their values for references
// bound to temporaries (a reference parameter given an expression that is not an object).
bool Parser::parse_stmt(Node* out, std::vector<Local>* locals) {
    std::vector<Node> outer = std::move(stmt_pre);
    stmt_pre.clear();
    bool loop = is(TWhile) || is(TFor) || is(TDo);
    if (is(TFor) && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen) {
        // A range for evaluates its range once, before the loop: what that needs can go before the statement.
        const size_t save = at;
        at += 2;
        if (range_for_ahead()) loop = false;
        at = save;
    }
    const bool ok = parse_stmt_core(out, locals);
    std::vector<Node> mine = std::move(stmt_pre);
    stmt_pre = std::move(outer);
    if (!ok || mine.empty()) return ok;
    if (loop) {
        error = "a reference bound to a temporary in a loop condition is not supported";
        return false;
    }
    Node block;
    block.kind = Node::Block;
    block.line = out->line;
    for (Node& n : mine) block.kids.push_back(std::move(n));
    block.kids.push_back(std::move(*out));
    *out = std::move(block);
    return true;
}

// A condition that made temporaries: its value goes to a hidden local, the temporaries are destroyed (latest first),
// and *cond becomes the hidden local's name ([class.temporary] 4: they die at the end of the full-expression). The
// assignment and the destructor calls are appended to stmts.
bool Parser::keep_cond_value(Node* cond, const std::vector<Temp>& temps, std::vector<Local>* locals, std::vector<Node>* stmts,
                             std::string* hidden_name) {
    Local hidden;
    hidden.name = "__cv" + std::to_string(rv_count++);
    Type ct;
    ct.base = 1;
    if (!static_type(*cond, &ct) || ct.base == 3 || ct.is_array()) {
        ct = Type{};
        ct.base = 1;
    }
    ct.is_ref = false;
    hidden.type = ct;
    place_local(locals, hidden);
    Node assign;
    assign.kind = Node::Assign;
    assign.op = TAssign;
    assign.kids.push_back(node_name(hidden.name));
    assign.kids.push_back(std::move(*cond));
    Node assign_stmt;
    assign_stmt.kind = Node::ExprStmt;
    assign_stmt.kids.push_back(std::move(assign));
    stmts->push_back(std::move(assign_stmt));
    for (size_t i = temps.size(); i-- > 0;) {
        Node call;
        if (!temp_end_call(temps[i], &call)) return false;
        stmts->push_back(std::move(call));
    }
    *cond = node_name(hidden.name);
    *hidden_name = hidden.name;
    return true;
}

bool Parser::parse_stmt_core(Node* out, std::vector<Local>* locals) {
    const int stmt_line = cur().line;
    std::vector<Temp> outer = std::move(stmt_temps);
    stmt_temps.clear();
    std::vector<std::string> outer_storage = std::move(stmt_storage_);
    stmt_storage_.clear();
    const bool ok = parse_stmt_inner(out, locals, stmt_line);
    out->line = stmt_line;
    std::vector<Temp> mine = std::move(stmt_temps);
    stmt_temps = std::move(outer);
    if (ok)
        for (const std::string& name : stmt_storage_) release_named(locals, name);
    stmt_storage_ = std::move(outer_storage);
    if (!ok || mine.empty()) return ok;
    if ((out->kind == Node::If && out->kids.size() >= 2) || (out->kind == Node::While && out->kids.size() == 2)) {
        // The copies made in a condition die once the condition is evaluated: the value is kept
        // in a hidden local, the copies are destroyed, then the branch (or, for a loop, the body
        // or the exit) is chosen. A loop becomes while (1) { c = cond; dtors; if (!c) break; body }.
        Node block;
        block.kind = Node::Block;
        block.line = stmt_line;
        std::string hidden_name;
        if (!keep_cond_value(&out->kids[0], mine, locals, &block.kids, &hidden_name)) return false;
        if (out->kind == Node::If) {
            block.kids.push_back(std::move(*out));
        } else {
            Node inner;
            inner.kind = Node::Block;
            Node first;
            first = std::move(block);
            // first holds: assign, dtors. Add the exit test and the original body.
            Node not_c;
            not_c.kind = Node::Unary;
            not_c.op = TNot;
            not_c.kids.push_back(node_name(hidden_name));
            Node stop;
            stop.kind = Node::If;
            stop.kids.push_back(std::move(not_c));
            Node brk;
            brk.kind = Node::Break;
            stop.kids.push_back(std::move(brk));
            first.kids.push_back(std::move(stop));
            first.kids.push_back(std::move(out->kids[1]));
            Node forever;
            forever.kind = Node::While;
            Node one;
            one.kind = Node::IntLit;
            one.number = 1;
            one.type.base = 1;
            forever.kids.push_back(std::move(one));
            forever.kids.push_back(std::move(first));
            forever.line = stmt_line;
            *out = std::move(forever);
            end_stmt_temps(locals, mine);
            return true;
        }
        *out = std::move(block);
        end_stmt_temps(locals, mine);
        return true;
    }
    // Hidden copies made for this statement's arguments are destroyed after it, latest first.
    Node wrapped;
    wrapped.kind = Node::Block;
    wrapped.line = stmt_line;
    wrapped.kids.push_back(std::move(*out));
    for (size_t i = mine.size(); i-- > 0;) {
        Node call;
        if (!temp_end_call(mine[i], &call)) return false;
        wrapped.kids.push_back(std::move(call));
    }
    *out = std::move(wrapped);
    end_stmt_temps(locals, mine);
    return true;
}

bool Parser::parse_stmt_inner(Node* out, std::vector<Local>* locals, int stmt_line) {
    cur_locals = locals;
    if (is(TLBrace)) return parse_block(out, locals);
    if (is(TSemi)) {
        // An empty statement ([stmt.expr]).
        next();
        out->kind = Node::Block;
        return true;
    }
    if (is(TIdent) && cur().text == "try" && at + 1 < tokens.size() && tokens[at + 1].kind == TLBrace)
        return parse_try(out, locals, stmt_line);
    if (is(TIdent) && cur().text == "throw") return parse_throw(out, locals);
    if (is(TIdent) && cur().text == "__okay_throw_if_eh") {
        // __okay_throw_if_eh(e); in okay-ms's own headers (Round 31, std::stoi): `throw e;` in a file that uses
        // exceptions (try or throw written in it), and nothing in one that does not, where a throw could only end the
        // program. The word is not `throw`, so a header that has it does not turn on the exception frames of every
        // file that includes it. In a file without exceptions the operand is skipped, not evaluated.
        next();
        if (!expect(TLParen, "'('")) return false;
        if (!eh_) {
            int depth = 1;
            while (!is(TEnd) && depth > 0) {
                if (is(TLParen)) ++depth;
                else if (is(TRParen)) --depth;
                if (depth > 0) next();
            }
            if (!expect(TRParen, "')'") || !expect(TSemi, "';'")) return false;
            out->kind = Node::Block;
            return true;
        }
        Node value;
        if (!parse_expr(0, &value)) return false;
        if (!expect(TRParen, "')'") || !expect(TSemi, "';'")) return false;
        return build_throw(std::move(value), locals, out);
    }
    if (is(TGoto)) {
        next();
        if (!is(TIdent)) {
            error = "expected a label";
            return false;
        }
        out->kind = Node::Goto;
        out->text = cur().text;
        next();
        return expect(TSemi, "';'");
    }
    if (is(TIdent) && at + 1 < tokens.size() && tokens[at + 1].kind == TColon &&
        typedefs.find(cur().text) == typedefs.end()) {
        out->kind = Node::Label;
        out->text = cur().text;
        next();
        next();
        Node stmt;
        if (!parse_stmt(&stmt, locals)) return false;
        out->kids.push_back(std::move(stmt));
        return true;
    }
    if (is(TIf) && at + 1 < tokens.size() && tokens[at + 1].kind == TConst) {
        // if constexpr (cond) ([stmt.if] 2): the condition is a constant; only the branch it picks is compiled, the
        // other one is stepped over as tokens (in a template it may not compile for these arguments).
        next();
        next();
        if (!expect(TLParen, "'('")) return false;
        Node cond;
        if (!parse_expr(0, &cond)) return false;
        if (!expect(TRParen, "')'")) return false;
        if (cond.kind != Node::IntLit) {
            error = "the condition of if constexpr is not a constant here";
            return false;
        }
        const bool taken = cond.number != 0;
        out->kind = Node::Block;
        Node chosen;
        if (taken) {
            if (!parse_stmt(&chosen, locals)) return false;
        } else if (!skip_stmt()) {
            return false;
        }
        if (accept(TElse)) {
            if (!taken) {
                if (!parse_stmt(&chosen, locals)) return false;
            } else if (!skip_stmt()) {
                return false;
            }
        }
        out->kids.push_back(std::move(chosen));
        return true;
    }
    if (is(TIf) && at + 1 < tokens.size() && tokens[at + 1].kind == TLParen) {
        // if (init; cond) ([stmt.if] 3): the init statement runs first, in a scope around the whole if; its objects
        // are destroyed after the if (as for a for-loop's declaration).
        size_t k = at + 2;
        int depth = 0;
        bool has_init = false;
        for (; k < tokens.size() && tokens[k].kind != TEnd; ++k) {
            const Tok kk = tokens[k].kind;
            if (kk == TLParen || kk == TLBrace || kk == TLBrack) ++depth;
            else if (kk == TRParen || kk == TRBrace || kk == TRBrack) {
                if (depth == 0) break;
                --depth;
            } else if (kk == TSemi && depth == 0) {
                has_init = true;
                break;
            }
        }
        if (has_init) {
            next();
            next();
            push_scope();
            dscopes.emplace_back();
            Node init_s;
            if (is_decl_start() && !is(TStatic)) {
                if (!parse_stmt(&init_s, locals)) return false;
            } else {
                Node e;
                if (!parse_expr(0, &e)) return false;
                if (!expect(TSemi, "';'")) return false;
                init_s.kind = Node::ExprStmt;
                init_s.kids.push_back(std::move(e));
                if (!stmt_pre.empty() || !stmt_temps.empty()) {
                    error = "an if init statement with temporaries is not supported";
                    return false;
                }
            }
            // The condition follows the ';' and is read like the one of a plain if, up to its ')'.
            Node if_s;
            Node cond;
            Node cond_decl;
            bool cond_scoped = false;
            // What the condition makes before it (a temporary: `e && !Trim(e).empty()`) goes after the init statement,
            // inside the scope, and is destroyed once the condition's value is kept, as for a plain if (Round 34,
            // AntiCheatIntegrity.hpp:333; before, it went before the whole scope: "unknown name __bt...").
            const size_t cond_pre_from = stmt_pre.size();
            const size_t cond_temps_from = stmt_temps.size();
            if (!parse_condition(&cond, &cond_decl, &cond_scoped, locals)) return false;
            std::vector<Node> cond_pre(std::make_move_iterator(stmt_pre.begin() + static_cast<std::ptrdiff_t>(cond_pre_from)),
                                       std::make_move_iterator(stmt_pre.end()));
            stmt_pre.resize(cond_pre_from);
            const std::vector<Temp> cond_temps(stmt_temps.begin() + static_cast<std::ptrdiff_t>(cond_temps_from),
                                               stmt_temps.end());
            stmt_temps.resize(cond_temps_from);
            if (!cond_temps.empty()) {
                std::string hidden_name;
                if (!keep_cond_value(&cond, cond_temps, locals, &cond_pre, &hidden_name)) return false;
            }
            Node then_s;
            if (!parse_stmt(&then_s, locals)) return false;
            if_s.kind = Node::If;
            if_s.kids.push_back(std::move(cond));
            if_s.kids.push_back(std::move(then_s));
            if (accept(TElse)) {
                Node else_s;
                if (!parse_stmt(&else_s, locals)) return false;
                if_s.kids.push_back(std::move(else_s));
            }
            close_condition_scope(&if_s, std::move(cond_decl), cond_scoped);
            *out = Node{};
            out->kind = Node::Block;
            out->text = "scope";
            out->kids.push_back(std::move(init_s));
            for (Node& n : cond_pre) out->kids.push_back(std::move(n));
            out->kids.push_back(std::move(if_s));
            std::vector<Node> dt;
            if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
            for (Node& n : dt) out->kids.push_back(std::move(n));
            close_dscope(locals);
            close_scope(locals);
            return true;
        }
    }
    if (is(TIf)) {
        next();
        out->kind = Node::If;
        if (!expect(TLParen, "'('")) return false;
        Node cond;
        Node cond_decl;
        bool cond_scoped = false;
        if (!parse_condition(&cond, &cond_decl, &cond_scoped, locals)) return false;
        Node then_s;
        if (!parse_stmt(&then_s, locals)) return false;
        out->kids.push_back(std::move(cond));
        out->kids.push_back(std::move(then_s));
        if (accept(TElse)) {
            Node else_s;
            if (!parse_stmt(&else_s, locals)) return false;
            out->kids.push_back(std::move(else_s));
        }
        close_condition_scope(out, std::move(cond_decl), cond_scoped);
        return true;
    }
    if (is(TWhile)) {
        next();
        out->kind = Node::While;
        if (!expect(TLParen, "'('")) return false;
        Node cond;
        Node cond_decl;
        bool cond_scoped = false;
        const size_t wpre = stmt_pre.size();
        const size_t wtemps = stmt_temps.size();
        if (!parse_condition(&cond, &cond_decl, &cond_scoped, locals)) return false;
        if (!cond_scoped && !fold_loop_expr(wpre, wtemps, &cond)) return false;
        Node body;
        // while (T x = e) body is { T x = e; if (!x) break; body } on every pass ([stmt.while] 2): x is made and destroyed
        // each time, so a break or continue in the body destroys it too (their bases leave out its scope).
        const size_t loop_base = cond_scoped ? dscopes.size() - 1 : dscopes.size();
        brk_dbase.push_back(loop_base);
        cont_dbase.push_back(loop_base);
        const bool body_ok = parse_stmt(&body, locals);
        brk_dbase.pop_back();
        cont_dbase.pop_back();
        if (!body_ok) return false;
        if (cond_scoped) {
            std::vector<Node> dt;
            if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
            Node leave;
            leave.kind = Node::Block;
            for (const Node& n : dt) leave.kids.push_back(n);
            Node brk;
            brk.kind = Node::Break;
            leave.kids.push_back(std::move(brk));
            Node test;
            test.kind = Node::If;
            Node stay;
            stay.kind = Node::Block;
            test.kids.push_back(std::move(cond));
            test.kids.push_back(std::move(stay));
            test.kids.push_back(std::move(leave));
            Node pass;
            pass.kind = Node::Block;
            pass.text = "scope";
            pass.kids.push_back(std::move(cond_decl));
            pass.kids.push_back(std::move(test));
            pass.kids.push_back(std::move(body));
            for (Node& n : dt) pass.kids.push_back(std::move(n));
            close_dscope(locals);
            close_scope(locals);
            Node always;
            always.kind = Node::IntLit;
            always.number = 1;
            always.type.base = 1;
            out->kids.push_back(std::move(always));
            out->kids.push_back(std::move(pass));
            return true;
        }
        out->kids.push_back(std::move(cond));
        out->kids.push_back(std::move(body));
        return true;
    }
    if (is(TFor)) {
        next();
        out->kind = Node::For;
        if (!expect(TLParen, "'('")) return false;
        if (range_for_ahead()) return parse_range_for(out, locals, stmt_line);
        Node init;
        init.kind = Node::Block;
        init.text = "skip";
        // for (int i = 0; ...): the declaration lives in a scope around the whole loop ([stmt.for]).
        Node decl_init;
        bool decl_scope = false;
        if (is_decl_start() && !is(TStatic)) {
            decl_scope = true;
            push_scope();
            dscopes.emplace_back();
            if (!parse_stmt(&decl_init, locals)) return false;
        } else {
            if (!is(TSemi)) {
                // The init expression's own statements (`t = sc.Next()` with the implicit operator= of a class result;
                // Round 37, Md5Reader.cpp) go into it, as the condition's and the step's do.
                const size_t ipre = stmt_pre.size();
                const size_t itemps = stmt_temps.size();
                if (!parse_expr(0, &init)) return false;
                if (!fold_loop_expr(ipre, itemps, &init)) return false;
            }
            if (!expect(TSemi, "';'")) return false;
        }
        Node cond;
        cond.kind = Node::Block;
        cond.text = "skip";
        if (!is(TSemi)) {
            const size_t cpre = stmt_pre.size();
            const size_t ctemps = stmt_temps.size();
            if (!parse_expr(0, &cond)) return false;
            if (!convert_class(&cond, bool_type())) return false;
            if (!fold_loop_expr(cpre, ctemps, &cond)) return false;
        }
        if (!expect(TSemi, "';'")) return false;
        Node step;
        step.kind = Node::Block;
        step.text = "skip";
        if (!is(TRParen)) {
            const size_t spre = stmt_pre.size();
            const size_t stemps = stmt_temps.size();
            if (!parse_expr(0, &step)) return false;
            if (!fold_loop_expr(spre, stemps, &step)) return false;
        }
        if (!expect(TRParen, "')'")) return false;
        Node body;
        brk_dbase.push_back(dscopes.size());
        cont_dbase.push_back(dscopes.size());
        const bool body_ok = parse_stmt(&body, locals);
        brk_dbase.pop_back();
        cont_dbase.pop_back();
        if (!body_ok) return false;
        out->kids.push_back(std::move(init));
        out->kids.push_back(std::move(cond));
        out->kids.push_back(std::move(step));
        out->kids.push_back(std::move(body));
        if (decl_scope) {
            Node loop = std::move(*out);
            *out = Node{};
            out->kind = Node::Block;
            out->text = "scope";
            out->kids.push_back(std::move(decl_init));
            out->kids.push_back(std::move(loop));
            std::vector<Node> dt;
            if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
            for (Node& n : dt) out->kids.push_back(std::move(n));
            close_dscope(locals);
            close_scope(locals);
        }
        return true;
    }
    if (is(TDo)) {
        next();
        out->kind = Node::Do;
        Node body;
        brk_dbase.push_back(dscopes.size());
        cont_dbase.push_back(dscopes.size());
        const bool body_ok = parse_stmt(&body, locals);
        brk_dbase.pop_back();
        cont_dbase.pop_back();
        if (!body_ok) return false;
        if (!is(TWhile)) {
            error = "expected while";
            return false;
        }
        next();
        if (!expect(TLParen, "'('")) return false;
        Node cond;
        const size_t dpre = stmt_pre.size();
        const size_t dtemps = stmt_temps.size();
        if (!parse_expr(0, &cond)) return false;
        if (!convert_class(&cond, bool_type())) return false;
        if (!fold_loop_expr(dpre, dtemps, &cond)) return false;
        if (!expect(TRParen, "')'")) return false;
        if (!expect(TSemi, "';'")) return false;
        out->kids.push_back(std::move(body));
        out->kids.push_back(std::move(cond));
        return true;
    }
    if (is(TSwitch)) {
        next();
        out->kind = Node::Switch;
        if (!expect(TLParen, "'('")) return false;
        Node cond;
        if (!parse_expr(0, &cond)) return false;
        if (!expect(TRParen, "')'")) return false;
        if (!expect(TLBrace, "'{'")) return false;
        out->kids.push_back(std::move(cond));
        brk_dbase.push_back(dscopes.size());
        struct PopBrk {
            std::vector<size_t>& v;
            ~PopBrk() { v.pop_back(); }
        } pop_brk{brk_dbase};
        while (!is(TRBrace) && !is(TEnd)) {
            Node arm;
            arm.kind = Node::Case;
            if (is(TCase)) {
                next();
                if (!parse_const(&arm.number, "a case value")) return false;
                if (!expect(TColon, "':'")) return false;
            } else if (is(TDefault)) {
                next();
                arm.op = TDefault;
                if (!expect(TColon, "':'")) return false;
            } else {
                error = "expected case or default";
                return false;
            }
            while (!is(TCase) && !is(TDefault) && !is(TRBrace) && !is(TEnd)) {
                Node stmt;
                if (!parse_stmt(&stmt, locals)) return false;
                arm.kids.push_back(std::move(stmt));
            }
            out->kids.push_back(std::move(arm));
        }
        return expect(TRBrace, "'}'");
    }
    if (is(TIdent) && cur().text == "delete") return parse_delete(out);
    if (is(TColonColon) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent && tokens[at + 1].text == "delete") {
        // ::delete p ([expr.delete] 10; Round 43): only the global deallocation functions.
        next();
        global_scope_new_ = true;
        return parse_delete(out);
    }
    if (is(TBreak) || is(TContinue)) {
        const bool is_break = is(TBreak);
        next();
        std::vector<Node> dt;
        const std::vector<size_t>& bases = is_break ? brk_dbase : cont_dbase;
        if (!bases.empty() && !dtor_nodes(bases.back(), &dt)) return false;
        Node jump;
        jump.kind = is_break ? Node::Break : Node::Continue;
        if (dt.empty()) {
            *out = std::move(jump);
        } else {
            out->kind = Node::Block;
            for (Node& n : dt) out->kids.push_back(std::move(n));
            out->kids.push_back(std::move(jump));
        }
        return expect(TSemi, "';'");
    }
    if (is(TReturn)) {
        next();
        std::vector<Node> dt;
        Node ret;
        ret.kind = Node::Return;
        Node value;
        bool has_value = false;
        bool braced_ret = false;
        bool dt_ready = false;
        if (is(TLBrace) && !cur_ret_ref && cur_ret.base == 3 && cur_ret.pointers == 0 && !cur_ret.is_ref &&
            cur_ret.struct_id >= 0) {
            // return {a, b}; ([stmt.return], [dcl.init.list]): the object is made in a hidden local, by a
            // constructor taking the list, or member by member for an aggregate, and that local is returned.
            Local hidden;
            hidden.name = "__br" + std::to_string(rv_count++);
            hidden.type = cur_ret;
            place_local(locals, hidden);
            Type ret_list;
            if (obj_needs_ctor(cur_ret) && tokens[at + 1].kind != TRBrace && init_list_ctor_at(cur_ret.struct_id, &ret_list)) {
                // return {a, b, c}; for a class with an initializer-list constructor (a vector): that constructor is
                // preferred for a list that is not empty ([over.match.list]).
                Node list;
                if (!init_list_temp(ret_list, &list)) return false;
                std::vector<Node> largs;
                largs.push_back(std::move(list));
                Node call;
                if (!special_call(cur_ret.struct_id, "<ctor>", node_addr(node_name(hidden.name)), std::move(largs), &call))
                    return false;
                stmt_pre.push_back(std::move(call));
            } else if (obj_needs_ctor(cur_ret)) {
                next();
                std::vector<Node> cargs;
                while (!is(TRBrace) && !is(TEnd)) {  // a trailing comma is allowed ([dcl.init] 1)
                    Node a;
                    // An item that is itself a braced list (`return {true, {}};` for a struct with a std::string member,
                    // AppRestart.hpp; Round 42, before "expected an expression") is kept for the constructor or member it
                    // goes to, as in a declaration ([dcl.init.list] 3, [dcl.init.aggr] 4.2).
                    if (is(TLBrace)) {
                        if (!braced_arg(&a)) return false;
                    } else if (!parse_expr(1, &a)) {
                        return false;
                    }
                    cargs.push_back(std::move(a));
                    if (!accept(TComma)) break;
                }
                if (!expect(TRBrace, "'}'")) return false;
                Node call;
                if (!special_call(cur_ret.struct_id, "<ctor>", node_addr(node_name(hidden.name)), std::move(cargs), &call))
                    return false;
                stmt_pre.push_back(std::move(call));
            } else {
                Node init;
                if (!parse_init(&init)) return false;
                stmt_pre.push_back(make_in_place_stmt(hidden.name, std::move(init)));
            }
            value = node_name(hidden.name);
            braced_ret = true;
        }
        if (braced_ret || !accept(TSemi)) {
            if (!braced_ret && !parse_expr(0, &value)) return false;
            if (lam_probe && !lam_probe_seen && !braced_ret && (lam_probe_fn.empty() || lam_probe_fn == current_fn)) {
                Type seen;
                if (static_type(value, &seen)) {
                    // A reference: a name declared as one, or the call of a function that returns one (the call is
                    // read through, see reference_result).
                    lam_probe_ref = seen.is_ref || (value.kind == Node::Unary && value.op == TStar && !value.kids.empty() &&
                                                    value.kids[0].kind == Node::Call);
                    seen.is_ref = false;
                    seen.pconst = false;
                    if (seen.is_array()) {
                        seen = array_decay(seen);
                    }
                    lam_probe_type = seen;
                    lam_probe_seen = true;
                }
            }
            if (!braced_ret && cur_ret.base != 3 && cur_ret.base != 0 && !cur_ret_ref && !convert_class(&value, cur_ret))
                return false;
            if (!braced_ret && !cur_ret_ref) {
                std::string what;
                if (cur_ret.deduce == 0 && !lam_probe && arith_ptr_mismatch(value, cur_ret, &what)) {  // [stmt.return] 2 (Round 37; Round 46: not while a lambda's result is still being worked out, it is int then)
                    error = what;
                    return false;
                }
                class_ptr_convert(&value, cur_ret);  // return derived; as a Base* (Round 29)
            }
            if (!braced_ret && !cur_ret_ref && cur_ret.base == 3 && cur_ret.pointers == 0 && !cur_ret.is_array() &&
                value.kind == Node::Assign && value.op == TAssign && has_effects(value.kids[0])) {
                // `return sAnim[x] = S(p) * q;` of a class (ModelImportCharacter.cpp; Round 39): the result is copied
                // from the assigned object, reached through a pointer so the map is looked up once ([expr.ass] 1,
                // [stmt.return] 2). Before, "not an address: an assignment".
                Node chain = value;
                if (assign_address(&chain)) {
                    Node star;
                    star.kind = Node::Unary;
                    star.op = TStar;
                    star.kids.push_back(std::move(chain));
                    value = std::move(star);
                }
            }
            {
                // `return [lookup](...) {...};` in a lambda whose result is deduced (Round 39, OkayScriptVM_Tween.cpp's
                // `setting`): the result type is the closure class the first read of the body made, the value is the
                // one this read made from the same tokens. They are one type ([expr.prim.lambda.closure] 1): the value
                // is read as an object of the result's class and copied from (before, the value was taken as an
                // aggregate initializer of the result class, element by element: "cannot deduce template arguments").
                Type vt;
                if (!braced_ret && !cur_ret_ref && cur_ret.base == 3 && cur_ret.pointers == 0 && !cur_ret.is_array() &&
                    cur_ret.struct_id >= 0 && static_type(value, &vt) && vt.base == 3 && vt.pointers == 0 &&
                    !vt.is_array() && same_lambda_closure(vt.struct_id, cur_ret.struct_id)) {
                    vt.is_ref = false;
                    if (value.kind != Node::Name && cur_locals != nullptr) value = node_name(materialize_temp(vt, std::move(value)));
                    Type rp = cur_ret;
                    rp.is_ref = false;
                    rp.is_const = false;
                    rp.pointers = 1;
                    Node star;
                    star.kind = Node::Unary;
                    star.op = TStar;
                    star.kids.push_back(cast_node(rp, node_addr(std::move(value))));
                    value = std::move(star);
                }
            }
            Type value_type;
            // return 0; or return nullptr; or return p; for a class result: copy-initialization of the result from a
            // value that is not an object, by the converting constructor ([stmt.return] 2, [dcl.init] 17.6.3).
            const bool by_conversion =
                !braced_ret && !cur_ret_ref && cur_ret.base == 3 && cur_ret.pointers == 0 && !cur_ret.is_ref &&
                !cur_ret.is_array() && cur_ret.struct_id >= 0 && obj_needs_ctor(cur_ret) && static_type(value, &value_type) &&
                !(value_type.base == 3 && value_type.pointers == 0 && !value_type.is_array() &&
                  (value_type.struct_id == cur_ret.struct_id || derives_from(value_type.struct_id, cur_ret.struct_id)));
            // (An object of another class is converted too, Round 33: `return [a](int k) { ... };` in a function that
            // returns std::function copied the closure's bytes into the function object: silent wrong code, a call read
            // whatever was in its holder pointer.)
            // return s; of an object that is not this function's own local and not a temporary (a reference parameter,
            // a member, a global, *p, a[i]): the result is copy-initialized from it ([stmt.return] 2,
            // [class.copy.ctor]) by the copy constructor. Before Round 31 its bytes were copied: the result shared the
            // source's heap memory (std::string's buffer), and the result's destructor freed it under the source
            // ("return text_;" in path::string()).
            const bool by_copy =
                !by_conversion && !braced_ret && !cur_ret_ref && cur_ret.base == 3 && cur_ret.pointers == 0 &&
                !cur_ret.is_ref && !cur_ret.is_array() && cur_ret.struct_id >= 0 && copy_ctor(cur_ret.struct_id) != nullptr &&
                static_type(value, &value_type) && value_type.base == 3 && value_type.pointers == 0 &&
                !value_type.is_array() && value_type.struct_id >= 0 && return_needs_copy(value, value_type);
            if (by_conversion || by_copy) {
                // The object is made in a hidden local that becomes the result (as for return {a, b}).
                Local hidden;
                hidden.name = "__br" + std::to_string(rv_count++);
                hidden.type = cur_ret;
                if (by_copy) hidden.type.is_const = false;
                place_local(locals, hidden);
                std::vector<Node> cargs;
                cargs.push_back(std::move(value));
                Node call;
                if (!special_call(cur_ret.struct_id, "<ctor>", node_addr(node_name(hidden.name)), std::move(cargs), &call))
                    return false;
                stmt_pre.push_back(std::move(call));
                value = node_name(hidden.name);
            }
            has_value = true;
            if (!expect(TSemi, "';'")) return false;
            dtor_skip.clear();
            if (value.kind == Node::Name && !cur_ret_ref && obj_needs_dtor(cur_ret)) {
                // return x; where x is a local object of the result class, or a temporary made for this
                // statement: the object itself becomes the result, so its destructor does not run here.
                if (value.text.compare(0, 4, "__bt") == 0 || value.text.compare(0, 4, "__br") == 0 ||
                    value.text.compare(0, 4, "__tn") == 0) {  // __tn: the chosen value of c ? a : b
                    for (size_t ti = 0; ti < stmt_temps.size(); ++ti)
                        if (stmt_temps[ti].name == value.text) {
                            // Recorded for unwinding (Round 38): the record still ends with the statement.
                            if (!stmt_temps[ti].rec.empty() && !stmt_temps[ti].handed)
                                stmt_temps[ti].kept = true;
                            else
                                stmt_temps.erase(stmt_temps.begin() + static_cast<std::ptrdiff_t>(ti));
                            break;
                        }
                } else {
                    for (const auto& scope : dscopes)
                        for (const DObj& d : scope)
                            if (d.kind == 0 && d.count == 0 && d.name == value.text && d.sid == cur_ret.struct_id)
                                dtor_skip = value.text;
                }
            }
            if (!dtor_nodes(fn_dbase, &dt)) return false;
            dtor_skip.clear();
            dt_ready = true;
            if (cur_ret_ref) value = node_addr(std::move(value));  // a reference result is the address
            // Hidden argument copies of the return expression go first.
            std::vector<Node> tdt;
            for (size_t i = stmt_temps.size(); i-- > 0;) {
                Node call;
                if (!temp_end_call(stmt_temps[i], &call))
                    return false;
                tdt.push_back(std::move(call));
            }
            stmt_temps.clear();
            dt.insert(dt.begin(), std::make_move_iterator(tdt.begin()), std::make_move_iterator(tdt.end()));
        } else if (cur_special == 1) {
            value = node_name("this");
            has_value = true;
        }
        if (!dt_ready && !dtor_nodes(fn_dbase, &dt)) return false;
        if (dt.empty()) {
            if (has_value) ret.kids.push_back(std::move(value));
            *out = std::move(ret);
            return true;
        }
        // The value is computed first, then the objects are destroyed, then the function returns.
        out->kind = Node::Block;
        if (has_value) {
            Local hidden;
            hidden.name = "__rv" + std::to_string(rv_count++);
            hidden.type = cur_ret;
            place_local(locals, hidden);
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;
            assign.kids.push_back(node_name(hidden.name));
            assign.kids.push_back(std::move(value));
            Node stmt;
            stmt.kind = Node::ExprStmt;
            stmt.kids.push_back(std::move(assign));
            out->kids.push_back(std::move(stmt));
            for (Node& n : dt) out->kids.push_back(std::move(n));
            ret.kids.push_back(node_name(hidden.name));
        } else {
            for (Node& n : dt) out->kids.push_back(std::move(n));
        }
        out->kids.push_back(std::move(ret));
        return true;
    }
    if (!temporary_expr_stmt_ahead() && is_decl_start()) {
        bool is_typedef = false;
        bool is_static = false;
        bool is_const = false;
        pending_tls = false;
        while (is(TTypedef) || is(TStatic) || is(TConst)) {
            if (accept(TTypedef)) is_typedef = true;
            else if (accept(TStatic)) is_static = true;
            else if (accept(TConst)) is_const = true;
        }
        local_decl_tls = take_tls();
        Type type;
        bool imp = false;
        bool exp = false;
        if (!is_typedef && is(TIdent) && cur().text == "auto") {
            // auto x = e; ([dcl.spec.auto]): the type of e, without a reference, a top-level const or an array.
            next();
            const size_t at_declarator = at;
            size_t k = at;
            if (binding_ahead()) {
                // auto [a, b] = e; ([dcl.struct.bind]): the initializer is read first, to learn the type.
                while (k < tokens.size() && tokens[k].kind != TRBrack && tokens[k].kind != TEnd) ++k;
                if (k + 1 >= tokens.size() || tokens[k + 1].kind != TAssign) {
                    error = "a structured binding needs an initializer";
                    return false;
                }
                at = k + 2;
                Node init;
                if (!parse_init(&init)) return false;
                Type t;
                if (!static_type(init, &t)) {
                    error = "cannot work out the type of the structured binding";
                    return false;
                }
                t.is_ref = false;
                t.pconst = false;
                has_preset = true;
                preset_init = std::move(init);
                preset_end = at;
                at = at_declarator;
                const bool ok = parse_binding_decl(t, is_const, out, locals, stmt_line);
                has_preset = false;
                return ok;
            }
            while (k < tokens.size() && (tokens[k].kind == TAmp || tokens[k].kind == TStar || tokens[k].kind == TConst)) ++k;
            if (!(k + 1 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TAssign)) {
                error = "auto needs a name and an initializer";
                return false;
            }
            at = k + 2;
            Node init;
            if (!parse_init(&init)) return false;
            const size_t after_init = at;
            Type t;
            if (!static_type(init, &t)) {
                error = "cannot work out the type of the auto variable";
                return false;
            }
            t.is_ref = false;
            t.pconst = false;
            if (t.is_array()) {
                t = array_decay(t);
            }
            if (tokens[at_declarator].kind == TStar && t.pointers > 0) t.pointers -= 1;
            at = at_declarator;
            type = t;
            has_preset = true;
            preset_init = std::move(init);
            preset_end = after_init;
        } else if (!parse_type(&type, &imp, &exp)) {
            return false;
        }
        if (!is_typedef && is(TSemi)) {
            next();
            out->kind = Node::Block;
            return true;
        }
        Type declared_type = type;
        bool more = true;
        Node combined;
        combined.kind = Node::Block;
        size_t count = 0;
        while (more) {
            Node one;
            if (!parse_local_decl_one(declared_type, is_typedef, is_static, is_const, &one, locals, stmt_line, &more))
                return false;
            ++count;
            if (!more && count == 1) {
                *out = std::move(one);
                return true;
            }
            combined.kids.push_back(std::move(one));
        }
        *out = std::move(combined);
        return true;
    }
    out->kind = Node::ExprStmt;
    Node expr;
    if (!parse_expr(0, &expr)) return false;
    {
        // f(); where f returns a class in memory: the result goes into a hidden local that is destroyed after the statement.
        Type result;
        if (expr.kind == Node::Call && cur_locals != nullptr && static_type(expr, &result) && result.base == 3 &&
            result.pointers == 0 && !result.is_ref && !result.is_array() && result.struct_id >= 0 && !fits_register(result)) {
            Local hidden;
            hidden.name = "__bt" + std::to_string(tmp_count++);
            hidden.type = result;
            place_local(cur_locals, hidden);
            Node assign;
            assign.kind = Node::Assign;
            assign.op = TAssign;
            assign.number = 1;
            assign.kids.push_back(node_name(hidden.name));
            assign.kids.push_back(std::move(expr));
            expr = std::move(assign);
            if (class_needs_dtor(structs[static_cast<size_t>(result.struct_id)]))
                stmt_temps.push_back(Temp{hidden.name, result.struct_id});
        }
    }
    out->kids.push_back(std::move(expr));
    return expect(TSemi, "';'");
}

// One declarator of a local declaration `T a = 1, *b;` ([dcl.dcl]): type is the part before the first
// declarator. *more tells whether a ',' followed, so another declarator of the same type comes next.
bool Parser::parse_local_decl_one(const Type& type, bool is_typedef, bool is_static, bool is_const, Node* out,
                                  std::vector<Local>* locals, int stmt_line, bool* more) {
    Declarator decl;
    std::vector<Node> ctor_args;
    bool have_ctor_args = false;
    Node paren_init;
    bool have_paren_init = false;
    const bool init_list_copy = !is_typedef && type.pointers == 0 && is_init_list_class(type) && is(TIdent) &&
                                at + 2 < tokens.size() && tokens[at + 1].kind == TAssign && tokens[at + 2].kind == TLBrace;
    // static const std::initializer_list<const char*> names = {"long", "short"}; (Round 33, JsLibNumber.cpp): own
    // simplification, the list and its array are made again each time control passes the declaration (an automatic
    // object), which reads the same as one static list while the elements are constants; only their addresses differ
    // from one pass to the next.
    if (init_list_copy) is_static = false;
    if (init_list_copy) {
        // std::initializer_list<T> x = {a, b, c}; ([dcl.init.list] 3.10, [support.initlist]): x refers to an array of
        // the elements. Before Round 33 the braces were read as the list's own two members (x.size() was 5 for {4, 5,
        // 6}): the list is made as for an argument and x is copied from it.
        decl.name = cur().text;
        decl.type = type;
        next();
        next();
        Node list;
        if (!init_list_temp(type, &list)) return false;
        ctor_args.push_back(std::move(list));
        have_ctor_args = true;
    } else if (!is_typedef && obj_needs_ctor(type) && is(TIdent) && at + 1 < tokens.size() &&
        (tokens[at + 1].kind == TLParen || tokens[at + 1].kind == TLBrace)) {
        // C x(args); and C x{args}; the arguments go to a constructor.
        decl.name = cur().text;
        decl.type = type;
        next();
        const bool braced_args = is(TLBrace);
        Type list_type;
        if (braced_args && tokens[at + 1].kind != TRBrace && init_list_ctor_at(type.struct_id, &list_type)) {
            Node list;
            if (!init_list_temp(list_type, &list)) return false;
            ctor_args.push_back(std::move(list));
            have_ctor_args = true;
        } else if (braced_args && tokens[at + 1].kind != TRBrace && has_nested_braces_ahead() &&
                   aggregate_with_defaults(type.struct_id, std::vector<Node>(2))) {
            // S x{{1, 2}, {3, 4}}; for an aggregate whose members have constructors (struct Set { Vec3 a, b; }): the
            // object is made member by member as S{...} makes it ([dcl.init.aggr]), then x is made from it.
            Node made;
            if (!braced_temp(type.struct_id, &made)) return false;
            ctor_args.push_back(std::move(made));
            have_ctor_args = true;
        } else {
        next();
        if (braced_args) {
            if (!is(TRBrace)) {
                do {
                    Node a;
                    // An argument that is itself a braced list (`Ray r{{0, 0, 10}, {0, 0, -1}};` for Ray(const Vec3&,
                    // const Vec3&), tests/test_edit_transform.cpp; Round 42, before "expected an expression") is kept
                    // for the parameter it goes to, as in a call ([dcl.init.list] 3.7, [over.ics.list]).
                    if (is(TLBrace)) {
                        if (!braced_arg(&a)) return false;
                    } else if (!parse_expr(1, &a)) {
                        return false;
                    }
                    ctor_args.push_back(std::move(a));
                } while (accept(TComma) && !is(TRBrace));
            }
            if (!expect(TRBrace, "'}'")) return false;
        } else if (!parse_call_args(&ctor_args)) {
            return false;
        }
        have_ctor_args = true;
        }
    } else if (!is_typedef && !obj_needs_ctor(type) && !type.is_array() &&
               [&]() {
                   // `int x(5);` and `int* p(&v);` ([dcl.init]): direct-initialisation of a scalar or an aggregate, when
                   // what is in the parentheses is an expression and not a parameter list.
                   size_t k = at;
                   while (k < tokens.size() && tokens[k].kind == TStar) ++k;
                   if (!(k + 2 < tokens.size() && tokens[k].kind == TIdent && tokens[k + 1].kind == TLParen &&
                         tokens[k + 2].kind != TRParen))
                       return false;
                   const size_t save = at;
                   at = k + 2;
                   const bool is_type = is_decl_start();
                   at = save;
                   return !is_type;
               }()) {
        decl.type = type;
        while (accept(TStar)) ++decl.type.pointers;
        decl.name = cur().text;
        next();
        next();
        if (!parse_expr(1, &paren_init)) return false;
        if (!expect(TRParen, "')'")) return false;
        have_paren_init = true;
    } else if (!parse_declarator(type, &decl)) {
        return false;
    }
    if (is_typedef) {
        decl.type.is_const = is_const;
        declare_block_tdef(decl.name);
        typedefs[decl.name] = decl.type;
        return end_decl(more);
    }
    if (decl.is_function) {
        error = "a function cannot be nested";
        return false;
    }
    decl.type.is_const = is_const;
    if (decl.type.base == 3 && decl.type.pointers == 0 && !decl.type.is_ref && decl.type.struct_id >= 0 &&
        structs[static_cast<size_t>(decl.type.struct_id)].incomplete) {
        error = "variable " + decl.name + " has the incomplete type " + structs[static_cast<size_t>(decl.type.struct_id)].name;
        return false;
    }
    Local local;
    local.name = decl.name;
    local.type = decl.type;
    local.is_const = is_const && decl.type.pointers == 0;  // `const T* p` is a pointer to const: p itself may change
    local.is_static = is_static;
    Node init;
    bool has_init = false;
    const bool preset = has_preset && (is(TAssign) || is(TColon));
    Type list_type_local;
    // The point of declaration is after the declarator and before the initializer ([basic.scope.pdecl] 1): in
    // `long k = sizeof(k);` k is the new variable even when an outer k exists, `void* p = &p;` points at itself, and
    // `std::function<void(T*)> walk = [&](T* t) { ... walk(c); ... }` captures itself (Round 30 did this only for a
    // lambda initializer; Round 31 for every local whose type is known before the initializer is read). Not for a
    // static local (its storage is named after the initializer is read), an array without a length or `auto` (their
    // types come from the initializer).
    bool placed_early = false;
    size_t placed_at = 0;
    if (!preset && !is_static && !is_typedef && (is(TAssign) || (is(TLBrace) && !have_ctor_args)) &&
        decl.type.array_len != 0) {
        place_local(locals, local);
        placed_early = true;
        placed_at = locals->size() - 1;
    }
    if (preset || have_paren_init || accept(TAssign) || (is(TLBrace) && !have_ctor_args)) {
        if (preset) {
            init = std::move(preset_init);
            at = preset_end;
            has_preset = false;
        } else if (have_paren_init) {
            init = std::move(paren_init);
        } else if (is(TLBrace) && !decl.type.is_array() && obj_needs_ctor(decl.type) &&
                   tokens[at + 1].kind != TRBrace && init_list_ctor_at(decl.type.struct_id, &list_type_local)) {
            // C x = {a, b}; for a class with an initializer-list constructor.
            Node list;
            if (!init_list_temp(list_type_local, &list)) return false;
            ctor_args.push_back(std::move(list));
            have_ctor_args = true;
            has_init = false;
            init = Node{};
            init.kind = Node::Block;
            init.text = "skipped";
        } else if (!parse_init(&init)) {
            return false;
        }
        if (init.kind == Node::Block && init.text == "skipped") has_init = false; else
        has_init = true;
        if (!decl.type.is_array() && decl.type.base != 3 && decl.type.base != 0 && !convert_class(&init, decl.type))
            return false;
        if (has_init && !decl.type.is_array()) {
            // Base* p = derived; and Base& r = derived; with several bases (Round 29): the base subobject.
            Type from;
            int vk = 0;
            int vrel = 0;
            if (decl.type.is_ref && decl.type.base == 3 && decl.type.pointers == 0 && decl.type.struct_id >= 0 &&
                static_type(init, &from) && from.base == 3 && from.pointers == 0 && !from.is_array() &&
                (base_offset(from.struct_id, decl.type.struct_id) > 0 ||
                 vbase_route(from.struct_id, decl.type.struct_id, &vk, &vrel))) {
                // (Round 40: through a virtual base, the subobject is found through the object's table.)
                Node sub;
                sub.kind = Node::Unary;
                sub.op = TStar;
                sub.kids.push_back(base_subobject(node_addr(std::move(init)), from.struct_id, decl.type.struct_id));
                init = std::move(sub);
            } else if (!decl.type.is_ref) {
                std::string what;
                if (arith_ptr_mismatch(init, decl.type, &what)) {
                    error = what;
                    return false;
                }
                class_ptr_convert(&init, decl.type);
            }
        }
        if (has_init && !is_static && decl.type.is_ref && decl.type.base == 3 && decl.type.pointers == 0 &&
            !decl.type.is_array() && decl.type.struct_id >= 0) {
            // const T& k = f(); with f returning a T: the temporary lives as long as the reference ([class.temporary] 6;
            // Round 33, ActionList.cpp's `const std::string& k = Str(c, i);`, before "not an address"). It is a hidden
            // local of the block, made in place by the call (or moved from the statement's temporary) and destroyed at
            // the end of the block like a named object; the reference is bound to it.
            Type from;
            const bool prvalue_call = init.kind == Node::Call && static_type(init, &from) && from.base == 3 &&
                                      from.pointers == 0 && !from.is_ref && !from.is_array() && from.struct_id == decl.type.struct_id;
            const bool stmt_temp = init.kind == Node::Name && init.text.compare(0, 4, "__bt") == 0 && static_type(init, &from) &&
                                   from.base == 3 && from.pointers == 0 && !from.is_array() && from.struct_id == decl.type.struct_id;
            if (prvalue_call || stmt_temp) {
                Local held;
                held.name = held_local("__lx", decl.type, locals);
                held.type = locals->back().type;
                if (prvalue_call) {
                    out->kids.push_back(init_stmt(held.name, std::move(init)));
                } else {
                    std::vector<Node> margs;
                    margs.push_back(std::move(init));
                    Node call;
                    if (!special_call(held.type.struct_id, "<ctor>", node_addr(node_name(held.name)), std::move(margs), &call))
                        return false;
                    out->kids.push_back(std::move(call));
                }
                if (obj_needs_dtor(held.type)) {
                    std::vector<Node> rec_nodes;
                    const long rec_before = eh_records_given_;
                    eh_push_object(&rec_nodes, node_addr(node_name(held.name)), held.type.struct_id, 0, locals);
                    for (Node& n : rec_nodes) out->kids.push_back(std::move(n));
                    DObj obj;
                    obj.rec = record_given_since(rec_before);
                    obj.name = held.name;
                    obj.sid = held.type.struct_id;
                    if (dscopes.empty()) dscopes.emplace_back();
                    dscopes.back().push_back(std::move(obj));
                }
                init = node_name(held.name);
            }
        }
        if (has_init && !is_static && decl.type.is_ref && !decl.type.is_array() && converted_ref_arg(decl.type, init)) {
            // const int& r = b; with b an unsigned char (or a bit-field), const double& d = i;: the reference is bound to
            // a temporary of its own type made from the value, which lives as long as the reference ([dcl.init.ref]
            // 5.4.2, [class.temporary] 6; Round 41: before, r was bound to b itself and read four bytes of it).
            const std::string held = held_local("__lx", decl.type, locals);
            out->kids.push_back(init_stmt(held, std::move(init)));
            init = node_name(held);
        }
        if (init.kind == Node::Block && init.text == "init" && decl.type.array_len != 0) init = elide_braces(decl.type, init);
        if (init.kind == Node::Block && init.text == "init" && !is_static) memptr_fix_list(decl.type, &init);
        if (!fix_unsized(&decl.type, init)) return false;
        if (init.kind == Node::StringLit && decl.type.is_array() && decl.type.more.empty() && decl.type.pointers == 0 &&
            decl.type.base == 2) {
            // char s[] = "text"; in a function ([dcl.init.string]): the characters and the zero are stored element by
            // element (before, the literal's address was stored in the array's first bytes).
            Node list;
            list.kind = Node::Block;
            list.text = "init";
            for (size_t ci = 0; ci <= init.text.size() && static_cast<int>(ci) < decl.type.array_len; ++ci) {
                Node ch;
                ch.kind = Node::IntLit;
                ch.type.base = 1;
                ch.number = ci < init.text.size() ? static_cast<uint64_t>(static_cast<unsigned char>(init.text[ci])) : 0;
                list.kids.push_back(std::move(ch));
            }
            init = std::move(list);
        }
        local.type = decl.type;
        if (has_init && !decl.type.is_array() && init.kind != Node::Block && decl.type.base == 3 &&
            decl.type.pointers == 0 && decl.type.struct_id >= 0)
            retype_const_twin(decl.type.struct_id, &init);
        if (has_init && !decl.type.is_array() && init.kind != Node::Block) {
            // The initializer must convert to the variable's type (Round 43, [dcl.init] 17.6.3, [over.match.copy]): an
            // object of an unrelated class was accepted and its bytes copied (`B b = a;`, `int n = a;`), and an explicit
            // constructor was used for `C c = a;`.
            if (!class_copy_init_ok(decl.type, init, have_paren_init)) return false;
            Type from;
            if (decl.type.base == 3 && decl.type.pointers == 0 && !decl.type.is_ref && decl.type.struct_id >= 0 &&
                class_object_type(init, &from) &&
                from.struct_id != decl.type.struct_id && !derives_from(from.struct_id, decl.type.struct_id) &&
                !converts_by_ctor(decl.type.struct_id, init, from)) {
                // B b = e; with a conversion function of e's class to B: it makes the B ([over.match.copy] 1.2).
                if (const Method* cm = conv_to_class(from.struct_id, decl.type.struct_id, true)) {
                    std::vector<Node> none;
                    Node converted;
                    const std::string cname = cm->name;
                    if (!method_call(&converted, std::move(init), false, cname, {}, &none)) return false;
                    init = std::move(converted);
                }
            }
        }
        if (!is_static && wants_copy(decl.type, init)) {
            // C x = y; with y an object of the class: the copy constructor.
            ctor_args.push_back(std::move(init));
            have_ctor_args = true;
            has_init = false;
        }        else if (!is_static && !decl.type.is_array() && obj_needs_ctor(decl.type) && init.kind != Node::Block) {
            // C x = value; with a value that is not an object of a class (std::string s = "abc"; V v = 5;): a converting
            // constructor makes x from it ([dcl.init], copy-initialisation, with the copy elided).
            Type from;
            // An object of another class that a constructor takes (a lambda for std::function) is converted the same
            // way ([over.match.copy]).
            if (static_type(init, &from) &&
                (!(from.base == 3 && from.pointers == 0 && !from.is_array()) ||
                 (from.struct_id != decl.type.struct_id && !derives_from(from.struct_id, decl.type.struct_id) &&
                  (converts_by_ctor(decl.type.struct_id, init, from) || has_ctor_template_taking(decl.type.struct_id, 1))))) {
                ctor_args.push_back(std::move(init));
                have_ctor_args = true;
                has_init = false;
            }
        }
    }
    if (local.is_const && has_init && init.kind == Node::IntLit && init.type.base < 5 && decl.type.pointers == 0 &&
        !decl.type.is_array() && !decl.type.is_ref && (decl.type.base == 1 || decl.type.base == 2 || decl.type.base == 4)) {
        local.has_cval = true;
        local.cval = init.number;
    }
    if (local.is_const && has_init && init.kind == Node::IntLit && (init.type.base == 5 || init.type.base == 6) &&
        decl.type.pointers == 0 && !decl.type.is_array() && !decl.type.is_ref && decl.type.base == init.type.base) {
        local.float_cval = true;
        local.cval = init.number;
    }
    bool static_dyn = false;
    std::vector<DynLeaf> static_leaves;
    if (is_static) {
        Global global;
        global.name = current_fn + "_" + decl.name + "_" + std::to_string(globals.size());
        global.type = decl.type;
        global.is_static = true;
        global.bss = true;
        if (has_init && obj_needs_ctor(decl.type) && !decl.type.is_array() && !(init.kind == Node::Block && init.text == "init")) {
            static_dyn = true;  // static C x = value; : a constructor under the guard below
        } else if (has_init && decl.type.is_array() && decl.type.more.empty() && decl.type.base == 3 &&
                   decl.type.pointers == 0 && (obj_needs_ctor(decl.type) || obj_needs_dtor(decl.type)) &&
                   init.kind == Node::Block && init.text == "init") {
            // static C a[] = {x, y}; : the elements are made under the guard below, each by its constructor.
        } else if (has_init) {
            global.bss = false;
            // A static array of string pointers: the addresses are relocations. A part that is not a constant
            // (static T v = f();) is stored the first time control passes the declaration, under a guard ([stmt.dcl]).
            if (!flatten_dyn(decl.type, init, &global, &static_leaves)) return false;
            has_init = false;
        }
        global.tls = local_decl_tls;
        if (cur_fn_inline && !global.tls) {
            // A static local of an inline function: one object in the program ([dcl.inline] 6), in a COMDAT section
            // named from the function's symbol, the variable's name and its number among the function's static locals
            // of that name, the same in every file (Round 36; Global::comdat).
            std::string base = "__okay_sl_";
            for (char c : cur_fn_symbol) base += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '$';
            base += "_" + decl.name + "_";
            int k = 0;
            while (true) {
                bool used = false;
                for (const Global& g : globals)
                    if (g.name == base + std::to_string(k)) used = true;
                if (!used) break;
                ++k;
            }
            global.name = base + std::to_string(k);
            global.is_static = false;
            global.comdat = true;
        }
        local.symbol = global.name;
        globals.push_back(global);
    }
    if (!placed_early) {
        place_local(locals, local);
    } else {
        // What the initializer taught: a constant's value (`const int k = 8;`).
        Local& placed = (*locals)[placed_at];
        placed.has_cval = local.has_cval;
        placed.float_cval = local.float_cval;
        placed.cval = local.cval;
        placed.is_const = local.is_const;
    }
    out->kind = Node::Block;
    Node static_prvalue;  // static C x = f(); with f returning a C: f writes x itself ([dcl.init], [class.copy.elision])
    if (static_dyn && obj_needs_ctor(decl.type) && !decl.type.is_array() && !(init.kind == Node::Block && init.text == "init")) {
        if (class_prvalue(decl.type, init)) {
            static_prvalue.kind = Node::Assign;
            static_prvalue.op = TAssign;
            static_prvalue.number = 1;
            static_prvalue.kids.push_back(node_name(decl.name));
            static_prvalue.kids.push_back(std::move(init));
        } else {
            // static C x = value; : the constructor that takes the value, under the guard below.
            ctor_args.push_back(std::move(init));
            have_ctor_args = true;
        }
        has_init = false;
    }
    if (!static_leaves.empty()) {
        if (obj_needs_ctor(decl.type) || obj_needs_dtor(decl.type)) {
            error = "a static local object with a destructor and an initializer that is not constant is not supported";
            return false;
        }
        Node then_block;
        if (!static_guard_block(local.symbol, &then_block)) return false;
        Node stores;
        stores.kind = Node::Block;
        stores.line = stmt_line;
        stores.kids = dyn_leaf_stmts(decl.name, decl.type, &static_leaves);
        finish_static_guard(&then_block, std::move(stores), local.symbol, out);
        return end_decl(more);
    }
    if (decl.type.base == 3 && decl.type.pointers == 0 && !decl.type.is_ref && decl.type.struct_id >= 0 &&
        structs[static_cast<size_t>(decl.type.struct_id)].poly) {
        // The table pointer is set where the object is declared (an array or static object gets
        // it from its constructors).
        if (!decl.type.is_array() && !is_static) {
        const StructDef& cls = structs[static_cast<size_t>(decl.type.struct_id)];
        Node table_name;
        table_name.kind = Node::Name;
        table_name.text = cls.vtable_sym;
        Node table_addr;
        table_addr.kind = Node::Unary;
        table_addr.op = TAmp;
        table_addr.kids.push_back(std::move(table_name));
        Node as_ptr;
        as_ptr.kind = Node::Unary;
        as_ptr.type.base = 0;
        as_ptr.type.pointers = 2;
        as_ptr.kids.push_back(std::move(table_addr));
        Node object;
        object.kind = Node::Name;
        object.text = decl.name;
        Node field;
        field.kind = Node::Field;
        field.op = TDot;
        field.text = "__vptr";
        field.kids.push_back(std::move(object));
        Node store;
        store.kind = Node::Assign;
        store.op = TAssign;
        store.kids.push_back(std::move(field));
        store.kids.push_back(std::move(as_ptr));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.line = stmt_line;
        stmt.kids.push_back(std::move(store));
        out->kids.push_back(std::move(stmt));
        }
    }
    if (obj_needs_ctor(decl.type) || obj_needs_dtor(decl.type)) {
        const int sid = decl.type.struct_id;
        if (is_static) {
            // A static local object: built the first time control reaches the declaration (a
            // guard flag in a hidden global), destroyed by the program end function.
            if (decl.type.is_array()) {
                // static C a[N]; or static C a[] = {...}; ([stmt.dcl] 3): every element is made the first time control
                // passes the declaration, under the guard, and the whole array is destroyed at the program end.
                if (!decl.type.more.empty() && has_init) {
                    error = "a static local array of objects of more than one dimension takes no initializer";
                    return false;
                }
                Node then_block;
                if (!static_guard_block(local.symbol, &then_block)) return false;
                Node calls_block;
                calls_block.kind = Node::Block;
                calls_block.line = stmt_line;
                if (has_init) {
                    if (!array_init_calls(local.symbol, decl.type, init, &calls_block.kids)) return false;
                } else if (obj_needs_ctor(decl.type)) {
                    Node loop;
                    if (!element_loop(local.symbol, decl.type.array_len, false, sid, "<ctor>", &loop)) return false;
                    calls_block.kids.push_back(std::move(loop));
                }
                finish_static_guard(&then_block, std::move(calls_block), local.symbol, out);
                if (obj_needs_dtor(decl.type)) {
                    GlobalObj g;
                    g.name = local.symbol;
                    g.sid = sid;
                    g.count = decl.type.array_len;
                    g.guard = local.symbol + "_guard";
                    static_objs.push_back(std::move(g));
                }
                return end_decl(more);
            }
            if (has_init) {
                error = "a static local object takes no braced initializer";
                return false;
            }
            Node then_block;
            if (!static_guard_block(local.symbol, &then_block)) return false;
            Node call;
            if (static_prvalue.kind == Node::Assign) {
                call.kind = Node::ExprStmt;
                call.kids.push_back(std::move(static_prvalue));
            } else if (obj_needs_ctor(decl.type)) {
                if (!special_call(sid, "<ctor>", node_addr(node_name(local.symbol)), std::move(ctor_args), &call))
                    return false;
            }
            finish_static_guard(&then_block, std::move(call), local.symbol, out);
            if (obj_needs_dtor(decl.type)) {
                GlobalObj g;
                g.name = local.symbol;
                g.sid = sid;
                g.guard = local.symbol + "_guard";
                static_objs.push_back(std::move(g));
            }
            return end_decl(more);
        }
        if (decl.type.is_array()) {
            if (has_init) {
                std::vector<Node> calls;
                if (!array_init_calls(decl.name, decl.type, init, &calls)) return false;
                for (Node& c : calls) out->kids.push_back(std::move(c));
                has_init = false;
            } else if (obj_needs_ctor(decl.type)) {
                Node loop;
                if (!element_loop(decl.name, decl.type.array_len, false, sid, "<ctor>", &loop)) return false;
                out->kids.push_back(std::move(loop));
            }
            if (obj_needs_dtor(decl.type)) {
                std::vector<Node> rec_nodes;
                const long rec_before = eh_records_given_;
                eh_push_object(&rec_nodes, node_name(decl.name), sid, decl.type.array_len, locals);
                for (Node& n : rec_nodes) out->kids.push_back(std::move(n));
                DObj obj;
                obj.rec = record_given_since(rec_before);
                obj.name = decl.name;
                obj.sid = sid;
                obj.count = decl.type.array_len;
                if (dscopes.empty()) dscopes.emplace_back();
                dscopes.back().push_back(std::move(obj));
            }
            return end_decl(more);
        }
        if (obj_needs_ctor(decl.type) && !has_init) {
            Node call;
            if (!special_call(decl.type.struct_id, "<ctor>", node_addr(node_name(decl.name)),
                              std::move(ctor_args), &call))
                return false;
            call.line = stmt_line;
            out->kids.push_back(std::move(call));
        } else if (have_ctor_args) {
            error = "constructor arguments together with an initializer";
            return false;
        }
        if (obj_needs_dtor(decl.type)) {
            // The object is recorded for unwinding once it is made ([except.ctor] 3: only objects whose initialization
            // has completed are destroyed). Round 46: `H b = f();` recorded b before the call that makes it, so a throw
            // from f destroyed b, which had never been made (tests/test_jobs.cpp's out-of-memory sweep lost a shared_ptr
            // count that way and hung).
            if (has_init) {
                Node assign;
                assign.kind = Node::Assign;
                assign.number = 1;
                assign.kids.push_back(node_name(decl.name));
                assign.kids.push_back(std::move(init));
                Node stmt;
                stmt.kind = Node::ExprStmt;
                stmt.line = stmt_line;
                stmt.kids.push_back(std::move(assign));
                out->kids.push_back(std::move(stmt));
                has_init = false;
            }
            std::vector<Node> rec_nodes;
            const long rec_before = eh_records_given_;
            eh_push_object(&rec_nodes, node_addr(node_name(decl.name)), decl.type.struct_id, 0, locals);
            for (Node& n : rec_nodes) out->kids.push_back(std::move(n));
            DObj obj;
            obj.rec = record_given_since(rec_before);
            obj.name = decl.name;
            obj.sid = decl.type.struct_id;
            if (dscopes.empty()) dscopes.emplace_back();
            dscopes.back().push_back(std::move(obj));
        }
    }
    if (has_init) {
        Node assign;
        assign.kind = Node::Assign;
        assign.number = 1;
        Node name;
        name.kind = Node::Name;
        name.text = decl.name;
        assign.kids.push_back(std::move(name));
        assign.kids.push_back(std::move(init));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.line = stmt_line;
        stmt.kids.push_back(std::move(assign));
        out->kids.push_back(std::move(stmt));
    }
    return end_decl(more);
}



// The condition of `if` and `while`, after the '(' and up to and including the ')'. A declaration with an initializer
// (`if (Finger* f = Find(id))`, [stmt.select]) is made in a scope around the statement and its name is the condition.
bool Parser::parse_condition(Node* cond, Node* decl, bool* scoped, std::vector<Local>* locals) {
    *scoped = false;
    if (is_decl_start() && !is(TStatic) && !is(TTypedef)) {
        size_t rp = at;
        int depth = 0;
        size_t assign = 0;
        for (; rp < tokens.size() && tokens[rp].kind != TEnd; ++rp) {
            const Tok k = tokens[rp].kind;
            if (k == TLParen || k == TLBrack || k == TLBrace) ++depth;
            else if (k == TRParen || k == TRBrack || k == TRBrace) {
                if (depth == 0) break;
                --depth;
            } else if (depth == 0 && k == TAssign && assign == 0) assign = rp;
        }
        // The name declared: the word before '=', or the name in `(*name)` of a pointer to a function (Round 44,
        // shared/OkayThreads.hpp's `if (void (*hook)() = ThreadFinishedHook().load())`; before "expected an expression").
        std::string fn_ptr_name;
        if (assign > at && tokens[assign - 1].kind == TRParen)
            for (size_t k = at; k + 3 < assign; ++k)
                if (tokens[k].kind == TLParen && tokens[k + 1].kind == TStar && tokens[k + 2].kind == TIdent &&
                    tokens[k + 3].kind == TRParen) {
                    fn_ptr_name = tokens[k + 2].text;
                    break;
                }
        if (assign > at && (tokens[assign - 1].kind == TIdent || !fn_ptr_name.empty()) && rp < tokens.size() &&
            tokens[rp].kind == TRParen) {
            const std::string name = fn_ptr_name.empty() ? tokens[assign - 1].text : fn_ptr_name;
            *scoped = true;
            push_scope();
            dscopes.emplace_back();
            tokens[rp].kind = TSemi;  // the declaration ends at the ')'
            const bool ok = parse_stmt(decl, locals);
            tokens[rp].kind = TRParen;
            if (!ok) return false;
            *cond = node_name(name);
            return convert_class(cond, bool_type());
        }
    }
    if (!parse_expr(0, cond)) return false;
    if (!convert_class(cond, bool_type())) return false;
    return expect(TRParen, "')'");
}

// A loop's condition or step is evaluated on every pass, so what it needs before it (a temporary made for a reference
// parameter: `it != p.end()`) cannot go before the loop statement. The statements made for it are joined to it with the
// comma operator ([expr.comma]): (make the temporaries, value = condition, destroy the temporaries, value). Fails when a
// statement made for it is not an expression.
static bool flatten_expr_stmts(const Node& n, std::vector<Node>* out) {
    if (n.kind == Node::ExprStmt && n.kids.size() == 1) {
        out->push_back(n.kids[0]);
        return true;
    }
    if (n.kind == Node::Block && n.text.empty()) {
        for (const Node& k : n.kids)
            if (!flatten_expr_stmts(k, out)) return false;
        return true;
    }
    if (n.kind == Node::If && n.kids.size() == 2) {
        // `if (h) { e1; e2; }` (the right operand of && or || that needs statements; Round 37) becomes the expression
        // `h ? (e1, e2, 0) : 0`.
        std::vector<Node> inner;
        if (!flatten_expr_stmts(n.kids[1], &inner)) return false;
        Node zero;
        zero.kind = Node::IntLit;
        zero.type.base = 1;
        Node chain = zero;
        for (size_t i = inner.size(); i-- > 0;) {
            Node comma;
            comma.kind = Node::Binary;
            comma.op = TComma;
            comma.type.base = 1;
            comma.kids.push_back(std::move(inner[i]));
            comma.kids.push_back(std::move(chain));
            chain = std::move(comma);
        }
        Node tern;
        tern.kind = Node::Ternary;
        tern.type.base = 1;
        tern.kids.push_back(n.kids[0]);
        tern.kids.push_back(std::move(chain));
        tern.kids.push_back(std::move(zero));
        out->push_back(std::move(tern));
        return true;
    }
    return false;
}

bool Parser::fold_loop_expr(size_t pre_from, size_t temps_from, Node* e) {
    if (stmt_pre.size() <= pre_from && stmt_temps.size() <= temps_from) return true;
    std::vector<Node> parts;
    for (size_t i = pre_from; i < stmt_pre.size(); ++i)
        if (!flatten_expr_stmts(stmt_pre[i], &parts)) {
            error = "a reference bound to a temporary in a loop condition is not supported";
            return false;
        }
    stmt_pre.resize(pre_from);
    std::vector<Temp> temps(stmt_temps.begin() + static_cast<std::ptrdiff_t>(temps_from), stmt_temps.end());
    stmt_temps.resize(temps_from);
    Node value = std::move(*e);
    // A comma expression has the value and type of its right operand ([expr.comma] 1), and its temporaries live to the
    // end of the whole expression ([class.temporary] 4): the left operands go first in the chain and only the last
    // right operand is the value. `p = p.parent_path(), ++depth` (Round 40, shared/ProjectDelete.hpp through
    // NetworkManager.cpp) and `++i, d = d.parent_path()` (BuildPipeline.cpp) as a for loop's step.
    while (value.kind == Node::Binary && value.op == TComma && value.kids.size() == 2) {
        parts.push_back(std::move(value.kids[0]));
        Node right = std::move(value.kids[1]);
        value = std::move(right);
    }
    Type vt;
    bool typed = static_type(value, &vt);
    // `hidden = v`, then the destructors of the expression's temporaries, as parts of the comma chain.
    auto store_then_end_temps = [&](const std::string& hidden, Node v) {
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.kids.push_back(node_name(hidden));
        assign.kids.push_back(std::move(v));
        parts.push_back(std::move(assign));
        for (size_t i = temps.size(); i-- > 0;) {
            Node call;
            if (!temp_end_call(temps[i], &call)) return false;
            if (!flatten_expr_stmts(call, &parts)) {
                error = "a temporary with a destructor in a loop condition is not supported here";
                return false;
            }
        }
        return true;
    };
    if (!temps.empty() && typed && vt.base == 3 && vt.pointers == 0 && !vt.is_array() && value.kind == Node::Unary &&
        value.op == TStar && !value.kids.empty()) {
        // `t = sc.Next()` as a for loop's step (Round 37, Md5Reader.cpp): the implicit operator= returns the object it
        // assigned to, an lvalue; its address is kept while the temporaries are destroyed, and the value is read
        // through it.
        Node addr = std::move(value.kids[0]);
        Type pt;
        if (static_type(addr, &pt) && pt.pointers > 0) {
            pt.is_ref = false;
            pt.is_const = false;
            Local hidden;
            hidden.name = "__lc" + std::to_string(tmp_count++);
            hidden.type = pt;
            place_local(cur_locals, hidden);
            if (!store_then_end_temps(hidden.name, std::move(addr))) return false;
            temps.clear();
            Node deref;
            deref.kind = Node::Unary;
            deref.op = TStar;
            deref.kids.push_back(node_name(hidden.name));
            value = std::move(deref);
        } else {
            value.kids[0] = std::move(addr);
        }
    }
    if (!temps.empty()) {
        // (A pointer to a class is a number like any other pointer: `for (; Find(std::string(p) + u); ++k)` with Find
        // returning `const Entry*`, VsCustomNodes.cpp; Round 39.)
        if (!typed || (vt.base == 3 && vt.pointers == 0) || vt.is_array() || (vt.base >= 5 && vt.pointers == 0)) {
            error = "a temporary with a destructor in a loop condition is not supported here";
            return false;
        }
        Local hidden;
        hidden.name = "__lc" + std::to_string(tmp_count++);
        hidden.type = vt;
        hidden.type.is_ref = false;
        hidden.type.is_const = false;
        place_local(cur_locals, hidden);
        if (!store_then_end_temps(hidden.name, std::move(value))) return false;
        value = node_name(hidden.name);
    }
    parts.push_back(std::move(value));
    Node chain = std::move(parts[0]);
    for (size_t i = 1; i < parts.size(); ++i) {
        Node comma;
        comma.kind = Node::Binary;
        comma.op = TComma;
        Type rt;
        if (static_type(parts[i], &rt)) comma.type = rt;
        comma.kids.push_back(std::move(chain));
        comma.kids.push_back(std::move(parts[i]));
        chain = std::move(comma);
    }
    *e = std::move(chain);
    return true;
}

void Parser::close_condition_scope(Node* stmt, Node decl, bool scoped) {
    if (!scoped) return;
    Node inner = std::move(*stmt);
    *stmt = Node{};
    stmt->kind = Node::Block;
    stmt->text = "scope";
    stmt->kids.push_back(std::move(decl));
    stmt->kids.push_back(std::move(inner));
    std::vector<Node> dt;
    if (dtor_nodes(dscopes.size() - 1, &dt))
        for (Node& n : dt) stmt->kids.push_back(std::move(n));
    close_dscope(cur_locals);
    close_scope(cur_locals);
}

// for (T x : array) body ([stmt.ranged]) over an array whose length is known: an index runs over it and the
// variable is declared, in each pass, from the element (a reference for T&).
bool Parser::parse_range_for(Node* out, std::vector<Local>* locals, int stmt_line) {
    const size_t decl_start = at;
    size_t colon = at;
    int depth = 0;
    for (; colon < tokens.size() && tokens[colon].kind != TEnd; ++colon) {
        const Tok k = tokens[colon].kind;
        if (k == TLParen || k == TLBrack || k == TLBrace) ++depth;
        else if (k == TRParen || k == TRBrack || k == TRBrace) --depth;
        else if (depth == 0 && k == TColon) break;
    }
    at = colon + 1;
    Node range;
    Node list_init;
    bool braced_range = false;
    bool braced_class = false;
    int braced_sid = -1;
    size_t list_temps_from = 0;
    size_t range_temps_from = static_cast<size_t>(-1);  // where the range expression's temporaries start (not a list)
    Type range_type;
    if (is(TLBrace)) {
        // for (T x : {a, b, c}): the list is stored in a hidden array that the loop runs over ([stmt.ranged]).
        list_temps_from = stmt_temps.size();
        if (!parse_init(&list_init)) return false;
        if (!expect(TRParen, "')'")) return false;
        if (list_init.kids.empty()) {
            error = "a range for over an empty list is not supported";
            return false;
        }
        const size_t after_list = at;
        at = decl_start;
        while (accept(TConst)) {}
        Type elem_type;
        if (is(TIdent) && cur().text == "auto") {
            if (!static_type(list_init.kids[0], &elem_type)) {
                error = "cannot work out the type of the range elements";
                return false;
            }
            elem_type.is_ref = false;
            if (elem_type.is_array()) {
                elem_type = array_decay(elem_type);
            }
        } else {
            bool imp = false;
            bool exp = false;
            if (!parse_type(&elem_type, &imp, &exp)) return false;
            while (accept(TStar)) ++elem_type.pointers;
        }
        elem_type.is_ref = false;
        at = after_list;
        Local array_local;
        array_local.name = "__rl" + std::to_string(range_count++);
        array_local.type = elem_type;
        array_local.type.array_len = static_cast<int>(list_init.kids.size());
        place_local(locals, array_local);
        range = node_name(array_local.name);
        range_type = array_local.type;
        braced_range = true;
        // for (const std::string& p : {org, app}): elements of a class are made by their constructors from the
        // list's values (copy-initialization, [dcl.init.list] 5) and destroyed after the loop (Round 37; before,
        // "initializer must be a constant", 3 files).
        braced_class = elem_type.base == 3 && elem_type.pointers == 0 && !elem_type.is_array() && elem_type.struct_id >= 0 &&
                       (obj_needs_ctor(elem_type) || obj_needs_dtor(elem_type));
        braced_sid = elem_type.struct_id;
    } else if ((range_temps_from = stmt_temps.size(), !parse_expr(0, &range))) {
        return false;
    } else if (!expect(TRParen, "')'")) {
        return false;
    }
    const size_t after_range = at;
    if (!braced_range && range.kind == Node::StringLit) {
        // for (char16_t c : u"dgimsuy") ([stmt.ranged], [lex.string] 6; Round 33, JsRegExp.cpp): a string literal is an
        // array of its code units and the zero after them.
        range_type = range.type;
        range_type.pointers = 0;
        const int unit = range_type.base == 2 ? 1 : range_type.base == 4 ? 2 : 4;
        range_type.array_len = static_cast<int>((range.text.size() + 1) / static_cast<size_t>(unit));
    } else if (!braced_range && !static_type(range, &range_type)) {
        error = "a range for needs an array of known length";
        return false;
    }
    if (!braced_range && range.kind == Node::Field && range_type.pointers > 0 && !range_type.is_array() &&
        cur_class >= 0) {
        // An array the lambda captured by reference (WebFont.cpp:248, `[&] { for (std::int16_t& v : box) ... }`): the
        // member is the first element's address, and the array's length is the captured array's (Round 38).
        const auto ra = structs[static_cast<size_t>(cur_class)].ref_arrays.find(range.text);
        if (ra != structs[static_cast<size_t>(cur_class)].ref_arrays.end()) range_type = ra->second;
    }
    if (!braced_range && range.kind == Node::Call && range_type.base == 3 && range_type.pointers == 0 &&
        !range_type.is_array() && range_type.struct_id >= 0 && cur_locals != nullptr) {
        // for (x : f()): the object the call returns goes into a hidden local before the loop and is destroyed after it.
        Local hidden;
        hidden.name = "__bt" + std::to_string(tmp_count++);
        hidden.type = range_type;
        place_local(cur_locals, hidden);
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.number = 1;
        assign.kids.push_back(node_name(hidden.name));
        assign.kids.push_back(std::move(range));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(assign));
        stmt_pre.push_back(std::move(stmt));
        if (class_needs_dtor(structs[static_cast<size_t>(range_type.struct_id)]))
            add_stmt_temp(hidden.name, range_type.struct_id);  // recorded for unwinding too (Round 46)
        range = node_name(hidden.name);
    }
    // The range's temporaries leave the statement's list here, before begin and end are called: a free begin(C) taking
    // its argument by value gets a copy of the range, not the temporary itself (which the callee would destroy while the
    // loop still uses it; Round 46: begin(directory_iterator) took the range's own iterator, and its search was closed
    // and freed before the loop ran). They become objects of a scope around the loop below.
    std::vector<DObj> range_objs;
    if (!braced_range && range_temps_from != static_cast<size_t>(-1))
        for (size_t i = range_temps_from; i < stmt_temps.size();) {
            const Temp& t = stmt_temps[i];
            if (!t.handed && !t.kept && (!eh_ || !t.rec.empty())) {
                DObj d;
                d.name = t.name;
                d.sid = t.sid;
                d.rec = t.rec;
                d.unlink = true;
                range_objs.push_back(d);
                stmt_storage_.push_back(t.name);  // its bytes are free after the statement
                stmt_temps.erase(stmt_temps.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    // A class with begin() and end() that return pointers: the pointer runs from one to the other ([stmt.ranged]).
    bool class_range = false;
    bool iter_class = false;  // begin() and end() return iterator objects (path::iterator), not pointers
    Type iter_type;
    Node begin_call, end_call;
    if (range_type.base == 3 && range_type.pointers == 0 && !range_type.is_array() && range_type.struct_id >= 0 &&
        (range.kind == Node::Name || range.kind == Node::Field || range.kind == Node::Index ||
         (range.kind == Node::Unary && range.op == TStar))) {
        const Method* mb = find_method(range_type.struct_id, "begin", 0);
        const Method* me = find_method(range_type.struct_id, "end", 0);
        if (mb == nullptr && me == nullptr) {
            // No member begin or end ([stmt.ranged] 1.3): begin(range) and end(range) are free functions
            // (std::filesystem::directory_iterator); both must return the same iterator class.
            bool fb = false;
            bool fe = false;
            // The range is an lvalue here ([stmt.ranged] 1: begin(__range) with `auto&& __range = range-init;`): a
            // temporary range is copied for a by-value parameter, not moved from (Round 46: begin(directory_iterator)
            // took the range's search by the move constructor, and end(range) then read an emptied iterator).
            Node range_lv;
            range_lv.kind = Node::Unary;
            range_lv.op = TStar;
            range_lv.kids.push_back(node_addr(range));
            if (!free_call("begin", {range_lv}, &begin_call, &fb)) return false;
            if (!free_call("end", {range_lv}, &end_call, &fe)) return false;
            Type tb;
            Type te;
            if (fb && fe && static_type(begin_call, &tb) && static_type(end_call, &te) && tb.base == 3 &&
                tb.pointers == 0 && !tb.is_array() && tb.struct_id >= 0 && te.base == 3 && te.pointers == 0 &&
                te.struct_id == tb.struct_id) {
                tb.is_ref = false;
                tb.rref = false;
                tb.is_const = false;
                class_range = true;
                iter_class = true;
                iter_type = tb;
            }
        }
        const bool class_iters = mb != nullptr && me != nullptr && mb->ret.pointers == 0 && !mb->ret.is_ref &&
                                 mb->ret.base == 3 && mb->ret.struct_id >= 0 && me->ret.pointers == 0 &&
                                 me->ret.base == 3 && me->ret.struct_id == mb->ret.struct_id;
        if (!class_range && (mb == nullptr || me == nullptr ||
                             (!class_iters && (mb->ret.pointers < 1 || me->ret.pointers != mb->ret.pointers)))) {
            error = "a range for over a class needs begin() and end() that return pointers or iterator objects";
            return false;
        }
        for (int w = 0; w < 2 && !class_range; ++w) {
            const Method* m = w == 0 ? mb : me;
            Node call;
            call.kind = Node::Call;
            call.text = m->qname;
            call.number = 1;
            call.type = m->ret;
            call.kids.push_back(node_addr(range));
            (w == 0 ? begin_call : end_call) = std::move(call);
        }
        if (!class_range) {
            class_range = true;
            iter_class = class_iters;
            iter_type = mb->ret;
        }
    } else if (!range_type.is_array() || range_type.array_len < 0) {
        error = "a range for needs an array of known length";
        return false;
    }
    const int count = class_range ? 0 : range_type.array_len;
    Type elem = class_range ? iter_type : peel_array(range_type);
    if (class_range && !iter_class) elem.pointers -= 1;
    // With iterator objects ([stmt.ranged] 1): the element is *__ri, the test __ri != __re and the step ++__ri, each by
    // the iterator class's operators. The iterators are destroyed after the loop.
    Node iter_deref;
    bool elem_prvalue = false;  // *it gives a value, not a reference
    Node iter_cond;
    Node iter_step;
    const std::string iter_name = "__ri" + std::to_string(range_count);
    const std::string iter_end_name = "__re" + std::to_string(range_count + 1);
    if (iter_class) {
        range_count += 2;
        for (const std::string& n : {iter_name, iter_end_name}) {
            Local it;
            it.name = n;
            it.type = iter_type;
            place_local(locals, it);
        }
        bool done = false;
        iter_deref = node_name(iter_name);
        if (!operator_unary(TStar, false, &iter_deref, &done)) return false;
        if (!done) {
            error = "the iterator of a range for has no operator*";
            return false;
        }
        Node left = node_name(iter_name);
        Node right = node_name(iter_end_name);
        done = false;
        if (!operator_binary(TNe, &left, &right, &done)) return false;
        if (!done) {
            error = "the iterator of a range for has no operator!=";
            return false;
        }
        iter_cond = std::move(left);
        iter_step = node_name(iter_name);
        done = false;
        if (!operator_unary(TPlusPlus, false, &iter_step, &done)) return false;
        if (!done) {
            error = "the iterator of a range for has no operator++";
            return false;
        }
        if (!static_type(iter_deref, &elem)) {
            error = "cannot work out the type of the range elements";
            return false;
        }
        elem_prvalue = !elem.is_ref;
        elem.is_ref = false;
        elem.rref = false;
    }
    elem.is_const = false;
    at = decl_start;
    bool is_const = false;
    while (accept(TConst)) is_const = true;
    Type declared;
    if (is(TIdent) && cur().text == "auto") {
        next();
        declared = elem;
        if (is(TStar) && declared.pointers > 0) declared.pointers -= 1;
        // `const auto& v` over an iterator whose operator* gives a value: v is bound to that temporary, whose life
        // is extended to v's ([class.temporary] 6); here v is a copy of it, which reads the same.
        if (elem_prvalue && (is(TAmp) || is(TAndAnd)) && at + 1 < tokens.size() && tokens[at + 1].kind == TIdent) next();
    } else {
        bool imp = false;
        bool exp = false;
        if (!parse_type(&declared, &imp, &exp)) return false;
    }
    const int saved_depth = scope_depth;
    // The range's temporaries (`for (x : R())`, `for (e : fs::directory_iterator(dir))`) and the iterator objects live
    // until the loop ends ([stmt.ranged] 1: they are variables of the block around the loop; [class.temporary] 6.4 for
    // the range's temporary). Before Round 46 they were destroyed only at the loop's natural end: a return in the body
    // left them alive (the engine's tests/test_project_list.cpp kept a directory_iterator's search handle open, and the
    // folder it then removed was still there). They are objects of a scope around the loop now, so a return or a throw
    // in the body destroys them too.
    bool loop_objs = false;
    if (!braced_range && range_temps_from != static_cast<size_t>(-1)) {
        std::vector<DObj> objs = std::move(range_objs);
        // The records of the arguments begin(C) and end(C) were given by value (the call took them over, their records
        // stay on the runtime's list until the statement ends): ended with the loop too, so a return in the body does not
        // leave them on the list after the function's frame is gone.
        for (size_t i = range_temps_from; i < stmt_temps.size();) {
            const Temp& t = stmt_temps[i];
            if (eh_ && !t.rec.empty() && !t.kept) {
                DObj d;
                d.kind = 3;
                d.name = t.name;
                d.sid = t.sid;
                d.rec = t.rec;
                objs.push_back(d);
                stmt_storage_.push_back(t.name);
                stmt_temps.erase(stmt_temps.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        if (iter_class && obj_needs_dtor(iter_type))
            for (const std::string& n : {iter_name, iter_end_name}) {  // recorded below, once they are made
                DObj d;
                d.name = n;
                d.sid = iter_type.struct_id;
                d.unlink = true;
                // The record is placed now, before the body is read: a record placed after it could take bytes the
                // body's temporaries use while the record is on the runtime's list (found while writing this change).
                if (eh_ && find_method(iter_type.struct_id, "<dtor>", 0) != nullptr) d.rec = eh_record_local(locals, 4);
                objs.push_back(d);
            }
        if (!objs.empty()) {
            dscopes.push_back(std::move(objs));
            loop_objs = true;
        }
    }
    if (braced_class) {
        // The list's objects live around the loop: a return or a throw in the body destroys them too.
        dscopes.emplace_back();
        if (class_needs_dtor(structs[static_cast<size_t>(braced_sid)])) {  // (a Vec2 has nothing to destroy)
            DObj list_obj;
            list_obj.name = range.text;
            list_obj.sid = braced_sid;
            list_obj.count = range_type.array_len;
            // Its record is placed before the body is read (Round 46; see the iterators' records above).
            if (eh_ && find_method(braced_sid, "<dtor>", 0) != nullptr) list_obj.rec = eh_record_local(locals, 6);
            dscopes.back().push_back(list_obj);
        }
    }
    push_scope();
    dscopes.emplace_back();
    Local index;
    index.type.base = 1;
    Local range_end;
    if (iter_class) {
        index.name = iter_name;  // placed above, where its operators were looked up
        range_end.name = iter_end_name;
    } else {
        index.name = "__ri" + std::to_string(range_count++);
        range_end.name = "__re" + std::to_string(range_count++);
        if (class_range) {
            index.type = iter_type;
            range_end.type = iter_type;
        }
        place_local(locals, index);
        if (class_range) place_local(locals, range_end);
    }
    Node element;
    if (iter_class) {
        element = iter_deref;
    } else if (class_range) {
        element.kind = Node::Unary;
        element.op = TStar;
        element.kids.push_back(node_name(index.name));
    } else {
        element.kind = Node::Index;
        element.kids.push_back(range);
        element.kids.push_back(node_name(index.name));
    }
    has_preset = true;
    preset_init = std::move(element);
    preset_end = after_range;
    range_decl = true;
    Node decl_node;
    bool more = false;
    const bool decl_ok = binding_ahead() ? parse_binding_decl(declared, is_const, &decl_node, locals, stmt_line)
                                         : parse_local_decl_one(declared, false, false, is_const, &decl_node, locals,
                                                                stmt_line, &more);
    range_decl = false;
    has_preset = false;
    if (!decl_ok) return false;
    at = after_range;
    Node body;
    brk_dbase.push_back(dscopes.size());
    cont_dbase.push_back(dscopes.size());
    const bool body_ok = parse_stmt(&body, locals);
    brk_dbase.pop_back();
    cont_dbase.pop_back();
    if (!body_ok) return false;
    Node init;
    init.kind = Node::Assign;
    init.op = TAssign;
    init.number = 1;
    init.kids.push_back(node_name(index.name));
    const bool iters_in_scope = loop_objs && iter_class && obj_needs_dtor(iter_type);
    if (class_range) {
        init.kids.push_back(std::move(begin_call));
    } else {
        Node zero;
        zero.kind = Node::IntLit;
        zero.type.base = 1;
        init.kids.push_back(std::move(zero));
    }
    Node cond;
    cond.kind = Node::Binary;
    cond.op = class_range ? TNe : TLt;
    if (iter_class) {
        cond = std::move(iter_cond);
    } else if (class_range) {
        cond.kids.push_back(node_name(index.name));
        cond.kids.push_back(node_name(range_end.name));
    } else {
        cond.kids.push_back(node_name(index.name));
        Node limit;
        limit.kind = Node::IntLit;
        limit.number = static_cast<uint64_t>(count);
        limit.type.base = 1;
        cond.kids.push_back(std::move(limit));
    }
    Node step;
    step.kind = Node::Unary;
    step.op = TPlusPlus;
    step.number = 0;
    step.kids.push_back(node_name(index.name));
    if (iter_class) step = std::move(iter_step);
    Node iteration;
    iteration.kind = Node::Block;
    iteration.kids.push_back(std::move(decl_node));
    iteration.kids.push_back(std::move(body));
    std::vector<Node> dt;
    if (!dtor_nodes(dscopes.size() - 1, &dt)) return false;
    for (Node& n : dt) iteration.kids.push_back(std::move(n));
    close_dscope(locals);
    close_scope(locals);
    scope_depth = saved_depth;
    Node loop;
    loop.kind = Node::For;
    loop.kids.push_back(std::move(init));
    loop.kids.push_back(std::move(cond));
    loop.kids.push_back(std::move(step));
    loop.kids.push_back(std::move(iteration));
    // The loop's variables live in a scope around it, as for `for (int i = ...)`.
    *out = Node{};
    out->kind = Node::Block;
    out->text = "scope";
    if (braced_range && braced_class) {
        // Each element made from its value, or from its own braced list (`{"walk", &b}` after a first
        // `std::pair<const char*, const std::string*>{...}`, ModelImportCharacter.cpp; Round 39: before, the list was one
        // argument and no constructor matched), as the elements of a local array are (array_init_calls).
        if (range.kind != Node::Name || !array_init_calls(range.text, range_type, list_init, &out->kids)) {
            if (error.empty()) error = "cannot make the range's list";
            return false;
        }
        // The temporaries the list's values needed (T(a), a + "!") end with the range's initializer, once the array's
        // objects are made from them ([class.temporary] 4), so a return in the body does not leave them alive.
        for (size_t i = stmt_temps.size(); i-- > list_temps_from;) {
            Node call;
            if (!temp_end_call(stmt_temps[i], &call)) return false;
            out->kids.push_back(std::move(call));
        }
        if (stmt_temps.size() > list_temps_from) stmt_temps.resize(list_temps_from);
        // The list's objects are recorded for unwinding like a local array's (Round 45): the end of the loop pops a
        // record for them (dtor_nodes), and before, none had been pushed, so that pop took the record of an enclosing
        // object off the runtime's list; a later throw then unwound through a wrong list (test_chat_json.cpp hung).
        if (eh_ && !dscopes.empty())
            for (DObj& d : dscopes.back())
                if (d.kind == 0 && d.name == range.text && d.count > 0 && !d.rec.empty())
                    if (!eh_push_object(&out->kids, node_name(range.text), braced_sid, d.count, locals, d.rec)) return false;
    } else if (braced_range) {
        Node store;
        store.kind = Node::Assign;
        store.number = 1;
        store.kids.push_back(range);
        store.kids.push_back(std::move(list_init));
        Node store_stmt;
        store_stmt.kind = Node::ExprStmt;
        store_stmt.kids.push_back(std::move(store));
        out->kids.push_back(std::move(store_stmt));
    }
    if (iters_in_scope) {
        // The begin iterator, then the end one ([stmt.ranged] 1), made before the loop and recorded as objects of the
        // scope around it (Round 46).
        Node begin_stmt;
        begin_stmt.kind = Node::ExprStmt;
        begin_stmt.kids.push_back(std::move(loop.kids[0]));
        out->kids.push_back(std::move(begin_stmt));
        Node zero;
        zero.kind = Node::IntLit;
        zero.type.base = 1;
        loop.kids[0] = std::move(zero);
        for (const std::string& n : {index.name, range_end.name}) {
            if (n == range_end.name) {
                Node assign;
                assign.kind = Node::Assign;
                assign.op = TAssign;
                assign.number = 1;
                assign.kids.push_back(node_name(range_end.name));
                assign.kids.push_back(std::move(end_call));
                Node stmt;
                stmt.kind = Node::ExprStmt;
                stmt.kids.push_back(std::move(assign));
                out->kids.push_back(std::move(stmt));
            }
            if (eh_)
                for (const DObj& d : dscopes.back())
                    if (d.name == n && !d.rec.empty() &&
                        !eh_push_object(&out->kids, node_addr(node_name(n)), iter_type.struct_id, 0, locals, d.rec))
                        return false;
        }
    } else if (class_range) {
        // The end pointer is taken once, before the loop.
        Node assign;
        assign.kind = Node::Assign;
        assign.op = TAssign;
        assign.number = 1;
        assign.kids.push_back(node_name(range_end.name));
        assign.kids.push_back(std::move(end_call));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.kids.push_back(std::move(assign));
        out->kids.push_back(std::move(stmt));
    }
    out->kids.push_back(std::move(loop));
    if (braced_class) {
        std::vector<Node> list_dt;
        if (!dtor_nodes(dscopes.size() - 1, &list_dt)) return false;
        for (Node& n : list_dt) out->kids.push_back(std::move(n));
        close_dscope(locals);
    }
    if (loop_objs) {
        std::vector<Node> objs_dt;
        if (!dtor_nodes(dscopes.size() - 1, &objs_dt)) return false;
        for (Node& n : objs_dt) out->kids.push_back(std::move(n));
        close_dscope(locals);
    } else if (iter_class && obj_needs_dtor(iter_type)) {
        for (const std::string& n : {range_end.name, index.name}) {
            Node call;
            if (!special_call(iter_type.struct_id, "<dtor>", node_addr(node_name(n)), {}, &call)) return false;
            out->kids.push_back(std::move(call));
        }
    }
    return true;
}


// `&`, `&&` or nothing, then '[': the declarator of a structured binding ([dcl.struct.bind] 1).
bool Parser::binding_ahead() const {
    size_t k = at;
    while (k < tokens.size() && (tokens[k].kind == TAmp || tokens[k].kind == TAndAnd)) ++k;
    return k + 1 < tokens.size() && tokens[k].kind == TLBrack && tokens[k + 1].kind == TIdent;
}

// A structured binding ([dcl.struct.bind]), Round 29: `auto [a, b] = e;`, `const auto& [k, v] = e;` and the same in a
// range for. A hidden variable __sbN is declared as `auto __sbN = e` (with the & or && written), from the initializer
// read before (has_preset); then each name is a reference to the next non-static data member of its class (or the next
// element of an array) ([dcl.struct.bind] 3, 5). Own limits: of the tuple-like types only std::tuple (Round 31), and a name is always a
// reference to the member of the hidden variable (as the standard says for the class case).
bool Parser::parse_binding_decl(const Type& declared, bool is_const, Node* out, std::vector<Local>* locals,
                                int stmt_line) {
    size_t amps = 0;
    while (tokens[at + amps].kind == TAmp || tokens[at + amps].kind == TAndAnd) ++amps;
    const size_t lb = at + amps;
    std::vector<std::string> names;
    size_t rb = lb + 1;
    for (; rb < tokens.size() && tokens[rb].kind != TRBrack; ++rb) {
        if (tokens[rb].kind == TIdent) names.push_back(tokens[rb].text);
        else if (tokens[rb].kind != TComma) {
            error = "expected a name in a structured binding";
            return false;
        }
    }
    if (rb >= tokens.size() || names.empty()) {
        error = "expected ']'";
        return false;
    }
    // The tokens `&... [a, b]` are read as `&... __sbN` for the declaration, then put back.
    const std::string hidden = "__sb" + std::to_string(tmp_count++);
    std::vector<Token> saved(tokens.begin() + static_cast<std::ptrdiff_t>(rb - amps),
                             tokens.begin() + static_cast<std::ptrdiff_t>(rb + 1));
    for (size_t i = 0; i < amps; ++i) tokens[rb - amps + i] = tokens[at + i];
    tokens[rb].kind = TIdent;
    tokens[rb].text = hidden;
    at = rb - amps;
    Node decl;
    bool more = false;
    const bool ok = parse_local_decl_one(declared, false, false, is_const, &decl, locals, stmt_line, &more);
    const size_t after = at;
    for (size_t i = 0; i < saved.size(); ++i) tokens[rb - amps + i] = saved[i];
    at = after;
    if (!ok) return false;
    Type whole;
    if (!static_type(node_name(hidden), &whole)) {
        error = "cannot work out the type of the structured binding";
        return false;
    }
    whole.is_ref = false;
    out->kind = Node::Block;
    out->kids.clear();
    out->kids.push_back(std::move(decl));
    std::vector<std::pair<Type, Node>> parts;
    if (whole.is_array()) {
        for (size_t i = 0; i < names.size(); ++i) {
            Node elem;
            elem.kind = Node::Index;
            elem.kids.push_back(node_name(hidden));
            elem.kids.push_back(int_node(static_cast<long long>(i)));
            parts.push_back({peel_array(whole), std::move(elem)});
        }
    } else if (whole.base == 3 && whole.pointers == 0 && whole.struct_id >= 0 &&
               structs[static_cast<size_t>(whole.struct_id)].tmpl == "tuple" &&
               find_field_named(structs[static_cast<size_t>(whole.struct_id)], "head__") >= 0) {
        // A tuple-like type ([dcl.struct.bind] 4; Round 31): std::tuple, whose get<i> is the head of the i-th tail in
        // <tuple>'s own layout, so the i-th name refers to that member.
        Node at_node = node_name(hidden);
        int sid = whole.struct_id;
        while (sid >= 0) {
            const StructDef& td = structs[static_cast<size_t>(sid)];
            const int hi = find_field_named(td, "head__");
            const int ti = find_field_named(td, "tail__");
            if (hi < 0) break;
            Node head;
            head.kind = Node::Field;
            head.op = TDot;
            head.text = "head__";
            head.kids.push_back(at_node);
            parts.push_back({td.fields[static_cast<size_t>(hi)].type, std::move(head)});
            if (ti < 0) break;
            Node tail;
            tail.kind = Node::Field;
            tail.op = TDot;
            tail.text = "tail__";
            tail.kids.push_back(std::move(at_node));
            at_node = std::move(tail);
            const Type& tt = td.fields[static_cast<size_t>(ti)].type;
            sid = tt.base == 3 && tt.pointers == 0 ? tt.struct_id : -1;
        }
    } else if (whole.base == 3 && whole.pointers == 0 && whole.struct_id >= 0) {
        for (const Field& f : structs[static_cast<size_t>(whole.struct_id)].fields) {
            if (f.name.compare(0, 6, "__vptr") == 0 || f.name.compare(0, 2, "__") == 0) continue;
            Node member;
            member.kind = Node::Field;
            member.op = TDot;
            member.text = f.name;
            member.kids.push_back(node_name(hidden));
            parts.push_back({f.type, std::move(member)});
        }
    }
    if (parts.size() != names.size()) {
        error = "a structured binding needs as many names as the class has members";
        return false;
    }
    for (size_t i = 0; i < names.size(); ++i) {
        Local name;
        name.name = names[i];
        name.type = parts[i].first;
        if (name.type.is_ref) {
            // a reference member: the name refers to what it refers to
            name.type.is_ref = true;
        } else {
            name.type.is_ref = true;
        }
        name.type.rref = false;
        place_local(locals, name);
        Node assign;
        assign.kind = Node::Assign;
        assign.number = 1;
        assign.kids.push_back(node_name(names[i]));
        assign.kids.push_back(std::move(parts[i].second));
        Node stmt;
        stmt.kind = Node::ExprStmt;
        stmt.line = stmt_line;
        stmt.kids.push_back(std::move(assign));
        out->kids.push_back(std::move(stmt));
    }
    return true;
}

}  // namespace compiler
}  // namespace okayms
