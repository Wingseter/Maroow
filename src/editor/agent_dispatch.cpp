#include "marrow/editor/agent_dispatch.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <vector>

#include "marrow/editor/project.hpp"
#include "marrow/editor/psd_reimport_commit.hpp"
#include "marrow/editor/session.hpp"
#include "agent_dispatch_internal.hpp"
#include "marrow/editor/authoring.hpp"

namespace marrow::editor {

namespace json = marrow::runtime::json;

namespace agent_detail {

constexpr double kKeyTimeEpsilon = 1e-6;
constexpr std::size_t kMaxAgentActivityEntries = 200;

constexpr OperationSpec kOperationSpecs[] = {
    {"operations.list", "inspection", false, false, false, false, &handle_management_operation},
    {"scene.describe", "inspection", false, false, false, true, &handle_inspection_operation},
    {"bones.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"bones.describe", "inspection", false, false, false, true, &handle_inspection_operation},
    {"animation.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"slots.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"skins.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"attachments.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"constraints.list", "inspection", false, false, false, true, &handle_inspection_operation},
    {"parameters.list", "inspection", false, false, false, true, &handle_parameter_operation},
    {"timeline.describe", "inspection", false, false, false, true, &handle_inspection_operation},
    {"timeline.keys", "inspection", false, false, false, true, &handle_inspection_operation},
    {"mesh.describe", "inspection", false, false, false, true, &handle_inspection_operation},
    {"project.diagnostics", "inspection", false, false, false, true, &handle_inspection_operation},
    {"export.preview", "validation", false, false, false, true, &handle_inspection_operation},
    {"runtime.validate", "validation", false, false, false, true, &handle_inspection_operation},
    {"compare_runtime_export", "validation", false, false, false, true, &handle_inspection_operation},
    {"agent.permissions.describe", "management", false, false, false, false, &handle_management_operation},
    {"agent.pause", "management", false, false, false, false, &handle_management_operation},
    {"agent.resume", "management", false, false, false, false, &handle_management_operation},
    {"agent.terminate", "management", false, false, false, false, &handle_management_operation},
    {"undo", "edit", true, false, false, true, &handle_editing_operation},
    {"redo", "edit", true, false, false, true, &handle_editing_operation},
    {"batch", "edit", true, false, true, true, &handle_batch_operation},
    {"parameter.set", "edit", true, false, true, true, &handle_parameter_operation},
    {"deformer.create", "edit", true, false, true, true, &handle_parameter_operation},
    {"keyform.capture", "edit", true, false, true, true, &handle_parameter_operation},
    {"expression.create", "edit", true, false, true, true, &handle_parameter_operation},
    {"lip_sync.map", "edit", true, false, true, true, &handle_parameter_operation},
    {"animation.create", "edit", true, false, true, true, &handle_editing_operation},
    {"animation.duplicate", "edit", true, false, true, true, &handle_editing_operation},
    {"animation.rename", "edit", true, false, true, true, &handle_editing_operation},
    {"animation.delete", "edit", true, false, true, true, &handle_editing_operation},
    {"animation.set_duration", "edit", true, false, true, true, &handle_editing_operation},
    {"timeline.retime_keyframes", "edit", true, false, true, true, &handle_editing_operation},
    {"timeline.set_interpolation", "edit", true, false, true, true, &handle_editing_operation},
    {"timeline.set_curve_mode", "edit", true, false, true, true, &handle_editing_operation},
    {"timeline.set_loop_sync", "edit", true, false, true, true, &handle_editing_operation},
    {"timeline.scale_key_times", "edit", true, false, true, true, &handle_editing_operation},
    {"set_transform", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_transform_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"set_event_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_event_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"set_deform_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_deform_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"set_vertex_weights", "edit", true, false, true, true, &handle_editing_operation},
    {"normalize_weights", "edit", true, false, true, true, &handle_editing_operation},
    {"mesh.rebind_weights", "edit", true, false, true, true, &handle_editing_operation},
    {"mesh.generate_weights", "edit", true, false, true, true, &handle_editing_operation},
    {"edit_ik_constraint", "edit", true, false, true, true, &handle_constraint_operation},
    {"edit_path_constraint", "edit", true, false, true, true, &handle_constraint_operation},
    {"edit_transform_constraint", "edit", true, false, true, true, &handle_constraint_operation},
    {"edit_physics_constraint", "edit", true, false, true, true, &handle_constraint_operation},
    {"constraint.rename", "edit", true, false, true, true, &handle_constraint_operation},
    {"constraint.delete", "edit", true, false, true, true, &handle_constraint_operation},
    {"set_slot_color_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_slot_color_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"set_attachment_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_attachment_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    // MAR-185. `dry_run_supported` mirrors the family exactly: every
    // `set_*_keyframe` supports a dry run, every `remove_*_keyframe` does not.
    // The dispatcher ENFORCES the flag, so it is behaviour, not documentation.
    {"set_inherit_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_inherit_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"set_draw_order_keyframe", "edit", true, false, true, true, &handle_editing_operation},
    {"remove_draw_order_keyframe", "edit", true, false, false, true, &handle_editing_operation},
    {"save", "management", true, true, false, true, &handle_management_operation},
    {"export_runtime", "management", true, true, false, true, &handle_management_operation},
    {"import.spine_json", "management", true, true, true, true, &handle_management_operation},
    {"import.spine_atlas", "management", true, true, true, true, &handle_management_operation},
    {"import.psd_layers", "management", true, true, true, true, &handle_management_operation},
    {"atlas.pack", "management", true, true, true, true, &handle_management_operation},
};

const OperationSpec* find_operation(std::string_view op) {
    for (const OperationSpec& spec : kOperationSpecs) {
        if (spec.name == op) {
            return &spec;
        }
    }
    return nullptr;
}

bool op_allowed_while_paused(const OperationSpec& spec) {
    return !spec.mutating;
}

json::Value object_value(json::Value::Object object) {
    return json::Value(std::move(object), {});
}

json::Value array_value(json::Value::Array array) {
    return json::Value(std::move(array), {});
}

json::Value string_value(std::string value) {
    return json::Value(std::move(value), {});
}

json::Value number_value(std::size_t value) {
    return json::Value(static_cast<double>(value), {});
}

json::Value number_value(double value) {
    return json::Value(value, {});
}

json::Value runtime_number_value(std::initializer_list<float> terms) {
    double value = 0.0;
    double error = 0.0;
    for (const float term : terms) {
        const float magnitude = std::abs(term);
        const float next = std::nextafter(magnitude, std::numeric_limits<float>::infinity());
        value += static_cast<double>(term);
        error += (static_cast<double>(next) - static_cast<double>(magnitude)) / 2.0;
    }
    double scale = 1.0;
    while (scale < 1e6 && std::abs(std::round(value * scale) / scale - value) > error) {
        scale *= 10.0;
    }
    // Adding zero turns a negative zero into a plain one.
    return number_value(std::round(value * scale) / scale + 0.0);
}

json::Value bool_value(bool value) {
    return json::Value(value, {});
}

AgentDispatchResult make_result(
    bool ok,
    std::string message,
    std::string_view op,
    const OperationSpec* spec,
    json::Value scene_delta = json::Value(),
    std::string error_code = {}) {
    AgentDispatchResult result;
    result.ok = ok;
    result.message = std::move(message);
    result.scene_delta = std::move(scene_delta);
    result.op = std::string(op);
    if (spec != nullptr) {
        result.category = std::string(spec->category);
        result.mutating = spec->mutating;
        result.requires_review = spec->requires_review;
    }
    result.error_code = std::move(error_code);
    return result;
}

AgentDispatchResult make_error(
    std::string message,
    std::string_view op,
    const OperationSpec* spec,
    std::string error_code) {
    return make_result(false, std::move(message), op, spec, json::Value(), std::move(error_code));
}

AgentDispatchResult make_error_with_delta(
    std::string message,
    std::string_view op,
    const OperationSpec* spec,
    json::Value delta,
    std::string error_code) {
    return make_result(false, std::move(message), op, spec, std::move(delta), std::move(error_code));
}

AgentDispatchResult make_success(
    std::string message,
    std::string_view op,
    const OperationSpec* spec,
    json::Value delta) {
    return make_result(true, std::move(message), op, spec, std::move(delta));
}

std::optional<AgentDispatchResult> commit_or_error(
    EditorSession::EditTransaction& transaction,
    std::string_view op,
    const OperationSpec* spec,
    const CommitPolicy& policy) {
    const SessionResult commit_result = transaction.commit();
    if (!commit_result) {
        return make_error(
            std::string(policy.failure_prefix) + commit_result.error->format(),
            op,
            spec,
            std::string(policy.failure_error_code));
    }
    if (commit_result.changed) {
        return std::nullopt;
    }
    if (policy.no_change_result == NoChangeResult::Success) {
        return make_success(std::string(policy.no_change_message), op, spec);
    }
    return make_error(
        std::string(policy.no_change_message),
        op,
        spec,
        std::string(policy.no_change_error_code));
}

const json::Value* command_args(const json::Value& cmd) {
    const json::Value* args = json::find_member(cmd, "args");
    return args != nullptr && args->is_object() ? args : nullptr;
}

bool bool_arg(const json::Value* args, std::string_view name, bool default_value) {
    if (args == nullptr) {
        return default_value;
    }
    const json::Value* value = json::find_member(*args, name);
    return value != nullptr && value->is_boolean() ? value->as_boolean() : default_value;
}

std::optional<std::string_view> string_arg(const json::Value& args, std::string_view name) {
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || !value->is_string()) {
        return std::nullopt;
    }
    return std::string_view(value->as_string());
}

std::optional<std::string_view> string_arg_any(
    const json::Value& args,
    std::initializer_list<std::string_view> names) {
    for (std::string_view name : names) {
        if (const auto value = string_arg(args, name)) {
            return value;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> path_arg_any(
    const json::Value& args,
    std::initializer_list<std::string_view> names) {
    if (const auto value = string_arg_any(args, names)) {
        return std::filesystem::path(std::string(*value));
    }
    return std::nullopt;
}

std::optional<double> number_arg(const json::Value& args, std::string_view name) {
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || !value->is_number()) {
        return std::nullopt;
    }
    return value->as_number();
}

std::optional<int> integer_arg(const json::Value& args, std::string_view name) {
    const std::optional<double> value = number_arg(args, name);
    if (!value.has_value() || std::abs(*value - std::round(*value)) > 1e-6) {
        return std::nullopt;
    }
    return static_cast<int>(std::round(*value));
}

std::optional<marrow::runtime::Interpolation> interpolation_arg(
    const json::Value& args,
    std::string_view name,
    std::string* error_out) {
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || value->is_null()) {
        return marrow::runtime::Interpolation::linear();
    }
    marrow::runtime::InterpolationKind kind = marrow::runtime::InterpolationKind::Linear;
    std::array<double, 4> points{};
    if (!interpolation_request_arg(args, name, &kind, &points, error_out)) {
        return std::nullopt;
    }
    switch (kind) {
    case marrow::runtime::InterpolationKind::Linear:
        return marrow::runtime::Interpolation::linear();
    case marrow::runtime::InterpolationKind::Stepped:
        return marrow::runtime::Interpolation::stepped();
    case marrow::runtime::InterpolationKind::CubicBezier:
        break;
    }
    return marrow::runtime::Interpolation::cubic_bezier(
        points[0], points[1], points[2], points[3]);
}

bool timeline_lane_selectors_arg(
    const json::Value& args,
    std::vector<marrow::editor::TimelineLaneSelector>* lanes_out,
    std::string* error_out) {
    const json::Value* lanes_value = json::find_member(args, "lanes");
    if (lanes_value == nullptr || !lanes_value->is_array() ||
        lanes_value->as_array().empty()) {
        *error_out = "timeline.set_loop_sync requires a non-empty lanes(array).";
        return false;
    }
    if (lanes_value->as_array().size() > 4096U) {
        *error_out = "timeline.set_loop_sync accepts at most 4096 lanes.";
        return false;
    }
    lanes_out->clear();
    lanes_out->reserve(lanes_value->as_array().size());
    for (std::size_t index = 0U; index < lanes_value->as_array().size(); ++index) {
        const json::Value& lane_value = lanes_value->as_array()[index];
        if (!lane_value.is_object()) {
            *error_out = "timeline.set_loop_sync lane " + std::to_string(index) +
                " must be an object.";
            return false;
        }
        const auto kind = string_arg_any(lane_value, {"kind", "type"});
        const auto animation = string_arg(lane_value, "animation");
        if (!kind.has_value() || !animation.has_value()) {
            *error_out = "timeline.set_loop_sync lane " + std::to_string(index) +
                " requires kind and animation.";
            return false;
        }
        marrow::editor::TimelineLaneSelector lane;
        lane.animation_name = std::string(*animation);
        if (*kind == "transform") {
            const auto bone = string_arg(lane_value, "bone");
            const auto channel = string_arg(lane_value, "channel");
            if (!bone.has_value() || !channel.has_value()) {
                *error_out = "Transform loop-sync lanes require bone and channel.";
                return false;
            }
            lane.kind = marrow::editor::TimelineLaneKind::Transform;
            lane.bone_name = std::string(*bone);
            if (*channel == "rotate") {
                lane.transform_channel = TransformTimelineChannel::Rotate;
            } else if (*channel == "translate") {
                lane.transform_channel = TransformTimelineChannel::Translate;
            } else if (*channel == "scale") {
                lane.transform_channel = TransformTimelineChannel::Scale;
            } else if (*channel == "shear") {
                lane.transform_channel = TransformTimelineChannel::Shear;
            } else {
                *error_out =
                    "Transform loop-sync channel must be rotate, translate, scale, "
                    "or shear.";
                return false;
            }
        } else if (*kind == "slot_color") {
            const auto slot = string_arg(lane_value, "slot");
            if (!slot.has_value()) {
                *error_out = "Slot-colour loop-sync lanes require slot.";
                return false;
            }
            lane.kind = marrow::editor::TimelineLaneKind::SlotColor;
            lane.slot_name = std::string(*slot);
        } else if (*kind == "deform") {
            const auto slot = string_arg(lane_value, "slot");
            const auto attachment = string_arg(lane_value, "attachment");
            if (!slot.has_value() || !attachment.has_value()) {
                *error_out = "Deform loop-sync lanes require slot and attachment.";
                return false;
            }
            lane.kind = marrow::editor::TimelineLaneKind::Deform;
            lane.slot_name = std::string(*slot);
            lane.attachment_name = std::string(*attachment);
        } else if (*kind == "draw_order" || *kind == "event" ||
                   *kind == "slot_attachment" || *kind == "inherit") {
            // Rejected rather than ignored: those families are piecewise
            // constant and already wrap without a pop, and an event key at the
            // boundary would fire twice per loop.
            //
            // MAR-185 adds `inherit` HERE, the third of three sibling parsers
            // that needed it. The lane was rejected either way; what was wrong
            // was the MESSAGE -- it fell through to "Unknown timeline loop-sync
            // lane kind: inherit", a false statement about the vocabulary once
            // inherit is a real kind.
            *error_out = "timeline.set_loop_sync does not support " +
                std::string(*kind) +
                " lanes: they are piecewise constant and need no boundary key.";
            return false;
        } else {
            *error_out = "Unknown timeline loop-sync lane kind: " + std::string(*kind);
            return false;
        }
        lanes_out->push_back(std::move(lane));
    }
    return true;
}

bool curve_mode_request_arg(
    const json::Value& args,
    marrow::editor::TimelineCurveMode* mode_out,
    std::optional<marrow::editor::TimelineScalarComponent>* driver_out,
    std::string* error_out) {
    const json::Value* mode_value = json::find_member(args, "mode");
    if (mode_value == nullptr || !mode_value->is_string()) {
        *error_out = "mode is required and must be 'manual' or 'auto'.";
        return false;
    }
    const auto mode = marrow::editor::curve_mode_from_token(mode_value->as_string());
    if (!mode.has_value()) {
        *error_out = "mode is required and must be 'manual' or 'auto'.";
        return false;
    }
    *mode_out = *mode;
    *driver_out = std::nullopt;

    const json::Value* driver_value = json::find_member(args, "driver");
    if (driver_value == nullptr || driver_value->is_null()) return true;
    if (*mode != marrow::editor::TimelineCurveMode::Auto) {
        *error_out = "driver requires mode 'auto'.";
        return false;
    }
    if (!driver_value->is_string()) {
        *error_out = "driver must be one of angle, x, y, r, g, b, a.";
        return false;
    }
    const auto driver =
        marrow::editor::curve_driver_from_token(driver_value->as_string());
    if (!driver.has_value()) {
        *error_out = "driver must be one of angle, x, y, r, g, b, a.";
        return false;
    }
    *driver_out = *driver;
    return true;
}

bool interpolation_request_arg(
    const json::Value& args,
    std::string_view name,
    marrow::runtime::InterpolationKind* kind_out,
    std::array<double, 4>* control_points_out,
    std::string* error_out) {
    const std::string missing = std::string(name) +
        " must be linear, stepped, ease, ease_in, ease_out, "
        "ease_in_out, or a 4-number bezier array.";
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || value->is_null()) {
        *error_out = missing;
        return false;
    }
    if (value->is_string()) {
        if (value->as_string() == "linear") {
            *kind_out = marrow::runtime::InterpolationKind::Linear;
            *control_points_out = {0.0, 0.0, 1.0, 1.0};
            return true;
        }
        if (value->as_string() == "stepped") {
            *kind_out = marrow::runtime::InterpolationKind::Stepped;
            *control_points_out = {0.0, 0.0, 1.0, 1.0};
            return true;
        }
        // MAR-170: the four remaining fixed presets, resolved through the one
        // table that owns the numbers. snake_case only — no hyphenated aliases.
        // Linear and Stepped keep their own branches above so their historical
        // {0, 0, 1, 1} control-point echo is byte-identical to MAR-169's.
        if (const auto preset =
                marrow::editor::curve_preset_from_token(value->as_string())) {
            const auto& definition = marrow::editor::curve_preset_definition(*preset);
            *kind_out = definition.kind;
            *control_points_out = definition.control_points;
            return true;
        }
        *error_out = missing;
        return false;
    }
    if (!value->is_array() || value->as_array().size() != 4U) {
        *error_out = missing;
        return false;
    }
    std::array<double, 4> coordinates{};
    for (std::size_t index = 0U; index < 4U; ++index) {
        const json::Value& coordinate = value->as_array()[index];
        if (!coordinate.is_number()) {
            *error_out = "bezier interpolation values must be numbers.";
            return false;
        }
        coordinates[index] = coordinate.as_number();
    }
    *kind_out = marrow::runtime::InterpolationKind::CubicBezier;
    *control_points_out = coordinates;
    return true;
}

bool parse_number_array(
    const json::Value& args,
    std::string_view name,
    std::size_t max_count,
    std::vector<double>* values_out,
    std::string* error_out) {
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || !value->is_array()) {
        *error_out = std::string(name) + " must be an array of numbers.";
        return false;
    }
    if (value->as_array().size() > max_count) {
        *error_out = std::string(name) + " exceeds the maximum allowed length.";
        return false;
    }
    std::vector<double> values;
    values.reserve(value->as_array().size());
    for (const json::Value& entry : value->as_array()) {
        if (!entry.is_number()) {
            *error_out = std::string(name) + " must be an array of numbers.";
            return false;
        }
        values.push_back(entry.as_number());
    }
    *values_out = std::move(values);
    return true;
}

std::optional<marrow::runtime::SlotColor> color_arg(
    const json::Value& args,
    std::string_view name,
    std::string* error_out) {
    const json::Value* value = json::find_member(args, name);
    if (value == nullptr || !value->is_object()) {
        *error_out = std::string(name) + " must be a color object.";
        return std::nullopt;
    }
    const auto r = number_arg(*value, "r");
    const auto g = number_arg(*value, "g");
    const auto b = number_arg(*value, "b");
    const auto a = number_arg(*value, "a");
    if (!r.has_value() || !g.has_value() || !b.has_value() || !a.has_value()) {
        *error_out = "color requires r, g, b, and a numbers.";
        return std::nullopt;
    }
    return marrow::runtime::SlotColor{*r, *g, *b, *a};
}

bool ensure_project_loaded(const EditorSession& session) {
    return session.has_project() && session.project() != nullptr &&
        session.runtime_data() != nullptr;
}

std::vector<std::string> names_from_indices(
    const std::vector<marrow::runtime::BoneData>& bones,
    const std::vector<std::size_t>& indices) {
    std::vector<std::string> names;
    names.reserve(indices.size());
    for (const std::size_t index : indices) {
        if (index < bones.size()) {
            names.push_back(bones[index].name);
        }
    }
    return names;
}

json::Value string_array_value(const std::vector<std::string>& values) {
    json::Value::Array array;
    array.reserve(values.size());
    for (const std::string& value : values) {
        array.push_back(string_value(value));
    }
    return array_value(std::move(array));
}

std::string attachment_kind_name(marrow::runtime::AttachmentKind kind) {
    switch (kind) {
    case marrow::runtime::AttachmentKind::Region:
        return "region";
    case marrow::runtime::AttachmentKind::Mesh:
        return "mesh";
    case marrow::runtime::AttachmentKind::LinkedMesh:
        return "linked_mesh";
    case marrow::runtime::AttachmentKind::Point:
        return "point";
    case marrow::runtime::AttachmentKind::BoundingBox:
        return "bounding_box";
    case marrow::runtime::AttachmentKind::Clipping:
        return "clipping";
    case marrow::runtime::AttachmentKind::Path:
        return "path";
    }
    return "unknown";
}

std::filesystem::path absolute_normalized(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path absolute_path = std::filesystem::absolute(path, ec);
    if (ec) {
        absolute_path = path;
    }
    return absolute_path.lexically_normal();
}

bool path_is_within(
    const std::filesystem::path& candidate,
    const std::filesystem::path& root) {
    const std::filesystem::path normalized_candidate = absolute_normalized(candidate);
    const std::filesystem::path normalized_root = absolute_normalized(root);
    auto root_it = normalized_root.begin();
    auto candidate_it = normalized_candidate.begin();
    for (; root_it != normalized_root.end(); ++root_it, ++candidate_it) {
        if (candidate_it == normalized_candidate.end() || *root_it != *candidate_it) {
            return false;
        }
    }
    return true;
}

bool agent_path_allowed(
    const EditorSession& session,
    const std::filesystem::path& target_path) {
    if (!session.has_project() || session.project() == nullptr) {
        return false;
    }

    const std::filesystem::path project_dir =
        session.project()->source_path.empty()
            ? std::filesystem::current_path()
            : session.project()->source_path.parent_path();
    const std::filesystem::path export_dir =
        session.project()->resolved_export_skeleton_path().parent_path();

    return path_is_within(target_path, project_dir) ||
        path_is_within(target_path, export_dir) ||
        path_is_within(target_path, "/tmp") ||
        path_is_within(target_path, "/private/tmp");
}

json::Value review_to_json(const AgentReviewRequest& request) {
    json::Value::Object review;
    review.emplace("required", bool_value(true));
    review.emplace("id", number_value(static_cast<double>(request.id)));
    review.emplace(
        "kind",
        string_value(
            request.kind == AgentReviewKind::SaveProject
                ? "save"
                : request.kind == AgentReviewKind::ExportRuntime ? "export_runtime"
                                                                  : "import_or_pack"));
    review.emplace("op", string_value(request.op));
    review.emplace("label", string_value(request.label));
    review.emplace("target_path", string_value(request.target_path.string()));
    json::Value::Array targets;
    if (!request.target_paths.empty()) {
        targets.reserve(request.target_paths.size());
        for (const auto& target : request.target_paths) {
            targets.push_back(string_value(target.string()));
        }
    } else if (!request.target_path.empty()) {
        targets.push_back(string_value(request.target_path.string()));
    }
    review.emplace("targets", array_value(std::move(targets)));
    review.emplace("args_summary", string_value(request.args_summary));
    review.emplace("binary", bool_value(request.binary_output));
    review.emplace("allowed", bool_value(request.allowed));
    review.emplace("message", string_value(request.message));
    review.emplace("input_path", string_value(request.input_path.string()));
    review.emplace("plan_digest", string_value(request.plan_digest));
    return object_value(std::move(review));
}

AgentDispatchResult enqueue_review(
    AgentCommandContext& context,
    std::string_view op,
    const OperationSpec* spec,
    AgentReviewKind kind,
    std::string label,
    std::filesystem::path target_path,
    bool binary_output,
    std::vector<std::filesystem::path> target_paths,
    std::string args_summary,
    std::filesystem::path input_path,
    std::string plan_digest) {
    AgentReviewRequest request;
    request.input_path = std::move(input_path);
    request.plan_digest = std::move(plan_digest);
    request.id = context.control.next_review_id++;
    request.kind = kind;
    request.op = std::string(op);
    request.label = std::move(label);
    if (target_paths.empty() && !target_path.empty()) {
        target_paths.push_back(target_path);
    }
    request.target_paths.reserve(target_paths.size());
    for (const auto& path : target_paths) {
        request.target_paths.push_back(absolute_normalized(path));
    }
    request.target_path = request.target_paths.empty()
        ? absolute_normalized(target_path)
        : request.target_paths.front();
    request.binary_output = binary_output;
    request.args_summary = std::move(args_summary);
    request.allowed = !request.target_paths.empty();
    for (const auto& path : request.target_paths) {
        request.allowed = request.allowed && agent_path_allowed(context.session, path);
    }
    request.message = request.allowed
        ? "Waiting for editor approval."
        : "Rejected by path whitelist.";

    context.control.review_queue.push_back(request);

    AgentDispatchResult result = make_success(
        request.allowed ? "Agent request queued for review." : "Agent request requires review but target path is not allowed.",
        op,
        spec);
    result.requires_review = true;
    result.review = review_to_json(request);
    return result;
}

void append_activity(AgentControlState& control, AgentDispatchResult* result) {
    if (result == nullptr) {
        return;
    }
    AgentActivityEntry entry;
    entry.op = result->op;
    entry.category = result->category;
    entry.ok = result->ok;
    entry.mutating = result->mutating;
    entry.requires_review = result->requires_review;
    entry.message = result->message;
    result->activity_id =
        AgentCommandDispatcher::record_activity(control, std::move(entry));
}

json::Value operation_specs_value(AgentWritePolicy write_policy) {
    json::Value::Array operations;
    operations.reserve(std::size(kOperationSpecs));
    for (const OperationSpec& spec : kOperationSpecs) {
        json::Value::Object object;
        object.emplace("name", string_value(std::string(spec.name)));
        object.emplace("category", string_value(std::string(spec.category)));
        object.emplace("mutating", bool_value(spec.mutating));
        const bool written_directly = write_policy == AgentWritePolicy::DirectInProject &&
            (spec.name == "save" || spec.name == "export_runtime");
        object.emplace("requires_review", bool_value(spec.requires_review && !written_directly));
        object.emplace("dry_run_supported", bool_value(spec.dry_run_supported));
        operations.push_back(object_value(std::move(object)));
    }
    return array_value(std::move(operations));
}

json::Value slots_value(const marrow::runtime::SkeletonData& skeleton) {
    json::Value::Array slots;
    const auto& bones = skeleton.bones();
    const auto& source_slots = skeleton.slots();
    slots.reserve(source_slots.size());
    for (std::size_t index = 0; index < source_slots.size(); ++index) {
        const auto& slot = source_slots[index];
        json::Value::Object object;
        object.emplace("index", number_value(index));
        object.emplace("name", string_value(slot.name));
        object.emplace(
            "bone",
            string_value(slot.bone_index < bones.size() ? bones[slot.bone_index].name : ""));
        object.emplace("setup_attachment", string_value(slot.setup_attachment));
        slots.push_back(object_value(std::move(object)));
    }
    return array_value(std::move(slots));
}

json::Value skins_value(const marrow::runtime::SkeletonData& skeleton) {
    json::Value::Array skins;
    for (const auto& skin : skeleton.skins()) {
        json::Value::Object object;
        object.emplace("name", string_value(skin.name));
        object.emplace("attachment_count", number_value(skin.slot_attachments.size()));
        object.emplace("bone_count", number_value(skin.bone_indices.size()));
        object.emplace("ik_constraint_count", number_value(skin.ik_constraint_indices.size()));
        object.emplace("path_constraint_count", number_value(skin.path_constraint_indices.size()));
        object.emplace(
            "transform_constraint_count",
            number_value(skin.transform_constraint_indices.size()));
        object.emplace(
            "physics_constraint_count",
            number_value(skin.physics_constraint_indices.size()));
        skins.push_back(object_value(std::move(object)));
    }
    return array_value(std::move(skins));
}

json::Value attachment_object(
    const marrow::runtime::SkeletonData& skeleton,
    const marrow::runtime::SkinData& skin,
    const marrow::runtime::SkinSlotData& slot_attachment) {
    json::Value::Object object;
    const auto& attachment = slot_attachment.attachment;
    object.emplace("skin", string_value(skin.name));
    object.emplace(
        "slot",
        string_value(
            slot_attachment.slot_index < skeleton.slots().size()
                ? skeleton.slots()[slot_attachment.slot_index].name
                : ""));
    object.emplace("name", string_value(attachment.name));
    object.emplace("kind", string_value(attachment_kind_name(attachment.kind)));
    if (attachment.mesh_geometry != nullptr) {
        object.emplace(
            "vertex_count",
            number_value(attachment.mesh_geometry->vertices.size() / 2U));
        object.emplace(
            "triangle_count",
            number_value(attachment.mesh_geometry->triangles.size() / 3U));
    }
    if (attachment.linked_mesh.has_value()) {
        object.emplace("parent_attachment", string_value(attachment.linked_mesh->parent_attachment));
    }
    return object_value(std::move(object));
}

json::Value attachments_value(
    const marrow::runtime::SkeletonData& skeleton,
    const json::Value* args) {
    const std::optional<std::string_view> skin_filter =
        args != nullptr ? string_arg(*args, "skin") : std::nullopt;
    const std::optional<std::string_view> slot_filter =
        args != nullptr ? string_arg(*args, "slot") : std::nullopt;

    json::Value::Array attachments;
    for (const auto& skin : skeleton.skins()) {
        if (skin_filter.has_value() && skin.name != *skin_filter) {
            continue;
        }
        for (const auto& slot_attachment : skin.slot_attachments) {
            const std::string slot_name =
                slot_attachment.slot_index < skeleton.slots().size()
                    ? skeleton.slots()[slot_attachment.slot_index].name
                    : "";
            if (slot_filter.has_value() && slot_name != *slot_filter) {
                continue;
            }
            attachments.push_back(attachment_object(skeleton, skin, slot_attachment));
        }
    }
    return array_value(std::move(attachments));
}

json::Value constraints_value(const marrow::runtime::SkeletonData& skeleton) {
    json::Value::Array constraints;
    const auto& bones = skeleton.bones();
    for (const auto& constraint : skeleton.ik_constraints()) {
        json::Value::Object object;
        object.emplace("type", string_value("ik"));
        object.emplace("name", string_value(constraint.name));
        object.emplace("bones", string_array_value(names_from_indices(bones, constraint.bone_indices)));
        if (constraint.target_bone_index < bones.size()) {
            object.emplace("target", string_value(bones[constraint.target_bone_index].name));
        }
        constraints.push_back(object_value(std::move(object)));
    }
    for (const auto& constraint : skeleton.path_constraints()) {
        json::Value::Object object;
        object.emplace("type", string_value("path"));
        object.emplace("name", string_value(constraint.name));
        object.emplace("bones", string_array_value(names_from_indices(bones, constraint.bone_indices)));
        if (constraint.slot_index < skeleton.slots().size()) {
            object.emplace("slot", string_value(skeleton.slots()[constraint.slot_index].name));
        }
        constraints.push_back(object_value(std::move(object)));
    }
    for (const auto& constraint : skeleton.transform_constraints()) {
        json::Value::Object object;
        object.emplace("type", string_value("transform"));
        object.emplace("name", string_value(constraint.name));
        object.emplace(
            "bones",
            string_array_value(names_from_indices(bones, constraint.target_bone_indices)));
        if (constraint.source_bone_index < bones.size()) {
            object.emplace("source", string_value(bones[constraint.source_bone_index].name));
        }
        constraints.push_back(object_value(std::move(object)));
    }
    for (const auto& constraint : skeleton.physics_constraints()) {
        json::Value::Object object;
        object.emplace("type", string_value("physics"));
        object.emplace("name", string_value(constraint.name));
        object.emplace("bones", string_array_value(names_from_indices(bones, constraint.bone_indices)));
        constraints.push_back(object_value(std::move(object)));
    }
    return array_value(std::move(constraints));
}

bool parse_complete_slot_order(
    const marrow::runtime::SkeletonData& skeleton,
    const json::Value& args,
    std::vector<std::string>* slots_out,
    std::string* error_out) {
    const json::Value* slots_value_arg = json::find_member(args, "slots");
    if (slots_value_arg == nullptr || !slots_value_arg->is_array()) {
        *error_out = "set_draw_order_keyframe requires slots array.";
        return false;
    }

    std::vector<std::string> slot_names;
    slot_names.reserve(slots_value_arg->as_array().size());
    std::set<std::string> seen;
    for (const json::Value& value : slots_value_arg->as_array()) {
        if (!value.is_string()) {
            *error_out = "draw-order slots must be strings.";
            return false;
        }
        const std::string& slot_name = value.as_string();
        if (!seen.insert(slot_name).second) {
            *error_out = "draw-order slots must not contain duplicates.";
            return false;
        }
        if (!skeleton.find_slot_index(slot_name).has_value()) {
            *error_out = "draw-order slot not found: " + slot_name;
            return false;
        }
        slot_names.push_back(slot_name);
    }

    if (slot_names.size() != skeleton.slots().size()) {
        *error_out = "draw-order slots must include every skeleton slot exactly once.";
        return false;
    }

    for (const auto& slot : skeleton.slots()) {
        if (seen.find(slot.name) == seen.end()) {
            *error_out = "draw-order slots missing skeleton slot: " + slot.name;
            return false;
        }
    }

    *slots_out = std::move(slot_names);
    return true;
}

const marrow::runtime::AttachmentData* find_mesh_attachment(
    const marrow::runtime::SkeletonData& skeleton,
    std::string_view skin_name,
    std::string_view slot_name,
    std::string_view attachment_name,
    std::optional<std::size_t>* slot_index_out) {
    const auto slot_index = skeleton.find_slot_index(slot_name);
    const auto* skin = skeleton.find_skin(skin_name);
    if (!slot_index.has_value() || skin == nullptr) {
        return nullptr;
    }
    if (slot_index_out != nullptr) {
        *slot_index_out = *slot_index;
    }
    const auto* attachment = skin->find_attachment(*slot_index, attachment_name);
    if (attachment == nullptr || attachment->mesh_geometry == nullptr) {
        return nullptr;
    }
    return attachment;
}

json::Value timeline_description_value(
    const marrow::runtime::SkeletonData& skeleton,
    const marrow::editor::ProjectData& project,
    std::string_view animation_name) {
    const auto* animation = skeleton.find_animation(animation_name);
    json::Value::Object object;
    object.emplace("animation", string_value(std::string(animation_name)));
    if (animation == nullptr) {
        object.emplace("exists", bool_value(false));
        return object_value(std::move(object));
    }

    object.emplace("exists", bool_value(true));
    object.emplace("duration", number_value(animation->duration()));
    object.emplace("inferred_duration", number_value(animation->inferred_duration()));
    object.emplace(
        "has_explicit_duration",
        bool_value(animation->explicit_duration.has_value()));
    if (animation->explicit_duration.has_value()) {
        object.emplace(
            "explicit_duration",
            number_value(*animation->explicit_duration));
    }
    object.emplace("bone_rotate_timelines", number_value(animation->bone_rotate_timelines.size()));
    object.emplace("bone_translate_timelines", number_value(animation->bone_translate_timelines.size()));
    object.emplace("bone_scale_timelines", number_value(animation->bone_scale_timelines.size()));
    object.emplace("bone_shear_timelines", number_value(animation->bone_shear_timelines.size()));
    object.emplace("slot_attachment_timelines", number_value(animation->slot_attachment_timelines.size()));
    object.emplace("slot_color_timelines", number_value(animation->slot_color_timelines.size()));
    object.emplace("mesh_deform_timelines", number_value(animation->mesh_deform_timelines.size()));
    // MAR-185, purely additive: every shipped member keeps its name, type and
    // position. Read from the MATERIALIZED animation, so it is subject to the
    // runtime's constant-timeline pruning.
    object.emplace(
        "bone_inherit_timelines",
        number_value(animation->bone_inherit_timelines.size()));
    object.emplace(
        "slot_dark_color_timelines",
        number_value(animation->slot_dark_color_timelines.size()));
    object.emplace(
        "ik_constraint_timelines",
        number_value(animation->ik_constraint_timelines.size()));
    object.emplace(
        "transform_constraint_timelines",
        number_value(animation->transform_constraint_timelines.size()));
    const auto* runtime_draw_order = animation->find_draw_order_timeline();
    const auto* project_draw_order = project.find_draw_order_timeline_edit(animation_name);
    object.emplace(
        "draw_order_keyframes",
        number_value(
            project_draw_order != nullptr
                ? project_draw_order->keyframes.size()
                : (runtime_draw_order != nullptr ? runtime_draw_order->keyframes.size() : 0U)));
    object.emplace("event_timeline", bool_value(animation->find_event_timeline() != nullptr));
    return object_value(std::move(object));
}

AgentDispatchResult run_command(AgentCommandContext& context, const json::Value& cmd) {
    AgentDispatchResult result;
    const json::Value* op_value =
        cmd.is_object() ? json::find_member(cmd, "op") : nullptr;
    const OperationSpec* spec = nullptr;

    if (!cmd.is_object()) {
        result = make_error("Command must be an object.");
    } else if (op_value == nullptr || !op_value->is_string()) {
        result = make_error("Command must have a string 'op' field.");
    } else {
        const std::string_view op = op_value->as_string();
        spec = find_operation(op);
        if (spec == nullptr) {
            result = make_error(
                "Unknown operation: " + std::string(op),
                op,
                nullptr,
                "unknown_operation");
        } else if (context.control.paused && !op_allowed_while_paused(*spec)) {
            result = make_error(
                "Agent is paused; mutating operation blocked.",
                op,
                spec,
                "blocked");
        } else if (!spec->dry_run_supported &&
                   bool_arg(command_args(cmd), "dry_run", false)) {
            result = make_error(
                std::string(op) + " does not support dry_run.",
                op,
                spec,
                "dry_run_unsupported");
        } else {
            if (spec->requires_project) {
                context.control.current_operation = std::string(op);
            }
            if (spec->requires_project && !ensure_project_loaded(context.session)) {
                result = make_error(
                    "No project loaded.",
                    op,
                    spec,
                    "project_not_loaded");
            } else if (spec->handler == nullptr) {
                result = make_error(
                    "Operation has no registered handler: " + std::string(op),
                    op,
                    spec,
                    "unknown_operation");
            } else {
                result = spec->handler(context, cmd, *spec);
            }
        }
    }
    return result;
}

} // namespace agent_detail

using namespace agent_detail;

AgentDispatchResult AgentCommandDispatcher::dispatch(
    AgentCommandContext& context,
    const json::Value& cmd) {
    AgentDispatchResult result = run_command(context, cmd);
    append_activity(context.control, &result);
    return result;
}

std::uint64_t AgentCommandDispatcher::record_activity(
    AgentControlState& control,
    AgentActivityEntry entry) {
    const std::uint64_t id = control.next_activity_id++;
    entry.id = id;
    control.current_operation.clear();
    control.last_result = entry.message;
    control.activity_log.push_back(std::move(entry));

    if (control.activity_log.size() > kMaxAgentActivityEntries) {
        const std::size_t overflow =
            control.activity_log.size() - kMaxAgentActivityEntries;
        control.activity_log.erase(
            control.activity_log.begin(),
            control.activity_log.begin() + static_cast<std::ptrdiff_t>(overflow));
    }
    return id;
}

json::Value AgentCommandDispatcher::result_to_json(AgentDispatchResult result) {
    json::Value::Object result_obj;
    result_obj.emplace("ok", json::Value(result.ok, {}));
    result_obj.emplace("message", json::Value(std::move(result.message), {}));
    result_obj.emplace("scene_delta", std::move(result.scene_delta));
    if (!result.op.empty()) {
        result_obj.emplace("op", json::Value(std::move(result.op), {}));
    }
    if (!result.category.empty()) {
        result_obj.emplace("category", json::Value(std::move(result.category), {}));
    }
    result_obj.emplace("mutating", json::Value(result.mutating, {}));
    if (!result.error_code.empty()) {
        json::Value::Object error;
        error.emplace("code", json::Value(std::move(result.error_code), {}));
        result_obj.emplace("error", json::Value(std::move(error), {}));
    }
    if (result.requires_review || !result.review.is_null()) {
        result_obj.emplace("review", std::move(result.review));
    }
    if (result.activity_id != 0U) {
        result_obj.emplace("activity_id", json::Value(static_cast<double>(result.activity_id), {}));
    }
    return json::Value(std::move(result_obj), {});
}

const AgentOperationDescriptor* agent_operation_descriptors() noexcept {
    static const std::vector<AgentOperationDescriptor> descriptors = [] {
        std::vector<AgentOperationDescriptor> result;
        result.reserve(std::size(kOperationSpecs));
        for (const OperationSpec& spec : kOperationSpecs) {
            result.push_back({
                spec.name,
                spec.category,
                spec.mutating,
                spec.requires_review,
                spec.dry_run_supported,
                spec.handler != nullptr});
        }
        return result;
    }();
    return descriptors.data();
}

std::size_t agent_operation_descriptor_count() noexcept {
    return std::size(kOperationSpecs);
}

bool validate_agent_operation_registry(std::string* error_out) {
    std::set<std::string_view> names;
    for (const OperationSpec& spec : kOperationSpecs) {
        if (spec.name.empty()) {
            if (error_out != nullptr) {
                *error_out = "Agent operation registry contains an empty name.";
            }
            return false;
        }
        if (spec.handler == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Agent operation has no handler: " + std::string(spec.name);
            }
            return false;
        }
        if (!names.insert(spec.name).second) {
            if (error_out != nullptr) {
                *error_out = "Duplicate agent operation: " + std::string(spec.name);
            }
            return false;
        }
        const AgentOperationDoc* doc = find_agent_operation_doc(spec.name);
        if (doc == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Agent operation has no schema: " + std::string(spec.name);
            }
            return false;
        }
        if (!agent_operation_args_schema(*doc).is_object()) {
            if (error_out != nullptr) {
                *error_out = "The schema of " + std::string(spec.name) +
                    " is not a JSON object, or names a shared schema that does not exist.";
            }
            return false;
        }
    }
    for (std::size_t index = 0U; index < operation_doc_count(); ++index) {
        const std::string_view name = operation_docs()[index].name;
        if (find_operation(name) == nullptr) {
            if (error_out != nullptr) {
                *error_out = "Schema names an unknown agent operation: " + std::string(name);
            }
            return false;
        }
    }
    if (error_out != nullptr) {
        error_out->clear();
    }
    return true;
}

AgentDispatchResult apply_agent_review(
    EditorSession& session,
    AgentControlState& control,
    std::uint64_t review_id) {
    const auto request = std::find_if(
        control.review_queue.begin(),
        control.review_queue.end(),
        [review_id](const AgentReviewRequest& entry) { return entry.id == review_id; });
    if (request == control.review_queue.end()) {
        return agent_detail::make_error(
            "No queued agent review with id " + std::to_string(review_id) + ".",
            "agent.review.apply",
            nullptr,
            "unknown_review");
    }
    if (request->kind != AgentReviewKind::ImportOrPack ||
        request->op != "import.psd_layers") {
        return agent_detail::make_error(
            "Agent review #" + std::to_string(review_id) +
                " is not an executable PSD reimport.",
            "agent.review.apply",
            nullptr,
            "unsupported_review");
    }
    // The whitelist verdict recorded at ENQUEUE time. Re-deriving it here would
    // ask a different question -- "is it allowed now" -- and would silently
    // approve a request that was rejected when it was made.
    if (!request->allowed) {
        return agent_detail::make_error(
            "Agent review #" + std::to_string(review_id) +
                " was rejected by the path whitelist.",
            "agent.review.apply",
            nullptr,
            "forbidden_path");
    }
    if (!session.has_project() || session.project() == nullptr) {
        return agent_detail::make_error(
            "No editor project is open.", "agent.review.apply", nullptr, "no_project");
    }

    const std::filesystem::path staging_root =
        std::filesystem::temp_directory_path() / "marrow_agent_psd_apply";
    PsdReimportPlan plan;
    const std::string planning_error = agent_detail::plan_project_reimport(
        session, request->input_path, staging_root, &plan);
    if (!planning_error.empty()) {
        return agent_detail::make_error(
            planning_error, "agent.review.apply", nullptr, "psd_plan_failed");
    }
    const std::string digest = agent_detail::psd_plan_digest(plan);
    if (digest != request->plan_digest) {
        std::error_code cleanup;
        std::filesystem::remove_all(plan.staging_root, cleanup);
        return agent_detail::make_error(
            "The PSD changed since review #" + std::to_string(review_id) +
                " was queued; re-run the dry run and approve the new plan.",
            "agent.review.apply",
            nullptr,
            "psd_changed_since_review");
    }

    PsdReimportCommitOptions options;
    options.project_path = session.project()->source_path;
    const PsdReimportCommitResult committed = commit_psd_reimport(session, plan, options);
    std::error_code cleanup;
    std::filesystem::remove_all(plan.staging_root, cleanup);
    if (!committed) {
        // The request stays queued: nothing was decided, the bundle is as it was,
        // and removing the request would lose the only record of what was asked.
        return agent_detail::make_error(
            "The PSD reimport was not committed: " + committed.error,
            "agent.review.apply",
            nullptr,
            "commit_failed");
    }

    control.review_queue.erase(request);
    AgentDispatchResult result = agent_detail::make_success(
        "Committed PSD reimport for review #" + std::to_string(review_id) + ".",
        "agent.review.apply",
        nullptr,
        agent_detail::psd_plan_value(plan, digest));
    result.mutating = true;
    return result;
}

} // namespace marrow::editor
