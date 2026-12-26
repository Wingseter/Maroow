#pragma once

#include <SDL3/SDL_events.h>

namespace marrow::editor::shell {

struct ShellState;

/// @brief Shows an event of the window to the editor before ImGui gets it.
/// @return Whether ImGui may have it. After the editor closed a field by itself, what the
/// person types on goes nowhere until they press a mouse button: the keys would be shortcuts.
bool admit_event(ShellState* state, const SDL_Event& event);

/// @brief Whether a widget is pressed, a drop-down or colour picker open, or the text cursor in
/// a field.
///
/// Nothing may replace the project then. Panels find what a widget edits by its position, and
/// a field writes the text it shows, whatever the project holds by now.
bool widget_in_use();

/// @brief What becomes of a value that was typed but not handed in yet.
enum class TypedValue {
    /// The field hands it in when it is drawn next, as after a click elsewhere.
    Keep,
    Drop,
};

/// @brief Takes the widget out of the person's hands. Dialogs stay open.
void close_widget(ShellState* state, TypedValue typed);

} // namespace marrow::editor::shell
