// File: modules/sequencer/include/prgt/sequencer/command_history.hpp
// Purpose: Reversible Command Pattern stack for unlimited Undo/Redo across all DAW edits
#pragma once

#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace prgt::sequencer {

class ICommand {
public:
    virtual ~ICommand() = default;
    virtual void execute() = 0;
    virtual void undo() = 0;
    [[nodiscard]] virtual std::string description() const = 0;
};

class CommandHistory {
public:
    explicit CommandHistory(std::size_t maxDepth = std::numeric_limits<std::size_t>::max())
        : maxDepth_(maxDepth) {}

    void executeAndPush(std::unique_ptr<ICommand> cmd) {
        if (!cmd) return;
        cmd->execute();
        undoStack_.push_back(std::move(cmd));
        redoStack_.clear();
        if (undoStack_.size() > maxDepth_) {
            undoStack_.erase(undoStack_.begin());
        }
    }

    bool undo() {
        if (undoStack_.empty()) return false;
        auto cmd = std::move(undoStack_.back());
        undoStack_.pop_back();
        cmd->undo();
        redoStack_.push_back(std::move(cmd));
        return true;
    }

    bool redo() {
        if (redoStack_.empty()) return false;
        auto cmd = std::move(redoStack_.back());
        redoStack_.pop_back();
        cmd->execute();
        undoStack_.push_back(std::move(cmd));
        return true;
    }

    void clear() {
        undoStack_.clear();
        redoStack_.clear();
    }

    [[nodiscard]] bool canUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack_.empty(); }

    [[nodiscard]] std::string nextUndoLabel() const {
        return undoStack_.empty() ? "" : undoStack_.back()->description();
    }
    [[nodiscard]] std::string nextRedoLabel() const {
        return redoStack_.empty() ? "" : redoStack_.back()->description();
    }

private:
    std::size_t maxDepth_;
    std::vector<std::unique_ptr<ICommand>> undoStack_;
    std::vector<std::unique_ptr<ICommand>> redoStack_;
};

} // namespace prgt::sequencer
