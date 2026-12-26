#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "../editor/project_live.hpp"
#include "../editor/project_lock.hpp"
#include "marrow/runtime/json.hpp"

namespace {

namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
namespace live = marrow::editor::live;
using marrow::editor::detail::LockMode;
using marrow::editor::detail::LockOutcome;
using marrow::editor::detail::try_lock_file;
using std::chrono::milliseconds;

constexpr milliseconds kLong(20000);
const char* current_test = "";

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void write(const fs::path& path, std::string_view text = {}) {
    std::ofstream output(path, std::ios::binary);
    output << text;
    require(static_cast<bool>(output), "cannot write " + path.string());
}

std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/// A temporary directory with a project file in it.
struct Folder {
    fs::path path;
    fs::path project;
    live::Paths paths;

    Folder() {
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        static int count = 0;
        path = fs::temp_directory_path() /
            ("marrow-live-" + std::to_string(now) + "-" + std::to_string(++count));
        require(fs::create_directory(path), "cannot create " + path.string());
        project = path / "hero.marrow";
        write(project, "{}");
        paths = live::paths_for(project);
    }
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    std::set<std::string> live_files() const { return names(paths.live_folder); }

    static std::set<std::string> names(const fs::path& directory) {
        std::set<std::string> result;
        for (const auto& entry : fs::recursive_directory_iterator(directory)) {
            result.insert(entry.path().filename().string());
        }
        return result;
    }
};

struct Serving : Folder {
    live::Server server;

    Serving() { start(); }
    void start() {
        std::string why;
        require(server.start(project, &why) == live::Start::Serving, "not serving: " + why);
    }
};

json::Value answer_ok(std::string text = {}) {
    return json::Value(
        json::Value::Object{
            {"ok", json::Value(true, {})}, {"text", json::Value(std::move(text), {})}},
        {});
}

json::Value answer_empty(const json::Value&) { return answer_ok(); }

json::Value unexpected(const json::Value&) {
    throw std::runtime_error("the handler was called");
}

const std::string& code_of(const json::Value& answer) {
    static const std::string none;
    const json::Value* code = json::find_member(answer, "code");
    return code != nullptr ? code->as_string() : none;
}

using FutureReply = std::future<live::Reply>;

FutureReply ask(live::Client& client, std::string kind, milliseconds wait) {
    return std::async(std::launch::async, [&client, kind = std::move(kind), wait] {
        return client.request(kind, {{"base", json::Value("b", {})}}, wait);
    });
}

bool ready(const FutureReply& reply, milliseconds wait = milliseconds(1)) {
    return reply.wait_for(wait) == std::future_status::ready;
}

/// The next request, once the client on its thread has published it.
live::Pending next_request(live::Server& server) {
    for (int attempt = 0; attempt < 5000; ++attempt) {
        if (const auto requests = server.pending(); !requests.empty()) {
            return requests.front();
        }
        std::this_thread::sleep_for(milliseconds(1));
    }
    throw std::runtime_error("no request arrived");
}

live::Reply get(FutureReply& reply) {
    if (!ready(reply, kLong / 2)) {
        // Leaving the test would wait for the thread for ever.
        std::cout << std::flush;
        std::cerr << "FAIL " << current_test << ": the command still waits" << std::endl;
        std::_Exit(1);
    }
    return reply.get();
}

bool make_link(const fs::path& target, const fs::path& link) {
    std::error_code error;
    fs::create_directory_symlink(target, link, error);
    if (error) {
        std::cout << "SKIP links: " << error.message() << '\n';
    }
    return !error;
}

void locks() {
    const Folder folder;
    const fs::path path = folder.path / "a.lock";
    const auto outcome = [&](LockMode mode, bool create) {
        return try_lock_file(path, mode, create).outcome;
    };
    require(outcome(LockMode::Shared, false) == LockOutcome::Absent, "a missing file is absent");
    require(!fs::exists(path), "looking does not create the file");
    {
        const auto holder = try_lock_file(path, LockMode::Exclusive, true);
        require(holder.outcome == LockOutcome::Held && holder.lock, "a new file can be locked");
        require(outcome(LockMode::Shared, false) == LockOutcome::Busy, "nobody can share it");
    }
    {
        const auto holder = try_lock_file(path, LockMode::Shared, false);
        require(holder.outcome == LockOutcome::Held, "the lock is free without its holder");
        require(outcome(LockMode::Shared, false) == LockOutcome::Held, "two can share");
        require(outcome(LockMode::Exclusive, true) == LockOutcome::Busy, "nobody has it alone");
    }
    const auto require_failed = [](const fs::path& path) {
        for (const bool create : {false, true}) {
            const auto failed = try_lock_file(path, LockMode::Shared, create);
            require(
                failed.outcome == LockOutcome::Failed && !failed.error.empty(),
                path.filename().string() + " cannot be locked");
        }
    };
    require(
        try_lock_file(folder.path / "none" / "a.lock", LockMode::Exclusive, true).outcome ==
            LockOutcome::Failed,
        "a file that cannot be made is an error");
    fs::create_directory(folder.path / "directory");
    require_failed(folder.path / "directory");
    if (make_link(path, folder.path / "link")) {
        require_failed(folder.path / "link");
    }
#if !defined(_WIN32)
    require(::mkfifo((folder.path / "pipe").c_str(), 0600) == 0, "cannot make a pipe");
    require_failed(folder.path / "pipe");
#endif
}

void no_editor() {
    const Folder folder;
    const auto look = [&] {
        const auto before = Folder::names(folder.path);
        const live::Client client = live::Client::connect(folder.project);
        require(!client.live() && client.error().empty(), "nobody serves");
        require(Folder::names(folder.path) == before, "looking leaves nothing behind");
    };
    look();
    fs::create_directories(folder.paths.live_folder);
    look();
    write(folder.paths.presence_lock);
    look();
}

void round_trip() {
    Serving editor;
    fs::permissions(editor.project, fs::perms::owner_read | fs::perms::owner_write);
    const fs::perms permissions = fs::status(editor.project).permissions();
    const live::Client other = live::Client::connect(editor.project);
    const auto of_the_other = editor.live_files();
    std::optional<live::Client> client(live::Client::connect(editor.project));
    require(client->live(), "the editor is found");
    const auto locks = editor.live_files();
    require(locks.size() == 2U, "each command has one file");

    const std::string text = "line\n\"\\\t\u00e9";
    FutureReply waiting = ask(*client, "snapshot", kLong);
    const live::Pending request = next_request(editor.server);
    require(request.kind == "snapshot", "the kind is known before the request is read");
    json::Value message;
    fs::perms message_permissions{};
    const bool served = editor.server.serve(request, [&](const json::Value& received) {
        message = received;
        message_permissions =
            fs::status(editor.paths.live_folder / (request.name + ".snapshot.claimed.json"))
                .permissions();
        return answer_ok(text);
    });
    const live::Reply reply = get(waiting);
    require(served, "the request is served");
    require(json::find_member(message, "base")->as_string() == "b", "the body arrives");
    require(message_permissions == permissions, "a request is as private as the project");
    require(reply.status == live::Status::Answered, "the answer arrives");
    require(json::find_member(reply.answer, "text")->as_string() == text, "unchanged");
    require(editor.live_files() == locks, "request and answer are gone");
    require(editor.server.pending().empty(), "the request is served once");
    client.reset();
    require(editor.live_files() == of_the_other, "the command removes its own files only");
}

void busy() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    FutureReply waiting = ask(client, "commit", milliseconds(100));
    const live::Pending listed = next_request(editor.server);
    const live::Reply reply = get(waiting);
    require(reply.status == live::Status::Busy && !reply.claimed, "nobody took the request");
    require(!editor.server.serve(listed, unexpected), "a withdrawn request is not served");
    require(editor.server.pending().empty(), "nor is it found again");
}

void claim_wins() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    FutureReply waiting = ask(client, "commit", milliseconds(100));
    std::string points;
    bool gave_up = false;
    editor.server.probe = [&](std::string_view point, std::string_view kind) {
        points += std::string(point) + " " + std::string(kind) + ";";
        gave_up = gave_up || ready(waiting, milliseconds(200));
    };
    editor.server.serve(next_request(editor.server), answer_empty);
    require(get(waiting).status == live::Status::Answered, "the answer arrives after the wait");
    require(!gave_up, "a claimed request is waited for");
    require(points == "claimed commit;handled commit;", points);
}

void editor_leaves_before_the_claim() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    FutureReply waiting = ask(client, "commit", kLong);
    next_request(editor.server);
    editor.server.stop();
    const live::Reply reply = get(waiting);
    require(reply.status == live::Status::EditorGone && !reply.claimed, "nothing was taken");
}

void editor_leaves_after_the_claim() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    const auto claim = [&] {
        const live::Pending request = next_request(editor.server);
        const fs::path stem = editor.paths.live_folder / (request.name + ".commit");
        fs::rename(stem.string() + ".request.json", stem.string() + ".claimed.json");
        return fs::path(stem.string() + ".claimed.json");
    };
    const auto require_claimed = [](FutureReply& waiting) {
        const live::Reply reply = get(waiting);
        require(reply.status == live::Status::EditorGone && reply.claimed, "it was taken");
    };

    FutureReply waiting = ask(client, "commit", kLong);
    const fs::path left = claim();
    editor.server.stop();
    require_claimed(waiting);
    require(fs::exists(left), "a crashed editor leaves the claimed request");
    editor.start();
    require(editor.server.pending().empty() && !fs::exists(left), "the next one removes it");

    // An editor that crashed and came back between two looks at the lock.
    waiting = ask(client, "commit", kLong);
    fs::remove(claim());
    require_claimed(waiting);
}

void dead_commands() {
    Serving editor;
    const fs::path& folder = editor.paths.live_folder;
    write(folder / "11-0000000a.lock");
    write(folder / "11-0000000a.1.commit.request.json", R"({"v":1,"kind":"commit"})");
    write(folder / "11-0000000a.2.answer.json", "{}");
    write(folder / "11-0000000a.3.save.request.json.tmp");
    write(folder / "12-0000000b.1.commit.request.json", R"({"v":1,"kind":"commit"})");
    require(editor.server.pending().empty(), "requests of dead commands are not served");
    require(editor.live_files().empty(), "and all their files are gone");

    const live::Client client = live::Client::connect(editor.project);
    const auto of_the_living = editor.live_files();
    write(folder / "11-0000000a.lock");
    editor.server.pending();
    require(
        editor.live_files().count("11-0000000a.lock") == 1U,
        "a command that is about to lock its file keeps it");
    editor.start();
    require(editor.live_files() == of_the_living, "a start drops the locks of the dead only");
}

void two_editors() {
    Serving first;
    live::Server second;
    std::string why;
    require(second.start(first.project, &why) == live::Start::HeldByOther, "one editor serves");
    require(why == "Another editor has this project open.", why);
    require(!second.serving() && second.home().empty(), "the other does not");
    require(first.server.home() == first.project, "home is the project");
    first.server.stop();
    require(second.start(first.project, &why) == live::Start::Serving, "until the first stops");
}

void other_builds() {
    Serving editor;
    const fs::path& folder = editor.paths.live_folder;
    const auto lock = try_lock_file(folder / "11-0000000a.lock", LockMode::Exclusive, true);
    write(folder / "11-0000000a.1.commit.request.json", R"({"v":2,"kind":"commit"})");
    write(folder / "11-0000000a.2.commit.request.json", "{");
    write(folder / "11-0000000a.3.undo.request.json", R"({"v":1,"kind":"undo"})");
    write(folder / "11-0000000a.4.save.request.json", R"({"v":1,"kind":"commit"})");
    write(folder / "11-0000000a.5.save.request.json", "[]");
    const auto requests = editor.server.pending();
    require(requests.size() == 5U, "all are answered");
    for (const live::Pending& request : requests) {
        require(editor.server.serve(request, unexpected), "it is claimed");
        const auto answer =
            json::parse_document(read(folder / (request.name + ".answer.json")));
        require(
            answer && code_of(answer.document->root) == "version_mismatch",
            request.name + " is refused");
    }

    live::Client client = live::Client::connect(editor.project);
    for (const std::string_view text : {R"({"v":2,"ok":true})", "{", "[]"}) {
        FutureReply waiting = ask(client, "snapshot", kLong);
        const std::string name = next_request(editor.server).name;
        write(folder / "answer", text);
        fs::rename(folder / "answer", folder / (name + ".answer.json"));
        require(code_of(get(waiting).answer) == "version_mismatch", "the command says the same");
        fs::remove(folder / (name + ".snapshot.request.json"));
    }
}

void tokens() {
    require(live::token("marrow") == live::token(std::string("marrow")), "equal texts");
    require(live::token("marrow") != live::token("marroW"), "one byte differs");
    // The published FNV-1a 64 values.
    require(live::token("") == "0-cbf29ce484222325", live::token(""));
    require(live::token("foobar") == "6-85944171f73967e8", live::token("foobar"));
}

void names() {
    for (const char* name : {
             "7-0123abcd.lock", "7-0123abcd.1.commit.request.json",
             "1234567890-0123abcd.123456789.snapshot.request.json.tmp",
             "7-0123abcd.1.save.claimed.json", "7-0123abcd.1.answer.json",
             "7-0123abcd.1.answer.json.tmp", "7-0123abcd.1.withdrawn"}) {
        require(live::protocol_name(name), std::string(name) + " is a name of the protocol");
    }
    for (const char* name : {
             "", "70123abcd.lock", "7-0123abc.lock", "7-0123abcde.lock", "7-0123ABCD.lock",
             "12345678901-0123abcd.lock", "7-0123abcd..answer.json",
             "7-0123abcd.1234567890.answer.json", "7-0123abcd.1.commit2.request.json",
             "7-0123abcd.1.abcdefghijklmnopq.request.json", "7-0123abcd.1.commit.claimed.json.tmp",
             "7-0123abcd.lock.txt", "7-0123abcd.keep", "notes.tmp", "x.lock"}) {
        require(!live::protocol_name(name), std::string(name) + " is not");
    }
}

void foreign_files_stay() {
    Serving editor;
    editor.server.stop();
    const fs::path& folder = editor.paths.live_folder;
    write(editor.path / "letter.txt", "mine");
    if (!make_link(editor.path / "letter.txt", folder / "9-0123abcd.1.answer.json")) {
        return;
    }
    fs::create_directory(folder / "8-0123abcd.1.snapshot.request.json");
    for (const char* name : {
             "notes.txt", "x.request.json", "7-0123abcd.1.commit.request.json.bak",
             "7-0123ABCD.1.commit.request.json", "5-0123abcd.keep"}) {
        write(folder / name);
    }
    const auto before = Folder::names(editor.path);
    write(folder / "5-0123abcd.lock");
    write(folder / "5-0123abcd.1.commit.request.json", R"({"v":1,"kind":"commit"})");
    editor.start();
    require(editor.server.pending().empty(), "nothing here is a request to serve");
    {
        live::Client client = live::Client::connect(editor.project);
        FutureReply waiting = ask(client, "snapshot", kLong);
        editor.server.serve(next_request(editor.server), answer_empty);
        require(get(waiting).status == live::Status::Answered, "commands are served beside them");
    }
    require(Folder::names(editor.path) == before, "only what the dead command left is gone");
    require(read(editor.path / "letter.txt") == "mine", "a link is not followed");
}

void links_are_not_served() {
    const Folder folder;
    const fs::path elsewhere = folder.path / "elsewhere";
    fs::create_directory(elsewhere);
    for (const char* name : {"notes.tmp", "x.lock", "1-00000000.1.commit.request.json"}) {
        write(elsewhere / name);
    }
    const auto before = Folder::names(elsewhere);
    const auto require_refused = [&](const std::string& reason) {
        live::Server server;
        std::string why;
        require(server.start(folder.project, &why) == live::Start::Unavailable, "not served");
        require(why.find(reason) != std::string::npos, why);
        require(!server.serving() && server.pending().empty(), "nothing is looked at");
        require(Folder::names(elsewhere) == before, "nothing behind the link changed");
    };
    fs::create_directory(folder.paths.directory);
    if (!make_link(elsewhere, folder.paths.live_folder)) {
        return;
    }
    require_refused("hero.marrow.live is a link or a file");
    fs::remove(folder.paths.live_folder);
    make_link(elsewhere / "x.lock", folder.paths.presence_lock);
    require_refused("not a regular file");
    fs::remove_all(folder.paths.directory);
    make_link(elsewhere, folder.paths.directory);
    require_refused(".marrow-backups is a link or a file");

    // The editor behind this link has another project of the same name.
    Serving other;
    fs::remove(folder.paths.directory);
    make_link(other.paths.directory, folder.paths.directory);
    require(live::Client::connect(other.project).live(), "the other project is served");
    require(!live::Client::connect(folder.project).live(), "this one is not");
}

void folder_goes_away() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    FutureReply waiting = ask(client, "commit", kLong);
    next_request(editor.server);
    fs::remove_all(editor.paths.directory);
    require(editor.server.pending().empty() && !editor.server.serving(), "it stops serving");
    require(get(waiting).status == live::Status::EditorGone, "the command does not hang");

    editor.start();
    live::Client next = live::Client::connect(editor.project);
    waiting = ask(next, "snapshot", kLong);
    editor.server.serve(next_request(editor.server), answer_empty);
    require(get(waiting).status == live::Status::Answered, "a new start works again");
}

/// Whether nobody can write in `folder` now. Some users can write anywhere.
bool make_unwritable(const fs::path& folder) {
    fs::permissions(folder, fs::perms::owner_write, fs::perm_options::remove);
    std::error_code error;
    fs::create_directory(folder / "probe", error);
    if (!error) {
        std::cout << "SKIP unwritable folder: the system lets this user write anyway\n";
    }
    return static_cast<bool>(error);
}

void make_writable(const fs::path& folder) {
    fs::permissions(folder, fs::perms::owner_write, fs::perm_options::add);
}

void unwritable_folder() {
    Serving editor;
    if (!make_unwritable(editor.paths.live_folder)) {
        return;
    }
    const live::Client client = live::Client::connect(editor.project);
    make_writable(editor.paths.live_folder);
    require(!client.live() && !client.error().empty(), "an editor out of reach is an error");
}

void lock_file_replaced() {
    Serving editor;
    const fs::path& lock = editor.paths.presence_lock;
    const auto require_noticed = [&](const std::string& how) {
        require(!live::Client::connect(editor.project).live(), "commands miss it, " + how);
        require(editor.server.pending().empty() && !editor.server.serving(), "notices, " + how);
        editor.start();
        live::Client client = live::Client::connect(editor.project);
        FutureReply waiting = ask(client, "snapshot", kLong);
        editor.server.serve(next_request(editor.server), answer_empty);
        require(get(waiting).status == live::Status::Answered, "serves again, " + how);
    };
    fs::remove(lock);
    require_noticed("deleted");
    write(editor.path / "copy");
    fs::rename(editor.path / "copy", lock);
    require_noticed("replaced");
    fs::rename(editor.paths.directory, editor.path / "old");
    fs::copy(editor.path / "old", editor.paths.directory, fs::copy_options::recursive);
    require_noticed("with its directory");

    std::error_code no_links;
    fs::rename(lock, editor.path / "moved");
    fs::create_symlink(editor.path / "moved", lock, no_links);
    if (!no_links) {
        require(editor.server.pending().empty() && editor.server.serving(), "a link to it is it");
    }

    fs::remove(lock);
    live::Server other;
    std::string why;
    require(other.start(editor.project, &why) == live::Start::Serving, why);
    require(editor.server.pending().empty() && !editor.server.serving(), "the first stops");
    require(
        editor.server.start(editor.project, &why) == live::Start::HeldByOther,
        "and leaves the project to the other one");
}

/// The folder can no longer be written when the command wants its request back.
void stuck_request() {
    for (const bool editor_lives : {true, false}) {
        Serving editor;
        const fs::path& folder = editor.paths.live_folder;
        live::Client client = live::Client::connect(editor.project);
        FutureReply waiting = ask(client, "commit", editor_lives ? milliseconds(50) : kLong);
        const live::Pending listed = next_request(editor.server);
        if (!make_unwritable(folder)) {
            return;
        }
        if (!editor_lives) {
            editor.server.stop();
        }
        const bool ended = ready(waiting, milliseconds(10000));
        make_writable(folder);
        require(ended, "the command ends");
        const live::Reply reply = get(waiting);
        require(reply.status == live::Status::EditorGone && !reply.claimed, "nothing was done");
        require(client.error().empty() != editor_lives, "a living editor is out of reach");

        const fs::path left = folder / (listed.name + "." + listed.kind + ".request.json");
        require(fs::exists(left), "the request is still there");
        if (!editor_lives) {
            editor.start();
        }
        require(!editor.server.serve(listed, unexpected), "and will never be handled");
        require(editor.server.pending().empty() && !fs::exists(left), "it is cleared away");
    }
}

void no_answer() {
    Serving editor;
    live::Client client = live::Client::connect(editor.project);
    client.answer_limit = milliseconds(100);
    FutureReply waiting = ask(client, "commit", milliseconds(50));
    const live::Pending request = next_request(editor.server);
    const std::string stem = (editor.paths.live_folder / (request.name + ".commit")).string();
    fs::rename(stem + ".request.json", stem + ".claimed.json");
    const live::Reply reply = get(waiting);
    require(reply.status == live::Status::EditorGone && reply.claimed, "nobody knows");
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, std::function<void()>>> tests{
        {"locks", locks},
        {"no_editor", no_editor},
        {"round_trip", round_trip},
        {"busy", busy},
        {"claim_wins", claim_wins},
        {"editor_leaves_before_the_claim", editor_leaves_before_the_claim},
        {"editor_leaves_after_the_claim", editor_leaves_after_the_claim},
        {"dead_commands", dead_commands},
        {"two_editors", two_editors},
        {"other_builds", other_builds},
        {"tokens", tokens},
        {"names", names},
        {"foreign_files_stay", foreign_files_stay},
        {"links_are_not_served", links_are_not_served},
        {"folder_goes_away", folder_goes_away},
        {"unwritable_folder", unwritable_folder},
        {"lock_file_replaced", lock_file_replaced},
        {"stuck_request", stuck_request},
        {"no_answer", no_answer},
    };
    std::size_t passed = 0U;
    for (const auto& [name, test] : tests) {
        current_test = name;
        try {
            test();
            ++passed;
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << passed << "/" << tests.size() << " project live cases passed\n";
    return passed == tests.size() ? 0 : 1;
}
