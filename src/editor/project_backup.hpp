#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace marrow::editor::detail {

/**
 * @file
 * @brief Copies of a project file in `.marrow-backups/` beside it, for writes nobody reviews.
 *
 * A copy is named `<stem>.<number>.<UTC time>.<kind>.marrow`. The kind is `user` for a
 * version this module's caller did not write and `agent` for one it did. The newest 20 of
 * each are kept, so the caller's own writes never push out a version somebody else made.
 *
 * Callers that can run at the same time hold the project lock.
 */

inline constexpr std::string_view kBackupDirectoryName = ".marrow-backups";

/// @brief Whether `path` is a directory itself. A link to one, which a downloaded project may
/// hold in place of a directory of ours, is not.
bool real_directory(const std::filesystem::path& path);

/// @brief Creates `path` unless it is there. Refuses a link: behind it are somebody's files.
/// @return Empty on success, otherwise what failed.
std::string make_real_directory(const std::filesystem::path& path);

/// @brief Creates the backup directory, which git ignores by itself.
/// @return Empty on success, otherwise what failed.
std::string create_backup_directory(
    const std::filesystem::path& project_path,
    std::filesystem::path* directory_out);

/// @brief The bytes of a file, or nothing when it cannot be read.
std::optional<std::string> read_file_bytes(const std::filesystem::path& path);

struct BackupResult {
    std::filesystem::path path;
    std::string error;
};

/// @brief Names a copy that holds `bytes`, the version of `project_path` about to be replaced.
/// Makes a `user` copy unless the newest copy of either kind already holds them.
BackupResult keep_replaced_version(
    const std::filesystem::path& project_path,
    std::string_view bytes);

/// @brief Keeps `bytes`, just written to `project_path`, as an `agent` copy; drops old copies.
BackupResult keep_written_version(
    const std::filesystem::path& project_path,
    std::string_view bytes);

} // namespace marrow::editor::detail
