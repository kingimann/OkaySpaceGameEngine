#pragma once
// What's New history (NewsHistory.cpp): every release's notes this launcher has seen. Moved out of launcher/main.cpp
// unchanged (docs/engine/modularization_plan.md, Part C section 8, batch L4).
#include "LauncherShared.hpp"
#include "NewsFile.hpp"   // NewsRelease and the news.cfg reader/writer (pure, tested)
#include <string>
#include <vector>

namespace okl {

extern std::vector<NewsRelease> g_newsHistory;   // newest first, up to 12 (news.cfg)
extern std::string g_newsSeen;                   // newest version whose notes were opened (prefs)
void LoadNewsHistory();
bool IsNewsReleaseNew(const std::string& ver);       // the release has not been opened yet (the "New" badge); news.cfg keeps the marks
void MarkNewsReleasesSeen(const std::vector<std::string>& versions);   // the person opened these; saved when something changed
void SyncNewsHistory();                          // record the latest fetched notes; cheap when nothing changed
} // namespace okl
