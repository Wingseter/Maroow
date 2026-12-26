#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "marrow/editor/project.hpp"
#include "marrow/runtime/animation_state.hpp"

namespace marrow::editor {

/**
 * @brief Classifies an authoring operation for history presentation and merging.
 */
enum class EditKind {
    Generic,
    MoveBone,
    AddKeyframe,
    RemoveKeyframe,
    EditProperty,
    PreviewComposition,
};

/**
 * @brief Describes which session-owned state an edit is expected to affect.
 */
enum class EditImpact : std::uint8_t {
    None = 0U,
    Project = 1U << 0U,
    Runtime = 1U << 1U,
    Preview = 1U << 2U,
};

constexpr EditImpact operator|(EditImpact left, EditImpact right) noexcept {
    return static_cast<EditImpact>(
        static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
}

constexpr EditImpact operator&(EditImpact left, EditImpact right) noexcept {
    return static_cast<EditImpact>(
        static_cast<std::uint8_t>(left) & static_cast<std::uint8_t>(right));
}

constexpr bool has_edit_impact(EditImpact impacts, EditImpact impact) noexcept {
    return (impacts & impact) != EditImpact::None;
}

struct EditDescriptor {
    EditKind kind{EditKind::Generic};
    std::string label;
    std::string merge_key;
    bool allow_merge{false};
    EditImpact impacts{EditImpact::Project | EditImpact::Runtime | EditImpact::Preview};
};

using EditTransactionDescriptor = EditDescriptor;

/**
 * @brief One transient attachment choice applied only to the editor preview.
 */
struct PreviewAttachmentOverride {
    std::optional<std::size_t> skin_index;
    std::string attachment_name;
};

/**
 * @brief UI-independent playback and preview-composition state.
 */
struct PreviewState {
    std::string animation_name;
    double time_seconds{0.0};
    bool loop{true};
    bool playing{false};
    bool queue_enabled{false};
    std::string queued_animation_name;
    double queue_delay{0.0};
    std::optional<double> mix_duration;
    bool reverse{false};
    std::vector<std::string> skin_names;
    std::vector<std::optional<PreviewAttachmentOverride>> slot_overrides;
    std::map<std::string, double, std::less<>> direct_parameter_values;
    std::optional<std::string> active_expression;
    double synthetic_amplitude{0.0};
    std::string synthetic_phoneme;
};

enum class SessionErrorCode {
    NoProject,
    TransactionAlreadyActive,
    InvalidTransaction,
    HistoryEmpty,
    RuntimeBuildFailed,
    PreviewUpdateFailed,
    /// @brief A project text differs from what this build writes for the same project.
    TextNotCanonical,
};

struct SessionError {
    SessionErrorCode code{SessionErrorCode::InvalidTransaction};
    std::string message;
    std::optional<runtime::json::LoadError> detail;

    /// @brief Formats the session error and any underlying runtime diagnostic.
    std::string format() const;
};

struct SessionResult {
    bool changed{false};
    std::optional<SessionError> error;

    explicit operator bool() const noexcept { return !error.has_value(); }
};

/// @brief How the session differed from the start of an edit group when the group ended.
struct EditGroupResult {
    bool project_changed{false};
    bool preview_changed{false};
    std::optional<SessionError> error;

    explicit operator bool() const noexcept { return !error.has_value(); }
};

/**
 * @brief One animation-catalog mutation owned by EditorSession.
 *
 * Create uses `destination_animation`, delete uses `source_animation`, and
 * duplicate/rename use both names.
 */
enum class AnimationCatalogEditKind {
    Create,
    Duplicate,
    Rename,
    Delete,
};

struct AnimationCatalogEdit {
    AnimationCatalogEditKind kind{AnimationCatalogEditKind::Create};
    std::string source_animation;
    std::string destination_animation;
};

class EditorSessionShellBinding;

/**
 * @brief Owns UI-independent editor authoring, runtime preview, and history state.
 *
 * EditorSession is single-writer and move-only. An EditTransaction must not
 * outlive its session, and only one transaction may be active at a time.
 */
class EditorSession {
public:
    class EditTransaction;

    EditorSession();
    ~EditorSession();

    EditorSession(EditorSession&&) noexcept;
    EditorSession& operator=(EditorSession&&) noexcept;
    EditorSession(const EditorSession&) = delete;
    EditorSession& operator=(const EditorSession&) = delete;

    /**
     * @brief Builds a new in-memory project around an existing rig and adopts it.
     *
     * Writes nothing: the session becomes dirty immediately, so the caller must
     * save before the project exists on disk. The referenced skeleton and atlases
     * must already exist and load -- this adopts an existing rig and never authors
     * one. A failure leaves any current session entirely unchanged.
     *
     * @return The attempted load result, carrying the load error on failure.
     */
    ProjectLoadResult create(const MinimalProjectOptions& options);
    /**
     * @brief Discards the session's project, runtime, preview and history.
     *
     * Bumps all three revisions rather than resetting them, so an observer
     * comparing a cached revision cannot mistake a closed session for an
     * unchanged one. The session stays reusable: a later `open` succeeds.
     *
     * @return `false` when an edit transaction is active; the session is then unchanged.
     */
    bool close();
    /**
     * @brief Opens a project and replaces the session atomically on success.
     * @return The attempted load result. A failed open leaves current state unchanged.
     */
    ProjectLoadResult open(const std::filesystem::path& path);
    /**
     * @brief Opens a project from `text`, as `open` would if the file at `path` held it.
     *
     * The file is not read and need not exist. Its directory is where the project's
     * relative references start.
     */
    ProjectLoadResult open_text(const std::filesystem::path& path, std::string text);
    /**
     * @brief Reloads the currently opened project from its source path.
     * @return The attempted load result. A failed reload leaves current state unchanged.
     */
    ProjectLoadResult reload();
    /**
     * @brief Reloads the project's runtime sources from disk and swaps them atomically.
     *
     * Loads the skeleton document and every atlas, rebuilds runtime data and
     * rebinds the preview entirely into locals; the session is mutated only after
     * all of them have succeeded. A failure leaves the session unchanged --
     * including the invariant that `runtime_data()` is derived from
     * `base_skeleton_document()`, which a swap-then-roll-back can violate without
     * any return code revealing it.
     *
     * Bumps the runtime and preview revisions on success. The authored project is
     * untouched, so `project_revision()` does not move and history stays valid.
     *
     * @return Failure when no project is open, an edit transaction is active, a
     *         source fails to load, the runtime fails to build, or the preview
     *         fails to rebind.
     */
    SessionResult adopt_runtime_sources();
    /**
     * @brief Replaces the project by the one `text` describes, as one undo step.
     *
     * Assets, preview state and playback stay as they are. The text must name the same
     * skeleton and atlases; it is taken as a finished project, so nothing is extended or
     * synchronized on the way in. A failure leaves the session unchanged.
     *
     * @param exact Refuse with `TextNotCanonical` a text that this build would write
     *        differently, so that nothing another build put there is lost silently.
     * @return `changed` false, and no undo step, when the project already is that one.
     */
    SessionResult adopt_project_text(
        std::string_view text,
        EditDescriptor descriptor,
        bool exact);
    /**
     * @brief Records that the project file holds `text` now, though this session did not
     *        write it. The project itself is not touched; `dirty()` compares with `text`.
     */
    void note_project_file_text(std::string text);
    /**
     * @brief Saves the project, using its source path when `path` is empty.
     *
     * Writes through a temporary file and an atomic rename, and rebases every
     * project-relative reference so a Save As into another directory produces a
     * project that still opens. See `rebase_project_paths`. `may_replace` is
     * `save_project`'s.
     */
    ProjectSaveResult save(
        const std::filesystem::path& path = {},
        const std::function<bool(const std::filesystem::path&)>& may_replace = {});
    /**
     * @brief Exports the current authored runtime bundle.
     */
    ProjectExportResult export_runtime(const ProjectExportOptions& options = {}) const;

    bool has_project() const noexcept;
    const ProjectData* project() const noexcept;
    const runtime::json::Document* base_skeleton_document() const noexcept;
    const runtime::SkeletonData* runtime_data() const noexcept;
    const std::vector<std::shared_ptr<const runtime::AtlasData>>& atlas_data() const noexcept;

    const PreviewState& preview_state() const noexcept;
    const runtime::Skeleton* preview_skeleton() const noexcept;
    const runtime::AnimationState* preview_animation_state() const noexcept;
    const std::vector<runtime::AnimationEvent>& preview_events() const noexcept;
    runtime::RootMotionDelta preview_root_motion_delta() const noexcept;
    runtime::RootMotionDelta preview_root_motion_total() const noexcept;

    bool select_animation(std::string_view animation_name, bool reset_time = true);
    /** @brief Clears animation playback and shows the immutable setup pose. */
    bool select_setup_pose();
    bool seek(double time_seconds);
    bool advance(double delta_seconds);
    /**
     * @brief Advances expression fades and lip filters without moving animation time.
     *
     * Parameter Modeling mode calls this while playback is paused.
     */
    bool advance_parameter_state(double delta_seconds);
    void set_playing(bool playing) noexcept;
    bool set_loop(bool loop);
    bool set_reverse(bool reverse);
    bool set_queue(
        std::string_view animation_name,
        double delay_seconds,
        std::optional<double> mix_duration = std::nullopt);
    bool clear_queue();

    /**
     * @brief Records an undoable transient skin-composition change.
     */
    SessionResult set_preview_skins(
        std::vector<std::string> skin_names,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Change preview skins",
            "preview-skins",
            true,
            EditImpact::Preview});
    /**
     * @brief Records an undoable transient slot-attachment override.
     */
    SessionResult set_preview_attachment(
        std::size_t slot_index,
        std::optional<std::size_t> skin_index,
        std::string attachment_name,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Change preview attachment",
            "preview-attachment",
            true,
            EditImpact::Preview});
    SessionResult reset_preview_attachment(
        std::size_t slot_index,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Reset preview attachment",
            "preview-attachment",
            true,
            EditImpact::Preview});

    /** @brief Records an undoable, non-persistent direct parameter preview edit. */
    SessionResult set_preview_parameter_value(
        std::string parameter_id,
        double value,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Change preview parameter",
            "preview-parameter",
            true,
            EditImpact::Preview});
    /**
     * @brief Evaluates a direct parameter edit against a copy of the live preview.
     *
     * The copied expression stack and lip-filter state are applied without
     * changing history, dirty state, or any session revision. This is the
     * validation path used by Agent dry-runs.
     */
    std::optional<double> evaluate_preview_parameter_value(
        std::string_view parameter_id,
        double value) const;
    SessionResult set_preview_expression(
        std::optional<std::string> expression_id,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Change preview expression",
            "preview-expression",
            false,
            EditImpact::Preview});
    SessionResult set_preview_lip_input(
        double amplitude,
        std::string phoneme,
        EditDescriptor descriptor = {
            EditKind::PreviewComposition,
            "Change synthetic lip input",
            "preview-lip-input",
            true,
            EditImpact::Preview});

    /**
     * @brief Applies one catalog edit and its preview selection/queue remap atomically.
     *
     * Rename remaps matching current and queued animation references. Delete
     * selects the project's replacement animation when necessary and removes a
     * queue that references the deleted animation. The preview state is stored
     * in the same undo/redo snapshot as the project mutation.
     */
    SessionResult edit_animation_catalog(
        AnimationCatalogEdit edit,
        EditDescriptor descriptor = {
            EditKind::EditProperty,
            "Edit animation catalog",
            "animation-catalog",
            false,
            EditImpact::Project | EditImpact::Runtime | EditImpact::Preview});

    EditTransaction begin_edit(EditDescriptor descriptor);
    bool transaction_active() const noexcept;

    /**
     * @brief Starts a group: every edit until `end_edit_group()` is kept or undone as one.
     *
     * Edits inside the group take effect at once but record no history. Whatever a
     * transaction blocks because it replaces the project or uses the history, such as
     * undo, save and reload, is blocked until the group ends.
     *
     * @return Failure when no project is open or an edit or another group is active.
     */
    SessionResult begin_edit_group();
    /**
     * @brief Ends the group.
     *
     * With `keep` the edits become one undo entry named `label`, or none when nothing
     * differs. Without it the project, runtime and preview return to where the group
     * began, and both history stacks are as they were.
     *
     * @return What had changed, also when it was undone. Failure when no group is
     *         active, one of its edits is still active, or the state cannot be restored.
     */
    EditGroupResult end_edit_group(bool keep, std::string label = {});
    bool edit_group_active() const noexcept;

    SessionResult undo();
    SessionResult redo();
    bool can_undo() const noexcept;
    bool can_redo() const noexcept;
    std::size_t undo_count() const noexcept;
    std::size_t redo_count() const noexcept;
    std::string_view undo_label() const noexcept;
    std::string_view redo_label() const noexcept;
    /**
     * @brief Reverts the most recent edit WITHOUT making it redoable.
     *
     * `undo()` is the user's action and is redoable by definition: it pops the
     * entry, applies it, and pushes it onto the redo stack. That is right for a
     * person stepping back and wrong for an internal rollback, whose meaning is
     * *"this never happened"* rather than *"the user stepped back one"*. A
     * rollback that calls `undo()` leaves the reverted transaction sitting on the
     * redo stack, so the next Redo re-applies half of an operation that failed --
     * measured in MAR-190, where a commit failure after `UpdateProvenance` left
     * the files rolled back and the provenance edit armed for replay.
     *
     * Discards ONLY the entry it reverts. The user's existing redo stack is left
     * exactly as it was: `clear_history()` is the wrong tool here because it
     * destroys both stacks, which would trade one history defect for a worse one.
     *
     * `project_revision()` still advances, deliberately -- it counts CHANGES to
     * the project in either direction and is a change detector, not a state
     * identifier, so it is monotonic by design.
     *
     * @return Failure when a transaction is active or there is nothing to revert.
     */
    SessionResult revert_last_edit();

    /**
     * @brief Sets the redo stack aside so a SPECULATIVE edit can give it back.
     *
     * Committing any edit clears the redo stack -- correct and universal, because
     * a new edit invalidates the branch the user could have redone into. But an
     * edit that is about to be rolled back is not a new branch: if it fails, the
     * user must be left exactly where they were, and `revert_last_edit()` alone
     * cannot restore what `commit` already discarded.
     *
     * So the pair is: stash before the speculative edit, `restore_stashed_redo()`
     * if it is rolled back, `drop_redo_stash()` if it stands. Without the stash a
     * failed reimport silently destroyed a redo stack the user built before they
     * ever opened it -- MAR-190's V9 measures exactly that.
     *
     * One slot, and the session is single-writer, so these do not nest. A second
     * stash before a restore overwrites the first; both are no-ops during an
     * active transaction, matching `clear_history()`.
     */
    void stash_redo_stack() noexcept;
    /** @brief Puts a stashed redo stack back, replacing the current one. */
    void restore_stashed_redo() noexcept;
    /** @brief Discards a stashed redo stack; the speculative edit stands. */
    void drop_redo_stash() noexcept;

    void clear_history() noexcept;

    bool dirty() const noexcept;
    /**
     * @brief The project file's text as this session last read or wrote it.
     *
     * Empty for a project that was never on disk. When the file holds anything else,
     * somebody else wrote it since.
     */
    const std::string& project_file_text() const noexcept;
    std::uint64_t project_revision() const noexcept;
    std::uint64_t runtime_revision() const noexcept;
    std::uint64_t preview_revision() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    ProjectLoadResult& mutable_load_result();
    runtime::Skeleton* mutable_preview_skeleton() noexcept;
    runtime::AnimationState* mutable_preview_animation_state() noexcept;
    bool sync_preview_state(const PreviewState& state);
    SessionResult commit_external_edit(
        const ProjectData& before_project,
        const PreviewState& before_preview,
        EditDescriptor descriptor,
        bool runtime_is_current);
    SessionResult rebuild_runtime_without_history();
    void keep_replaced_runtime(bool keep);

    friend class EditorSessionShellBinding;
};

/**
 * @brief A non-nestable RAII edit scoped to one EditorSession.
 *
 * Destroying an uncommitted transaction cancels it and restores its project
 * and preview snapshots. Runtime validation and rebinding happen at commit.
 */
class EditorSession::EditTransaction {
public:
    EditTransaction() noexcept;
    ~EditTransaction();

    EditTransaction(EditTransaction&& other) noexcept;
    EditTransaction& operator=(EditTransaction&& other) noexcept;
    EditTransaction(const EditTransaction&) = delete;
    EditTransaction& operator=(const EditTransaction&) = delete;

    explicit operator bool() const noexcept;
    const std::optional<SessionError>& error() const noexcept;
    ProjectData* project() noexcept;
    const ProjectData* project() const noexcept;

    bool set_preview_skins(std::vector<std::string> skin_names);
    bool set_preview_attachment(
        std::size_t slot_index,
        std::optional<std::size_t> skin_index,
        std::string attachment_name);
    bool reset_preview_attachment(std::size_t slot_index);
    bool set_preview_parameter_value(std::string parameter_id, double value);
    bool set_preview_expression(std::optional<std::string> expression_id);
    bool set_preview_lip_input(double amplitude, std::string phoneme);

    /**
     * @brief Rebuilds runtime data and refreshes the preview without closing the edit.
     *
     * This supports live authoring gestures. Repeated calls replace the
     * transaction's transient runtime while commit still creates one history
     * entry. Cancel restores the project, runtime, and preview captured when
     * the transaction began.
     */
    SessionResult refresh_runtime();

    SessionResult commit();
    void cancel() noexcept;

private:
    EditTransaction(
        Impl* impl,
        std::uint64_t transaction_id,
        std::optional<SessionError> error = std::nullopt) noexcept;

    Impl* impl_{nullptr};
    std::uint64_t transaction_id_{0U};
    std::optional<SessionError> error_;

    friend class EditorSession;
};

} // namespace marrow::editor
