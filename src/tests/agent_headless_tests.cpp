#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "../editor/atomic_file_write.hpp"
#include "../editor/project_lock.hpp"
#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/project.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/runtime/json.hpp"

namespace {

namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
using marrow::editor::AgentCommandContext;
using marrow::editor::AgentCommandDispatcher;
using marrow::editor::AgentControlState;
using marrow::editor::AgentDispatchResult;
using marrow::editor::AgentWritePolicy;
using marrow::editor::EditorSession;

class TestSuite {
public:
    template <typename Function>
    void run(std::string name, Function&& function) {
        current_case_ = std::move(name);
        const int failures_before = failures_;
        std::forward<Function>(function)();
        std::cout << (failures_ == failures_before ? "PASS: " : "FAIL: ") << current_case_
                  << '\n';
        ++case_count_;
    }

    void expect(bool condition, std::string_view message) {
        if (!condition) {
            ++failures_;
            std::cerr << current_case_ << ": " << message << '\n';
        }
    }

    void expect_equal(const std::string& actual, const std::string& expected) {
        expect(actual == expected, "expected " + expected + "\n  but got " + actual);
    }

    int finish() const {
        if (failures_ == 0) {
            std::cout << "Agent headless: " << case_count_ << " cases passed\n";
            return 0;
        }
        std::cerr << "Agent headless: " << failures_ << " failure(s) across " << case_count_
                  << " cases\n";
        return 1;
    }

private:
    std::string current_case_;
    int failures_{0};
    int case_count_{0};
};

template <typename Content>
json::Value make(Content content) {
    return json::Value(std::move(content), {});
}

json::Value text(std::string_view content) { return make(std::string(content)); }

/// @brief One session. Cases that write a file open a project in a `Bundle`, not the fixture.
class Agent {
public:
    explicit Agent(
        TestSuite& suite,
        const std::string& project = "assets/fixtures/player_idle.marrow",
        AgentWritePolicy write_policy = AgentWritePolicy::Review)
        : suite_(suite), context_{session_, control_, write_policy} {
        suite_.expect(static_cast<bool>(session_.open(project)), project + " should open");
    }

    EditorSession& session() { return session_; }
    const AgentControlState& control() const { return control_; }

    AgentDispatchResult dispatch(std::string op, json::Value::Object args = {}) {
        return AgentCommandDispatcher::dispatch(
            context_,
            make(json::Value::Object{
                {"op", make(std::move(op))}, {"args", make(std::move(args))}}));
    }

    json::Value ok(const std::string& op, json::Value::Object args = {}) {
        AgentDispatchResult result = dispatch(op, std::move(args));
        suite_.expect(result.ok, op + ": " + result.message);
        return std::move(result.scene_delta);
    }

    void refused(const std::string& op, json::Value::Object args, std::string_view code) {
        const AgentDispatchResult result = dispatch(op, args);
        suite_.expect(
            !result.ok && result.error_code == code,
            op + " " + json::serialize_compact(make(std::move(args))) + " should answer " +
                std::string(code) + ", got '" + result.error_code + "': " + result.message);
    }

    /// @brief Everything a rolled back batch has to leave alone, in one comparable text.
    std::string state() {
        std::string state = marrow::editor::serialize_project(*session_.project());
        state += session_.dirty() ? "dirty" : "clean";
        state += " undo " + std::to_string(session_.undo_count());
        state += " redo " + std::to_string(session_.redo_count());
        state += " preview " + session_.preview_state().animation_name;
        for (const auto& animation : session_.runtime_data()->animations()) {
            state += '\n' + json::serialize_compact(ok(
                "timeline.keys",
                {{"animation", make(std::string(animation.name))},
                 {"include_offsets", make(true)}}));
        }
        return state;
    }

private:
    TestSuite& suite_;
    EditorSession session_;
    AgentControlState control_;
    AgentCommandContext context_;
};

std::string member_text(const json::Value& object, std::string_view key) {
    const json::Value* value = json::find_member(object, key);
    return value == nullptr ? "(absent)" : json::serialize_compact(*value);
}

const json::Value::Array& lanes_of(const json::Value&& listing) = delete;
const json::Value::Array& lanes_of(const json::Value& listing) {
    static const json::Value::Array none;
    const json::Value* lanes =
        listing.is_object() ? json::find_member(listing, "lanes") : nullptr;
    return lanes != nullptr ? lanes->as_array() : none;
}

/// @brief Every listed key as "lane identity + key". Ordinals are left out: they shift.
std::vector<std::string> flatten(const json::Value& listing) {
    std::vector<std::string> keys;
    for (const json::Value& lane : lanes_of(listing)) {
        json::Value::Object identity = lane.as_object();
        identity.erase("keys");
        const std::string prefix = json::serialize_compact(make(std::move(identity)));
        for (const json::Value& key : json::find_member(lane, "keys")->as_array()) {
            json::Value::Object fields = key.as_object();
            fields.erase("ordinal");
            keys.push_back(prefix + " " + json::serialize_compact(make(std::move(fields))));
        }
    }
    return keys;
}

const std::map<std::string, std::string> kRemoveOperations{
    {"transform", "remove_transform_keyframe"},
    {"inherit", "remove_inherit_keyframe"},
    {"slot_attachment", "remove_attachment_keyframe"},
    {"slot_color", "remove_slot_color_keyframe"},
    {"deform", "remove_deform_keyframe"},
    {"draw_order", "remove_draw_order_keyframe"},
    {"event", "remove_event_keyframe"},
};

/// @brief A lane left with only such a key is not listed: it says what the setup pose says.
bool is_setup_key(const std::string& flattened_key) {
    for (const std::string_view key :
         {R"("channel":"scale","kind":"transform"} {"interpolation":"linear","time":0,"x":1,"y":1})",
          R"("channel":"shear","kind":"transform"} {"interpolation":"linear","time":0,"x":0,"y":0})",
          R"("kind":"inherit"} {"inherit":"normal","time":0})"}) {
        if (flattened_key.find(key) != std::string::npos) {
            return true;
        }
    }
    return false;
}

/// @brief Removes and restores each key of `animation`; counts the keys per kind.
void remove_each_key(
    TestSuite& suite,
    Agent& agent,
    const std::string& animation,
    std::map<std::string, int>& counts) {
    const json::Value before = agent.ok("timeline.keys", {{"animation", text(animation)}});
    const std::vector<std::string> keys_before = flatten(before);
    std::size_t position = 0U;
    for (const json::Value& lane : lanes_of(before)) {
        const std::string kind = json::find_member(lane, "kind")->as_string();
        const json::Value::Array& keys = json::find_member(lane, "keys")->as_array();
        for (std::size_t index = 0U; index < keys.size(); ++index, ++position) {
            json::Value::Object args = lane.as_object();
            args.erase("kind");
            args.erase("keys");
            args.emplace("animation", text(animation));
            args.emplace("time", *json::find_member(keys[index], "time"));
            if (kind == "event") {
                args.emplace("event", *json::find_member(keys[index], "event"));
            }
            agent.ok(kRemoveOperations.at(kind), std::move(args));

            std::vector<std::string> expected = keys_before;
            const auto lane_begin =
                expected.begin() + static_cast<std::ptrdiff_t>(position - index);
            if (keys.size() == 2U && is_setup_key(keys_before[position - index + (1U - index)])) {
                expected.erase(lane_begin, lane_begin + 2);
            } else {
                expected.erase(lane_begin + static_cast<std::ptrdiff_t>(index));
            }
            suite.expect(
                flatten(agent.ok("timeline.keys", {{"animation", text(animation)}})) == expected,
                "only this key should be gone: " + keys_before[position]);

            agent.ok("undo");
            suite.expect_equal(
                json::serialize_compact(
                    agent.ok("timeline.keys", {{"animation", text(animation)}})),
                json::serialize_compact(before));
            ++counts[kind];
        }
    }
}

void every_listed_key_can_be_removed(TestSuite& suite) {
    Agent agent(suite);
    std::map<std::string, int> counts;
    const json::Value animations = agent.ok("animation.list");
    for (const json::Value& animation : animations.as_array()) {
        remove_each_key(
            suite,
            agent,
            animation.is_string() ? animation.as_string()
                                  : json::find_member(animation, "name")->as_string(),
            counts);
    }
    const std::map<std::string, int> expected{
        {"transform", 20},
        {"slot_attachment", 3},
        {"slot_color", 3},
        {"deform", 3},
        {"draw_order", 3},
        {"event", 3}};
    suite.expect(counts == expected, "the fixture lists 20 transform keys and 3 of each other kind");
}

void inherit_key_can_be_removed(TestSuite& suite) {
    Agent agent(suite);
    for (const auto& [time, inherit] :
         {std::pair{0.0, "normal"}, std::pair{0.3, "noScale"}}) {
        agent.ok(
            "set_inherit_keyframe",
            {{"animation", text("idle")},
             {"bone", text("arm_l")},
             {"time", make(time)},
             {"inherit", text(inherit)}});
    }
    suite.expect_equal(
        member_text(
            agent.ok("timeline.keys", {{"animation", text("idle")}, {"kind", text("inherit")}}),
            "lanes"),
        R"([{"bone":"arm_l","keys":[{"inherit":"normal","time":0},)"
        R"({"inherit":"noScale","time":0.3}],"kind":"inherit"}])");
    std::map<std::string, int> counts;
    remove_each_key(suite, agent, "idle", counts);
    suite.expect(counts["inherit"] == 2, "both inherit keys should be removed in turn");
}

void removal_refusals(TestSuite& suite) {
    Agent agent(suite);
    const auto key = [](std::string_view animation, std::string_view bone,
                        std::string_view channel, double time) {
        return json::Value::Object{
            {"animation", text(animation)},
            {"bone", text(bone)},
            {"channel", text(channel)},
            {"time", make(time)}};
    };
    const std::string before =
        json::serialize_compact(agent.ok("timeline.keys", {{"animation", text("idle")}}));
    // A refusal must not leave its transaction open, or the next edit fails.
    agent.refused("remove_transform_keyframe", key("idle", "root", "translate", 0.7), "not_found");
    agent.refused("remove_transform_keyframe", key("idle", "root", "scale", 0.5), "not_found");
    agent.refused("remove_transform_keyframe", key("idle", "nope", "scale", 0.5), "not_found");
    agent.refused("remove_transform_keyframe", key("nope", "root", "scale", 0.5), "not_found");
    suite.expect_equal(
        json::serialize_compact(agent.ok("timeline.keys", {{"animation", text("idle")}})), before);

    // A lane cannot be emptied; the refused edit is rolled back.
    agent.ok("remove_transform_keyframe", key("idle", "spine", "scale", 0.0));
    agent.refused(
        "remove_transform_keyframe", key("idle", "spine", "scale", 1.0), "invalid_request");
    agent.ok("undo");
    suite.expect_equal(
        json::serialize_compact(agent.ok("timeline.keys", {{"animation", text("idle")}})), before);
}

void bones_describe(TestSuite& suite) {
    Agent agent(suite);
    const json::Value described = agent.ok("bones.describe");
    const json::Value::Array& bones = described.as_array();
    suite.expect(bones.size() == 16U, "the fixture has 16 bones");
    std::map<std::string, std::string> by_name;
    for (const json::Value& bone : bones) {
        by_name.emplace(json::find_member(bone, "name")->as_string(), json::serialize_compact(bone));
    }
    suite.expect_equal(
        by_name["root"],
        R"({"name":"root","parent":null,"rotation":0,"world":{"rotation":0,"x":0,"y":0},)"
        R"("x":0,"y":0})");
    suite.expect_equal(
        by_name["arm_l"],
        R"({"name":"arm_l","parent":"spine","rotation":0,"world":{"rotation":0,"x":-30,"y":60},)"
        R"("x":-30,"y":10})");
    suite.expect_equal(
        by_name["transform_source"],
        R"({"name":"transform_source","parent":"root","rotation":30,"scale_x":1.3,"scale_y":0.8,)"
        R"("shear_x":8,"shear_y":-4,"world":{"rotation":38,"x":180,"y":40},"x":180,"y":40})");
    // Its setup pose is straight; reaching for the target bends it.
    suite.expect_equal(
        by_name["ik_lower"],
        R"({"name":"ik_lower","parent":"ik_upper","rotation":0,)"
        R"("world":{"rotation":55.752,"x":-91.976,"y":156.514},"x":70,"y":0})");
    suite.expect(
        !agent.session().dirty() && agent.session().preview_state().animation_name == "idle",
        "describing the setup pose does not show it");
}

void keys_carry_authored_values(TestSuite& suite) {
    Agent agent(suite);
    suite.expect_equal(
        json::serialize_compact(
            agent.ok("timeline.keys", {{"animation", text("idle")}, {"bone", text("arm_l")}})),
        R"({"animation":"idle","duration":1,"lanes":[{"bone":"arm_l","channel":"rotate","keys":[)"
        R"({"angle":90,"interpolation":"linear","time":0.25},)"
        R"({"angle":45,"interpolation":"linear","time":0.5}],"kind":"transform"}]})");

    const json::Value spine = agent.ok(
        "timeline.keys", {{"animation", text("idle")}, {"bone", text("spine")}});
    suite.expect_equal(
        json::serialize_compact(lanes_of(spine).at(0)),
        R"({"bone":"spine","channel":"rotate","keys":[)"
        R"({"angle":0,"interpolation":[0.33,0,0.67,1],"time":0},)"
        R"({"angle":8,"interpolation":"stepped","time":0.5},)"
        R"({"angle":-2,"interpolation":"linear","time":1}],"kind":"transform"})");

    // transform_source has a setup rotation of 30, so the runtime key stores 15.
    // Far along a timeline a float is further from its time than a selector allows.
    for (const auto& [time, angle] : {std::pair{0.5, 45.0}, std::pair{100.1, 180.3}}) {
        agent.ok(
            "set_transform",
            {{"animation", text("idle")},
             {"bone", text("transform_source")},
             {"channel", text("rotate")},
             {"time", make(time)},
             {"angle", make(angle)}});
    }
    suite.expect_equal(
        json::serialize_compact(agent.ok(
            "timeline.keys", {{"animation", text("idle")}, {"bone", text("transform_source")}})),
        R"({"animation":"idle","duration":100.1,"lanes":[{"bone":"transform_source",)"
        R"("channel":"rotate","keys":[{"angle":45,"interpolation":"linear","time":0.5},)"
        R"({"angle":180.3,"interpolation":"linear","time":100.1}],"kind":"transform"}]})");
    agent.ok(
        "remove_transform_keyframe",
        {{"animation", text("idle")},
         {"bone", text("transform_source")},
         {"channel", text("rotate")},
         {"time", make(100.1)}});
}

void filters_and_refusals(TestSuite& suite) {
    Agent agent(suite);
    const auto kinds = [&](json::Value::Object args) {
        args.emplace("animation", text("idle"));
        const json::Value listing = agent.ok("timeline.keys", std::move(args));
        std::string listed;
        for (const json::Value& lane : lanes_of(listing)) {
            const json::Value* channel = json::find_member(lane, "channel");
            listed += channel != nullptr ? channel->as_string()
                                         : json::find_member(lane, "kind")->as_string();
            listed += ' ';
        }
        return listed;
    };
    suite.expect_equal(
        kinds({}),
        "translate rotate translate scale shear rotate "
        "slot_attachment slot_color deform draw_order event ");
    suite.expect_equal(kinds({{"bone", text("spine")}}), "rotate translate scale shear ");
    suite.expect_equal(kinds({{"slot", text("body")}}), "slot_attachment slot_color deform ");
    suite.expect_equal(kinds({{"slot", text("arm_l")}}), "");
    for (const std::string kind :
         {"slot_attachment", "slot_color", "deform", "draw_order", "event"}) {
        suite.expect_equal(kinds({{"kind", text(kind)}}), kind + " ");
    }
    suite.expect_equal(kinds({{"kind", text("event")}, {"bone", text("spine")}}), "");

    const auto deform = [&](bool include_offsets) {
        const json::Value listing = agent.ok(
            "timeline.keys",
            {{"animation", text("idle")},
             {"kind", text("deform")},
             {"include_offsets", make(include_offsets)}});
        const auto& lanes = lanes_of(listing);
        return lanes.empty()
            ? std::string()
            : json::serialize_compact(json::find_member(lanes[0], "keys")->as_array().at(1));
    };
    suite.expect_equal(
        deform(false), R"({"interpolation":"linear","offset_count":8,"time":0.5})");
    suite.expect_equal(
        deform(true),
        R"({"interpolation":"linear","offset_count":8,"offsets":[0,0,12,-8,16,20,-4,10],"time":0.5})");

    const json::Value events =
        agent.ok("timeline.keys", {{"animation", text("idle")}, {"kind", text("event")}});
    suite.expect_equal(
        member_text(events, "lanes"),
        R"([{"keys":[{"event":"footstep","int":7,"ordinal":0,"string":"editor_left","time":0.25},)"
        R"({"event":"dust_vfx","float":0.9,"ordinal":1,"string":"editor_dust","time":0.25},)"
        R"({"balance":-0.2,"event":"footstep","int":8,"ordinal":0,"string":"editor_right",)"
        R"("time":0.8}],"kind":"event"}])");

    agent.refused("timeline.keys", {}, "invalid_request");
    agent.refused("timeline.keys", {{"animation", text("nope")}}, "not_found");
    for (const auto& [name, value, code] :
         {std::tuple{"bone", text("nope"), "not_found"},
          std::tuple{"slot", text("nope"), "not_found"},
          std::tuple{"kind", text("nope"), "invalid_request"},
          std::tuple{"bone", make(1.0), "invalid_request"},
          std::tuple{"include_offsets", text("true"), "invalid_request"}}) {
        agent.refused("timeline.keys", {{"animation", text("idle")}, {name, value}}, code);
    }
}

json::Value parse(const std::string& source) {
    return json::parse_document(source).document->root;
}

json::Value::Object batch_args(const std::string& commands, bool dry_run = false) {
    return {{"commands", parse(commands)}, {"dry_run", make(dry_run)}};
}

std::string rotate_command(std::string_view bone, std::string_view rest) {
    return R"({"op":"set_transform","args":{"animation":"idle","channel":"rotate","bone":")" +
        std::string(bone) + "\"," + std::string(rest) + "}}";
}

const std::string kThreeEdits = "[" + rotate_command("spine", R"("time":0.25,"angle":40)") +
    R"(,{"op":"set_transform","args":{"animation":"idle","bone":"root","channel":"translate",)"
    R"("time":0.5,"x":21,"y":10}},)"
    R"({"op":"animation.set_duration","args":{"animation":"aim","duration":2}}])";

void failed_batch_changes_nothing(TestSuite& suite) {
    const std::string commands = "[" + rotate_command("spine", R"("time":0.25,"angle":40)") +
        R"(,{"op":"animation.duplicate","args":{"source":"idle","name":"idle_2"}},)" +
        rotate_command("nope", R"("time":0.25,"angle":40)") + "]";
    const auto check_failure = [&](Agent& agent) {
        const std::string before = agent.state();
        const std::size_t activities = agent.control().activity_log.size();
        const AgentDispatchResult result = agent.dispatch("batch", batch_args(commands));
        suite.expect(!result.ok && result.error_code == "not_found", result.error_code);
        suite.expect_equal(
            result.message,
            "Command 2 (set_transform) failed: Bone not found: nope. Nothing was applied.");
        suite.expect_equal(
            json::serialize_compact(result.scene_delta),
            R"({"count":3,"failed_index":2,"failed_op":"set_transform"})");
        suite.expect(
            agent.control().activity_log.size() == activities + 1U,
            "a batch is one activity");
        suite.expect_equal(agent.state(), before);
    };

    Agent untouched(suite);
    check_failure(untouched);
    suite.expect(!untouched.session().dirty(), "a failed batch does not make a project dirty");

    Agent agent(suite);
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.2,"angle":2)") + "]"));
    const std::string with_both_edits =
        marrow::editor::serialize_project(*agent.session().project());
    agent.ok("undo");
    suite.expect(
        agent.session().undo_count() == 1U && agent.session().redo_count() == 1U,
        "one undo and one redo entry are set up");
    check_failure(agent);
    agent.ok("redo");
    suite.expect_equal(
        marrow::editor::serialize_project(*agent.session().project()), with_both_edits);
}

void dry_run_reports_and_changes_nothing(TestSuite& suite) {
    Agent agent(suite);
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
    agent.ok("undo");
    const std::string before = agent.state();
    const AgentDispatchResult dry = agent.dispatch("batch", batch_args(kThreeEdits, true));
    suite.expect(dry.ok, dry.message);
    suite.expect_equal(dry.message, "Validated 3 commands; nothing was applied.");
    suite.expect_equal(agent.state(), before);

    json::Value applied = agent.ok("batch", batch_args(kThreeEdits));
    applied.as_object()["dry_run"] = make(true);
    suite.expect_equal(
        json::serialize_compact(dry.scene_delta), json::serialize_compact(applied));
    suite.expect(agent.state() != before, "the same batch without dry_run applies");
}

void batch_is_one_undo_step(TestSuite& suite) {
    Agent agent(suite);
    const std::string before = marrow::editor::serialize_project(*agent.session().project());
    const AgentDispatchResult first = agent.dispatch("batch", batch_args(kThreeEdits));
    suite.expect(first.ok, first.message);
    suite.expect_equal(first.message, "Applied 3 commands.");
    suite.expect(agent.session().undo_count() == 1U, "three edits are one undo entry");
    suite.expect(agent.session().undo_label() == "Agent batch (3 edits)", "default label");
    suite.expect_equal(
        member_text(first.scene_delta, "changes"),
        R"({"animations":[{"after":{"duration":2},"before":{"duration":0.5},"name":"aim"}],)"
        R"("key_count":2,"keys":[)"
        R"({"after":{"interpolation":"linear","x":21,"y":10},"animation":"idle",)"
        R"("before":{"interpolation":"linear","x":20,"y":10},"bone":"root",)"
        R"("channel":"translate","kind":"transform","time":0.5},)"
        R"({"after":{"angle":40,"interpolation":"linear"},"animation":"idle","before":null,)"
        R"("bone":"spine","channel":"rotate","kind":"transform","time":0.25}],)"
        R"("truncated":false})");
    suite.expect_equal(member_text(first.scene_delta, "project_changed"), "true");
    suite.expect_equal(member_text(first.scene_delta, "preview_changed"), "false");
    agent.ok("undo");
    suite.expect_equal(marrow::editor::serialize_project(*agent.session().project()), before);

    // Applying it again changes nothing, and so leaves the redo entry too.
    agent.ok("redo");
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
    agent.ok("undo");
    const std::string applied = agent.state();
    const AgentDispatchResult again = agent.dispatch("batch", batch_args(kThreeEdits));
    suite.expect(again.ok, again.message);
    suite.expect_equal(again.message, "Applied 0 of 3 commands; 3 changed nothing.");
    suite.expect_equal(member_text(again.scene_delta, "unchanged"), "[0,1,2]");
    suite.expect_equal(member_text(again.scene_delta, "project_changed"), "false");
    suite.expect_equal(agent.state(), applied);

    std::string altered = kThreeEdits;
    altered.replace(altered.find("\"x\":21"), 6U, "\"x\":22");
    json::Value::Object args = batch_args(altered);
    args.emplace("label", text("Nudge the root"));
    const AgentDispatchResult nudged = agent.dispatch("batch", std::move(args));
    suite.expect(nudged.ok, nudged.message);
    suite.expect_equal(nudged.message, "Applied 1 of 3 commands; 2 changed nothing.");
    suite.expect_equal(member_text(nudged.scene_delta, "unchanged"), "[0,2]");
    suite.expect_equal(
        member_text(*json::find_member(nudged.scene_delta, "changes"), "key_count"), "1");
    suite.expect(
        agent.session().undo_count() == 2U && agent.session().redo_count() == 0U,
        "the altered command is one new undo entry");
    suite.expect(agent.session().undo_label() == "Nudge the root", "requested label");
}

void a_component_left_out_keeps_its_value(TestSuite& suite) {
    // spine has scale keys at 0 (1, 1) and 1 (1.2, 0.8), and a translate key at 0.5 (10, 60).
    // No key moves or scales transform_source, whose setup is at (180, 40) with scale (1.3, 0.8)
    // and shear (8, -4).
    struct Case {
        std::string target;
        std::string given;
        std::string x;
        std::string y;
    };
    const auto target = [](std::string_view bone, std::string_view channel, double time) {
        return R"("animation":"idle","bone":")" + std::string(bone) + R"(","channel":")" +
            std::string(channel) + R"(","time":)" + json::serialize_compact(make(time));
    };
    const std::vector<Case> cases{
        {target("spine", "scale", 0.5), R"("x":1.5)", "1.5", "0.9"},
        {target("spine", "scale", 0.25), R"("y":1.5)", "1.05", "1.5"},
        {target("spine", "scale", 2.0), R"("x":1.5)", "1.5", "0.8"},
        {target("spine", "scale", 1.0), R"("x":1.5)", "1.5", "0.8"},
        {target("spine", "shear", 0.5), R"("y":1)", "5", "1"},
        {target("spine", "translate", 0.5), R"("x":7)", "7", "60"},
        {target("spine", "translate", 0.5), R"("y":7)", "10", "7"},
        {target("spine", "translate", 0.25), R"("x":7)", "7", "55"},
        {target("spine", "translate", 0.25), R"("x":7,"y":0)", "7", "0"},
        {target("transform_source", "translate", 0.5), R"("y":7)", "180", "7"},
        {target("transform_source", "scale", 0.5), R"("x":2)", "2", "0.8"},
        {target("transform_source", "shear", 0.5), R"("x":2)", "2", "-4"},
    };
    for (const Case& test : cases) {
        const auto args = [&](std::string_view more) {
            return parse("{" + test.target + "," + test.given + std::string(more) + "}").as_object();
        };
        Agent agent(suite);
        const std::string before = agent.state();
        const json::Value preview = agent.ok("set_transform", args(R"(,"dry_run":true)"));
        suite.expect_equal(
            member_text(preview, "x") + " " + member_text(preview, "y"), test.x + " " + test.y);
        suite.expect_equal(agent.state(), before);

        agent.ok("set_transform", args(""));
        const json::Value::Object given = args("");
        const json::Value listed = agent.ok(
            "timeline.keys", {{"animation", text("idle")}, {"bone", given.at("bone")}});
        std::string written;
        for (const json::Value& lane : json::find_member(listed, "lanes")->as_array()) {
            for (const json::Value& key : json::find_member(lane, "keys")->as_array()) {
                if (member_text(lane, "channel") == json::serialize_compact(given.at("channel")) &&
                    member_text(key, "time") == json::serialize_compact(given.at("time"))) {
                    written = member_text(key, "x") + " " + member_text(key, "y");
                }
            }
        }
        suite.expect_equal(written, test.x + " " + test.y);
    }

    // Stored is the decimal that a sampled float stands for. A key that is there keeps its own.
    Agent exact(suite);
    const auto stored_y_after = [&](std::string_view given) {
        exact.ok(
            "set_transform",
            parse("{" + target("spine", "scale", 0.5) + "," + std::string(given) + "}").as_object());
        const auto* edit = exact.session().project()->find_transform_timeline_edit(
            "idle", "spine", marrow::editor::TransformTimelineChannel::Scale);
        return edit->keyframes.at(1).y;
    };
    suite.expect(stored_y_after(R"("x":1.5)") == 0.9, "the sampled 0.9 is stored as 0.9");
    suite.expect(stored_y_after(R"("y":0.123456789)") == 0.123456789, "a given value is stored");
    suite.expect(stored_y_after(R"("x":2)") == 0.123456789, "an existing value is not rounded");

    // Within a batch the value is the one that the commands before have left.
    Agent agent(suite);
    const auto scale_root = [&](double time, std::string_view given) {
        return R"({"op":"set_transform","args":{)" + target("root", "scale", time) + "," +
            std::string(given) + "}}";
    };
    const json::Value result = agent.ok(
        "batch",
        batch_args("[" + scale_root(0.0, R"("x":2,"y":4)") + "," + scale_root(1.0, R"("y":8)") +
                   "," + scale_root(0.5, R"("x":1)") + "]"));
    const json::Value* keys =
        json::find_member(*json::find_member(result, "changes"), "keys");
    suite.expect_equal(
        member_text(*json::find_member(keys->as_array().at(1), "after"), "y"), "6");
}

void refused_transform_components(TestSuite& suite) {
    Agent agent(suite);
    const std::string before = agent.state();
    for (const auto& [channel, given, reason] :
         std::vector<std::tuple<std::string, std::string, std::string>>{
             {"scale", "", "scale channel requires 'x' or 'y' number, or both."},
             {"translate", "", "translate channel requires 'x' or 'y' number, or both."},
             {"shear", R"(,"angle":4)", "shear takes x and y, not angle."},
             {"scale", R"(,"angle":4,"x":1,"y":1)", "scale takes x and y, not angle."},
             {"scale", R"(,"x":1,"y":"2")", "y must be a number."},
             {"scale", R"(,"x":null)", "x must be a number."},
             {"rotate", "", "rotate channel requires 'angle' number."},
             {"rotate", R"(,"x":1)", "rotate takes angle, not x."},
             {"rotate", R"(,"angle":4,"y":1)", "rotate takes angle, not y."},
             {"rotate", R"(,"angle":"4")", "angle must be a number."}}) {
        for (const std::string_view more : {"", R"(,"dry_run":true)"}) {
            const AgentDispatchResult result = agent.dispatch(
                "set_transform",
                parse(R"({"animation":"idle","bone":"spine","time":0.25,"channel":")" + channel +
                      "\"" + given + std::string(more) + "}")
                    .as_object());
            suite.expect(
                !result.ok && result.error_code == "invalid_request",
                channel + given + " should be refused");
            suite.expect_equal(result.message, reason);
        }
    }
    suite.expect_equal(agent.state(), before);
}

std::string key_selector(std::string_view lane, double time) {
    return "{" + std::string(lane) + R"(,"animation":"idle","time":)" +
        json::serialize_compact(make(time)) + "}";
}

const std::string kSpineRotate = R"("kind":"transform","bone":"spine","channel":"rotate")";
const std::string kSpineTranslate =
    R"("kind":"transform","bone":"spine","channel":"translate")";
const std::string kSpineScale = R"("kind":"transform","bone":"spine","channel":"scale")";

/// @brief The times of the keys of a lane, as JSON.
std::string lane_times(Agent& agent, const std::string& lane) {
    const json::Value::Object wanted = parse("{" + lane + "}").as_object();
    const json::Value listing = agent.ok("timeline.keys", {{"animation", text("idle")}});
    json::Value::Array times;
    for (const json::Value& candidate : lanes_of(listing)) {
        bool same = true;
        for (const auto& [name, value] : wanted) {
            same = same && member_text(candidate, name) == json::serialize_compact(value);
        }
        if (same) {
            for (const json::Value& key : json::find_member(candidate, "keys")->as_array()) {
                times.push_back(*json::find_member(key, "time"));
            }
        }
    }
    return json::serialize_compact(make(std::move(times)));
}

void a_retime_moves_by_the_whole_delta(TestSuite& suite) {
    // The keys of the spine are at 0, 0.5 and 1, and those of its scale at 0 and 1. The events
    // are two at 0.25 and one at 0.8.
    const auto retime = [](std::string_view rest) {
        return parse(R"({"delta":)" + std::string(rest) + "]}").as_object();
    };
    struct Move {
        std::string request;
        std::string lane;
        std::string times;
    };
    for (const Move& move : std::vector<Move>{
             {R"(0.3,"keys":[)" + key_selector(kSpineRotate, 0.0), kSpineRotate, "[0.3,0.5,1]"},
             {R"(0.309,"snap":true,"keys":[)" + key_selector(kSpineRotate, 0.0), kSpineRotate,
              "[0.316667,0.5,1]"},
             {R"(0.3,"snap":true,"frames_per_second":4,"keys":[)" + key_selector(kSpineRotate, 0.0),
              kSpineRotate, "[0.25,0.5,1]"},
             // As far as the message of a refusal says, and to a key that moves along.
             {R"(0.499,"keys":[)" + key_selector(kSpineRotate, 0.0), kSpineRotate, "[0.499,0.5,1]"},
             {R"(-0.499,"keys":[)" + key_selector(kSpineRotate, 0.5), kSpineRotate, "[0,0.001,1]"},
             {R"(0.7,"keys":[)" + key_selector(kSpineRotate, 0.0) + "," +
                  key_selector(kSpineRotate, 0.5) + "," + key_selector(kSpineRotate, 1.0),
              kSpineRotate, "[0.7,1.2,1.7]"},
             // Events may share a time.
             {R"(0.55,"keys":[)" + key_selector(R"("kind":"event","ordinal":1)", 0.25),
              R"("kind":"event")", "[0.25,0.8,0.8]"},
             // The earliest key goes to a frame and takes the others along.
             {R"(0.3,"snap":true,"frames_per_second":4,"keys":[)" +
                  key_selector(R"("kind":"event")", 0.8) + "," +
                  key_selector(R"("kind":"event","ordinal":1)", 0.25),
              R"("kind":"event")", "[0.25,0.5,1.05]"}}) {
        Agent agent(suite);
        const std::string before = agent.state();
        json::Value::Object dry = retime(move.request);
        dry.emplace("dry_run", make(true));
        agent.ok("timeline.retime_keyframes", std::move(dry));
        suite.expect_equal(agent.state(), before);
        agent.ok("timeline.retime_keyframes", retime(move.request));
        suite.expect_equal(lane_times(agent, move.lane), move.times);
    }

    // The limit in a message is rounded, here to a little more than the next key allows.
    Agent moved(suite);
    moved.ok("timeline.retime_keyframes",
             retime(R"(0.16666666667,"keys":[)" + key_selector(kSpineRotate, 0.5)));
    const AgentDispatchResult refused = moved.dispatch(
        "timeline.retime_keyframes",
        retime(R"(0.7,"keys":[)" + key_selector(kSpineRotate, 0.0)));
    suite.expect(
        refused.message.find("at most 0.665667, not 0.7") != std::string::npos, refused.message);
    moved.ok("timeline.retime_keyframes",
             retime(R"(0.665667,"keys":[)" + key_selector(kSpineRotate, 0.0)));
    suite.expect_equal(lane_times(moved, kSpineRotate), "[0.665667,0.666667,1]");
}

void a_retime_is_never_shortened(TestSuite& suite) {
    struct Refusal {
        std::string request;
        std::string code;
        std::string message;
    };
    const std::string first = R"(,"keys":[)" + key_selector(kSpineRotate, 0.0);
    const std::string middle = R"(,"keys":[)" + key_selector(kSpineRotate, 0.5);
    Agent agent(suite);
    agent.ok("animation.set_duration", {{"animation", text("idle")}, {"duration", make(1.5)}});
    agent.ok(
        "timeline.set_loop_sync",
        parse(R"({"enabled":true,"lanes":[{)" + kSpineScale + R"(,"animation":"idle"}]})")
            .as_object());
    const std::string before = agent.state();
    for (const Refusal& refusal : std::vector<Refusal>{
             {"0.7" + first, "invalid_request",
              "delta can be at most 0.499, not 0.7: keys[0] would reach the next key of its "
              "timeline."},
             {R"(0.4995,"snap":true)" + first, "invalid_request",
              "delta can be at most 0.499, not 0.5 (0.4995 with snap): keys[0] would reach the "
              "next key of its timeline."},
             {"-0.5" + middle, "invalid_request",
              "delta can be at least -0.499, not -0.5: keys[0] would reach the key before it."},
             {"-0.1" + first, "invalid_request",
              "delta can be at least 0, not -0.1: keys[0] would come before time 0."},
             {"-0.6" + middle + "," + key_selector(R"("kind":"event")", 0.25), "invalid_request",
              "delta can be at least -0.25, not -0.6: keys[1] would come before time 0."},
             {R"(-0.6,"keys":[)" + key_selector(R"("kind":"event")", 0.25) + "," +
                  key_selector(kSpineRotate, 0.5),
              "invalid_request",
              "delta can be at least -0.25, not -0.6: keys[0] would come before time 0."},
             {"0.6" + middle + "," + key_selector(kSpineTranslate, 0.0), "invalid_request",
              "delta can be at most 0.499, not 0.6: keys[0] would reach the next key of its "
              "timeline."},
             {"0.1" + middle + "," + key_selector(kSpineScale, 0.0), "invalid_request",
              "keys[1] cannot move: loop synchronization keeps the first and the last key of its "
              "timeline in place."},
             {R"(0.1,"snap":true,"frames_per_second":0)" + first, "invalid_request",
              "timeline.retime_keyframes frames per second must be positive."},
             {"0.1" + first + "," + key_selector(kSpineRotate, 0.0), "invalid_request",
              "A timeline key was selected more than once."},
             {R"(0.1,"keys":[)" + key_selector(kSpineRotate, 0.3), "not_found",
              "Persisted transform key not found: idle at 0.3"},
             {R"(0.001,"snap":true)" + first, "no_change", "No changes made."}}) {
        for (const std::string_view more : {"", R"(,"dry_run":true)"}) {
            if (refusal.code == "no_change" && !more.empty()) {
                continue;
            }
            const AgentDispatchResult result = agent.dispatch(
                "timeline.retime_keyframes",
                parse(R"({"delta":)" + refusal.request + "]" + std::string(more) + "}")
                    .as_object());
            suite.expect(!result.ok, refusal.request + " should be refused");
            suite.expect_equal(result.error_code, refusal.code);
            suite.expect_equal(result.message, refusal.message);
        }
    }
    suite.expect_equal(agent.state(), before);
}

void set_transform_sets_the_easing(TestSuite& suite) {
    const auto key = [](std::string_view more) {
        return parse(
                   R"({"animation":"idle","bone":"spine","channel":"rotate","angle":12)" +
                   std::string(more) + "}")
            .as_object();
    };
    const auto easing_at = [](Agent& agent, std::string_view time) {
        const json::Value listing = agent.ok(
            "timeline.keys", {{"animation", text("idle")}, {"bone", text("spine")}});
        for (const json::Value& listed :
             json::find_member(lanes_of(listing).front(), "keys")->as_array()) {
            if (member_text(listed, "time") == time) {
                return member_text(listed, "interpolation");
            }
        }
        return std::string("(no key)");
    };
    // A new key at 0.25, and the one at 0.5, which is stepped.
    for (const std::string time : {"0.25", "0.5"}) {
        for (const auto& [given, printed] : std::vector<std::pair<std::string, std::string>>{
                 {R"("linear")", R"("linear")"},
                 {R"("stepped")", R"("stepped")"},
                 {R"("ease")", "[0.25,0.1,0.25,1]"},
                 {R"("ease_in")", "[0.42,0,1,1]"},
                 {R"("ease_out")", "[0,0,0.58,1]"},
                 {R"("ease_in_out")", "[0.42,0,0.58,1]"},
                 {"[0.33,-0.5,0.67,1.5]", "[0.33,-0.5,0.67,1.5]"}}) {
            const std::string at = R"(,"time":)" + time;
            Agent agent(suite);
            const std::string before = agent.state();
            const json::Value preview = agent.ok(
                "set_transform", key(at + R"(,"dry_run":true,"interpolation":)" + given));
            suite.expect_equal(member_text(preview, "interpolation"), printed);
            suite.expect_equal(agent.state(), before);
            agent.ok("set_transform", key(at + R"(,"interpolation":)" + given));
            suite.expect_equal(easing_at(agent, time), printed);

            // The same key as from the two operations that did it before.
            Agent apart(suite);
            apart.ok("set_transform", key(at));
            suite.expect_equal(
                easing_at(apart, time), time == "0.25" ? R"("linear")" : R"("stepped")");
            apart.dispatch(
                "timeline.set_interpolation",
                parse(R"({"interpolation":)" + given + R"(,"keys":[)" +
                      key_selector(kSpineRotate, std::stod(time)) + "]}")
                    .as_object());
            suite.expect_equal(
                marrow::editor::serialize_project(*agent.session().project()),
                marrow::editor::serialize_project(*apart.session().project()));

            // What is printed can be passed back, and is there already.
            agent.refused(
                "set_transform", key(at + R"(,"interpolation":)" + printed), "no_change");
        }
    }

    Agent agent(suite);
    const std::string before = agent.state();
    for (const std::string given :
         {R"("easy")", "null", "7", "[0,0,1]", R"([0,0,1,"1"])", "[1.5,0,1,1]", "[0,0,-0.5,1]"}) {
        for (const std::string more : {"", R"(,"dry_run":true)"}) {
            agent.refused(
                "set_transform",
                key(R"(,"time":0.25,"interpolation":)" + given + more),
                "invalid_request");
        }
    }
    suite.expect_equal(agent.state(), before);

    // An easing that was asked for takes the key off its neighbours; none leaves it with them.
    const std::string select = R"({"mode":"auto","keys":[)" + key_selector(kSpineRotate, 0.5) + "]}";
    agent.ok("timeline.set_curve_mode", parse(select).as_object());
    const auto mode = [&] {
        return agent.session()
            .project()
            ->find_transform_timeline_edit(
                "idle", "spine", marrow::editor::TransformTimelineChannel::Rotate)
            ->keyframes.at(1)
            .curve_mode;
    };
    // Between 0 and -2 the angle turns around there; between 0 and 12 it goes on.
    const std::string turning = easing_at(agent, "0.5");
    agent.ok("set_transform", key(R"(,"time":1)"));
    suite.expect(easing_at(agent, "0.5") != turning, "an automatic easing follows its neighbours");
    const json::Value preview = agent.ok("set_transform", key(R"(,"time":0.5,"dry_run":true)"));
    agent.ok("set_transform", key(R"(,"time":0.5)"));
    suite.expect(mode() == marrow::editor::TimelineCurveMode::Auto, "the easing stays automatic");
    suite.expect_equal(member_text(preview, "interpolation"), easing_at(agent, "0.5"));
    agent.ok("set_transform", key(R"(,"time":0.5,"interpolation":"ease")"));
    suite.expect(mode() == marrow::editor::TimelineCurveMode::Manual, "the easing is a given one");
    suite.expect_equal(easing_at(agent, "0.5"), "[0.25,0.1,0.25,1]");
}

void other_keys_take_the_named_easings(TestSuite& suite) {
    Agent agent(suite);
    agent.ok(
        "set_slot_color_keyframe",
        parse(R"({"animation":"idle","slot":"arm_l","time":0.25,"interpolation":"ease_out",)"
              R"("color":{"r":1,"g":1,"b":1,"a":0.5}})")
            .as_object());
    agent.ok(
        "set_deform_keyframe",
        parse(R"({"animation":"idle","slot":"body","attachment":"body_mesh","time":0.25,)"
              R"("interpolation":"ease_in","offsets":[0,0,0,0,0,0,0,1]})")
            .as_object());
    const std::string listing = json::serialize_compact(
        agent.ok("timeline.keys", {{"animation", text("idle")}}));
    for (const std::string_view key :
         {R"("color":{"a":0.5,"b":1,"g":1,"r":1},"interpolation":[0,0,0.58,1],"time":0.25)",
          R"("interpolation":[0.42,0,1,1],"offset_count":8,"time":0.25)"}) {
        suite.expect(listing.find(key) != std::string::npos, std::string(key) + " is listed");
    }
    agent.refused(
        "set_slot_color_keyframe",
        parse(R"({"animation":"idle","slot":"arm_l","time":0.25,"interpolation":"easy",)"
              R"("color":{"r":1,"g":1,"b":1,"a":0.5}})")
            .as_object(),
        "invalid_request");
}

void loop_synchronization_is_reported(TestSuite& suite) {
    // The setup rotation of transform_source is 30, and nothing moves it before.
    const std::string lane =
        R"("kind":"transform","bone":"transform_source","channel":"rotate")";
    const auto synchronize = [&](bool enabled) {
        return parse(
                   std::string(R"({"enabled":)") + (enabled ? "true" : "false") +
                   R"(,"lanes":[{)" + lane + R"(,"animation":"idle"},{"kind":"slot_color",)" +
                   R"("slot":"body","animation":"idle"},{"kind":"deform","slot":"body",)" +
                   R"("attachment":"body_mesh","animation":"idle"}]})")
            .as_object();
    };
    const auto marked_lanes = [](Agent& agent) {
        std::string marked;
        const json::Value listing = agent.ok("timeline.keys", {{"animation", text("idle")}});
        for (const json::Value& listed : lanes_of(listing)) {
            if (const json::Value* mark = json::find_member(listed, "loop_sync")) {
                marked += json::find_member(listed, "kind")->as_string() + ":" +
                    json::serialize_compact(*mark) + " ";
            }
        }
        return marked;
    };
    Agent agent(suite);
    agent.ok("animation.set_duration", {{"animation", text("idle")}, {"duration", make(1.1)}});
    agent.ok(
        "set_transform",
        parse(R"({"animation":"idle","bone":"transform_source","channel":"rotate","time":0,)"
              R"("angle":-90.1,"interpolation":[0.33,0,0.67,1]})")
            .as_object());
    agent.ok(
        "set_slot_color_keyframe",
        parse(R"({"animation":"idle","slot":"body","time":0,)"
              R"("color":{"r":0.1,"g":0.2,"b":0.3,"a":0.7}})")
            .as_object());
    suite.expect_equal(marked_lanes(agent), "");

    const AgentDispatchResult enabled = agent.dispatch(
        "batch",
        {{"commands",
          make(json::Value::Array{make(json::Value::Object{
              {"op", text("timeline.set_loop_sync")}, {"args", make(synchronize(true))}})})}});
    suite.expect(enabled.ok, enabled.message);
    suite.expect_equal(marked_lanes(agent), "transform:true slot_color:true deform:true ");
    // The lane is the same one with and without the mark, so its first key did not change.
    const json::Value& changes = *json::find_member(enabled.scene_delta, "changes");
    suite.expect_equal(member_text(changes, "key_count"), "3");

    const json::Value repeated = agent.ok("timeline.set_loop_sync", [&] {
        json::Value::Object args = synchronize(true);
        args.emplace("dry_run", make(true));
        return args;
    }());
    const json::Value::Array& lanes = lanes_of(repeated);
    suite.expect_equal(
        member_text(lanes.at(0), "boundary"),
        R"({"angle":-90.1,"curve":[0.33,0,0.67,1],"time":1.1})");
    suite.expect_equal(
        member_text(lanes.at(1), "boundary"),
        R"({"a":0.7,"b":0.3,"curve":"linear","g":0.2,"r":0.1,"time":1.1})");
    suite.expect_equal(member_text(lanes.at(0), "boundary_time"), "1.1");
    suite.expect_equal(member_text(lanes.at(0), "duration"), "1.1");

    agent.ok("timeline.set_loop_sync", synchronize(false));
    suite.expect_equal(marked_lanes(agent), "");
}

void merging_edits_stay_inside_the_batch(TestSuite& suite) {
    const auto merging = [](int angle) {
        return rotate_command(
            "spine", R"("time":0.25,"merge":true,"angle":)" + std::to_string(angle));
    };
    Agent agent(suite);
    const std::string original = agent.state();
    agent.ok("set_transform", parse(merging(10)).as_object().at("args").as_object());
    const std::string before = agent.state();
    const std::string two = merging(20) + "," + merging(30);
    suite.expect(
        !agent.dispatch("batch", batch_args("[" + two + "," +
            rotate_command("nope", R"("time":0,"angle":0)") + "]")).ok,
        "the batch fails");
    suite.expect_equal(agent.state(), before);

    agent.ok("batch", batch_args("[" + two + "]"));
    suite.expect(agent.session().undo_count() == 2U, "the batch is its own undo entry");
    agent.ok("set_transform", parse(merging(40)).as_object().at("args").as_object());
    suite.expect(agent.session().undo_count() == 3U, "a later edit does not join the batch");
    agent.ok("undo");
    agent.ok("undo");
    suite.expect_equal(
        marrow::editor::serialize_project(*agent.session().project()),
        before.substr(0U, before.find("dirty undo")));
    suite.expect(original != before, "the earlier edit is a real one");
}

void refused_batches(TestSuite& suite) {
    Agent agent(suite);
    const std::string before = agent.state();
    const std::string good = rotate_command("spine", R"("time":0.25,"angle":40)");
    const auto list = [&](std::size_t count, const std::string& last) {
        std::string commands = "[";
        for (std::size_t index = 0U; index + 1U < count; ++index) {
            commands += good + ",";
        }
        return commands + last + "]";
    };
    for (const auto& [commands, reason] : std::vector<std::pair<std::string, std::string>>{
             {list(2, R"({"op":"save"})"), "commands[1]: save cannot run in a batch"},
             {list(2, R"({"op":"undo"})"), "commands[1]: undo cannot"},
             {list(2, R"({"op":"redo"})"), "commands[1]: redo cannot"},
             {list(2, R"({"op":"scene.describe"})"), "commands[1]: scene.describe cannot"},
             {list(2, R"({"op":"batch","args":{"commands":[]}})"), "commands[1]: batch cannot"},
             {list(2, rotate_command("spine", R"("time":0.5,"angle":1,"dry_run":true)")),
              "commands[1]: dry_run"},
             {list(2, R"({"op":"set_transform","args":[]})"), "commands[1]: args"},
             {list(2, R"({"args":{}})"), "commands[1]: a command is"},
             {list(2, "7"), "commands[1]: a command is"},
             {"[]", "not 0"},
             {"{}", "requires commands"},
             {list(2001, good), "not 2001"},
             {list(2000, R"({"op":"nope"})"), "commands[1999]: unknown operation: nope"}}) {
        const AgentDispatchResult result = agent.dispatch("batch", batch_args(commands));
        suite.expect(
            !result.ok && result.error_code == "invalid_request" &&
                result.message.find(reason) != std::string::npos,
            "expected \"" + reason + "\", got " + result.error_code + ": " + result.message);
    }
    for (const auto& [name, value] :
         {std::pair{"dry_run", text("true")}, std::pair{"label", make(1.0)}}) {
        agent.refused(
            "batch", {{"commands", parse("[" + good + "]")}, {name, value}}, "invalid_request");
    }
    agent.refused("batch", {}, "invalid_request");
    suite.expect_equal(agent.state(), before);
}

void many_changes_are_truncated(TestSuite& suite) {
    Agent agent(suite);
    std::string commands;
    const std::vector<std::string> bones{"root", "arm_l", "pivot", "path_a"};
    for (int index = 0; index < 100; ++index) {
        commands += commands.empty() ? "[" : ",";
        commands += rotate_command(
            bones[static_cast<std::size_t>(index) % bones.size()],
            "\"time\":" + std::to_string(0.001 * (index + 1)) +
                ",\"angle\":" + std::to_string(index + 1));
    }
    const json::Value result = agent.ok("batch", batch_args(commands + "]"));
    const json::Value* changes = json::find_member(result, "changes");
    suite.expect_equal(member_text(*changes, "key_count"), "100");
    suite.expect_equal(member_text(*changes, "truncated"), "true");
    suite.expect(
        json::find_member(*changes, "keys")->as_array().size() == 64U, "64 keys are listed");
    suite.expect(agent.session().undo_count() == 1U, "100 edits are one undo entry");
}

void changes_of_every_kind(TestSuite& suite) {
    Agent agent(suite);
    const auto changes = [&](const std::string& commands) {
        return member_text(agent.ok("batch", batch_args(commands, true)), "changes");
    };
    // Same-time events are told apart by name; the other one only moves up.
    suite.expect_equal(
        changes(R"([{"op":"remove_event_keyframe",)"
                R"("args":{"animation":"idle","event":"footstep","time":0.25}}])"),
        R"({"animations":[],"key_count":1,"keys":[{"after":null,"animation":"idle",)"
        R"("before":{"int":7,"string":"editor_left"},"event":"footstep","kind":"event",)"
        R"("time":0.25}],"truncated":false})");
    // Only an offset differs, which the entry does not show.
    suite.expect_equal(
        changes(R"([{"op":"set_deform_keyframe","args":{"animation":"idle","slot":"body",)"
                R"("attachment":"body_mesh","time":0.5,"offsets":[1,0,12,-8,16,20,-4,10]}}])"),
        R"({"animations":[],"key_count":1,"keys":[{"after":{"interpolation":"linear",)"
        R"("offset_count":8},"animation":"idle","attachment":"body_mesh",)"
        R"("before":{"interpolation":"linear","offset_count":8},"kind":"deform","slot":"body",)"
        R"("time":0.5}],"truncated":false})");
    suite.expect_equal(
        changes(R"([{"op":"animation.create","args":{"name":"fresh"}},)"
                R"({"op":"animation.delete","args":{"name":"aim"}}])"),
        R"({"animations":[{"after":null,"before":{"duration":0.5},"name":"aim"},)"
        R"({"after":{"duration":0},"before":null,"name":"fresh"}],"key_count":2,"keys":[)"
        R"({"after":null,"animation":"aim","before":{"angle":30,"interpolation":"linear"},)"
        R"("bone":"arm_l","channel":"rotate","kind":"transform","time":0},)"
        R"({"after":null,"animation":"aim","before":{"angle":30,"interpolation":"linear"},)"
        R"("bone":"arm_l","channel":"rotate","kind":"transform","time":0.5}],)"
        R"("truncated":false})");
    // Only the commands that return something are listed in `results`. Their own dry_run is
    // left out: it is false in a dry run of the batch.
    const json::Value result = agent.ok(
        "batch",
        batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") +
            R"(,{"op":"set_slot_color_keyframe","args":{"animation":"idle","slot":"arm_l",)"
            R"("time":0,"color":{"r":1,"g":0,"b":0,"a":1}}}])"));
    suite.expect_equal(
        member_text(result, "results"),
        R"([{"index":1,"op":"set_slot_color_keyframe","scene_delta":{"slot":"arm_l"}}])");
    const std::string hide =
        R"([{"op":"set_attachment_keyframe","args":{"animation":"idle","slot":"arm_l",)"
        R"("time":0,"attachment":null}}])";
    suite.expect_equal(member_text(agent.ok("batch", batch_args(hide)), "results"), "[]");
}

void results_of_a_long_batch_are_left_out(TestSuite& suite) {
    Agent agent(suite);
    const auto commands = [](int count) {
        std::string list;
        for (int index = 1; index <= count; ++index) {
            list += (list.empty() ? "[" : ",") +
                std::string(R"({"op":"set_event_keyframe","args":{"animation":"idle",)") +
                R"("event":"footstep","time":)" + std::to_string(index / 100.0) + "}}";
        }
        return list + "]";
    };
    for (const bool dry_run : {true, false}) {
        const json::Value listed = agent.ok("batch", batch_args(commands(20), dry_run));
        suite.expect(
            json::find_member(listed, "results")->as_array().size() == 20U,
            "20 commands are listed");
        const json::Value left_out = agent.ok("batch", batch_args(commands(21), dry_run));
        suite.expect_equal(member_text(left_out, "results"), "(absent)");
        suite.expect_equal(member_text(left_out, "count"), "21");
    }
}

void preview_only_batch(TestSuite& suite) {
    Agent agent(suite, "assets/fixtures/parameter_face_basic.marrow");
    const std::string id = "mouth.open";
    const std::string commands =
        R"([{"op":"parameter.set","args":{"value":0.5,"id":")" + id + "\"}}]";
    const auto value = [&] {
        const auto& values = agent.session().preview_state().direct_parameter_values;
        const auto found = values.find(id);
        return found == values.end() ? std::string("unset") : std::to_string(found->second);
    };
    const std::string before = value();
    json::Value result = agent.ok("batch", batch_args(commands, true));
    suite.expect_equal(member_text(result, "preview_changed"), "true");
    suite.expect_equal(value(), before);
    result = agent.ok("batch", batch_args(commands));
    suite.expect_equal(member_text(result, "project_changed"), "false");
    suite.expect_equal(member_text(result, "preview_changed"), "true");
    suite.expect(value() != before, "the parameter is set");
    suite.expect(
        agent.session().undo_count() == 1U && !agent.session().dirty(),
        "a preview change is undoable and does not make the project dirty");
}

void edit_group_blocks_history_and_files(TestSuite& suite) {
    Agent agent(suite);
    EditorSession& session = agent.session();
    suite.expect(!session.end_edit_group(true), "there is no group to end");
    {
        auto transaction = session.begin_edit({});
        suite.expect(!session.begin_edit_group(), "no group begins during an edit");
        agent.refused(
            "batch",
            batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"),
            "transaction_active");
    }
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.2,"angle":2)") + "]"));
    agent.ok("undo");
    const std::string before = agent.state();
    const std::uint64_t revision = session.project_revision();

    suite.expect(static_cast<bool>(session.begin_edit_group()), "the group begins");
    suite.expect(!session.begin_edit_group(), "groups do not nest");
    agent.ok("set_transform", parse(rotate_command("spine", R"("time":0.25,"angle":40)"))
                                  .as_object().at("args").as_object());
    suite.expect(
        session.undo_count() == 1U && session.redo_count() == 1U,
        "an edit in a group records no history");
    const auto blocked = [&](const auto& result, std::string_view what) {
        suite.expect(
            !result && result.error.has_value() &&
                result.error->message.find("active") != std::string::npos,
            std::string(what) + " is blocked by the group");
    };
    // The parent of this path is a file, so not even a wrong build can write there.
    const std::string unwritable = "assets/fixtures/player_idle.marrow/x";
    blocked(session.undo(), "undo");
    blocked(session.redo(), "redo");
    blocked(session.revert_last_edit(), "revert");
    blocked(session.save(unwritable + ".marrow"), "save");
    marrow::editor::ProjectExportOptions options;
    options.skeleton_output_path = unwritable + ".mskl";
    blocked(session.export_runtime(options), "export");
    blocked(session.open("assets/fixtures/parameter_face_basic.marrow"), "open");
    blocked(session.reload(), "reload");
    blocked(session.create({}), "create");
    blocked(session.adopt_runtime_sources(), "adopting runtime sources");
    suite.expect(!session.close(), "close is blocked by the group");
    session.clear_history();
    session.stash_redo_stack();
    session.restore_stashed_redo();
    suite.expect(
        session.undo_count() == 1U && session.redo_count() == 1U,
        "the history cannot be cleared or stashed during a group");
    {
        auto transaction = session.begin_edit({});
        suite.expect(!session.end_edit_group(false), "a group does not end during an edit");
    }
    const auto ended = session.end_edit_group(false);
    suite.expect(ended && ended.project_changed && !ended.preview_changed, "what had changed");
    suite.expect(!session.edit_group_active(), "the group is over");
    suite.expect(session.project_revision() > revision, "the revision only grows");
    suite.expect_equal(agent.state(), before);
}

void only_key_cannot_be_removed(TestSuite& suite) {
    Agent agent(suite);
    const auto check = [&](const std::string& operation, const std::string& target,
                           const std::string& value, const std::string& listed) {
        const std::string args = R"({"animation":"attack","time":0.2,)" + target;
        agent.ok("set_" + operation, parse(args + value + "}").as_object());
        const std::string before = agent.state();
        suite.expect(before.find(listed) != std::string::npos, "listed: " + listed);
        const AgentDispatchResult result =
            agent.dispatch("remove_" + operation, parse(args + "}").as_object());
        suite.expect(
            !result.ok && result.error_code == "invalid_request" &&
                (result.message.find("cannot be removed") != std::string::npos ||
                 result.message.find("must keep at least one key") != std::string::npos),
            "remove_" + operation + ": " + result.error_code + ": " + result.message);
        suite.expect_equal(agent.state(), before);
    };
    check("slot_color_keyframe", R"("slot":"arm_l")",
          R"(,"color":{"r":1,"g":0,"b":0,"a":1})", R"("kind":"slot_color","slot":"arm_l")");
    check("attachment_keyframe", R"("slot":"arm_l")", R"(,"attachment":null)",
          R"("kind":"slot_attachment","slot":"arm_l")");
    check("deform_keyframe", R"("slot":"body","attachment":"body_mesh")",
          R"(,"offsets":[1,0,0,0,0,0,0,0])", R"("offsets":[1,0,0,0,0,0,0,0])");
    check("event_keyframe", R"("event":"footstep")", "", R"("event":"footstep")");
    check("draw_order_keyframe", R"("x":0)",
          R"(,"slots":["arm_l","body","fx_mask","spark_fx","spawn_anchor","hurtbox","guide"])",
          R"("slots":["arm_l","body")");
    check("inherit_keyframe", R"("bone":"spine")", R"(,"inherit":"noScale")",
          R"("inherit":"noScale")");

    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.5,"angle":9)") + "]"));
    const std::string before = agent.state();
    const AgentDispatchResult result = agent.dispatch(
        "remove_transform_keyframe",
        parse(R"({"animation":"idle","bone":"root","channel":"rotate","time":0.5})").as_object());
    suite.expect(result.error_code == "invalid_request", result.error_code);
    suite.expect_equal(result.message, "The last transform key of a timeline cannot be removed.");
    suite.expect_equal(agent.state(), before);
}

std::string read_bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

/// @brief A copy of the fixture's files in `project/`, inside a directory of its own.
class Bundle {
public:
    Bundle() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root_ = fs::canonical(fs::temp_directory_path()) /
            ("marrow-agent-headless-" + std::to_string(stamp));
        if (!fs::create_directory(root_)) {
            throw std::runtime_error("could not reserve " + root_.string());
        }
        fs::create_directory(directory());
        for (const std::string_view name :
             {"player_idle.marrow", "player_idle.mskl", "player_idle.matl",
              "player_fixture.png"}) {
            fs::copy_file(fs::path("assets/fixtures") / name, directory() / name);
        }
    }
    ~Bundle() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }
    Bundle(const Bundle&) = delete;
    Bundle& operator=(const Bundle&) = delete;

    fs::path root() const { return root_; }
    fs::path directory() const { return root_ / "project"; }
    fs::path project() const { return directory() / "player_idle.marrow"; }

    /// @brief Every file, link and directory under the root, with what a file holds.
    std::map<std::string, std::string> tree() const {
        std::map<std::string, std::string> tree;
        for (const auto& entry : fs::recursive_directory_iterator(root_)) {
            tree[entry.path().lexically_relative(root_).generic_string()] =
                entry.is_regular_file() ? read_bytes(entry.path()) : std::string("(no file)");
        }
        return tree;
    }

    /// @brief The backups whose name starts with `stem.` and has `kind`, oldest first.
    std::vector<fs::path> backups(
        std::string_view kind,
        const std::string& stem = "player_idle") const {
        std::map<std::string, fs::path> found;
        std::error_code ignored;
        for (const auto& entry :
             fs::directory_iterator(directory() / ".marrow-backups", ignored)) {
            const std::string name = entry.path().filename().string();
            const std::string end = "." + std::string(kind) + ".marrow";
            if (name.rfind(stem + ".", 0U) == 0U && name.size() > end.size() &&
                name.compare(name.size() - end.size(), end.size(), end) == 0) {
                found.emplace(name, entry.path());
            }
        }
        std::vector<fs::path> paths;
        for (auto& [name, path] : found) {
            paths.push_back(std::move(path));
        }
        return paths;
    }

private:
    fs::path root_;
};

/// @brief An agent that may write, as the command line sets it up.
class DirectAgent : public Agent {
public:
    DirectAgent(TestSuite& suite, const fs::path& project)
        : Agent(suite, project.string(), AgentWritePolicy::DirectInProject) {}

    void rotate_spine(double angle) {
        ok("set_transform",
           {{"animation", text("idle")}, {"bone", text("spine")}, {"channel", text("rotate")},
            {"time", make(0.25)}, {"angle", make(angle)}});
    }

    /// @brief The `backup` of a save that has to succeed.
    fs::path save(json::Value::Object args = {}) {
        const json::Value result = ok("save", std::move(args));
        const json::Value* backup =
            result.is_object() ? json::find_member(result, "backup") : nullptr;
        return backup != nullptr && backup->is_string() ? fs::path(backup->as_string())
                                                        : fs::path();
    }
};

/// @brief Runs `callback` instead of each rename that ends an atomic write.
class RenameHook {
public:
    explicit RenameHook(marrow::editor::detail::RenameCallback callback) {
        marrow::editor::detail::set_preference_rename_callback_for_testing(std::move(callback));
    }
    ~RenameHook() { marrow::editor::detail::set_preference_rename_callback_for_testing({}); }
    RenameHook(const RenameHook&) = delete;
    RenameHook& operator=(const RenameHook&) = delete;
};

std::error_code rename_file(const fs::path& from, const fs::path& to) {
    std::error_code error;
    fs::rename(from, to, error);
    return error;
}

void the_world_pose_follows_the_skins(TestSuite& suite) {
    // An IK constraint that belongs to a skin acts only while that skin is shown.
    const Bundle bundle;
    const fs::path skeleton = bundle.directory() / "player_idle.mskl";
    json::Value rig = json::load_document(skeleton).document->root;
    rig.as_object()["ik"] = parse(
        R"([{"name":"reach","bones":["ik_upper","ik_lower"],"target":"ik_target"}])");
    json::find_member(*json::find_member(rig, "skins"), "mage_arm")->as_object()["ik"] =
        parse(R"(["reach"])");
    std::ofstream(skeleton) << json::serialize_pretty(rig);
    json::Value project = json::load_document(bundle.project()).document->root;
    project.as_object().erase("constraint_edits");
    std::ofstream(bundle.project()) << json::serialize_pretty(project);

    Agent agent(suite, bundle.project().string());
    const auto upper_arm = [&] {
        const json::Value bones = agent.ok("bones.describe");
        for (const json::Value& bone : bones.as_array()) {
            if (json::find_member(bone, "name")->as_string() == "ik_upper") {
                return member_text(bone, "world");
            }
        }
        return std::string("(no bone)");
    };
    suite.expect_equal(upper_arm(), R"({"rotation":0,"x":-160,"y":140})");
    suite.expect(
        static_cast<bool>(agent.session().set_preview_skins({"mage_arm"})), "the skin is shown");
    suite.expect(
        upper_arm() != R"({"rotation":0,"x":-160,"y":140})", "the skin brings its constraint");
}

void writes_wait_for_a_review_by_default(TestSuite& suite) {
    const Bundle bundle;
    const auto before = bundle.tree();
    Agent agent(suite, bundle.project().string());
    agent.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
    for (const std::string operation : {"save", "export_runtime"}) {
        const AgentDispatchResult result = agent.dispatch(operation);
        suite.expect(
            result.ok && result.requires_review && !result.review.is_null(),
            operation + " queues a review: " + result.message);
    }
    suite.expect(agent.control().review_queue.size() == 2U, "two reviews are queued");
    agent.refused("save", {{"path", text((bundle.directory() / "x.marrow").string())}},
                  "unsupported");
    suite.expect_equal(
        member_text(agent.ok("agent.permissions.describe"), "review_required_for_file_writes"),
        "true");
    suite.expect(bundle.tree() == before, "nothing is written");
}

void direct_save(TestSuite& suite) {
    const Bundle bundle;
    const std::string original = read_bytes(bundle.project());
    DirectAgent agent(suite, bundle.project());
    suite.expect_equal(
        member_text(agent.ok("agent.permissions.describe"), "review_required_for_file_writes"),
        "false");
    agent.rotate_spine(40.0);
    AgentDispatchResult result = agent.dispatch("save");
    suite.expect(result.ok && !result.requires_review, "saves without a review");
    const json::Value answer = AgentCommandDispatcher::result_to_json(std::move(result));
    suite.expect_equal(member_text(answer, "review"), "(absent)");
    const json::Value& delta = *json::find_member(answer, "scene_delta");
    suite.expect(delta.as_object().size() == 2U, "path and backup are all it returns");
    suite.expect_equal(json::find_member(delta, "path")->as_string(), bundle.project().string());

    const std::string first = read_bytes(bundle.project());
    suite.expect(
        first == marrow::editor::serialize_project(*agent.session().project()) &&
            first != original,
        "the file holds the edited project");
    suite.expect(!agent.session().dirty(), "the session is clean");
    const std::vector<fs::path> user = bundle.backups("user");
    suite.expect(user.size() == 1U, "one user copy");
    suite.expect_equal(json::find_member(delta, "backup")->as_string(), user.at(0).string());
    suite.expect(read_bytes(user.at(0)) == original, "backup holds the previous bytes");
    suite.expect(read_bytes(bundle.backups("agent").at(0)) == first, "the new version is kept");
    suite.expect(
        user.at(0).filename().string().rfind("player_idle.000001.20", 0U) == 0U &&
            bundle.backups("agent").at(0).filename().string().rfind(
                "player_idle.000002.20", 0U) == 0U,
        "names count up: " + user.at(0).filename().string());
    suite.expect_equal(
        read_bytes(bundle.directory() / ".marrow-backups" / ".gitignore"), "*\n");

    // Its own version needs no second copy.
    agent.rotate_spine(41.0);
    suite.expect_equal(agent.save().string(), bundle.backups("agent").at(0).string());
    suite.expect(
        bundle.backups("user").size() == 1U && bundle.backups("agent").size() == 2U,
        "one more agent copy and no more user copies");
}

void save_as(TestSuite& suite) {
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    const fs::path third = bundle.directory() / "third.marrow";
    fs::copy_file("assets/fixtures/parameter_face_basic.marrow", third);
    const std::string third_bytes = read_bytes(third);
    const fs::path backup = agent.save({{"path", text(third.string())}});
    suite.expect(read_bytes(backup) == third_bytes, "the replaced project is in the backup");

    const fs::path other = bundle.directory() / "sub" / "other.marrow";
    suite.expect_equal(agent.save({{"path", text(other.string())}}).string(), "");
    suite.expect(fs::exists(other), "a missing directory inside is created");
    DirectAgent reopened(suite, other);
}

void refused_direct_saves(TestSuite& suite) {
    const Bundle bundle;
    fs::create_directory(bundle.root() / "outside");
    fs::create_directory(bundle.directory() / ".marrow-backups");
    std::vector<std::pair<std::string, std::string>> cases{
        {(bundle.root() / "outside" / "x.marrow").string(), "forbidden_path"},
        {(bundle.directory() / ".." / "x.marrow").string(), "forbidden_path"},
        {(bundle.root() / "project-2" / "x.marrow").string(), "forbidden_path"},
        {(bundle.directory() / ".marrow-backups" / "x.marrow").string(), "forbidden_path"},
        {(bundle.directory() / "player_idle.mskl").string(), "invalid_request"},
        {(bundle.directory() / ".marrow").string(), "invalid_request"},
        {bundle.directory().string(), "invalid_request"},
        {"", "invalid_request"},
    };
#if !defined(_WIN32)
    fs::create_directory_symlink(bundle.root() / "outside", bundle.directory() / "link");
    fs::create_symlink(
        bundle.root() / "outside" / "new.marrow", bundle.directory() / "dangling.marrow");
    fs::create_symlink("player_idle.marrow", bundle.directory() / "alias.marrow");
    cases.emplace_back((bundle.directory() / "link" / "x.marrow").string(), "forbidden_path");
    cases.emplace_back((bundle.directory() / "dangling.marrow").string(), "forbidden_path");
    cases.emplace_back((bundle.directory() / "alias.marrow").string(), "forbidden_path");
#endif
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    const auto before = bundle.tree();
    for (const auto& [path, code] : cases) {
        agent.refused("save", {{"path", text(path)}}, code);
    }
    agent.refused("save", {{"path", make(12.0)}}, "invalid_request");
    suite.expect(bundle.tree() == before, "nothing is created or changed");
    const std::string message =
        agent.dispatch("save", {{"path", text(cases.front().first)}}).message;
    suite.expect(
        message.find(cases.front().first) != std::string::npos &&
            message.find(bundle.directory().string()) != std::string::npos,
        "the message names both paths: " + message);
}

void backups_outlive_many_saves(TestSuite& suite) {
    const Bundle bundle;
    const std::string first_user_version = read_bytes(bundle.project());
    double angle = 0.0;
    const auto save_thirty_times = [&](DirectAgent& agent) {
        fs::path first_backup;
        for (int save = 0; save < 30; ++save) {
            agent.rotate_spine(angle += 1.0);
            const fs::path backup = agent.save();
            first_backup = save == 0 ? backup : first_backup;
        }
        return first_backup;
    };
    {
        DirectAgent agent(suite, bundle.project());
        suite.expect(
            read_bytes(save_thirty_times(agent)) == first_user_version, "backup is version one");
    }
    {
        Agent editor(suite, bundle.project().string());
        editor.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
        suite.expect(static_cast<bool>(editor.session().save()), "the editor saves");
    }
    const std::string second_user_version = read_bytes(bundle.project());
    DirectAgent agent(suite, bundle.project());
    suite.expect(
        read_bytes(save_thirty_times(agent)) == second_user_version, "backup is version two");

    const std::vector<fs::path> user = bundle.backups("user");
    suite.expect(user.size() == 2U, std::to_string(user.size()) + " user copies");
    suite.expect(
        read_bytes(user.front()) == first_user_version &&
            read_bytes(user.back()) == second_user_version,
        "both user versions survive");
    const std::vector<fs::path> agent_copies = bundle.backups("agent");
    suite.expect(agent_copies.size() == 20U, std::to_string(agent_copies.size()) + " agent copies");
    suite.expect(
        read_bytes(agent_copies.back()) == read_bytes(bundle.project()),
        "the newest agent copies are the ones kept");
}

void old_user_backups_are_dropped(TestSuite& suite) {
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    for (int version = 0; version < 22; ++version) {
        std::ofstream(bundle.project(), std::ios::app) << std::string(version + 1, '\n');
        suite.expect(static_cast<bool>(agent.session().reload()), "reopens");
        agent.rotate_spine(version + 1.0);
        agent.save();
    }
    const std::vector<fs::path> user = bundle.backups("user");
    suite.expect(user.size() == 20U, std::to_string(user.size()) + " user copies");
    suite.expect(
        user.front().filename().string().rfind("player_idle.000005.", 0U) == 0U,
        "the oldest two are gone: " + user.front().filename().string());
}

void projects_with_related_names(TestSuite& suite) {
    const Bundle bundle;
    const fs::path longer = bundle.directory() / "player_idle.v2.marrow";
    fs::copy_file(bundle.project(), longer);
    std::ofstream(longer, std::ios::app) << '\n';
    const std::string longer_bytes = read_bytes(longer);
    DirectAgent agent(suite, longer);
    agent.rotate_spine(1.0);
    agent.save();
    {
        DirectAgent shorter(suite, bundle.project());
        for (int save = 0; save < 25; ++save) {
            shorter.rotate_spine(save + 1.0);
            shorter.save();
        }
    }
    const std::vector<fs::path> user = bundle.backups("user", "player_idle.v2");
    suite.expect(
        user.size() == 1U && read_bytes(user.front()) == longer_bytes &&
            bundle.backups("agent", "player_idle.v2").size() == 1U,
        "saving one project leaves the other's backups alone");
    suite.expect(
        user.front().filename().string().rfind("player_idle.v2.000001.", 0U) == 0U,
        "each project counts for itself");
}

void a_file_somebody_else_wrote_is_not_replaced(TestSuite& suite) {
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    agent.save();
    agent.rotate_spine(41.0);
    {
        Agent editor(suite, bundle.project().string());
        editor.ok("batch", batch_args("[" + rotate_command("root", R"("time":0.1,"angle":1)") + "]"));
        suite.expect(static_cast<bool>(editor.session().save()), "the editor saves");
    }
    auto before = bundle.tree();
    agent.refused("save", {}, "project_changed_on_disk");
    agent.refused("save", {{"path", text(bundle.project().string())}}, "project_changed_on_disk");
    suite.expect(bundle.tree() == before, "the editor's version stays, and no backup is made");

    fs::remove(bundle.project());
    before = bundle.tree();
    agent.refused("save", {}, "project_changed_on_disk");
    suite.expect(bundle.tree() == before, "a deleted project is not brought back");
}

void a_linked_backup_directory_is_left_alone(TestSuite& suite) {
    const Bundle bundle;
    const fs::path elsewhere = bundle.root() / "elsewhere";
    fs::create_directory(elsewhere);
    for (int number = 1; number <= 30; ++number) {
        std::string digits = std::to_string(number);
        digits.insert(0U, 6U - digits.size(), '0');
        std::ofstream(elsewhere / ("player_idle." + digits + ".old.user.marrow")) << number;
    }
    std::error_code error;
    fs::create_directory_symlink(elsewhere, bundle.directory() / ".marrow-backups", error);
    if (error) {
        return;
    }
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    const auto before = bundle.tree();
    agent.refused("save", {}, "backup_failed");
    suite.expect(bundle.tree() == before, "nothing is written or deleted behind the link");
}

void a_file_written_during_the_save_is_not_replaced(TestSuite& suite) {
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    {
        const RenameHook hook([&](const fs::path& from, const fs::path& to) {
            if (to.string().find(".user.") != std::string::npos) {
                std::ofstream(bundle.project(), std::ios::app) << '\n';
            }
            return rename_file(from, to);
        });
        agent.refused("save", {}, "project_changed_on_disk");
    }
    suite.expect_equal(
        read_bytes(bundle.project()),
        read_bytes("assets/fixtures/player_idle.marrow") + "\n");
}

void a_file_written_at_the_last_moment_is_put_back(TestSuite& suite) {
#if defined(RENAME_SWAP) || defined(RENAME_EXCHANGE)
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    EditorSession& session = agent.session();
    const auto write = [](const fs::path& path, std::string_view content) {
        std::ofstream(path.string() + ".new") << content;
        fs::rename(path.string() + ".new", path);
    };
    const std::size_t files = bundle.tree().size();

    // Written after the first question was answered.
    int questions = 0;
    auto saved = session.save(bundle.project(), [&](const fs::path& path) {
        if (++questions == 1) {
            write(bundle.project(), "theirs");
            return true;
        }
        return read_bytes(path) != "theirs";
    });
    suite.expect(!saved && questions == 2, "the swapped out file is asked about");
    suite.expect_equal(read_bytes(bundle.project()), "theirs");
    suite.expect(bundle.tree().size() == files, "nothing is left beside it");
    suite.expect(session.dirty(), "the session still has something to save");

    // And once more, while the first version is being put back.
    saved = session.save(bundle.project(), [&](const fs::path& path) {
        if (path == bundle.project()) {
            return true;
        }
        write(bundle.project(), "newer");
        return false;
    });
    suite.expect(!saved, "the save is refused");
    suite.expect_equal(read_bytes(bundle.project()), "theirs");
    std::size_t kept = 0U;
    for (const auto& [name, content] : bundle.tree()) {
        kept += content == "newer" ? 1U : 0U;
    }
    suite.expect(kept == 1U && bundle.tree().size() == files + 1U, "the newer one is not lost");

    const fs::path fresh = bundle.directory() / "fresh.marrow";
    saved = session.save(fresh, [&](const fs::path& path) {
        if (path == fresh) {
            write(fresh, "theirs");
            return true;
        }
        return read_bytes(path) != "theirs";
    });
    suite.expect(!saved, "a file that has just appeared is not replaced");
    suite.expect_equal(read_bytes(fresh), "theirs");
    suite.expect(bundle.tree().size() == files + 2U, "and nothing is left beside it");
#else
    static_cast<void>(suite);
#endif
}

void failed_saves_leave_the_project_alone(TestSuite& suite) {
    const Bundle bundle;
    const std::string original = read_bytes(bundle.project());
    DirectAgent agent(suite, bundle.project());
    agent.rotate_spine(40.0);
    const auto fail_when = [](std::string_view part) {
        return [part](const fs::path& from, const fs::path& to) {
            return to.string().find(part) != std::string::npos
                ? std::make_error_code(std::errc::no_space_on_device)
                : rename_file(from, to);
        };
    };

    std::ofstream(bundle.directory() / ".marrow-backups") << "not a directory";
    agent.refused("save", {}, "backup_failed");
    fs::remove(bundle.directory() / ".marrow-backups");
    {
        const RenameHook hook(fail_when(".user."));
        agent.refused("save", {}, "backup_failed");
    }
    suite.expect(
        bundle.backups("user").empty() && read_bytes(bundle.project()) == original,
        "without a backup nothing is written");
    {
        const RenameHook hook(fail_when("project/player_idle.marrow"));
        agent.refused("save", {}, "save_failed");
        agent.refused("save", {}, "save_failed");
        agent.refused("save", {}, "save_failed");
    }
    suite.expect(read_bytes(bundle.project()) == original, "a failed save changes nothing");
    suite.expect(bundle.backups("agent").empty(), "and is not recorded as a version");
    suite.expect(
        bundle.backups("user").size() == 1U,
        "one version takes one copy however often the save fails");

    fs::path backup;
    {
        const RenameHook hook(fail_when(".agent."));
        backup = agent.save();
    }
    suite.expect(read_bytes(backup) == original, "the save stands without its own copy");
    const std::string saved = read_bytes(bundle.project());
    agent.rotate_spine(41.0);
    suite.expect(
        read_bytes(agent.save()) == saved && bundle.backups("user").size() == 2U,
        "the version without a copy is kept as if it were the user's");
}

void saves_keep_the_file_mode(TestSuite& suite) {
#if defined(_WIN32)
    static_cast<void>(suite);
#else
    const Bundle bundle;
    const auto mode = [](const fs::path& path) {
        struct stat status {};
        return ::stat(path.c_str(), &status) == 0 ? status.st_mode & 0777 : 0;
    };
    DirectAgent agent(suite, bundle.project());
    double angle = 0.0;
    for (const int wanted : {0644, 0640, 0600}) {
        ::chmod(bundle.project().c_str(), static_cast<mode_t>(wanted));
        agent.rotate_spine(angle += 1.0);
        agent.save();
        suite.expect(mode(bundle.project()) == wanted, "the mode stays as it was");
        suite.expect(
            mode(bundle.backups("agent").back()) == wanted, "a backup is as private as the file");
    }
    for (const int mask : {0022, 0027}) {
        const mode_t previous = ::umask(static_cast<mode_t>(mask));
        const fs::path fresh = bundle.directory() / ("mask" + std::to_string(mask) + ".marrow");
        agent.save({{"path", text(fresh.string())}});
        ::umask(previous);
        suite.expect(mode(fresh) == (0666 & ~mask), "a new file follows the umask");
    }
#endif
}

void direct_export(TestSuite& suite) {
    const Bundle bundle;
    DirectAgent agent(suite, bundle.project());
    const json::Value result = agent.ok("export_runtime", {{"binary", make(true)}});
    const fs::path exports = bundle.directory() / "exports";
    suite.expect_equal(
        json::serialize_compact(result),
        json::serialize_compact(make(json::Value::Object{
            {"skeleton", text((exports / "player_idle.mskl").string())},
            {"binary", text((exports / "player_idle.mbin").string())},
            {"atlases", make(json::Value::Array{text((exports / "player_idle.matl").string())})},
            {"textures",
             make(json::Value::Array{text((exports / "player_fixture.png").string())})}})));
    for (const std::string_view name :
         {"player_idle.mskl", "player_idle.mbin", "player_idle.matl", "player_fixture.png"}) {
        suite.expect(fs::file_size(exports / name) > 0U, std::string(name) + " is written");
    }
    suite.expect_equal(member_text(agent.ok("export_runtime"), "binary"), "null");
    suite.expect(!fs::exists(bundle.directory() / ".marrow-backups"), "an export makes no backup");
}

void refused_direct_exports(TestSuite& suite) {
    const Bundle bundle;
    fs::create_directory(bundle.directory() / "rig");
    fs::create_directory(bundle.root() / "outside");
    const auto open_with = [&](const std::string& skeleton, const std::string& directory) {
        std::string project = read_bytes("assets/fixtures/player_idle.marrow");
        const auto replace = [&](const std::string& from, const std::string& to) {
            const std::size_t at = project.find(from);
            suite.expect(at != std::string::npos, "the fixture has " + from);
            project.replace(at, from.size(), to);
        };
        replace(R"("player_idle.mskl")", '"' + skeleton + '"');
        replace(R"("exports")", '"' + directory + '"');
        const fs::path path = bundle.directory() / "export.marrow";
        std::ofstream(path) << project;
        return path;
    };
    std::vector<std::pair<std::string, std::string>> cases{
        {"player_idle.mskl", "."}, {"player_idle.mskl", "../outside"},
        // Here only the atlas would be overwritten.
        {"rig/player_idle.mskl", "."}};
    fs::copy_file(
        bundle.directory() / "player_idle.mskl", bundle.directory() / "rig" / "player_idle.mskl");
#if !defined(_WIN32)
    fs::create_directory_symlink(bundle.root() / "outside", bundle.directory() / "link");
    fs::create_directory(bundle.directory() / "linked");
    fs::create_symlink("../player_idle.mskl", bundle.directory() / "linked" / "player_idle.mskl");
    fs::create_directory(bundle.directory() / "dangling");
    fs::create_symlink(
        bundle.root() / "outside" / "new.mskl",
        bundle.directory() / "dangling" / "player_idle.mskl");
    cases.emplace_back("player_idle.mskl", "link");
    cases.emplace_back("player_idle.mskl", "linked");
    cases.emplace_back("player_idle.mskl", "dangling");
#endif
    for (const auto& [skeleton, directory] : cases) {
        DirectAgent agent(suite, open_with(skeleton, directory));
        const auto before = bundle.tree();
        agent.refused("export_runtime", {}, "forbidden_path");
        suite.expect(bundle.tree() == before, "nothing is exported to " + directory);
    }
}

void one_project_lock_at_a_time(TestSuite& suite) {
    using marrow::editor::detail::lock_project;
    using std::chrono::milliseconds;
    const Bundle bundle;
    const auto wait_for = [&](const fs::path& project, milliseconds wait) {
        const auto start = std::chrono::steady_clock::now();
        auto result = lock_project(project, wait);
        const auto waited = std::chrono::steady_clock::now() - start;
        return std::make_pair(std::move(result), waited);
    };
    {
        const auto [first, first_waited] = wait_for(bundle.project(), milliseconds(0));
        suite.expect(static_cast<bool>(first.lock), "a free lock needs no wait: " + first.error);
        suite.expect_equal(
            first.path.string(),
            (bundle.directory() / ".marrow-backups" / "player_idle.marrow.lock").string());
        suite.expect(fs::file_size(first.path) == 0U, "the lock file is empty");
        const auto [second, waited] = wait_for(bundle.project(), milliseconds(200));
        suite.expect(!second.lock && second.error.empty(), "a held lock is busy, not an error");
        suite.expect(waited >= milliseconds(200), "it keeps trying until the deadline");
        suite.expect(
            static_cast<bool>(
                wait_for(bundle.directory() / "other.marrow", milliseconds(0)).first.lock),
            "another project has a lock of its own");
    }
    suite.expect(
        static_cast<bool>(wait_for(bundle.project(), milliseconds(0)).first.lock),
        "the lock is free once its holder is gone");
    suite.expect(
        fs::exists(bundle.directory() / ".marrow-backups" / "player_idle.marrow.lock"),
        "the lock file stays");

    fs::remove_all(bundle.directory() / ".marrow-backups");
    std::ofstream(bundle.directory() / ".marrow-backups") << "not a directory";
    const auto failed = lock_project(bundle.project(), milliseconds(0));
    suite.expect(!failed.lock && !failed.error.empty(), "no directory is an error");
}

} // namespace

int main() {
    TestSuite suite;
    suite.run("every listed key can be removed", [&] { every_listed_key_can_be_removed(suite); });
    suite.run("a listed inherit key can be removed", [&] { inherit_key_can_be_removed(suite); });
    suite.run("removal refusals leave the project alone", [&] { removal_refusals(suite); });
    suite.run("bones.describe", [&] { bones_describe(suite); });
    suite.run("timeline.keys returns authored values", [&] { keys_carry_authored_values(suite); });
    suite.run("timeline.keys filters and refusals", [&] { filters_and_refusals(suite); });
    suite.run("a component left out keeps its value", [&] {
        a_component_left_out_keeps_its_value(suite);
    });
    suite.run("refused transform components", [&] { refused_transform_components(suite); });
    suite.run("a retime moves by the whole delta", [&] {
        a_retime_moves_by_the_whole_delta(suite);
    });
    suite.run("a retime is never shortened", [&] { a_retime_is_never_shortened(suite); });
    suite.run("set_transform sets the easing", [&] { set_transform_sets_the_easing(suite); });
    suite.run("other keys take the named easings", [&] {
        other_keys_take_the_named_easings(suite);
    });
    suite.run("loop synchronization is reported", [&] {
        loop_synchronization_is_reported(suite);
    });
    suite.run("results of a long batch are left out", [&] {
        results_of_a_long_batch_are_left_out(suite);
    });
    suite.run("a failed batch changes nothing", [&] { failed_batch_changes_nothing(suite); });
    suite.run("a dry run reports and changes nothing", [&] {
        dry_run_reports_and_changes_nothing(suite);
    });
    suite.run("a batch is one undo step", [&] { batch_is_one_undo_step(suite); });
    suite.run("merging edits stay inside the batch", [&] {
        merging_edits_stay_inside_the_batch(suite);
    });
    suite.run("refused batches", [&] { refused_batches(suite); });
    suite.run("many changes are truncated", [&] { many_changes_are_truncated(suite); });
    suite.run("changes of every kind", [&] { changes_of_every_kind(suite); });
    suite.run("a batch that only changes the preview", [&] { preview_only_batch(suite); });
    suite.run("an edit group blocks history and files", [&] {
        edit_group_blocks_history_and_files(suite);
    });
    suite.run("the only key of a lane cannot be removed", [&] {
        only_key_cannot_be_removed(suite);
    });
    suite.run("the world pose follows the skins", [&] {
        the_world_pose_follows_the_skins(suite);
    });
    suite.run("writes wait for a review by default", [&] {
        writes_wait_for_a_review_by_default(suite);
    });
    suite.run("a direct save", [&] { direct_save(suite); });
    suite.run("a direct save to another file", [&] { save_as(suite); });
    suite.run("refused direct saves", [&] { refused_direct_saves(suite); });
    suite.run("backups outlive many saves", [&] { backups_outlive_many_saves(suite); });
    suite.run("old user backups are dropped", [&] { old_user_backups_are_dropped(suite); });
    suite.run("backups of projects with related names", [&] {
        projects_with_related_names(suite);
    });
    suite.run("a file somebody else wrote is not replaced", [&] {
        a_file_somebody_else_wrote_is_not_replaced(suite);
    });
    suite.run("a linked backup directory is left alone", [&] {
        a_linked_backup_directory_is_left_alone(suite);
    });
    suite.run("a file written during the save is not replaced", [&] {
        a_file_written_during_the_save_is_not_replaced(suite);
    });
    suite.run("a file written at the last moment is put back", [&] {
        a_file_written_at_the_last_moment_is_put_back(suite);
    });
    suite.run("failed saves leave the project alone", [&] {
        failed_saves_leave_the_project_alone(suite);
    });
    suite.run("saves keep the file mode", [&] { saves_keep_the_file_mode(suite); });
    suite.run("a direct export", [&] { direct_export(suite); });
    suite.run("refused direct exports", [&] { refused_direct_exports(suite); });
    suite.run("one project lock at a time", [&] { one_project_lock_at_a_time(suite); });
    return suite.finish();
}
