#pragma once
#include "Model.h"
#include <functional>

namespace son
{
/** Owns the project and is the only way to change it. Every edit is a named
    command with undo; edits between beginGesture and endGesture form one step. */
class ProjectStore
{
public:
    ProjectStore() : current (makeDefaultProject()) {}

    [[nodiscard]] const Project& get() const noexcept { return current; }

    /** Runs the change. Records nothing if the project ends up identical. */
    void edit (const std::string& name, const std::function<void (Project&)>& change);
    /** Corrects something every remembered state has wrong too, so it is not an undo step of its own. */
    void amend (const std::function<void (Project&)>& change, bool needsSaving);
    void beginGesture (const std::string& name);
    void endGesture();

    bool undo();
    bool redo();
    [[nodiscard]] bool canUndo() const noexcept { return ! undoStack.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return ! redoStack.empty(); }
    [[nodiscard]] std::string undoName() const { return canUndo() ? undoStack.back().name : std::string(); }
    [[nodiscard]] std::string redoName() const { return canRedo() ? redoStack.back().name : std::string(); }

    void replace (Project);                 // new or opened project: clears history

    /** Every remembered state, oldest first. */
    struct Timeline
    {
        std::vector<Project> states;
        std::vector<std::string> names;     // of the edits between them, so one fewer
        std::size_t now = 0;                // the current state; later ones can be redone
    };
    [[nodiscard]] Timeline timeline() const;
    void replace (Timeline);                // an opened session: goes on with its history
    void markSaved() noexcept { savedRevision = revision; }
    [[nodiscard]] bool isDirty() const noexcept { return revision != savedRevision; }

    /** Goes up with every change, undone ones too. */
    [[nodiscard]] std::uint64_t changes() const noexcept { return changeCount; }

    std::function<void()> onChange;

private:
    struct State { std::string name; Project project; std::uint64_t revision; };
    void changed() { ++changeCount; if (onChange) onChange(); }

    Project current;
    std::vector<State> undoStack, redoStack;
    std::uint64_t revision = 0, savedRevision = 0, lastRevision = 0, changeCount = 0;
    bool inGesture = false, gestureRecorded = false;
    std::string gestureName;
    static constexpr std::size_t maxHistory = 500;
};
} // namespace son
