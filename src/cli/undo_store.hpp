#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace marrow::cli {

/**
 * @file
 * @brief The project texts that the last marrow edits started from, for `marrow undo`.
 *
 * They are in `.marrow-backups/<project file name>.undo/`, the newest 20, each in a file
 * `<n>.<token>.json`. The token identifies the project the edit ended with, so an entry fits
 * only while the project is exactly as the edit left it. The entries form a chain: each edit
 * started where the one before it ended.
 *
 * A token is `live::token` of the project's text as a save would write it. The first save of
 * a project may spell its asset paths differently, and that is no change to it.
 *
 * Callers hold the project lock.
 */

struct UndoEntry {
    std::filesystem::path path;
    unsigned long number{0U};
    std::string token;
};

std::optional<UndoEntry> newest_undo_entry(const std::filesystem::path& project_path);

/// @brief Keeps `start`, the text an edit started from. The tokens are those of the project
/// before and after the edit. Drops the newest entries down to one that ended with
/// `start_token`: those edits were taken back or built over by somebody else. Failing is
/// silent: the edit has taken effect by now.
void keep_for_undo(
    const std::filesystem::path& project_path,
    std::string_view start,
    std::string_view start_token,
    std::string_view end_token);

} // namespace marrow::cli
