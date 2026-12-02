#pragma once
// Loading bars that count real work, shared by the Script Editor (shared/ScriptIdeAppWork.cpp) and the Visual Script editor
// (shared/VisualScriptAppWork.cpp). A WorkProgress is what a bar shows: items really done of the total (files, lines, KB,
// nodes), never a timer. A SlicedJob works through a list of items a few at a time: each Pump runs items until its time budget
// is used up (always at least one), so a long job spreads over frames and the frame it runs in stays responsive; Cancel stops it
// before the next item. Header-only, no engine, no UI. Written for this project.
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>

namespace okay::work {

struct WorkProgress {
    std::string title;          ///< "Indexing scripts", "Opening Big.okay", "Loading graph"
    std::string unit;           ///< "files", "lines", "KB", "nodes"
    std::size_t done = 0, total = 0;
    std::string current;        ///< the item being worked on (a file name), "" when none
    bool cancellable = true;
    bool finished = false, cancelled = false;
    /// 0..1 (0 while the total is not known yet).
    float Fraction() const { return total ? (float)((double)(done > total ? total : done) / (double)total) : 0.0f; }
    /// "12 of 40 files".
    std::string Text() const {
        std::string t = std::to_string(done) + " of " + std::to_string(total);
        if (!unit.empty()) t += " " + unit;
        if (cancelled) t += " (cancelled)";
        return t;
    }
};

class SlicedJob {
public:
    using Item = std::function<void(std::size_t index)>;
    SlicedJob(std::string title, std::string unit, std::size_t total, Item item) : item_(std::move(item)) {
        progress_.title = std::move(title);
        progress_.unit = std::move(unit);
        progress_.total = total;
    }
    /// Work for up to `budgetMs` milliseconds (and at most `maxItems` items; 0 = no cap). False once it finished or was cancelled.
    bool Pump(double budgetMs, std::size_t maxItems = 0) {
        if (!Running()) return false;
        const auto start = std::chrono::steady_clock::now();
        std::size_t ran = 0;
        while (progress_.done < progress_.total) {
            if (progress_.cancelled) return false;
            item_(progress_.done);
            ++progress_.done;
            ++ran;
            if (maxItems && ran >= maxItems) break;
            if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() >= budgetMs) break;
        }
        if (progress_.cancelled) return false;
        if (progress_.done >= progress_.total) {
            progress_.finished = true;
            progress_.current.clear();
            if (onFinished) onFinished();
            return false;
        }
        return true;
    }
    /// Run to the end now (a host that must have the result, tests).
    void Finish() { while (Pump(1e9)) {} }
    void Cancel() { if (!progress_.finished) progress_.cancelled = true; }
    /// The list can grow while it runs (a reader that learns the size as it goes).
    void SetTotal(std::size_t total) { progress_.total = total; }
    void SetCurrent(const std::string& what) { progress_.current = what; }
    bool Running() const { return !progress_.finished && !progress_.cancelled; }
    const WorkProgress& Progress() const { return progress_; }
    /// Called once when the last item is done (not after Cancel).
    std::function<void()> onFinished;

private:
    WorkProgress progress_;
    Item item_;
};

} // namespace okay::work
