#include "project_backup.hpp"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

#include "atomic_file_write.hpp"

namespace marrow::editor::detail {

namespace {

constexpr std::string_view kExtension = ".marrow";
constexpr std::string_view kUserKind = "user";
constexpr std::string_view kAgentKind = "agent";
constexpr std::size_t kKeptPerKind = 20U;
constexpr std::size_t kNumberWidth = 6U;

struct Backup {
    std::uint64_t number{0U};
    std::string kind;
    std::filesystem::path path;
};

/// Cuts the last dot-separated part off `name`. The stem itself may contain dots.
std::string take_last_part(std::string* name) {
    const std::size_t dot = name->rfind('.');
    if (dot == std::string::npos) {
        return {};
    }
    std::string part = name->substr(dot + 1U);
    name->resize(dot);
    return part;
}

std::optional<Backup> parse_backup(const std::filesystem::path& path, const std::string& stem) {
    if (path.extension() != kExtension) {
        return std::nullopt;
    }
    std::string name = path.stem().string();
    Backup backup;
    backup.path = path;
    backup.kind = take_last_part(&name);
    const std::string time = take_last_part(&name);
    const std::string number = take_last_part(&name);
    constexpr std::size_t kMaxDigits = 18U;
    if ((backup.kind != kUserKind && backup.kind != kAgentKind) || time.empty() ||
        number.size() < kNumberWidth || number.size() > kMaxDigits ||
        number.find_first_not_of("0123456789") != std::string::npos || name != stem) {
        return std::nullopt;
    }
    backup.number = std::stoull(number);
    return backup;
}

/// @brief The copies of one project file, oldest first.
std::vector<Backup> list_backups(
    const std::filesystem::path& directory,
    const std::string& stem,
    std::error_code* error_out) {
    std::vector<Backup> backups;
    std::filesystem::directory_iterator entry(directory, *error_out);
    for (; !*error_out && entry != std::filesystem::directory_iterator();
         entry.increment(*error_out)) {
        if (auto backup = parse_backup(entry->path(), stem); backup.has_value()) {
            backups.push_back(std::move(*backup));
        }
    }
    std::sort(backups.begin(), backups.end(), [](const Backup& left, const Backup& right) {
        return left.number < right.number;
    });
    return backups;
}

std::string utc_time() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#if defined(_WIN32)
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    char text[] = "YYYYMMDDTHHMMSSZ";
    std::strftime(text, sizeof(text), "%Y%m%dT%H%M%SZ", &parts);
    return text;
}

BackupResult write_backup(
    const std::filesystem::path& project_path,
    const std::filesystem::path& directory,
    const std::vector<Backup>& backups,
    std::string_view kind,
    std::string_view bytes) {
    std::string number =
        std::to_string(backups.empty() ? std::uint64_t{1U} : backups.back().number + 1U);
    if (number.size() < kNumberWidth) {
        number.insert(0U, kNumberWidth - number.size(), '0');
    }
    BackupResult result;
    result.path = directory /
        (project_path.stem().string() + "." + number + "." + utc_time() + "." +
         std::string(kind) + std::string(kExtension));
    // A private project does not get readable copies.
    result.error = write_file_atomically(result.path, bytes, "backup", project_path);
    return result;
}

} // namespace

bool real_directory(const std::filesystem::path& path) {
    std::error_code ignored;
    return std::filesystem::symlink_status(path, ignored).type() ==
        std::filesystem::file_type::directory;
}

std::string make_real_directory(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::create_directory(path, error);
    if (real_directory(path)) {
        return {};
    }
    std::error_code ignored;
    return std::filesystem::exists(std::filesystem::symlink_status(path, ignored))
        ? path.string() + " is a link or a file, and marrow needs a directory of its own there"
        : "failed to create " + path.string() + ": " + error.message();
}

std::string create_backup_directory(
    const std::filesystem::path& project_path,
    std::filesystem::path* directory_out) {
    *directory_out = project_path.parent_path() / kBackupDirectoryName;
    if (std::string problem = make_real_directory(*directory_out); !problem.empty()) {
        return problem;
    }
    std::error_code error;
    const std::filesystem::path ignore_file = *directory_out / ".gitignore";
    if (std::filesystem::exists(ignore_file, error)) {
        return {};
    }
    return write_file_atomically(ignore_file, "*\n", ".gitignore");
}

std::optional<std::string> read_file_bytes(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.is_open() ? std::streamoff(input.tellg()) : -1;
    if (size < 0) {
        return std::nullopt;
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    input.read(bytes.data(), size);
    // A read error looks like the end of the file.
    if (input.gcount() != size) {
        return std::nullopt;
    }
    return bytes;
}

BackupResult keep_replaced_version(
    const std::filesystem::path& project_path,
    std::string_view bytes) {
    BackupResult result;
    std::filesystem::path directory;
    result.error = create_backup_directory(project_path, &directory);
    if (!result.error.empty()) {
        return result;
    }
    std::error_code error;
    const std::vector<Backup> backups =
        list_backups(directory, project_path.stem().string(), &error);
    if (error) {
        result.error = "failed to list " + directory.string() + ": " + error.message();
        return result;
    }
    for (const std::string_view kind : {kAgentKind, kUserKind}) {
        const auto newest = std::find_if(
            backups.rbegin(), backups.rend(),
            [&](const Backup& backup) { return backup.kind == kind; });
        if (newest != backups.rend() && read_file_bytes(newest->path) == bytes) {
            result.path = newest->path;
            return result;
        }
    }
    return write_backup(project_path, directory, backups, kUserKind, bytes);
}

BackupResult keep_written_version(
    const std::filesystem::path& project_path,
    std::string_view bytes) {
    BackupResult result;
    std::filesystem::path directory;
    result.error = create_backup_directory(project_path, &directory);
    if (!result.error.empty()) {
        return result;
    }
    std::error_code error;
    std::vector<Backup> backups = list_backups(directory, project_path.stem().string(), &error);
    if (error) {
        result.error = "failed to list " + directory.string() + ": " + error.message();
        return result;
    }
    result = write_backup(project_path, directory, backups, kAgentKind, bytes);
    if (!result.error.empty()) {
        return result;
    }
    // The new copy is the first of the kept `agent` ones.
    std::size_t agent_copies = 1U;
    std::size_t user_copies = 0U;
    for (auto backup = backups.rbegin(); backup != backups.rend(); ++backup) {
        std::size_t& copies = backup->kind == kAgentKind ? agent_copies : user_copies;
        if (++copies > kKeptPerKind) {
            std::filesystem::remove(backup->path, error);
        }
    }
    return result;
}

} // namespace marrow::editor::detail
