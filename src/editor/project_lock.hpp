#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace marrow::editor::detail {

struct FileLockResult;

enum class LockMode {
    Shared,
    Exclusive,
};

/// @brief A lock on a file, held while this exists. The system drops it when the process dies.
class FileLock {
public:
    FileLock() = default;
    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock();

    explicit operator bool() const noexcept { return handle_ != kNoHandle; }

    /// @brief Whether `path` still names the locked file. When it was deleted or replaced, this
    /// lock keeps nobody out any more: others lock the file that is there now.
    bool is_at(const std::filesystem::path& path) const;

private:
    friend FileLockResult try_lock_file(
        const std::filesystem::path& path,
        LockMode mode,
        bool create);

    /// A file descriptor, or a Windows HANDLE.
    static constexpr std::intptr_t kNoHandle = -1;
    std::intptr_t handle_{kNoHandle};
};

enum class LockOutcome {
    Held,
    Busy,
    /// There is no such file, and it was not to be created.
    Absent,
    Failed,
};

struct FileLockResult {
    LockOutcome outcome{LockOutcome::Failed};
    FileLock lock;
    /// Only when it failed.
    std::string error;
};

/// @brief Tries once, without waiting. Locks regular files only, not what a link names.
FileLockResult try_lock_file(const std::filesystem::path& path, LockMode mode, bool create);

struct ProjectLockResult {
    FileLock lock;
    std::filesystem::path path;
    /// Empty when the lock is held, and when somebody else held it for the whole wait.
    std::string error;
};

/**
 * @brief Keeps other writers of a project out while the lock is held.
 *
 * The lock is on an empty file of its own, `.marrow-backups/<project file name>.lock`,
 * because saving replaces the project file itself. The file stays, so that every process
 * locks the same one. Only programs that ask for the lock respect it: the editor does not.
 * Whoever deletes the file under a writer lets a second one in. No edit is lost by that: a
 * save, like a commit to the editor, compares what it is about to replace.
 *
 * Tries every 50 ms, at least once, until it has the lock or `wait` is over.
 */
ProjectLockResult lock_project(
    const std::filesystem::path& project_path,
    std::chrono::milliseconds wait);

} // namespace marrow::editor::detail
