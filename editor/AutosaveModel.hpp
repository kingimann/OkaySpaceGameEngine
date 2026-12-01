#pragma once
// Autosave and recovery of the editor's open work, with no window (okay_editor_core). The desktop editor and the mobile
// app both run it: once a frame Tick() writes a recovery copy of the unsaved scene and of the host's other documents
// (graphs, scripts) through the engine's RecoveryManager (okay/Core/Recovery.hpp) when the interval has passed; Start()
// finds the copies a crashed run left (DocRecovery.hpp's offers); RestoreFront() / DiscardFront() answer the question.
// It does not draw: the editor's File > Autosave menu and "Restore recovered work?" window read and set it.
// Moved out of editor/main.cpp (g_autosave, g_docAutosaveSec, g_autosaveToFile, g_autosaveStamp and the loop's tick).
#include "DocRecovery.hpp"
#include "EditorState.hpp"
#include "okay/Core/Recovery.hpp"
#include "okay/Scene/SceneSerializer.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace okay::editor::autosave {

/// What the person chose in File > Autosave. Two lines of the editor's settings file keep it (frozen keys "docautosave"
/// and "autosavetofile"); "Enabled" is not saved and starts on.
struct Settings {
    bool enabled = true;
    float intervalSec = 30.0f;        ///< seconds between recovery copies (5..600 from the file; the menu's slider 5..300)
    bool alsoSaveRealFile = false;    ///< also overwrite the real files when a copy is written (off unless chosen)

    /// One `key value` line of the settings file. True when the key is one of these.
    bool Apply(const std::string& key, int v) {
        if (key == "docautosave") { intervalSec = (float)(v < 5 ? 5 : (v > 600 ? 600 : v)); return true; }
        if (key == "autosavetofile") { alsoSaveRealFile = (v != 0); return true; }
        return false;
    }
    std::string Write() const {
        return "docautosave " + std::to_string((int)(intervalSec + 0.5f)) + "\nautosavetofile " + (alsoSaveRealFile ? "1" : "0") + "\n";
    }
};

/// The editor's recovery files: "editor" in `directory`, a copy every 30 s, three rotating files per session.
inline RecoveryManager::Config DefaultConfig(const std::string& directory) {
    RecoveryManager::Config cfg;
    cfg.directory = directory;
    cfg.baseName = "editor";
    cfg.intervalSeconds = 30.0f;
    cfg.slots = 3;
    return cfg;
}

/// What the host adds. All optional.
struct Hooks {
    std::function<void(std::vector<docrec::Buffer>&)> collectDocs;   ///< the host's unsaved graphs and scripts
    std::function<void()> saveRealFiles;   ///< Also save the real file: the host saves its documents and the scene
    std::function<bool()> anyUnsaved;      ///< the host's whole unsaved check (scene, scripts, graphs, other windows)
};

class Model {
public:
    explicit Model(RecoveryManager::Config cfg) : m_rm(std::move(cfg)) {}
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    Hooks hooks;
    RecoveryManager& Recovery() { return m_rm; }
    const RecoveryManager& Recovery() const { return m_rm; }

    /// The scene's recovery buffer: the unsaved scene of `ed`, never while playing or in prefab mode (a prefab being
    /// edited has no recovery copy; its Save is explicit). False when there is none.
    static bool SceneBuffer(const EditorState& ed, docrec::Buffer& out) {
        if (!ed.dirty || ed.isPlaying() || ed.InPrefabMode()) return false;
        out.kind = "scene";
        out.key = ed.path().empty() ? "untitled-scene" : ed.path();
        out.text = SceneSerializer::Serialize(ed.scene());
        return true;
    }

    /// Hand the recovery manager what to write (the host's documents, then the scene of `ed`), start this session and
    /// read the copies crashed sessions left. False when the folder or the session lock could not be made (autosave is
    /// then off; the editor still runs).
    bool Start(EditorState& ed) {
        m_ed = &ed;
        m_rm.SetProvider([this](std::string& payload, std::string& label) {
            std::vector<docrec::Buffer> docs;
            if (hooks.collectDocs) hooks.collectDocs(docs);
            docrec::Buffer scene;
            if (m_ed && SceneBuffer(*m_ed, scene)) docs.push_back(std::move(scene));
            if (docs.empty()) return false;
            payload = docrec::EncodeBundle(docs);
            label = std::to_string(docs.size()) + " unsaved";
            return true;
        });
        m_rm.SetEnabled(true);
        if (!m_rm.StartSession()) return false;
        m_offers = docrec::MakeOffers(m_rm, m_rm.FindRecoverable());
        return true;
    }

    /// Once a frame. `nowSec` is the host's clock (it is what LastAutosave() returns). True when a copy was written; with
    /// Also save the real file, hooks.saveRealFiles runs then.
    bool Tick(float dt, double nowSec, const Settings& s) {
        m_rm.SetInterval(s.intervalSec);
        m_rm.SetEnabled(s.enabled);
        if (!s.enabled || !m_rm.Tick(dt)) return false;
        m_last = nowSec;
        if (s.alsoSaveRealFile && hooks.saveRealFiles) hooks.saveRealFiles();
        return true;
    }
    /// The window lost focus (alt-tab, the phone app going to the background): write a copy now.
    void FocusLost(const Settings& s) {
        if (s.enabled) m_rm.Autosave();
    }
    /// The unsaved check serializes the scene, so it runs every 20th call: when the work went from unsaved to saved, this
    /// session's copies are dropped (they are superseded). A third of a second later is invisible.
    void UnsavedCheck() {
        if ((m_unsavedTick++ % 20) != 0) return;
        const bool unsaved = hooks.anyUnsaved ? hooks.anyUnsaved() : (m_ed && m_ed->dirty);
        if (m_hadUnsaved && !unsaved) m_rm.OnSaved();
        m_hadUnsaved = unsaved;
    }
    /// A clean exit: the person saved or chose not to, so this session's copies go.
    void End(bool clean = true) { m_rm.EndSession(clean); }
    /// The host's clock at the last copy written; 0 when none this session.
    double LastAutosave() const { return m_last; }

    /// The crashed sessions' copies, oldest question first. The host asks about the front one.
    std::vector<docrec::Offer>& Offers() { return m_offers; }
    /// Restore the front offer: the scene into the editor (it stays unsaved), graphs and scripts through `sinks` (its
    /// scene entry is replaced). The offer stays (the question may still show it): after a full restore the host calls
    /// DiscardFront(); after a partial one it keeps the copy, and the outcome says what failed.
    docrec::RestoreOutcome RestoreFront(EditorState& ed, docrec::RestoreSinks sinks) {
        if (m_offers.empty()) return {};
        sinks.scene = [&ed](const docrec::Buffer& b, std::string& err) {
            const std::string keep = (b.key == "untitled-scene") ? std::string() : b.key;
            return ed.LoadRecoveredText(b.text, keep, &err);
        };
        return docrec::ApplyBundle(m_offers.front().docs, sinks);
    }
    /// Delete the front offer's files and answer it. Returns how many files could not be deleted.
    int DiscardFront() {
        if (m_offers.empty()) return 0;
        const int left = docrec::DiscardOffer(m_rm, m_offers.front());
        m_offers.erase(m_offers.begin());
        return left;
    }
    /// Keep for later: answer the front offer and leave its files.
    void KeepFront() {
        if (!m_offers.empty()) m_offers.erase(m_offers.begin());
    }

private:
    RecoveryManager m_rm;
    EditorState* m_ed = nullptr;
    std::vector<docrec::Offer> m_offers;
    double m_last = 0.0;
    int m_unsavedTick = 0;
    bool m_hadUnsaved = true;   // assume unsaved, so a clean session still clears old copies once
};

}  // namespace okay::editor::autosave
