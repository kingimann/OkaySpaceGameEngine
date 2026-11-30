#pragma once
// File > Game Installer...: the installer builder window (OkayInstaller stage 4; docs/engine/okayinstaller_app.md section 10).
// Its own file, kept out of the Build Settings window (another lane's): main.cpp has one menu item that calls Open() and one
// call to DrawWindow() per frame. The settings and the build are InstallerBuilderModel.hpp's; the live preview of the
// installer's Welcome page is drawn by the installer program's own code (installer/app/ui/BrandLook.cpp), so it is what the
// person installing will see. Drawn with OkayUI's calls only (no editor state), so a headless test can draw it.
#include <string>

#include "BrandLook.hpp"
#include "InstallerBuilderHook.hpp"   // Open, IsOpen, DrawWindow, PanelFacts
#include "InstallerBuilderModel.hpp"

namespace oked::instbuild {

/// The window's contents in the current OkayUI window (tests draw this inside their own).
void DrawContents(const PanelFacts& facts, float w, float h);

/// How the preview's pictures become textures (the editor's renderer; null = colours and texts only).
void SetTextureMaker(okayinstall::app::MakeTextureFn make);
/// For tests: the model, the last preview's picture rectangles, and whether a build is running.
Model& PanelModel();
const okayinstall::app::BrandRects& LastPreviewRects();
const okayinstall::app::BrandLook& LastPreviewLook();
bool BuildRunning();
/// For tests: start a build now (the "Build installer" button) and wait for it.
bool BuildNowForTests(const PanelFacts& facts, std::string& err);

}  // namespace oked::instbuild
