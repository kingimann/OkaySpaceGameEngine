// okay::js library: Iterator, the iterator helpers and Array.fromAsync. Written from ECMA-262 only:
// 27.1.3 (the Iterator constructor and Iterator.from, with %WrapForValidIteratorPrototype%), 27.1.4 (the
// methods of Iterator.prototype and its two "weak" accessors, SetterThatIgnoresPrototypeProperties), 27.1.2
// (%IteratorHelperPrototype% and the iterator helper objects), 7.4 (GetIteratorDirect, GetIteratorFlattenable,
// IteratorStep, IteratorStepValue, IteratorClose) and 23.1.2.2 (Array.fromAsync) with 27.1.6 (async-from-sync
// iterators) and 27.7.5.3 (Await).
//
// The spec writes each helper as a generator closure. We have no generator for native code, so a helper object
// is a small state machine (HelperObj): the kind says which closure it stands for, `state` is the generator's
// [[GeneratorState]] (suspended-start, suspended-yield, executing, completed) and the few locals of the closure
// (counter, remaining, the inner iterator of flatMap) are fields. Where the spec's closure ends in an abrupt
// completion the state becomes "completed" before the error leaves next().
//
// Our choice where the spec text has changed over time: the methods that take a callback or a limit close the
// receiver when that argument is not valid (the ES2026 wording: "IfAbruptCloseIterator" on argument validation),
// and the receiver's `next` is read after the arguments are checked.
#include "JsInternal.hpp"
#include <cmath>
#include <limits>

namespace okay::js {

void PromiseReact(Runtime& rt, PromiseObj* p, const Value& onFulfilled, const Value& onRejected);   // JsLibCollections.cpp

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

/// An iterator helper object (27.1.2) or an Iterator.from wrapper (27.1.3.2.1.1).
struct HelperObj : Object {
    enum Kind : std::uint8_t { Map, Filter, Take, Drop, FlatMap, Wrap };
    enum State : std::uint8_t { Start, Yielded, Running, Done };   ///< suspended-start / suspended-yield / executing / completed
    Kind kind = Map;
    State state = Start;
    bool inner = false;          ///< flatMap: an inner iterator is being read
    Value iter, next;            ///< [[UnderlyingIterator]] and its next method (GetIteratorDirect)
    Value fn;                    ///< the mapper, predicate
    Value innerIter, innerNext;  ///< flatMap's inner iterator
    double counter = 0;
    double remaining = 0;        ///< take / drop: how many are left (may be Infinity)
    HelperObj() : Object(Cls::IterHelper) {}
    void Trace(Runtime& rt) override {
        Object::Trace(rt);
        rt.MarkValue(iter);
        rt.MarkValue(next);
        rt.MarkValue(fn);
        rt.MarkValue(innerIter);
        rt.MarkValue(innerNext);
    }
};

// ---- 7.4 iterator operations on a plain (iterator, next method) pair

/// 7.3.11 GetMethod: undefined when the property is undefined or null.
Value GetMethodOf(Runtime& rt, const Value& v, GcObj* key) {
    Value m = rt.Get(v, key);
    rt.Keep(m);
    if (m.IsNullish()) return Value();
    if (!rt.IsCallable(m)) rt.ThrowType("a method that should be a function is not one");
    return m;
}

/// 7.4.9 IteratorStepValue (with `out` null: 7.4.8 IteratorStep, which does not read `value`). False when done.
bool Step(Runtime& rt, const Value& iter, const Value& next, Value* out) {
    rt.Charge(1);
    Value res = rt.Call(next, iter, nullptr, 0);
    if (!res.IsObj()) rt.ThrowType("an iterator's next() must return an object");
    if (rt.ToBoolean(rt.Get(res, rt.atoms->done))) return false;
    if (out) {
        *out = rt.Get(res, rt.atoms->value);
        rt.Keep(*out);
    }
    return true;
}

/// 7.4.11 IteratorClose with a normal (or return) completion: errors of `return` propagate.
void CloseNormal(Runtime& rt, const Value& iter) {
    Value m = GetMethodOf(rt, iter, rt.atoms->ret);
    if (m.IsUndef()) return;
    Value r = rt.Call(m, iter, nullptr, 0);
    if (!r.IsObj()) rt.ThrowType("an iterator's return() must return an object");
}

/// 7.4.11 IteratorClose with a throw completion: whatever `return` does is dropped.
void CloseQuiet(Runtime& rt, const Value& iter) {
    try {
        Value m = GetMethodOf(rt, iter, rt.atoms->ret);
        if (!m.IsUndef()) rt.Call(m, iter, nullptr, 0);
    } catch (const JsThrow&) {
        rt.exception = Value();
    }
}

/// Inside `catch (const JsThrow&)`: close `iter`, then throw the same exception again.
[[noreturn]] void RethrowAfterClose(Runtime& rt, const Value& iter) {
    Value e = rt.exception;
    rt.exception = Value();
    rt.Keep(e);
    CloseQuiet(rt, iter);
    rt.Throw(e);
}

/// IfAbruptCloseIterator around a piece of work.
template <class F> auto Closing(Runtime& rt, const Value& iter, F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const JsThrow&) {
        RethrowAfterClose(rt, iter);
    }
}

/// Throw a new error and close `iter` first (an argument that failed its validation).
[[noreturn]] void ThrowAndClose(Runtime& rt, const Value& iter, ErrorType t, const std::string& msg) {
    Object* err = rt.NewError(t, msg);
    rt.Keep(err);
    CloseQuiet(rt, iter);
    rt.Throw(Value::Obj(err));
}

/// 7.4.2 GetIteratorFlattenable. `iter` and `next` get the iterator record (GetIteratorDirect).
void GetFlattenable(Runtime& rt, const Value& obj, bool allowStrings, Value& iter, Value& next) {
    if (!obj.IsObj() && !(allowStrings && obj.IsStr())) rt.ThrowType("the value is not an object that can be iterated");
    Value m = GetMethodOf(rt, obj, rt.symIterator);
    if (m.IsUndef()) iter = obj;
    else iter = rt.Call(m, obj, nullptr, 0);
    if (!iter.IsObj()) rt.ThrowType("[Symbol.iterator]() must return an object");
    rt.Keep(iter);
    next = rt.Get(iter, rt.atoms->next);
    rt.Keep(next);
}

// ---- 27.1.3 Iterator

Value IteratorCtor(Runtime& rt, CallArgs& a) {
    if (!a.newTarget || a.newTarget == a.callee) rt.ThrowType("Iterator is abstract: it can only be extended with a class");
    Value pr = rt.Get(Value::Obj(a.newTarget), rt.atoms->prototype);
    return Value::Obj(rt.NewObject(pr.IsObj() ? pr.O() : rt.iteratorProto));
}

/// 27.1.4.1.2 / 27.1.4.14.2 SetterThatIgnoresPrototypeProperties(this, %Iterator.prototype%, p, v); slots[0] is the home, slots[1] the key.
Value WeakSetter(Runtime& rt, CallArgs& a) {
    if (!a.thisv.IsObj()) rt.ThrowType("the setter needs an object as 'this'");
    Object* home = a.callee->slots[0].O();
    GcObj* key = a.callee->slots[1].p;
    if (a.thisv.O() == home) rt.ThrowType("this property of Iterator.prototype can not be changed");
    Prop existing;
    if (!rt.GetOwnProperty(a.thisv.O(), key, existing)) rt.DefineData(a.thisv.O(), key, a[0]);
    else rt.Put(a.thisv, key, a[0]);
    return Value();
}

/// Is `iterator` an instance of %Iterator% (7.3.21 OrdinaryHasInstance, with the prototype chain read through [[GetPrototypeOf]])?
bool InheritsIterator(Runtime& rt, Object* o) {
    for (Object* p = rt.GetPrototypeOf(o); p; p = rt.GetPrototypeOf(p))
        if (p == rt.iteratorProto) return true;
    return false;
}

/// 27.1.3.2.1 Iterator.from; slots[0] is %WrapForValidIteratorPrototype%.
Value IteratorFrom(Runtime& rt, CallArgs& a) {
    Value iter, next;
    GetFlattenable(rt, a[0], true, iter, next);
    if (InheritsIterator(rt, iter.O())) return iter;
    HelperObj* w = rt.Alloc<HelperObj>();
    w->kind = HelperObj::Wrap;
    w->proto = a.callee->slots[0].O();
    w->iter = iter;
    w->next = next;
    return Value::Obj(w);
}

HelperObj* ThisHelper(Runtime& rt, const Value& v, bool wrap) {
    if (!v.IsObj() || v.O()->cls != Cls::IterHelper || (static_cast<HelperObj*>(v.O())->kind == HelperObj::Wrap) != wrap)
        rt.ThrowType(wrap ? "this is not an iterator made by Iterator.from" : "this is not an iterator helper object");
    return static_cast<HelperObj*>(v.O());
}

Value WrapNext(Runtime& rt, CallArgs& a) {   // 27.1.3.2.1.1.1
    HelperObj* w = ThisHelper(rt, a.thisv, true);
    return rt.Call(w->next, w->iter, nullptr, 0);
}
Value WrapReturn(Runtime& rt, CallArgs& a) {   // 27.1.3.2.1.1.2
    HelperObj* w = ThisHelper(rt, a.thisv, true);
    Value m = GetMethodOf(rt, w->iter, rt.atoms->ret);
    if (m.IsUndef()) return MakeIterResult(rt, Value(), true);
    return rt.Call(m, w->iter, nullptr, 0);
}

// ---- 27.1.2 the helper objects: one step of the closure each method stands for

/// Runs the closure up to its next Yield. True with the value in `out`, false when the closure returned.
bool HelperStep(Runtime& rt, HelperObj* h, Value& out) {
    const Value it = h->iter;
    switch (h->kind) {
        case HelperObj::Map: {   // 27.1.4.8
            Value v;
            if (!Step(rt, it, h->next, &v)) return false;
            Value args[2] = {v, Value::Num(h->counter)};
            out = Closing(rt, it, [&] { return rt.Call(h->fn, Value(), args, 2); });
            h->counter += 1;
            return true;
        }
        case HelperObj::Filter: {   // 27.1.4.4
            for (;;) {
                Runtime::ScratchScope ss(rt);
                Value v;
                if (!Step(rt, it, h->next, &v)) return false;
                Value args[2] = {v, Value::Num(h->counter)};
                Value selected = Closing(rt, it, [&] { return rt.Call(h->fn, Value(), args, 2); });
                h->counter += 1;
                if (rt.ToBoolean(selected)) {
                    out = v;
                    rt.Keep(out);
                    return true;
                }
            }
        }
        case HelperObj::Take:   // 27.1.4.12
            if (h->remaining == 0) {
                CloseNormal(rt, it);
                return false;
            }
            if (h->remaining != kInf) h->remaining -= 1;
            return Step(rt, it, h->next, &out);
        case HelperObj::Drop:   // 27.1.4.3
            while (h->remaining > 0) {
                if (h->remaining != kInf) h->remaining -= 1;
                if (!Step(rt, it, h->next, nullptr)) return false;
            }
            return Step(rt, it, h->next, &out);
        case HelperObj::FlatMap: {   // 27.1.4.5
            for (;;) {
                Runtime::ScratchScope ss(rt);
                if (h->inner) {
                    Value v;
                    bool more = Closing(rt, it, [&] { return Step(rt, h->innerIter, h->innerNext, &v); });
                    if (more) {
                        out = v;
                        rt.Keep(out);
                        return true;
                    }
                    h->inner = false;
                    continue;
                }
                Value v;
                if (!Step(rt, it, h->next, &v)) return false;
                Value args[2] = {v, Value::Num(h->counter)};
                Value mapped = Closing(rt, it, [&] { return rt.Call(h->fn, Value(), args, 2); });
                rt.Keep(mapped);
                Value ii, in;
                Closing(rt, it, [&] { GetFlattenable(rt, mapped, false, ii, in); });
                h->innerIter = ii;
                h->innerNext = in;
                h->inner = true;
                h->counter += 1;
            }
        }
        case HelperObj::Wrap: break;
    }
    return false;
}

Value HelperNext(Runtime& rt, CallArgs& a) {   // 27.1.2.1.1: GeneratorResume
    HelperObj* h = ThisHelper(rt, a.thisv, false);
    if (h->state == HelperObj::Running) rt.ThrowType("the iterator helper is already running");
    if (h->state == HelperObj::Done) return MakeIterResult(rt, Value(), true);
    h->state = HelperObj::Running;
    try {
        Value out;
        if (!HelperStep(rt, h, out)) {
            h->state = HelperObj::Done;
            return MakeIterResult(rt, Value(), true);
        }
        h->state = HelperObj::Yielded;
        return MakeIterResult(rt, out, false);
    } catch (...) {
        h->state = HelperObj::Done;
        throw;
    }
}

Value HelperReturn(Runtime& rt, CallArgs& a) {   // 27.1.2.1.2
    HelperObj* h = ThisHelper(rt, a.thisv, false);
    if (h->state == HelperObj::Running) rt.ThrowType("the iterator helper is already running");
    if (h->state == HelperObj::Done) return MakeIterResult(rt, Value(), true);
    const bool started = h->state == HelperObj::Yielded;
    h->state = HelperObj::Done;
    if (started && h->kind == HelperObj::FlatMap && h->inner) {
        // the return completion reaches the Yield inside flatMap's inner loop: close the inner iterator, then the outer
        h->inner = false;
        Value ii = h->innerIter;
        try {
            CloseNormal(rt, ii);
        } catch (const JsThrow&) {
            RethrowAfterClose(rt, h->iter);
        }
    }
    CloseNormal(rt, h->iter);
    return MakeIterResult(rt, Value(), true);
}

// ---- 27.1.4 Iterator.prototype methods

struct Direct {
    Value iter, next;
};

/// The start every method shares: `this` must be an object; with `needFn` the first argument must be callable
/// (otherwise the receiver is closed); then GetIteratorDirect.
Direct Prelude(Runtime& rt, CallArgs& a, bool needFn, const char* what) {
    if (!a.thisv.IsObj()) rt.ThrowType(std::string("Iterator.prototype.") + what + " needs an object as 'this'");
    Direct d;
    d.iter = a.thisv;
    if (needFn && !rt.IsCallable(a[0])) ThrowAndClose(rt, d.iter, ErrorType::TypeError, std::string("Iterator.prototype.") + what + " needs a function");
    d.next = rt.Get(d.iter, rt.atoms->next);
    rt.Keep(d.next);
    return d;
}

Value MakeHelper(Runtime& rt, CallArgs& a, HelperObj::Kind kind, const char* what) {
    if (!a.thisv.IsObj()) rt.ThrowType(std::string("Iterator.prototype.") + what + " needs an object as 'this'");
    Value o = a.thisv;
    double limit = 0;
    if (kind == HelperObj::Take || kind == HelperObj::Drop) {
        try {
            limit = rt.ToNumber(a[0]);
        } catch (const JsThrow&) {
            RethrowAfterClose(rt, o);
        }
        if (std::isnan(limit)) ThrowAndClose(rt, o, ErrorType::RangeError, std::string("Iterator.prototype.") + what + " needs a number");
        limit = std::trunc(limit);
        if (limit < 0) ThrowAndClose(rt, o, ErrorType::RangeError, std::string("Iterator.prototype.") + what + " needs a number that is not negative");
    } else if (!rt.IsCallable(a[0])) {
        ThrowAndClose(rt, o, ErrorType::TypeError, std::string("Iterator.prototype.") + what + " needs a function");
    }
    HelperObj* h = rt.Alloc<HelperObj>();
    h->kind = kind;
    h->proto = a.callee->slots[0].O();
    h->iter = o;
    h->next = rt.Get(o, rt.atoms->next);
    h->fn = a[0];
    h->remaining = limit;
    return Value::Obj(h);
}

Value IterMap(Runtime& rt, CallArgs& a) { return MakeHelper(rt, a, HelperObj::Map, "map"); }
Value IterFilter(Runtime& rt, CallArgs& a) { return MakeHelper(rt, a, HelperObj::Filter, "filter"); }
Value IterTake(Runtime& rt, CallArgs& a) { return MakeHelper(rt, a, HelperObj::Take, "take"); }
Value IterDrop(Runtime& rt, CallArgs& a) { return MakeHelper(rt, a, HelperObj::Drop, "drop"); }
Value IterFlatMap(Runtime& rt, CallArgs& a) { return MakeHelper(rt, a, HelperObj::FlatMap, "flatMap"); }

Value IterReduce(Runtime& rt, CallArgs& a) {   // 27.1.4.9
    Direct d = Prelude(rt, a, true, "reduce");
    Value acc;
    double counter = 0;
    if (a.argc < 2) {
        if (!Step(rt, d.iter, d.next, &acc)) rt.ThrowType("reduce of an empty iterator with no initial value");
        counter = 1;
    } else {
        acc = a[1];
    }
    Runtime::RootedVector root(rt);   // the accumulator outlives each step's scratch scope
    root.v.push_back(acc);
    Value v;
    for (;;) {
        Runtime::ScratchScope ss(rt);
        if (!Step(rt, d.iter, d.next, &v)) return root.v[0];
        Value args[3] = {root.v[0], v, Value::Num(counter)};
        root.v[0] = Closing(rt, d.iter, [&] { return rt.Call(a[0], Value(), args, 3); });
        counter += 1;
    }
}

Value IterToArray(Runtime& rt, CallArgs& a) {   // 27.1.4.13
    Direct d = Prelude(rt, a, false, "toArray");
    ArrayObj* out = rt.NewArray();
    rt.Keep(out);
    Value v;
    while (Step(rt, d.iter, d.next, &v)) rt.DefineIndex(out, out->length, v);
    return Value::Obj(out);
}

Value IterForEach(Runtime& rt, CallArgs& a) {   // 27.1.4.6
    Direct d = Prelude(rt, a, true, "forEach");
    double counter = 0;
    Value v;
    for (;;) {
        Runtime::ScratchScope ss(rt);
        if (!Step(rt, d.iter, d.next, &v)) return Value();
        Value args[2] = {v, Value::Num(counter)};
        Closing(rt, d.iter, [&] { rt.Call(a[0], Value(), args, 2); });
        counter += 1;
    }
}

Value IterSome(Runtime& rt, CallArgs& a) {   // 27.1.4.11
    Direct d = Prelude(rt, a, true, "some");
    double counter = 0;
    Value v;
    for (;;) {
        Runtime::ScratchScope ss(rt);
        if (!Step(rt, d.iter, d.next, &v)) return Value::Bool(false);
        Value args[2] = {v, Value::Num(counter)};
        Value r = Closing(rt, d.iter, [&] { return rt.Call(a[0], Value(), args, 2); });
        if (rt.ToBoolean(r)) {
            CloseNormal(rt, d.iter);
            return Value::Bool(true);
        }
        counter += 1;
    }
}

Value IterEvery(Runtime& rt, CallArgs& a) {   // 27.1.4.3 (every)
    Direct d = Prelude(rt, a, true, "every");
    double counter = 0;
    Value v;
    for (;;) {
        Runtime::ScratchScope ss(rt);
        if (!Step(rt, d.iter, d.next, &v)) return Value::Bool(true);
        Value args[2] = {v, Value::Num(counter)};
        Value r = Closing(rt, d.iter, [&] { return rt.Call(a[0], Value(), args, 2); });
        if (!rt.ToBoolean(r)) {
            CloseNormal(rt, d.iter);
            return Value::Bool(false);
        }
        counter += 1;
    }
}

Value IterFind(Runtime& rt, CallArgs& a) {   // 27.1.4.5 (find)
    Direct d = Prelude(rt, a, true, "find");
    double counter = 0;
    Value v;
    for (;;) {
        Runtime::ScratchScope ss(rt);
        if (!Step(rt, d.iter, d.next, &v)) return Value();
        Value args[2] = {v, Value::Num(counter)};
        Value r = Closing(rt, d.iter, [&] { return rt.Call(a[0], Value(), args, 2); });
        if (rt.ToBoolean(r)) {
            CloseNormal(rt, d.iter);
            rt.Keep(v);
            return v;
        }
        counter += 1;
    }
}

// ---- 23.1.2.2 Array.fromAsync: the async closure as a state machine; each Await is a promise reaction that comes back to Resume

struct FromAsyncObj : Object {
    Value items, C, mapfn, thisArg, A, iter, next, arrayLike, pending;
    PromiseObj* promise = nullptr;
    bool mapping = false;
    int mode = 0;   ///< 0 an async iterator, 1 a sync iterator (read as an async-from-sync iterator, 27.1.6), 2 an array-like
    double k = 0, len = 0;
    FromAsyncObj() : Object(Cls::Opaque) {}
    void Trace(Runtime& rt) override {
        Object::Trace(rt);
        rt.MarkValue(items);
        rt.MarkValue(C);
        rt.MarkValue(mapfn);
        rt.MarkValue(thisArg);
        rt.MarkValue(A);
        rt.MarkValue(iter);
        rt.MarkValue(next);
        rt.MarkValue(arrayLike);
        rt.MarkValue(pending);
        if (promise) rt.Mark(promise);
    }
};

enum FromAsyncStep : int {
    kNextResult = 1,   // the (awaited) result of an async iterator's next()
    kSyncValue,        // a sync iterator's value, awaited once (the async-from-sync iterator's unwrap)
    kSyncValue2,       // ... and once more (the caller's Await of the promise that iterator returned)
    kSyncDone,         // the last result of a sync iterator
    kMapped,           // the awaited result of the mapping function (iterator modes)
    kClosed,           // the awaited result of the iterator's return() after an error
    kElement,          // array-like: an awaited element
    kElementMapped,    // array-like: an awaited mapped element
};

Value FromAsyncResume(Runtime& rt, CallArgs& a);

void Await(Runtime& rt, FromAsyncObj* f, const Value& v, int step) {
    PromiseObj* p = PromiseResolveValue(rt, v);
    NativeFunc* onF = rt.NewNative(FromAsyncResume, "", 1, {Value::Obj(f), Value::Num(step), Value::Bool(false)});
    NativeFunc* onR = rt.NewNative(FromAsyncResume, "", 1, {Value::Obj(f), Value::Num(step), Value::Bool(true)});
    PromiseReact(rt, p, Value::Obj(onF), Value::Obj(onR));
}

void FromAsyncNext(Runtime& rt, FromAsyncObj* f);
void FromAsyncElement(Runtime& rt, FromAsyncObj* f);

void FromAsyncFinish(Runtime& rt, FromAsyncObj* f) {
    rt.Put(f->A, rt.atoms->length, Value::Num(f->mode == 2 ? f->len : f->k));
    ResolvePromise(rt, f->promise, f->A);
}

/// IfAbruptCloseAsyncIterator / AsyncIteratorClose (7.4.13) with a throw completion: call return(), await what it gives,
/// then fail with the original error.
void FromAsyncClose(Runtime& rt, FromAsyncObj* f, const Value& err) {
    f->pending = err;
    try {
        Value m = GetMethodOf(rt, f->iter, rt.atoms->ret);
        if (!m.IsUndef()) {
            Value r = rt.Call(m, f->iter, nullptr, 0);
            Await(rt, f, r, kClosed);
            return;
        }
    } catch (const JsThrow&) {
        rt.exception = Value();
    }
    RejectPromise(rt, f->promise, err);
}

/// A value that is ready to be stored at index k (CreateDataPropertyOrThrow), then on to the next one.
void FromAsyncStore(Runtime& rt, FromAsyncObj* f, const Value& v) {
    try {
        rt.DefineData(f->A.O(), rt.ToPropertyKey(Value::Num(f->k)), v);
    } catch (const JsThrow&) {
        Value e = rt.exception;
        rt.exception = Value();
        rt.Keep(e);
        if (f->mode == 2) RejectPromise(rt, f->promise, e);
        else FromAsyncClose(rt, f, e);
        return;
    }
    f->k += 1;
    if (f->mode == 2) FromAsyncElement(rt, f);
    else FromAsyncNext(rt, f);
}

/// The next value of an iterator mode is known: map it (and await that) or store it.
void FromAsyncValue(Runtime& rt, FromAsyncObj* f, const Value& v) {
    if (!f->mapping) {
        FromAsyncStore(rt, f, v);
        return;
    }
    Value mapped;
    try {
        Value args[2] = {v, Value::Num(f->k)};
        mapped = rt.Call(f->mapfn, f->thisArg, args, 2);
    } catch (const JsThrow&) {
        Value e = rt.exception;
        rt.exception = Value();
        rt.Keep(e);
        FromAsyncClose(rt, f, e);
        return;
    }
    Await(rt, f, mapped, kMapped);
}

void FromAsyncNext(Runtime& rt, FromAsyncObj* f) {
    rt.Charge(1);
    Value res = rt.Call(f->next, f->iter, nullptr, 0);
    if (f->mode == 0) {
        Await(rt, f, res, kNextResult);
        return;
    }
    // 27.1.6.2.1 %AsyncFromSyncIteratorPrototype%.next: the result must be an object, then its value is awaited
    if (!res.IsObj()) rt.ThrowType("an iterator's next() must return an object");
    const bool done = rt.ToBoolean(rt.Get(res, rt.atoms->done));
    Value v = rt.Get(res, rt.atoms->value);
    rt.Keep(v);
    Await(rt, f, v, done ? kSyncDone : kSyncValue);
}

void FromAsyncElement(Runtime& rt, FromAsyncObj* f) {
    rt.Charge(1);
    if (f->k >= f->len) {
        FromAsyncFinish(rt, f);
        return;
    }
    Value kv = rt.GetV(f->arrayLike, Value::Num(f->k));
    rt.Keep(kv);
    Await(rt, f, kv, kElement);
}

void FromAsyncBegin(Runtime& rt, FromAsyncObj* f) {
    if (!f->mapfn.IsUndef()) {
        if (!rt.IsCallable(f->mapfn)) rt.ThrowType("Array.fromAsync's second argument must be a function");
        f->mapping = true;
    }
    Value usingAsync = GetMethodOf(rt, f->items, rt.symAsyncIterator);
    Value usingSync;
    if (usingAsync.IsUndef()) usingSync = GetMethodOf(rt, f->items, rt.symIterator);
    if (!usingAsync.IsUndef() || !usingSync.IsUndef()) {
        f->mode = usingAsync.IsUndef() ? 1 : 0;
        f->iter = rt.Call(usingAsync.IsUndef() ? usingSync : usingAsync, f->items, nullptr, 0);
        if (!f->iter.IsObj()) rt.ThrowType("the iterator method must return an object");
        f->next = rt.Get(f->iter, rt.atoms->next);
        f->A = rt.IsConstructor(f->C) ? rt.Construct(f->C, nullptr, 0) : Value::Obj(rt.NewArray());
        if (!f->A.IsObj()) rt.ThrowType("the constructor did not make an object");
        FromAsyncNext(rt, f);
        return;
    }
    f->mode = 2;
    f->arrayLike = Value::Obj(rt.ToObject(f->items));
    f->len = (double)rt.LengthOf(f->arrayLike);
    if (rt.IsConstructor(f->C)) {
        Value n = Value::Num(f->len);
        f->A = rt.Construct(f->C, &n, 1);
    } else {
        f->A = Value::Obj(rt.NewArray());
    }
    if (!f->A.IsObj()) rt.ThrowType("the constructor did not make an object");
    FromAsyncElement(rt, f);
}

/// One job of the closure: what happens after an Await (slots: the state, the step, whether the promise was rejected).
Value FromAsyncResume(Runtime& rt, CallArgs& a) {
    FromAsyncObj* f = static_cast<FromAsyncObj*>(a.callee->slots[0].O());
    const int step = (int)a.callee->slots[1].n;
    const bool rejected = a.callee->slots[2].b;
    const Value v = a[0];
    try {
        if (step == kClosed) {   // the original error wins, whatever return() did
            RejectPromise(rt, f->promise, f->pending);
            return Value();
        }
        if (rejected) {
            rt.Keep(v);
            if (step == kMapped) {
                FromAsyncClose(rt, f, v);
                return Value();
            }
            if (f->mode == 1 && step == kSyncValue) CloseQuiet(rt, f->iter);   // a sync iterator whose value rejected is closed (27.1.6.2.1)
            RejectPromise(rt, f->promise, v);
            return Value();
        }
        switch (step) {
            case kNextResult: {
                if (!v.IsObj()) rt.ThrowType("an iterator's next() must return an object");
                if (rt.ToBoolean(rt.Get(v, rt.atoms->done))) {
                    FromAsyncFinish(rt, f);
                    return Value();
                }
                Value nv = rt.Get(v, rt.atoms->value);
                rt.Keep(nv);
                FromAsyncValue(rt, f, nv);
                break;
            }
            case kSyncValue: Await(rt, f, v, kSyncValue2); break;
            case kSyncValue2: FromAsyncValue(rt, f, v); break;
            case kSyncDone: FromAsyncFinish(rt, f); break;
            case kMapped: FromAsyncStore(rt, f, v); break;
            case kElement: {
                if (!f->mapping) {
                    FromAsyncStore(rt, f, v);
                    break;
                }
                Value args[2] = {v, Value::Num(f->k)};
                Value mapped = rt.Call(f->mapfn, f->thisArg, args, 2);
                Await(rt, f, mapped, kElementMapped);
                break;
            }
            case kElementMapped: FromAsyncStore(rt, f, v); break;
            default: break;
        }
    } catch (const JsThrow&) {
        Value e = rt.exception;
        rt.exception = Value();
        RejectPromise(rt, f->promise, e);
    }
    return Value();
}

Value ArrayFromAsync(Runtime& rt, CallArgs& a) {
    PromiseObj* promise = NewPromise(rt);
    FromAsyncObj* f = rt.Alloc<FromAsyncObj>();
    f->promise = promise;
    f->items = a[0];
    f->C = a.thisv;
    f->mapfn = a[1];
    f->thisArg = a[2];
    try {   // AsyncFunctionStart: a throw before the first Await rejects the promise
        FromAsyncBegin(rt, f);
    } catch (const JsThrow&) {
        Value e = rt.exception;
        rt.exception = Value();
        RejectPromise(rt, promise, e);
    }
    return Value::Obj(promise);
}

} // namespace

void InstallIteratorLib(Runtime& rt) {
    Object* ip = rt.iteratorProto;
    NativeFunc* ctor = DefCtor(rt, "Iterator", IteratorCtor, 0, ip);
    // 27.1.4.1 / 27.1.4.14: constructor and @@toStringTag are accessors that ignore writes on the prototype itself
    ip->RemoveRaw(rt.atoms->constructor);
    {
        NativeFunc* get = rt.NewNative([](Runtime&, CallArgs& a) { return a.callee->slots[0]; }, "get constructor", 0, {Value::Obj(ctor)});
        NativeFunc* set = rt.NewNative(WeakSetter, "set constructor", 1, {Value::Obj(ip), Value::Internal(rt.atoms->constructor)});
        Prop* p = ip->AddRaw(rt.atoms->constructor, Value(), kConfigurable | kAccessor);
        p->get = get;
        p->set = set;
    }
    {
        NativeFunc* get = rt.NewNative([](Runtime& rt, CallArgs&) { return Value::Str(rt.Intern("Iterator")); }, "get [Symbol.toStringTag]", 0);
        NativeFunc* set = rt.NewNative(WeakSetter, "set [Symbol.toStringTag]", 1, {Value::Obj(ip), Value::Internal(rt.symToStringTag)});
        Prop* p = ip->AddRaw(rt.symToStringTag, Value(), kConfigurable | kAccessor);
        p->get = get;
        p->set = set;
    }
    // 27.1.2 %IteratorHelperPrototype% and 27.1.3.2.1.1 %WrapForValidIteratorPrototype%
    Object* helperProto = rt.NewObject(ip);
    DefNative(rt, helperProto, "next", HelperNext, 0);
    DefNative(rt, helperProto, "return", HelperReturn, 0);
    helperProto->AddRaw(rt.symToStringTag, Value::Str(rt.Intern("Iterator Helper")), kConfigurable);
    Object* wrapProto = rt.NewObject(ip);
    DefNative(rt, wrapProto, "next", WrapNext, 0);
    DefNative(rt, wrapProto, "return", WrapReturn, 0);
    // the methods that make a helper carry %IteratorHelperPrototype% in slot 0
    auto helperMethod = [&](const char* name, NativeFn fn, int length) {
        ip->AddRaw(rt.Intern(name), Value::Obj(rt.NewNative(fn, name, length, {Value::Obj(helperProto)})), kHidden);
    };
    helperMethod("map", IterMap, 1);
    helperMethod("filter", IterFilter, 1);
    helperMethod("take", IterTake, 1);
    helperMethod("drop", IterDrop, 1);
    helperMethod("flatMap", IterFlatMap, 1);
    DefNative(rt, ip, "reduce", IterReduce, 1);
    DefNative(rt, ip, "toArray", IterToArray, 0);
    DefNative(rt, ip, "forEach", IterForEach, 1);
    DefNative(rt, ip, "some", IterSome, 1);
    DefNative(rt, ip, "every", IterEvery, 1);
    DefNative(rt, ip, "find", IterFind, 1);
    ctor->AddRaw(rt.Intern("from"), Value::Obj(rt.NewNative(IteratorFrom, "from", 1, {Value::Obj(wrapProto)})), kHidden);
    // 23.1.2.2
    DefNative(rt, rt.arrayCtor, "fromAsync", ArrayFromAsync, 1);
}

} // namespace okay::js
