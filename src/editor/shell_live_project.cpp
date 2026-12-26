#include "shell_live_project.hpp"

#include <algorithm>
#include <system_error>
#include <utility>
#include <variant>

#include "imgui.h"

#include "agent_dispatch_internal.hpp"
#include "agent_socket.hpp"
#include "project_backup.hpp"
#include "project_internal.hpp"
#include "session_shell_binding.hpp"
#include "shell_asset_watch.hpp"
#include "shell_constraints.hpp"
#include "shell_person_input.hpp"
#include "shell_preview.hpp"
#include "shell_selection.hpp"
#include "shell_state.hpp"
#include "timeline_controller.hpp"
#include "viewport_ffd_controller.hpp"

namespace marrow::editor::shell {

namespace json = marrow::runtime::json;
using agent_detail::array_value;
using agent_detail::bool_value;
using agent_detail::number_arg;
using agent_detail::number_value;
using agent_detail::object_value;
using agent_detail::string_arg;
using agent_detail::string_value;

namespace {

constexpr double kCheckSeconds = 0.25;
/// Without a frame for so long none is drawn, as in a minimized window.
constexpr double kFramesStoppedSeconds = 1.0;
constexpr std::size_t kRememberedSaves = 100;

json::Value refusal(std::string code, std::string message) {
    return object_value(
        {{"ok", bool_value(false)},
         {"code", string_value(std::move(code))},
         {"message", string_value(std::move(message))}});
}

bool agents_blocked(const ShellState& state) {
    return state.agent_control.paused || state.agent_control.terminated;
}

json::Value::Array selected_keys_value(const ShellState& state) {
    json::Value::Array keys;
    const marrow::runtime::AnimationData* animation = selected_animation(state);
    if (animation == nullptr || state.timeline_editor.selected_keys.empty()) {
        return keys;
    }
    const std::vector<TimelineTrackRow> tracks =
        build_timeline_tracks(*state.session.runtime_data(), *animation);
    for (const TimelineKeyRef& key : state.timeline_editor.selected_keys) {
        const TimelineTrackRow* track = find_timeline_track(tracks, key.track_id);
        const auto index = track != nullptr ? timeline_key_index(*track, key) : std::nullopt;
        const auto selector =
            index.has_value() ? timeline_key_selector(state, *track, *index) : std::nullopt;
        if (selector.has_value()) {
            keys.push_back(agent_detail::timeline_key_selector_value(*selector));
        }
    }
    return keys;
}

/// @brief Whether a save that an agent asked for waits for the person's approval.
bool save_waits(const ShellState& state) {
    const std::filesystem::path target =
        agent_detail::absolute_normalized(state.session.project()->source_path);
    const auto& reviews = state.agent_control.review_queue;
    return std::any_of(reviews.begin(), reviews.end(), [&](const AgentReviewRequest& review) {
        return review.kind == AgentReviewKind::SaveProject && review.target_path == target;
    });
}

json::Value editor_value(const ShellState& state) {
    json::Value::Array bones;
    json::Value::Array slots;
    for (const marrow::editor::SelectionItem& item : state.selection.items()) {
        if (const auto* bone = std::get_if<marrow::editor::BoneSelection>(&item)) {
            bones.push_back(string_value(bone->bone_name));
        } else if (const auto* slot = std::get_if<marrow::editor::SlotSelection>(&item)) {
            slots.push_back(string_value(slot->slot_name));
        }
    }
    const std::string_view last_step = state.session.undo_label();
    return object_value(
        {{"unsaved", bool_value(state.session.dirty())},
         {"save_waits", bool_value(save_waits(state))},
         {"last_step",
          last_step.empty() ? json::Value() : string_value(std::string(last_step))},
         {"agents_blocked", bool_value(agents_blocked(state))},
         {"animation",
          state.selected_animation_name.empty() ? json::Value()
                                                : string_value(state.selected_animation_name)},
         {"time", number_value(state.timeline_time_seconds)},
         {"playing", bool_value(state.timeline_playing)},
         {"selection",
          object_value(
              {{"bones", array_value(std::move(bones))},
               {"slots", array_value(std::move(slots))},
               {"keys", array_value(selected_keys_value(state))}})}});
}

json::Value answer_snapshot(const ShellState& state) {
    std::string text = serialize_project(*state.session.project());
    std::string base = live::token(text);
    return object_value(
        {{"ok", bool_value(true)},
         {"text", string_value(std::move(text))},
         {"base", string_value(std::move(base))},
         {"editor", editor_value(state)}});
}

/// Brings the shell in line with a session whose project was replaced. Not
/// `adopt_session_project_into_shell`, which is for another project and resets the view.
void refresh_shell(ShellState* state) {
    sync_shell_from_editor_session(state);
    const auto& metadata = state->session.project()->editor_metadata;
    state->viewport.onion_skin = metadata.viewport.onion_skin;
    state->viewport.debug_overlay = metadata.viewport.debug_overlay;
    state->timeline_editor.frames_per_second = metadata.timeline.frames_per_second;
    normalize_shell_preview_composition_to_runtime(state);
    (void)apply_current_animation_state_to_preview(state);
    viewport_ffd::reconcile_selection(state);
    reconcile_constraint_selection(state);
    const marrow::runtime::SkeletonData& skeleton = *state->session.runtime_data();
    reconcile_selection_to_runtime(state->selection, skeleton);
    reconcile_hierarchy_anchor_to_runtime(state, skeleton);
    // Their rectangles were drawn over the pose of the old project.
    state->viewport_ffd_box_selection.reset();
    state->viewport_box_selection.reset();
    update_project_dirty_state(state);
}

/// @brief Whether a save of the current text, whose token is `current`, writes no unsaved work
/// of the person: also after they undid edits that agents had saved.
bool may_save(ShellState* state, std::string_view current) {
    LiveProjectState& live = state->live;
    if (live.saved_last != live::token(state->session.project_file_text())) {
        // The person saved, or another program wrote. To undo past that is unsaved work.
        live.saved_from.clear();
    }
    return !state->session.dirty() ||
        std::find(live.saved_from.begin(), live.saved_from.end(), current) !=
        live.saved_from.end();
}

json::Value save_command() {
    return object_value({{"op", string_value("save")}});
}

json::Value answer_commit(ShellState* state, const json::Value& request) {
    EditorSession& session = state->session;
    AgentControlState& control = state->agent_control;
    const auto text = string_arg(request, "text");
    const auto base = string_arg(request, "base");
    if (!text.has_value() || !base.has_value()) {
        return refusal("version_mismatch", "The editor cannot read this commit.");
    }
    const std::string label(string_arg(request, "label").value_or("Agent edit"));

    AgentActivityEntry entry;
    entry.op = std::string(string_arg(request, "op").value_or("edit"));
    entry.category = "edit";
    entry.mutating = true;
    if (const json::Value* focus = json::find_member(request, "focus");
        focus != nullptr && focus->is_object()) {
        entry.focus_animation = std::string(string_arg(*focus, "animation").value_or(""));
        entry.focus_time = number_arg(*focus, "time");
    }
    const auto record = [&](bool ok, const std::string& message) {
        entry.ok = ok;
        entry.message = message;
        AgentCommandDispatcher::record_activity(control, entry);
    };
    const auto refuse = [&](std::string code, std::string message) {
        record(false, message);
        return refusal(std::move(code), std::move(message));
    };
    const auto accept = [&](json::Value saved) {
        return object_value(
            {{"ok", bool_value(true)},
             {"saved", std::move(saved)},
             {"editor", object_value({{"unsaved", bool_value(session.dirty())}})}});
    };
    const auto probe = [&](std::string_view point) {
        if (state->live.server.probe) {
            state->live.server.probe(point, "commit");
        }
    };

    if (agents_blocked(*state)) {
        return refuse("agents_blocked", "Agents are blocked in the editor.");
    }
    if (live::token(serialize_project(*session.project())) != *base) {
        return refusal("conflict", "The project in the editor changed.");
    }

    const bool saves = may_save(state, *base);
    session.stash_redo_stack();
    const SessionResult adopted =
        session.adopt_project_text(*text, {EditKind::Generic, label}, true);
    if (!adopted) {
        session.restore_stashed_redo();
        return refuse(
            adopted.error->code == SessionErrorCode::TextNotCanonical ? "version_mismatch"
                                                                      : "editor_refused",
            adopted.error->format());
    }
    if (!adopted.changed) {
        session.restore_stashed_redo();
        record(true, label + " · no change");
        return accept(json::Value());
    }
    probe("adopted");

    json::Value saved;
    if (saves) {
        AgentCommandContext context{session, control, AgentWritePolicy::DirectInProject};
        // Not `dispatch`: the log gets one line for the commit.
        AgentDispatchResult result = agent_detail::run_command(context, save_command());
        if (!result.ok) {
            (void)session.revert_last_edit();
            session.restore_stashed_redo();
            refresh_shell(state);
            return refuse(std::move(result.error_code), std::move(result.message));
        }
        saved = std::move(result.scene_delta);
        LiveProjectState& live = state->live;
        live.saved_last = live::token(session.project_file_text());
        live.saved_from.emplace_back(*base);
        if (live.saved_from.size() > kRememberedSaves) {
            live.saved_from.erase(live.saved_from.begin());
        }
        probe("saved");
    }
    session.drop_redo_stash();
    refresh_shell(state);

    // Whoever works in the editor keeps the view; whoever only watches sees the edit. Who has
    // unsaved work may be thinking about the next key, which must not land in another animation.
    if (saves && state->live.follow_agent_edits && !state->timeline_playing &&
        state->live.seconds_since_input >= kFollowAfterSeconds) {
        show_agent_edit(state, entry);
    }
    std::string status = label;
    if (!entry.focus_animation.empty()) {
        status += " · " + entry.focus_animation;
        if (entry.focus_time.has_value()) {
            status += " at " + format_time_seconds(*entry.focus_time);
        }
    }
    status += saves ? " · saved" : " · not saved";
    state->status_message = status;
    record(true, status);
    return accept(std::move(saved));
}

json::Value answer_save(ShellState* state) {
    EditorSession& session = state->session;
    AgentControlState& control = state->agent_control;
    if (agents_blocked(*state)) {
        return refusal("agents_blocked", "Agents are blocked in the editor.");
    }
    if (may_save(state, live::token(serialize_project(*session.project())))) {
        AgentCommandContext context{session, control, AgentWritePolicy::DirectInProject};
        AgentDispatchResult result = AgentCommandDispatcher::dispatch(context, save_command());
        if (!result.ok) {
            return refusal(std::move(result.error_code), std::move(result.message));
        }
        state->live.saved_last = live::token(session.project_file_text());
        update_project_dirty_state(state);
        return object_value(
            {{"ok", bool_value(true)}, {"saved", std::move(result.scene_delta)}});
    }
    if (!save_waits(*state)) {
        AgentCommandContext context{session, control};
        (void)AgentCommandDispatcher::dispatch(context, save_command());
    }
    return refusal(
        "review_required",
        "The editor holds unsaved changes. The save waits for approval in its Agent panel; "
        "nothing was written.");
}

/// Serves the project the session holds, wherever Open, New, Save As or close put it.
void follow_home(ShellState* state, const std::filesystem::path& source_path) {
    LiveProjectState& live = state->live;
    const bool same_project = live.source_path == source_path;
    live.source_path = source_path;
    if (!same_project) {
        live.saved_from.clear();
        live.saved_last.clear();
        live.awaited_rig.clear();
        live.seen_files.clear();
        live.waiting_files.clear();
    }

    std::filesystem::path home;
    if (!source_path.empty()) {
        std::error_code error;
        home = live::real_project_path(source_path, &error);
        if (error && same_project) {
            // Another program is replacing the file, or deleted it. Commands started
            // meanwhile are still to come here.
            return;
        }
    }
    if (live.server.home() != home) {
        live.server.stop();
    }
    if (home.empty()) {
        live.not_serving_reason = "The project has not been saved yet.";
    } else if (!live.server.serving()) {
        (void)live.server.start(home, &live.not_serving_reason);
    }
}

std::optional<ProjectData> parse_project(
    std::string_view text,
    const std::filesystem::path& path) {
    ProjectData project;
    const json::LoadResult document = json::parse_document(text, path);
    if (!document || project_detail::parse_project_document(*document.document, &project)) {
        return std::nullopt;
    }
    return project;
}

/// @brief Makes `text`, which the project file holds, the project of the editor.
/// @return Why it could not be done; the session is then as it was.
std::string load_file_text(ShellState* state, const std::string& text) {
    EditorSession& session = state->session;
    const bool was_dirty = session.dirty();
    // Undo brings an unsaved version back only for as long as the editor is open.
    const std::string not_kept = was_dirty
        ? detail::keep_replaced_version(
              session.project()->source_path, serialize_project(*session.project()))
              .error
        : std::string{};
    const SessionResult adopted = session.adopt_project_text(
        text, {EditKind::Generic, "Changes from outside the editor"}, false);
    if (adopted) {
        session.note_project_file_text(text);
        refresh_shell(state);
        if (adopted.changed) {
            state->status_message = "Loaded changes made outside the editor; undo goes back";
            if (!not_kept.empty()) {
                state->status_message +=
                    ". Backing up the unsaved version failed: " + not_kept;
            }
        }
        return {};
    }
    // It names other assets, or a rig that changed together with it. Undo cannot cross that.
    if (!not_kept.empty()) {
        return "Backing up the unsaved version failed: " + not_kept;
    }
    if (!reload_project(state)) {
        return state->error_message;
    }
    state->status_message = "Reloaded the project, which changed outside the editor";
    if (was_dirty) {
        state->status_message += "; your unsaved version is in .marrow-backups";
    }
    return {};
}

/// Takes over what another program wrote to the project file, or asks when that would cost
/// the person unsaved work.
/// @return Whether there is such a version and it has to wait because the editor is `busy`.
bool check_project_file(ShellState* state, bool busy) {
    LiveProjectState& live = state->live;
    if (live.source_path.empty()) {
        return false;
    }
    std::vector<std::filesystem::path> paths = live.awaited_rig;
    paths.push_back(live.source_path);
    decltype(live.seen_files) files;
    for (const std::filesystem::path& path : paths) {
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(path, error);
        files.emplace_back(size, std::filesystem::last_write_time(path, error));
    }
    if (files == live.seen_files) {
        return false;
    }
    if (busy && files == live.waiting_files) {
        return true;
    }
    const std::optional<std::string> text = detail::read_file_bytes(live.source_path);
    if (!text.has_value()) {
        return false;
    }
    const bool changed = *text != state->session.project_file_text();
    const std::optional<ProjectData> project =
        changed ? parse_project(*text, live.source_path) : std::nullopt;
    if (busy && project.has_value()) {
        live.waiting_files = std::move(files);
        return true;
    }
    live.seen_files = std::move(files);
    live.awaited_rig.clear();
    if (!changed) {
        return false;
    }
    if (!project.has_value()) {
        state->status_message =
            "The project file on disk cannot be read; the editor keeps its version";
    } else if (state->session.dirty()) {
        ask_about_disk_change(state);
    } else if (!load_file_text(state, *text).empty()) {
        live.awaited_rig = project->resolved_atlas_paths();
        live.awaited_rig.push_back(project->resolved_skeleton_path());
    }
    return false;
}

/// Closes a widget that was left in use and keeps something waiting.
void close_widget_left_alone(ShellState* state) {
    const bool frames_stopped = state->live.seconds_since_frame >= kFramesStoppedSeconds;
    // Without frames ImGui does not learn that a mouse button was let go.
    if (state->live.seconds_since_input < kCloseWidgetAfterSeconds ||
        (ImGui::IsAnyMouseDown() && !frames_stopped)) {
        return;
    }
    close_widget(state, frames_stopped ? TypedValue::Drop : TypedValue::Keep);
    if (frames_stopped) {
        cancel_authoring_gestures(state, "the editor is not shown");
    }
    state->status_message = "Closed the field for an agent or another program. Click to go on";
}

} // namespace

void ask_about_disk_change(ShellState* state) {
    state->live.disk_prompt.emplace();
    state->status_message = "The project file changed on disk";
}

void resolve_disk_change(ShellState* state, DiskChangeChoice choice) {
    LiveProjectState& live = state->live;
    const std::filesystem::path path = state->session.project()->source_path;
    const std::optional<std::string> text = detail::read_file_bytes(path);
    std::string error;
    if (choice == DiskChangeChoice::Load) {
        error = !text.has_value()       ? "The file cannot be read."
            : !parse_project(*text, path).has_value()
            ? "The file does not hold a project."
            : load_file_text(state, *text);
    } else if (text.has_value()) {
        error = detail::keep_replaced_version(path, *text).error;
        if (error.empty()) {
            state->session.note_project_file_text(*text);
            update_project_dirty_state(state);
            state->status_message =
                "Kept the editor's version; the file's is in .marrow-backups";
        }
    }
    if (error.empty()) {
        live.disk_prompt.reset();
        if (choice == DiskChangeChoice::Load) {
            // Quitting or opening another project would end the undo history, the quick way
            // back to the person's version.
            state->dirty_intent.reset();
        }
    } else {
        live.disk_prompt->error = std::move(error);
    }
}

void note_person_input(ShellState* state) {
    state->live.seconds_since_input = 0.0;
}

bool person_deciding(const ShellState& state) {
    return state.file_path_request.has_value() || state.new_project_form.has_value() ||
        state.pending_file_application.has_value() || state.dirty_intent.has_value() ||
        state.live.disk_prompt.has_value();
}

std::filesystem::path project_path_to_open(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::path real = live::real_project_path(path, &error);
    return error ? path : real;
}

void show_agent_edit(ShellState* state, const marrow::editor::AgentActivityEntry& edit) {
    if (edit.focus_animation.empty()) {
        return;
    }
    if (state->selected_animation_name != edit.focus_animation &&
        !set_selected_animation(state, edit.focus_animation, "agent", false, false)) {
        return;
    }
    if (edit.focus_time.has_value()) {
        (void)scrub_timeline_time(state, *edit.focus_time, "agent", false);
    }
}

AgentChip agent_chip(const ShellState& state) {
    using widgets::ChipTone;
    if (agents_blocked(state)) {
        return {"AGENT · BLOCKED", ChipTone::Warn};
    }
    if (const std::size_t reviews = state.agent_control.review_queue.size(); reviews != 0U) {
        return {"AGENT · " + std::to_string(reviews) + " TO REVIEW", ChipTone::Warn};
    }
    if (state.agent_server != nullptr && state.agent_server->is_running()) {
        return {
            "AGENT · READY :" +
                std::to_string(state.agent_listen_port.value_or(kDefaultAgentPort)),
            ChipTone::Prim};
    }
    if (state.live.server.serving()) {
        return {"AGENT · READY", ChipTone::Prim};
    }
    return {"AGENT · OFF", ChipTone::Neutral};
}

void tick_live_project(ShellState* state, double elapsed_seconds) {
    LiveProjectState& live = state->live;
    EditorSession& session = state->session;
    // The panels of the last frame are done with them.
    EditorSessionShellBinding::keep_replaced_runtime(session, false);

    live.seconds_since_input += elapsed_seconds;
    live.seconds_since_frame += elapsed_seconds;
    const int frame = ImGui::GetCurrentContext() != nullptr ? ImGui::GetFrameCount() : 0;
    if (frame != live.last_frame) {
        live.last_frame = frame;
        live.seconds_since_frame = 0.0;
    }

    const std::filesystem::path source_path =
        session.has_project() && !session.project_file_text().empty()
        ? session.project()->source_path
        : std::filesystem::path{};
    live.seconds_since_check += elapsed_seconds;
    const bool check =
        source_path != live.source_path || live.seconds_since_check >= kCheckSeconds;
    if (check) {
        live.seconds_since_check = 0.0;
        follow_home(state, source_path);
    }

    const bool gesture = authoring_gesture_active(*state) || session.transaction_active() ||
        session.edit_group_active();
    // Nothing may replace the project meanwhile, whoever wants to.
    const bool busy = gesture || widget_in_use();
    bool waiting = false;

    const std::vector<live::Pending> requests = live.server.pending();
    const bool socket_command =
        state->agent_server != nullptr && state->agent_server->has_commands();
    if (check || !requests.empty() || socket_command) {
        if (!person_deciding(*state)) {
            waiting = check_project_file(state, busy);
        }
        if (busy) {
            // A rig that could not be loaded would not be loaded now either.
            waiting = waiting || (!live.rig_failed && runtime_assets_changed(state));
        } else if (check || !live.rig_failed) {
            live.rig_failed =
                poll_runtime_asset_changes(state) == RuntimeAssetPollOutcome::Failed;
        }
    }

    const bool deciding = person_deciding(*state);
    const bool refuses = agents_blocked(*state);
    for (const live::Pending& request : requests) {
        const bool snapshot = request.kind == "snapshot";
        if (snapshot ? gesture : (busy || deciding) && !refuses) {
            waiting = waiting || snapshot || !deciding;
            continue;
        }
        (void)live.server.serve(request, [&](const json::Value& message) {
            return snapshot                ? answer_snapshot(*state)
                : request.kind == "commit" ? answer_commit(state, message)
                                           : answer_save(state);
        });
    }
    if (socket_command && (busy || deciding)) {
        waiting = waiting || !deciding;
    } else if (socket_command) {
        AgentCommandContext context{session, state->agent_control};
        (void)state->agent_server->drain_commands(context);
        sync_shell_from_editor_session(state);
    }

    if (waiting && widget_in_use()) {
        close_widget_left_alone(state);
    }
    EditorSessionShellBinding::keep_replaced_runtime(session, true);
}

} // namespace marrow::editor::shell
