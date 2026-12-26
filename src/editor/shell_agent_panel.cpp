#include "shell_agent_panel.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>

#include "imgui.h"

#include "agent_socket.hpp"
#include "shell_live_project.hpp"
#include "shell_theme.hpp"
#include "shell_widgets.hpp"
#include "timeline_controller.hpp"

namespace marrow::editor::shell {

using marrow::editor::Icon;

void draw_agent_window(ShellState* state) {
    namespace t = marrow::editor::shell::theme;
    // Pass the open flag so the window's [x] also toggles it off.
    if (!ImGui::Begin(kAgentWindowTitle, &state->show_agent_panel)) {
        ImGui::End();
        return;
    }

    widgets::panel_head(state->icons, Icon::Eye, "Agent");

    AgentControlState& control = state->agent_control;
    const bool blocked = control.paused || control.terminated;
    const bool serving = state->live.server.serving();
    const bool running =
        state->agent_server != nullptr && state->agent_server->is_running();
    const int port = state->agent_listen_port.value_or(kDefaultAgentPort);
    std::string agent_status = serving ? "Ready" : "Off";
    if (state->agent_control.terminated) {
        agent_status = "Blocked";
    } else if (state->agent_control.paused) {
        agent_status = "Paused";
    } else if (!state->agent_control.current_operation.empty()) {
        agent_status = "Running";
    } else if (running && !state->agent_control.activity_log.empty()) {
        agent_status = state->agent_control.activity_log.back().ok ? "Connected" : "Error";
    } else if (running) {
        agent_status = "Listening";
    }

    // Status card (surface_card tonal lift, no border).
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, t::kSurfaceCard);
        ImGui::BeginChild("agent_conn", ImVec2(0.0f, 84.0f), true);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::TextColored(
            (running || serving) && !blocked ? t::kPrimary : t::kFaint, "●");
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::BeginGroup();
        if (running) {
            char label[64];
            std::snprintf(label, sizeof(label), "%s · :%d", agent_status.c_str(), port);
            ImGui::TextColored(t::kOnSurface, "%s", label);
            ImGui::TextColored(t::kFaint,
                               state->agent_token.empty()
                                   ? "Localhost only · awaiting handshake."
                                   : "Localhost · token · awaiting handshake.");
        } else {
            ImGui::TextColored(t::kOnSurface, "%s", agent_status.c_str());
            ImGui::TextColored(
                t::kFaint,
                "%s",
                !serving      ? "No agent can reach this editor."
                    : blocked ? "Agents can read, but not edit."
                              : "Agents can work here with the marrow command.");
        }
        if (!state->agent_control.current_operation.empty()) {
            ImGui::TextColored(
                t::kFaint, "Current: %s", state->agent_control.current_operation.c_str());
        } else if (!state->agent_control.last_result.empty()) {
            ImGui::TextColored(
                t::kFaint, "Last: %s", state->agent_control.last_result.c_str());
        }
        ImGui::EndGroup();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    ImGui::PushStyleColor(ImGuiCol_Text, t::kFaint);
    ImGui::TextWrapped(
        "Command line: %s",
        serving ? "serving this project" : state->live.not_serving_reason.c_str());
    ImGui::PopStyleColor();

    if (ImGui::Button(blocked ? "Allow agents" : "Block agents", ImVec2(-1.0f, 0.0f))) {
        control.paused = !blocked;
        control.terminated = !blocked;
        state->status_message = blocked ? "Agents may edit" : "Agents are blocked";
    }
    ImGui::Checkbox("Follow agent edits", &state->live.follow_agent_edits);

    // Socket on/off control.
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    ImGui::TextColored(t::kFaint, "Socket, for programs that control this editor");
    if (state->agent_server == nullptr) {
        ImGui::TextColored(t::kFaint, "Socket unavailable in this build.");
    } else if (running) {
        ImGui::PushStyleColor(ImGuiCol_Button, t::kStateErrBg);
        ImGui::PushStyleColor(ImGuiCol_Text, t::kTertiary);
        if (ImGui::Button("Stop socket", ImVec2(-1.0f, 0.0f))) {
            state->agent_server->stop();
            state->status_message = "Agent socket stopped";
        }
        ImGui::PopStyleColor(2);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, t::kPrimaryContainer);
        ImGui::PushStyleColor(ImGuiCol_Text, t::kSurfaceLowest);
        char start_label[48];
        std::snprintf(start_label, sizeof(start_label),
                      "Start socket on :%d", port);
        if (ImGui::Button(start_label, ImVec2(-1.0f, 0.0f))) {
            if (state->agent_server->start(port, state->agent_token)) {
                // Starting the socket is an explicit user re-grant, as is "Allow
                // agents"; nothing else clears a terminated session.
                state->agent_control.terminated = false;
                state->agent_control.paused = false;
                state->agent_listen_port = port;
                state->status_message = "Agent socket listening";
            } else {
                state->status_message = "Agent socket failed to start";
            }
        }
        ImGui::PopStyleColor(2);
    }

    ImGui::Dummy(ImVec2(0.0f, 10.0f));
    const std::string review_count_label = state->agent_control.review_queue.empty()
        ? "clear"
        : std::to_string(state->agent_control.review_queue.size());
    if (widgets::section_header("Review", review_count_label.c_str())) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, t::kSurfaceLow);
        ImGui::BeginChild("agent_review_queue", ImVec2(0.0f, 156.0f), false);
        if (state->agent_control.review_queue.empty()) {
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::TextColored(t::kFaint, "No pending file writes.");
        } else {
            std::optional<std::uint64_t> remove_review_id;
            std::optional<AgentReviewRequest> approved;
            for (const AgentReviewRequest& request : state->agent_control.review_queue) {
                ImGui::PushID(static_cast<int>(request.id));
                ImGui::TextColored(
                    request.allowed ? t::kOnSurface : t::kTertiary,
                    "#%llu %s",
                    static_cast<unsigned long long>(request.id),
                    request.label.c_str());
                if (!request.op.empty()) {
                    ImGui::TextColored(t::kFaint, "%s", request.op.c_str());
                }
                if (request.target_paths.empty()) {
                    ImGui::TextColored(t::kFaint, "%s", request.target_path.string().c_str());
                } else {
                    for (const auto& target : request.target_paths) {
                        ImGui::TextColored(t::kFaint, "%s", target.string().c_str());
                    }
                }
                if (!request.args_summary.empty()) {
                    ImGui::TextColored(t::kFaint, "%s", request.args_summary.c_str());
                }
                if (!request.message.empty()) {
                    ImGui::TextColored(
                        request.allowed ? t::kFaint : t::kTertiary,
                        "%s",
                        request.message.c_str());
                }
                if (request.allowed) {
                    // MAR-189 made ImportOrPack executable for `import.psd_layers`.
                    // Every other import/pack op still only queues targets, so the
                    // button must not claim those ran.
                    const bool executes =
                        request.kind == AgentReviewKind::SaveProject ||
                        request.kind == AgentReviewKind::ExportRuntime ||
                        (request.kind == AgentReviewKind::ImportOrPack &&
                         request.op == "import.psd_layers");
                    if (ImGui::Button(executes ? "Approve" : "Acknowledge")) {
                        approved = request;
                    }
                    ImGui::SameLine();
                }
                if (ImGui::Button("Reject")) {
                    state->status_message = "Rejected agent request #" +
                        std::to_string(request.id);
                    remove_review_id = request.id;
                }
                ImGui::Separator();
                ImGui::PopID();
            }
            if (approved.has_value()) {
                // Not in the loop: carrying a request out may take it from the queue.
                if (approved->kind == AgentReviewKind::SaveProject) {
                    if (save_project_file(state, true)) {
                        state->status_message =
                            "Approved agent request #" +
                            std::to_string(approved->id);
                        remove_review_id = approved->id;
                    }
                } else if (approved->kind == AgentReviewKind::ExportRuntime) {
                    state->export_binary_output = approved->binary_output;
                    if (export_runtime_assets_file(state, true)) {
                        state->status_message =
                            "Approved agent request #" +
                            std::to_string(approved->id);
                        remove_review_id = approved->id;
                    }
                } else if (
                    approved->kind == AgentReviewKind::ImportOrPack &&
                    approved->op == "import.psd_layers") {
                    // The queue entry is removed by `apply_agent_review`
                    // itself on success, so nothing is set here. A failed
                    // commit leaves the request in place deliberately: the
                    // bundle is unchanged and the request is the only
                    // record of what was asked.
                    const AgentDispatchResult applied = apply_agent_review(
                        state->session, state->agent_control, approved->id);
                    state->status_message = applied.message;
                } else {
                    state->status_message =
                        "Acknowledged import/pack request #" +
                        std::to_string(approved->id) +
                        " (not executed; run the CLI importer to apply it)";
                    remove_review_id = approved->id;
                }
            }
            if (remove_review_id.has_value()) {
                state->agent_control.review_queue.erase(
                    std::remove_if(
                        state->agent_control.review_queue.begin(),
                        state->agent_control.review_queue.end(),
                        [&](const AgentReviewRequest& request) {
                            return request.id == *remove_review_id;
                        }),
                    state->agent_control.review_queue.end());
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    ImGui::Dummy(ImVec2(0.0f, 10.0f));
    if (widgets::section_header("Activity", running || serving ? "live" : "off")) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, t::kSurfaceLow);
        ImGui::BeginChild("agent_feed", ImVec2(0.0f, 0.0f), false);
        if (state->agent_control.activity_log.empty()) {
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::TextColored(t::kFaint, "No agent operations yet.");
        } else {
            for (auto it = state->agent_control.activity_log.rbegin();
                 it != state->agent_control.activity_log.rend();
                 ++it) {
                ImGui::TextColored(
                    it->ok ? t::kPrimary : t::kTertiary,
                    "#%llu %s",
                    static_cast<unsigned long long>(it->id),
                    it->ok ? "OK" : "ERR");
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::TextUnformatted(it->op.empty() ? "<invalid>" : it->op.c_str());
                if (it->mutating || it->requires_review) {
                    ImGui::SameLine();
                    ImGui::TextColored(
                        it->requires_review ? t::kPrimary : t::kFaint,
                        "%s",
                        it->requires_review ? "review" : "edit");
                }
                if (!it->focus_animation.empty()) {
                    ImGui::SameLine();
                    ImGui::PushID(static_cast<int>(it->id));
                    if (ImGui::SmallButton("Show")) {
                        if (state->timeline_playing) {
                            toggle_timeline_playback(state);
                        }
                        show_agent_edit(state, *it);
                    }
                    ImGui::PopID();
                }
                ImGui::TextColored(t::kFaint, "%s", it->message.c_str());
                ImGui::Separator();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    ImGui::End();
}


} // namespace marrow::editor::shell

