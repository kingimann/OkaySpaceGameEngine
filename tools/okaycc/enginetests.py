#!/usr/bin/env python3
"""Link and run the engine's unit tests (tests/test_*.cpp) built with okay-cc, and compare each with
the same test built with g++. Not part of CI or the suite (tools/okaycc/build.sh); the suite keeps a
few of these as engine parts in tests/test_cppdiff.cpp.

Needs the engine objects okay-cc made in a survey run that kept them:
    SURVEY_KEEP=build/engobj tools/okaycc/survey.sh
    tools/okaycc/enginetests.py --objs tools/okaycc/build/engobj [--tests 'tests/test_math*.cpp'] [--max 40]

For each test: compile it with okay-cc; take the engine objects that define what it needs, and what
those need, until nothing is missing (a closure over the symbol tables, read with nm); link them with
our linker and our C library; build the test and the same engine files with g++ -O0; run both in an
empty folder and compare the exit code and the standard output. Each test gets one line:
    SAME  test files            the two programs agree
    DIFF  test files            they do not (both outputs are kept in --out)
    COMPILE / NEED / BIG / LINK / GCC  test  why it was not run
and the last line counts them. Engine files g++ compiles are kept in --out/gobj and reused.
"""
import argparse
import concurrent.futures
import glob
import json
import os
import re
import resource
import shutil
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
LIBC = ['write', 'exit', 'mem', 'str', 'printf', 'extra', 'alloc', 'eh', 'm', 'stdio', 'time', 'signal', 'net', 'sys']
INC = ['-I', 'engine/include', '-I', 'okayinput/include', '-I', 'okayscript/include']


def limited(cpu, mem):
    def f():
        resource.setrlimit(resource.RLIMIT_CPU, (cpu, cpu))
        if mem:
            resource.setrlimit(resource.RLIMIT_AS, (mem, mem))
    return f


def run(cmd, cpu=120, mem=3 << 30, cwd=ROOT, timeout=None):
    try:
        p = subprocess.run(cmd, cwd=cwd, capture_output=True, preexec_fn=limited(cpu, mem), timeout=timeout)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        return -999, e.stdout or b'', e.stderr or b''


def symbols(obj):
    """(defined strong, defined weak, undefined) global symbol names of an object, from nm."""
    rc, out, _ = run(['nm', obj])
    strong, weak, undef = set(), set(), set()
    for line in out.decode('utf-8', 'replace').splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undef.add(parts[1])
        elif len(parts) == 3:
            kind, name = parts[1], parts[2]
            if kind in 'WVwv':
                weak.add(name)
            elif kind.isupper():
                strong.add(name)
    return strong, weak, undef


def shared_files():
    """The engine files CMake also gives shared/ (as survey.sh reads it)."""
    text = open(os.path.join(ROOT, 'engine', 'CMakeLists.txt')).read()
    out = set()
    pat = r'set_source_files_properties\(([^)]*?)PROPERTIES\s+INCLUDE_DIRECTORIES\s+\$\{CMAKE_CURRENT_SOURCE_DIR\}/\.\./shared\)'
    for m in re.finditer(pat, text, re.S):
        for f in m.group(1).split():
            if f.endswith('.cpp'):
                out.add('engine/' + f)
    return out


def engine_headers(test, sources):
    """How many engine headers the test includes (directly or not) that have an engine/src file of the
    same name: a cheap guess at how much of the engine it needs (g++ -MM only preprocesses)."""
    rc, out, _ = run(['g++', '-std=c++17', '-MM'] + INC + [test], cpu=60, mem=0)
    if rc != 0:
        return 1 << 30
    n = 0
    for dep in out.decode('utf-8', 'replace').replace('\\\n', ' ').split()[1:]:
        if dep.startswith('engine/include/okay/') and dep.endswith('.hpp'):
            if 'engine/src/' + dep[len('engine/include/okay/'):-4] + '.cpp' in sources:
                n += 1
        elif dep.startswith('okayinput/include/okay/Input/') and dep.endswith('.hpp'):
            # The input library's headers, as when they were engine headers (before #1494).
            if 'okayinput/src/' + dep[len('okayinput/include/okay/Input/'):-4] + '.cpp' in sources:
                n += 1
    return n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--objs', required=True, help='engine objects kept by survey.sh (SURVEY_KEEP)')
    ap.add_argument('--tests', default='tests/test_*.cpp', help='glob of test sources, from the repository root')
    ap.add_argument('--list', help='a file with one test source per line (instead of --tests)')
    ap.add_argument('--max', type=int, default=40, help='most engine files a test may need')
    ap.add_argument('--small', type=int, default=12,
                    help='only tests whose includes (g++ -MM) name at most this many engine headers that have a '
                         'source file of the same name: the pure-logic tests (0: every test)')
    ap.add_argument('--out', default=os.path.join(HERE, 'build', 'enginetests'))
    ap.add_argument('--okaycc', default=os.path.join(HERE, 'build', 'okay-cc'))
    ap.add_argument('--okayld', default=os.path.join(HERE, 'build', 'okay-ld'))
    ap.add_argument('--okayinc', default=os.path.join(HERE, 'include'))
    ap.add_argument('--okaylib', default=os.path.join(HERE, 'lib'), help="our C library's sources")
    ap.add_argument('--cpu', type=int, default=60, help='CPU seconds for one okay-cc compile')
    ap.add_argument('--jobs', type=int, default=1, help='tests at a time (each runs its compilers one at a time)')
    ap.add_argument('--keep', action='store_true', help='keep the programs and outputs of every test')
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(os.path.join(out, 'gobj'), exist_ok=True)
    objs = os.path.abspath(a.objs)

    # Our C library, compiled by this okay-cc.
    libdir = os.path.join(out, 'libc')
    os.makedirs(libdir, exist_ok=True)
    libc = []
    for f in LIBC:
        o = os.path.join(libdir, f + '.o')
        rc, _, err = run([a.okaycc, '--obj', o, '-I', a.okayinc, os.path.join(a.okaylib, f + '.c')])
        if rc != 0:
            sys.exit('cannot compile lib/%s.c: %s' % (f, err.decode()[:400]))
        libc.append(o)
    libdef = set()
    for o in libc:
        s, w, _ = symbols(o)
        libdef |= s | w

    # Engine objects: which source each is, and the symbols each defines.
    src_of = {}
    # okayinput/src too: the input library moved out of engine/ (#1494) and okay_engine links it.
    for path in sorted(glob.glob(os.path.join(ROOT, 'engine', 'src', '**', '*.cpp'), recursive=True) +
                       glob.glob(os.path.join(ROOT, 'okayinput', 'src', '**', '*.cpp'), recursive=True)):
        rel = os.path.relpath(path, ROOT)
        src_of[rel.replace('/', '_') + '.o'] = rel
    index_path = os.path.join(out, 'index.json')
    stamp = sorted((n, os.path.getmtime(os.path.join(objs, n))) for n in os.listdir(objs) if n.endswith('.o'))
    index = None
    if os.path.exists(index_path):
        old = json.load(open(index_path))
        if old.get('stamp') == stamp:
            index = old
    if index is None:
        strong_of, weak_of, undef_of, def_of = {}, {}, {}, {}
        for name, _ in stamp:
            s, w, u = symbols(os.path.join(objs, name))
            undef_of[name] = sorted(u)
            def_of[name] = sorted(s | w)
            for x in s:
                strong_of.setdefault(x, name)
            for x in w:
                weak_of.setdefault(x, name)
        index = {'stamp': stamp, 'strong': strong_of, 'weak': weak_of, 'undef': undef_of, 'def': def_of}
        json.dump(index, open(index_path, 'w'))
    strong_of, weak_of = index['strong'], index['weak']
    undef_of = {k: set(v) for k, v in index['undef'].items()}
    def_of = {k: set(v) for k, v in index['def'].items()}
    shared = shared_files()

    if a.list:
        tests = [l.strip() for l in open(a.list) if l.strip() and not l.startswith('#')]
    else:
        tests = sorted(os.path.relpath(p, ROOT) for p in glob.glob(os.path.join(ROOT, a.tests)))
    if a.small > 0 and not a.list:
        tests = [t for t in tests if engine_headers(t, set(src_of.values())) <= a.small]
    counts = {}

    printing = threading.Lock()

    def report(kind, test, note=''):
        with printing:
            counts[kind] = counts.get(kind, 0) + 1
            print('%-7s %s %s' % (kind, test, note), flush=True)

    locks = {}
    biglock = threading.Lock()

    def glock(path):
        with biglock:
            return locks.setdefault(path, threading.Lock())

    def one(test):
        name = os.path.splitext(os.path.basename(test))[0]
        work = tempfile.mkdtemp(prefix='okayet_', dir=out)
        try:
            tobj = os.path.join(work, 't.o')
            # The definitions CMake gives the tests (tests/CMakeLists.txt): the repository's folder for
            # the tests that read its files, and the tests' own folder, which every test gets.
            define = ['-D', 'OKAY_SOURCE_DIR="%s"' % ROOT, '-D', 'OKAY_TESTS_DIR="%s"' % os.path.join(ROOT, 'tests')]
            wrap = os.path.join(ROOT, test)
            rc, _, err = run([a.okaycc, '--obj', tobj] + define + INC + ['-I', a.okayinc, wrap], cpu=a.cpu)
            if rc != 0:
                first = err.decode('utf-8', 'replace').strip().splitlines()[:1]
                report('COMPILE', test, first[0] if first else 'exit %d (time or memory)' % rc)
                return
            have_s, have_w, need = symbols(tobj)
            have = have_s | have_w | libdef
            chosen = []
            missing = set()
            todo = sorted(need - have)
            while todo:
                sym = todo.pop()
                if sym in have or sym in missing:
                    continue
                owner = strong_of.get(sym) or weak_of.get(sym)
                if not owner:
                    missing.add(sym)
                    continue
                chosen.append(owner)
                have |= def_of[owner]
                todo.extend(sorted(undef_of[owner] - have))
                if len(chosen) > a.max:
                    break
            if len(chosen) > a.max:
                report('BIG', test, 'more than %d engine files' % a.max)
                return
            if missing:
                report('NEED', test, '%d symbols no engine object defines, e.g. %s' % (len(missing), sorted(missing)[0]))
                return
            sources = [src_of[o] for o in chosen]
            ours = os.path.join(work, 'ours')
            rc, _, err = run([a.okayld, '-o', ours, tobj] + [os.path.join(objs, o) for o in chosen] + libc)
            if rc != 0:
                report('LINK', test, err.decode('utf-8', 'replace').strip()[:200])
                return
            os.chmod(ours, 0o755)
            # g++: the same files, each engine one compiled once and kept.
            gobjs = []
            gfail = ''
            for src in sources:
                go = os.path.join(out, 'gobj', src.replace('/', '_') + '.o')
                if not os.path.exists(go) or os.path.getmtime(go) < os.path.getmtime(os.path.join(ROOT, src)):
                    extra = ['-I', 'shared'] if src in shared else []
                    with glock(go):
                        rc, _, err = run(['g++', '-std=c++17', '-O0', '-w', '-c', '-o', go] + INC + extra + [src], cpu=600, mem=0)
                    if rc != 0:
                        gfail = src + ': ' + err.decode('utf-8', 'replace')[:200]
                        break
                gobjs.append(go)
            if gfail:
                report('GCC', test, gfail)
                return
            gccb = os.path.join(work, 'gccb')
            rc, _, err = run(['g++', '-std=c++17', '-O0', '-w', '-o', gccb] + define + INC + [wrap] + gobjs + ['-lm', '-lpthread'],
                             cpu=600, mem=0)
            if rc != 0:
                report('GCC', test, err.decode('utf-8', 'replace').strip().splitlines()[-1][:200] if err else 'link')
                return
            results = []
            for prog in (ours, gccb):
                cwd = tempfile.mkdtemp(prefix='run_', dir=work)
                rc, so, se = run([prog], cpu=120, mem=0, cwd=cwd, timeout=300)
                results.append((rc, so, se))
            same = results[0][0] == results[1][0] and results[0][1] == results[1][1]
            note = '%d engine files, exit %d' % (len(sources), results[0][0])
            if not same:
                note = '%d engine files, okay-cc exit %d, g++ exit %d' % (len(sources), results[0][0], results[1][0])
                keepdir = os.path.join(out, 'diff_' + name)
                os.makedirs(keepdir, exist_ok=True)
                for who, r in (('ours', results[0]), ('gcc', results[1])):
                    open(os.path.join(keepdir, who + '.out'), 'wb').write(r[1])
                    open(os.path.join(keepdir, who + '.err'), 'wb').write(r[2])
                open(os.path.join(keepdir, 'files.txt'), 'w').write('\n'.join([test] + sources) + '\n')
            report('SAME' if same else 'DIFF', test, note + (' (%s)' % ' '.join(sources) if sources else ''))
        finally:
            if not a.keep:
                shutil.rmtree(work, ignore_errors=True)

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, a.jobs)) as ex:
        list(ex.map(one, tests))
    print('total %d: %s' % (len(tests), ', '.join('%s %d' % kv for kv in sorted(counts.items()))))


if __name__ == '__main__':
    main()
