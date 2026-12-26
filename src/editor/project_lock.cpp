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
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace marrow::editor::detail {

namespace {

#if defined(_WIN32)
std::intptr_t open_lock_file(const std::filesystem::path& path, bool create) {
    return reinterpret_cast<std::intptr_t>(CreateFileW(
        path.c_str(),
        create ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        create ? OPEN_ALWAYS : OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
}

void close_lock_file(std::intptr_t handle) {
    CloseHandle(reinterpret_cast<HANDLE>(handle));
}

bool lock_open_file(std::intptr_t handle, LockMode mode) {
    OVERLAPPED range{};
    const DWORD exclusive = mode == LockMode::Exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0;
    return LockFileEx(
               reinterpret_cast<HANDLE>(handle),
               exclusive | LOCKFILE_FAIL_IMMEDIATELY,
               0,
               1,
               0,
               &range) != 0;
}

std::error_code last_error() {
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
}

bool means_busy(const std::error_code& error) {
    return error.value() == ERROR_LOCK_VIOLATION;
}

bool names_open_file(const std::filesystem::path& path, std::intptr_t handle) {
    const std::intptr_t named = open_lock_file(path, false);
    if (reinterpret_cast<HANDLE>(named) == INVALID_HANDLE_VALUE) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION left{};
    BY_HANDLE_FILE_INFORMATION right{};
    const bool same =
        GetFileInformationByHandle(reinterpret_cast<HANDLE>(handle), &left) != 0 &&
        GetFileInformationByHandle(reinterpret_cast<HANDLE>(named), &right) != 0 &&
        left.dwVolumeSerialNumber == right.dwVolumeSerialNumber &&
        left.nFileIndexHigh == right.nFileIndexHigh && left.nFileIndexLow == right.nFileIndexLow;
    close_lock_file(named);
    return same;
}
#else
std::intptr_t open_lock_file(const std::filesystem::path& path, bool create) {
    return ::open(path.c_str(), (create ? O_RDWR | O_CREAT : O_RDONLY) | O_CLOEXEC, 0666);
}

void close_lock_file(std::intptr_t handle) {
    ::close(static_cast<int>(handle));
}

bool lock_open_file(std::intptr_t handle, LockMode mode) {
    const int operation = mode == LockMode::Exclusive ? LOCK_EX : LOCK_SH;
    return ::flock(static_cast<int>(handle), operation | LOCK_NB) == 0;
}

std::error_code last_error() {
    return std::error_code(errno, std::generic_category());
}

bool means_busy(const std::error_code& error) {
    return error.value() == EWOULDBLOCK || error.value() == EINTR;
}

bool names_open_file(const std::filesystem::path& path, std::intptr_t handle) {
    struct stat opened{};
    struct stat named{};
    return ::fstat(static_cast<int>(handle), &opened) == 0 &&
        ::stat(path.c_str(), &named) == 0 && opened.st_dev == named.st_dev &&
        opened.st_ino == named.st_ino;
}
#endif

} // namespace

FileLock::FileLock(FileLock&& other) noexcept
    : handle_(std::exchange(other.handle_, kNoHandle)) {}

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    std::swap(handle_, other.handle_);
    return *this;
}

FileLock::~FileLock() {
    if (handle_ != kNoHandle) {
        close_lock_file(handle_);
    }
}

bool FileLock::is_at(const std::filesystem::path& path) const {
    return handle_ != kNoHandle && names_open_file(path, handle_);
}

FileLockResult try_lock_file(const std::filesystem::path& path, LockMode mode, bool create) {
    FileLockResult result;
    std::error_code ignored;
    const std::filesystem::file_status file = std::filesystem::symlink_status(path, ignored);
    if (std::filesystem::exists(file) && !std::filesystem::is_regular_file(file)) {
        // Opening a pipe would wait, and behind a link is the lock of something else.
        result.error = path.string() + " is not a regular file";
        return result;
    }
    result.lock.handle_ = open_lock_file(path, create);
    if (!result.lock) {
        const std::error_code error = last_error();
        if (!create && error == std::errc::no_such_file_or_directory) {
            result.outcome = LockOutcome::Absent;
        } else {
            result.error = "failed to open " + path.string() + ": " + error.message();
        }
        return result;
    }
    if (lock_open_file(result.lock.handle_, mode)) {
        result.outcome = LockOutcome::Held;
        return result;
    }
    const std::error_code error = last_error();
    result.lock = {};
    if (means_busy(error)) {
        result.outcome = LockOutcome::Busy;
    } else {
        result.error = "failed to lock " + path.string() + ": " + error.message();
    }
    return result;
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
    for (;;) {
        FileLockResult attempt = try_lock_file(result.path, LockMode::Exclusive, true);
        if (attempt.outcome != LockOutcome::Busy) {
            result.lock = std::move(attempt.lock);
            result.error = std::move(attempt.error);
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
