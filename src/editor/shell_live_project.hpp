#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "marrow/editor/agent_control.hpp"
#include "project_live.hpp"
#include "shell_widgets.hpp"

namespace marrow::editor::shell {

struct ShellState;

/// The question which version counts, the file's or the unsaved one of the editor.
struct DiskChangePrompt {
    /// Why the last answer could not be carried out.
    std::string error;
    /// Whether the popup was opened for it.
    bool opened{false};
};

constexpr char kDiskChangeModal[] = "File Changed##disk_change";

enum class DiskChangeChoice {
    Load,
    Keep,
};

/// The view follows agents' edits once the person, without unsaved work, has left the editor
/// alone for so long.
constexpr double kFollowAfterSeconds = 3.0;

/// The editor closes a field or a drop-down that keeps something waiting once the person has
/// left it alone for so long.
constexpr double kCloseWidgetAfterSeconds = 10.0;

/// The editor's side of the `marrow` commands on the project it has open.
struct LiveProjectState {
    live::Server server;
    /// Why commands do not reach this editor while the server does not serve.
    std::string not_serving_reason;
    /// The project the server's home was last looked up for; empty when it has no file.
    std::filesystem::path source_path;
    double seconds_since_check{0.0};
    double seconds_since_input{kFollowAfterSeconds};
    /// The number of the last frame that ImGui drew, and for how long it has been the last.
    int last_frame{0};
    double seconds_since_frame{0.0};
    /// Whether what the person types is dropped until they press a mouse button.
    bool keys_wait_for_click{false};
    bool follow_agent_edits{true};
    /// Tokens of the texts from which agents' saved commits started, the newest last, and of
    /// the file text that the last of these saves wrote. See `may_save`.
    std::vector<std::string> saved_from;
    std::string saved_last;
    std::optional<DiskChangePrompt> disk_prompt;
    /// The rig that a version of the project file names which could not be loaded: a checkout
    /// may write the project first. Empty otherwise.
    std::vector<std::filesystem::path> awaited_rig;
    /// Size and write time of the project file and the awaited rig when they were last read.
    std::vector<std::pair<std::uintmax_t, std::filesystem::file_time_type>> seen_files;
    /// The same of a version that waits until nobody is in the middle of an edit.
    std::vector<std::pair<std::uintmax_t, std::filesystem::file_time_type>> waiting_files;
    /// Whether the rig files changed into something that cannot be loaded.
    bool rig_failed{false};
};

/// @brief Answers the commands that wait, takes over files that changed, and keeps the project
/// served. Once per loop iteration, also when no frame is drawn.
void tick_live_project(ShellState* state, double elapsed_seconds);

/// @brief Has to be called for each key, click or drag of the person in the editor.
void note_person_input(ShellState* state);

/// @brief Whether the person is choosing what happens to the project. A commit that lands
/// under "Save changes?" would change what the answer means.
bool person_deciding(const ShellState& state);

/// @brief The project file as `marrow` names it: a link is followed. `path` itself when that
/// fails, so that opening it reports why.
std::filesystem::path project_path_to_open(const std::filesystem::path& path);

/// @brief Asks the person about a version of the project file that the editor has not seen.
void ask_about_disk_change(ShellState* state);

/// @brief Carries out the answer on what the file holds by now. The prompt stays when that
/// fails.
void resolve_disk_change(ShellState* state, DiskChangeChoice choice);

/// @brief Moves the view to where an agent's edit can be seen.
void show_agent_edit(ShellState* state, const marrow::editor::AgentActivityEntry& edit);

struct AgentChip {
    std::string text;
    widgets::ChipTone tone{widgets::ChipTone::Neutral};
};

/// @brief What the menu bar says about agents, the most pressing thing first.
AgentChip agent_chip(const ShellState& state);

} // namespace marrow::editor::shell
