#include "undo_store.hpp"

#include <algorithm>
#include <cstddef>
#include <regex>
#include <system_error>
#include <utility>
#include <vector>

#include "../editor/atomic_file_write.hpp"
#include "../editor/project_backup.hpp"

namespace marrow::cli {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kKeptEntries = 20U;

fs::path undo_folder(const fs::path& project_path) {
    return project_path.parent_path() / editor::detail::kBackupDirectoryName /
        (project_path.filename().string() + ".undo");
}

/// Behind a link are files that are not ours to read or delete.
bool usable(const fs::path& folder) {
    return editor::detail::real_directory(folder.parent_path()) &&
        editor::detail::real_directory(folder);
}

/// The entries, oldest first. Files with other names are left alone.
std::vector<UndoEntry> list_entries(const fs::path& folder) {
    static const std::regex pattern(R"(([1-9][0-9]{0,8})\.([0-9]+-[0-9a-f]{16})\.json)");
    std::vector<UndoEntry> entries;
    std::error_code error;
    if (!usable(folder)) {
        return entries;
    }
    fs::directory_iterator file(folder, error);
    for (; !error && file != fs::directory_iterator(); file.increment(error)) {
        const std::string name = file->path().filename().string();
        std::smatch parts;
        std::error_code ignored;
        if (std::regex_match(name, parts, pattern) &&
            file->symlink_status(ignored).type() == fs::file_type::regular) {
            entries.push_back({file->path(), std::stoul(parts[1]), parts[2]});
        }
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
        return left.number < right.number;
    });
    return entries;
}

} // namespace

std::optional<UndoEntry> newest_undo_entry(const fs::path& project_path) {
    std::vector<UndoEntry> entries = list_entries(undo_folder(project_path));
    return entries.empty() ? std::nullopt : std::optional<UndoEntry>(std::move(entries.back()));
}

void keep_for_undo(
    const fs::path& project_path,
    std::string_view start,
    std::string_view start_token,
    std::string_view end_token) {
    const fs::path folder = undo_folder(project_path);
    if (!editor::detail::real_directory(folder.parent_path()) ||
        !editor::detail::make_real_directory(folder).empty()) {
        return;
    }
    std::error_code error;
    std::vector<UndoEntry> entries = list_entries(folder);
    // Going back must not cross a change that marrow did not make.
    while (!entries.empty() && entries.back().token != start_token) {
        fs::remove(entries.back().path, error);
        entries.pop_back();
    }
    const unsigned long number = entries.empty() ? 1U : entries.back().number + 1U;
    for (std::size_t index = 0U; index + kKeptEntries <= entries.size(); ++index) {
        fs::remove(entries[index].path, error);
    }
    static_cast<void>(editor::detail::write_file_atomically(
        folder / (std::to_string(number) + "." + std::string(end_token) + ".json"),
        start,
        "undo entry",
        project_path));
}

} // namespace marrow::cli
