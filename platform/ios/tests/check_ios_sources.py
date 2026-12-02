#!/usr/bin/env python3
"""Checks on the iOS port's sources that run on Linux (ctest: ios_sources). Nothing here compiles Objective-C++.

1. Every header of the port that includes no Apple header compiles on its own with `<c++> -fsyntax-only -std=c++17`.
2. The Objective-C++ files (.mm, and the private .h they share) include only:
     - Apple system frameworks (<UIKit/UIKit.h>, <Metal/Metal.h>, ...: the allowlist below),
     - the C and C++ standard library,
     - our own headers (quoted, and the file exists in the repository, outside any third_party folder).
   So no third-party library (SDL, MoltenVK, bgfx, ...) and no copied Apple header can slip in.
3. No Apple file is committed: no header carrying Apple's copyright line, no .xcodeproj / .xcframework / .framework.
4. The .mm files are built only by platform/ios/CMakeLists.txt (inside its iOS-toolchain branch), never by another CMake file.

Usage: check_ios_sources.py <repo root> [<c++ compiler>]
"""
import os
import re
import subprocess
import sys
import tempfile

APPLE_FRAMEWORKS = {
    "UIKit", "Foundation", "QuartzCore", "Metal", "MetalKit", "GameController", "AudioToolbox", "AVFoundation", "CoreAudio",
    "CoreHaptics", "CoreBluetooth", "UserNotifications", "CoreLocation", "Photos", "PhotosUI", "CoreMotion", "Network", "CoreGraphics", "CoreFoundation",
    "Security", "os",
}
STD_HEADERS = set("""
algorithm array atomic cassert cctype cerrno cfloat chrono climits cmath cstddef cstdint cstdio cstdlib cstring ctime
deque exception filesystem fstream functional initializer_list iomanip ios iosfwd iostream istream iterator limits list
map memory mutex new numeric optional ostream queue random ratio set sstream stack stdexcept string string_view
system_error tuple type_traits typeinfo unordered_map unordered_set utility variant vector
dispatch/dispatch.h stdint.h stddef.h string.h math.h sys/utsname.h
""".split())

INCLUDE_RE = re.compile(r'^\s*#\s*(?:include|import)\s*([<"])([^>"]+)[>"]', re.M)


def port_files(root):
    ios = os.path.join(root, "platform", "ios")
    out = []
    for d, _, files in os.walk(ios):
        for f in files:
            out.append(os.path.join(d, f))
    out.append(os.path.join(root, "engine", "src", "Render", "RHI", "MetalDevice.mm"))
    out.append(os.path.join(root, "engine", "src", "Render", "RHI", "MetalTables.hpp"))
    out.append(os.path.join(root, "engine", "include", "okay", "Render", "RHI", "MetalDevice.hpp"))
    return sorted(p for p in out if os.path.isfile(p))


def includes(text):
    return [(m.group(1), m.group(2)) for m in INCLUDE_RE.finditer(text)]


def is_apple(name):
    return "/" in name and name.split("/")[0] in APPLE_FRAMEWORKS and name not in STD_HEADERS


def resolve_quoted(root, src, name):
    dirs = [os.path.dirname(src), os.path.join(root, "engine", "include"), os.path.join(root, "platform", "ios"),
            os.path.join(root, "platform", "ios", "app"), os.path.join(root, "engine", "src", "Render", "RHI")]
    for d in dirs:
        p = os.path.normpath(os.path.join(d, name))
        if os.path.isfile(p):
            return p
    return None


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = os.path.abspath(sys.argv[1])
    cxx = sys.argv[2] if len(sys.argv) > 2 else "c++"
    files = port_files(root)
    problems = []
    compiled = 0
    checked_mm = 0
    for f in files:
        rel = os.path.relpath(f, root)
        if f.endswith((".png", ".jpg", ".jpeg", ".gif", ".pdf")):
            problems.append(f"{rel}: a picture in the port (rule 4b)")
            continue
        if f.endswith((".py", ".txt")) and not f.endswith("CMakeLists.txt"):
            continue
        try:
            text = open(f, encoding="utf-8").read()
        except UnicodeDecodeError:
            problems.append(f"{rel}: not UTF-8 text")
            continue
        if re.search(r"Copyright \(c\) [0-9-]+ Apple Inc", text) or "Apple Inc. All rights reserved" in text:
            problems.append(f"{rel}: carries Apple's copyright line (an Apple file must never be committed)")
        inc = includes(text)
        objc = f.endswith((".mm", ".h"))
        has_apple = any(is_apple(n) for k, n in inc if k == "<")
        if objc:
            checked_mm += 1
            for kind, name in inc:
                if kind == "<":
                    if not (is_apple(name) or name in STD_HEADERS):
                        problems.append(f"{rel}: includes <{name}>: not an Apple system framework or the standard library")
                else:
                    p = resolve_quoted(root, f, name)
                    guarded = f'#if __has_include("{name}")' in text   # a header from an open PR, used only once it is there
                    if not p and guarded:
                        continue
                    if not p:
                        problems.append(f'{rel}: includes "{name}", which is not a file of this repository')
                    elif "third_party" in p.split(os.sep):
                        problems.append(f'{rel}: includes "{name}" from a third_party folder')
        elif f.endswith(".hpp"):
            if has_apple:
                problems.append(f"{rel}: a .hpp includes an Apple header (Apple headers belong only in .mm / the private .h)")
                continue
            with tempfile.NamedTemporaryFile("w", suffix=".cpp", delete=False) as t:
                t.write(f'#include "{f}"\nint okay_ios_syntax_check_main_unused;\n')
                tmp = t.name
            try:
                cmd = [cxx, "-std=c++17", "-fsyntax-only", "-Wall", "-Wextra", "-Werror=return-type",
                       "-I", os.path.join(root, "engine", "include"), "-I", os.path.join(root, "platform", "ios"),
                       "-I", os.path.join(root, "platform", "ios", "app"), tmp]
                r = subprocess.run(cmd, capture_output=True, text=True)
                compiled += 1
                if r.returncode != 0:
                    problems.append(f"{rel}: does not compile on its own:\n{r.stderr[:2000]}")
            finally:
                os.unlink(tmp)
        for bad in (".xcodeproj", ".xcworkspace", ".xcframework", ".framework"):
            if bad + os.sep in f or f.endswith(bad):
                problems.append(f"{rel}: an Xcode or Apple bundle file (the .app is made at build time by okay-ipa; never commit one)")

    # 4. .mm files only in platform/ios/CMakeLists.txt, inside the iOS branch.
    for d, dirs, fs in os.walk(root):
        dirs[:] = [x for x in dirs if not x.startswith(".") and not x.startswith("build")]
        for f in fs:
            if f != "CMakeLists.txt" and not f.endswith(".cmake"):
                continue
            p = os.path.join(d, f)
            try:
                text = open(p, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            text = "\n".join(l.split("#", 1)[0] for l in text.splitlines())   # CMake comments do not count
            if ".mm" not in text:
                continue
            rel = os.path.relpath(p, root)
            if rel != os.path.join("platform", "ios", "CMakeLists.txt"):
                if re.search(r"\b\w+\.mm\b", text):
                    problems.append(f"{rel}: names an Objective-C++ (.mm) file; only platform/ios/CMakeLists.txt may")
            else:
                branch = text.find('CMAKE_SYSTEM_NAME STREQUAL "iOS"')
                first_mm = re.search(r"\b\w+\.mm\b", text)
                if branch < 0 or (first_mm and first_mm.start() < branch):
                    problems.append(f"{rel}: a .mm file is listed outside the iOS-toolchain branch")

    for p in problems:
        print("FAIL:", p)
    print(f"ios_sources: {compiled} Apple-free headers compiled with -fsyntax-only, {checked_mm} Objective-C++ files' includes "
          f"checked, {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
