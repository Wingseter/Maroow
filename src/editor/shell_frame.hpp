#pragma once

namespace marrow::editor::shell {

struct ShellState;

// Execute one production shell frame inside an already-begun ImGui frame.
// The host owns frame begin/end, input, surface acquisition and presentation.
// Playback uses ImGui's DeltaTime, including the backend's clamping. Call exactly
// once per frame.
void draw_shell_frame(ShellState& state);

} // namespace marrow::editor::shell
