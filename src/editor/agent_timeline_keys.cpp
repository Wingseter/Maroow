#include "agent_dispatch_internal.hpp"

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace marrow::editor::agent_detail {

namespace {

constexpr double kSameTimeEpsilon = 1e-6;
constexpr std::size_t kMaxListedKeyChanges = 64;

json::Value color_value(const runtime::SlotColor& color) {
    json::Value::Object object;
    object.emplace("r", runtime_number_value({color.r}));
    object.emplace("g", runtime_number_value({color.g}));
    object.emplace("b", runtime_number_value({color.b}));
    object.emplace("a", runtime_number_value({color.a}));
    return object_value(std::move(object));
}

/// @brief Appends one lane; `describe(key, index, &object)` adds what follows `time`.
template <typename Keyframe, typename TimelineEdit, typename Describe>
void append_lane(
    json::Value::Object lane,
    const std::vector<Keyframe>& keyframes,
    const TimelineEdit* edit,
    const Describe& describe,
    json::Value::Array* lanes) {
    if (keyframes.empty()) {
        return;
    }
    json::Value::Array keys;
    keys.reserve(keyframes.size());
    for (std::size_t index = 0U; index < keyframes.size(); ++index) {
        // Selectors are matched against the project's double. Past 16 seconds the
        // runtime float can be further from it than the selector tolerance.
        double time = static_cast<double>(keyframes[index].time);
        if (edit != nullptr && index < edit->keyframes.size() &&
            static_cast<float>(edit->keyframes[index].time) == keyframes[index].time) {
            time = edit->keyframes[index].time;
        }
        json::Value::Object key;
        key.emplace("time", timeline_time_value(time));
        describe(keyframes[index], index, &key);
        keys.push_back(object_value(std::move(key)));
    }
    if constexpr (std::is_same_v<TimelineEdit, TransformTimelineEdit> ||
                  std::is_same_v<TimelineEdit, SlotColorTimelineEdit> ||
                  std::is_same_v<TimelineEdit, MeshDeformTimelineEdit>) {
        if (edit != nullptr && edit->loop_sync) {
            lane.emplace("loop_sync", bool_value(true));
        }
    }
    lane.emplace("keys", array_value(std::move(keys)));
    lanes->push_back(object_value(std::move(lane)));
}

struct KeyChange {
    const json::Value* before{nullptr};
    const json::Value* after{nullptr};
};

struct LaneChanges {
    json::Value::Object identity;
    /// By time, event name and, for a repeated event, position among its equals.
    std::map<std::tuple<double, std::string, std::size_t>, KeyChange> keys;
};

/// @brief A copy of `value` without `names`; null stays null.
json::Value without(const json::Value* value, std::initializer_list<std::string_view> names) {
    if (value == nullptr) {
        return json::Value();
    }
    json::Value::Object object = value->as_object();
    for (const std::string_view name : names) {
        if (const auto member = object.find(name); member != object.end()) {
            object.erase(member);
        }
    }
    return object_value(std::move(object));
}

/// @brief Files the keys of one listing under their lanes, in listing order.
void collect_keys(
    const json::Value::Array& listing,
    const json::Value* KeyChange::*side,
    std::vector<LaneChanges>* lanes,
    std::map<std::string, std::size_t>* lane_indices) {
    for (const json::Value& animation : listing) {
        for (const json::Value& lane : json::find_member(animation, "lanes")->as_array()) {
            json::Value::Object identity = lane.as_object();
            identity.erase("keys");
            identity.erase("loop_sync");
            identity.emplace("animation", *json::find_member(animation, "animation"));
            const auto [position, added] = lane_indices->emplace(
                json::serialize_compact(object_value(identity)), lanes->size());
            if (added) {
                lanes->push_back({std::move(identity), {}});
            }
            auto& keys = (*lanes)[position->second].keys;
            for (const json::Value& key : json::find_member(lane, "keys")->as_array()) {
                const json::Value* event = json::find_member(key, "event");
                std::tuple<double, std::string, std::size_t> identity_in_lane{
                    json::find_member(key, "time")->as_number(),
                    event != nullptr ? event->as_string() : std::string(),
                    0U};
                while (keys[identity_in_lane].*side != nullptr) {
                    ++std::get<2>(identity_in_lane);
                }
                keys[identity_in_lane].*side = &key;
            }
        }
    }
}

/// @brief Whether a key changed. An ordinal follows from the other keys, so it is no change.
bool key_changed(const KeyChange& key) {
    return json::serialize_compact(without(key.before, {"ordinal"})) !=
        json::serialize_compact(without(key.after, {"ordinal"}));
}

} // namespace

std::string transform_channel_name(TransformTimelineChannel channel) {
    switch (channel) {
    case TransformTimelineChannel::Rotate: return "rotate";
    case TransformTimelineChannel::Translate: return "translate";
    case TransformTimelineChannel::Scale: return "scale";
    case TransformTimelineChannel::Shear: return "shear";
    }
    return "rotate";
}

std::string timeline_key_kind_name(TimelineKeyKind kind) {
    switch (kind) {
    case TimelineKeyKind::Transform: return "transform";
    case TimelineKeyKind::Deform: return "deform";
    case TimelineKeyKind::DrawOrder: return "draw_order";
    case TimelineKeyKind::Event: return "event";
    case TimelineKeyKind::SlotColor: return "slot_color";
    case TimelineKeyKind::SlotAttachment: return "slot_attachment";
    case TimelineKeyKind::Inherit: return "inherit";
    }
    return "transform";
}

json::Value timeline_key_selector_value(const TimelineKeySelector& selector) {
    json::Value::Object key{
        {"kind", string_value(timeline_key_kind_name(selector.kind))},
        {"animation", string_value(selector.animation_name)},
        {"time", timeline_time_value(selector.time)}};
    switch (selector.kind) {
    case TimelineKeyKind::Transform:
        key.emplace("bone", string_value(selector.bone_name));
        key.emplace("channel", string_value(transform_channel_name(selector.transform_channel)));
        break;
    case TimelineKeyKind::Inherit:
        key.emplace("bone", string_value(selector.bone_name));
        break;
    case TimelineKeyKind::Deform:
        key.emplace("slot", string_value(selector.slot_name));
        key.emplace("attachment", string_value(selector.attachment_name));
        break;
    case TimelineKeyKind::SlotColor:
    case TimelineKeyKind::SlotAttachment:
        key.emplace("slot", string_value(selector.slot_name));
        break;
    case TimelineKeyKind::Event:
        key.emplace("ordinal", number_value(selector.same_time_ordinal));
        break;
    case TimelineKeyKind::DrawOrder:
        break;
    }
    return object_value(std::move(key));
}

json::Value timeline_interpolation_value(const runtime::Interpolation& interpolation) {
    switch (interpolation.kind()) {
    case runtime::InterpolationKind::Linear:
        return string_value("linear");
    case runtime::InterpolationKind::Stepped:
        return string_value("stepped");
    case runtime::InterpolationKind::CubicBezier: {
        const runtime::CubicBezierControlPoints& points = interpolation.cubic_bezier();
        return array_value({
            runtime_number_value({points.cx1}),
            runtime_number_value({points.cy1}),
            runtime_number_value({points.cx2}),
            runtime_number_value({points.cy2})});
    }
    }
    return string_value("linear");
}

json::Value timeline_time_value(double time) {
    return number_value(std::round(time * 1e6) / 1e6);
}

bool timeline_lane_kind_known(std::string_view kind) {
    return kind == "transform" || kind == "inherit" || kind == "slot_attachment" ||
        kind == "slot_color" || kind == "deform" || kind == "draw_order" || kind == "event";
}

json::Value timeline_keys_value(
    const runtime::SkeletonData& skeleton,
    const ProjectData& project,
    const runtime::AnimationData& animation,
    const TimelineLaneFilter& filter) {
    json::Value::Array lanes;
    const auto kind_listed = [&](std::string_view kind) {
        return !filter.kind.has_value() || *filter.kind == kind;
    };
    const auto bone_listed = [&](std::string_view bone) {
        return !filter.slot.has_value() && (!filter.bone.has_value() || *filter.bone == bone);
    };
    const auto slot_listed = [&](std::string_view slot) {
        return !filter.bone.has_value() && (!filter.slot.has_value() || *filter.slot == slot);
    };
    const bool shared_listed = !filter.bone.has_value() && !filter.slot.has_value();

    for (std::size_t index = 0U; index < skeleton.bones().size(); ++index) {
        const std::string& bone = skeleton.bones()[index].name;
        if (!kind_listed("transform") || !bone_listed(bone)) {
            continue;
        }
        const auto lane = [&](std::string channel) {
            return json::Value::Object{
                {"kind", string_value("transform")},
                {"bone", string_value(bone)},
                {"channel", string_value(std::move(channel))}};
        };
        const auto edit = [&](TransformTimelineChannel channel) {
            return project.find_transform_timeline_edit(animation.name, bone, channel);
        };
        const auto describe_vector =
            [](const runtime::VectorKeyframe& key, std::size_t, json::Value::Object* object) {
                object->emplace("x", runtime_number_value({key.x}));
                object->emplace("y", runtime_number_value({key.y}));
                object->emplace("interpolation", timeline_interpolation_value(key.interpolation));
                if (key.interpolation_y.has_value()) {
                    object->emplace(
                        "interpolation_y", timeline_interpolation_value(*key.interpolation_y));
                }
            };
        if (const auto* timeline = animation.find_rotate_timeline(index)) {
            append_lane(
                lane("rotate"),
                timeline->keyframes,
                edit(TransformTimelineChannel::Rotate),
                [&](const runtime::RotateKeyframe& key, std::size_t, json::Value::Object* object) {
                    object->emplace(
                        "angle", runtime_number_value({timeline->setup_rotation, key.angle}));
                    object->emplace("interpolation", timeline_interpolation_value(key.interpolation));
                },
                &lanes);
        }
        if (const auto* timeline = animation.find_translate_timeline(index)) {
            append_lane(
                lane("translate"),
                timeline->keyframes,
                edit(TransformTimelineChannel::Translate),
                describe_vector,
                &lanes);
        }
        if (const auto* timeline = animation.find_scale_timeline(index)) {
            append_lane(
                lane("scale"),
                timeline->keyframes,
                edit(TransformTimelineChannel::Scale),
                describe_vector,
                &lanes);
        }
        if (const auto* timeline = animation.find_shear_timeline(index)) {
            append_lane(
                lane("shear"),
                timeline->keyframes,
                edit(TransformTimelineChannel::Shear),
                describe_vector,
                &lanes);
        }
    }

    for (std::size_t index = 0U; index < skeleton.bones().size(); ++index) {
        const std::string& bone = skeleton.bones()[index].name;
        const auto* timeline = animation.find_inherit_timeline(index);
        if (timeline != nullptr && kind_listed("inherit") && bone_listed(bone)) {
            append_lane(
                {{"kind", string_value("inherit")}, {"bone", string_value(bone)}},
                timeline->keyframes,
                project.find_bone_inherit_timeline_edit(animation.name, bone),
                [](const runtime::InheritKeyframe& key, std::size_t, json::Value::Object* object) {
                    object->emplace(
                        "inherit",
                        string_value(std::string(inherit_mode_json_key(key.inherit))));
                },
                &lanes);
        }
    }

    for (std::size_t index = 0U; index < skeleton.slots().size(); ++index) {
        const std::string& slot = skeleton.slots()[index].name;
        const auto* timeline = animation.find_attachment_timeline(index);
        if (timeline != nullptr && kind_listed("slot_attachment") && slot_listed(slot)) {
            append_lane(
                {{"kind", string_value("slot_attachment")}, {"slot", string_value(slot)}},
                timeline->keyframes,
                project.find_slot_attachment_timeline_edit(animation.name, slot),
                [](const runtime::AttachmentKeyframe& key,
                   std::size_t,
                   json::Value::Object* object) {
                    object->emplace(
                        "attachment",
                        key.attachment_name.has_value() ? string_value(*key.attachment_name)
                                                        : json::Value());
                },
                &lanes);
        }
    }

    for (std::size_t index = 0U; index < skeleton.slots().size(); ++index) {
        const std::string& slot = skeleton.slots()[index].name;
        const auto* timeline = animation.find_color_timeline(index);
        if (timeline != nullptr && kind_listed("slot_color") && slot_listed(slot)) {
            append_lane(
                {{"kind", string_value("slot_color")}, {"slot", string_value(slot)}},
                timeline->keyframes,
                project.find_slot_color_timeline_edit(animation.name, slot),
                [](const runtime::ColorKeyframe& key, std::size_t, json::Value::Object* object) {
                    object->emplace("color", color_value(key.color));
                    object->emplace("interpolation", timeline_interpolation_value(key.interpolation));
                },
                &lanes);
        }
    }

    for (std::size_t index = 0U; index < skeleton.slots().size(); ++index) {
        const std::string& slot = skeleton.slots()[index].name;
        if (!kind_listed("deform") || !slot_listed(slot)) {
            continue;
        }
        for (const runtime::MeshDeformTimeline& timeline : animation.mesh_deform_timelines) {
            if (timeline.slot_index != index) {
                continue;
            }
            append_lane(
                {{"kind", string_value("deform")},
                 {"slot", string_value(slot)},
                 {"attachment", string_value(timeline.attachment_name)}},
                timeline.keyframes,
                project.find_mesh_deform_timeline_edit(
                    animation.name, slot, timeline.attachment_name),
                [&](const runtime::DeformKeyframe& key, std::size_t, json::Value::Object* object) {
                    object->emplace("offset_count", number_value(key.vertex_offsets.size()));
                    if (filter.include_offsets) {
                        json::Value::Array offsets;
                        offsets.reserve(key.vertex_offsets.size());
                        for (const float offset : key.vertex_offsets) {
                            offsets.push_back(runtime_number_value({offset}));
                        }
                        object->emplace("offsets", array_value(std::move(offsets)));
                    }
                    object->emplace("interpolation", timeline_interpolation_value(key.interpolation));
                },
                &lanes);
        }
    }

    const auto* draw_order = animation.find_draw_order_timeline();
    if (draw_order != nullptr && shared_listed && kind_listed("draw_order")) {
        append_lane(
            {{"kind", string_value("draw_order")}},
            draw_order->keyframes,
            project.find_draw_order_timeline_edit(animation.name),
            [&](const runtime::DrawOrderKeyframe& key, std::size_t, json::Value::Object* object) {
                json::Value::Array slots;
                slots.reserve(key.slot_indices.size());
                for (const std::size_t slot : key.slot_indices) {
                    slots.push_back(string_value(skeleton.slots()[slot].name));
                }
                object->emplace("slots", array_value(std::move(slots)));
            },
            &lanes);
    }

    const auto* events = animation.find_event_timeline();
    if (events != nullptr && shared_listed && kind_listed("event")) {
        append_lane(
            {{"kind", string_value("event")}},
            events->keyframes,
            project.find_event_timeline_edit(animation.name),
            [&](const runtime::EventKeyframe& key, std::size_t index, json::Value::Object* object) {
                std::size_t ordinal = 0U;
                while (ordinal < index &&
                       std::abs(
                           static_cast<double>(events->keyframes[index - ordinal - 1U].time) -
                           static_cast<double>(key.time)) <= kSameTimeEpsilon) {
                    ++ordinal;
                }
                object->emplace("ordinal", number_value(ordinal));
                object->emplace("event", string_value(skeleton.events()[key.event_index].name));
                if (key.int_value.has_value()) {
                    object->emplace("int", number_value(static_cast<double>(*key.int_value)));
                }
                if (key.float_value.has_value()) {
                    object->emplace("float", runtime_number_value({*key.float_value}));
                }
                if (key.string_value.has_value()) {
                    object->emplace("string", string_value(*key.string_value));
                }
                if (key.audio_path.has_value()) {
                    object->emplace("audio_path", string_value(*key.audio_path));
                }
                if (key.volume.has_value()) {
                    object->emplace("volume", runtime_number_value({*key.volume}));
                }
                if (key.balance.has_value()) {
                    object->emplace("balance", runtime_number_value({*key.balance}));
                }
            },
            &lanes);
    }

    json::Value::Object result;
    result.emplace("animation", string_value(animation.name));
    result.emplace(
        "duration", runtime_number_value({static_cast<float>(animation.duration())}));
    result.emplace("lanes", array_value(std::move(lanes)));
    return object_value(std::move(result));
}

json::Value::Array all_timeline_keys(
    const runtime::SkeletonData& skeleton,
    const ProjectData& project) {
    TimelineLaneFilter filter;
    filter.include_offsets = true;
    json::Value::Array listing;
    listing.reserve(skeleton.animations().size());
    for (const runtime::AnimationData& animation : skeleton.animations()) {
        listing.push_back(timeline_keys_value(skeleton, project, animation, filter));
    }
    return listing;
}

json::Value timeline_changes_value(
    const json::Value::Array& before,
    const json::Value::Array& after) {
    const auto find_animation = [](const json::Value::Array& listing, const std::string& name) {
        for (const json::Value& animation : listing) {
            if (json::find_member(animation, "animation")->as_string() == name) {
                return json::find_member(animation, "duration");
            }
        }
        return static_cast<const json::Value*>(nullptr);
    };
    const auto duration_value = [](const json::Value* duration) {
        return duration == nullptr ? json::Value() : object_value({{"duration", *duration}});
    };
    json::Value::Array animations;
    const auto add_animation = [&](const json::Value& animation) {
        const std::string& name = json::find_member(animation, "animation")->as_string();
        const json::Value* old_duration = find_animation(before, name);
        const json::Value* new_duration = find_animation(after, name);
        if (old_duration == nullptr || new_duration == nullptr ||
            old_duration->as_number() != new_duration->as_number()) {
            animations.push_back(object_value(
                {{"name", string_value(name)},
                 {"before", duration_value(old_duration)},
                 {"after", duration_value(new_duration)}}));
        }
    };
    for (const json::Value& animation : before) {
        add_animation(animation);
    }
    for (const json::Value& animation : after) {
        if (find_animation(before, json::find_member(animation, "animation")->as_string()) ==
            nullptr) {
            add_animation(animation);
        }
    }

    std::vector<LaneChanges> lanes;
    std::map<std::string, std::size_t> lane_indices;
    collect_keys(before, &KeyChange::before, &lanes, &lane_indices);
    collect_keys(after, &KeyChange::after, &lanes, &lane_indices);
    json::Value::Array keys;
    std::size_t key_count = 0U;
    for (const LaneChanges& lane : lanes) {
        for (const auto& [identity, key] : lane.keys) {
            if (!key_changed(key) || ++key_count > kMaxListedKeyChanges) {
                continue;
            }
            json::Value::Object entry = lane.identity;
            entry.emplace("time", number_value(std::get<0>(identity)));
            if (const std::string& event = std::get<1>(identity); !event.empty()) {
                entry.emplace("event", string_value(event));
            }
            entry.emplace("before", without(key.before, {"time", "event", "ordinal", "offsets"}));
            entry.emplace("after", without(key.after, {"time", "event", "ordinal", "offsets"}));
            keys.push_back(object_value(std::move(entry)));
        }
    }

    json::Value::Object changes;
    changes.emplace("animations", array_value(std::move(animations)));
    changes.emplace("truncated", bool_value(key_count > keys.size()));
    changes.emplace("key_count", number_value(key_count));
    changes.emplace("keys", array_value(std::move(keys)));
    return object_value(std::move(changes));
}

} // namespace marrow::editor::agent_detail
