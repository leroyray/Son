#include "ProjectStore.h"
#include <cassert>

namespace son
{
void ProjectStore::edit (const std::string& name, const std::function<void (Project&)>& change)
{
    auto next = current;
    change (next);
    if (next == current) return;

    if (! inGesture || ! gestureRecorded)
    {
        undoStack.push_back ({ inGesture ? gestureName : name, std::move (current), revision });
        if (undoStack.size() > maxHistory) undoStack.erase (undoStack.begin());
        redoStack.clear();
        gestureRecorded = inGesture;
    }
    current = std::move (next);
    revision = ++lastRevision;
    changed();
}

void ProjectStore::amend (const std::function<void (Project&)>& change, bool needsSaving)
{
    ++changeCount;
    change (current);
    for (auto* stack : { &undoStack, &redoStack }) for (auto& s : *stack) change (s.project);
    if (needsSaving) savedRevision = ~std::uint64_t { 0 };   // no file has it
}

void ProjectStore::beginGesture (const std::string& name)
{
    inGesture = true;
    gestureRecorded = false;
    gestureName = name;
}

void ProjectStore::endGesture()
{
    // A drag that returned to where it began is not worth an undo step.
    if (inGesture && gestureRecorded && undoStack.back().project == current)
    {
        revision = undoStack.back().revision;
        undoStack.pop_back();
        changed();
    }
    inGesture = gestureRecorded = false;
}

bool ProjectStore::undo()
{
    if (inGesture || undoStack.empty()) return false;
    auto state = std::move (undoStack.back());
    undoStack.pop_back();
    redoStack.push_back ({ state.name, std::move (current), revision });
    current = std::move (state.project);
    revision = state.revision;
    changed();
    return true;
}

bool ProjectStore::redo()
{
    if (inGesture || redoStack.empty()) return false;
    auto state = std::move (redoStack.back());
    redoStack.pop_back();
    undoStack.push_back ({ state.name, std::move (current), revision });
    current = std::move (state.project);
    revision = state.revision;
    changed();
    return true;
}

ProjectStore::Timeline ProjectStore::timeline() const
{
    Timeline t;
    for (auto& s : undoStack) { t.states.push_back (s.project); t.names.push_back (s.name); }
    t.now = t.states.size();
    t.states.push_back (current);
    for (auto s = redoStack.rbegin(); s != redoStack.rend(); ++s) { t.states.push_back (s->project); t.names.push_back (s->name); }
    return t;
}

void ProjectStore::replace (Project p)
{
    Timeline t;
    t.states.push_back (std::move (p));
    replace (std::move (t));
}

void ProjectStore::replace (Timeline t)
{
    assert (t.now < t.states.size() && t.names.size() + 1 == t.states.size());
    undoStack.clear();
    redoStack.clear();
    for (std::size_t i = 0; i < t.now; ++i) undoStack.push_back ({ t.names[i], std::move (t.states[i]), ++lastRevision });
    for (std::size_t i = t.states.size() - 1; i > t.now; --i) redoStack.push_back ({ t.names[i - 1], std::move (t.states[i]), ++lastRevision });
    current = std::move (t.states[t.now]);
    revision = savedRevision = ++lastRevision;
    inGesture = gestureRecorded = false;
    changed();
}
} // namespace son
