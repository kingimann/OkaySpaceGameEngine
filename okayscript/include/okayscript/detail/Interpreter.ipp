#pragma once
// The embedding API (BasicInterpreter): natives, globals, running source, calling functions. Written for this project.
// Include this file once in the program that instantiates the core for its own value type (detail/Eval.ipp too).
#include "okayscript/Interpreter.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/BytecodeFile.hpp"
#include "okayscript/detail/Eval.ipp"
#include <algorithm>
#include <iostream>

namespace okayscript {


template <class V> BasicInterpreter<V>::BasicInterpreter() {
    m_rt.out = &std::cout;
    m_rt.in = &std::cin;
    m_rt.scriptFunctionsFirst = true;   // a program's own functions are not hidden by the library's
    detail::InstallSyntaxBuiltins<V>(m_rt.builtins);   // what the parser's lowerings call (Support.hpp)
}

template <class V> void BasicInterpreter<V>::Define(const std::string& name, BasicNativeFn<V> fn, Arity arity) {
    m_rt.natives[name] = BasicNative<V>{std::move(fn), arity};
}
template <class V> bool BasicInterpreter<V>::HasNative(const std::string& name) const { return m_rt.natives.count(name) != 0; }
template <class V> std::vector<std::string> BasicInterpreter<V>::NativeNames() const {
    std::vector<std::string> names;
    for (auto& kv : m_rt.natives) if (kv.first.rfind("__", 0) != 0) names.push_back(kv.first);
    std::sort(names.begin(), names.end());
    return names;
}

template <class V> void BasicInterpreter<V>::SetGlobal(const std::string& name, const V& v) { m_rt.Global().vars[name] = v; }
template <class V> V BasicInterpreter<V>::GetGlobal(const std::string& name) const {
    auto& g = m_rt.scopes.front().vars;
    auto it = g.find(name);
    return it == g.end() ? V{} : it->second;
}
template <class V> bool BasicInterpreter<V>::HasGlobal(const std::string& name) const {
    return m_rt.scopes.front().vars.count(name) != 0;
}

template <class V> const Program& BasicInterpreter<V>::Parse(const std::string& source) {
    auto prog = std::make_unique<Program>();
    {   // read under the typed number model when this run has it: its scope rules are checked while reading (note 144)
        detail::TypedNumbersScope typed(detail::TypedNumbersOn() || m_rt.limits.nativeNumbers);
        LoadProgram(source, *prog);   // source or a bytecode file; SyntaxError on failure: nothing is added
    }
    m_rt.AddProgram(*prog, source);
    m_programs.push_back(std::move(prog));
    return *m_programs.back();
}

template <class V> void BasicInterpreter<V>::Load(const std::string& source, const std::string& file) {
    if (!file.empty()) m_rt.currentFile = file;
    Parse(source);
}

template <class V> void BasicInterpreter<V>::Run(const std::string& source, const std::string& file) {
    if (!file.empty()) m_rt.currentFile = file;
    const Program& prog = Parse(source);
    LimitScope limits(m_rt.limits);
    try {
        // `return` (or a stray break) at the top level ends the program; `return n` gives its exit code (design note 191)
        m_topReturned = m_rt.RunBody(prog.top, prog.topCode) == Flow::Return;
        if (m_topReturned) m_topValue = m_rt.retVal;
        m_rt.RunTasks(false);                   // the tasks it started, as far as they can go now (design note 73)
        m_rt.RunDestructors();                  // objects the top-level code let go of
    } catch (RuntimeError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw;
    } catch (ScriptError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw RuntimeError(e);
    }
}

template <class V> bool BasicInterpreter<V>::TopReturned(int& code) const {
    if (!m_topReturned) return false;
    const std::int64_t* i = detail::IntOf(m_topValue);
    const std::int64_t n = i ? *i : m_topValue.IsNumber() ? (std::int64_t)m_topValue.AsFloat() : 0;
    code = (int)(n & 255);
    return true;
}

template <class V> void BasicInterpreter<V>::RunTasks(bool waitForDelays) {
    LimitScope limits(m_rt.limits);
    try {
        m_rt.RunTasks(waitForDelays);
    } catch (RuntimeError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw;
    } catch (ScriptError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw RuntimeError(e);
    }
}

template <class V> bool BasicInterpreter<V>::HasFunction(const std::string& name) const { return m_rt.functions.count(name) != 0; }
template <class V> std::vector<std::string> BasicInterpreter<V>::FunctionParams(const std::string& name) const {
    auto it = m_rt.functions.find(name);
    return it == m_rt.functions.end() ? std::vector<std::string>{} : it->second->params;
}

template <class V> V BasicInterpreter<V>::Call(const std::string& name, std::vector<V> args) {
    LimitScope limits(m_rt.limits);
    try {
        return m_rt.Call(name, args);
    } catch (RuntimeError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw;
    } catch (ScriptError& e) {
        m_rt.Stamp(e);
        m_rt.scopes.resize(1);
        m_rt.BumpVars();
        throw RuntimeError(e);
    }
}

template <class V> void BasicInterpreter<V>::SetModuleLoader(ModuleLoader load) {
    if (!m_rt.modules) {
        m_rt.modules = std::make_shared<ModuleSystem<V>>();
        m_rt.modules->byId.push_back(&m_rt);
    }
    m_rt.modules->load = std::move(load);
}

template <class V> void BasicInterpreter<V>::SetOutput(std::ostream* out) { m_rt.out = out ? out : &std::cout; }
template <class V> void BasicInterpreter<V>::SetInput(std::istream* in) { m_rt.in = in ? in : &std::cin; }
template <class V> std::ostream& BasicInterpreter<V>::Output() const { return *m_rt.out; }
template <class V> std::istream& BasicInterpreter<V>::Input() const { return *m_rt.in; }

} // namespace okayscript
