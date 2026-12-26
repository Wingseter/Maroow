#include "project_live.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <regex>
#include <thread>
#include <utility>

#include "project_backup.hpp"

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace marrow::editor::live {

namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
using detail::LockMode;
using detail::LockOutcome;
using detail::real_directory;
using detail::try_lock_file;

namespace {

constexpr double kVersion = 1.0;
constexpr std::string_view kRequest = ".request.json";
constexpr std::string_view kClaimed = ".claimed.json";
constexpr std::string_view kAnswer = ".answer.json";

struct LiveFile {
    enum class Type { Lock, Request, Claimed, Other };

    fs::path path;
    std::string id;
    std::string number;
    std::string kind;
    Type type{Type::Other};
};

std::optional<LiveFile> parse_live_file(const fs::path& path) {
    static const std::regex pattern(
        R"(([0-9]{1,10}-[0-9a-f]{8})\.(?:(lock)|([0-9]{1,9})\.(?:withdrawn|answer\.json(?:\.tmp)?)"
        R"(|([a-z]{1,16})\.(?:(request\.json)|(claimed\.json)|request\.json\.tmp))))");
    const std::string name = path.filename().string();
    std::smatch parts;
    if (!std::regex_match(name, parts, pattern)) {
        return std::nullopt;
    }
    LiveFile file{path, parts[1], parts[3], parts[4]};
    if (parts[2].matched) {
        file.type = LiveFile::Type::Lock;
    } else if (parts[5].matched) {
        file.type = LiveFile::Type::Request;
    } else if (parts[6].matched) {
        file.type = LiveFile::Type::Claimed;
    }
    return file;
}

/// The files of the protocol, by name. Whatever else is in the folder, which may have come
/// with a downloaded project, is not to be touched.
std::vector<LiveFile> list_live_files(const fs::path& folder, std::error_code* error_out) {
    std::vector<LiveFile> files;
    fs::directory_iterator entry(folder, *error_out);
    for (; !*error_out && entry != fs::directory_iterator(); entry.increment(*error_out)) {
        std::error_code ignored;
        if (entry->symlink_status(ignored).type() != fs::file_type::regular) {
            continue;
        }
        if (auto file = parse_live_file(entry->path()); file.has_value()) {
            files.push_back(std::move(*file));
        }
    }
    std::sort(files.begin(), files.end(), [](const LiveFile& left, const LiveFile& right) {
        return left.path < right.path;
    });
    return files;
}

void remove_file(const fs::path& path) {
    std::error_code ignored;
    fs::remove(path, ignored);
}

bool command_is_dead(const fs::path& folder, const std::string& id) {
    const fs::path lock = folder / (id + ".lock");
    std::error_code ignored;
    if (fs::symlink_status(lock, ignored).type() != fs::file_type::regular) {
        return true;
    }
    const LockOutcome outcome = try_lock_file(lock, LockMode::Shared, false).outcome;
    return outcome == LockOutcome::Held || outcome == LockOutcome::Absent;
}

/// Deletes the files of dead commands and drops them from `files`.
void remove_dead_commands(
    const fs::path& folder,
    bool also_lone_locks,
    std::vector<LiveFile>* files) {
    std::map<std::string, bool> dead;
    for (const LiveFile& file : *files) {
        // A command that has just made its lock file may not hold the lock yet.
        if (file.type == LiveFile::Type::Lock && !also_lone_locks) {
            continue;
        }
        const auto [command, added] = dead.emplace(file.id, false);
        if (added) {
            command->second = command_is_dead(folder, file.id);
        }
    }
    const auto removed = [&](const LiveFile& file) {
        const auto command = dead.find(file.id);
        if (command == dead.end() || !command->second) {
            return false;
        }
        remove_file(file.path);
        return true;
    };
    files->erase(std::remove_if(files->begin(), files->end(), removed), files->end());
}

bool editor_serves(const Paths& paths) {
    // Behind a link would be the editor of another project.
    return real_directory(paths.directory) && real_directory(paths.live_folder) &&
        try_lock_file(paths.presence_lock, LockMode::Shared, false).outcome == LockOutcome::Busy;
}

std::string new_command_id() {
#if defined(_WIN32)
    const int process = _getpid();
#else
    const int process = ::getpid();
#endif
    char random[9];
    std::snprintf(random, sizeof(random), "%08x", std::random_device()() & 0xffffffffU);
    return std::to_string(process) + "-" + random;
}

bool has_known_version(const json::Value& message) {
    const json::Value* version =
        message.is_object() ? json::find_member(message, "v") : nullptr;
    return version != nullptr && version->is_number() && version->as_number() == kVersion;
}

bool is_known_request(const json::Value& message, std::string_view kind) {
    if (!has_known_version(message) ||
        (kind != "snapshot" && kind != "commit" && kind != "save")) {
        return false;
    }
    const json::Value* named = json::find_member(message, "kind");
    return named != nullptr && named->is_string() && named->as_string() == kind;
}

json::Value version_mismatch() {
    return json::Value(
        json::Value::Object{
            {"v", json::Value(kVersion, {})},
            {"ok", json::Value(false, {})},
            {"code", json::Value("version_mismatch", {})},
            {"message",
             json::Value(
                 "The editor and marrow are different builds. Build both from the same source.",
                 {})}},
        {});
}

/// Whoever may not read the project may not read a message, which holds its text.
bool publish(const fs::path& path, const json::Value& message, const fs::path& project_path) {
    fs::path unfinished = path;
    unfinished += ".tmp";
    std::ofstream output(unfinished, std::ios::binary | std::ios::trunc);
    std::error_code error;
    if (const fs::file_status project = fs::status(project_path, error); fs::exists(project)) {
        fs::permissions(unfinished, project.permissions(), error);
    }
    output << json::serialize_compact(message);
    output.close();
    if (output) {
        fs::rename(unfinished, path, error);
        if (!error) {
            return true;
        }
    }
    remove_file(unfinished);
    return false;
}

std::optional<json::Value> take_answer(const fs::path& path) {
    const std::optional<std::string> text = detail::read_file_bytes(path);
    if (!text.has_value()) {
        return std::nullopt;
    }
    remove_file(path);
    json::LoadResult parsed = json::parse_document(*text);
    if (parsed && has_known_version(parsed.document->root)) {
        return std::move(parsed.document->root);
    }
    return version_mismatch();
}

} // namespace

fs::path real_project_path(const fs::path& path, std::error_code* error_out) {
    const fs::path real = fs::canonical(path, *error_out);
    if (*error_out) {
        return {};
    }
    // The directory stays as it was typed where that is possible, because the paths among
    // the arguments are compared with it as text.
    const fs::path directory = fs::absolute(path).lexically_normal().parent_path();
    std::error_code ignored;
    return fs::equivalent(directory, real.parent_path(), ignored)
        ? directory / real.filename()
        : real;
}

bool protocol_name(std::string_view file_name) {
    return parse_live_file(fs::path(file_name)).has_value();
}

Paths paths_for(const fs::path& project_path) {
    const std::string name = project_path.filename().string();
    Paths paths;
    paths.directory = project_path.parent_path() / detail::kBackupDirectoryName;
    paths.presence_lock = paths.directory / (name + ".editor.lock");
    paths.live_folder = paths.directory / (name + ".live");
    return paths;
}

std::string token(std::string_view text) {
    std::uint64_t digest = 14695981039346656037ULL;
    for (const char character : text) {
        digest = (digest ^ static_cast<unsigned char>(character)) * 1099511628211ULL;
    }
    char hexadecimal[17];
    std::snprintf(
        hexadecimal, sizeof(hexadecimal), "%016llx", static_cast<unsigned long long>(digest));
    return std::to_string(text.size()) + "-" + hexadecimal;
}

Client Client::connect(const fs::path& project_path) {
    Client client;
    client.project_path_ = project_path;
    client.paths_ = paths_for(project_path);
    if (!editor_serves(client.paths_)) {
        return client;
    }
    client.id_ = new_command_id();
    const fs::path lock_path = client.paths_.live_folder / (client.id_ + ".lock");
    detail::FileLockResult lock;
    do {
        // Busy is only an editor that has just started and looks whose file this is.
        lock = try_lock_file(lock_path, LockMode::Exclusive, true);
    } while (lock.outcome == LockOutcome::Busy);
    client.lock_ = std::move(lock.lock);
    client.error_ = std::move(lock.error);
    return client;
}

Client::~Client() {
    if (id_.empty()) {
        return;
    }
    std::error_code ignored;
    for (const LiveFile& file : list_live_files(paths_.live_folder, &ignored)) {
        if (file.id == id_) {
            remove_file(file.path);
        }
    }
}

Reply Client::request(
    std::string_view kind,
    json::Value::Object body,
    std::chrono::milliseconds wait) {
    using Clock = std::chrono::steady_clock;
    constexpr std::chrono::milliseconds kBetweenChecks(50);
    constexpr std::chrono::milliseconds kLongestPause(10);
    constexpr std::chrono::milliseconds kWithdrawalLimit(2000);

    const std::string name = id_ + "." + std::to_string(++request_count_);
    const std::string kind_name = name + "." + std::string(kind);
    const fs::path& folder = paths_.live_folder;
    const fs::path request = folder / (kind_name + std::string(kRequest));
    const fs::path taken = folder / (kind_name + std::string(kClaimed));
    const fs::path answer = folder / (name + std::string(kAnswer));
    const fs::path withdrawn = folder / (name + ".withdrawn");

    body.insert_or_assign("v", json::Value(kVersion, {}));
    body.insert_or_assign("kind", json::Value(std::string(kind), {}));
    if (!publish(request, json::Value(std::move(body), {}), project_path_)) {
        if (editor_serves(paths_)) {
            error_ = "failed to write " + request.string();
        }
        return {Status::EditorGone, {}, false};
    }
    const auto type_of = [](const fs::path& path) {
        std::error_code ignored;
        return fs::symlink_status(path, ignored).type();
    };
    const auto missing = [&](const fs::path& path) {
        return type_of(path) == fs::file_type::not_found;
    };

    const Clock::time_point deadline = Clock::now() + wait;
    Clock::time_point next_check = Clock::now();
    std::chrono::milliseconds pause(1);
    std::optional<Clock::time_point> claimed_at;
    std::optional<Clock::time_point> stuck_since;
    for (;;) {
        if (auto message = take_answer(answer); message.has_value()) {
            return {Status::Answered, std::move(*message), true};
        }
        const Clock::time_point now = Clock::now();
        bool gone = false;
        if (now >= next_check) {
            next_check = now + kBetweenChecks;
            gone = !editor_serves(paths_);
            // In the order in which one becomes the other, so that none is missed.
            if (missing(request) && missing(taken) && missing(answer)) {
                return {Status::EditorGone, {}, true};
            }
        }
        if (!claimed_at.has_value() && (gone || now >= deadline)) {
            std::error_code error;
            fs::rename(request, withdrawn, error);
            if (!error) {
                remove_file(withdrawn);
                return {gone ? Status::EditorGone : Status::Busy, {}, false};
            }
            if (error == std::errc::no_such_file_or_directory) {
                claimed_at = now;
            } else if (!stuck_since.has_value()) {
                // Perhaps a scanner holds the file for a moment.
                stuck_since = now;
            } else if (now - *stuck_since >= kWithdrawalLimit) {
                if (editor_serves(paths_)) {
                    error_ = "failed to withdraw " + request.string() + ": " + error.message();
                }
                // Only in this order does a request that is still there stay undone.
                lock_ = {};
                return {Status::EditorGone, {}, type_of(request) != fs::file_type::regular};
            }
        }
        if (claimed_at.has_value() && (gone || now - *claimed_at >= answer_limit)) {
            if (auto message = take_answer(answer); message.has_value()) {
                return {Status::Answered, std::move(*message), true};
            }
            return {Status::EditorGone, {}, true};
        }
        std::this_thread::sleep_for(pause);
        pause = std::min(pause * 2, kLongestPause);
    }
}

Start Server::start(const fs::path& project_path, std::string* why_out) {
    stop();
    const Paths paths = paths_for(project_path);
    fs::path directory;
    std::string error = detail::create_backup_directory(project_path, &directory);
    if (error.empty()) {
        error = detail::make_real_directory(paths.live_folder);
    }
    detail::FileLockResult lock;
    if (error.empty()) {
        lock = try_lock_file(paths.presence_lock, LockMode::Exclusive, true);
        error = std::move(lock.error);
    }
    if (!error.empty()) {
        *why_out = std::move(error);
        return Start::Unavailable;
    }
    if (lock.outcome == LockOutcome::Busy) {
        *why_out = "Another editor has this project open.";
        return Start::HeldByOther;
    }
    home_ = project_path;
    paths_ = paths;
    lock_ = std::move(lock.lock);
    std::error_code ignored;
    std::vector<LiveFile> files = list_live_files(paths_.live_folder, &ignored);
    remove_dead_commands(paths_.live_folder, true, &files);
    return Start::Serving;
}

void Server::stop() {
    lock_ = {};
    home_.clear();
}

std::vector<Pending> Server::pending() {
    if (!serving()) {
        return {};
    }
    std::error_code error;
    std::vector<LiveFile> files = list_live_files(paths_.live_folder, &error);
    if (error || !lock_.is_at(paths_.presence_lock)) {
        stop();
        return {};
    }
    remove_dead_commands(paths_.live_folder, false, &files);
    std::vector<Pending> requests;
    for (const LiveFile& file : files) {
        if (file.type == LiveFile::Type::Request) {
            requests.push_back({file.id + "." + file.number, file.kind});
        } else if (file.type == LiveFile::Type::Claimed) {
            // Nothing is being handled now, so an editor that crashed left it.
            remove_file(file.path);
        }
    }
    return requests;
}

bool Server::serve(
    const Pending& request,
    const std::function<json::Value(const json::Value&)>& handle) {
    const std::string kind_name = request.name + "." + request.kind;
    const fs::path claimed = paths_.live_folder / (kind_name + std::string(kClaimed));
    std::error_code error;
    fs::rename(paths_.live_folder / (kind_name + std::string(kRequest)), claimed, error);
    if (error) {
        return false;
    }
    if (command_is_dead(paths_.live_folder, request.name.substr(0U, request.name.find('.')))) {
        // It gave up, or was killed, after `pending` listed the request.
        remove_file(claimed);
        return false;
    }
    if (probe) {
        probe("claimed", request.kind);
    }
    const std::optional<std::string> text = detail::read_file_bytes(claimed);
    const json::LoadResult parsed = text ? json::parse_document(*text) : json::LoadResult{};
    json::Value answer = parsed && is_known_request(parsed.document->root, request.kind)
        ? handle(parsed.document->root)
        : version_mismatch();
    answer.as_object().insert_or_assign("v", json::Value(kVersion, {}));
    if (probe) {
        probe("handled", request.kind);
    }
    publish(paths_.live_folder / (request.name + std::string(kAnswer)), answer, home_);
    remove_file(claimed);
    return true;
}

} // namespace marrow::editor::live
