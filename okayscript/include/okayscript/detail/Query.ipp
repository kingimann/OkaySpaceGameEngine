#pragma once
// Queries in `okayscript script` (L-60, design note 231): `xs.Keep((x) => x > 3).Convert((x) => x * 2).Total()`,
// `foreach (i, x in xs.Indexed())`, with the native results. Natively a query is compiled into the one loop a person
// writes by hand (native/src/Check.cpp, round E6); here a view (`xs.Keep(f)`) is a value that names its source and
// its steps, and a result (`.Total()`) or a foreach walks it item by item: each item goes through the steps in order
// before the next is read, so the lambdas run in the same order and as many times as natively (First and the results
// that stop at a match stop reading). Only the typed number model (`okayscript script`) has queries; the engine's VM
// keeps its own Where/Select. Written for this project from the native compiler's rules.
#include "okayscript/Runtime.hpp"
#include "okayscript/TypeNames.hpp"   // QueryViewStep, QueryResultStep
#include "okayscript/detail/Support.hpp"
#include "okayscript/detail/Text.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okayscript {

template <class V> struct QueryCursor {
    enum Kind { kList = 1, kMap, kWalk, kRange, kIterate };
    int kind = 0;
    bool reversed = false, started = false, done = false;
    V coll, cur, step, end;   // the source; a range's or Iterate's value; Iterate's step; a range's end
    std::size_t i = 0;
    std::vector<std::string> keys;
    struct Stage {
        std::string op;
        V arg;
        std::uint64_t count = 0;   // First: items taken; After: items still to skip; Indexed: the next index
        std::shared_ptr<QueryCursor> other;   // Paired: the walk beside the query
    };
    std::vector<Stage> stages;
};

/// The cursor that walks `src` (a List or array, text, a Map, a struct with Next(), a range or Iterate): no steps yet.
template <class V> std::shared_ptr<QueryCursor<V>> BasicRuntime<V>::QuerySource(const V& src, bool reversed) {
    auto q = std::make_shared<QueryCursor<V>>();
    q->reversed = reversed;
    if (auto m = src.IsMap() ? src.AsMap() : nullptr; m && m->count("__range")) {
        q->kind = QueryCursor<V>::kRange;
        q->cur = (*m)["lo"];
        q->end = (*m)["hi"];
    } else if (m && m->count("__iterate")) {
        q->kind = QueryCursor<V>::kIterate;
        q->cur = (*m)["start"];
        q->step = (*m)["step"];
    } else if (src.IsString()) {
        q->kind = QueryCursor<V>::kList;
        q->coll = detail::Utf8Chars<V>(src.AsString());   // text: its characters, as a foreach (design note 222)
    } else if (src.IsArray()) {
        q->kind = QueryCursor<V>::kList;
        q->coll = src;
    } else if (detail::IsPlainMap(src)) {
        q->kind = QueryCursor<V>::kMap;
        q->coll = src;
        for (auto& kv : *src.AsMap()) q->keys.push_back(kv.first);
    } else if (detail::IsClassInstance(src)) {
        q->kind = QueryCursor<V>::kWalk;
        q->coll = CopyKept(src);   // natively the loop walks its own copy of a struct
    } else {
        throw RuntimeError(std::string("a query walks a List, an array, text, a Map, a range or a struct with Next(), "
                                       "found ") + detail::ValueKindName(src), 0);
    }
    if (reversed && q->kind != QueryCursor<V>::kList)
        throw RuntimeError("error OS2165: `Reversed()` walks a List, an array or a slice from its end", 0);
    if (reversed) q->i = q->coll.AsArray()->size();
    return q;
}

/// The source's next item (one value, or a Map's key and value), false at its end.
template <class V> bool BasicRuntime<V>::QuerySourceNext(QueryCursor<V>& q, std::vector<V>& item) {
    item.clear();
    if (q.done) return false;
    switch (q.kind) {
        case QueryCursor<V>::kList: {
            auto arr = q.coll.AsArray();
            if (q.reversed) {
                if (q.i == 0 || q.i > arr->size()) break;
                item.push_back((*arr)[--q.i]);
                return true;
            }
            if (q.i >= arr->size()) break;
            item.push_back((*arr)[q.i++]);
            return true;
        }
        case QueryCursor<V>::kMap: {
            auto m = q.coll.AsMap();
            while (q.i < q.keys.size()) {
                const std::string& k = q.keys[q.i++];
                auto f = m->find(k);
                if (f == m->end()) continue;
                item.push_back(V{k});
                item.push_back(f->second);
                return true;
            }
            break;
        }
        case QueryCursor<V>::kWalk: {
            std::vector<V> none;
            const V next = CallMethod(q.coll, "Next", none, true);
            if (OptionalState(next) != 2) break;
            item.push_back(OptionalItem(next));
            return true;
        }
        case QueryCursor<V>::kRange: {
            if constexpr (detail::HasInt<V>::value)
                if (q.started) q.cur = BinarySlow(Tok::Plus, q.cur, V::Int(1, IntKind::Lit));
            q.started = true;
            if (!BinarySlow(Tok::Lt, q.cur, q.end).AsBool()) break;
            item.push_back(q.cur);
            return true;
        }
        case QueryCursor<V>::kIterate: {
            if (q.started) {
                std::vector<V> a{q.cur};
                q.cur = CallValue(q.step, a);
            }
            q.started = true;
            item.push_back(q.cur);
            return true;
        }
        default: break;
    }
    q.done = true;
    return false;
}

/// `f` given the item (natively QApply): a lambda with as many parameters as the item has values gets them one
/// each; a lambda of one parameter given two or more gets them as a tuple; any other count is OS2164. `acc` first
/// (Combine's total so far) when there is one.
template <class V> V BasicRuntime<V>::QueryApply(const V& f, const std::vector<V>& item, const std::string& op, const V* acc) {
    std::vector<V> args;
    if (acc) args.push_back(*acc);
    args.insert(args.end(), item.begin(), item.end());
    if (IsLambda(f)) {
        std::size_t params = args.size();
        if (auto m = f.AsMap()) {
            auto id = m->find("__lambda");
            BasicRuntime* owner = ModuleOf(f);
            const auto& table = owner ? owner->lambdas : lambdas;
            if (id != m->end()) {
                auto lb = table.find(detail::SafeInt(id->second.AsFloat()));
                if (lb != table.end()) params = lb->second->params.size();
            }
        }
        if (params != args.size()) {
            if (!acc && params == 1 && args.size() > 1) {
                args = {detail::QueryItemValue(item)};
            } else {
                throw RuntimeError("error OS2164: this lambda takes " + std::to_string(params) +
                                   (params == 1 ? " value" : " values") + ", and `" + op + "` gives it " +
                                   std::to_string(args.size()) +
                                   (args.size() == 2 && !acc ? " (a key and a value, or an index and an item)" : ""), 0);
            }
        }
        return CallLambda(f, args);
    }
    if (!detail::IsCallableValue(f))
        throw RuntimeError("error OS2164: `" + op + "` takes a lambda, a function's name or a variable holding a function "
                           "value", 0);
    return CallValue(f, args);
}

/// The view's next item through every step, false at the end (a step that ends the query: First, Paired).
template <class V> bool BasicRuntime<V>::QueryNext(QueryCursor<V>& q, std::vector<V>& item) {
    for (;;) {
        if (!QuerySourceNext(q, item)) return false;
        bool keep = true;
        for (auto& st : q.stages) {
            const std::string& op = st.op;
            if (op == "Keep") {
                keep = QueryApply(st.arg, item, op).AsBool();
            } else if (op == "Convert") {
                V v = QueryApply(st.arg, item, op);
                item.assign(1, std::move(v));
            } else if (op == "Indexed") {
                if constexpr (detail::HasInt<V>::value) item.insert(item.begin(), V::Int((std::int64_t)st.count++, IntKind::U64));
            } else if (op == "First") {
                if (st.count == 0) { q.done = true; return false; }
                --st.count;
            } else if (op == "After") {
                if (st.count > 0) { --st.count; keep = false; }
            } else if (op == "Paired") {
                std::vector<V> o;
                if (!QuerySourceNext(*st.other, o)) { q.done = true; return false; }
                item.push_back(o[0]);
            }
            if (!keep) break;
        }
        if (keep) return true;
    }
}

/// The cursor of a view, its steps set up (counts read, Paired's walk started).
template <class V> std::shared_ptr<QueryCursor<V>> BasicRuntime<V>::QueryStart(const V& view) {
    auto m = view.AsMap();
    auto steps = (*m)["__query"].AsArray();
    const bool reversed = steps && !steps->empty() && (*(*steps)[0].AsArray())[0].AsString() == "Reversed";
    auto q = QuerySource((*m)["__src"], reversed);
    for (std::size_t k = reversed ? 1 : 0; steps && k < steps->size(); ++k) {
        auto st = (*steps)[k].AsArray();
        typename QueryCursor<V>::Stage s;
        s.op = (*st)[0].AsString();
        if (st->size() > 1) s.arg = (*st)[1];
        if (s.op == "Reversed")
            throw RuntimeError("error OS2165: `Reversed()` walks a List, an array or a slice from its end: write it first, "
                               "right after the List, array or slice", 0);
        if (s.op == "First" || s.op == "After") {
            const double n = detail::NumOf(s.arg);
            s.count = n <= 0 ? 0 : (std::uint64_t)n;
            if constexpr (detail::HasInt<V>::value)
                if (auto* iv = s.arg.IntValuePtr()) s.count = iv->kind == IntKind::U64 || iv->v >= 0 ? (std::uint64_t)iv->v : 0;
        }
        if (s.op == "Paired") {
            const V& other = s.arg;
            if (!(other.IsArray() || (detail::IsClassInstance(other) && FindMethod(ClassOf(other), "Next"))))
                throw RuntimeError(std::string("error OS2165: `Paired` walks a List, an array, a slice or a walk with Next() "
                                               "beside the query, found ") + detail::ValueKindName(other), 0);
            s.other = QuerySource(other, false);
            if (other.IsArray()) s.other->coll = other;   // read as the query runs, as natively (not a copy)
        }
        q->stages.push_back(std::move(s));
    }
    return q;
}

/// `src.m(args)` when it is a query step on a query source: a view (out is the view one step longer) or a result.
template <class V>
bool BasicRuntime<V>::QueryMethod(const V& src, const std::string& m, std::vector<V>& args, V& out) {
  if constexpr (!detail::HasInt<V>::value) {
    (void)src; (void)m; (void)args; (void)out;
    return false;
  } else {
    if (!detail::TypedNumbersOn() || m.empty() || m[0] < 'A' || m[0] > 'Z') return false;
    const bool view = QueryViewStep(m);
    if (!view && !QueryResultStep(m)) return false;
    const bool isView = detail::IsQueryView(src);
    if (!isView) {
        if (src.IsArray()) {
            if (src.AsArray()->tuple) return false;
        } else if (src.IsString()) {
            if (m == "CountOf" || m == "Find") return false;   // okay.text's own (`s.CountOf("ab")`), as natively
        } else if (detail::IsClassInstance(src)) {
            const UserClass* c = ClassOf(src);
            if (!c || FindMethod(c, m) || !FindMethod(c, "Next")) return false;
        } else if (!detail::IsPlainMap(src)) {
            return false;
        }
    }
    const std::string op = m == "Count" ? "CountOf" : m == "Find" ? "FindFirst" : m;
    const std::size_t n = args.size();
    auto need = [&](std::size_t lo, std::size_t hi) {
        if (n < lo || n > hi)
            throw RuntimeError("error OS2005: `" + op + "` takes " +
                               (lo == hi ? std::to_string(lo) + (lo == 1 ? " argument" : " arguments")
                                         : std::to_string(lo) + " or " + std::to_string(hi) + " arguments") +
                               ", got " + std::to_string(n), 0);
    };
    if (view) {
        need(op == "Indexed" || op == "Reversed" ? 0 : 1, op == "Indexed" || op == "Reversed" ? 0 : 1);
        out = isView ? CopyKept(src) : detail::QueryView(src);
        if (isView) {   // a new view: the steps list of its own (the source is kept as it is)
            V steps = V::MakeArray();
            *steps.AsArray() = *(*src.AsMap())["__query"].AsArray();
            (*out.AsMap())["__query"] = steps;
            (*out.AsMap())["__src"] = (*src.AsMap())["__src"];
        }
        V st = V::MakeArray();
        st.AsArray()->push_back(V{op});
        if (n) st.AsArray()->push_back(args[0]);
        (*out.AsMap())["__query"].AsArray()->push_back(st);
        return true;
    }
    // `xs.Count()` of a List or Map is its Length() (design note 126)
    if (op == "CountOf" && n == 0 && !isView && (src.IsArray() || detail::IsPlainMap(src))) {
        out = V::Int((std::int64_t)(src.IsArray() ? src.AsArray()->size() : src.AsMap()->size()), IntKind::U64);
        return true;
    }
    if (op == "Total" || op == "CountOf") need(0, 1);
    else if (op == "Combine") need(2, 2);
    else if (op == "Smallest" || op == "Largest" || op == "ToList" || op == "Sorted" || op == "Unique") need(0, 0);
    else need(1, 1);
    const V viewV = isView ? src : detail::QueryView(src);
    auto q = QueryStart(viewV);
    if (q->kind == QueryCursor<V>::kIterate) {   // as natively: a result of Iterate needs an end
        bool ends = op == "Any" || op == "All" || op == "FindFirst" || op == "IndexOf";
        for (const auto& st : q->stages) ends = ends || st.op == "First";
        if (!ends)
            throw RuntimeError("error OS2165: `Iterate` never ends: take `.First(n)` of it (or end with Any, All, FindFirst "
                               "or IndexOf, which stop at the first match)", 0);
    }
    std::vector<V> item;
    auto u64 = [](std::uint64_t x) { return V::Int((std::int64_t)x, IntKind::U64); };
    if (op == "Total") {
        // natively the total starts at the item type's zero: a typed List's item kind, else a long 0 until an item
        V acc = V::Int(0, IntKind::I64);
        bool typed = false;
        if (!isView && src.IsArray()) {
            const unsigned char k = detail::ItemKindOf(src);
            if (k != KAny) { acc = DefaultForKind<V>(k); typed = true; }
        }
        bool first = true;
        while (QueryNext(*q, item)) {
            V x = n == 0 ? detail::QueryItemValue(item) : QueryApply(args[0], item, op);
            if (first && !typed) {   // the zero of the item's own type
                if (auto* iv = x.IntValuePtr()) acc = V::Int(0, iv->kind);
                else if (auto* r = x.RealPtr()) acc = V::MakeReal(0.0, r->kind);
            }
            first = false;
            acc = BinarySlow(Tok::Plus, acc, x);
        }
        out = acc;
    } else if (op == "Combine") {
        V acc = args[0];
        while (QueryNext(*q, item)) acc = QueryApply(args[1], item, op, &acc);
        out = acc;
    } else if (op == "CountOf") {
        std::uint64_t c = 0;
        while (QueryNext(*q, item))
            if (n == 0 || QueryApply(args[0], item, op).AsBool()) ++c;
        out = u64(c);
    } else if (op == "Any" || op == "All") {
        bool r = op == "All";
        while (QueryNext(*q, item)) {
            const bool t = QueryApply(args[0], item, op).AsBool();
            if (op == "Any" && t) { r = true; break; }
            if (op == "All" && !t) { r = false; break; }
        }
        out = V{r};
    } else if (op == "FindFirst") {
        out = MakeOptional<V>(nullptr);
        while (QueryNext(*q, item))
            if (QueryApply(args[0], item, op).AsBool()) {
                const V x = detail::QueryItemValue(item);
                out = MakeOptional<V>(&x);
                break;
            }
    } else if (op == "IndexOf") {
        out = MakeOptional<V>(nullptr);
        std::uint64_t at = 0;
        while (QueryNext(*q, item)) {
            if (BinarySlow(Tok::Eq, detail::QueryItemValue(item), args[0]).AsBool()) {
                const V x = u64(at);
                out = MakeOptional<V>(&x);
                break;
            }
            ++at;
        }
    } else if (op == "Smallest" || op == "Largest" || op == "SmallestBy" || op == "LargestBy") {
        const bool by = op == "SmallestBy" || op == "LargestBy";
        const Tok cmp = op == "Smallest" || op == "SmallestBy" ? Tok::Lt : Tok::Gt;
        bool have = false;
        V best, bestKey;
        while (QueryNext(*q, item)) {
            const V x = detail::QueryItemValue(item);
            const V key = by ? QueryApply(args[0], item, op) : x;
            if (!have || BinarySlow(cmp, key, bestKey).AsBool()) {   // the first of equal ones stays, as natively
                best = x;
                bestKey = key;
                have = true;
            }
        }
        out = MakeOptional<V>(have ? &best : nullptr);
    } else if (op == "ToList" || op == "Sorted" || op == "SortedBy" || op == "Unique") {
        out = V::MakeArray();
        auto& xs = *out.AsArray();
        while (QueryNext(*q, item)) {
            V x = detail::QueryItemValue(item);
            if (op == "Unique") {
                bool seen = false;
                for (const V& y : xs)
                    if (ValuesEqual(y, x)) { seen = true; break; }
                if (seen) continue;
            }
            xs.push_back(CopyKept(x));
        }
        if (op == "Sorted") {
            std::vector<V> none;
            V ignored;
            if (!SortObjects(out, "Sort", none)) detail::CallValueMethod<V>(out, "Sort", none, ignored, nullptr);
        } else if (op == "SortedBy") {   // natively `SortBy((a, b) => key(a) < key(b))`: the introsort (design note 226)
            const V f = args[0];
            detail::IntroSort(xs, [&](const V& a, const V& b) {
                std::vector<V> ia{a}, ib{b};
                return BinarySlow(Tok::Lt, QueryApply(f, ia, op), QueryApply(f, ib, op)).AsBool();
            });
        }
    } else if (op == "Grouped") {
        out = V::MakeMap();
        auto& groups = *out.AsMap();
        while (QueryNext(*q, item)) {
            const V key = QueryApply(args[0], item, op);
            V& list = groups[key.AsString()];
            if (!list.IsArray()) list = V::MakeArray();
            list.AsArray()->push_back(CopyKept(detail::QueryItemValue(item)));
        }
    } else if (op == "Joined") {
        const std::string sep = args[0].AsString();
        std::string text;
        bool more = false;
        while (QueryNext(*q, item)) {
            if (more) text += sep;
            more = true;
            text += Text(detail::QueryItemValue(item));
            detail::CheckTextLength(text.size());
        }
        out = V{text};
    }
    return true;
  }
}

} // namespace okayscript
