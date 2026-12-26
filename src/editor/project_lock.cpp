#include "project_lock.hpp"

#include <algorithm>
#include <cerrno>
#include <system_error>
#include <thread>
#include <utility>

#include "project_backup.hpp"

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace marrow::editor::detail {

namespace {

enum class Attempt {
    Locked,
    Busy,
    Failed,
};

#if defined(_WIN32)
std::intptr_t open_lock_file(const std::filesystem::path& path) {
    return reinterpret_cast<std::intptr_t>(CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
}

void close_lock_file(std::intptr_t handle) {
    CloseHandle(reinterpret_cast<HANDLE>(handle));
}

Attempt try_lock(std::intptr_t handle) {
    OVERLAPPED range{};
    if (LockFileEx(
            reinterpret_cast<HANDLE>(handle),
            LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
            0,
            1,
            0,
            &range) != 0) {
        return Attempt::Locked;
    }
    return GetLastError() == ERROR_LOCK_VIOLATION ? Attempt::Busy : Attempt::Failed;
}

std::string last_error() {
    return std::error_code(static_cast<int>(GetLastError()), std::system_category()).message();
}
#else
std::intptr_t open_lock_file(const std::filesystem::path& path) {
    return ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
}

void close_lock_file(std::intptr_t handle) {
    ::close(static_cast<int>(handle));
}

Attempt try_lock(std::intptr_t handle) {
    if (::flock(static_cast<int>(handle), LOCK_EX | LOCK_NB) == 0) {
        return Attempt::Locked;
    }
    return errno == EWOULDBLOCK || errno == EINTR ? Attempt::Busy : Attempt::Failed;
}

std::string last_error() {
    return std::error_code(errno, std::generic_category()).message();
}
#endif

} // namespace

ProjectLock::ProjectLock(ProjectLock&& other) noexcept
    : handle_(std::exchange(other.handle_, kNoHandle)) {}

ProjectLock& ProjectLock::operator=(ProjectLock&& other) noexcept {
    std::swap(handle_, other.handle_);
    return *this;
}

ProjectLock::~ProjectLock() {
    if (handle_ != kNoHandle) {
        close_lock_file(handle_);
    }
}

ProjectLockResult lock_project(
    const std::filesystem::path& project_path,
    std::chrono::milliseconds wait) {
    const auto deadline = std::chrono::steady_clock::now() + wait;
    ProjectLockResult result;
    std::filesystem::path directory;
    result.error = create_backup_directory(project_path, &directory);
    if (!result.error.empty()) {
        return result;
    }
    result.path = directory / (project_path.filename().string() + ".lock");
    ProjectLock file;
    file.handle_ = open_lock_file(result.path);
    if (!file) {
        result.error = "failed to open " + result.path.string() + ": " + last_error();
        return result;
    }
    for (;;) {
        const Attempt attempt = try_lock(file.handle_);
        if (attempt == Attempt::Locked) {
            result.lock = std::move(file);
            return result;
        }
        if (attempt == Attempt::Failed) {
            result.error = "failed to lock " + result.path.string() + ": " + last_error();
            return result;
        }
        const std::chrono::steady_clock::duration left =
            deadline - std::chrono::steady_clock::now();
        if (left <= left.zero()) {
            return result;
        }
        std::this_thread::sleep_for(
            std::min<std::chrono::steady_clock::duration>(left, std::chrono::milliseconds(50)));
    }
}

} // namespace marrow::editor::detail
