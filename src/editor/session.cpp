#include "marrow/editor/session.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "marrow/allocator.hpp"
#include "marrow/editor/authoring.hpp"
#include "marrow/runtime/parameter_state.hpp"
#include "project_internal.hpp"

namespace marrow::editor {
namespace {

constexpr std::size_t kMaximumHistoryDepth = 100U;
constexpr double kPreviewStepSeconds = 1.0 / 60.0;
/// Ten minutes of steps. Beyond, the steps grow instead: a key days away must not stop the editor.
constexpr double kMaxPreviewSteps = 36000.0;

bool attachment_override_equal(
    const std::optional<PreviewAttachmentOverride>& left,
    const std::optional<PreviewAttachmentOverride>& right) {
    if (left.has_value() != right.has_value()) {
        return false;
    }
    if (!left.has_value()) {
        return true;
    }
    return left->skin_index == right->skin_index &&
        left->attachment_name == right->attachment_name;
}

bool attachment_overrides_equal(
    const std::vector<std::optional<PreviewAttachmentOverride>>& left,
    const std::vector<std::optional<PreviewAttachmentOverride>>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (!attachment_override_equal(left[index], right[index])) {
            return false;
        }
    }
    return true;
}

bool preview_states_equal(const PreviewState& left, const PreviewState& right) {
    return left.animation_name == right.animation_name &&
        left.time_seconds == right.time_seconds &&
        left.loop == right.loop &&
        left.playing == right.playing &&
        left.queue_enabled == right.queue_enabled &&
        left.queued_animation_name == right.queued_animation_name &&
        left.queue_delay == right.queue_delay &&
        left.mix_duration == right.mix_duration &&
        left.reverse == right.reverse &&
        left.skin_names == right.skin_names &&
        attachment_overrides_equal(left.slot_overrides, right.slot_overrides) &&
        left.direct_parameter_values == right.direct_parameter_values &&
        left.active_expression == right.active_expression &&
        left.synthetic_amplitude == right.synthetic_amplitude &&
        left.synthetic_phoneme == right.synthetic_phoneme;
}

bool preview_playback_equal(const PreviewState& left, const PreviewState& right) {
    return left.animation_name == right.animation_name &&
        left.time_seconds == right.time_seconds &&
        left.loop == right.loop &&
        left.playing == right.playing &&
        left.queue_enabled == right.queue_enabled &&
        left.queued_animation_name == right.queued_animation_name &&
        left.queue_delay == right.queue_delay &&
        left.mix_duration == right.mix_duration &&
        left.reverse == right.reverse;
}

template <typename Keyframe>
bool keyframe_timing_equal(
    const std::vector<Keyframe>& left,
    const std::vector<Keyframe>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < left.size(); ++index) {
        if (left[index].time != right[index].time) {
            return false;
        }
    }
    return true;
}

template <typename Timeline, typename TargetEqual>
bool timeline_timing_equal(
    const std::vector<Timeline>& left,
    const std::vector<Timeline>& right,
    TargetEqual target_equal) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < left.size(); ++index) {
        if (!target_equal(left[index], right[index]) ||
            !keyframe_timing_equal(
                left[index].keyframes,
                right[index].keyframes)) {
            return false;
        }
    }
    return true;
}

bool animation_timing_equal(
    const runtime::AnimationData& left,
    const runtime::AnimationData& right) {
    const auto same_bone = [](const auto& left_timeline, const auto& right_timeline) {
        return left_timeline.bone_index == right_timeline.bone_index;
    };
    const auto same_slot = [](const auto& left_timeline, const auto& right_timeline) {
        return left_timeline.slot_index == right_timeline.slot_index;
    };
    const auto same_mesh = [](const auto& left_timeline, const auto& right_timeline) {
        return left_timeline.slot_index == right_timeline.slot_index &&
            left_timeline.attachment_name == right_timeline.attachment_name;
    };
    const auto same_constraint = [](const auto& left_timeline, const auto& right_timeline) {
        return left_timeline.constraint_index == right_timeline.constraint_index;
    };

    if (!timeline_timing_equal(
            left.bone_rotate_timelines, right.bone_rotate_timelines, same_bone) ||
        !timeline_timing_equal(
            left.bone_inherit_timelines, right.bone_inherit_timelines, same_bone) ||
        !timeline_timing_equal(
            left.bone_translate_timelines, right.bone_translate_timelines, same_bone) ||
        !timeline_timing_equal(
            left.bone_scale_timelines, right.bone_scale_timelines, same_bone) ||
        !timeline_timing_equal(
            left.bone_shear_timelines, right.bone_shear_timelines, same_bone) ||
        !timeline_timing_equal(
            left.slot_attachment_timelines, right.slot_attachment_timelines, same_slot) ||
        !timeline_timing_equal(
            left.slot_color_timelines, right.slot_color_timelines, same_slot) ||
        !timeline_timing_equal(
            left.slot_dark_color_timelines, right.slot_dark_color_timelines, same_slot) ||
        !timeline_timing_equal(
            left.mesh_deform_timelines, right.mesh_deform_timelines, same_mesh) ||
        !timeline_timing_equal(
            left.ik_constraint_timelines, right.ik_constraint_timelines, same_constraint) ||
        !timeline_timing_equal(
            left.transform_constraint_timelines,
            right.transform_constraint_timelines,
            same_constraint)) {
        return false;
    }

    if (left.draw_order_timeline_data.has_value() !=
            right.draw_order_timeline_data.has_value() ||
        left.event_timeline_data.has_value() != right.event_timeline_data.has_value()) {
        return false;
    }
    if (left.draw_order_timeline_data.has_value() &&
        !keyframe_timing_equal(
            left.draw_order_timeline_data->keyframes,
            right.draw_order_timeline_data->keyframes)) {
        return false;
    }
    return !left.event_timeline_data.has_value() ||
        keyframe_timing_equal(
            left.event_timeline_data->keyframes,
            right.event_timeline_data->keyframes);
}

bool animation_catalog_or_timing_changed(
    const runtime::SkeletonData& before,
    const runtime::SkeletonData& after) {
    if (before.animations().size() != after.animations().size()) {
        return true;
    }
    for (std::size_t index = 0U; index < before.animations().size(); ++index) {
        const runtime::AnimationData& left = before.animations()[index];
        const runtime::AnimationData& right = after.animations()[index];
        if (left.name != right.name ||
            left.explicit_duration != right.explicit_duration ||
            left.inferred_duration() != right.inferred_duration() ||
            left.duration() != right.duration() ||
            !animation_timing_equal(left, right)) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> root_bone_index(const runtime::SkeletonData& data) {
    if (const auto named_root = data.find_bone_index("root")) {
        return named_root;
    }
    for (std::size_t index = 0; index < data.bones().size(); ++index) {
        if (!data.bones()[index].parent_index.has_value()) {
            return index;
        }
    }
    return data.bones().empty() ? std::nullopt : std::optional<std::size_t>(0U);
}

runtime::json::LoadError make_session_load_error(
    const std::filesystem::path& path,
    std::string message) {
    runtime::json::LoadError error;
    error.source_path = path;
    error.message = std::move(message);
    return error;
}

/// @brief `load_project`, keeping the text it parsed.
ProjectLoadResult load_project_file(const std::filesystem::path& path, std::string* text_out) {
    runtime::json::LoadResult document = runtime::json::load_document(path);
    if (!document) {
        ProjectLoadResult result;
        result.error = std::move(document.error);
        return result;
    }
    *text_out = document.document->source_text;
    return load_project(*document.document);
}

ProjectSaveResult make_save_failure(
    const std::filesystem::path& path,
    std::string message) {
    ProjectSaveResult result;
    result.error = ProjectSaveError{path, std::move(message)};
    return result;
}

ProjectExportResult make_export_failure(
    const std::filesystem::path& path,
    std::string message) {
    ProjectExportResult result;
    result.path = path;
    result.error = ProjectExportError{path, std::move(message)};
    return result;
}

class PreviewController {
public:
    struct Snapshot {
        PreviewState state;
        runtime::RootMotionDelta root_motion_delta{};
        runtime::RootMotionDelta root_motion_total{};
        std::vector<runtime::AnimationEvent> events;
    };

    PreviewController() = default;
    PreviewController(PreviewController&&) noexcept = default;
    PreviewController& operator=(PreviewController&&) noexcept = default;
    PreviewController(const PreviewController&) = delete;
    PreviewController& operator=(const PreviewController&) = delete;

    bool bind(
        std::shared_ptr<const runtime::SkeletonData> data,
        PreviewState requested_state,
        bool preserve_root_motion,
        std::string* error_out) {
        if (data == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview runtime data is not available.";
            }
            return false;
        }

        normalize_state(*data, &requested_state);
        auto next_skeleton = marrow::allocate_unique<runtime::Skeleton>(data);
        auto next_animation_state =
            marrow::allocate_unique<runtime::AnimationState>(data);
        auto next_parameter_state =
            marrow::allocate_unique<runtime::ParameterState>(data);

        const runtime::RootMotionDelta previous_total = root_motion_total_;
        data_ = std::move(data);
        state_ = std::move(requested_state);
        skeleton_ = std::move(next_skeleton);
        animation_state_ = std::move(next_animation_state);
        parameter_state_ = std::move(next_parameter_state);
        root_motion_delta_ = {};
        root_motion_total_ = preserve_root_motion ? previous_total : runtime::RootMotionDelta{};
        events_.clear();

        if (!configure_parameter_composition(error_out) ||
            !refresh_pose(false, error_out)) {
            data_.reset();
            skeleton_.reset();
            animation_state_.reset();
            parameter_state_.reset();
            return false;
        }
        return true;
    }

    const PreviewState& state() const noexcept { return state_; }
    const runtime::Skeleton* skeleton() const noexcept { return skeleton_.get(); }
    runtime::Skeleton* mutable_skeleton() noexcept { return skeleton_.get(); }
    const runtime::AnimationState* animation_state() const noexcept {
        return animation_state_.get();
    }
    runtime::AnimationState* mutable_animation_state() noexcept {
        return animation_state_.get();
    }
    std::optional<double> evaluate_parameter_value(
        std::string_view parameter_id,
        double value) const {
        if (data_ == nullptr || skeleton_ == nullptr || parameter_state_ == nullptr ||
            !std::isfinite(value)) {
            return std::nullopt;
        }
        const std::optional<std::size_t> parameter_index =
            data_->find_parameter_index(parameter_id);
        if (!parameter_index.has_value()) {
            return std::nullopt;
        }

        runtime::Skeleton candidate_skeleton = *skeleton_;
        runtime::ParameterState candidate_state = *parameter_state_;
        if (!candidate_skeleton.set_parameter_value(*parameter_index, value) ||
            !candidate_state.apply(candidate_skeleton)) {
            return std::nullopt;
        }
        return candidate_skeleton.parameter_values()[*parameter_index];
    }
    bool restore_playback(
        const runtime::AnimationStateSnapshot& snapshot,
        std::string* error_out) {
        if (skeleton_ == nullptr || animation_state_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview runtime data is not available.";
            }
            return false;
        }
        for (const auto& entry : snapshot.entries) {
            const bool invalid_animation =
                !entry.is_empty && data_->find_animation(entry.animation_name) == nullptr;
            const bool invalid_bone_filter = std::any_of(
                entry.bone_filter.begin(),
                entry.bone_filter.end(),
                [&](std::size_t bone_index) { return bone_index >= data_->bones().size(); });
            const bool incompatible_pose =
                (!entry.snapshot_bone_poses.empty() &&
                 entry.snapshot_bone_poses.size() != data_->bones().size()) ||
                (!entry.snapshot_slot_states.empty() &&
                 entry.snapshot_slot_states.size() != data_->slots().size()) ||
                (!entry.snapshot_mesh_deforms.empty() &&
                 entry.snapshot_mesh_deforms.size() != data_->slots().size()) ||
                (!entry.snapshot_ik_constraints.empty() &&
                 entry.snapshot_ik_constraints.size() != data_->ik_constraints().size()) ||
                (!entry.snapshot_transform_constraints.empty() &&
                 entry.snapshot_transform_constraints.size() !=
                     data_->transform_constraints().size()) ||
                (!entry.snapshot_draw_order.empty() &&
                 entry.snapshot_draw_order.size() != data_->slots().size());
            if (invalid_animation || invalid_bone_filter || incompatible_pose) {
                // Hot reload may legitimately change animations or topology.
                // The normalized public preview settings are still valid, so
                // rebuild their track graph instead of restoring a partial one.
                return refresh_pose(false, error_out);
            }
        }
        animation_state_->restore_state(snapshot);
        skeleton_->set_to_setup_pose();
        skeleton_->set_attachment_playback_time(state_.time_seconds);
        apply_slot_overrides();
        animation_state_->apply(*skeleton_);
        apply_slot_overrides();
        if (!apply_parameter_preview(error_out)) {
            return false;
        }
        return true;
    }
    const std::vector<runtime::AnimationEvent>& events() const noexcept { return events_; }
    runtime::RootMotionDelta root_motion_delta() const noexcept { return root_motion_delta_; }
    runtime::RootMotionDelta root_motion_total() const noexcept { return root_motion_total_; }

    Snapshot capture() const {
        return Snapshot{state_, root_motion_delta_, root_motion_total_, events_};
    }

    void restore_transient_state(const Snapshot& snapshot) {
        root_motion_delta_ = snapshot.root_motion_delta;
        root_motion_total_ = snapshot.root_motion_total;
        events_ = snapshot.events;
    }

    bool restore(const Snapshot& snapshot, std::string* error_out) {
        if (data_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview runtime data is not available.";
            }
            return false;
        }
        const runtime::RootMotionDelta desired_delta = snapshot.root_motion_delta;
        const runtime::RootMotionDelta desired_total = snapshot.root_motion_total;
        const std::vector<runtime::AnimationEvent> desired_events = snapshot.events;
        state_ = snapshot.state;
        normalize_state(*data_, &state_);
        if (!configure_parameter_composition(error_out) ||
            !refresh_pose(false, error_out)) {
            return false;
        }
        root_motion_delta_ = desired_delta;
        root_motion_total_ = desired_total;
        events_ = desired_events;
        return true;
    }

    bool select_animation(
        std::string_view animation_name,
        bool reset_time,
        std::string* error_out) {
        if (data_ == nullptr || data_->find_animation(animation_name) == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Unknown preview animation '" + std::string(animation_name) + "'.";
            }
            return false;
        }
        const PreviewState previous = state_;
        state_.animation_name = std::string(animation_name);
        if (reset_time) {
            state_.time_seconds = 0.0;
        }
        normalize_state(*data_, &state_);
        if (!refresh_pose(true, error_out)) {
            state_ = previous;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool select_setup_pose(std::string* error_out) {
        if (data_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview runtime data is not available.";
            }
            return false;
        }
        const PreviewState previous = state_;
        state_.animation_name.clear();
        state_.time_seconds = 0.0;
        state_.playing = false;
        state_.queue_enabled = false;
        state_.queued_animation_name.clear();
        state_.queue_delay = 0.0;
        state_.mix_duration.reset();
        if (!refresh_pose(true, error_out)) {
            state_ = previous;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool seek(double time_seconds, std::string* error_out) {
        if (data_ == nullptr || !std::isfinite(time_seconds)) {
            if (error_out != nullptr) {
                *error_out = "Preview time must be finite.";
            }
            return false;
        }
        const double previous_time = state_.time_seconds;
        state_.time_seconds = std::max(0.0, time_seconds);
        normalize_state(*data_, &state_);
        if (!refresh_pose(true, error_out)) {
            state_.time_seconds = previous_time;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool set_loop(bool loop, std::string* error_out) {
        if (state_.loop == loop) {
            return true;
        }
        state_.loop = loop;
        return refresh_pose(false, error_out);
    }

    bool set_reverse(bool reverse, std::string* error_out) {
        if (state_.reverse == reverse) {
            return true;
        }
        state_.reverse = reverse;
        return refresh_pose(false, error_out);
    }

    bool set_queue(
        std::string_view animation_name,
        double delay_seconds,
        std::optional<double> mix_duration,
        std::string* error_out) {
        if (data_ == nullptr || data_->find_animation(animation_name) == nullptr ||
            animation_name == state_.animation_name || !std::isfinite(delay_seconds) ||
            (mix_duration.has_value() && !std::isfinite(*mix_duration))) {
            if (error_out != nullptr) {
                *error_out = "Invalid queued preview animation settings.";
            }
            return false;
        }
        const PreviewState previous = state_;
        state_.queue_enabled = true;
        state_.queued_animation_name = std::string(animation_name);
        state_.queue_delay = std::max(0.0, delay_seconds);
        state_.mix_duration = mix_duration.has_value()
            ? std::optional<double>(std::max(0.0, *mix_duration))
            : std::nullopt;
        normalize_state(*data_, &state_);
        if (!refresh_pose(false, error_out)) {
            state_ = previous;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool clear_queue(std::string* error_out) {
        if (!state_.queue_enabled) {
            return true;
        }
        state_.queue_enabled = false;
        return refresh_pose(false, error_out);
    }

    void set_playing(bool playing) noexcept { state_.playing = playing; }

    bool set_skins(std::vector<std::string> skin_names, std::string* error_out) {
        if (data_ == nullptr) {
            return false;
        }
        for (const std::string& skin_name : skin_names) {
            if (!data_->find_skin_index(skin_name).has_value()) {
                if (error_out != nullptr) {
                    *error_out = "Unknown preview skin '" + skin_name + "'.";
                }
                return false;
            }
        }
        remove_duplicate_skins(&skin_names);
        if (state_.skin_names == skin_names) {
            return true;
        }
        const auto previous = state_.skin_names;
        state_.skin_names = std::move(skin_names);
        if (!refresh_pose(false, error_out)) {
            state_.skin_names = previous;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool set_attachment(
        std::size_t slot_index,
        std::optional<std::size_t> skin_index,
        std::string attachment_name,
        std::string* error_out) {
        if (!validate_attachment(slot_index, skin_index, attachment_name, error_out)) {
            return false;
        }
        if (state_.slot_overrides.size() < data_->slots().size()) {
            state_.slot_overrides.resize(data_->slots().size());
        }
        const std::optional<PreviewAttachmentOverride> next_override =
            PreviewAttachmentOverride{skin_index, std::move(attachment_name)};
        if (attachment_override_equal(state_.slot_overrides[slot_index], next_override)) {
            return true;
        }
        const auto previous_override = state_.slot_overrides[slot_index];
        state_.slot_overrides[slot_index] = next_override;
        if (!refresh_pose(false, error_out)) {
            state_.slot_overrides[slot_index] = previous_override;
            refresh_pose(false, nullptr);
            return false;
        }
        return true;
    }

    bool reset_attachment(std::size_t slot_index, std::string* error_out) {
        if (data_ == nullptr || slot_index >= data_->slots().size()) {
            if (error_out != nullptr) {
                *error_out = "Preview slot index is out of range.";
            }
            return false;
        }
        if (state_.slot_overrides.size() < data_->slots().size()) {
            state_.slot_overrides.resize(data_->slots().size());
        }
        if (!state_.slot_overrides[slot_index].has_value()) {
            return true;
        }
        state_.slot_overrides[slot_index].reset();
        return refresh_pose(false, error_out);
    }

    bool set_parameter_value(
        std::string parameter_id,
        double value,
        std::string* error_out) {
        if (data_ == nullptr || skeleton_ == nullptr || !std::isfinite(value)) {
            if (error_out != nullptr) {
                *error_out = "Preview parameter values must be finite.";
            }
            return false;
        }
        const std::optional<std::size_t> parameter_index =
            data_->find_parameter_index(parameter_id);
        if (!parameter_index.has_value()) {
            if (error_out != nullptr) {
                *error_out = "Unknown preview parameter '" + parameter_id + "'.";
            }
            return false;
        }
        if (!skeleton_->set_parameter_value(*parameter_index, value)) {
            if (error_out != nullptr) {
                *error_out = "Failed to apply preview parameter '" + parameter_id + "'.";
            }
            return false;
        }
        state_.direct_parameter_values[parameter_id] =
            skeleton_->direct_parameter_values()[*parameter_index];
        return parameter_state_ == nullptr || parameter_state_->apply(*skeleton_);
    }

    bool set_expression(
        std::optional<std::string> expression_id,
        std::string* error_out) {
        if (expression_id.has_value() &&
            (data_ == nullptr || !data_->find_expression_index(*expression_id).has_value())) {
            if (error_out != nullptr) {
                *error_out = "Unknown preview expression '" + *expression_id + "'.";
            }
            return false;
        }
        const auto previous = state_.active_expression;
        state_.active_expression = std::move(expression_id);
        if (!configure_parameter_composition(error_out)) {
            state_.active_expression = previous;
            configure_parameter_composition(nullptr);
            return false;
        }
        return true;
    }

    bool set_lip_input(
        double amplitude,
        std::string phoneme,
        std::string* error_out) {
        if (!std::isfinite(amplitude)) {
            if (error_out != nullptr) {
                *error_out = "Synthetic lip amplitude must be finite.";
            }
            return false;
        }
        const double previous_amplitude = state_.synthetic_amplitude;
        std::string previous_phoneme = state_.synthetic_phoneme;
        state_.synthetic_amplitude = amplitude;
        state_.synthetic_phoneme = std::move(phoneme);
        if (!configure_parameter_composition(error_out)) {
            state_.synthetic_amplitude = previous_amplitude;
            state_.synthetic_phoneme = std::move(previous_phoneme);
            configure_parameter_composition(nullptr);
            return false;
        }
        return true;
    }

    bool advance_parameter_state(
        double delta_seconds,
        bool* changed_out,
        std::string* error_out) {
        if (changed_out != nullptr) *changed_out = false;
        if (parameter_state_ == nullptr || skeleton_ == nullptr ||
            !std::isfinite(delta_seconds) || delta_seconds < 0.0) {
            if (error_out != nullptr) {
                *error_out = "Parameter preview time must be finite and non-negative.";
            }
            return false;
        }
        const std::uint64_t before_revision = skeleton_->parameter_revision();
        if (!parameter_state_->update(delta_seconds) ||
            !parameter_state_->apply(*skeleton_)) {
            if (error_out != nullptr) {
                *error_out = "Failed to advance preview parameter composition.";
            }
            return false;
        }
        if (changed_out != nullptr) {
            *changed_out = skeleton_->parameter_revision() != before_revision;
        }
        return true;
    }

    bool advance(double delta_seconds, std::string* error_out) {
        if (!state_.playing || delta_seconds <= 0.0) {
            return false;
        }
        if (!std::isfinite(delta_seconds) || data_ == nullptr || skeleton_ == nullptr ||
            animation_state_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview playback cannot advance in its current state.";
            }
            return false;
        }

        const double duration = preview_duration();
        if (duration <= 0.0 || state_.animation_name.empty()) {
            state_.playing = false;
            return false;
        }

        double next_time = state_.time_seconds + delta_seconds;
        if (state_.loop) {
            next_time = std::fmod(next_time, duration);
            if (next_time < 0.0) {
                next_time += duration;
            }
        } else if (next_time >= duration) {
            next_time = duration;
            state_.playing = false;
        }
        state_.time_seconds = next_time;
        events_.clear();
        root_motion_delta_ = {};
        install_event_listener();
        animation_state_->update(delta_seconds);
        accumulate_root_motion();
        skeleton_->set_attachment_playback_time(state_.time_seconds);
        animation_state_->apply(*skeleton_);
        animation_state_->set_listener({});
        (void)advance_parameter_state(delta_seconds, nullptr, nullptr);
        apply_slot_overrides();
        skeleton_->update_physics(delta_seconds);
        return true;
    }

private:
    static void remove_duplicate_skins(std::vector<std::string>* skin_names) {
        std::vector<std::string> unique;
        unique.reserve(skin_names->size());
        for (std::string& name : *skin_names) {
            if (std::find(unique.begin(), unique.end(), name) == unique.end()) {
                unique.push_back(std::move(name));
            }
        }
        *skin_names = std::move(unique);
    }

    static void normalize_state(const runtime::SkeletonData& data, PreviewState* state) {
        std::vector<std::string> valid_skins;
        valid_skins.reserve(state->skin_names.size());
        for (std::string& skin_name : state->skin_names) {
            if (data.find_skin_index(skin_name).has_value() &&
                std::find(valid_skins.begin(), valid_skins.end(), skin_name) ==
                    valid_skins.end()) {
                valid_skins.push_back(std::move(skin_name));
            }
        }
        state->skin_names = std::move(valid_skins);

        std::map<std::string, double, std::less<>> normalized_parameters;
        for (const runtime::ParameterDefinition& definition : data.parameters()) {
            double value = definition.default_value;
            if (const auto existing = state->direct_parameter_values.find(definition.id);
                existing != state->direct_parameter_values.end() &&
                std::isfinite(existing->second)) {
                value = existing->second;
            }
            normalized_parameters.emplace(definition.id, value);
        }
        state->direct_parameter_values = std::move(normalized_parameters);
        if (state->active_expression.has_value() &&
            !data.find_expression_index(*state->active_expression).has_value()) {
            state->active_expression.reset();
        }
        if (!std::isfinite(state->synthetic_amplitude)) {
            state->synthetic_amplitude = 0.0;
        }

        if (!state->animation_name.empty() &&
            data.find_animation(state->animation_name) == nullptr) {
            state->animation_name =
                data.animations().empty() ? std::string{} : data.animations().front().name;
        }

        if (state->queue_delay < 0.0 || !std::isfinite(state->queue_delay)) {
            state->queue_delay = 0.0;
        }
        if (state->mix_duration.has_value()) {
            if (!std::isfinite(*state->mix_duration)) {
                state->mix_duration.reset();
            } else if (*state->mix_duration < 0.0) {
                state->mix_duration = 0.0;
            }
        }
        if (data.find_animation(state->queued_animation_name) == nullptr ||
            state->queued_animation_name == state->animation_name) {
            state->queued_animation_name.clear();
            for (const auto& animation : data.animations()) {
                if (animation.name != state->animation_name) {
                    state->queued_animation_name = animation.name;
                    break;
                }
            }
        }
        if (state->queued_animation_name.empty()) {
            state->queue_enabled = false;
        }

        state->slot_overrides.resize(data.slots().size());
        for (std::size_t slot_index = 0; slot_index < state->slot_overrides.size(); ++slot_index) {
            auto& override_value = state->slot_overrides[slot_index];
            if (!override_value.has_value()) {
                continue;
            }
            const runtime::AttachmentData* attachment = override_value->skin_index.has_value()
                ? data.find_attachment(
                      *override_value->skin_index,
                      slot_index,
                      override_value->attachment_name)
                : data.find_attachment_source(
                      slot_index,
                      override_value->attachment_name,
                      &override_value->skin_index);
            if (attachment == nullptr) {
                override_value.reset();
            }
        }

        const runtime::AnimationData* animation = data.find_animation(state->animation_name);
        const double primary_duration =
            animation != nullptr ? std::max(0.0, animation->duration()) : 0.0;
        double duration = primary_duration;
        if (state->queue_enabled) {
            if (const auto* queued = data.find_animation(state->queued_animation_name)) {
                duration += state->queue_delay + std::max(0.0, queued->duration());
            }
        }
        state->time_seconds = std::isfinite(state->time_seconds)
            ? std::clamp(state->time_seconds, 0.0, duration)
            : 0.0;
    }

    double preview_duration() const {
        if (data_ == nullptr) {
            return 0.0;
        }
        const runtime::AnimationData* animation = data_->find_animation(state_.animation_name);
        double duration = animation != nullptr ? std::max(0.0, animation->duration()) : 0.0;
        if (state_.queue_enabled) {
            if (const auto* queued = data_->find_animation(state_.queued_animation_name)) {
                duration += state_.queue_delay + std::max(0.0, queued->duration());
            }
        }
        return duration;
    }

    bool validate_attachment(
        std::size_t slot_index,
        std::optional<std::size_t>* skin_index,
        std::string_view attachment_name,
        std::string* error_out) const {
        if (data_ == nullptr || slot_index >= data_->slots().size() || attachment_name.empty()) {
            if (error_out != nullptr) {
                *error_out = "Invalid preview attachment selection.";
            }
            return false;
        }
        const runtime::AttachmentData* attachment = skin_index->has_value()
            ? data_->find_attachment(**skin_index, slot_index, attachment_name)
            : data_->find_attachment_source(slot_index, attachment_name, skin_index);
        if (attachment == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Unknown preview attachment '" + std::string(attachment_name) + "'.";
            }
            return false;
        }
        return true;
    }

    bool validate_attachment(
        std::size_t slot_index,
        std::optional<std::size_t> skin_index,
        std::string_view attachment_name,
        std::string* error_out) const {
        return validate_attachment(slot_index, &skin_index, attachment_name, error_out);
    }

    void install_event_listener() {
        animation_state_->set_listener(
            [this](
                runtime::AnimationState&,
                runtime::AnimationStateEventType type,
                const std::shared_ptr<runtime::TrackEntry>&,
                const runtime::AnimationEvent* event) {
                if (type == runtime::AnimationStateEventType::Event && event != nullptr) {
                    events_.push_back(*event);
                }
            });
    }

    void accumulate_root_motion() {
        if (const auto root_index = root_bone_index(*data_)) {
            root_motion_delta_ = animation_state_->extract_root_motion(0U, *root_index);
            root_motion_total_.x += root_motion_delta_.x;
            root_motion_total_.y += root_motion_delta_.y;
        }
    }

    bool apply_parameter_preview(std::string* error_out) {
        if (skeleton_ == nullptr || parameter_state_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview parameter state is not available.";
            }
            return false;
        }
        skeleton_->reset_parameters();
        for (const auto& [parameter_id, value] : state_.direct_parameter_values) {
            if (!skeleton_->set_parameter_value(parameter_id, value)) {
                if (error_out != nullptr) {
                    *error_out = "Failed to restore preview parameter '" + parameter_id + "'.";
                }
                return false;
            }
        }
        if (!parameter_state_->apply(*skeleton_)) {
            if (error_out != nullptr) {
                *error_out = "Failed to compose preview parameters.";
            }
            return false;
        }
        return true;
    }

    bool configure_parameter_composition(std::string* error_out) {
        if (parameter_state_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview parameter state is not available.";
            }
            return false;
        }
        parameter_state_->reset();
        if (!parameter_state_->set_amplitude(state_.synthetic_amplitude)) {
            if (error_out != nullptr) {
                *error_out = "Failed to set the synthetic lip amplitude.";
            }
            return false;
        }
        parameter_state_->set_phoneme(state_.synthetic_phoneme);
        if (state_.active_expression.has_value() &&
            !parameter_state_->activate_expression(*state_.active_expression)) {
            if (error_out != nullptr) {
                *error_out = "Failed to activate preview expression '" +
                    *state_.active_expression + "'.";
            }
            return false;
        }
        if (!parameter_state_->update(0.0)) {
            if (error_out != nullptr) {
                *error_out = "Failed to initialize preview parameter filters.";
            }
            return false;
        }
        return apply_parameter_preview(error_out);
    }

    bool refresh_pose(bool reset_root_motion, std::string* error_out) {
        if (data_ == nullptr || skeleton_ == nullptr || animation_state_ == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Preview runtime data is not available.";
            }
            return false;
        }

        std::vector<std::string_view> skin_names;
        skin_names.reserve(state_.skin_names.size());
        for (const std::string& skin_name : state_.skin_names) {
            skin_names.push_back(skin_name);
        }
        if (!skeleton_->set_skin_composition(skin_names)) {
            if (error_out != nullptr) {
                *error_out = "Failed to apply the requested preview skin composition.";
            }
            return false;
        }

        const std::vector<runtime::AnimationEvent> preserved_events = events_;
        const runtime::RootMotionDelta preserved_delta = root_motion_delta_;
        const runtime::RootMotionDelta preserved_total = root_motion_total_;
        events_.clear();
        root_motion_delta_ = {};
        if (reset_root_motion) {
            root_motion_total_ = {};
        }
        animation_state_->set_listener({});
        animation_state_->clear_tracks();

        if (state_.animation_name.empty()) {
            state_.time_seconds = 0.0;
            skeleton_->set_to_setup_pose();
            skeleton_->set_attachment_playback_time(0.0);
            apply_slot_overrides();
            if (!apply_parameter_preview(error_out)) {
                return false;
            }
            if (!reset_root_motion) {
                events_ = preserved_events;
                root_motion_delta_ = preserved_delta;
                root_motion_total_ = preserved_total;
            }
            return true;
        }

        const auto* animation = data_->find_animation(state_.animation_name);
        if (animation == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Selected preview animation is no longer available.";
            }
            return false;
        }

        install_event_listener();
        const bool primary_loop = state_.queue_enabled ? false : state_.loop;
        auto current = animation_state_->set_animation(
            0U,
            animation->name,
            primary_loop,
            0.0);
        current->reverse = state_.reverse;
        current->alpha = 1.0;
        if (state_.queue_enabled) {
            if (const auto* queued = data_->find_animation(state_.queued_animation_name)) {
                auto queued_entry = animation_state_->add_animation(
                    0U,
                    queued->name,
                    false,
                    state_.queue_delay,
                    state_.mix_duration);
                queued_entry->reverse = state_.reverse;
            }
        }

        const double step = std::max(kPreviewStepSeconds, state_.time_seconds / kMaxPreviewSteps);
        double elapsed = 0.0;
        while ((elapsed + step) < (state_.time_seconds - 1e-9)) {
            animation_state_->update(step);
            accumulate_root_motion();
            elapsed += step;
        }
        const double final_step = state_.time_seconds - elapsed;
        if (final_step > 1e-9) {
            animation_state_->update(final_step);
            accumulate_root_motion();
        }
        skeleton_->set_attachment_playback_time(state_.time_seconds);
        apply_slot_overrides();
        animation_state_->apply(*skeleton_);
        animation_state_->set_listener({});
        apply_slot_overrides();
        if (!apply_parameter_preview(error_out)) {
            return false;
        }
        if (!reset_root_motion) {
            events_ = preserved_events;
            root_motion_delta_ = preserved_delta;
            root_motion_total_ = preserved_total;
        }
        return true;
    }

    void apply_slot_overrides() {
        if (data_ == nullptr || skeleton_ == nullptr) {
            return;
        }
        auto& slots = skeleton_->slot_states();
        auto& deforms = skeleton_->mesh_deform_states();
        for (std::size_t slot_index = 0;
             slot_index < state_.slot_overrides.size() && slot_index < slots.size();
             ++slot_index) {
            auto& override_value = state_.slot_overrides[slot_index];
            if (!override_value.has_value()) {
                continue;
            }
            std::optional<std::size_t> resolved_skin = override_value->skin_index;
            if (!validate_attachment(
                    slot_index,
                    &resolved_skin,
                    override_value->attachment_name,
                    nullptr)) {
                override_value.reset();
                continue;
            }
            override_value->skin_index = resolved_skin;
            slots[slot_index].attachment_name = override_value->attachment_name;
            slots[slot_index].attachment_skin_index = resolved_skin;
            const runtime::AttachmentData* attachment = resolved_skin.has_value()
                ? data_->find_attachment(
                      *resolved_skin,
                      slot_index,
                      override_value->attachment_name)
                : data_->find_attachment_source(
                      slot_index,
                      override_value->attachment_name);
            const std::string_view deform_source =
                attachment != nullptr && attachment->linked_mesh.has_value() &&
                    attachment->linked_mesh->deform
                ? std::string_view(attachment->linked_mesh->parent_attachment)
                : attachment != nullptr
                    ? std::string_view(attachment->name)
                    : std::string_view{};
            const std::size_t component_count =
                attachment != nullptr && attachment->mesh_geometry != nullptr
                ? attachment->mesh_geometry->vertices.size()
                : 0U;
            const bool keeps_deform = slot_index < deforms.size() &&
                attachment != nullptr &&
                component_count > 0U &&
                deforms[slot_index].attachment_name == deform_source &&
                deforms[slot_index].vertex_offsets.size() == component_count;
            if (slot_index < deforms.size() && !keeps_deform) {
                deforms[slot_index].attachment_name.clear();
                deforms[slot_index].vertex_offsets.clear();
                const auto* animation = data_->find_animation(state_.animation_name);
                const auto sampled = animation != nullptr && component_count > 0U
                    ? animation->sample_slot_deform(
                          slot_index,
                          deform_source,
                          state_.time_seconds)
                    : std::nullopt;
                if (sampled.has_value() && sampled->size() == component_count) {
                    deforms[slot_index].attachment_name = std::string(deform_source);
                    deforms[slot_index].vertex_offsets = *sampled;
                }
            }
        }
    }

    std::shared_ptr<const runtime::SkeletonData> data_;
    PreviewState state_;
    marrow::UniquePtr<runtime::Skeleton> skeleton_;
    marrow::UniquePtr<runtime::AnimationState> animation_state_;
    marrow::UniquePtr<runtime::ParameterState> parameter_state_;
    std::vector<runtime::AnimationEvent> events_;
    runtime::RootMotionDelta root_motion_delta_{};
    runtime::RootMotionDelta root_motion_total_{};
};

} // namespace

struct EditorSession::Impl {
    struct HistorySnapshot {
        ProjectData project;
        std::string serialized_project;
        PreviewState preview_state;
    };

    struct HistoryEntry {
        EditDescriptor descriptor;
        HistorySnapshot before;
        HistorySnapshot after;
    };

    struct ActiveTransaction {
        std::uint64_t id{0U};
        EditDescriptor descriptor;
        HistorySnapshot before_history;
        PreviewController::Snapshot before_preview;
        std::shared_ptr<const runtime::SkeletonData> before_runtime;
        runtime::AnimationStateSnapshot before_playback;
        std::optional<PreviewState> pending_preview_state;
        bool runtime_is_current{false};
        bool live_refresh_applied{false};
    };

    ProjectLoadResult load;
    PreviewController preview;
    /// @brief See `keep_replaced_runtime`. Unset while they are not kept.
    std::optional<std::vector<PreviewController>> replaced_previews;
    std::vector<HistoryEntry> undo_entries;
    std::vector<HistoryEntry> redo_entries;
    /// @brief A redo stack set aside across a speculative edit. One slot.
    std::vector<HistoryEntry> stashed_redo;
    std::optional<ActiveTransaction> active_transaction;
    /// @brief The state an edit group began from. Set while the group is active.
    std::optional<HistorySnapshot> edit_group;
    std::uint64_t next_transaction_id{1U};
    std::string saved_serialized_project;
    std::string project_file_text;
    bool project_dirty{false};
    std::uint64_t project_revision{0U};
    std::uint64_t runtime_revision{0U};
    std::uint64_t preview_revision{0U};

    bool loaded() const noexcept {
        return static_cast<bool>(load) && load.project != nullptr &&
            load.base_skeleton_document != nullptr && load.skeleton_data != nullptr;
    }

    bool editing() const noexcept {
        return active_transaction.has_value() || edit_group.has_value();
    }

    void replace_preview(PreviewController next) {
        if (replaced_previews.has_value()) {
            replaced_previews->push_back(std::move(preview));
        }
        preview = std::move(next);
    }

    HistorySnapshot capture_history() const {
        HistorySnapshot snapshot;
        if (load.project != nullptr) {
            snapshot.project = *load.project;
            snapshot.serialized_project = serialize_project(*load.project);
        }
        snapshot.preview_state = preview.state();
        return snapshot;
    }

    static bool histories_equal(const HistorySnapshot& left, const HistorySnapshot& right) {
        return projects_equal(left, right) &&
            preview_states_equal(left.preview_state, right.preview_state);
    }

    static bool projects_equal(const HistorySnapshot& left, const HistorySnapshot& right) {
        return left.serialized_project == right.serialized_project &&
            left.project.source_path == right.project.source_path;
    }

    void update_dirty() {
        project_dirty = load.project != nullptr &&
            serialize_project(*load.project) != saved_serialized_project;
    }

    static SessionError make_error(
        SessionErrorCode code,
        std::string message,
        std::optional<runtime::json::LoadError> detail = std::nullopt) {
        return SessionError{code, std::move(message), std::move(detail)};
    }

    bool set_preview_skins(std::vector<std::string> skin_names, SessionError* error_out) {
        std::string message;
        if (!preview.set_skins(std::move(skin_names), &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    bool set_preview_attachment(
        std::size_t slot_index,
        std::optional<std::size_t> skin_index,
        std::string attachment_name,
        SessionError* error_out) {
        std::string message;
        if (!preview.set_attachment(
                slot_index,
                skin_index,
                std::move(attachment_name),
                &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    bool reset_preview_attachment(std::size_t slot_index, SessionError* error_out) {
        std::string message;
        if (!preview.reset_attachment(slot_index, &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    bool set_preview_parameter_value(
        std::string parameter_id,
        double value,
        SessionError* error_out) {
        std::string message;
        if (!preview.set_parameter_value(std::move(parameter_id), value, &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    bool set_preview_expression(
        std::optional<std::string> expression_id,
        SessionError* error_out) {
        std::string message;
        if (!preview.set_expression(std::move(expression_id), &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    bool set_preview_lip_input(
        double amplitude,
        std::string phoneme,
        SessionError* error_out) {
        std::string message;
        if (!preview.set_lip_input(amplitude, std::move(phoneme), &message)) {
            if (error_out != nullptr) {
                *error_out = make_error(SessionErrorCode::PreviewUpdateFailed, std::move(message));
            }
            return false;
        }
        return true;
    }

    void restore_active_transaction() noexcept {
        if (!active_transaction.has_value() || load.project == nullptr) {
            active_transaction.reset();
            return;
        }
        ActiveTransaction transaction = std::move(*active_transaction);
        *load.project = transaction.before_history.project;
        if (transaction.live_refresh_applied && transaction.before_runtime != nullptr) {
            PreviewController restored_preview;
            std::string ignored_error;
            if (restored_preview.bind(
                    transaction.before_runtime,
                    transaction.before_preview.state,
                    false,
                    &ignored_error) &&
                restored_preview.restore_playback(
                    transaction.before_playback,
                    &ignored_error)) {
                restored_preview.restore_transient_state(transaction.before_preview);
                load.skeleton_data = std::move(transaction.before_runtime);
                replace_preview(std::move(restored_preview));
                ++runtime_revision;
                ++preview_revision;
            }
        } else {
            preview.restore(transaction.before_preview, nullptr);
        }
        active_transaction.reset();
        update_dirty();
    }

    SessionResult refresh_runtime(std::uint64_t transaction_id) {
        if (!active_transaction.has_value() ||
            active_transaction->id != transaction_id) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    "The edit transaction is no longer active.")};
        }

        const AuthoringResult extension_result =
            auto_extend_explicit_animation_durations(
                load.project.get(), *load.skeleton_data);
        if (!extension_result) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    extension_result.error)};
        }

        // MAR-172: the one position provably after every duration change,
        // including the growth the session just performed on the caller's
        // behalf. A controller-level wiring would run before that growth and
        // leave every managed boundary key of the animation stale.
        const TimelineLoopSyncResult loop_sync_result =
            synchronize_loop_boundaries(load.project.get(), *load.skeleton_data);
        if (!loop_sync_result) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    loop_sync_result.error)};
        }

        const ProjectRuntimeResult runtime_result = build_project_runtime(
            *load.project,
            *load.base_skeleton_document);
        if (!runtime_result) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::RuntimeBuildFailed,
                    "The live edit did not produce valid runtime data.",
                    runtime_result.error)};
        }

        const PreviewController::Snapshot current_preview = preview.capture();
        const PreviewState desired_preview =
            active_transaction->pending_preview_state.value_or(current_preview.state);
        const bool playback_changed =
            !preview_playback_equal(current_preview.state, desired_preview);
        const bool rebuild_playback = playback_changed ||
            animation_catalog_or_timing_changed(
                *load.skeleton_data, *runtime_result.skeleton_data);
        const runtime::AnimationStateSnapshot playback_snapshot =
            preview.animation_state()->capture_state();
        PreviewController next_preview;
        std::string preview_error;
        if (!next_preview.bind(
                runtime_result.skeleton_data,
                desired_preview,
                !playback_changed,
                &preview_error) ||
            (!rebuild_playback &&
             !next_preview.restore_playback(playback_snapshot, &preview_error))) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::PreviewUpdateFailed,
                    std::move(preview_error))};
        }
        if (!playback_changed) {
            next_preview.restore_transient_state(current_preview);
        }

        load.skeleton_data = runtime_result.skeleton_data;
        replace_preview(std::move(next_preview));
        active_transaction->runtime_is_current = true;
        active_transaction->live_refresh_applied = true;
        update_dirty();
        ++runtime_revision;
        ++preview_revision;
        return SessionResult{true, std::nullopt};
    }

    void push_history(HistoryEntry entry) {
        redo_entries.clear();
        if (!undo_entries.empty() && entry.descriptor.allow_merge &&
            !entry.descriptor.merge_key.empty()) {
            HistoryEntry& previous = undo_entries.back();
            if (previous.descriptor.allow_merge &&
                previous.descriptor.kind == entry.descriptor.kind &&
                previous.descriptor.merge_key == entry.descriptor.merge_key) {
                previous.after = std::move(entry.after);
                previous.descriptor.label = std::move(entry.descriptor.label);
                previous.descriptor.impacts =
                    previous.descriptor.impacts | entry.descriptor.impacts;
                if (histories_equal(previous.before, previous.after)) {
                    undo_entries.pop_back();
                }
                return;
            }
        }
        if (undo_entries.size() >= kMaximumHistoryDepth) {
            undo_entries.erase(undo_entries.begin());
        }
        undo_entries.push_back(std::move(entry));
    }

    SessionResult commit(std::uint64_t transaction_id) {
        if (!active_transaction.has_value() || active_transaction->id != transaction_id) {
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    "The edit transaction is no longer active.")};
        }

        ActiveTransaction transaction = *active_transaction;
        const AuthoringResult extension_result =
            auto_extend_explicit_animation_durations(
                load.project.get(), *load.skeleton_data);
        if (!extension_result) {
            restore_active_transaction();
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    extension_result.error)};
        }
        if (extension_result.changed) {
            transaction.runtime_is_current = false;
            active_transaction->runtime_is_current = false;
        }
        // MAR-172, mirroring the auto-extend rollback and invalidation exactly.
        const TimelineLoopSyncResult loop_sync_result =
            synchronize_loop_boundaries(load.project.get(), *load.skeleton_data);
        if (!loop_sync_result) {
            restore_active_transaction();
            return SessionResult{
                false,
                make_error(
                    SessionErrorCode::InvalidTransaction,
                    loop_sync_result.error)};
        }
        if (loop_sync_result.changed) {
            transaction.runtime_is_current = false;
            active_transaction->runtime_is_current = false;
        }
        HistorySnapshot requested_after = capture_history();
        if (transaction.pending_preview_state.has_value()) {
            requested_after.preview_state = *transaction.pending_preview_state;
        }
        if (histories_equal(transaction.before_history, requested_after)) {
            active_transaction.reset();
            return {};
        }

        const bool project_changed =
            transaction.before_history.serialized_project != requested_after.serialized_project ||
            transaction.before_history.project.source_path != requested_after.project.source_path;
        const bool preview_changed = !preview_states_equal(
            transaction.before_history.preview_state,
            requested_after.preview_state);

        std::shared_ptr<const runtime::SkeletonData> next_runtime = load.skeleton_data;
        if (project_changed && !transaction.runtime_is_current) {
            const ProjectRuntimeResult runtime_result = build_project_runtime(
                *load.project,
                *load.base_skeleton_document);
            if (!runtime_result) {
                *load.project = transaction.before_history.project;
                preview.restore(transaction.before_preview, nullptr);
                active_transaction.reset();
                update_dirty();
                return SessionResult{
                    false,
                    make_error(
                        SessionErrorCode::RuntimeBuildFailed,
                        "The edit did not produce valid runtime data.",
                        runtime_result.error)};
            }
            next_runtime = runtime_result.skeleton_data;
        }

        if (project_changed &&
            has_edit_impact(transaction.descriptor.impacts, EditImpact::Runtime) &&
            !transaction.runtime_is_current) {
            std::string preview_error;
            const PreviewController::Snapshot preserved_preview = preview.capture();
            const bool playback_changed = !preview_playback_equal(
                preserved_preview.state,
                requested_after.preview_state);
            const bool rebuild_playback = playback_changed ||
                animation_catalog_or_timing_changed(*load.skeleton_data, *next_runtime);
            const runtime::AnimationStateSnapshot playback_snapshot =
                preview.animation_state()->capture_state();
            PreviewController next_preview;
            if (!next_preview.bind(
                    next_runtime,
                    requested_after.preview_state,
                    !playback_changed,
                    &preview_error) ||
                (!rebuild_playback &&
                 !next_preview.restore_playback(playback_snapshot, &preview_error))) {
                *load.project = transaction.before_history.project;
                preview.restore(transaction.before_preview, nullptr);
                active_transaction.reset();
                update_dirty();
                return SessionResult{
                    false,
                    make_error(
                        SessionErrorCode::PreviewUpdateFailed,
                        std::move(preview_error))};
            }
            if (!playback_changed) {
                next_preview.restore_transient_state(preserved_preview);
            }
            replace_preview(std::move(next_preview));
            load.skeleton_data = std::move(next_runtime);
            ++runtime_revision;
            ++preview_revision;
        } else if (preview_changed) {
            if (transaction.pending_preview_state.has_value()) {
                const PreviewController::Snapshot current_preview = preview.capture();
                const bool playback_changed = !preview_playback_equal(
                    current_preview.state,
                    requested_after.preview_state);
                std::string preview_error;
                if (!preview.restore(
                        PreviewController::Snapshot{
                            requested_after.preview_state,
                            playback_changed
                                ? runtime::RootMotionDelta{}
                                : current_preview.root_motion_delta,
                            playback_changed
                                ? runtime::RootMotionDelta{}
                                : current_preview.root_motion_total,
                            playback_changed
                                ? std::vector<runtime::AnimationEvent>{}
                                : current_preview.events},
                        &preview_error)) {
                    *load.project = transaction.before_history.project;
                    preview.restore(transaction.before_preview, nullptr);
                    active_transaction.reset();
                    update_dirty();
                    return SessionResult{
                        false,
                        make_error(
                            SessionErrorCode::PreviewUpdateFailed,
                            std::move(preview_error))};
                }
            }
            ++preview_revision;
        }

        if (project_changed) {
            ++project_revision;
        }
        // The project has not changed since `requested_after` serialized it.
        project_dirty = requested_after.serialized_project != saved_serialized_project;
        if (!edit_group.has_value()) {
            requested_after.preview_state = preview.state();
            push_history(HistoryEntry{
                std::move(transaction.descriptor),
                std::move(transaction.before_history),
                std::move(requested_after)});
        }
        active_transaction.reset();
        return SessionResult{true, std::nullopt};
    }

    SessionResult apply_history(const HistoryEntry& entry, bool use_before) {
        if (!loaded()) {
            return SessionResult{
                false,
                make_error(SessionErrorCode::NoProject, "No editor project is open.")};
        }
        const HistorySnapshot current = capture_history();
        const PreviewController::Snapshot current_preview = preview.capture();
        const HistorySnapshot& target = use_before ? entry.before : entry.after;
        if (histories_equal(current, target)) {
            return {};
        }

        const bool project_changed =
            current.serialized_project != target.serialized_project ||
            current.project.source_path != target.project.source_path;
        const bool preview_changed =
            !preview_states_equal(current.preview_state, target.preview_state);
        *load.project = target.project;

        std::shared_ptr<const runtime::SkeletonData> next_runtime = load.skeleton_data;
        if (project_changed) {
            const ProjectRuntimeResult runtime_result = build_project_runtime(
                *load.project,
                *load.base_skeleton_document);
            if (!runtime_result) {
                *load.project = current.project;
                return SessionResult{
                    false,
                    make_error(
                        SessionErrorCode::RuntimeBuildFailed,
                        "History restoration did not produce valid runtime data.",
                        runtime_result.error)};
            }
            next_runtime = runtime_result.skeleton_data;
        }

        if (project_changed && has_edit_impact(entry.descriptor.impacts, EditImpact::Runtime)) {
            const bool playback_changed = !preview_playback_equal(
                current_preview.state,
                target.preview_state);
            const bool rebuild_playback = playback_changed ||
                animation_catalog_or_timing_changed(*load.skeleton_data, *next_runtime);
            const runtime::AnimationStateSnapshot playback_snapshot =
                preview.animation_state()->capture_state();
            PreviewController next_preview;
            std::string preview_error;
            if (!next_preview.bind(
                    next_runtime,
                    target.preview_state,
                    !playback_changed,
                    &preview_error) ||
                (!rebuild_playback &&
                 !next_preview.restore_playback(playback_snapshot, &preview_error))) {
                *load.project = current.project;
                preview.restore(current_preview, nullptr);
                return SessionResult{
                    false,
                    make_error(
                        SessionErrorCode::PreviewUpdateFailed,
                        std::move(preview_error))};
            }
            if (!playback_changed) {
                next_preview.restore_transient_state(current_preview);
            }
            replace_preview(std::move(next_preview));
            load.skeleton_data = std::move(next_runtime);
            ++runtime_revision;
            ++preview_revision;
        } else if (preview_changed) {
            const bool playback_changed = !preview_playback_equal(
                current_preview.state,
                target.preview_state);
            std::string preview_error;
            if (!preview.restore(
                    PreviewController::Snapshot{
                        target.preview_state,
                        playback_changed
                            ? runtime::RootMotionDelta{}
                            : current_preview.root_motion_delta,
                        playback_changed
                            ? runtime::RootMotionDelta{}
                            : current_preview.root_motion_total,
                        playback_changed
                            ? std::vector<runtime::AnimationEvent>{}
                            : current_preview.events},
                    &preview_error)) {
                *load.project = current.project;
                preview.restore(current_preview, nullptr);
                return SessionResult{
                    false,
                    make_error(
                        SessionErrorCode::PreviewUpdateFailed,
                        std::move(preview_error))};
            }
            ++preview_revision;
        }

        if (project_changed) {
            ++project_revision;
        }
        update_dirty();
        return SessionResult{true, std::nullopt};
    }

    ProjectLoadResult open_document(
        const std::filesystem::path& path,
        runtime::json::LoadResult document) {
        if (editing()) {
            ProjectLoadResult result;
            result.error = make_session_load_error(
                path,
                "cannot open a project while an edit transaction is active");
            return result;
        }
        if (!document) {
            ProjectLoadResult result;
            result.error = std::move(document.error);
            return result;
        }
        ProjectLoadResult attempted = load_project(*document.document);
        if (!attempted) {
            return attempted;
        }

        PreviewState initial;
        initial.animation_name = attempted.project->editor_metadata.active_animation;
        initial.skin_names = attempted.project->editor_metadata.preview_skins;
        initial.slot_overrides.resize(attempted.skeleton_data->slots().size());
        PreviewController next_preview;
        std::string preview_error;
        if (!next_preview.bind(
                attempted.skeleton_data, std::move(initial), false, &preview_error)) {
            ProjectLoadResult failure;
            failure.error = make_session_load_error(path, std::move(preview_error));
            return failure;
        }

        load = attempted;
        load.project = std::make_shared<ProjectData>(*attempted.project);
        preview = std::move(next_preview);
        undo_entries.clear();
        redo_entries.clear();
        saved_serialized_project = serialize_project(*load.project);
        project_file_text = std::move(document.document->source_text);
        project_dirty = false;
        ++project_revision;
        ++runtime_revision;
        ++preview_revision;
        return attempted;
    }
};

std::string SessionError::format() const {
    if (detail.has_value()) {
        return message.empty() ? detail->format() : message + "\n" + detail->format();
    }
    return message;
}

EditorSession::EditorSession() : impl_(std::make_unique<Impl>()) {}
EditorSession::~EditorSession() = default;
EditorSession::EditorSession(EditorSession&&) noexcept = default;
EditorSession& EditorSession::operator=(EditorSession&&) noexcept = default;

ProjectLoadResult EditorSession::create(const MinimalProjectOptions& options) {
    if (impl_->editing()) {
        ProjectLoadResult result;
        result.error = make_session_load_error(
            options.project_path,
            "cannot create a project while an edit transaction is active");
        return result;
    }

    // create_minimal_project already relativizes the skeleton and atlas paths
    // against options.project_path through make_project_relative_path, so a
    // created project inherits the Save As rebasing rule and needs none of its own.
    ProjectData project = create_minimal_project(options);

    // Run the same materialization load_project runs. This is also what enforces
    // "adopts an existing rig, never authors one": create cannot succeed without
    // a loadable `.mskl` and at least one loadable atlas. Everything lands in
    // locals, so a failure touches no current session (F14).
    ProjectLoadResult attempted;
    auto project_ptr = std::make_shared<ProjectData>(std::move(project));
    const runtime::json::LoadResult document_result =
        runtime::load_skeleton_document(project_ptr->resolved_skeleton_path());
    if (!document_result) {
        attempted.error = document_result.error;
        return attempted;
    }
    attempted.base_skeleton_document =
        marrow::allocate_shared<runtime::json::Document>(std::move(*document_result.document));

    const ProjectRuntimeResult runtime_result =
        build_project_runtime(*project_ptr, *attempted.base_skeleton_document);
    if (!runtime_result) {
        ProjectLoadResult failure;
        failure.error = runtime_result.error;
        return failure;
    }

    std::vector<std::shared_ptr<const runtime::AtlasData>> atlas_data;
    for (const std::filesystem::path& atlas_path : project_ptr->resolved_atlas_paths()) {
        const auto atlas_result = runtime::AtlasLoader::load(atlas_path);
        if (!atlas_result) {
            ProjectLoadResult failure;
            failure.error = atlas_result.error;
            return failure;
        }
        atlas_data.push_back(atlas_result.atlas_data);
    }
    attempted.project = std::move(project_ptr);
    attempted.skeleton_data = runtime_result.skeleton_data;
    attempted.atlas_data = std::move(atlas_data);

    PreviewState initial;
    initial.animation_name = attempted.project->editor_metadata.active_animation;
    initial.skin_names = attempted.project->editor_metadata.preview_skins;
    initial.slot_overrides.resize(attempted.skeleton_data->slots().size());
    PreviewController next_preview;
    std::string preview_error;
    if (!next_preview.bind(attempted.skeleton_data, std::move(initial), false, &preview_error)) {
        ProjectLoadResult failure;
        failure.error = make_session_load_error(
            options.project_path,
            std::move(preview_error));
        return failure;
    }

    impl_->load = attempted;
    impl_->load.project = std::make_shared<ProjectData>(*attempted.project);
    impl_->preview = std::move(next_preview);
    impl_->undo_entries.clear();
    impl_->redo_entries.clear();
    // The one line that differs from open(): open() loaded a project that EXISTS
    // on disk and can therefore establish a clean baseline. A created project has
    // never been written, so an empty baseline -- which serialize_project can
    // never produce -- keeps the session dirty from birth and makes it impossible
    // for it to look clean over a file that does not exist.
    impl_->saved_serialized_project.clear();
    impl_->project_file_text.clear();
    impl_->project_dirty = true;
    ++impl_->project_revision;
    ++impl_->runtime_revision;
    ++impl_->preview_revision;
    return attempted;
}

bool EditorSession::close() {
    if (impl_->editing()) {
        return false;
    }

    impl_->load = ProjectLoadResult{};
    impl_->preview = PreviewController{};
    impl_->undo_entries.clear();
    impl_->redo_entries.clear();
    impl_->saved_serialized_project.clear();
    impl_->project_file_text.clear();
    impl_->project_dirty = false;
    // BUMP, never reset. The shell drives its refresh off observed_* counters; a
    // reset to zero would let a stale observed value compare equal and skip the
    // resync that a close most needs.
    ++impl_->project_revision;
    ++impl_->runtime_revision;
    ++impl_->preview_revision;
    // next_transaction_id is deliberately NOT reset: ids must stay unique for the
    // lifetime of the session object, or a stale EditTransaction handle from
    // before the close could match a new transaction's id and write into a
    // different project.
    return true;
}

ProjectLoadResult EditorSession::open(const std::filesystem::path& path) {
    return impl_->open_document(path, runtime::json::load_document(path));
}

ProjectLoadResult EditorSession::open_text(
    const std::filesystem::path& path,
    std::string text) {
    return impl_->open_document(path, runtime::json::parse_document(text, path));
}

ProjectLoadResult EditorSession::reload() {
    if (!impl_->loaded()) {
        ProjectLoadResult result;
        result.error = make_session_load_error({}, "no editor project is open");
        return result;
    }
    if (impl_->editing()) {
        ProjectLoadResult result;
        result.error = make_session_load_error(
            impl_->load.project->source_path,
            "cannot reload a project while an edit transaction is active");
        return result;
    }

    std::string file_text;
    ProjectLoadResult attempted =
        load_project_file(impl_->load.project->source_path, &file_text);
    if (!attempted) {
        return attempted;
    }

    const PreviewController::Snapshot previous_preview = impl_->preview.capture();
    const runtime::AnimationStateSnapshot playback_snapshot =
        impl_->preview.animation_state()->capture_state();
    PreviewState reloaded_state = impl_->preview.state();
    reloaded_state.skin_names = attempted.project->editor_metadata.preview_skins;
    reloaded_state.slot_overrides.assign(attempted.skeleton_data->slots().size(), std::nullopt);
    if (!reloaded_state.animation_name.empty() &&
        attempted.skeleton_data->find_animation(reloaded_state.animation_name) == nullptr) {
        reloaded_state.animation_name = attempted.project->editor_metadata.active_animation;
    }
    PreviewController next_preview;
    std::string preview_error;
    if (!next_preview.bind(
            attempted.skeleton_data,
            std::move(reloaded_state),
            false,
            &preview_error) ||
        !next_preview.restore_playback(playback_snapshot, &preview_error)) {
        ProjectLoadResult failure;
        failure.error = make_session_load_error(
            attempted.project->source_path,
            std::move(preview_error));
        return failure;
    }
    next_preview.restore_transient_state(previous_preview);

    impl_->load = attempted;
    impl_->load.project = std::make_shared<ProjectData>(*attempted.project);
    impl_->preview = std::move(next_preview);
    impl_->undo_entries.clear();
    impl_->redo_entries.clear();
    impl_->saved_serialized_project = serialize_project(*impl_->load.project);
    impl_->project_file_text = std::move(file_text);
    impl_->project_dirty = false;
    ++impl_->project_revision;
    ++impl_->runtime_revision;
    ++impl_->preview_revision;
    return attempted;
}

SessionResult EditorSession::adopt_runtime_sources() {
    if (!impl_->loaded()) {
        return SessionResult{
            false,
            Impl::make_error(SessionErrorCode::NoProject, "No editor project is open.")};
    }
    if (impl_->editing()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot adopt runtime sources while an edit transaction is active.")};
    }

    // Everything below is built into LOCALS. The session is mutated only in the
    // commit block at the end, after the last thing that can fail has succeeded.
    // The shell used to assign `base_skeleton_document` and `atlas_data` BEFORE
    // rebuilding -- and `ShellState::load_result` is a reference into this
    // session -- so a failed rebuild had to be undone by hand, and the rollback's
    // own rebuild result was discarded. That could leave `skeleton_data` derived
    // from a different document than `base_skeleton_document`: an incoherent
    // session in which commit() validates against one document while the preview
    // shows another. Building into locals removes the rollback instead of adding
    // a second one.
    const runtime::json::LoadResult document_result =
        runtime::load_skeleton_document(impl_->load.project->resolved_skeleton_path());
    if (!document_result) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::RuntimeBuildFailed,
                "The project's skeleton source did not load.",
                document_result.error)};
    }
    const std::shared_ptr<const runtime::json::Document> next_document =
        marrow::allocate_shared<runtime::json::Document>(std::move(*document_result.document));

    std::vector<std::shared_ptr<const runtime::AtlasData>> next_atlas_data;
    const std::vector<std::filesystem::path> atlas_paths =
        impl_->load.project->resolved_atlas_paths();
    next_atlas_data.reserve(atlas_paths.size());
    for (const std::filesystem::path& atlas_path : atlas_paths) {
        const auto atlas_result = runtime::AtlasLoader::load(atlas_path);
        if (!atlas_result) {
            return SessionResult{
                false,
                Impl::make_error(
                    SessionErrorCode::RuntimeBuildFailed,
                    "A project atlas source did not load.",
                    atlas_result.error)};
        }
        next_atlas_data.push_back(atlas_result.atlas_data);
    }

    // Duration auto-extension reads the CURRENT runtime data, exactly as
    // rebuild_runtime_without_history does; it is applied to a project copy so a
    // later failure cannot leave the authored project half-extended.
    ProjectData next_project = *impl_->load.project;
    const AuthoringResult extension_result =
        auto_extend_explicit_animation_durations(&next_project, *impl_->load.skeleton_data);
    if (!extension_result) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::InvalidTransaction,
                extension_result.error)};
    }

    const ProjectRuntimeResult runtime_result =
        build_project_runtime(next_project, *next_document);
    if (!runtime_result) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::RuntimeBuildFailed,
                "The reloaded runtime sources did not produce valid runtime data.",
                runtime_result.error)};
    }

    const PreviewController::Snapshot previous_preview = impl_->preview.capture();
    const bool rebuild_playback = animation_catalog_or_timing_changed(
        *impl_->load.skeleton_data,
        *runtime_result.skeleton_data);
    const runtime::AnimationStateSnapshot playback_snapshot =
        impl_->preview.animation_state()->capture_state();
    PreviewController next_preview;
    std::string preview_error;
    if (!next_preview.bind(
            runtime_result.skeleton_data,
            impl_->preview.state(),
            true,
            &preview_error) ||
        (!rebuild_playback &&
         !next_preview.restore_playback(playback_snapshot, &preview_error))) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::PreviewUpdateFailed,
                std::move(preview_error))};
    }
    next_preview.restore_transient_state(previous_preview);

    // Commit. The four runtime fields move together, so skeleton_data is always
    // derived from the base_skeleton_document sitting beside it.
    *impl_->load.project = std::move(next_project);
    impl_->load.base_skeleton_document = next_document;
    impl_->load.atlas_data = std::move(next_atlas_data);
    impl_->load.skeleton_data = runtime_result.skeleton_data;
    impl_->replace_preview(std::move(next_preview));
    impl_->update_dirty();
    // Adoption replaces runtime SOURCES, never the authored project, so
    // project_revision does not move. History snapshots hold ProjectData only and
    // stay valid across it.
    ++impl_->runtime_revision;
    ++impl_->preview_revision;
    return SessionResult{true, std::nullopt};
}

namespace {

/// The files themselves, because a save may write the paths to them differently.
std::vector<std::filesystem::path> runtime_asset_files(const ProjectData& project) {
    std::vector<std::filesystem::path> files = project.resolved_atlas_paths();
    files.push_back(project.resolved_skeleton_path());
    for (std::filesystem::path& file : files) {
        std::error_code error;
        if (auto real = std::filesystem::weakly_canonical(file, error); !error) {
            file = std::move(real);
        }
    }
    return files;
}

} // namespace

SessionResult EditorSession::adopt_project_text(
    std::string_view text,
    EditDescriptor descriptor,
    bool exact) {
    const auto refused = [](SessionErrorCode code,
                            std::string message,
                            std::optional<runtime::json::LoadError> detail = std::nullopt) {
        return SessionResult{
            false, Impl::make_error(code, std::move(message), std::move(detail))};
    };
    if (!impl_->loaded()) {
        return refused(SessionErrorCode::NoProject, "No editor project is open.");
    }
    if (impl_->editing()) {
        return refused(
            SessionErrorCode::TransactionAlreadyActive,
            "Cannot adopt a project text while an edit transaction is active.");
    }

    const ProjectData& current = *impl_->load.project;
    const runtime::json::LoadResult document =
        runtime::json::parse_document(text, current.source_path);
    if (!document) {
        return refused(
            SessionErrorCode::InvalidTransaction,
            "The project text is not valid JSON.",
            document.error);
    }
    Impl::HistoryEntry entry;
    ProjectData& project = entry.after.project;
    if (auto error = project_detail::parse_project_document(*document.document, &project)) {
        return refused(
            SessionErrorCode::InvalidTransaction,
            "The project text is not a valid project.",
            std::move(error));
    }
    if (runtime_asset_files(project) != runtime_asset_files(current)) {
        return refused(
            SessionErrorCode::InvalidTransaction,
            "The project text names other runtime assets.");
    }
    ProjectSaveError save_error;
    if (!project_detail::validate_project_for_save(project, &save_error)) {
        return refused(SessionErrorCode::InvalidTransaction, std::move(save_error.message));
    }
    entry.after.serialized_project = serialize_project(project);
    if (exact && entry.after.serialized_project != text) {
        return refused(
            SessionErrorCode::TextNotCanonical,
            "This build of Marrow writes the project text differently.");
    }

    entry.before = impl_->capture_history();
    entry.after.preview_state = entry.before.preview_state;
    if (Impl::projects_equal(entry.before, entry.after)) {
        return {};
    }
    entry.descriptor = std::move(descriptor);
    if (entry.descriptor.label.empty()) {
        entry.descriptor.label = "Edit project";
    }
    entry.descriptor.allow_merge = false;
    entry.descriptor.impacts =
        EditImpact::Project | EditImpact::Runtime | EditImpact::Preview;
    // Not `commit`: it extends durations and synchronizes loops, which refuses a text
    // that already went through both.
    SessionResult result = impl_->apply_history(entry, false);
    if (!result) {
        if (result.error->code == SessionErrorCode::RuntimeBuildFailed) {
            result.error->message = "The project text did not produce valid runtime data.";
        }
        return result;
    }
    entry.after.preview_state = impl_->preview.state();
    impl_->push_history(std::move(entry));
    return result;
}

void EditorSession::note_project_file_text(std::string text) {
    impl_->saved_serialized_project.clear();
    ProjectData project;
    const runtime::json::LoadResult document = runtime::json::parse_document(text);
    if (document && !project_detail::parse_project_document(*document.document, &project)) {
        impl_->saved_serialized_project = serialize_project(project);
    }
    impl_->project_file_text = std::move(text);
    impl_->update_dirty();
}

ProjectSaveResult EditorSession::save(
    const std::filesystem::path& path,
    const std::function<bool(const std::filesystem::path&)>& may_replace) {
    if (!impl_->loaded()) {
        return make_save_failure(path, "no editor project is open");
    }
    if (impl_->editing()) {
        return make_save_failure(path, "cannot save while an edit transaction is active");
    }
    const std::filesystem::path output_path =
        path.empty() ? impl_->load.project->source_path : path;
    if (output_path.empty()) {
        return make_save_failure(output_path, "the project does not have a source path");
    }

    ProjectSaveResult result = save_project(*impl_->load.project, output_path, may_replace);
    if (!result) {
        return result;
    }
    const bool source_changed = impl_->load.project->source_path != result.project->source_path;
    impl_->load.project = std::make_shared<ProjectData>(*result.project);
    if (source_changed) {
        // A Save As rewrites the project's relative references so they still
        // resolve (save_project -> rebase_project_paths). Every history snapshot
        // holds a whole ProjectData carrying those same references, so rebasing
        // only `source_path` would leave each snapshot pairing the NEW directory
        // with the OLD relative paths: an undo would restore an in-memory project
        // that no longer opens once saved. Rebase the snapshot itself, through
        // the same single rule, and re-serialize the cached string that
        // `histories_equal` and `apply_history`'s change detection compare -- the
        // six rebased fields are all serialized, so a cached string left alone
        // would describe a project that no longer exists.
        const auto rebase_history = [&](std::vector<Impl::HistoryEntry>* entries) {
            const auto rebase_snapshot = [&](Impl::HistorySnapshot& snapshot) {
                snapshot.project =
                    rebase_project_paths(snapshot.project, result.project->source_path);
                snapshot.serialized_project = serialize_project(snapshot.project);
            };
            for (Impl::HistoryEntry& entry : *entries) {
                rebase_snapshot(entry.before);
                rebase_snapshot(entry.after);
                entry.descriptor.allow_merge = false;
            }
        };
        rebase_history(&impl_->undo_entries);
        rebase_history(&impl_->redo_entries);
    } else {
        // Saving establishes a history boundary: subsequent edits with the
        // same merge key must remain independently undoable.
        for (Impl::HistoryEntry& entry : impl_->undo_entries) {
            entry.descriptor.allow_merge = false;
        }
        for (Impl::HistoryEntry& entry : impl_->redo_entries) {
            entry.descriptor.allow_merge = false;
        }
    }
    impl_->saved_serialized_project = serialize_project(*impl_->load.project);
    impl_->project_file_text = impl_->saved_serialized_project;
    impl_->project_dirty = false;
    if (source_changed) {
        ++impl_->project_revision;
    }
    return result;
}

ProjectExportResult EditorSession::export_runtime(const ProjectExportOptions& options) const {
    if (!impl_->loaded()) {
        return make_export_failure(options.skeleton_output_path, "no editor project is open");
    }
    if (impl_->editing()) {
        return make_export_failure(
            options.skeleton_output_path,
            "cannot export while an edit transaction is active");
    }
    return export_runtime_assets(
        *impl_->load.project,
        *impl_->load.base_skeleton_document,
        options);
}

bool EditorSession::has_project() const noexcept { return impl_->loaded(); }
const ProjectData* EditorSession::project() const noexcept { return impl_->load.project.get(); }
const runtime::json::Document* EditorSession::base_skeleton_document() const noexcept {
    return impl_->load.base_skeleton_document.get();
}
const runtime::SkeletonData* EditorSession::runtime_data() const noexcept {
    return impl_->load.skeleton_data.get();
}
const std::vector<std::shared_ptr<const runtime::AtlasData>>& EditorSession::atlas_data() const noexcept {
    return impl_->load.atlas_data;
}
const PreviewState& EditorSession::preview_state() const noexcept { return impl_->preview.state(); }
const runtime::Skeleton* EditorSession::preview_skeleton() const noexcept {
    return impl_->preview.skeleton();
}
const runtime::AnimationState* EditorSession::preview_animation_state() const noexcept {
    return impl_->preview.animation_state();
}
const std::vector<runtime::AnimationEvent>& EditorSession::preview_events() const noexcept {
    return impl_->preview.events();
}
runtime::RootMotionDelta EditorSession::preview_root_motion_delta() const noexcept {
    return impl_->preview.root_motion_delta();
}
runtime::RootMotionDelta EditorSession::preview_root_motion_total() const noexcept {
    return impl_->preview.root_motion_total();
}

bool EditorSession::select_animation(std::string_view animation_name, bool reset_time) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    std::string error;
    if (!impl_->preview.select_animation(animation_name, reset_time, &error)) {
        return false;
    }
    ++impl_->preview_revision;
    return true;
}

bool EditorSession::select_setup_pose() {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    std::string error;
    if (!impl_->preview.select_setup_pose(&error)) {
        return false;
    }
    ++impl_->preview_revision;
    return true;
}

bool EditorSession::seek(double time_seconds) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    std::string error;
    if (!impl_->preview.seek(time_seconds, &error)) {
        return false;
    }
    ++impl_->preview_revision;
    return true;
}

bool EditorSession::advance(double delta_seconds) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    std::string error;
    if (!impl_->preview.advance(delta_seconds, &error)) {
        return false;
    }
    ++impl_->preview_revision;
    return true;
}

bool EditorSession::advance_parameter_state(double delta_seconds) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    bool changed = false;
    std::string error;
    if (!impl_->preview.advance_parameter_state(delta_seconds, &changed, &error)) {
        return false;
    }
    if (changed) {
        ++impl_->preview_revision;
    }
    return true;
}

void EditorSession::set_playing(bool playing) noexcept {
    if (!impl_->loaded() || impl_->active_transaction.has_value() ||
        impl_->preview.state().playing == playing) {
        return;
    }
    impl_->preview.set_playing(playing);
    ++impl_->preview_revision;
}

bool EditorSession::set_loop(bool loop) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    const bool changed = impl_->preview.state().loop != loop;
    std::string error;
    if (!impl_->preview.set_loop(loop, &error)) {
        return false;
    }
    if (changed) {
        ++impl_->preview_revision;
    }
    return true;
}

bool EditorSession::set_reverse(bool reverse) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    const bool changed = impl_->preview.state().reverse != reverse;
    std::string error;
    if (!impl_->preview.set_reverse(reverse, &error)) {
        return false;
    }
    if (changed) {
        ++impl_->preview_revision;
    }
    return true;
}

bool EditorSession::set_queue(
    std::string_view animation_name,
    double delay_seconds,
    std::optional<double> mix_duration) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    std::string error;
    if (!impl_->preview.set_queue(animation_name, delay_seconds, mix_duration, &error)) {
        return false;
    }
    ++impl_->preview_revision;
    return true;
}

bool EditorSession::clear_queue() {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    const bool changed = impl_->preview.state().queue_enabled;
    std::string error;
    if (!impl_->preview.clear_queue(&error)) {
        return false;
    }
    if (changed) {
        ++impl_->preview_revision;
    }
    return true;
}

SessionResult EditorSession::set_preview_skins(
    std::vector<std::string> skin_names,
    EditDescriptor descriptor) {
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.set_preview_skins(std::move(skin_names))) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

SessionResult EditorSession::set_preview_attachment(
    std::size_t slot_index,
    std::optional<std::size_t> skin_index,
    std::string attachment_name,
    EditDescriptor descriptor) {
    if (descriptor.merge_key == "preview-attachment") {
        descriptor.merge_key += ":" + std::to_string(slot_index);
    }
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.set_preview_attachment(
            slot_index,
            skin_index,
            std::move(attachment_name))) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

SessionResult EditorSession::reset_preview_attachment(
    std::size_t slot_index,
    EditDescriptor descriptor) {
    if (descriptor.merge_key == "preview-attachment") {
        descriptor.merge_key += ":" + std::to_string(slot_index);
    }
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.reset_preview_attachment(slot_index)) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

SessionResult EditorSession::set_preview_parameter_value(
    std::string parameter_id,
    double value,
    EditDescriptor descriptor) {
    if (descriptor.merge_key == "preview-parameter") {
        descriptor.merge_key += ":" + parameter_id;
    }
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.set_preview_parameter_value(std::move(parameter_id), value)) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

std::optional<double> EditorSession::evaluate_preview_parameter_value(
    std::string_view parameter_id,
    double value) const {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return std::nullopt;
    }
    return impl_->preview.evaluate_parameter_value(parameter_id, value);
}

SessionResult EditorSession::set_preview_expression(
    std::optional<std::string> expression_id,
    EditDescriptor descriptor) {
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.set_preview_expression(std::move(expression_id))) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

SessionResult EditorSession::set_preview_lip_input(
    double amplitude,
    std::string phoneme,
    EditDescriptor descriptor) {
    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }
    if (!transaction.set_preview_lip_input(amplitude, std::move(phoneme))) {
        const std::optional<SessionError> error = transaction.error();
        transaction.cancel();
        return SessionResult{false, error};
    }
    return transaction.commit();
}

SessionResult EditorSession::edit_animation_catalog(
    AnimationCatalogEdit edit,
    EditDescriptor descriptor) {
    if (!impl_->loaded()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::NoProject,
                "No editor project is open.")};
    }

    EditTransaction transaction = begin_edit(std::move(descriptor));
    if (!transaction) {
        return SessionResult{false, transaction.error()};
    }

    AuthoringResult authoring_result;
    switch (edit.kind) {
    case AnimationCatalogEditKind::Create:
        authoring_result = create_animation(
            transaction.project(),
            *impl_->load.base_skeleton_document,
            edit.destination_animation);
        break;
    case AnimationCatalogEditKind::Duplicate:
        authoring_result = duplicate_animation(
            transaction.project(),
            *impl_->load.base_skeleton_document,
            edit.source_animation,
            edit.destination_animation);
        break;
    case AnimationCatalogEditKind::Rename:
        authoring_result = rename_animation(
            transaction.project(),
            *impl_->load.base_skeleton_document,
            edit.source_animation,
            edit.destination_animation);
        break;
    case AnimationCatalogEditKind::Delete:
        authoring_result = delete_animation(
            transaction.project(),
            *impl_->load.base_skeleton_document,
            edit.source_animation);
        break;
    }

    if (!authoring_result) {
        const std::string message = authoring_result.error;
        transaction.cancel();
        return SessionResult{
            false,
            Impl::make_error(SessionErrorCode::InvalidTransaction, message)};
    }
    if (!authoring_result.changed) {
        transaction.cancel();
        return {};
    }

    PreviewState desired_preview = impl_->preview.state();
    const auto select_animation = [&](std::string animation_name) {
        if (desired_preview.animation_name == animation_name) {
            return;
        }
        desired_preview.animation_name = std::move(animation_name);
        desired_preview.time_seconds = 0.0;
        desired_preview.playing = false;
    };
    const auto remove_queue = [&]() {
        desired_preview.queue_enabled = false;
        desired_preview.queued_animation_name.clear();
    };

    switch (edit.kind) {
    case AnimationCatalogEditKind::Create:
    case AnimationCatalogEditKind::Duplicate:
        select_animation(edit.destination_animation);
        break;
    case AnimationCatalogEditKind::Rename:
        if (desired_preview.animation_name == edit.source_animation) {
            // Rename is identity-preserving: keep playback time and running
            // state while remapping the catalog reference.
            desired_preview.animation_name = edit.destination_animation;
        }
        if (desired_preview.queued_animation_name == edit.source_animation) {
            desired_preview.queued_animation_name = edit.destination_animation;
        }
        if (desired_preview.queue_enabled &&
            desired_preview.queued_animation_name == desired_preview.animation_name) {
            remove_queue();
        }
        break;
    case AnimationCatalogEditKind::Delete:
        if (desired_preview.animation_name == edit.source_animation) {
            std::string replacement = transaction.project()->editor_metadata.active_animation;
            if (replacement.empty() || replacement == edit.source_animation) {
                const auto replacement_it = std::find_if(
                    impl_->load.skeleton_data->animations().begin(),
                    impl_->load.skeleton_data->animations().end(),
                    [&](const runtime::AnimationData& animation) {
                        return animation.name != edit.source_animation;
                    });
                replacement = replacement_it != impl_->load.skeleton_data->animations().end()
                    ? replacement_it->name
                    : std::string{};
            }
            select_animation(std::move(replacement));
        }
        if (desired_preview.queued_animation_name == edit.source_animation ||
            (desired_preview.queue_enabled &&
             desired_preview.queued_animation_name == desired_preview.animation_name)) {
            remove_queue();
        }
        break;
    }

    impl_->active_transaction->pending_preview_state = std::move(desired_preview);
    return transaction.commit();
}

EditorSession::EditTransaction EditorSession::begin_edit(EditDescriptor descriptor) {
    if (!impl_->loaded()) {
        return EditTransaction(
            nullptr,
            0U,
            Impl::make_error(SessionErrorCode::NoProject, "No editor project is open."));
    }
    if (impl_->active_transaction.has_value()) {
        return EditTransaction(
            nullptr,
            0U,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "EditorSession edit transactions cannot be nested."));
    }
    if (descriptor.label.empty()) {
        descriptor.label = "Edit project";
    }
    const std::uint64_t id = impl_->next_transaction_id++;
    impl_->active_transaction = Impl::ActiveTransaction{
        id,
        std::move(descriptor),
        impl_->capture_history(),
        impl_->preview.capture(),
        impl_->load.skeleton_data,
        impl_->preview.animation_state()->capture_state(),
        std::nullopt,
        false,
        false};
    return EditTransaction(impl_.get(), id);
}

bool EditorSession::transaction_active() const noexcept {
    return impl_->active_transaction.has_value();
}

SessionResult EditorSession::begin_edit_group() {
    if (!impl_->loaded()) {
        return SessionResult{
            false,
            Impl::make_error(SessionErrorCode::NoProject, "No editor project is open.")};
    }
    if (impl_->editing()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot begin an edit group while another edit is active.")};
    }
    impl_->edit_group = impl_->capture_history();
    return {};
}

EditGroupResult EditorSession::end_edit_group(bool keep, std::string label) {
    EditGroupResult result;
    if (!impl_->edit_group.has_value()) {
        result.error = Impl::make_error(
            SessionErrorCode::InvalidTransaction, "No edit group is active.");
        return result;
    }
    if (impl_->active_transaction.has_value()) {
        result.error = Impl::make_error(
            SessionErrorCode::TransactionAlreadyActive,
            "Cannot end an edit group while one of its edits is active.");
        return result;
    }

    Impl::HistorySnapshot before = std::move(*impl_->edit_group);
    impl_->edit_group.reset();
    Impl::HistorySnapshot after = impl_->capture_history();
    result.project_changed = !Impl::projects_equal(before, after);
    result.preview_changed =
        !preview_states_equal(before.preview_state, after.preview_state);
    if (!result.project_changed && !result.preview_changed) {
        return result;
    }
    EditDescriptor descriptor;
    descriptor.label = label.empty() ? "Edit project" : std::move(label);
    Impl::HistoryEntry entry{std::move(descriptor), std::move(before), std::move(after)};
    if (keep) {
        impl_->push_history(std::move(entry));
    } else {
        result.error = impl_->apply_history(entry, true).error;
    }
    return result;
}

bool EditorSession::edit_group_active() const noexcept {
    return impl_->edit_group.has_value();
}

SessionResult EditorSession::undo() {
    if (impl_->editing()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot undo while an edit transaction is active.")};
    }
    if (impl_->undo_entries.empty()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::HistoryEmpty,
                "There is no editor action to undo.")};
    }
    Impl::HistoryEntry entry = impl_->undo_entries.back();
    const SessionResult result = impl_->apply_history(entry, true);
    if (!result) {
        return result;
    }
    impl_->undo_entries.pop_back();
    impl_->redo_entries.push_back(std::move(entry));
    return result;
}

SessionResult EditorSession::revert_last_edit() {
    // `undo()` without the redo push. Same guards, deliberately: a revert during
    // an active transaction is as wrong as an undo during one, and
    // `clear_history()` carries the identical guard.
    if (impl_->editing()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot revert an edit while an edit transaction is active.")};
    }
    if (impl_->undo_entries.empty()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::HistoryEmpty,
                "There is no editor action to revert.")};
    }
    Impl::HistoryEntry entry = impl_->undo_entries.back();
    const SessionResult result = impl_->apply_history(entry, true);
    if (!result) {
        return result;
    }
    impl_->undo_entries.pop_back();
    // The entry is DROPPED here rather than pushed onto `redo_entries`. That one
    // absent line is the whole difference from `undo()`, and it is what keeps a
    // failed rollback from arming a Redo that would replay it.
    return result;
}

SessionResult EditorSession::redo() {
    if (impl_->editing()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot redo while an edit transaction is active.")};
    }
    if (impl_->redo_entries.empty()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::HistoryEmpty,
                "There is no editor action to redo.")};
    }
    Impl::HistoryEntry entry = impl_->redo_entries.back();
    const SessionResult result = impl_->apply_history(entry, false);
    if (!result) {
        return result;
    }
    impl_->redo_entries.pop_back();
    impl_->undo_entries.push_back(std::move(entry));
    return result;
}

bool EditorSession::can_undo() const noexcept { return !impl_->undo_entries.empty(); }
bool EditorSession::can_redo() const noexcept { return !impl_->redo_entries.empty(); }
std::size_t EditorSession::undo_count() const noexcept { return impl_->undo_entries.size(); }
std::size_t EditorSession::redo_count() const noexcept { return impl_->redo_entries.size(); }
std::string_view EditorSession::undo_label() const noexcept {
    return impl_->undo_entries.empty()
        ? std::string_view{}
        : std::string_view(impl_->undo_entries.back().descriptor.label);
}
std::string_view EditorSession::redo_label() const noexcept {
    return impl_->redo_entries.empty()
        ? std::string_view{}
        : std::string_view(impl_->redo_entries.back().descriptor.label);
}
void EditorSession::stash_redo_stack() noexcept {
    if (impl_->editing()) {
        return;
    }
    impl_->stashed_redo = std::move(impl_->redo_entries);
    impl_->redo_entries.clear();
}

void EditorSession::restore_stashed_redo() noexcept {
    if (impl_->editing()) {
        return;
    }
    impl_->redo_entries = std::move(impl_->stashed_redo);
    impl_->stashed_redo.clear();
}

void EditorSession::drop_redo_stash() noexcept {
    impl_->stashed_redo.clear();
}

void EditorSession::clear_history() noexcept {
    if (impl_->editing()) {
        return;
    }
    impl_->undo_entries.clear();
    impl_->redo_entries.clear();
}

const std::string& EditorSession::project_file_text() const noexcept {
    return impl_->project_file_text;
}
bool EditorSession::dirty() const noexcept { return impl_->project_dirty; }
std::uint64_t EditorSession::project_revision() const noexcept {
    return impl_->project_revision;
}
std::uint64_t EditorSession::runtime_revision() const noexcept {
    return impl_->runtime_revision;
}
std::uint64_t EditorSession::preview_revision() const noexcept {
    return impl_->preview_revision;
}

ProjectLoadResult& EditorSession::mutable_load_result() { return impl_->load; }
runtime::Skeleton* EditorSession::mutable_preview_skeleton() noexcept {
    return impl_->preview.mutable_skeleton();
}
runtime::AnimationState* EditorSession::mutable_preview_animation_state() noexcept {
    return impl_->preview.mutable_animation_state();
}

void EditorSession::keep_replaced_runtime(bool keep) {
    impl_->replaced_previews.reset();
    if (keep) {
        impl_->replaced_previews.emplace();
    }
}

bool EditorSession::sync_preview_state(const PreviewState& state) {
    if (!impl_->loaded() || impl_->active_transaction.has_value()) {
        return false;
    }
    const PreviewController::Snapshot current = impl_->preview.capture();
    if (preview_states_equal(current.state, state)) {
        return true;
    }
    const bool restored = impl_->preview.restore(
        PreviewController::Snapshot{
            state,
            current.root_motion_delta,
            current.root_motion_total,
            current.events},
        nullptr);
    if (restored && !preview_states_equal(current.state, impl_->preview.state())) {
        ++impl_->preview_revision;
    }
    return restored;
}

SessionResult EditorSession::commit_external_edit(
    const ProjectData& before_project,
    const PreviewState& before_preview,
    EditDescriptor descriptor,
    bool runtime_is_current) {
    if (!impl_->loaded()) {
        return SessionResult{
            false,
            Impl::make_error(SessionErrorCode::NoProject, "No editor project is open.")};
    }
    if (impl_->active_transaction.has_value()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot adopt an external edit while a transaction is active.")};
    }
    if (descriptor.label.empty()) {
        descriptor.label = "Edit project";
    }

    Impl::HistorySnapshot before_history;
    before_history.project = before_project;
    before_history.serialized_project = serialize_project(before_project);
    before_history.preview_state = before_preview;
    const PreviewController::Snapshot current_preview = impl_->preview.capture();
    const std::uint64_t id = impl_->next_transaction_id++;
    impl_->active_transaction = Impl::ActiveTransaction{
        id,
        std::move(descriptor),
        std::move(before_history),
        PreviewController::Snapshot{
            before_preview,
            current_preview.root_motion_delta,
            current_preview.root_motion_total,
            current_preview.events},
        impl_->load.skeleton_data,
        impl_->preview.animation_state()->capture_state(),
        std::nullopt,
        runtime_is_current,
        false};
    return impl_->commit(id);
}

SessionResult EditorSession::rebuild_runtime_without_history() {
    if (!impl_->loaded()) {
        return SessionResult{
            false,
            Impl::make_error(SessionErrorCode::NoProject, "No editor project is open.")};
    }
    if (impl_->active_transaction.has_value()) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::TransactionAlreadyActive,
                "Cannot rebuild runtime while an edit transaction is active.")};
    }

    const ProjectData project_before_extension = *impl_->load.project;
    const AuthoringResult extension_result =
        auto_extend_explicit_animation_durations(
            impl_->load.project.get(), *impl_->load.skeleton_data);
    if (!extension_result) {
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::InvalidTransaction,
                extension_result.error)};
    }

    const ProjectRuntimeResult runtime_result = build_project_runtime(
        *impl_->load.project,
        *impl_->load.base_skeleton_document);
    if (!runtime_result) {
        if (extension_result.changed) {
            *impl_->load.project = project_before_extension;
        }
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::RuntimeBuildFailed,
                "The project did not produce valid runtime data.",
                runtime_result.error)};
    }

    const PreviewController::Snapshot previous_preview = impl_->preview.capture();
    const bool rebuild_playback = animation_catalog_or_timing_changed(
        *impl_->load.skeleton_data, *runtime_result.skeleton_data);
    const runtime::AnimationStateSnapshot playback_snapshot =
        impl_->preview.animation_state()->capture_state();
    PreviewController next_preview;
    std::string preview_error;
    if (!next_preview.bind(
            runtime_result.skeleton_data,
            impl_->preview.state(),
            true,
            &preview_error) ||
        (!rebuild_playback &&
         !next_preview.restore_playback(playback_snapshot, &preview_error))) {
        if (extension_result.changed) {
            *impl_->load.project = project_before_extension;
        }
        return SessionResult{
            false,
            Impl::make_error(
                SessionErrorCode::PreviewUpdateFailed,
                std::move(preview_error))};
    }
    next_preview.restore_transient_state(previous_preview);

    impl_->load.skeleton_data = runtime_result.skeleton_data;
    impl_->replace_preview(std::move(next_preview));
    impl_->update_dirty();
    ++impl_->runtime_revision;
    ++impl_->preview_revision;
    return SessionResult{true, std::nullopt};
}

EditorSession::EditTransaction::EditTransaction() noexcept = default;
EditorSession::EditTransaction::EditTransaction(
    Impl* impl,
    std::uint64_t transaction_id,
    std::optional<SessionError> error) noexcept
    : impl_(impl), transaction_id_(transaction_id), error_(std::move(error)) {}

EditorSession::EditTransaction::~EditTransaction() { cancel(); }

EditorSession::EditTransaction::EditTransaction(EditTransaction&& other) noexcept
    : impl_(std::exchange(other.impl_, nullptr)),
      transaction_id_(std::exchange(other.transaction_id_, 0U)),
      error_(std::move(other.error_)) {}

EditorSession::EditTransaction& EditorSession::EditTransaction::operator=(
    EditTransaction&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    cancel();
    impl_ = std::exchange(other.impl_, nullptr);
    transaction_id_ = std::exchange(other.transaction_id_, 0U);
    error_ = std::move(other.error_);
    return *this;
}

EditorSession::EditTransaction::operator bool() const noexcept {
    return impl_ != nullptr && transaction_id_ != 0U && !error_.has_value();
}

const std::optional<SessionError>& EditorSession::EditTransaction::error() const noexcept {
    return error_;
}

ProjectData* EditorSession::EditTransaction::project() noexcept {
    if (!*this || !impl_->active_transaction.has_value() ||
        impl_->active_transaction->id != transaction_id_) {
        return nullptr;
    }
    return impl_->load.project.get();
}

const ProjectData* EditorSession::EditTransaction::project() const noexcept {
    return const_cast<EditTransaction*>(this)->project();
}

bool EditorSession::EditTransaction::set_preview_skins(
    std::vector<std::string> skin_names) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->set_preview_skins(std::move(skin_names), &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

bool EditorSession::EditTransaction::set_preview_attachment(
    std::size_t slot_index,
    std::optional<std::size_t> skin_index,
    std::string attachment_name) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->set_preview_attachment(
            slot_index,
            skin_index,
            std::move(attachment_name),
            &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

bool EditorSession::EditTransaction::reset_preview_attachment(std::size_t slot_index) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->reset_preview_attachment(slot_index, &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

bool EditorSession::EditTransaction::set_preview_parameter_value(
    std::string parameter_id,
    double value) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->set_preview_parameter_value(std::move(parameter_id), value, &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

bool EditorSession::EditTransaction::set_preview_expression(
    std::optional<std::string> expression_id) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->set_preview_expression(std::move(expression_id), &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

bool EditorSession::EditTransaction::set_preview_lip_input(
    double amplitude,
    std::string phoneme) {
    if (!*this) {
        return false;
    }
    SessionError error;
    if (!impl_->set_preview_lip_input(amplitude, std::move(phoneme), &error)) {
        error_ = std::move(error);
        return false;
    }
    return true;
}

SessionResult EditorSession::EditTransaction::refresh_runtime() {
    if (!*this) {
        return SessionResult{
            false,
            error_.has_value()
                ? error_
                : std::optional<SessionError>(Impl::make_error(
                      SessionErrorCode::InvalidTransaction,
                      "The edit transaction is not active."))};
    }
    SessionResult result = impl_->refresh_runtime(transaction_id_);
    if (!result) {
        error_ = result.error;
    }
    return result;
}

SessionResult EditorSession::EditTransaction::commit() {
    if (!*this) {
        SessionResult result{
            false,
            error_.has_value()
                ? error_
                : std::optional<SessionError>(Impl::make_error(
                      SessionErrorCode::InvalidTransaction,
                      "The edit transaction is not active."))};
        if (impl_ != nullptr && transaction_id_ != 0U &&
            impl_->active_transaction.has_value() &&
            impl_->active_transaction->id == transaction_id_) {
            impl_->restore_active_transaction();
        }
        impl_ = nullptr;
        transaction_id_ = 0U;
        return result;
    }
    SessionResult result = impl_->commit(transaction_id_);
    impl_ = nullptr;
    transaction_id_ = 0U;
    if (!result) {
        error_ = result.error;
    }
    return result;
}

void EditorSession::EditTransaction::cancel() noexcept {
    if (impl_ != nullptr && transaction_id_ != 0U &&
        impl_->active_transaction.has_value() &&
        impl_->active_transaction->id == transaction_id_) {
        impl_->restore_active_transaction();
    }
    impl_ = nullptr;
    transaction_id_ = 0U;
}

} // namespace marrow::editor
