#include "mcp.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
extern char** environ;
#endif

#include "argument_check.hpp"
#include "commands.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/runtime/json.hpp"

namespace marrow::cli {

namespace json = marrow::runtime::json;

namespace {

// The revisions of the protocol this server speaks. One that carries its version in every
// request ("modern"), and those that open with `initialize`, oldest first. 2025-03-26 is left
// out: it alone obliges a server to take several requests in one line.
constexpr std::string_view kModernVersion = "2026-07-28";
constexpr std::array<std::string_view, 3> kHandshakeVersions{
    "2024-11-05", "2025-06-18", "2025-11-25"};
constexpr std::string_view kVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr std::string_view kCapabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
constexpr std::string_view kServerInfoKey = "io.modelcontextprotocol/serverInfo";

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kUnsupportedVersion = -32022;

/// The PNG bytes of one `marrow_render` answer. In base64 they stay below 1 MiB, the most that
/// some clients take as one tool result.
constexpr std::size_t kAttachedImageBytes = 700'000;

constexpr std::string_view kInstructions =
    "Marrow reads, edits and draws a 2D skeletal animation project, a .marrow file. These tools "
    "run the `marrow` command: each call opens the project, does one thing and returns the one "
    "line of JSON the command prints. Start with marrow_help: it gives the rules and one line per "
    "operation, and with `operation` the arguments of one. marrow_read runs an operation that "
    "changes nothing, marrow_edit one that changes the project and saves it, marrow_render draws "
    "poses and returns the pictures. Where the help or a message names an option of the command, "
    "use the tool argument: --dry-run is `dry_run`, --lock-wait is `lock_wait`, key=value "
    "arguments are the members of `args`, and `marrow run` is marrow_edit with op `batch`. A "
    "person may have the project open in the Marrow editor at the same time; the help says what "
    "that means for you.";

// `project` and `lock_wait` are added to every tool but marrow_help, and the arguments of
// `render` and `attach` to marrow_render: see `tool_list`.
constexpr std::string_view kTools = R"json([
{"name":"marrow_help",
 "description":"The manual of the `marrow` command, which the other tools run. Without `operation`: the rules for results, saving, undo and an open editor, and one line per operation. Read it once before the first marrow_read or marrow_edit. With `operation`: what that operation does and its `args` as a JSON Schema.",
 "inputSchema":{"type":"object","properties":{
   "operation":{"type":"string","description":"An operation name from the list, or run, undo, render, editor.describe."}}},
 "annotations":{"readOnlyHint":true,"openWorldHint":false}},
{"name":"marrow_read",
 "description":"Run one operation that reads the project and changes nothing, such as scene.describe, bones.describe, timeline.keys or editor.describe. marrow_help lists them, marked `read`, and gives the `args` of each. The answer is the command's JSON: `ok`, the result in `scene_delta`, or `error.code` and `message`.",
 "inputSchema":{"type":"object","properties":{
   "op":{"type":"string","description":"The operation, as marrow_help names it."},
   "args":{"type":"object","description":"Its arguments. marrow_help with `operation` gives their schema."}},
  "required":["op"]},
 "annotations":{"readOnlyHint":true,"openWorldHint":false}},
{"name":"marrow_edit",
 "description":"Run one operation that changes the project, marked `edit` in marrow_help, and save the project. For several edits use op `batch` with args {\"commands\":[{\"op\":\"...\",\"args\":{}}],\"label\":\"...\"}: either all are applied or none, and a person in the editor gets them as one undo step. Op `undo` takes the last edit back. `saved` in the answer says what was written; marrow_help explains it, `editor.unsaved` and each `error.code`.",
 "inputSchema":{"type":"object","properties":{
   "op":{"type":"string","description":"The operation, as marrow_help names it."},
   "args":{"type":"object","description":"Its arguments. marrow_help with `operation` gives their schema."},
   "dry_run":{"type":"boolean","default":false,"description":"Report what would change and write nothing: the command's --dry-run. It is never a member of `args`."}},
  "required":["op"]},
 "annotations":{"readOnlyHint":false,"destructiveHint":true,"idempotentHint":false,"openWorldHint":false}},
{"name":"marrow_render",
 "description":"Draw the setup pose, or an animation at given times, and return the pictures. The answer names the PNG files and the frame they show; pass `frame` back to compare a later render with this one. The pictures themselves follow, as many as fit into 700 kB together; with `sheet` only the sheet follows. Draw small (256) or one time per call when not all fit.",
 "inputSchema":{"type":"object","properties":{}},
 "annotations":{"readOnlyHint":false,"destructiveHint":false,"idempotentHint":true,"openWorldHint":false}}
])json";

json::Value text_value(std::string_view text) {
    return json::Value(std::string(text), {});
}

json::Value object_value(json::Value::Object object) {
    return json::Value(std::move(object), {});
}

json::Value parsed(std::string_view text) {
    return std::move(json::parse_document(text).document.value().root);
}

/// Null also when `object` is null or something else than an object.
const json::Value* member(const json::Value* object, std::string_view name) {
    return object != nullptr ? json::find_member(*object, name) : nullptr;
}

json::Value server_info() {
    return object_value({{"name", text_value("marrow")}, {"version", text_value("0.2.0")}});
}

/// The answer to `initialize`: the newest revision that is not newer than the one the client
/// asked for, so that a client gets one it knows, or else the newest.
std::string_view handshake_version(std::string_view requested) {
    const auto newer =
        std::upper_bound(kHandshakeVersions.begin(), kHandshakeVersions.end(), requested);
    return newer == kHandshakeVersions.begin() ? kHandshakeVersions.back() : *std::prev(newer);
}

json::Value supported_versions() {
    json::Value::Array versions{text_value(kModernVersion)};
    for (auto version = kHandshakeVersions.rbegin(); version != kHandshakeVersions.rend();
         ++version) {
        versions.push_back(text_value(*version));
    }
    return json::Value(std::move(versions), {});
}

std::string base64(std::string_view bytes) {
    constexpr std::string_view kDigits =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2U) / 3U * 4U);
    for (std::size_t index = 0U; index < bytes.size(); index += 3U) {
        const std::size_t count = std::min<std::size_t>(3U, bytes.size() - index);
        std::uint32_t group = 0U;
        for (std::size_t offset = 0U; offset < 3U; ++offset) {
            group = (group << 8U) |
                (offset < count ? static_cast<unsigned char>(bytes[index + offset]) : 0U);
        }
        for (std::size_t digit = 0U; digit < 4U; ++digit) {
            text += digit <= count ? kDigits[(group >> (18U - 6U * digit)) & 63U] : '=';
        }
    }
    return text;
}

/// How many bytes the UTF-8 character at the start of `text` has, or 0 when there is none.
std::size_t character_size(std::string_view text) {
    struct Form {
        unsigned int mask;
        unsigned int marker;
        /// The first character that needs a form of this size.
        unsigned int lowest;
    };
    // By its first byte, a character of one to four bytes.
    constexpr std::array<Form, 4> kForms{{
        {0x80U, 0x00U, 0x0U}, {0xE0U, 0xC0U, 0x80U}, {0xF0U, 0xE0U, 0x800U},
        {0xF8U, 0xF0U, 0x10000U}}};
    const auto byte = [&](std::size_t index) { return static_cast<unsigned char>(text[index]); };
    for (std::size_t size = 1U; size <= std::min(kForms.size(), text.size()); ++size) {
        const Form& form = kForms[size - 1U];
        if ((byte(0U) & form.mask) != form.marker) {
            continue;
        }
        unsigned int code = byte(0U) & ~form.mask;
        for (std::size_t index = 1U; index < size; ++index) {
            if ((byte(index) & 0xC0U) != 0x80U) {
                return 0U;
            }
            code = (code << 6U) | (byte(index) & 0x3FU);
        }
        const bool surrogate = code >= 0xD800U && code <= 0xDFFFU;
        return code < form.lowest || code > 0x10FFFFU || surrogate ? 0U : size;
    }
    return 0U;
}

/// `text` with U+FFFD for every byte that is not UTF-8. A rig can hold such a name and `marrow`
/// prints it as it is, but a client that reads the protocol strictly would end the session.
std::string valid_utf8(std::string_view text) {
    std::string valid;
    valid.reserve(text.size());
    while (!text.empty()) {
        const std::size_t size = character_size(text);
        valid += size > 0U ? text.substr(0U, size) : std::string_view("\xEF\xBF\xBD");
        text.remove_prefix(std::max<std::size_t>(size, 1U));
    }
    return valid;
}

/// The path of this program, which every tool call starts again.
std::string own_path() {
#if defined(_WIN32)
    std::wstring wide(32768U, L'\0');
    wide.resize(::GetModuleFileNameW(nullptr, wide.data(), static_cast<DWORD>(wide.size())));
    return std::filesystem::path(wide).u8string();
#elif defined(__APPLE__)
    std::uint32_t size = 0U;
    ::_NSGetExecutablePath(nullptr, &size);
    std::string path(size, '\0');
    ::_NSGetExecutablePath(path.data(), &size);
    return path.c_str();
#else
    std::error_code ignored;
    return std::filesystem::read_symlink("/proc/self/exe", ignored).string();
#endif
}

/** One `marrow` command as a process of its own. */
class Command {
public:
    /// One at a time: a command started at the same moment would inherit the pipes of this one
    /// and keep them open.
    /// @return Why the program did not start, or an empty text.
    std::string start(const std::vector<std::string>& arguments);
    /// Gives the command its input and reads what it prints, until it closes its output. Both at
    /// once: a command may print more than a pipe holds before it reads, or never read.
    std::string exchange(std::string_view input);
    /// @return The exit code, or -1 when the command did not end by itself. Once, after `exchange`.
    int wait();
    /// Ends the command. Only between `start` and `wait`.
    void stop();

private:
#if defined(_WIN32)
    HANDLE process_{nullptr};
    HANDLE input_{nullptr};
    HANDLE output_{nullptr};
#else
    pid_t process_{-1};
    int input_{-1};
    int output_{-1};
#endif
};

#if defined(_WIN32)

/// One argument as `CommandLineToArgvW` reads it back.
std::wstring quoted(const std::wstring& argument) {
    std::wstring text = L"\"";
    std::size_t backslashes = 0U;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
        } else {
            if (character == L'"') {
                text.append(backslashes + 1U, L'\\');
            }
            backslashes = 0U;
        }
        text += character;
    }
    text.append(backslashes, L'\\');
    return text + L"\"";
}

std::string Command::start(const std::vector<std::string>& arguments) {
    std::wstring line;
    for (const std::string& argument : arguments) {
        line += (line.empty() ? L"" : L" ") + quoted(std::filesystem::u8path(argument).wstring());
    }
    SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE child_input = nullptr;
    HANDLE child_output = nullptr;
    PROCESS_INFORMATION started{};
    bool ok = ::CreatePipe(&child_input, &input_, &inherited, 0U) != 0 &&
        ::CreatePipe(&output_, &child_output, &inherited, 0U) != 0;
    if (ok) {
        ::SetHandleInformation(input_, HANDLE_FLAG_INHERIT, 0U);
        ::SetHandleInformation(output_, HANDLE_FLAG_INHERIT, 0U);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = child_input;
        startup.hStdOutput = child_output;
        startup.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
        ok = ::CreateProcessW(
                 nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                 &startup, &started) != 0;
    }
    const DWORD error = ::GetLastError();
    const auto close = [](HANDLE handle) {
        if (handle != nullptr) {
            ::CloseHandle(handle);
        }
    };
    close(child_input);
    close(child_output);
    if (!ok) {
        close(input_);
        close(output_);
        return "error " + std::to_string(error);
    }
    ::CloseHandle(started.hThread);
    process_ = started.hProcess;
    return {};
}

std::string Command::exchange(std::string_view input) {
    std::thread writer([this, input]() mutable {
        DWORD count = 0U;
        while (!input.empty() &&
               ::WriteFile(
                   input_, input.data(), static_cast<DWORD>(input.size()), &count, nullptr)) {
            input.remove_prefix(count);
        }
        ::CloseHandle(input_);
    });
    std::string output;
    char buffer[65536];
    DWORD count = 0U;
    while (::ReadFile(output_, buffer, sizeof(buffer), &count, nullptr) && count > 0U) {
        output.append(buffer, count);
    }
    ::CloseHandle(output_);
    writer.join();
    return output;
}

int Command::wait() {
    DWORD exit_code = 0U;
    ::WaitForSingleObject(process_, INFINITE);
    ::GetExitCodeProcess(process_, &exit_code);
    ::CloseHandle(process_);
    return exit_code > 255U ? -1 : static_cast<int>(exit_code);
}

void Command::stop() {
    ::TerminateProcess(process_, 0x100U);
}

#else

std::string Command::start(const std::vector<std::string>& arguments) {
    const auto reason = [](int error) { return std::generic_category().message(error); };
    int to_child[2] = {-1, -1};
    int from_child[2] = {-1, -1};
    if (::pipe(to_child) != 0) {
        return reason(errno);
    }
    if (::pipe(from_child) != 0) {
        const int error = errno;
        ::close(to_child[0]);
        ::close(to_child[1]);
        return reason(error);
    }
    for (const int descriptor : {to_child[0], to_child[1], from_child[0], from_child[1]}) {
        ::fcntl(descriptor, F_SETFD, FD_CLOEXEC);
    }
    ::fcntl(to_child[1], F_SETFL, O_NONBLOCK);
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, to_child[0], STDIN_FILENO);
    ::posix_spawn_file_actions_adddup2(&actions, from_child[1], STDOUT_FILENO);
    std::vector<char*> argv;
    for (const std::string& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    const int error =
        ::posix_spawn(&process_, argv.front(), &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(to_child[0]);
    ::close(from_child[1]);
    if (error != 0) {
        ::close(to_child[1]);
        ::close(from_child[0]);
        return reason(error);
    }
    input_ = to_child[1];
    output_ = from_child[0];
    return {};
}

std::string Command::exchange(std::string_view input) {
    const auto close_input = [this] {
        if (input_ >= 0) {
            ::close(input_);
            input_ = -1;
        }
    };
    std::string output;
    char buffer[65536];
    for (bool open = true; open;) {
        if (input.empty()) {
            close_input();
        }
        // A closed input is -1, which `poll` passes over.
        pollfd ends[] = {{output_, POLLIN, 0}, {input_, POLLOUT, 0}};
        if (::poll(ends, 2, -1) < 0) {
            continue;
        }
        if (ends[1].revents != 0) {
            const ssize_t count = ::write(input_, input.data(), input.size());
            if (count >= 0) {
                input.remove_prefix(static_cast<std::size_t>(count));
            } else if (errno != EAGAIN && errno != EINTR) {
                input = {}; // The command ended or reads no more. What it printed says why.
            }
        }
        if (ends[0].revents != 0) {
            const ssize_t count = ::read(output_, buffer, sizeof(buffer));
            if (count > 0) {
                output.append(buffer, static_cast<std::size_t>(count));
            } else {
                open = count < 0 && errno == EINTR;
            }
        }
    }
    close_input();
    ::close(output_);
    return output;
}

int Command::wait() {
    int status = 0;
    pid_t ended = -1;
    do {
        ended = ::waitpid(process_, &status, 0);
    } while (ended < 0 && errno == EINTR);
    return ended == process_ && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void Command::stop() {
    // Not SIGTERM: a client that ignores or blocks it hands that on to all it starts.
    ::kill(process_, SIGKILL);
}

#endif

/** What an answer has to know about the request it belongs to. */
struct Request {
    /// The id as JSON text, the way the client wrote it.
    std::string id;
    /// Whether it named its protocol version, as 2026-07-28 does.
    bool modern{false};
};

/** What a tool call runs. */
struct Plan {
    /// The command line after the program name. Empty when the call ends without a command.
    std::vector<std::string> arguments;
    /// For the command's stdin: the `args` of the operation.
    std::string input;
    /// Whether the pictures the command names go into the answer.
    bool with_pictures{false};
    /// The answer of a call that runs no command: the arguments do not fit the tool.
    json::Value refusal;
};

/** A tool call from when it is read until its answer is written or given up. */
struct Call {
    Request request;
    Plan plan;
    Command command;
    bool started{false};
    /// The client no longer wants the answer.
    bool cancelled{false};
};

class Server {
public:
    Server(std::string program, std::string default_project)
        : program_(std::move(program)), default_project_(std::move(default_project)) {}

    int serve() {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.find_first_not_of(" \t\r") == std::string::npos) {
                continue;
            }
            const json::LoadResult message = json::parse_document(line);
            if (!message) {
                refuse("null", kParseError, "Not JSON: " + message.error->message + ".");
            } else {
                handle(message.document->root, line);
            }
        }
        // The client is gone, and with it everybody who would read an answer.
        std::unique_lock<std::mutex> lock(calls_mutex_);
        while (!calls_.empty()) {
            give_up(calls_.begin());
        }
        calls_done_.wait(lock, [&] { return running_ == 0U; });
        return 0;
    }

private:
    /// The calls whose command can still be stopped, by the id of the request.
    using Calls = std::map<std::string, std::shared_ptr<Call>>;

    /// @param id The id of the request as JSON text, or `null`.
    /// @param kind `result` or `error`.
    void write(const std::string& id, std::string_view kind, const json::Value& value) {
        const std::string line = "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"" + std::string(kind) +
            "\":" + json::serialize_compact(value) + "}";
        const std::lock_guard<std::mutex> lock(output_mutex_);
        std::cout << line << '\n' << std::flush;
    }

    /// @param cacheable Whether the method is one whose answer a client may keep. 2026-07-28
    ///        wants to hear for how long: not at all, the next server may be another build.
    void answer(const Request& request, json::Value::Object result, bool cacheable = false) {
        if (request.modern) {
            result.emplace("resultType", text_value("complete"));
            result.emplace("_meta", object_value({{std::string(kServerInfoKey), server_info()}}));
        }
        if (request.modern && cacheable) {
            result.emplace("ttlMs", json::Value(0.0, {}));
            result.emplace("cacheScope", text_value("private"));
        }
        write(request.id, "result", object_value(std::move(result)));
    }

    void refuse(const std::string& id, int code, std::string_view message, json::Value data = {}) {
        json::Value::Object error{
            {"code", json::Value(static_cast<double>(code), {})},
            {"message", text_value(message)}};
        if (!data.is_null()) {
            error.emplace("data", std::move(data));
        }
        write(id, "error", object_value(std::move(error)));
    }

    /// The id of a request as the client wrote it. A number keeps every digit that way: the
    /// JSON writer of the runtime prints fifteen.
    static std::string id_text(const json::Value& id, std::string_view line) {
        if (!id.is_number()) {
            return json::serialize_compact(id);
        }
        const std::string_view text = line.substr(id.location().offset);
        return std::string(text.substr(0U, text.find_first_not_of("+-.0123456789Ee")));
    }

    /// @param line The text that `message` was read from.
    void handle(const json::Value& message, std::string_view line) {
        const json::Value* method = json::find_member(message, "method");
        const json::Value* id = json::find_member(message, "id");
        const json::Value* params = json::find_member(message, "params");
        if (method == nullptr && (json::find_member(message, "result") != nullptr ||
                                  json::find_member(message, "error") != nullptr)) {
            return; // An answer, and this server asks nothing.
        }
        const bool has_id = id != nullptr && (id->is_string() || id->is_number());
        if (method == nullptr || !method->is_string() || (id != nullptr && !has_id)) {
            refuse(
                has_id ? id_text(*id, line) : "null",
                kInvalidRequest,
                "A message is one JSON object with a method, which is text. The id of a request "
                "is text or a number.");
            return;
        }
        if (id == nullptr) {
            const json::Value* cancelled = member(params, "requestId");
            if (method->as_string() == "notifications/cancelled" && cancelled != nullptr) {
                cancel(id_text(*cancelled, line));
            }
            return;
        }

        Request request{id_text(*id, line)};
        const json::Value* meta = member(params, "_meta");
        const json::Value* version = member(meta, kVersionKey);
        const json::Value* capabilities = member(meta, kCapabilitiesKey);
        request.modern = version != nullptr || method->as_string() == "server/discover";
        if (request.modern && (version == nullptr || !version->is_string())) {
            refuse(
                request.id,
                kInvalidParams,
                "_meta must hold the protocol version as text: " + std::string(kVersionKey) + ".");
        } else if (request.modern && version->as_string() != kModernVersion) {
            refuse(
                request.id,
                kUnsupportedVersion,
                "Unsupported protocol version",
                object_value({{"supported", supported_versions()}, {"requested", *version}}));
        } else if (request.modern && (capabilities == nullptr || !capabilities->is_object())) {
            refuse(
                request.id,
                kInvalidParams,
                "_meta must hold the client's capabilities as an object: " +
                    std::string(kCapabilitiesKey) + ".");
        } else {
            respond(request, method->as_string(), params);
        }
    }

    void respond(const Request& request, const std::string& method, const json::Value* params) {
        const json::Value capabilities = object_value({{"tools", object_value({})}});
        if (method == "initialize") {
            const json::Value* version = member(params, "protocolVersion");
            answer(
                request,
                {{"protocolVersion",
                  text_value(handshake_version(
                      version != nullptr && version->is_string() ? version->as_string()
                                                                 : std::string()))},
                 {"capabilities", capabilities},
                 {"serverInfo", server_info()},
                 {"instructions", text_value(instructions())}});
        } else if (method == "server/discover") {
            answer(
                request,
                {{"supportedVersions", supported_versions()},
                 {"capabilities", capabilities},
                 {"instructions", text_value(instructions())}},
                true);
        } else if (method == "ping") {
            answer(request, {});
        } else if (method == "tools/list") {
            answer(request, {{"tools", tool_list()}}, true);
        } else if (method == "tools/call") {
            call_tool(request, params);
        } else {
            refuse(request.id, kMethodNotFound, "Method not found: " + method);
        }
    }

    std::string instructions() const {
        return std::string(kInstructions) +
            (default_project_.empty()
                 ? std::string()
                 : " Without `project` the tools work on " + default_project_ + ".");
    }

    /// The tools as `tools/list` gives them.
    json::Value tool_list() const {
        json::Value tools = parsed(kTools);
        for (json::Value& tool : tools.as_array()) {
            const std::string& name = json::find_member(tool, "name")->as_string();
            if (name == "marrow_help") {
                continue;
            }
            json::Value::Object& schema = tool.as_object().at("inputSchema").as_object();
            json::Value::Object& properties = schema.at("properties").as_object();
            if (name == "marrow_render") {
                properties = json::find_member(*command_help("render"), "args")
                                 ->as_object()
                                 .at("properties")
                                 .as_object();
                properties.emplace(
                    "attach",
                    parsed(R"json({"type":"boolean","default":true,"description":"Return the pictures themselves after the answer. With false the answer only names the files: for a client that takes no pictures."})json"));
            }
            properties.emplace(
                "project",
                object_value(
                    {{"type", text_value("string")},
                     {"description",
                      text_value(
                          "The .marrow file: an absolute path, or one relative to the directory "
                          "the server was started in." +
                          (default_project_.empty()
                               ? std::string()
                               : " Default: " + default_project_ + "."))}}));
            properties.emplace(
                "lock_wait",
                parsed(R"json({"type":"number","minimum":0,"maximum":86400,"description":"Seconds to wait for another edit of the project and for a busy editor: the command's --lock-wait. Default 30."})json"));
            if (default_project_.empty()) {
                json::Value& required =
                    schema.emplace("required", json::Value(json::Value::Array{}, {})).first->second;
                required.as_array().push_back(text_value("project"));
            }
        }
        return tools;
    }

    static json::Value text_block(std::string_view text) {
        return object_value({{"type", text_value("text")}, {"text", text_value(text)}});
    }

    /// @param more The blocks after the text.
    static json::Value::Object tool_result(
        std::string_view text,
        bool is_error,
        json::Value::Array more = {}) {
        more.insert(more.begin(), text_block(text));
        return {{"content", json::Value(std::move(more), {})},
                {"isError", json::Value(is_error, {})}};
    }

    /// An answer in the shape of the command's own, for a call that got none from a command.
    static json::Value failure(
        std::string_view op,
        std::string error_code,
        std::string message) {
        editor::AgentDispatchResult result;
        result.op = std::string(op);
        result.message = std::move(message);
        result.error_code = std::move(error_code);
        return editor::AgentCommandDispatcher::result_to_json(std::move(result));
    }

    static Plan refused(std::string_view op, std::string message) {
        Plan plan;
        plan.refusal = failure(op, "usage", std::move(message));
        return plan;
    }

    /// Turns the arguments of a tool into a command line.
    Plan plan_of(const std::string& tool, const json::Value& schema, json::Value arguments) const {
        if (tool != "marrow_edit" && json::find_member(arguments, "dry_run") != nullptr) {
            return refused(tool, tool + " takes no dry_run: only marrow_edit writes.");
        }
        if (std::string problem = value_problem(arguments, schema, tool); !problem.empty()) {
            return refused(tool, std::move(problem));
        }
        json::Value::Object& given = arguments.as_object();
        for (const auto& [name, value] : given) {
            // An argument of a command line would end there and name something else.
            if (value.is_string() && value.as_string().find('\0') != std::string::npos) {
                return refused(tool, name + " holds a NUL character.");
            }
        }
        const auto take = [&](std::string_view name) -> std::optional<json::Value> {
            const auto found = given.find(name);
            if (found == given.end()) {
                return std::nullopt;
            }
            json::Value value = std::move(found->second);
            given.erase(found);
            return value;
        };
        Plan plan;
        if (tool == "marrow_help") {
            plan.arguments = {"help"};
            if (const auto operation = take("operation"); operation.has_value()) {
                plan.arguments.push_back(operation->as_string());
            }
            return plan;
        }

        const std::optional<json::Value> project = take("project");
        const std::optional<json::Value> lock_wait = take("lock_wait");
        const std::optional<json::Value> dry_run = take("dry_run");
        std::string op = "render";
        json::Value args = object_value({});
        if (tool == "marrow_render") {
            const std::optional<json::Value> attach = take("attach");
            plan.with_pictures = !attach.has_value() || attach->as_boolean();
            args = std::move(arguments);
        } else {
            op = take("op")->as_string();
            if (std::optional<json::Value> given_args = take("args"); given_args.has_value()) {
                args = std::move(*given_args);
            }
            if (json::find_member(args, "dry_run") != nullptr) {
                return refused(
                    op, "dry_run is an argument of " + tool + " itself, beside op and args.");
            }
            if (op == "render" || op == "help") {
                return refused(op, op + " has a tool of its own: marrow_" + op + ".");
            }
            // `marrow run` reads the arguments of a batch from a file.
            op = op == "run" ? "batch" : op;
            const std::optional<json::Value> help = command_help(op);
            if (!help.has_value()) {
                // The command says that there is no such operation. On its own `op` could be
                // another word that starts a command line, such as mcp.
                plan.arguments = {"help", op};
                return plan;
            }
            const bool edits = json::find_member(*help, "mutating")->as_boolean();
            if (edits != (tool == "marrow_edit")) {
                return refused(
                    op,
                    edits ? op + " changes the project: call it with marrow_edit."
                          : op + " changes nothing: call it with marrow_read.");
            }
        }
        if (!project.has_value() && default_project_.empty()) {
            return refused(op, tool + " needs project: the server was started without one.");
        }
        plan.arguments = {
            op, project.has_value() ? project->as_string() : default_project_, "--args", "-"};
        if (dry_run.has_value() && dry_run->as_boolean()) {
            plan.arguments.push_back("--dry-run");
        }
        if (lock_wait.has_value()) {
            plan.arguments.push_back("--lock-wait");
            plan.arguments.push_back(json::serialize_compact(*lock_wait));
        }
        plan.input = json::serialize_compact(args);
        return plan;
    }

    void call_tool(const Request& request, const json::Value* params) {
        const json::Value* name = member(params, "name");
        const std::string tool =
            name != nullptr && name->is_string() ? name->as_string() : std::string("(none)");
        const json::Value tools = tool_list();
        const json::Value::Array& all = tools.as_array();
        const auto found = std::find_if(all.begin(), all.end(), [&](const json::Value& entry) {
            return json::find_member(entry, "name")->as_string() == tool;
        });
        if (found == all.end()) {
            refuse(request.id, kInvalidParams, "Unknown tool: " + tool);
            return;
        }
        const json::Value* arguments = member(params, "arguments");
        const auto call = std::make_shared<Call>();
        call->request = request;
        call->plan = plan_of(
            tool,
            *json::find_member(*found, "inputSchema"),
            arguments != nullptr && !arguments->is_null() ? *arguments : object_value({}));
        if (call->plan.arguments.empty()) {
            answer(request, tool_result(json::serialize_compact(call->plan.refusal), true));
            return;
        }

        bool is_new = false;
        {
            const std::lock_guard<std::mutex> lock(calls_mutex_);
            is_new = calls_.emplace(request.id, call).second;
            running_ += is_new ? 1U : 0U;
        }
        if (!is_new) {
            // Under one id neither of the two could be cancelled.
            refuse(request.id, kInvalidRequest, "A call with this id still runs.");
            return;
        }
        try {
            std::thread([this, call] {
                try {
                    run(*call);
                } catch (const std::exception& error) {
                    // Beyond this thread it would end the server and every other call.
                    fail(*call, no_answer(error.what()));
                }
                // Told with the lock held: `serve` ends, and this object with it, once it reads 0.
                const std::lock_guard<std::mutex> lock(calls_mutex_);
                --running_;
                calls_done_.notify_all();
            }).detach();
        } catch (const std::system_error& error) {
            {
                const std::lock_guard<std::mutex> lock(calls_mutex_);
                calls_.erase(request.id);
                --running_;
            }
            fail(*call, not_started(error.what()));
        }
    }

    static std::string not_started(const std::string& reason) {
        return "marrow could not be started: " + reason + ". Nothing was done; try again.";
    }

    static std::string no_answer(const std::string& reason) {
        return "marrow gave no answer: " + reason +
            ". Read the project again before you repeat an edit.";
    }

    /// Answers a call that got no answer from its command.
    void fail(const Call& call, std::string message) {
        const json::Value answered =
            failure(call.plan.arguments.front(), "internal_error", std::move(message));
        answer(call.request, tool_result(json::serialize_compact(answered), true));
    }

    /// Runs the command of a call and answers it. In a thread of its own.
    void run(Call& call) {
        std::string start_error;
        {
            const std::lock_guard<std::mutex> lock(calls_mutex_);
            if (!call.cancelled) {
                std::vector<std::string> arguments{program_};
                arguments.insert(
                    arguments.end(), call.plan.arguments.begin(), call.plan.arguments.end());
                start_error = call.command.start(arguments);
                call.started = start_error.empty();
            }
        }
        std::string output =
            call.started ? call.command.exchange(call.plan.input) : std::string();
        {
            const std::lock_guard<std::mutex> lock(calls_mutex_);
            if (!call.cancelled) {
                // From here on nobody stops the command: its process may be gone.
                calls_.erase(call.request.id);
            }
        }
        const int exit_code = call.started ? call.command.wait() : -1;
        if (call.cancelled) {
            return;
        }
        if (!call.started) {
            fail(call, not_started(start_error));
            return;
        }
        if (output.empty() || output.back() != '\n') {
            fail(
                call,
                no_answer(
                    exit_code < 0 ? "it crashed or was stopped"
                                  : "it ended with exit code " + std::to_string(exit_code)));
            return;
        }
        output.erase(output.find_last_not_of("\r\n") + 1U);
        json::Value::Array pictures;
        if (call.plan.with_pictures && exit_code == 0) {
            pictures = picture_blocks(output);
        }
        answer(
            call.request, tool_result(valid_utf8(output), exit_code != 0, std::move(pictures)));
    }

    /// The pictures that the answer of `render` names, the sheet alone when there is one, as many
    /// as fit into one answer. Then a line about the others.
    static json::Value::Array picture_blocks(const std::string& render_answer) {
        const json::Value root = parsed(render_answer);
        const json::Value& drawn = *json::find_member(root, "scene_delta");
        std::vector<std::string> paths;
        if (const json::Value* sheet = json::find_member(drawn, "sheet"); sheet != nullptr) {
            paths.push_back(json::find_member(*sheet, "path")->as_string());
        } else {
            for (const json::Value& image : json::find_member(drawn, "images")->as_array()) {
                paths.push_back(json::find_member(image, "path")->as_string());
            }
        }
        json::Value::Array blocks;
        std::size_t total = 0U;
        for (const std::string& path : paths) {
            std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
            const std::string bytes{
                std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            total += bytes.size();
            if (bytes.empty() || total > kAttachedImageBytes) {
                break;
            }
            blocks.push_back(object_value(
                {{"type", text_value("image")},
                 {"mimeType", text_value("image/png")},
                 {"data", text_value(base64(bytes))}}));
        }
        if (blocks.size() < paths.size()) {
            blocks.push_back(text_block(
                std::to_string(blocks.size()) + " of " + std::to_string(paths.size()) +
                " pictures follow, the others are only in the files named above. One answer takes "
                "700 kB of them: a smaller size, fewer times or sheet=true gives them all."));
        }
        return blocks;
    }

    void cancel(const std::string& id) {
        const std::lock_guard<std::mutex> lock(calls_mutex_);
        if (const auto entry = calls_.find(id); entry != calls_.end()) {
            give_up(entry);
        }
    }

    /// Stops the command of a call, which then gets no answer. With `calls_mutex_` held.
    void give_up(Calls::iterator entry) {
        Call& call = *entry->second;
        call.cancelled = true;
        if (call.started) {
            call.command.stop();
        }
        calls_.erase(entry);
    }

    const std::string program_;
    const std::string default_project_;
    std::mutex output_mutex_;
    /// Guards the members below, and `started` and `cancelled` of the calls in `calls_`.
    std::mutex calls_mutex_;
    Calls calls_;
    /// The threads that work on a call.
    std::size_t running_{0U};
    std::condition_variable calls_done_;
};

} // namespace

int run_mcp_server(const std::vector<std::string>& arguments) {
    if (arguments.size() > 2U || (arguments.size() == 2U && arguments[1].rfind("--", 0U) == 0U)) {
        std::cerr << "marrow mcp takes at most the path of a project: "
                     "marrow mcp [<project.marrow>]\n";
        return 2;
    }
    std::string project;
    if (arguments.size() == 2U) {
        // For the client: it does not know where the server was started.
        std::error_code ignored;
        project = std::filesystem::absolute(arguments[1], ignored).u8string();
    }
    // Reading a message would otherwise wait until the answer that is being written has gone out.
    std::cin.tie(nullptr);
#if defined(_WIN32)
    // A message ends with one line feed, and text mode would write two characters for it.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#else
    // A command that ended before it read its input, or a client that left, fails the write.
    std::signal(SIGPIPE, SIG_IGN);
    // A client that ignores it hands that on, and the system then keeps no exit codes.
    std::signal(SIGCHLD, SIG_DFL);
#endif
    return Server(own_path(), std::move(project)).serve();
}

} // namespace marrow::cli
