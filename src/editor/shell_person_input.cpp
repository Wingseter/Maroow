#include "shell_person_input.hpp"

#include <optional>
#include <string_view>

#include "imgui.h"
#include "imgui_internal.h"

#include "shell_live_project.hpp"
#include "shell_state.hpp"

namespace marrow::editor::shell {

namespace {

/// @brief How many popups stay open when the drop-down or colour picker is closed. Unset when
/// there is none.
std::optional<int> popups_below_drop_down(const ImGuiContext& gui) {
    for (int index = 0; index < gui.OpenPopupStack.Size; ++index) {
        const ImGuiWindow* window = gui.OpenPopupStack[index].Window;
        const std::string_view name = window != nullptr ? window->Name : "";
        // ImGui tells them from menus and dialogs only by the names of their windows.
        for (const std::string_view prefix : {"##Combo_", "##Popup_"}) {
            if (name.substr(0U, prefix.size()) == prefix) {
                return index;
            }
        }
    }
    return std::nullopt;
}

void note_window_left(ShellState* state) {
    // What is typed into a number field after its edit was cancelled is ignored.
    if (cancel_authoring_gestures(state, "window focus lost") && widget_in_use() &&
        !ImGui::IsAnyMouseDown()) {
        close_widget(state, TypedValue::Drop);
    }
}

} // namespace

bool admit_event(ShellState* state, const SDL_Event& event) {
    bool typed = false;
    switch (event.type) {
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            note_window_left(state);
            return true;
        case SDL_EVENT_KEY_DOWN: {
            const bool save = event.key.key == SDLK_S &&
                (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
            // Dropped, Shift would be missing from the click that follows.
            const bool modifier = event.key.scancode >= SDL_SCANCODE_LCTRL &&
                event.key.scancode <= SDL_SCANCODE_RGUI;
            typed = !save && !modifier;
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_TEXT_EDITING:
            typed = true;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            state->live.keys_wait_for_click = false;
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (event.motion.state == 0) {
                // A pointer that passes over the window, not a drag.
                return true;
            }
            break;
        default:
            return true;
    }
    note_person_input(state);
    if (!typed || !state->live.keys_wait_for_click) {
        return true;
    }
    state->status_message = "The field is closed. Click to go on";
    return false;
}

bool widget_in_use() {
    const ImGuiContext* gui = ImGui::GetCurrentContext();
    if (gui == nullptr) {
        return false;
    }
    const ImGuiDeactivatedItemData& left = gui->DeactivatedItemData;
    const bool value_to_come = left.ID != 0U && left.ElapseFrame > gui->FrameCount;
    return gui->ActiveId != 0U || value_to_come || popups_below_drop_down(*gui).has_value();
}

void close_widget(ShellState* state, TypedValue typed) {
    ImGuiContext& gui = *ImGui::GetCurrentContext();
    ImGui::ClearActiveID();
    if (const std::optional<int> remaining = popups_below_drop_down(gui)) {
        ImGui::ClosePopupToLevel(*remaining, true);
    }
    if (typed == TypedValue::Drop) {
        gui.InputTextDeactivatedState.ID = 0U;
        gui.DeactivatedItemData.ID = 0U;
    }
    state->live.keys_wait_for_click = true;
}

} // namespace marrow::editor::shell
