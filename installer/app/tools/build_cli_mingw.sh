#!/bin/sh
# OkayInstaller for Windows with MinGW (x86_64-w64-mingw32-g++-win32, -Wall -Wextra), for checks on this Linux machine:
#   1. okayinstaller_cli.exe: the whole program but the window (main.cpp with OKAY_INSTALLER_NO_WINDOW): the core, the Windows
#      backend, the SDK manager (installer/sdk, stage 5), okay::hw and installer/app, linked statically, so the command line runs under Wine or on Windows;
#   2. -fsyntax-only of the window's files (ui/InstallerUI.cpp, ui/BrandLook.cpp, main.cpp as shipped) against OkayUI's headers,
#      and of stage 4's game installer builder (the editor's window and model, the okay-game-installer tool).
# The shipped OkayInstaller.exe is built by CMake (scripts/build-windows-dist.sh). Usage: tools/build_cli_mingw.sh <output folder>
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/../.." && pwd)
out=${1:?usage: build_cli_mingw.sh <output folder>}
mkdir -p "$out"
cxx=${MINGW_CXX:-x86_64-w64-mingw32-g++-win32}
core="$root/installer/core/src"
win="$root/installer/windows/src"
sdk="$root/installer/sdk/src"
app="$here/src"
inc="-I $root/installer/core/include -I $root/installer/windows/include -I $root/installer/sdk/include -I $root/platform/xbox_uwp -I $here/include -I $root/engine/include -I $root/shared"
$cxx -std=c++17 -O1 -Wall -Wextra -static -mconsole $inc -DOKAY_INSTALLER_NO_WINDOW=1 -DOKAY_INSTALLER_VERSION='"mingw-check"' \
  "$core"/*.cpp \
  "$root/engine/src/Platform/Hardware.cpp" "$root/engine/src/Platform/HardwareModel.cpp" "$root/engine/src/Platform/HardwareGpu.cpp" \
  "$win"/*.cpp "$sdk"/*.cpp "$app"/*.cpp "$here/main.cpp" \
  -o "$out/okayinstaller_cli.exe" \
  -lwinhttp -lrstrtmgr -lwintrust -lole32 -luuid -lshell32 -ladvapi32 -lsetupapi -lcfgmgr32 -ldxgi -lversion -lole32 -loleaut32 -lwbemuuid
echo "built $out/okayinstaller_cli.exe"
ui="-I $here/ui -I $here -I $root/okayui/include -I $root/okayui/probe -I $root/okayui/soft $inc"
for f in "$here/ui/InstallerUI.cpp" "$here/ui/BrandLook.cpp" "$here/main.cpp" "$root/shared/FileDialogUI.cpp" "$here/tools/game_installer_tool.cpp" \
         "$root/editor/InstallerBuilderModel.cpp" "$root/editor/InstallerBuilderPanel.cpp" "$root/editor/InstallerBuilderStub.cpp"; do
  # stage 4: the game installer builder (the editor's File > Game Installer... window, as the editor compiles it, and its tool)
  $cxx -std=c++17 -Wall -Wextra -fsyntax-only -DOKAY_INSTBUILD_IN_EDITOR=1 -I "$root/editor" $ui "$f"
  echo "syntax ok: $f"
done
