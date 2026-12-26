// The editor without its window: a real ShellState in a loop like the one of shell_main.cpp.
// Reads script lines from stdin and answers each with one line of JSON once it took effect.
// tools/tests/live_host.py starts it; the lines are listed there.

#include "imgui.h"
#include "imgui_internal.h"

#include "../editor/agent_dispatch_internal.hpp"
#include "../editor/agent_socket.hpp"
#include "../editor/shell_constraints.hpp"
#include "../editor/shell_file_paths.hpp"
#include "../editor/shell_inspector.hpp"
#include "../editor/shell_live_project.hpp"
#include "../editor/shell_person_input.hpp"
#include "../editor/shell_preview.hpp"
#include "../editor/shell_project_panels.hpp"
#include "../editor/shell_selection.hpp"
#include "../editor/shell_state.hpp"
#include "../editor/shell_theme.hpp"
#include "../editor/shell_timeline.hpp"
#include "../editor/timeline_controller.hpp"
#include "../editor/viewport_ffd_controller.hpp"

// Host-owned resources, normally defined by shell_main.cpp.
namespace marrow::editor::shell {
ImFont* g_font_semibold = nullptr;
ImFont* g_font_small = nullptr;
ImFont* g_font_display = nullptr;
ImFont* g_font_mono = nullptr;
}

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>

namespace {
using namespace marrow::editor;
using namespace marrow::editor::shell;
namespace json = marrow::runtime::json;
using agent_detail::array_value;
using agent_detail::bool_value;
using agent_detail::number_value;
using agent_detail::object_value;
using agent_detail::string_value;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

class ScriptLines {
public:
    ScriptLines() : reader_([this] { read(); }) {}
    ~ScriptLines() { reader_.join(); }

    std::optional<std::string> next() {
        const std::lock_guard<std::mutex> guard(mutex_);
        if (lines_.empty()) return std::nullopt;
        std::string line = std::move(lines_.front());
        lines_.pop_front();
        return line;
    }

private:
    void read() {
        std::string line;
        do {
            if (!std::getline(std::cin, line)) line = "quit";
            const std::lock_guard<std::mutex> guard(mutex_);
            lines_.push_back(line);
        } while (line != "quit");
    }

    std::mutex mutex_;
    std::deque<std::string> lines_;
    std::thread reader_;
};

/// One of the editor's panels, drawn by ImGui to nowhere, and the person's mouse and keyboard.
class Screen {
public:
    using Panel = void (*)(ShellState*);

    Screen(ShellState* state, Panel panel) : state_(*state), panel_(panel) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.DisplaySize = ImVec2(1400.0F, 1600.0F);
        io.DeltaTime = 1.0F / 60.0F;
        io.IniFilename = nullptr;
        io.ConfigMacOSXBehaviors = false;
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        draw();
        draw();
    }
    ~Screen() { ImGui::DestroyContext(); }
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    void draw() {
        ImGui::NewFrame();
        handle_project_history_shortcuts(&state_);
        ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        panel_(&state_);
        ImGui::Render();
    }

    void point_at(const std::string& field) {
        const ImVec2 position = find(field);
        ImGui::GetIO().AddMousePosEvent(position.x, position.y);
        draw();
    }

    void mouse_button(bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        if (admit_event(&state_, event)) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        }
        draw();
    }

    void move_mouse(float distance) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.state = SDL_BUTTON_LMASK;
        const ImVec2 position = ImGui::GetIO().MousePos;
        if (admit_event(&state_, event)) {
            ImGui::GetIO().AddMousePosEvent(position.x + distance, position.y);
        }
        draw();
    }

    void type(const std::string& text) {
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = text.c_str();
        if (admit_event(&state_, event)) {
            ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
        }
        draw();
    }

    /// A key such as `Space` or `Ctrl+Z`, down or up.
    void key(const std::string& name, bool down) {
        struct Key {
            SDL_Keycode code;
            SDL_Scancode scancode;
            ImGuiKey gui;
        };
        static const std::map<std::string, Key> kKeys{
            {"Backspace", {SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE, ImGuiKey_Backspace}},
            {"Space", {SDLK_SPACE, SDL_SCANCODE_SPACE, ImGuiKey_Space}},
            {"S", {SDLK_S, SDL_SCANCODE_S, ImGuiKey_S}},
            {"Z", {SDLK_Z, SDL_SCANCODE_Z, ImGuiKey_Z}},
            {"Ctrl", {SDLK_LCTRL, SDL_SCANCODE_LCTRL, ImGuiKey_LeftCtrl}}};
        const std::size_t plus = name.find('+');
        const bool ctrl = plus != std::string::npos || name == "Ctrl";
        const Key& key = kKeys.at(name.substr(plus == std::string::npos ? 0U : plus + 1U));
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = key.code;
        event.key.scancode = key.scancode;
        event.key.mod = ctrl && down ? SDL_KMOD_LCTRL : SDL_KMOD_NONE;
        if (admit_event(&state_, event)) {
            // As ImGui_ImplSDL3_ProcessEvent does.
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, ctrl && down);
            ImGui::GetIO().AddKeyEvent(key.gui, down);
        }
        draw();
    }

private:
    /// Scrolls to the field, which belongs to the panel itself or to the first of its rows. A
    /// widget made of several has a `/` between its name and that of its part.
    ImVec2 find(const std::string& field) {
        ImGuiContext& gui = *ImGui::GetCurrentContext();
        const auto first_row = [row = 0](ImGuiID scope) {
            return ImHashData(&row, sizeof(row), scope);
        };
        // From the newest: to focus another window would close an open drop-down.
        for (int index = gui.Windows.Size - 1; index >= 0; --index) {
            ImGuiWindow* const window = gui.Windows[index];
            for (const ImGuiID scope :
                 {window->ID, first_row(window->ID),
                  first_row(ImHashStr("Mesh Weights", 0, window->ID))}) {
                ImGuiID id = scope;
                std::istringstream parts(field);
                for (std::string part; std::getline(parts, part, '/');) {
                    id = ImHashStr(part.c_str(), 0, id);
                }
                ImGui::FocusWindow(window);
                draw();
                gui.NavId = id;
                draw();
                if (gui.NavId != id || !gui.NavIdIsAlive) continue;
                ImGui::ScrollToRect(window, rect_of_nav_item());
                draw();
                draw();
                const ImRect rect = rect_of_nav_item();
                return ImVec2(
                    rect.Min.x + std::min(20.0F, rect.GetWidth() / 2.0F), rect.GetCenter().y);
            }
        }
        throw std::runtime_error("no field " + field);
    }

    static ImRect rect_of_nav_item() {
        const ImGuiContext& gui = *ImGui::GetCurrentContext();
        return ImGui::WindowRectRelToAbs(
            gui.NavWindow, gui.NavWindow->NavRectRel[gui.NavLayer]);
    }

    ShellState& state_;
    Panel panel_;
};

struct Edit {
    std::string bone;
    double time{0.0};
    double angle{0.0};
};

class Host {
public:
    explicit Host(const char* project) {
        state_.project_path = project_path_to_open(project);
        require(reload_project(&state_), state_.error_message);
        state_.live.server.probe = [this](std::string_view point, std::string_view kind) {
            if (point == crash_point_ && kind == crash_kind_) std::_Exit(9);
            if (point == "handled" && kind == "snapshot" && edits_after_snapshot_ > 0) {
                --edits_after_snapshot_;
                edit(edit_after_snapshot_);
                edit_after_snapshot_.time += 0.01;
            }
        };
    }

    void tick(double elapsed_seconds) {
        tick_live_project(&state_, elapsed_seconds);
        // As the dialogs of a drawn frame do.
        if (!state_.live.disk_prompt.has_value()) tick_dirty_intent(&state_);
        if (screen_.has_value() && !minimized_) screen_->draw();
        sync_shell_from_editor_session_if_revised(&state_);
        advance_timeline_playback(&state_, elapsed_seconds);
        if (ticks_to_wait_ > 0) --ticks_to_wait_;
    }

    bool waiting() const { return ticks_to_wait_ > 0; }

    json::Value run(const std::string& line) {
        std::istringstream words(line);
        const auto word = [&] {
            std::string value;
            require(static_cast<bool>(words >> value), "incomplete: " + line);
            return value;
        };
        const auto number = [&] { return std::stod(word()); };
        const auto on = [&] { return word() == "on"; };
        const auto rest = [&] {
            std::string value;
            std::getline(words >> std::ws, value);
            return value;
        };
        const auto edit_argument = [&] {
            Edit edit;
            edit.bone = word();
            edit.time = number();
            edit.angle = number();
            return edit;
        };
        const std::string verb = word();
        bool ok = true;
        if (verb == "state") {
            return state_value();
        } else if (verb == "text") {
            return string_value(serialize_project(*state_.session.project()));
        } else if (verb == "camera") {
            state_.viewport.pan_x = number();
            state_.viewport.pan_y = number();
            state_.viewport.zoom = number();
        } else if (verb == "edit") {
            edit(edit_argument());
        } else if (verb == "undo") {
            ok = undo_project_change(&state_);
        } else if (verb == "redo") {
            ok = redo_project_change(&state_);
        } else if (verb == "save") {
            ok = save_project_file(&state_, true);
        } else if (verb == "reload") {
            ok = reload_project(&state_);
        } else if (verb == "saveas") {
            ok = apply_save_as(&state_, word());
        } else if (verb == "open") {
            state_.pending_file_application.emplace();
            state_.pending_file_application->action = FileAction::Open;
            state_.pending_file_application->path = word();
            ok = apply_pending_file_action(&state_);
        } else if (verb == "save-after-replacing") {
            std::filesystem::rename(word(), state_.project_path);
            ok = save_project_file(&state_, true);
            return object_value({{"saved", bool_value(ok)}});
        } else if (verb == "disk") {
            require(state_.live.disk_prompt.has_value(), "nothing was asked");
            resolve_disk_change(
                &state_, word() == "load" ? DiskChangeChoice::Load : DiskChangeChoice::Keep);
            ok = !state_.live.disk_prompt.has_value();
        } else if (verb == "gesture") {
            if (word() == "begin") {
                state_.animation_duration_gesture.emplace();
                state_.animation_duration_gesture->transaction = state_.session.begin_edit(
                    {EditKind::EditProperty, "Drag", {}, false});
            } else {
                cancel_authoring_gestures(&state_, "live host");
            }
        } else if (verb == "deciding") {
            state_.new_project_form.reset();
            if (on()) state_.new_project_form.emplace();
        } else if (verb == "block") {
            state_.agent_control.terminated = on();
            state_.agent_control.paused = state_.agent_control.terminated;
        } else if (verb == "reject") {
            state_.agent_control.review_queue.clear();
        } else if (verb == "input") {
            note_person_input(&state_);
        } else if (verb == "idle") {
            state_.live.seconds_since_input = number();
        } else if (verb == "follow") {
            state_.live.follow_agent_edits = on();
        } else if (verb == "play") {
            if (on() != state_.timeline_playing) toggle_timeline_playback(&state_);
        } else if (verb == "animation") {
            ok = set_selected_animation(&state_, word(), "host", true, false);
        } else if (verb == "seek") {
            ok = scrub_timeline_time(&state_, number(), "host", true);
        } else if (verb == "select") {
            ok = word() == "bone" ? state_.selection.replace(BoneSelection{word()})
                                  : select_rotate_key(word(), number());
        } else if (verb == "on-snapshot") {
            edits_after_snapshot_ = static_cast<int>(number());
            require(word() == "edit", "on-snapshot takes an edit");
            edit_after_snapshot_ = edit_argument();
        } else if (verb == "crash") {
            crash_kind_ = word();
            crash_point_ = word();
        } else if (verb == "new") {
            state_.pending_file_application.emplace();
            state_.pending_file_application->action = FileAction::New;
            state_.pending_file_application->path = word();
            state_.pending_file_application->skeleton_path = word();
            state_.pending_file_application->atlas_paths = {word()};
            ok = apply_pending_file_action(&state_);
        } else if (verb == "leave") {
            begin_session_intent(&state_, SessionIntent::Quit);
        } else if (verb == "unsaved") {
            resolve_dirty_intent(
                &state_,
                word() == "save" ? DirtyIntentResponse::Save : DirtyIntentResponse::Cancel);
        } else if (verb == "socket") {
            require(socket_.start(static_cast<int>(number())), "the socket runs already");
            state_.agent_server = &socket_;
        } else if (verb == "panel") {
            show_panel(word());
        } else if (verb == "minimize") {
            minimized_ = on();
        } else if (verb == "click") {
            screen().point_at(rest());
            for (const bool down : {true, false, true, false}) screen().mouse_button(down);
        } else if (verb == "type") {
            screen().type(rest());
        } else if (verb == "key") {
            const std::string name = word();
            for (const bool down : {true, false}) screen().key(name, down);
        } else if (verb == "press" || verb == "push" || verb == "drag") {
            screen().point_at(rest());
            screen().mouse_button(true);
            if (verb == "push") screen().mouse_button(false);
            if (verb == "drag") screen().move_mouse(20.0F);
        } else if (verb == "leave-window") {
            SDL_Event event{};
            event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
            (void)admit_event(&state_, event);
        } else if (verb == "release") {
            screen().mouse_button(false);
        } else if (verb == "wait") {
            ticks_to_wait_ = static_cast<int>(number());
        } else {
            throw std::runtime_error("unknown line: " + line);
        }
        return object_value({{"ok", bool_value(ok)}});
    }

    json::Value state_value() const {
        json::Value::Array selection;
        for (const SelectionItem& item : state_.selection.items()) {
            if (const auto* bone = std::get_if<BoneSelection>(&item)) {
                selection.push_back(string_value(bone->bone_name));
            }
        }
        json::Value activity;
        if (!state_.agent_control.activity_log.empty()) {
            const AgentActivityEntry& entry = state_.agent_control.activity_log.back();
            activity = object_value(
                {{"op", string_value(entry.op)},
                 {"ok", bool_value(entry.ok)},
                 {"message", string_value(entry.message)},
                 {"animation", string_value(entry.focus_animation)},
                 {"time", entry.focus_time ? number_value(*entry.focus_time) : json::Value()}});
        }
        return object_value(
            {{"serving", bool_value(state_.live.server.serving())},
             {"reason", string_value(state_.live.not_serving_reason)},
             {"dirty", bool_value(state_.session.dirty())},
             {"shown_dirty", bool_value(state_.project_dirty)},
             {"undo_count", number_value(state_.session.undo_count())},
             {"undo", string_value(std::string(state_.session.undo_label()))},
             {"redo", string_value(std::string(state_.session.redo_label()))},
             {"animation", string_value(state_.selected_animation_name)},
             {"time", number_value(state_.timeline_time_seconds)},
             {"playing", bool_value(state_.timeline_playing)},
             {"camera",
              array_value(
                  {number_value(state_.viewport.pan_x),
                   number_value(state_.viewport.pan_y),
                   number_value(state_.viewport.zoom)})},
             {"selection", array_value(std::move(selection))},
             {"selected_keys", number_value(state_.timeline_editor.selected_keys.size())},
             {"status", string_value(state_.status_message)},
             {"chip", string_value(agent_chip(state_).text)},
             {"seconds_since_input", number_value(state_.live.seconds_since_input)},
             {"activity", std::move(activity)},
             {"activity_count", number_value(state_.agent_control.activity_log.size())},
             {"reviews", number_value(state_.agent_control.review_queue.size())},
             {"disk_prompt", bool_value(state_.live.disk_prompt.has_value())},
             {"unsaved_prompt", bool_value(state_.dirty_intent.has_value())},
             {"exits", bool_value(state_.should_exit)},
             {"error", string_value(state_.error_message)},
             {"typing", bool_value(screen_.has_value() && ImGui::GetIO().WantTextInput)},
             {"popup",
              bool_value(
                  screen_.has_value() &&
                  ImGui::IsPopupOpen(
                      "", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))},
             {"dragging",
              bool_value(
                  screen_.has_value() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                  authoring_gesture_active(state_))}});
    }

private:
    Screen& screen() {
        require(screen_.has_value(), "no panel is shown");
        return *screen_;
    }

    void show_panel(const std::string& name) {
        screen_.reset();
        require(set_selected_animation(&state_, "idle", "host", true, false), "no idle");
        if (name == "events") {
            state_.selected_timeline_track_id = "global:events";
            screen_.emplace(&state_, [](ShellState* state) { draw_timeline_window(state); });
        } else if (name == "colors") {
            state_.selected_timeline_track_id = "slot:0:Color";
            screen_.emplace(&state_, [](ShellState* state) { draw_timeline_window(state); });
        } else if (name == "project") {
            screen_.emplace(&state_, draw_project_window);
        } else if (name == "constraints") {
            screen_.emplace(&state_, draw_constraints_window);
        } else {
            require(name == "weights", "no panel " + name);
            const auto& skeleton = *state_.session.runtime_data();
            const PreviewAttachmentSelection mesh{
                *skeleton.find_slot_index("body"), *skeleton.find_skin_index("mesh_base"),
                "body_mesh"};
            require(
                apply_attachment_selection_to_preview_slot(&state_, mesh, "host", false, false),
                "no body_mesh");
            select_attachment(&state_, mesh, "host", false);
            require(viewport_ffd::select_vertex(&state_, 1U, false), "no vertex 1");
            screen_.emplace(&state_, draw_inspector_window);
        }
    }

    /// The person's edit. Its control state is not the agent's.
    void edit(const Edit& edit) {
        AgentControlState person;
        AgentCommandContext context{state_.session, person};
        const AgentDispatchResult result = AgentCommandDispatcher::dispatch(
            context,
            object_value(
                {{"op", string_value("set_transform")},
                 {"args",
                  object_value(
                      {{"animation", string_value("idle")},
                       {"bone", string_value(edit.bone)},
                       {"channel", string_value("rotate")},
                       {"time", number_value(edit.time)},
                       {"angle", number_value(edit.angle)}})}}));
        require(result.ok, result.message);
        sync_shell_from_editor_session(&state_);
    }

    bool select_rotate_key(const std::string& bone, double time) {
        const auto& skeleton = *state_.session.runtime_data();
        for (const TimelineTrackRow& track :
             build_timeline_tracks(skeleton, *selected_animation(state_))) {
            if (track.transform_channel != TransformTimelineChannel::Rotate ||
                skeleton.bones()[*track.bone_index].name != bone) {
                continue;
            }
            for (std::size_t index = 0; index < track.key_times.size(); ++index) {
                if (std::abs(track.key_times[index] - time) < 1e-6) {
                    state_.timeline_editor.selected_keys = {timeline_key_ref(track, index)};
                    return true;
                }
            }
        }
        return false;
    }

    ShellState state_;
    AgentSocketServer socket_;
    std::optional<Screen> screen_;
    bool minimized_{false};
    std::string crash_kind_;
    std::string crash_point_;
    int edits_after_snapshot_{0};
    Edit edit_after_snapshot_;
    int ticks_to_wait_{0};
};

/// Only answers belong on stdout; the agent socket reports there as well.
std::ostream& answers() {
    static std::ostream stream(std::cout.rdbuf(std::cerr.rdbuf()));
    return stream;
}

void print(const json::Value& value) {
    answers() << json::serialize_compact(value) << std::endl;
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "usage: marrow_live_host <project>");
    using Clock = std::chrono::steady_clock;
    Host host(argv[1]);
    host.tick(0.0);
    print(host.state_value());

    ScriptLines lines;
    std::optional<std::string> line;
    for (Clock::time_point last = Clock::now();;) {
        const Clock::time_point now = Clock::now();
        host.tick(std::chrono::duration<double>(now - last).count());
        last = now;
        if (line.has_value() && !host.waiting()) {
            print(object_value({{"ok", bool_value(true)}}));
            line.reset();
        }
        while (!host.waiting() && (line = lines.next()).has_value()) {
            if (*line == "quit") return 0;
            json::Value answer;
            try {
                answer = host.run(*line);
            } catch (const std::exception& error) {
                answer = object_value(
                    {{"ok", bool_value(false)}, {"error", string_value(error.what())}});
            }
            if (!host.waiting()) print(answer);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
