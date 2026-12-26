#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "marrow/runtime/json.hpp"
#include "project_lock.hpp"

namespace marrow::editor::live {

/**
 * @file
 * @brief How a `marrow` command and the editor that has the same project open talk.
 *
 * They meet in `.marrow-backups/` beside the project, because a sandboxed command may reach
 * nothing else. While the editor serves it holds a lock on `<project file name>.editor.lock`.
 * Requests and answers are files in `<project file name>.live/`, published by rename:
 *
 *     <id>.lock                       locked by the command while it lives
 *     <id>.<n>.<kind>.request.json    made by the command
 *     <id>.<n>.<kind>.claimed.json    the request, renamed by the editor: it is being handled
 *     <id>.<n>.answer.json            made by the editor
 *
 * `<id>` is `<process id>-<8 random hex digits>`. A command gives up by renaming its request
 * away. Only one of that rename and the editor's can succeed, so a command that gave up knows
 * that nothing was done. When it cannot rename, it drops its lock and looks whether the request
 * is still there: the editor, once it has renamed a request, handles it only if the command
 * holds its lock then. Every message is a JSON object with `"v":1`.
 */

/// The project file itself. Saving through a link would replace the link, and a lock beside
/// a link would not keep out somebody who names the file.
std::filesystem::path real_project_path(
    const std::filesystem::path& path,
    std::error_code* error_out);

struct Paths {
    std::filesystem::path directory;
    std::filesystem::path presence_lock;
    std::filesystem::path live_folder;
};

/// @param project_path What `real_project_path` returned.
Paths paths_for(const std::filesystem::path& project_path);

/// @brief Whether the protocol has files of this name. Other files are never touched.
bool protocol_name(std::string_view file_name);

/// @brief Identifies a project text: its size and its FNV-1a 64 digest.
std::string token(std::string_view text);

enum class Status {
    Answered,
    /// The editor did not take the request in time. It was withdrawn.
    Busy,
    EditorGone,
};

struct Reply {
    Status status{Status::EditorGone};
    /// An object with `ok`. An answer this build cannot read is a refusal: `version_mismatch`.
    runtime::json::Value answer;
    /// The editor had taken the request, or may have. Without an answer nobody knows how far
    /// it came. While this is false, nothing was done and nothing will be.
    bool claimed{false};
};

/// @brief The command's side.
class Client {
public:
    /// @brief Looks for an editor that serves the project; writes nothing when there is none.
    static Client connect(const std::filesystem::path& project_path);

    Client(Client&&) = default;
    Client& operator=(Client&&) = delete;
    ~Client();

    bool live() const noexcept { return static_cast<bool>(lock_); }
    /// Not empty when an editor serves the project and this command cannot write to it.
    const std::string& error() const noexcept { return error_; }

    /// How long the editor may take to answer a request that it took.
    std::chrono::milliseconds answer_limit{30000};

    /// @param wait How long the editor may take to claim the request; it answers right after.
    Reply request(
        std::string_view kind,
        runtime::json::Value::Object body,
        std::chrono::milliseconds wait);

private:
    Client() = default;

    std::filesystem::path project_path_;
    Paths paths_;
    std::string id_;
    detail::FileLock lock_;
    std::string error_;
    unsigned request_count_{0U};
};

enum class Start {
    Serving,
    HeldByOther,
    Unavailable,
};

struct Pending {
    /// `<id>.<n>`
    std::string name;
    std::string kind;
};

/// @brief The editor's side. Call `pending` and `serve` from its loop.
class Server {
public:
    /// @param why_out Set to what is in the way unless the result is `Serving`.
    Start start(const std::filesystem::path& project_path, std::string* why_out);
    void stop();

    bool serving() const noexcept { return static_cast<bool>(lock_); }
    /// The served project file; empty when not serving.
    const std::filesystem::path& home() const noexcept { return home_; }

    /// @brief The requests of living commands. Clears away what dead ones left, and stops
    /// serving when commands no longer find this editor: the folder is gone, or the lock file
    /// was deleted or replaced.
    std::vector<Pending> pending();

    /// @brief Claims one request, passes it to `handle` and publishes the object it returns.
    /// A request this build cannot read is refused without calling `handle`.
    /// @return False when the command withdrew the request first, or is no longer there.
    bool serve(
        const Pending& request,
        const std::function<runtime::json::Value(const runtime::json::Value&)>& handle);

    /// Called at the points of a request where a test wants to step in.
    std::function<void(std::string_view point, std::string_view kind)> probe;

private:
    std::filesystem::path home_;
    Paths paths_;
    detail::FileLock lock_;
};

} // namespace marrow::editor::live
