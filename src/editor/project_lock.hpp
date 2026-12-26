#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace marrow::editor::detail {

struct ProjectLockResult;

/**
 * @brief Keeps other writers of a project out while it exists.
 *
 * The lock is on an empty file of its own, `.marrow-backups/<project file name>.lock`,
 * because saving replaces the project file itself. The file stays, so that every process
 * locks the same one; the system drops the lock of a process that dies. Only programs that
 * ask for the lock respect it: the editor does not.
 */
class ProjectLock {
public:
    ProjectLock() = default;
    ProjectLock(ProjectLock&& other) noexcept;
    ProjectLock& operator=(ProjectLock&& other) noexcept;
    ProjectLock(const ProjectLock&) = delete;
    ProjectLock& operator=(const ProjectLock&) = delete;
    ~ProjectLock();

    explicit operator bool() const noexcept { return handle_ != kNoHandle; }

private:
    friend ProjectLockResult lock_project(
        const std::filesystem::path& project_path,
        std::chrono::milliseconds wait);

    /// A file descriptor, or a Windows HANDLE.
    static constexpr std::intptr_t kNoHandle = -1;
    std::intptr_t handle_{kNoHandle};
};

struct ProjectLockResult {
    ProjectLock lock;
    std::filesystem::path path;
    /// Empty when the lock is held, and when somebody else held it for the whole wait.
    std::string error;
};

/// @brief Tries every 50 ms, at least once, until it has the lock or `wait` is over.
ProjectLockResult lock_project(
    const std::filesystem::path& project_path,
    std::chrono::milliseconds wait);

} // namespace marrow::editor::detail
