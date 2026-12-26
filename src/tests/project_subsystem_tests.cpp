#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/project.hpp"
#include "marrow/editor/session.hpp"
#include "project_internal.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
using namespace marrow::editor;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Scratch {
    fs::path path;
    Scratch() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            path = fs::temp_directory_path() /
                ("marrow-project-subsystem-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (fs::create_directory(path)) return;
        }
        throw std::runtime_error("could not reserve scratch directory");
    }
    ~Scratch() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
};

json::Document document(std::string_view text, const fs::path& path = {}) {
    auto parsed = json::parse_document(text, path);
    require(bool(parsed), parsed.error ? parsed.error->format() : "JSON parse failed");
    return std::move(*parsed.document);
}

json::Value& member(json::Value& value, const char* key) {
    auto* result = json::find_member(value, key);
    require(result != nullptr, std::string("missing JSON member: ") + key);
    return *result;
}

std::string bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(bool(input), "cannot read " + path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

json::Document offline_document(const fs::path& path) {
    return document(R"({
      "marrow":"1.0",
      "runtime":{"skeleton":"missing.mskl","atlases":["missing.matl"]},
      "editor":{"name":"offline"}
    })", path);
}

ProjectData parse_only(const json::Document& source) {
    ProjectData project;
    auto error = project_detail::parse_project_document(source, &project);
    require(!error, error ? error->format() : "project parse failed");
    return project;
}

void parse_without_assets() {
    Scratch scratch;
    auto source = offline_document(scratch.path / "offline.marrow");
    auto project = parse_only(source);
    require(project.source_path == source.source_path, "parse lost source identity");
    require(project.runtime_assets.skeleton_path == "missing.mskl", "parse rebased paths");
    require(fs::is_empty(scratch.path), "parse performed filesystem writes");
    auto loaded = load_project(source);
    require(!loaded && loaded.error.has_value() && !loaded.project,
            "public load must still load assets, not return a parse-only success");
    require(loaded.error->source_path == project.resolved_skeleton_path(),
            "public load did not report the missing skeleton");
}

void parse_failure_is_atomic_and_diagnostic() {
    Scratch scratch;
    auto source = offline_document(scratch.path / "diagnostic.marrow");
    auto original = parse_only(source);
    const auto before = serialize_project(original);
    auto invalid = source;
    member(member(invalid.root, "editor"), "name") = json::Value("", {});
    auto error = project_detail::parse_project_document(invalid, &original);
    require(error.has_value() && error->message.find("$.editor.name") != std::string::npos,
            "parse lost the precise editor-name diagnostic");
    require(error->source_path == source.source_path && error->location.line > 1,
            "parse lost source path/location");
    require(serialize_project(original) == before && original.source_path == source.source_path,
            "failed parse partially overwrote its output");
    const auto public_error = load_project(invalid);
    require(!public_error && public_error.error && public_error.error->format() == error->format(),
            "public and parse-only validation diagnostics diverged");

    // This fails at the final cross-reference check, after all field parsers ran.
    invalid = source;
    invalid.root.as_object()["atlas_packs"] = document(R"([
      {"atlas":"unlisted.matl","sprites":[{"name":"part","image":"part.png"}]}
    ])").root;
    error = project_detail::parse_project_document(invalid, &original);
    require(error && error->message.find("$.atlas_packs[0].atlas") != std::string::npos,
            "late parse validation was skipped");
    require(serialize_project(original) == before, "late failure partially committed parsed state");
}

void unknown_fields_and_determinism() {
    auto source = offline_document("offline.marrow");
    const auto opaque = document(R"({"nested":[1,true,null,"future"]})").root;
    source.root.as_object()["future_root"] = opaque;
    member(source.root, "runtime").as_object()["future_runtime"] = opaque;
    member(source.root, "editor").as_object()["future_editor"] = opaque;
    source.root.as_object()["snap"] = document(R"({"world_grid_step":10,"future_snap":{"nested":[1,true,null,"future"]}})").root;
    source.root.as_object()["animation_edits"] = document(R"([
      {"op":"future_operation","payload":{"nested":[1,true,null,"future"]}}
    ])").root;
    auto project = parse_only(source);
    const std::string first = serialize_project(project);
    auto emitted = document(first, source.source_path);
    const auto expected = json::serialize_pretty(opaque);
    require(json::serialize_pretty(member(emitted.root, "future_root")) == expected,
            "unknown root field was lost");
    require(json::serialize_pretty(member(member(emitted.root, "runtime"), "future_runtime")) == expected,
            "unknown runtime reference field was lost");
    require(json::serialize_pretty(member(member(emitted.root, "editor"), "future_editor")) == expected,
            "unknown editor field was lost");
    require(json::serialize_pretty(member(member(emitted.root, "snap"), "future_snap")) == expected,
            "unknown snap field was lost");
    require(json::serialize_pretty(member(emitted.root, "animation_edits")) ==
            json::serialize_pretty(member(source.root, "animation_edits")),
            "unknown animation operation was not preserved verbatim as JSON");
    require(serialize_project(parse_only(emitted)) == first,
            "parse/serialize did not reach a deterministic representation");
}

void overlay_order_and_input_immutability() {
    auto source = offline_document("overlay.marrow");
    source.root.as_object()["animation_edits"] = document(R"([
      {"op":"rename","from":"idle","to":"renamed"}
    ])").root;
    source.root.as_object()["timeline_edits"] = document(R"({"animations":{"renamed":{
      "bones":{"root":{"rotate":[{"time":0,"angle":42}]}}
    }}})").root;
    source.root.as_object()["constraint_edits"] = document(R"({
      "operations":[{"op":"rename","family":"ik","from":"old","to":"new"}],
      "ik":[{"name":"new","bones":["root"],"target":"target","mix":0.75}]
    })").root;
    auto project = parse_only(source);
    auto base = document(R"({"version":1,"animations":{"idle":{"bones":{"root":{
      "rotate":[{"time":0,"angle":1}]
    }}}},"ik":[{"name":"old","mix":0.1}],"skins":{"default":{"ik":["old"]}},
    "future_base":{"keep":true}})");
    const auto before_base = json::serialize_pretty(base.root);
    const auto before_project = serialize_project(project);
    auto runtime = build_project_runtime_document(project, base);
    auto& animations = member(runtime.root, "animations");
    require(json::find_member(animations, "idle") == nullptr, "rename retained the old animation");
    auto& keys = member(member(member(member(animations, "renamed"), "bones"), "root"), "rotate");
    require(member(keys.as_array().front(), "angle").as_number() == 42,
            "timeline overrides must run after animation rename");
    auto& ik = member(runtime.root, "ik").as_array();
    require(ik.size() == 1 && member(ik.front(), "name").as_string() == "new" &&
            member(ik.front(), "mix").as_number() == 0.75,
            "constraint upsert must run after lifecycle rename");
    require(member(member(member(runtime.root, "skins"), "default"), "ik").as_array().front().as_string() == "new",
            "constraint rename did not update skin references");
    require(json::serialize_pretty(base.root) == before_base && serialize_project(project) == before_project,
            "materialization mutated one of its inputs");
    require(json::serialize_pretty(member(runtime.root, "future_base")) ==
            json::serialize_pretty(member(base.root, "future_base")), "base additive field was lost");
}

void runtime_excludes_authoring_intent() {
    auto source = json::load_document(fs::absolute("assets/fixtures/player_idle.marrow"));
    require(bool(source), "missing player fixture");
    auto& key = member(member(member(member(member(member(source.document->root,
        "timeline_edits"), "animations"), "idle"), "bones"), "spine"), "rotate").as_array().front();
    key.as_object()["curve_mode"] = json::Value("auto", {});
    key.as_object()["curve_driver"] = json::Value("angle", {});
    auto loaded = load_project(*source.document);
    require(bool(loaded), loaded.error ? loaded.error->format() : "could not load curve fixture");
    auto saved = document(serialize_project(*loaded.project));
    auto& authored = member(member(member(member(member(member(saved.root,
        "timeline_edits"), "animations"), "idle"), "bones"), "spine"), "rotate").as_array().front();
    require(member(authored, "curve_mode").as_string() == "auto", "project writer lost authoring intent");
    auto runtime = build_project_runtime_document(*loaded.project, *loaded.base_skeleton_document);
    auto& exported = member(member(member(member(member(runtime.root,
        "animations"), "idle"), "bones"), "spine"), "rotate").as_array().front();
    require(json::find_member(exported, "curve_mode") == nullptr &&
            json::find_member(exported, "curve_driver") == nullptr, "runtime writer leaked authoring intent");
}

void save_reopen_export(const char* fixture) {
    Scratch scratch;
    auto loaded = load_project(fs::absolute(fixture));
    require(bool(loaded), loaded.error ? loaded.error->format() : "fixture load failed");
    const auto original = serialize_project(*loaded.project);
    const auto path = scratch.path / "save-as" / "project.marrow";
    const auto saved = save_project(*loaded.project, path);
    require(bool(saved), saved.error ? saved.error->format() : "save failed");
    require(saved.project->resolved_skeleton_path() == loaded.project->resolved_skeleton_path() &&
            saved.project->resolved_atlas_paths() == loaded.project->resolved_atlas_paths(),
            "Save As changed runtime asset identity");
    require(serialize_project(*loaded.project) == original, "save mutated the source project");
    auto reopened = load_project(path);
    require(bool(reopened), reopened.error ? reopened.error->format() : "reopen failed");
    require(serialize_project(*saved.project) == serialize_project(*reopened.project),
            "save/reopen changed project content");
    const auto good_bytes = bytes(path);
    auto invalid = *reopened.project;
    invalid.editor_metadata.name.clear();
    const auto refused = save_project(invalid, path);
    require(!refused && refused.error && bytes(path) == good_bytes,
            "invalid save damaged the existing destination");

    ProjectExportOptions options;
    options.skeleton_output_path = scratch.path / "export" / "runtime.mskl";
    options.binary_output_path = fs::path{};
    const auto exported = export_runtime_assets(*reopened.project, *reopened.base_skeleton_document, options);
    require(bool(exported), exported.error ? exported.error->format() : "export failed");
    require(exported.binary_path && exported.binary_path->extension() == ".mbin", "default binary path changed");
    const auto text_document = marrow::runtime::load_skeleton_document(exported.path);
    const auto binary_document = marrow::runtime::load_skeleton_document(*exported.binary_path);
    require(bool(text_document) && bool(binary_document), "exported runtime documents are not reloadable");
    const auto materialized = build_project_runtime_document(*reopened.project, *reopened.base_skeleton_document);
    require(json::serialize_pretty(text_document.document->root) == json::serialize_pretty(materialized.root),
            "JSON export diverged from in-memory materialization");
    require(bool(marrow::runtime::load_skeleton_data(*binary_document.document)), "binary export runtime validation failed");
    require(bytes(path) == good_bytes, "export modified the saved project");
}

/// @brief A session on a temporary copy of `player_idle`, showing `idle` at 0.3 s.
struct Opened {
    Scratch scratch;
    fs::path path{scratch.path / "player_idle.marrow"};
    EditorSession session;

    Opened() {
        for (const char* name : {"player_idle.marrow", "player_idle.mskl", "player_idle.matl",
                                 "player_fixture.png"}) {
            fs::copy_file(fs::path("assets/fixtures") / name, scratch.path / name);
        }
        const auto opened = session.open(path);
        require(bool(opened), opened.error ? opened.error->format() : "open failed");
        require(session.select_animation("idle", true) && session.seek(0.3), "cannot seek");
    }

    std::string text() const { return serialize_project(*session.project()); }
    std::string view() const {
        const PreviewState& preview = session.preview_state();
        std::ostringstream out;
        out << preview.animation_name << " at " << preview.time_seconds
            << (preview.playing ? " playing" : " stopped");
        return out.str();
    }
    /// @brief Everything a refused or taken back edit must leave as it was.
    std::string state() const {
        std::ostringstream out;
        out << text() << session.undo_count() << session.undo_label() << session.redo_count()
            << session.redo_label() << session.dirty() << view();
        return out.str();
    }
};

void run_batch(EditorSession& session, std::string_view commands) {
    AgentControlState control;
    AgentCommandContext context{session, control};
    const auto result = AgentCommandDispatcher::dispatch(
        context,
        document(R"({"op":"batch","args":{"commands":)" + std::string(commands) + "}}").root);
    require(result.ok, "batch: " + result.message);
}

/// @brief The text of the project `text` describes after `commands`, made in another session.
std::string edited_elsewhere(const Opened& opened, std::string_view commands) {
    const std::string text = opened.text();
    EditorSession other;
    const auto loaded = other.open_text(opened.path, text);
    require(bool(loaded), loaded.error ? loaded.error->format() : "open_text failed");
    require(other.project_file_text() == text && !other.dirty(),
            "open_text did not take the text for the file's");
    run_batch(other, commands);
    return serialize_project(*other.project());
}

constexpr std::string_view kSpineKey =
    R"([{"op":"set_transform","args":{"animation":"idle","bone":"spine","channel":"rotate","time":0.25,"angle":40}}])";
constexpr std::string_view kArmKey =
    R"([{"op":"set_transform","args":{"animation":"idle","bone":"arm_l","channel":"rotate","time":0.1,"angle":33}}])";

void adopted_text_is_one_undo_step() {
    Opened opened;
    EditorSession& session = opened.session;
    run_batch(session, kArmKey);
    session.set_playing(true);
    const std::string before = opened.text();
    const std::string view = opened.view();
    const std::string after = edited_elsewhere(opened, R"([
      {"op":"animation.set_duration","args":{"animation":"idle","duration":2}},
      {"op":"set_transform","args":{"animation":"idle","bone":"arm_l","channel":"rotate","time":0,"angle":5}},
      {"op":"timeline.set_loop_sync","args":{"enabled":true,"lanes":[
        {"kind":"transform","animation":"idle","bone":"arm_l","channel":"rotate"}]}},
      {"op":"set_transform","args":{"animation":"idle","bone":"spine","channel":"translate","time":2.75,"x":1,"y":2}},
      {"op":"animation.create","args":{"name":"wave"}},
      {"op":"set_transform","args":{"animation":"wave","bone":"spine","channel":"rotate","time":0.5,"angle":12}},
      {"op":"set_event_keyframe","args":{"animation":"idle","time":0.4,"event":"footstep"}}
    ])");
    require(bytes(opened.path) != before, "the file was meant to hold another text");

    const SessionResult adopted = session.adopt_project_text(after, {EditKind::Generic, "Agent"}, true);
    require(bool(adopted) && adopted.changed,
            adopted.error ? adopted.error->format() : "nothing was adopted");
    require(opened.text() == after, "the adopted project is written differently");
    require(session.undo_count() == 2U && session.undo_label() == "Agent",
            "the adoption is not one labelled undo step");
    require(opened.view() == view, "the view moved: " + opened.view());
    require(session.runtime_data()->find_animation("wave") != nullptr,
            "the runtime lacks the new animation");

    const SessionResult again = session.adopt_project_text(after, {}, true);
    require(bool(again) && !again.changed && session.undo_count() == 2U,
            "adopting the same project again made an undo step");

    require(bool(session.undo()) && opened.text() == before, "undo did not return to the text");
    require(session.runtime_data()->find_animation("wave") == nullptr, "undo left the runtime");
    require(bool(session.redo()) && opened.text() == after, "redo did not return to the text");
}

void refused_text_changes_nothing() {
    Opened opened;
    EditorSession& session = opened.session;
    run_batch(session, kArmKey);
    run_batch(session, kSpineKey);
    require(bool(session.undo()), "undo failed");
    const std::string text = opened.text();
    const std::string state = opened.state();
    const auto refused = [&](const std::string& other, SessionErrorCode code, const char* what) {
        const SessionResult result = session.adopt_project_text(other, {}, true);
        require(!result && result.error->code == code, std::string("not refused as it should be: ") + what);
        require(opened.state() == state, std::string("a refusal changed the session: ") + what);
    };
    const auto replaced = [&](const std::string& from, const std::string& to) {
        std::string other = text;
        require(other.find(from) != std::string::npos, "the project does not contain " + from);
        for (std::size_t at = 0; (at = other.find(from, at)) != std::string::npos; at += to.size()) {
            other.replace(at, from.size(), to);
        }
        return other;
    };
    refused(text + "\n\n", SessionErrorCode::TextNotCanonical, "another way to write it");
    refused(replaced("\"player_idle.mskl\"", "\"parameter_face_basic.mskl\""),
            SessionErrorCode::InvalidTransaction, "another skeleton");
    refused(replaced("\"arm_l\"", "\"arm_x\""), SessionErrorCode::RuntimeBuildFailed, "an unknown bone");
    refused("not a project", SessionErrorCode::InvalidTransaction, "not JSON");
    refused("{}", SessionErrorCode::InvalidTransaction, "not a project");
    {
        auto transaction = session.begin_edit({});
        refused(edited_elsewhere(opened, kSpineKey), SessionErrorCode::TransactionAlreadyActive,
                "an edit is active");
    }
    require(bool(session.redo()), "redo was lost");
    // A save writes the paths to the assets in its own way.
    require(
        bool(session.adopt_project_text(
            replaced("\"player_idle.mskl\"", "\"./player_idle.mskl\""), {}, true)),
        "the same skeleton by another path");
}

void adopting_away_the_shown_animation() {
    Opened opened;
    EditorSession& session = opened.session;
    require(session.select_animation("attack", true) && session.seek(0.2), "cannot show attack");
    const std::string without = edited_elsewhere(
        opened, R"([{"op":"animation.delete","args":{"name":"attack"}}])");
    const SessionResult adopted = session.adopt_project_text(without, {}, true);
    require(bool(adopted), adopted.error ? adopted.error->format() : "");
    const std::string shown = session.preview_state().animation_name;
    require(shown != "attack" && session.runtime_data()->find_animation(shown) != nullptr,
            "the view shows '" + shown + "'");
    require(bool(session.undo()), "undo failed");
    require(opened.view() == "attack at 0.2 stopped", "undo shows " + opened.view());
    require(session.runtime_data()->find_animation("attack") != nullptr, "undo left it deleted");
}

void noted_file_text_decides_dirty() {
    Opened opened;
    EditorSession& session = opened.session;
    const auto adopt = [&](const std::string& text) {
        const SessionResult adopted = session.adopt_project_text(text, {}, false);
        require(bool(adopted) && adopted.changed,
                adopted.error ? adopted.error->format() : "nothing was adopted");
        require(session.dirty(), "an adopted text counts as saved before the file is known");
        session.note_project_file_text(text);
        require(session.project_file_text() == text, "the file's text was not kept");
        require(!session.dirty(), "dirty although the file holds this project");
    };
    adopt(edited_elsewhere(opened, kArmKey));
    require(bool(session.undo()) && session.dirty(), "not dirty after undoing what the file holds");
    require(bool(session.redo()) && !session.dirty(), "dirty after redoing what the file holds");

    const std::string canonical = edited_elsewhere(opened, kSpineKey);
    adopt(std::regex_replace(canonical, std::regex("\": "), "\":   ") + "\n\n");
    require(opened.text() == canonical, "the reformatted text is another project");

    session.note_project_file_text("not a project");
    require(session.dirty(), "clean although the file holds no project");
}

void adoption_can_be_taken_back() {
    Opened opened;
    EditorSession& session = opened.session;
    run_batch(session, kArmKey);
    require(bool(session.save()), "save failed");
    run_batch(session, kSpineKey);
    require(bool(session.undo()) && session.can_redo() && !session.dirty(), "no redo to keep");
    const std::string before = opened.state();
    const std::string other = edited_elsewhere(
        opened, R"([{"op":"animation.create","args":{"name":"wave"}}])");
    session.stash_redo_stack();
    require(bool(session.adopt_project_text(other, {}, true)), "not adopted");
    require(opened.text() == other && !session.can_redo(), "not adopted as a new edit");
    require(bool(session.revert_last_edit()), "not reverted");
    session.restore_stashed_redo();
    require(opened.state() == before, "taking the adoption back left a trace");
}
} // namespace

int main() {
    unsigned passed = 0;
    const auto run = [&](const char* name, auto test) {
        try {
            test();
            ++passed;
            std::cout << "PASS " << name << '\n';
            return true;
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
            return false;
        }
    };
    bool ok = true;
    ok = run("parse_without_assets", parse_without_assets) && ok;
    ok = run("parse_failure_is_atomic_and_diagnostic", parse_failure_is_atomic_and_diagnostic) && ok;
    ok = run("unknown_fields_and_determinism", unknown_fields_and_determinism) && ok;
    ok = run("overlay_order_and_input_immutability", overlay_order_and_input_immutability) && ok;
    ok = run("runtime_excludes_authoring_intent", runtime_excludes_authoring_intent) && ok;
    ok = run("player_save_reopen_export", [] { save_reopen_export("assets/fixtures/player_idle.marrow"); }) && ok;
    ok = run("parameter_save_reopen_export", [] { save_reopen_export("assets/fixtures/parameter_face_basic.marrow"); }) && ok;
    ok = run("adopted_text_is_one_undo_step", adopted_text_is_one_undo_step) && ok;
    ok = run("refused_text_changes_nothing", refused_text_changes_nothing) && ok;
    ok = run("adopting_away_the_shown_animation", adopting_away_the_shown_animation) && ok;
    ok = run("noted_file_text_decides_dirty", noted_file_text_decides_dirty) && ok;
    ok = run("adoption_can_be_taken_back", adoption_can_be_taken_back) && ok;
    std::cout << passed << "/12 project subsystem cases passed\n";
    return ok ? 0 : 1;
}
