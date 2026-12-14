#pragma once
// Admin > Publishing: the Publishing Manager's page (owner request 2026-12-06; CLAUDE.md rule 24f). Products and their
// storefronts, Steam uploads through SteamCMD, build history, going live and rolling back, the store page draft, the guided
// steps to release, the Steam features, the connection (password, publisher key, SteamCMD, diagnostics) and the local
// activity log. The logic is the Publishing Manager core (launcher/Publishing/Publishing.hpp); this file only draws it and
// runs the network and file work on worker threads. docs/release/publishing_manager.md.
#include "LauncherShared.hpp"

namespace okl {
/// Admin > Publishing (admins only; the server's publishing_can decides what each control may do).
void DrawPublishingAdmin(okay::account::AccountService& account);
} // namespace okl
