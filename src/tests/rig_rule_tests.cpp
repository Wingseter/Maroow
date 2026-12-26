#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/authoring.hpp"
#include "marrow/editor/project.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/runtime/animation_compare.hpp"
#include "marrow/runtime/animation_state.hpp"
#include "marrow/runtime/json.hpp"
#include "marrow/runtime/skeleton.hpp"

namespace {

namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
using marrow::editor::AgentCommandDispatcher;
using marrow::runtime::AnimationData;
using marrow::runtime::AnimationState;
using marrow::runtime::Skeleton;
using marrow::runtime::SkeletonData;
using marrow::runtime::SlotColor;
using SkeletonDataPtr = std::shared_ptr<const SkeletonData>;

constexpr const char* kProject = "assets/fixtures/player_idle.marrow";
constexpr double kPi = 3.14159265358979323846;

class TestSuite {
public:
    template <typename Function>
    void run(std::string name, Function&& function) {
        current_case_ = std::move(name);
        const int failures_before = failures_;
        try {
            std::forward<Function>(function)(*this);
        } catch (const std::exception& error) {
            expect(false, error.what());
        }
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

    void expect_near(
        double actual,
        double expected,
        std::string_view what,
        double tolerance = 1e-3) {
        expect(
            std::abs(actual - expected) <= tolerance,
            std::string(what) + " should be " + std::to_string(expected) + ", got " +
                std::to_string(actual));
    }

    int finish() const {
        if (failures_ == 0) {
            std::cout << "Rig rules: " << case_count_ << " cases passed\n";
            return 0;
        }
        std::cerr << "Rig rules: " << failures_ << " failure(s) across " << case_count_
                  << " cases\n";
        return 1;
    }

private:
    std::string current_case_;
    int failures_{0};
    int case_count_{0};
};

class TemporaryDirectory {
public:
    explicit TemporaryDirectory(std::string_view name)
        : path_(fs::temp_directory_path() / ("marrow_rig_rules_" + std::string(name))) {
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    fs::path operator/(std::string_view name) const { return path_ / name; }

private:
    fs::path path_;
};

json::Document parse(std::string_view text) {
    json::LoadResult result = json::parse_document(text, "<rig>");
    if (!result) {
        throw std::runtime_error(result.error->format());
    }
    return std::move(*result.document);
}

SkeletonDataPtr load(const json::Document& document) {
    marrow::runtime::SkeletonDataResult result = marrow::runtime::load_skeleton_data(document);
    if (!result) {
        throw std::runtime_error(result.error->format());
    }
    return result.skeleton_data;
}

std::string shown_attachment(const Skeleton& skeleton, std::string_view slot) {
    const auto* attachment =
        skeleton.current_attachment(skeleton.data()->find_slot_index(slot).value());
    return attachment == nullptr ? "(empty)" : attachment->name;
}

// --- Skins

/// `eyes` is empty in the setup pose; `hat` names an attachment that only skins hold.
constexpr std::string_view kSkinRig = R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "skins", "width": 1, "height": 1},
  "bones": [{"name": "root"}],
  "slots": [
    {"name": "eyes", "bone": "root", "attachment": ""},
    {"name": "mouth", "bone": "root", "attachment": ""},
    {"name": "hat", "bone": "root", "attachment": "hat"}
  ],
  "skins": {
    "default": {"eyes": {"attachment": "eyes_closed", "type": "region", "region": "eyes_closed"}},
    "a": {
      "mouth": {"attachment": "mouth_open", "type": "region", "region": "mouth_open"},
      "hat": {"attachment": "hat", "type": "region", "region": "hat_a"}
    },
    "b": {"hat": {"attachment": "hat", "type": "region", "region": "hat_b"}}
  },
  "animations": {
    "show": {"slots": {
      "eyes": {"attachment": [{"time": 0, "attachment": "eyes_closed"}]},
      "mouth": {"attachment": [{"time": 0, "attachment": "mouth_open"}]},
      "hat": {"attachment": [{"time": 0, "attachment": "hat"}]}
    }},
    "hide": {"slots": {"hat": {"attachment": [{"time": 0, "attachment": null}]}}}
  }
})json";

void empty_slots_stay_empty(TestSuite& suite) {
    const SkeletonDataPtr data = load(parse(kSkinRig));
    Skeleton skeleton(data);
    skeleton.set_to_setup_pose();
    suite.expect(
        shown_attachment(skeleton, "eyes") == "(empty)",
        "the default skin should not fill the empty slot, got " +
            shown_attachment(skeleton, "eyes"));
    skeleton.apply_animation(*data->find_animation("show"), 0.0);
    suite.expect(shown_attachment(skeleton, "eyes") == "eyes_closed", "a key should fill it");

    suite.expect(skeleton.set_skin("a"), "skin a should exist");
    suite.expect(
        shown_attachment(skeleton, "mouth") == "(empty)",
        "an active skin should not fill the empty slot, got " +
            shown_attachment(skeleton, "mouth"));
}

void setup_attachment_needs_its_skin(TestSuite& suite) {
    const SkeletonDataPtr data = load(parse(kSkinRig));
    Skeleton skeleton(data);
    skeleton.set_to_setup_pose();
    suite.expect(
        shown_attachment(skeleton, "hat") == "(empty)",
        "no active skin holds the hat, but the slot shows " + shown_attachment(skeleton, "hat"));

    const auto shown_region = [&]() {
        const auto* hat = skeleton.current_attachment(data->find_slot_index("hat").value());
        return hat == nullptr ? std::string("(empty)") : hat->region_name;
    };
    skeleton.set_skin("a");
    suite.expect(shown_region() == "hat_a", "skin a should supply the hat, got " + shown_region());
    skeleton.set_skin_composition({"a", "b"});
    suite.expect(shown_region() == "hat_b", "the later skin should win, got " + shown_region());
    skeleton.set_skin_composition({"b", "a"});
    suite.expect(shown_region() == "hat_a", "the later skin should win, got " + shown_region());
    skeleton.set_skin("default");
    suite.expect(shown_region() == "(empty)", "the hat should go with its skin");
}

/// Slot `left` names an attachment that skin `a` holds for it, and the default skin for `right`.
void same_name_in_another_slot(TestSuite& suite) {
    const SkeletonDataPtr data = load(parse(R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "names", "width": 1, "height": 1},
  "bones": [{"name": "root"}],
  "slots": [
    {"name": "left", "bone": "root", "attachment": "hand"},
    {"name": "right", "bone": "root", "attachment": "hand"}
  ],
  "skins": {
    "default": {"right": {"attachment": "hand", "type": "region", "region": "right_hand"}},
    "a": {"left": {"attachment": "hand", "type": "region", "region": "left_hand"}}
  },
  "animations": {"show": {"slots": {"left": {
    "attachment": [{"time": 0, "attachment": null}, {"time": 1, "attachment": "hand"}]
  }}}}
})json"));
    Skeleton skeleton(data);
    skeleton.set_to_setup_pose();
    suite.expect(
        shown_attachment(skeleton, "left") == "(empty)",
        "the left slot should not borrow the hand of the right one");
    suite.expect(shown_attachment(skeleton, "right") == "hand", "the right slot has its hand");

    skeleton.apply_animation(*data->find_animation("show"), 1.0);
    const auto* left = skeleton.current_attachment(data->find_slot_index("left").value());
    suite.expect(
        left != nullptr && left->region_name == "left_hand",
        "a key should show the hand that a skin holds for the left slot");
}

void skin_replaces_a_setup_attachment(TestSuite& suite) {
    const auto result = marrow::runtime::load_skeleton_data("assets/fixtures/player_idle.mskl");
    suite.expect(static_cast<bool>(result), "the fixture should load");
    Skeleton skeleton(result.skeleton_data);
    skeleton.set_to_setup_pose();
    suite.expect(shown_attachment(skeleton, "arm_l") == "arm_l", "the default skin has arm_l");
    skeleton.set_skin("mage");
    suite.expect(
        shown_attachment(skeleton, "arm_l") == "mage_arm_l",
        "the only attachment of the skin should replace arm_l");
}

void keys_win_over_skins(TestSuite& suite) {
    const SkeletonDataPtr data = load(parse(kSkinRig));
    Skeleton skeleton(data);
    skeleton.set_to_setup_pose();
    skeleton.apply_animation(*data->find_animation("show"), 0.0);
    suite.expect(
        shown_attachment(skeleton, "hat") == "hat",
        "a key may name an attachment of a skin that is not active");

    skeleton.set_skin("a");
    skeleton.apply_animation(*data->find_animation("hide"), 0.0);
    suite.expect(shown_attachment(skeleton, "hat") == "(empty)", "the key should hide the hat");
    skeleton.set_skin("b");
    skeleton.apply_animation(*data->find_animation("hide"), 0.0);
    suite.expect(
        shown_attachment(skeleton, "hat") == "(empty)", "it should stay hidden with another skin");
}

/// A single key at 0 that names the setup attachment is dropped only if it has no effect.
void a_setup_key_is_kept_for_skins(TestSuite& suite) {
    json::LoadResult fixture = json::load_document("assets/fixtures/player_idle.mskl");
    suite.expect(static_cast<bool>(fixture), "the fixture should load");
    json::find_member(fixture.document->root, "animations")
        ->as_object()
        .insert_or_assign("arm", parse(R"json({
  "slots": {"arm_l": {"attachment": [{"time": 0, "attachment": "arm_l"}]}}
})json").root);

    const TemporaryDirectory directory("keys");
    const auto shown = [&](const json::Document& rig,
                           std::string_view skin,
                           std::string_view animation,
                           std::string_view slot,
                           bool binary) {
        SkeletonDataPtr data = load(rig);
        if (binary) {
            const fs::path path = directory / "rig.mbin";
            suite.expect(
                !marrow::runtime::write_skeleton_binary_document(rig, path),
                "the binary file should be written");
            data = marrow::runtime::load_skeleton_data(path).skeleton_data;
            suite.expect(data != nullptr, "the binary file should load");
        }
        Skeleton skeleton(data);
        skeleton.set_skin(skin);
        skeleton.apply_animation(*data->find_animation(animation), 0.0);
        return shown_attachment(skeleton, slot);
    };
    for (const bool binary : {false, true}) {
        const std::string file = binary ? " (.mbin)" : " (.mskl)";
        suite.expect(
            shown(parse(kSkinRig), "default", "show", "hat", binary) == "hat",
            "the key should show the hat of a skin that is not active" + file);
        suite.expect(
            shown(*fixture.document, "mage", "arm", "arm_l", binary) == "arm_l",
            "the key should win over the only attachment of the skin" + file);
    }

    // Slot `body` names an attachment that skins may hold for it, for another slot or not at all.
    const auto keeps_key = [&](std::string_view default_skin) {
        const SkeletonDataPtr data = load(parse(
            R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "plain", "width": 1, "height": 1},
  "bones": [{"name": "root"}],
  "slots": [
    {"name": "body", "bone": "root", "attachment": "body"},
    {"name": "other", "bone": "root", "attachment": ""}
  ],
  "skins": {"default": {)json" + std::string(default_skin) + R"json(}},
  "animations": {"idle": {"slots": {
    "body": {"attachment": [{"time": 0, "attachment": "body"}]}
  }}}
})json"));
        return !data->find_animation("idle")->slot_attachment_timelines.empty();
    };
    const std::string body = R"(": {"attachment": "body", "type": "region", "region": "body"})";
    suite.expect(!keeps_key("\"body" + body), "a key for what the slot always shows can go");
    suite.expect(keeps_key("\"other" + body), "a key can show the attachment of another slot");
    suite.expect(!keeps_key(""), "a key with a name that no skin knows can go");
}

// --- Transform constraint mixes

json::Document transform_rig(std::string_view mixes) {
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "mixes", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "source", "parent": "root", "x": 4, "rotation": 10, "scaleX": 1.5, "shearX": 5},
    {"name": "bone", "parent": "root", "x": 10}
  ],
  "slots": [{"name": "slot", "bone": "bone", "attachment": ""}],
  "transform": [{"name": "follow", "source": "source", "bones": ["bone"], )json" +
        std::string(mixes) + R"json(}],
  "skins": {"default": {}},
  "animations": {"idle": {}}
})json");
}

marrow::runtime::BoneWorldTransform followed_pose(std::string_view mixes) {
    const SkeletonDataPtr data = load(transform_rig(mixes));
    Skeleton skeleton(data);
    skeleton.update_world_transforms();
    return skeleton.bone_world_transforms().materialize()[data->find_bone_index("bone").value()];
}

void transform_mixes_are_not_limited(TestSuite& suite) {
    const auto x_axis_angle = [](const marrow::runtime::BoneWorldTransform& world) {
        return std::atan2(world.c, world.a) * 180.0 / kPi;
    };

    suite.expect_near(followed_pose(R"("translateMix": -1)").world_x, 16.0, "x with mix -1");
    suite.expect_near(followed_pose(R"("translateMix": 2)").world_x, -2.0, "x with mix 2");
    suite.expect_near(
        x_axis_angle(followed_pose(R"("rotateMix": -1)")), -10.0, "rotation with mix -1");
    suite.expect_near(
        x_axis_angle(followed_pose(R"("rotateMix": 2)")), 20.0, "rotation with mix 2");
    suite.expect_near(followed_pose(R"("scaleMix": -1)").a, 0.5, "scale with mix -1");
    suite.expect_near(followed_pose(R"("scaleMix": 2)").a, 2.0, "scale with mix 2");
    suite.expect_near(x_axis_angle(followed_pose(R"("shearMix": -1)")), -5.0, "shear with mix -1");
    suite.expect_near(x_axis_angle(followed_pose(R"("shearMix": 2)")), 10.0, "shear with mix 2");

    Skeleton unchanged(load(transform_rig(R"("translateMix": -1)")));
    unchanged.update_world_transforms();
    marrow::runtime::WorldTransformTimingBreakdown timing;
    unchanged.update_world_transforms(marrow::runtime::PhysicsMode::Pose, &timing);
    suite.expect(
        timing.skipped_transform_constraints == 1U,
        "an unchanged constraint with a mix of -1 should count as skipped work");

    const auto too_large =
        marrow::runtime::load_skeleton_data(transform_rig(R"("translateMix": 1e39)"));
    suite.expect(
        !too_large && too_large.error->message.find("translateMix") != std::string::npos,
        "a mix beyond the float range should be refused by its name");
}

void transform_mixes_of_zero_do_nothing(TestSuite& suite) {
    const auto world = followed_pose(
        R"("rotateMix": 0, "translateMix": 0, "scaleMix": 0, "shearMix": 0)");
    suite.expect_near(world.world_x, 10.0, "x");
    suite.expect_near(world.a, 1.0, "a");
    suite.expect_near(world.c, 0.0, "c");
}

void path_mixes_stay_limited(TestSuite& suite) {
    json::LoadResult sample = json::load_document("assets/fixtures/spine_import_sample.mskl");
    suite.expect(static_cast<bool>(sample), "the fixture should load");
    json::Value& path = json::find_member(sample.document->root, "path")->as_array().front();
    path.as_object().insert_or_assign("translateMix", json::Value(-1.0, {}));
    const auto result = marrow::runtime::load_skeleton_data(*sample.document);
    suite.expect(
        !result && result.error->message.find("translateMix must stay within") != std::string::npos,
        "a path constraint should refuse a mix of -1");
}

// --- The same mixes in a project

marrow::editor::ProjectData load_project_fixture() {
    marrow::editor::ProjectLoadResult result = marrow::editor::load_project(fs::path(kProject));
    if (!result) {
        throw std::runtime_error(result.error->format());
    }
    return std::move(*result.project);
}

void project_edits_keep_free_mixes(TestSuite& suite) {
    const TemporaryDirectory directory("project");
    marrow::editor::ProjectData project = load_project_fixture();
    project.transform_constraint_edits.front().translate_mix = -1.0;
    const auto saved = marrow::editor::save_project(project, directory / "rig.marrow");
    suite.expect(
        static_cast<bool>(saved),
        "a mix of -1 should save: " + (saved ? std::string() : saved.error->message));
    if (saved) {
        const auto loaded = marrow::editor::load_project(directory / "rig.marrow");
        suite.expect(static_cast<bool>(loaded), "the saved project should load");
        suite.expect(
            loaded && loaded.project->transform_constraint_edits.front().translate_mix == -1.0,
            "the mix should load as -1");
    }

    project.transform_constraint_edits.front().translate_mix =
        std::numeric_limits<double>::quiet_NaN();
    suite.expect(
        !marrow::editor::save_project(project, directory / "nan.marrow"),
        "a mix that is not a number should not save");
    project.transform_constraint_edits.front().translate_mix =
        std::numeric_limits<double>::infinity();
    suite.expect(
        !marrow::editor::save_project(project, directory / "infinity.marrow"),
        "an infinite mix should not save");

    json::LoadResult document = json::load_document(kProject);
    suite.expect(static_cast<bool>(document), "the fixture should be JSON");
    json::Value& edits = *json::find_member(document.document->root, "constraint_edits");
    json::find_member(edits, "transform")->as_array().front().as_object().insert_or_assign(
        "translateMix", json::Value(std::numeric_limits<double>::quiet_NaN(), {}));
    const auto loaded = marrow::editor::load_project(*document.document);
    suite.expect(
        !loaded && loaded.error->message.find("must be finite") != std::string::npos,
        "a mix that is not a number should not load");
}

void operation_keeps_the_other_mixes(TestSuite& suite) {
    marrow::editor::EditorSession session;
    suite.expect(static_cast<bool>(session.open(kProject)), "the fixture should open");
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{
        session, control, marrow::editor::AgentWritePolicy::Review};
    const auto edit = [&](const char* mix, double value, bool dry_run = false) {
        const auto make = [](auto content) { return json::Value(std::move(content), {}); };
        return AgentCommandDispatcher::dispatch(
            context,
            make(json::Value::Object{
                {"op", make(std::string("edit_transform_constraint"))},
                {"args",
                 make(json::Value::Object{
                     {"name", make(std::string("editor_transform_follow"))},
                     {mix, make(value)},
                     {"dry_run", make(dry_run)}})}}));
    };

    const auto negative = edit("translate_mix", -1.0);
    suite.expect(negative.ok, "a mix of -1 should be accepted: " + negative.message);
    const auto rotated = edit("rotate_mix", 0.25);
    suite.expect(rotated.ok, "rotate_mix alone should be accepted: " + rotated.message);
    const auto infinite = edit("translate_mix", std::numeric_limits<double>::infinity());
    suite.expect(!infinite.ok, "an infinite mix should be refused");
    suite.expect(
        !edit("translate_mix", std::numeric_limits<double>::infinity(), true).ok,
        "and so should its dry run");

    const auto& stored = session.project()->transform_constraint_edits.front();
    suite.expect_near(stored.translate_mix, -1.0, "the stored translate mix");
    suite.expect_near(stored.rotate_mix, 0.25, "the stored rotate mix");
    for (const auto& constraint : session.runtime_data()->transform_constraints()) {
        if (constraint.name == "editor_transform_follow") {
            suite.expect_near(constraint.translate_mix, -1.0, "the translate mix of the rig");
        }
    }
}

// --- Constraints that depend on each other

/// `arm` hangs on `base` at (50, 0); `aim`, which carries a straight path, `goal` and `mark`
/// belong to the root. Skin `turned` switches the constraint `turn` on.
json::Document chain_rig(
    std::string_view constraints,
    std::string_view keys,
    std::string_view other_skins = "") {
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "chain", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "aim", "parent": "root", "x": 100},
    {"name": "goal", "parent": "root", "x": 50, "y": 80},
    {"name": "mark", "parent": "root", "x": 20, "y": -30},
    {"name": "base", "parent": "root"},
    {"name": "arm", "parent": "base", "x": 50}
  ],
  "slots": [{"name": "guide", "bone": "aim", "attachment": "guide"}],
  )json" + std::string(constraints) + R"json(,
  "skins": {
    "default": {"guide": {
      "attachment": "guide", "type": "path", "points": [0, 0, 33, 0, 66, 0, 100, 0]}})json" +
            std::string(other_skins) + R"json(
  },
  "animations": {"move": {"bones": {)json" + std::string(keys) + "}}}\n}");
}

/// The rig is posed twice, without and with the animation, so constraints may reuse a result.
marrow::runtime::BoneWorldTransform posed_arm(const json::Document& rig) {
    const SkeletonDataPtr data = load(rig);
    Skeleton skeleton(data);
    skeleton.update_world_transforms();
    skeleton.apply_animation(*data->find_animation("move"), 0.0);
    skeleton.update_world_transforms();
    return skeleton.bone_world_transforms().materialize()[data->find_bone_index("arm").value()];
}

void expect_direction(
    TestSuite& suite,
    const marrow::runtime::BoneWorldTransform& bone,
    double wanted_degrees,
    const std::string& message) {
    const double degrees = std::atan2(bone.c, bone.a) * 180.0 / 3.141592653589793;
    suite.expect_near(std::remainder(degrees - wanted_degrees, 360.0), 0.0, message);
}

/// The animation changes nothing that the second constraint reads, except through the first one.
void a_constraint_follows_an_earlier_one(TestSuite& suite) {
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("ik": [{"name": "turn", "bones": ["base"], "target": "aim", "mix": 1},
                      {"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])",
            R"("aim": {"translate": [{"time": 0, "x": 0, "y": 100}]})")),
        std::atan2(30.0, 50.0) * 180.0 / 3.141592653589793,
        "IK turned the parent, so the arm at (0, 50) should point at the goal");
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("transform": [{"name": "turn", "source": "aim", "bones": ["base"],
                 "rotateMix": 1, "translateMix": 0, "scaleMix": 0, "shearMix": 0}],
               "ik": [{"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])",
            R"("aim": {"rotate": [{"time": 0, "angle": 90}]})")),
        std::atan2(30.0, 50.0) * 180.0 / 3.141592653589793,
        "a transform constraint turned the parent, so the arm should point at the goal");
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("transform": [{"name": "carry", "source": "aim", "bones": ["mark"],
                 "rotateMix": 0, "translateMix": 1, "scaleMix": 0, "shearMix": 0}],
               "ik": [{"name": "reach", "bones": ["arm"], "target": "mark", "mix": 1}])",
            R"("aim": {"translate": [{"time": 0, "x": 50, "y": 100}]})")),
        90.0,
        "a transform constraint moved the target to (50, 100), so the arm should point there");
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("path": [{"name": "turn", "slot": "guide", "bones": ["base"], "position": 0.5,
                 "spacing": 0, "rotateMix": 1, "translateMix": 0}],
               "ik": [{"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])",
            R"("aim": {"rotate": [{"time": 0, "angle": 90}]})")),
        std::atan2(30.0, 50.0) * 180.0 / 3.141592653589793,
        "a path constraint turned the parent, so the arm should point at the goal");

    Skeleton unchanged(load(chain_rig(
        R"("path": [{"name": "turn", "slot": "guide", "bones": ["base"], "position": 0.5,
             "spacing": 0, "rotateMix": 1, "translateMix": 0}],
           "ik": [{"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])",
        "")));
    unchanged.update_world_transforms();
    marrow::runtime::WorldTransformTimingBreakdown timing;
    unchanged.update_world_transforms(marrow::runtime::PhysicsMode::Pose, &timing);
    suite.expect(
        timing.skipped_ik_constraints == 1U,
        "a path that turns the parent as before should not cause new work");
}

void a_constraint_follows_a_skin_that_switches_another(TestSuite& suite) {
    const SkeletonDataPtr data = load(chain_rig(
        R"("ik": [{"name": "turn", "bones": ["base"], "target": "mark", "mix": 1},
                  {"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])",
        "",
        R"(, "turned": {"ik": ["turn"]})"));
    Skeleton skeleton(data);
    const auto expect_arm = [&](const char* skin, double degrees, const std::string& message) {
        skeleton.set_skin(skin);
        skeleton.update_world_transforms();
        const std::size_t arm = data->find_bone_index("arm").value();
        expect_direction(
            suite, skeleton.bone_world_transforms().materialize()[arm], degrees, message);
    };
    expect_arm("default", 90.0, "the arm at (50, 0) should point up at the goal");
    expect_arm("turned", 79.6243, "the skin turns the parent, so the arm is at (28, -42)");
    expect_arm("default", 90.0, "without the skin the arm should be back");
}

void a_constraint_follows_its_own_bone(TestSuite& suite) {
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("ik": [{"name": "reach", "bones": ["arm"], "target": "goal", "mix": 0.5}])",
            R"("arm": {"rotate": [{"time": 0, "angle": 40}]})")),
        65.0,
        "half of the way from 40 to 90 degrees");
}

/// The parent moves and the bone moves back against it, so the bone stands where it stood before.
void a_constraint_follows_the_parent_of_its_bone(TestSuite& suite) {
    constexpr const char* moved = R"("base": {"translate": [{"time": 0, "x": 10, "y": 0}]},
        "arm": {"translate": [{"time": 0, "x": 40, "y": 0}]})";
    const auto turned = posed_arm(chain_rig(
        R"("ik": [{"name": "reach", "bones": ["arm"], "target": "goal", "mix": 1}])", moved));
    suite.expect_near(turned.world_x, 50.0, "x of the arm that IK turns");
    expect_direction(suite, turned, 90.0, "the arm at (50, 0) should point up at the goal");

    const auto carried = posed_arm(chain_rig(
        R"("transform": [{"name": "carry", "source": "goal", "bones": ["arm"],
             "rotateMix": 0, "translateMix": 1, "scaleMix": 0, "shearMix": 0}])",
        moved));
    suite.expect_near(carried.world_x, 50.0, "x of the arm that stays on the goal");
    suite.expect_near(carried.world_y, 80.0, "y of the arm that stays on the goal");
}

void order_decides_what_a_constraint_sees(TestSuite& suite) {
    const auto carried = [&](const char* reach_order, const char* carry_order) {
        return posed_arm(chain_rig(
            std::string(R"("ik": [{"name": "reach", "bones": ["arm"], "target": "mark")") +
                reach_order +
                R"(}], "transform": [{"name": "carry", "source": "goal", "bones": ["mark"],
                     "rotateMix": 0, "translateMix": 1, "scaleMix": 0, "shearMix": 0)" +
                carry_order + "}]",
            ""));
    };
    const std::string moved = "the arm should point at the mark on the goal";
    expect_direction(suite, carried("", ""), 90.0, moved);
    expect_direction(suite, carried(R"(, "order": 2)", R"(, "order": 1)"), 90.0, moved);
    expect_direction(
        suite, carried(R"(, "order": 3)", R"(, "order": 3)"), 90.0, moved + " with equal orders");
    const std::string unmoved = "the arm should point at the mark before it moves";
    expect_direction(suite, carried("", R"(, "order": 1)"), -135.0, unmoved);
    expect_direction(suite, carried(R"(, "order": -1)", ""), -135.0, unmoved);

    const auto turned = [&](const char* reach_order) {
        return posed_arm(chain_rig(
            std::string(R"("ik": [{"name": "reach", "bones": ["arm"], "target": "goal")") +
                reach_order +
                R"(}], "path": [{"name": "turn", "slot": "guide", "bones": ["base"],
                     "position": 0.5, "spacing": 0, "rotateMix": 1, "translateMix": 0,
                     "order": 4}])",
            R"("aim": {"rotate": [{"time": 0, "angle": 90}]})"));
    };
    expect_direction(
        suite,
        turned(R"(, "order": 4)"),
        std::atan2(30.0, 50.0) * 180.0 / kPi,
        "with equal orders the path turns the parent first");
    expect_direction(suite, turned(""), 180.0, "the path should turn the arm that IK has turned");
    expect_direction(
        suite,
        posed_arm(chain_rig(
            R"("transform": [{"name": "copy", "source": "base", "bones": ["arm"], "rotateMix": 1}],
               "path": [{"name": "turn", "slot": "guide", "bones": ["base"], "position": 0.5,
                 "spacing": 0, "rotateMix": 1, "translateMix": 0}])",
            R"("aim": {"rotate": [{"time": 0, "angle": 90}]})")),
        180.0,
        "the arm should copy the rotation that the path gave its parent");

    const auto refused = [&](const std::string& member, const std::string& path) {
        const auto result = marrow::runtime::load_skeleton_data(chain_rig(
            R"("transform": [{"name": "carry", "source": "goal", "bones": ["mark"], )" + member +
                "}]",
            ""));
        suite.expect(
            !result && result.error->message.find(path) != std::string::npos,
            member + " should be refused at " + path);
    };
    refused(R"("order": 1.5)", "$.transform[0].order");
    refused(R"("space": "global")", "$.transform[0].space");
}

/// Random numbers that are the same on every machine.
class Random {
public:
    explicit Random(std::uint32_t seed) : engine_(seed) {}

    double between(double low, double high) {
        return low + (high - low) * (static_cast<double>(engine_()) / 4294967296.0);
    }
    std::size_t index(std::size_t count) { return engine_() % count; }
    bool chance(double share) { return between(0.0, 1.0) < share; }

private:
    std::mt19937 engine_;
};

constexpr marrow::runtime::BoneInherit kInheritModes[] = {
    marrow::runtime::BoneInherit::Normal,
    marrow::runtime::BoneInherit::OnlyTranslation,
    marrow::runtime::BoneInherit::NoRotationOrReflection,
    marrow::runtime::BoneInherit::NoScale,
    marrow::runtime::BoneInherit::NoScaleOrReflection,
};
constexpr const char* kInheritNames[] = {
    "normal", "onlyTranslation", "noRotationOrReflection", "noScale", "noScaleOrReflection"};

/// Turned any way, sheared, and mirrored now and then.
marrow::runtime::BoneTransform random_pose(Random* random) {
    const auto scale = [&]() {
        return random->between(0.7, 1.4) * (random->chance(0.25) ? -1.0 : 1.0);
    };
    marrow::runtime::BoneTransform pose;
    pose.x = static_cast<float>(random->between(-60.0, 60.0));
    pose.y = static_cast<float>(random->between(-60.0, 60.0));
    pose.rotation = static_cast<float>(random->between(-180.0, 180.0));
    pose.scale_x = static_cast<float>(scale());
    pose.scale_y = static_cast<float>(scale());
    pose.shear_x = static_cast<float>(random->between(-15.0, 15.0));
    pose.shear_y = static_cast<float>(random->between(-15.0, 15.0));
    return pose;
}

/// The way from one angle to another as Spine counts it: one turn less when it is longer than half
/// a turn, however many turns it has.
double turn_to(double from, double to) {
    const double way = to - from;
    return way > kPi ? way - 2.0 * kPi : way < -kPi ? way + 2.0 * kPi : way;
}

/// Spine's rule for one bone, in world axes; see "Transform constraints" in format-spec.md.
marrow::runtime::BoneWorldTransform followed_in_world(
    const marrow::runtime::BoneWorldTransform& bone,
    const marrow::runtime::BoneWorldTransform& source,
    const marrow::runtime::TransformConstraintData& constraint) {
    const auto angle = [](double x, double y) { return std::atan2(y, x); };
    const auto length = [](double x, double y) { return std::hypot(x, y); };
    const double source_x = angle(source.a, source.c);
    const double source_y = angle(source.b, source.d);
    const double degree =
        (source.a * source.d - source.b * source.c > 0.0F ? kPi : -kPi) / 180.0;
    double x_angle = angle(bone.a, bone.c);
    double y_angle = angle(bone.b, bone.d);
    double x_length = length(bone.a, bone.c);
    double y_length = length(bone.b, bone.d);

    const double turn =
        turn_to(x_angle, source_x + constraint.offsets.rotation * degree) * constraint.rotate_mix;
    x_angle = std::remainder(x_angle + turn, 2.0 * kPi);
    y_angle = std::remainder(y_angle + turn, 2.0 * kPi);
    x_length += (length(source.a, source.c) + constraint.offsets.scale_x - x_length) *
        constraint.scale_mix;
    y_length += (length(source.b, source.d) + constraint.offsets.scale_y - y_length) *
        constraint.scale_mix;
    y_angle += (turn_to(y_angle - x_angle, source_y - source_x) +
                constraint.offsets.shear_y * degree) *
        constraint.shear_mix;

    const double goal_x =
        source.a * constraint.offsets.x + source.b * constraint.offsets.y + source.world_x;
    const double goal_y =
        source.c * constraint.offsets.x + source.d * constraint.offsets.y + source.world_y;
    marrow::runtime::BoneWorldTransform world;
    world.a = static_cast<float>(std::cos(x_angle) * x_length);
    world.b = static_cast<float>(std::cos(y_angle) * y_length);
    world.c = static_cast<float>(std::sin(x_angle) * x_length);
    world.d = static_cast<float>(std::sin(y_angle) * y_length);
    world.world_x = static_cast<float>(
        bone.world_x + (goal_x - bone.world_x) * constraint.translate_mix);
    world.world_y = static_cast<float>(
        bone.world_y + (goal_y - bone.world_y) * constraint.translate_mix);
    return world;
}

/// How far two world transforms are apart: the origins, and the axes at 100 units from them.
double distance(
    const marrow::runtime::BoneWorldTransform& left,
    const marrow::runtime::BoneWorldTransform& right) {
    const auto length = [](double x, double y) { return std::hypot(x, y); };
    return std::max(
        {length(left.world_x - right.world_x, left.world_y - right.world_y),
         100.0 * length(left.a - right.a, left.c - right.c),
         100.0 * length(left.b - right.b, left.d - right.d)});
}

/// `follow` moves some of `parent`, its child `bone` and its grandchild `tip`, or the root.
json::Document followed_rig(const std::string& constraint) {
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "followed", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "above", "parent": "root"},
    {"name": "parent", "parent": "above"},
    {"name": "bone", "parent": "parent"},
    {"name": "tip", "parent": "bone"},
    {"name": "holder", "parent": "root"},
    {"name": "source", "parent": "holder"}
  ],
  "slots": [{"name": "slot", "bone": "bone", "attachment": ""}],
  )json" + constraint + R"json(
  "skins": {"default": {}},
  "animations": {"idle": {}}
})json");
}

constexpr std::pair<double, double> kSkeletonScales[] = {
    {1.0, 1.0}, {-1.0, 1.0}, {1.0, -1.0}, {0.5, 0.5}, {-2.0, -2.0}, {1.5, 0.75}};

void a_world_constraint_follows_its_rule(TestSuite& suite) {
    Random random(20261226);
    const SkeletonDataPtr free_data = load(followed_rig(""));
    const auto farthest = [&](marrow::runtime::BoneInherit inherit, bool root) {
        double worst = 0.0;
        for (int round = 0; round < 120; ++round) {
            std::vector<std::string> bones{root ? "root" : "bone"};
            if (!root) {
                for (const char* other : {"parent", "tip"}) {
                    if (random.chance(0.3)) {
                        bones.insert(bones.begin() + random.index(bones.size() + 1), other);
                    }
                }
            }
            std::ostringstream text;
            text << R"("transform": [{"name": "follow", "space": "world", "source": "source",
                "bones": [)";
            for (std::size_t index = 0; index < bones.size(); ++index) {
                text << (index == 0 ? "\"" : ", \"") << bones[index] << '"';
            }
            text << ']';
            for (const char* mix : {"rotateMix", "translateMix", "scaleMix", "shearMix"}) {
                text << ", \"" << mix << "\": "
                     << (random.chance(0.3) ? double(random.index(2)) : random.between(0.0, 1.0));
            }
            text << R"(, "offset": {"rotation": )" << random.between(-170.0, 170.0)
                 << R"(, "x": )" << random.between(-30.0, 30.0) << R"(, "y": )"
                 << random.between(-30.0, 30.0) << R"(, "scaleX": )" << random.between(0.0, 0.3)
                 << R"(, "scaleY": )" << random.between(0.0, 0.3) << R"(, "shearY": )"
                 << random.between(-15.0, 15.0) << "}}],";

            const SkeletonDataPtr data = load(followed_rig(text.str()));
            Skeleton skeleton(data);
            Skeleton unmoved(free_data);
            const auto& [scale_x, scale_y] =
                kSkeletonScales[random.index(std::size(kSkeletonScales))];
            for (Skeleton* posed : {&skeleton, &unmoved}) {
                posed->set_scale(scale_x, scale_y);
            }
            for (std::size_t index = 0; index < data->bones().size(); ++index) {
                skeleton.bone_poses()[index].local_pose = random_pose(&random);
                if (data->bones()[index].name == "bone") {
                    skeleton.bone_poses()[index].inherit = inherit;
                }
            }
            unmoved.bone_poses() = skeleton.bone_poses();
            skeleton.update_world_transforms();
            unmoved.update_world_transforms();

            const auto world = skeleton.bone_world_transforms().materialize();
            const auto before = unmoved.bone_world_transforms().materialize();
            const auto& source = before[data->find_bone_index("source").value()];
            for (const std::string& name : bones) {
                const std::size_t index = data->find_bone_index(name).value();
                const auto wanted = followed_in_world(
                    before[index], source, data->transform_constraints().front());
                worst = std::max(worst, distance(world[index], wanted));
            }
        }
        return worst;
    };
    for (std::size_t mode = 0; mode < std::size(kInheritModes); ++mode) {
        suite.expect_near(
            farthest(kInheritModes[mode], false),
            0.0,
            std::string("the farthest bone that inherits ") + kInheritNames[mode],
            0.02);
    }
    suite.expect_near(
        farthest(marrow::runtime::BoneInherit::Normal, true), 0.0, "the farthest root", 0.02);
}

void a_mix_takes_its_part_after_one_turn(TestSuite& suite) {
    // The angles of the axes of `tip`, in degrees.
    const auto expect_axes = [&](std::string_view arm,
                                 std::string_view tip,
                                 const std::string& constraints,
                                 double x_axis,
                                 double y_axis,
                                 const std::string& what) {
        std::ostringstream text;
        text << R"json({
          "marrow": "1.0", "version": 1,
          "skeleton": {"name": "turned", "width": 1, "height": 1},
          "bones": [{"name": "root"},
                    {"name": "arm", "parent": "root", "length": 100)json" << arm << R"json(},
                    {"name": "tip", "parent": "arm", "x": 100, "length": 100)json" << tip << R"json(},
                    {"name": "right", "parent": "root", "x": 1000},
                    {"name": "up", "parent": "root", "x": 100, "y": 1000},
                    {"name": "corner", "parent": "root", "x": 100, "y": 100},
                    {"name": "source", "parent": "root", "rotation": 170, "shearY": -10}],
          "slots": [{"name": "slot", "bone": "root", "attachment": ""}],
          "skins": {"default": {}}, "animations": {"idle": {}},
          )json" << constraints << '}';
        Skeleton skeleton(load(parse(text.str())));
        skeleton.set_to_setup_pose();
        skeleton.update_world_transforms();
        const auto& world = skeleton.bone_world_transforms()[2];
        const auto miss = [](double angle, double expected) {
            return std::abs(std::remainder(angle * 180.0 / kPi - expected, 360.0));
        };
        suite.expect(
            miss(std::atan2(world.c, world.a), x_axis) < 0.001 &&
                miss(std::atan2(world.d, world.b), y_axis) < 0.001,
            what);
    };

    // 760 degrees to 0: one turn off -760 leaves -400, half of it is -200.
    expect_axes(
        "",
        R"(, "rotation": 760)",
        R"("ik": [{"name": "aim", "target": "right", "bones": ["tip"], "mix": 0.5}])",
        200.0, 290.0, "IK of one bone should take off one turn");
    // The first leaves 720, not 0. One turn off the way to 90 leaves -270, half of it is -135.
    expect_axes(
        "",
        R"(, "rotation": 760)",
        R"("ik": [{"name": "first", "target": "right", "bones": ["tip"], "mix": 0.1},
                  {"name": "second", "target": "up", "bones": ["tip"], "mix": 0.5}])",
        225.0, 315.0, "a later IK should see all turns of the bone");
    // The solution is 0 and 90: the arm comes to 560 = 200, the tip to 605 = 245 from there.
    expect_axes(
        R"(, "rotation": 760)",
        R"(, "rotation": 760)",
        R"("ik": [{"name": "reach", "target": "corner", "bones": ["arm", "tip"], "mix": 0.5}])",
        85.0, 175.0, "IK of two bones should take off one turn");
    // From -170 to 170 + 300: one turn off 640 leaves 280, half of it is 140.
    expect_axes(
        "",
        R"(, "rotation": -170)",
        R"("transform": [{"name": "follow", "space": "world", "source": "source",
            "bones": ["tip"], "rotateMix": 0.5, "offset": {"rotation": 300}}])",
        -30.0, 60.0, "the rotation of a world constraint should take off one turn");
    // The axes are 270 apart, those of the source -280: one turn off -550 leaves -190.
    expect_axes(
        "",
        R"(, "rotation": -170, "scaleY": -1)",
        R"("transform": [{"name": "follow", "space": "world", "source": "source",
            "bones": ["tip"], "shearMix": 0.5}])",
        -170.0, 5.0, "the shear of a world constraint should take off one turn");
    // Marrow's own rule goes the short way: 760 is 40, and half of the way to 170 is 65.
    expect_axes(
        "",
        R"(, "rotation": 760)",
        R"("transform": [{"name": "follow", "source": "source", "bones": ["tip"],
            "rotateMix": 0.5}])",
        105.0, 195.0, "Marrow's own rule should take the short way");
}

/// A parent with a scale of 0 leaves no place to go.
void a_world_constraint_leaves_bones_without_room(TestSuite& suite) {
    const SkeletonDataPtr data = load(followed_rig(
        R"("transform": [{"name": "follow", "space": "world", "source": "source",
            "bones": ["bone"], "rotateMix": 1, "translateMix": 1, "scaleMix": 1,
            "shearMix": 1}],)"));
    const std::size_t parent = data->find_bone_index("parent").value();
    const std::size_t bone = data->find_bone_index("bone").value();
    const std::size_t source = data->find_bone_index("source").value();
    Skeleton skeleton(data);
    skeleton.bone_poses()[parent].local_pose.x = 30.0F;
    skeleton.bone_poses()[bone].local_pose.x = 10.0F;
    skeleton.bone_poses()[source].local_pose.x = 70.0F;
    for (const auto inherit : kInheritModes) {
        skeleton.bone_poses()[bone].inherit = inherit;
        skeleton.bone_poses()[parent].local_pose.scale_x = 0.0F;
        skeleton.update_world_transforms();
        suite.expect_near(
            skeleton.bone_world_transforms().materialize()[bone].world_x,
            30.0,
            "x of a bone under a flat parent");
        skeleton.bone_poses()[parent].local_pose.scale_x = 1.0F;
        skeleton.update_world_transforms();
        suite.expect_near(
            skeleton.bone_world_transforms().materialize()[bone].world_x,
            70.0,
            "x of the bone when its parent is back");
    }
}

/// The skeleton's scale stretches or mirrors the posed bones as a whole.
void a_skeleton_scale_applies_to_every_inherit_mode(TestSuite& suite) {
    Random random(7);
    const SkeletonDataPtr data = load(followed_rig(""));
    for (std::size_t mode = 0; mode < std::size(kInheritModes); ++mode) {
        double worst = 0.0;
        for (const auto& [scale_x, scale_y] : kSkeletonScales) {
            for (int round = 0; round < 10; ++round) {
                Skeleton plain(data);
                for (auto& pose : plain.bone_poses()) {
                    pose.local_pose = random_pose(&random);
                }
                plain.bone_poses()[data->find_bone_index("bone").value()].inherit =
                    kInheritModes[mode];
                Skeleton scaled(data);
                scaled.bone_poses() = plain.bone_poses();
                scaled.set_scale(scale_x, scale_y);
                plain.update_world_transforms();
                scaled.update_world_transforms();
                const auto got = scaled.bone_world_transforms().materialize();
                auto wanted = plain.bone_world_transforms().materialize();
                for (std::size_t index = 0; index < got.size(); ++index) {
                    for (float* x : {&wanted[index].a, &wanted[index].b, &wanted[index].world_x}) {
                        *x *= static_cast<float>(scale_x);
                    }
                    for (float* y : {&wanted[index].c, &wanted[index].d, &wanted[index].world_y}) {
                        *y *= static_cast<float>(scale_y);
                    }
                    worst = std::max(worst, distance(got[index], wanted[index]));
                }
            }
        }
        suite.expect_near(
            worst, 0.0, std::string("the farthest bone with ") + kInheritNames[mode], 0.001);
    }
}

/// Constraints keep their results while nothing that they read has changed. Random rigs with all
/// kinds in any order, of which one or two bones move at a time, must be posed like new ones.
void kept_results_equal_a_new_solve(TestSuite& suite) {
    Random random(11);
    std::size_t kept = 0;
    double worst = 0.0;
    for (int rig = 0; rig < 60; ++rig) {
        const auto order = [&]() {
            return R"(, "order": )" + std::to_string(random.index(4)) + "}";
        };
        const auto mix = [&]() { return std::to_string(random.between(0.2, 1.0)); };
        const auto follow = [&](const char* name, const char* source, const char* bones) {
            return std::string(R"({"name": ")") + name + R"(", "source": ")" + source +
                R"(", "bones": [)" + bones + R"(], "space": ")" +
                (random.chance(0.6) ? "world" : "local") + R"(", "rotateMix": )" + mix() +
                R"(, "translateMix": )" + mix() + R"(, "scaleMix": )" + mix() +
                R"(, "shearMix": )" + mix() + R"(, "offset": {"x": 5, "rotation": 20})" + order();
        };
        const auto reach = [&](const char* name, const char* target, const char* bones) {
            return std::string(R"({"name": ")") + name + R"(", "target": ")" + target +
                R"(", "bones": [)" + bones + R"(], "mix": )" + mix() + order();
        };
        const SkeletonDataPtr data = load(parse(
            R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "kept", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "a", "parent": "root", "length": 40},
    {"name": "b", "parent": "a", "length": 40},
    {"name": "c", "parent": "b", "length": 40},
    {"name": "d", "parent": "c", "length": 40},
    {"name": "e", "parent": "root"},
    {"name": "f", "parent": "e"},
    {"name": "g", "parent": "f"},
    {"name": "h", "parent": "a"}
  ],
  "slots": [{"name": "guide", "bone": "h", "attachment": "guide"}],
  "path": [)json" +
            std::string(R"({"name": "p", "slot": "guide", "bones": ["f", "g"], "position": 0.3,
                "spacing": 20, "rotateMix": )") +
            mix() + R"(, "translateMix": )" + mix() + order() + R"json(],
  "transform": [)json" +
            follow("t1", "g", R"("b", "d")") + ", " + follow("t2", "c", R"("e")") +
            R"json(],
  "ik": [)json" +
            reach("i1", "g", R"("b", "c")") + ", " + reach("i2", "e", R"("d")") + ", " +
            reach("i3", "d", R"("h")") + R"json(],
  "skins": {"default": {"guide": {
    "attachment": "guide", "type": "path", "points": [0, 0, 33, 20, 66, -20, 100, 0]}}},
  "animations": {"idle": {}}
})json"));
        Skeleton skeleton(data);
        for (auto& pose : skeleton.bone_poses()) {
            pose.local_pose = random_pose(&random);
        }
        for (int step = 0; step < 20; ++step) {
            for (std::size_t change = random.index(3); change > 0; --change) {
                auto& pose = skeleton.bone_poses()[random.index(data->bones().size())];
                pose.local_pose = random_pose(&random);
                pose.inherit = kInheritModes[random.index(std::size(kInheritModes))];
            }
            marrow::runtime::WorldTransformTimingBreakdown timing;
            skeleton.update_world_transforms(marrow::runtime::PhysicsMode::Pose, &timing);
            kept += timing.skipped_ik_constraints + timing.skipped_transform_constraints;

            Skeleton fresh(data);
            fresh.bone_poses() = skeleton.bone_poses();
            fresh.update_world_transforms();
            const auto got = skeleton.bone_world_transforms().materialize();
            const auto wanted = fresh.bone_world_transforms().materialize();
            for (std::size_t index = 0; index < got.size(); ++index) {
                worst = std::max(worst, distance(got[index], wanted[index]));
            }
        }
    }
    suite.expect(kept > 1000, "results should be kept, but only " + std::to_string(kept) + " were");
    suite.expect_near(worst, 0.0, "the farthest bone", 0.001);
}

// --- Constraint keys

/// `reach` turns `arm` towards `goal`, by 90 degrees times its mix, and `point` turns `hand`, the
/// child of `arm`, towards `mark`. `carry` raises `box` by 100 times its translate mix.
json::Document keyed_rig(std::string_view animations) {
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "keyed", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "goal", "parent": "root", "y": 100},
    {"name": "mark", "parent": "root", "x": 200, "y": 30},
    {"name": "arm", "parent": "root", "length": 50},
    {"name": "hand", "parent": "arm", "x": 50, "length": 10},
    {"name": "box", "parent": "root"}
  ],
  "slots": [{"name": "slot", "bone": "arm", "attachment": ""}],
  "ik": [
    {"name": "reach", "bones": ["arm"], "target": "goal", "mix": 0.5},
    {"name": "point", "bones": ["hand"], "target": "mark"}
  ],
  "transform": [{"name": "carry", "source": "goal", "bones": ["box"],
    "rotateMix": 0, "translateMix": 0.25, "scaleMix": 0, "shearMix": 0}],
  "skins": {"default": {}},
  "animations": {)json" + std::string(animations) + "}}");
}

/// The bones of `keyed_rig` as they are posed now.
struct KeyedPose {
    double reach_mix{0.0};
    double carry_mix{0.0};
    double arm_length{0.0};
    double hand_error{0.0};
};

KeyedPose keyed_pose(Skeleton* skeleton) {
    skeleton->update_world_transforms();
    const auto world = skeleton->bone_world_transforms().materialize();
    const auto bone = [&](std::string_view name) {
        return world[skeleton->data()->find_bone_index(name).value()];
    };
    const auto angle = [](double y, double x) { return std::atan2(y, x) * 180.0 / kPi; };
    const auto arm = bone("arm");
    const auto hand = bone("hand");
    return {
        angle(arm.c, arm.a) / 90.0,
        bone("box").world_y / 100.0,
        std::hypot(arm.a, arm.c) * 50.0,
        angle(hand.c, hand.a) - angle(30.0 - hand.world_y, 200.0 - hand.world_x)};
}

void expect_mixes(
    TestSuite& suite,
    Skeleton* skeleton,
    double reach_mix,
    double carry_mix,
    const std::string& when) {
    const KeyedPose pose = keyed_pose(skeleton);
    suite.expect_near(pose.reach_mix, reach_mix, "the mix of the IK constraint " + when, 1e-5);
    suite.expect_near(
        pose.carry_mix, carry_mix, "the mix of the transform constraint " + when, 1e-5);
    suite.expect_near(pose.hand_error, 0.0, "the hand should point at the mark " + when);
}

void constraint_keys_belong_to_one_instance(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(R"json(
        "move": {
          "ik": {"reach": [{"time": 0, "mix": 0}, {"time": 1, "mix": 1, "stretch": true}]},
          "transform": {"carry": [{"time": 0, "translateMix": 0}, {"time": 1, "translateMix": 1}]}
        },
        "partial": {
          "ik": {"reach": [{"time": 0, "softness": 1}]},
          "transform": {"carry": [{"time": 0, "rotateMix": 0}]}
        },
        "plain": {})json"));
    Skeleton animated(data);
    Skeleton other(data);
    expect_mixes(suite, &animated, 0.5, 0.25, "in the setup pose");

    animated.apply_animation(*data->find_animation("move"), 0.75);
    expect_mixes(suite, &animated, 0.75, 0.75, "at 0.75 s");
    suite.expect_near(keyed_pose(&animated).arm_length, 50.0, "a flag waits for its key");
    expect_mixes(suite, &other, 0.5, 0.25, "of another instance");

    animated.apply_animation(*data->find_animation("move"), 1.0);
    expect_mixes(suite, &animated, 1.0, 1.0, "at 1 s");
    suite.expect_near(keyed_pose(&animated).arm_length, 100.0, "the arm should stretch");

    animated.apply_animation(*data->find_animation("partial"), 0.0);
    expect_mixes(suite, &animated, 0.5, 0.25, "of keys that leave it out");

    animated.apply_animation(*data->find_animation("move"), 0.0);
    expect_mixes(suite, &animated, 0.0, 0.0, "at 0 s");
    animated.set_to_setup_pose();
    expect_mixes(suite, &animated, 0.5, 0.25, "after a return to the setup pose");

    animated.apply_animation(*data->find_animation("move"), 0.0);
    animated.apply_animation(*data->find_animation("plain"), 0.0);
    expect_mixes(suite, &animated, 0.5, 0.25, "of an animation without keys for it");
}

void constraint_keys_are_checked(TestSuite& suite) {
    const auto expect_refused = [&](std::string_view tracks,
                                    std::string_view path,
                                    std::string_view message) {
        const auto result = marrow::runtime::load_skeleton_data(
            keyed_rig(R"("move": {)" + std::string(tracks) + "}"));
        suite.expect(
            !result && result.error->message.find(path) != std::string::npos &&
                result.error->message.find(message) != std::string::npos,
            std::string(tracks) + " should be refused" +
                (result ? std::string() : ", got: " + result.error->message));
    };
    expect_refused(
        R"("ik": {"lost": [{"time": 0}]})",
        "$.animations.move.ik.lost",
        "unknown ik constraint 'lost'");
    expect_refused(
        R"("transform": {"reach": [{"time": 0}]})",
        "$.animations.move.transform.reach",
        "unknown transform constraint 'reach'");
    expect_refused(
        R"("ik": {"reach": []})", "$.animations.move.ik.reach", "at least one keyframe");
    expect_refused(
        R"("ik": {"reach": [{"time": 1}, {"time": 1}]})",
        "$.animations.move.ik.reach[1]",
        "strictly increasing");
    expect_refused(
        R"("ik": {"reach": [{"time": 0, "mix": 1.5}]})",
        "$.animations.move.ik.reach[0].mix",
        "[0, 1]");
}

/// Nothing but the values of the constraints differs between two poses.
void constraint_keys_alone_move_the_bones(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(R"json(
        "move": {
          "ik": {"reach": [{"time": 0, "mix": 1}, {"time": 1, "mix": 0}]},
          "transform": {"carry": [{"time": 0, "translateMix": 1}, {"time": 1, "translateMix": 0}]}
        })json"));
    Skeleton skeleton(data);
    for (const double time : {0.0, 0.25, 1.0, 1.0, 0.5, 0.0}) {
        skeleton.apply_animation(*data->find_animation("move"), time);
        expect_mixes(suite, &skeleton, 1.0 - time, 1.0 - time, "at " + std::to_string(time) + " s");
    }

    marrow::runtime::WorldTransformTimingBreakdown timing;
    skeleton.apply_animation(*data->find_animation("move"), 0.0);
    skeleton.update_world_transforms(marrow::runtime::PhysicsMode::Pose, &timing);
    suite.expect(
        timing.skipped_ik_constraints == 2U && timing.skipped_transform_constraints == 1U,
        "the same values should not cause new work");
}

constexpr std::string_view kMixedAnimations = R"json(
    "full": {
      "bones": {"mark": {"translate": [{"time": 0, "x": 200, "y": 30}, {"time": 4, "x": 200, "y": 30}]}},
      "ik": {"reach": [{"time": 0, "mix": 1, "stretch": true}]},
      "transform": {"carry": [{"time": 0, "translateMix": 1}]}
    },
    "none": {
      "ik": {"reach": [{"time": 0, "mix": 0}, {"time": 4, "mix": 0}]},
      "transform": {"carry": [{"time": 0, "translateMix": 0}]}
    },
    "plain": {
      "bones": {"mark": {"translate": [{"time": 0, "x": 200, "y": 30}, {"time": 4, "x": 200, "y": 30}]}}
    })json";

void animations_mix_constraint_keys(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(kMixedAnimations));
    const auto stretches = [](const Skeleton& skeleton) {
        return skeleton.ik_constraint_states().front().stretch;
    };
    const auto fade = [&](const char* from, const char* to, const auto& check) {
        Skeleton skeleton(data);
        AnimationState state(data);
        state.set_animation(0, from, true, 0.0);
        state.apply(skeleton);
        state.set_animation(0, to, true, 1.0);
        for (const double time : {0.25, 0.75, 1.25}) {
            state.update(time == 0.25 ? 0.25 : 0.5);
            state.apply(skeleton);
            check(&skeleton, time, "from " + std::string(from) + " to " + to + " after " +
                std::to_string(time) + " s");
        }
    };

    fade("full", "plain", [&](Skeleton* skeleton, double time, const std::string& when) {
        const double left = std::max(0.0, 1.0 - time);
        expect_mixes(suite, skeleton, 0.5 + 0.5 * left, 0.25 + 0.75 * left, when);
        suite.expect(
            stretches(*skeleton) == (time < 1.0), "stretch should end with the mix " + when);
    });
    fade("plain", "full", [&](Skeleton* skeleton, double time, const std::string& when) {
        const double shown = std::min(1.0, time);
        expect_mixes(suite, skeleton, 0.5 + 0.5 * shown, 0.25 + 0.75 * shown, when);
        suite.expect(
            stretches(*skeleton) == (time >= 1.0), "stretch should start after the mix " + when);
    });
    fade("full", "none", [&](Skeleton* skeleton, double time, const std::string& when) {
        const double left = std::max(0.0, 1.0 - time);
        expect_mixes(suite, skeleton, left, left, when);
        suite.expect(
            stretches(*skeleton) == (time < 1.0), "stretch should end with the mix " + when);
    });
}

void a_layer_mixes_constraint_keys(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(kMixedAnimations));
    const auto layered = [&](const char* base, double alpha, const char* only_bone = nullptr) {
        Skeleton skeleton(data);
        AnimationState state(data);
        state.set_animation(0, base, true, 0.0);
        const auto layer = state.set_animation(1, "full", true, 0.0);
        layer->alpha = alpha;
        if (only_bone != nullptr) {
            layer->bone_filter = {data->find_bone_index(only_bone).value()};
        }
        state.update(0.5);
        state.apply(skeleton);
        return skeleton;
    };

    Skeleton over_setup = layered("plain", 0.5);
    expect_mixes(suite, &over_setup, 0.75, 0.625, "of half a layer over the setup values");
    Skeleton over_keys = layered("none", 0.25);
    expect_mixes(suite, &over_keys, 0.25, 0.25, "of a quarter of a layer over keys");
    Skeleton filtered = layered("none", 1.0, "box");
    expect_mixes(suite, &filtered, 0.0, 1.0, "of a layer that holds only the box");
    suite.expect(
        !filtered.ik_constraint_states().front().stretch,
        "a layer without the arm should leave the flags of its constraint");
}

void setup_values_return_after_constraint_keys(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(kMixedAnimations));
    Skeleton skeleton(data);
    AnimationState state(data);
    const auto play_full = [&]() {
        state.set_animation(0, "full", true, 0.0);
        state.apply(skeleton);
        expect_mixes(suite, &skeleton, 1.0, 1.0, "while the animation plays");
    };
    const auto expect_setup = [&](const char* when) {
        state.apply(skeleton);
        expect_mixes(suite, &skeleton, 0.5, 0.25, when);
        suite.expect(
            skeleton.ik_constraint_states().front() ==
                data->ik_constraints().front().setup_state(),
            std::string("the flags should be those of the setup ") + when);
    };

    play_full();
    state.set_animation(0, "plain", true, 0.0);
    expect_setup("after another animation replaced it");

    play_full();
    state.clear_track(0);
    expect_setup("after its track was cleared");

    play_full();
    state.set_empty_animation(0, 0.5);
    state.update(0.75);
    expect_setup("after it faded out");
}

void an_interrupted_fade_keeps_constraint_values(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(kMixedAnimations));
    Skeleton skeleton(data);
    AnimationState state(data);
    state.set_animation(0, "full", true, 0.0);
    state.apply(skeleton);
    state.set_animation(0, "plain", true, 1.0);
    state.update(0.5);
    state.apply(skeleton);
    expect_mixes(suite, &skeleton, 0.75, 0.625, "in the middle of the first fade");

    state.set_animation(0, "none", true, 1.0);
    state.apply(skeleton);
    expect_mixes(suite, &skeleton, 0.75, 0.625, "at the start of the second fade");

    state.update(0.25);
    const marrow::runtime::AnimationStateSnapshot captured = state.capture_state();
    state.apply(skeleton);
    const KeyedPose pose = keyed_pose(&skeleton);
    suite.expect(
        pose.reach_mix < 0.75 && pose.reach_mix > 0.25 && pose.carry_mix < 0.625 &&
            pose.carry_mix > 0.25,
        "the second fade should go on from the first");

    Skeleton restored_skeleton(data);
    AnimationState restored(data);
    restored.restore_state(captured);
    restored.apply(restored_skeleton);
    expect_mixes(
        suite, &restored_skeleton, pose.reach_mix, pose.carry_mix, "of a restored animation state");
}

void skipped_updates_keep_constraint_values(TestSuite& suite) {
    const SkeletonDataPtr data = load(keyed_rig(R"json(
        "move": {
          "ik": {"reach": [{"time": 0, "mix": 0}, {"time": 4, "mix": 1}]},
          "transform": {"carry": [{"time": 0, "translateMix": 0}, {"time": 4, "translateMix": 1}]}
        })json"));
    Skeleton skeleton(data);
    skeleton.set_update_interval(2);
    AnimationState state(data);
    state.set_animation(0, "move", false, 0.0);
    update_instance(skeleton, state, 1.0);
    update_instance(skeleton, state, 1.0);
    suite.expect_near(
        skeleton.ik_constraint_states().front().mix, 0.5, "the predicted mix of the constraint");
    expect_mixes(suite, &skeleton, 0.5, 0.5, "between two full updates");
}

/// `tint` has the dark color 0.2, 0.4, 0.6 in its setup, `plain` has none.
json::Document tinted_rig(std::string_view animations, std::string_view light = "ffffffff") {
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "tinted", "width": 1, "height": 1},
  "bones": [{"name": "root"}, {"name": "goal", "parent": "root"}, {"name": "box", "parent": "root"}],
  "slots": [
    {"name": "tint", "bone": "root", "attachment": "", "dark": "336699",
     "color": ")json" + std::string(light) + R"json("},
    {"name": "plain", "bone": "root", "attachment": ""}
  ],
  "transform": [{"name": "carry", "source": "goal", "bones": ["box"], "translateMix": 0.25}],
  "skins": {"default": {}},
  "animations": {)json" + std::string(animations) + "}}");
}

void expect_dark(
    TestSuite& suite,
    const Skeleton& skeleton,
    const std::array<double, 3>& expected,
    const std::string& when) {
    const marrow::runtime::SlotState& slot = skeleton.slot_states().front();
    suite.expect(slot.dark_color.has_value(), "the slot should have a dark color " + when);
    const SlotColor dark = slot.dark_color.value_or(SlotColor{});
    suite.expect_near(dark.r, expected[0], "the red of the dark color " + when, 1e-5);
    suite.expect_near(dark.g, expected[1], "the green of the dark color " + when, 1e-5);
    suite.expect_near(dark.b, expected[2], "the blue of the dark color " + when, 1e-5);
    suite.expect(
        slot.color.r == 1.0F && slot.color.g == 1.0F && slot.color.b == 1.0F &&
            slot.color.a == 1.0F,
        "the light color should stay as it is " + when);
}

constexpr std::array<double, 3> kSetupDark{0.2, 0.4, 0.6};

void dark_color_keys_are_checked(TestSuite& suite) {
    const auto expect_refused = [&](std::string_view slot,
                                    std::string_view keys,
                                    std::string_view path,
                                    std::string_view message) {
        const std::string track = "\"" + std::string(slot) + "\": {\"dark\": " +
            std::string(keys) + "}";
        const auto result = marrow::runtime::load_skeleton_data(
            tinted_rig("\"move\": {\"slots\": {" + track + "}}"));
        suite.expect(
            !result && result.error->message.find(path) != std::string::npos &&
                result.error->message.find(message) != std::string::npos,
            track + " should be refused" +
                (result ? std::string() : ", got: " + result.error->message));
    };
    expect_refused(
        "plain",
        R"([{"time": 0, "r": 1, "g": 1, "b": 1}])",
        "$.animations.move.slots.plain.dark",
        "slot 'plain' has no dark color");
    expect_refused("tint", "[]", "$.animations.move.slots.tint.dark", "at least one keyframe");
    expect_refused(
        "tint",
        R"([{"time": 0, "r": 1, "g": 1}])",
        "$.animations.move.slots.tint.dark[0].b",
        "required");
    expect_refused(
        "tint",
        R"([{"time": 0, "r": 1, "g": 1.5, "b": 1}])",
        "$.animations.move.slots.tint.dark[0].g",
        "[0, 1]");
}

void dark_color_keys_belong_to_one_instance(TestSuite& suite) {
    const SkeletonDataPtr data = load(tinted_rig(R"json(
        "move": {"slots": {"tint": {"dark": [
          {"time": 0, "r": 0, "g": 0.5, "b": 1},
          {"time": 2, "r": 1, "g": 0.25, "b": 0},
          {"time": 3, "r": 0, "g": 0, "b": 0}]}}},
        "plain": {})json"));
    const AnimationData& move = *data->find_animation("move");
    suite.expect_near(move.duration(), 3.0, "the duration of dark color keys");
    Skeleton animated(data);
    Skeleton other(data);
    expect_dark(suite, animated, kSetupDark, "in the setup pose");

    animated.apply_animation(move, 2.5);
    expect_dark(suite, animated, {0.5, 0.125, 0.0}, "halfway between the last keys");
    expect_dark(suite, other, kSetupDark, "of another instance");
    animated.apply_animation(move, 1.0);
    expect_dark(suite, animated, {0.5, 0.375, 0.5}, "after a step back");

    const AnimationData copied(move);
    AnimationData assigned;
    assigned = move;
    for (const AnimationData* animation : {&copied, static_cast<const AnimationData*>(&assigned)}) {
        animated.set_to_setup_pose();
        animated.apply_animation(*animation, 1.0);
        expect_dark(suite, animated, {0.5, 0.375, 0.5}, "of a copy of the animation");
    }

    animated.apply_animation(*data->find_animation("plain"), 0.0);
    expect_dark(suite, animated, kSetupDark, "of an animation without keys for it");
    animated.apply_animation(move, 2.0);
    animated.set_to_setup_pose();
    expect_dark(suite, animated, kSetupDark, "after a return to the setup pose");
}

/// `red` keys the dark color with 1, 0, 0 and `none` keys it with 0, 0, 0.
constexpr std::string_view kDarkAnimations = R"json(
    "red": {"slots": {"tint": {"dark": [
      {"time": 0, "r": 1, "g": 0, "b": 0}, {"time": 4, "r": 1, "g": 0, "b": 0}]}}},
    "none": {"slots": {"tint": {"dark": [{"time": 0, "r": 0, "g": 0, "b": 0}]}}},
    "plain": {"slots": {"plain": {"color": [
      {"time": 0, "r": 1, "g": 1, "b": 1, "a": 1},
      {"time": 4, "r": 1, "g": 1, "b": 1, "a": 0}]}}})json";

/// The dark color `red` shows with this weight over the color below it.
std::array<double, 3> red_over(const std::array<double, 3>& below, double weight) {
    return {
        below[0] + (1.0 - below[0]) * weight,
        below[1] * (1.0 - weight),
        below[2] * (1.0 - weight)};
}

void animations_mix_dark_colors(TestSuite& suite) {
    const SkeletonDataPtr data = load(tinted_rig(kDarkAnimations));
    const auto fade = [&](const char* from, const char* to, const auto& expected) {
        Skeleton skeleton(data);
        AnimationState state(data);
        state.set_animation(0, from, true, 0.0);
        state.apply(skeleton);
        state.set_animation(0, to, true, 1.0);
        for (const double time : {0.25, 0.75, 1.25}) {
            state.update(time == 0.25 ? 0.25 : 0.5);
            state.apply(skeleton);
            expect_dark(
                suite,
                skeleton,
                expected(std::min(1.0, time)),
                "from " + std::string(from) + " to " + to + " after " + std::to_string(time) +
                    " s");
        }
    };
    fade("red", "plain", [](double shown) { return red_over(kSetupDark, 1.0 - shown); });
    fade("plain", "red", [](double shown) { return red_over(kSetupDark, shown); });
    fade("red", "none", [](double shown) { return red_over({0.0, 0.0, 0.0}, 1.0 - shown); });

    const auto layered = [&](const char* base, double alpha) {
        Skeleton skeleton(data);
        AnimationState state(data);
        state.set_animation(0, base, true, 0.0);
        state.set_animation(1, "red", true, 0.0)->alpha = alpha;
        state.update(0.5);
        state.apply(skeleton);
        return skeleton;
    };
    expect_dark(
        suite, layered("plain", 0.5), red_over(kSetupDark, 0.5), "of half a layer over the setup");
    expect_dark(
        suite,
        layered("none", 0.25),
        red_over({0.0, 0.0, 0.0}, 0.25),
        "of a quarter of a layer over keys");
}

void setup_dark_color_returns_after_keys(TestSuite& suite) {
    const SkeletonDataPtr data = load(tinted_rig(kDarkAnimations));
    Skeleton skeleton(data);
    AnimationState state(data);
    const auto play_red = [&]() {
        state.set_animation(0, "red", true, 0.0);
        state.apply(skeleton);
        expect_dark(suite, skeleton, {1.0, 0.0, 0.0}, "while the animation plays");
    };

    play_red();
    state.set_animation(0, "plain", true, 0.0);
    state.apply(skeleton);
    expect_dark(suite, skeleton, kSetupDark, "after another animation replaced it");

    play_red();
    state.clear_track(0);
    state.apply(skeleton);
    expect_dark(suite, skeleton, kSetupDark, "after its track was cleared");

    play_red();
    state.set_empty_animation(0, 0.5);
    state.update(0.75);
    state.apply(skeleton);
    expect_dark(suite, skeleton, kSetupDark, "after it faded out");
}

/// Random fades, layers and interruptions, played on three rigs: one with light and dark color
/// keys, one with the light keys alone and one that has the dark keys as light ones.
void dark_colors_mix_like_light_ones(TestSuite& suite) {
    struct Player {
        SkeletonDataPtr data;
        Skeleton skeleton;
        std::unique_ptr<AnimationState> state;

        explicit Player(const json::Document& rig)
            : data(load(rig)), skeleton(data), state(std::make_unique<AnimationState>(data)) {}

        const marrow::runtime::SlotState& tint() const { return skeleton.slot_states().front(); }
    };
    constexpr std::array<const char*, 4> kNames{"first", "second", "third", "fourth"};

    for (std::uint32_t seed = 0; seed < 60U; ++seed) {
        Random random(seed);
        const auto random_keys = [&]() {
            std::ostringstream keys;
            double time = random.chance(0.3) ? 0.25 : 0.0;
            const std::size_t count = 1U + random.index(3U);
            for (std::size_t index = 0; index < count; ++index) {
                keys << (index == 0U ? "" : ", ") << "{\"time\": " << time << ", \"r\": "
                     << random.between(0.0, 1.0) << ", \"g\": " << random.between(0.0, 1.0)
                     << ", \"b\": " << random.between(0.0, 1.0) << ", \"a\": 1, \"translateMix\": "
                     << random.between(0.0, 1.0) << '}';
                time += random.between(0.2, 1.0);
            }
            return "[" + keys.str() + "]";
        };
        std::string both;
        std::string light;
        std::string dark_as_light;
        for (const char* name : kNames) {
            const std::string light_keys = random.chance(0.6) ? random_keys() : std::string();
            const std::string dark_keys = random.chance(0.6) ? random_keys() : std::string();
            const std::string carry = random.chance(0.6)
                ? ", \"transform\": {\"carry\": " + random_keys() + "}"
                : std::string();
            const auto animation = [&](std::initializer_list<std::string> tracks) {
                std::string joined;
                for (const std::string& track : tracks) {
                    joined += (joined.empty() || track.empty() ? "" : ", ") + track;
                }
                return std::string(name == kNames.front() ? "" : ", ") + "\"" + name +
                    "\": {\"duration\": 2.5, \"slots\": {\"tint\": {" + joined + "}}" + carry + "}";
            };
            const auto track = [](const char* member, const std::string& keys) {
                return keys.empty() ? std::string() : "\"" + std::string(member) + "\": " + keys;
            };
            both += animation({track("color", light_keys), track("dark", dark_keys)});
            light += animation({track("color", light_keys)});
            dark_as_light += animation({track("color", dark_keys)});
        }
        std::array<Player, 3> players{
            Player(tinted_rig(both)),
            Player(tinted_rig(light)),
            Player(tinted_rig(dark_as_light, "336699ff"))};

        for (int step = 0; step < 24; ++step) {
            const std::string when =
                "in sequence " + std::to_string(seed) + ", step " + std::to_string(step);
            const std::size_t track_index = random.chance(0.3) ? 1U : 0U;
            const double mix = random.chance(0.2) ? 0.0 : random.between(0.2, 1.5);
            const double alpha = track_index == 0U ? 1.0 : random.between(0.1, 1.0);
            const double time = random.between(0.05, 0.5);
            const char* name = kNames[random.index(kNames.size())];
            const std::size_t action = random.index(8U);
            for (Player& player : players) {
                if (action < 3U) {
                    player.state->set_animation(track_index, name, true, mix)->alpha = alpha;
                } else if (action == 3U) {
                    player.state->set_empty_animation(track_index, mix);
                } else if (action == 4U) {
                    const auto captured = player.state->capture_state();
                    player.state = std::make_unique<AnimationState>(player.data);
                    player.state->restore_state(captured);
                }
                player.state->update(time);
                player.state->apply(player.skeleton);
            }
            const auto expect_color = [&](const SlotColor& actual,
                                          const SlotColor& expected,
                                          const char* what) {
                suite.expect(
                    std::abs(actual.r - expected.r) <= 1e-6F &&
                        std::abs(actual.g - expected.g) <= 1e-6F &&
                        std::abs(actual.b - expected.b) <= 1e-6F,
                    std::string(what) + when);
            };
            expect_color(
                players[0].tint().color,
                players[1].tint().color,
                "dark color keys should leave the light color ");
            expect_color(
                players[0].tint().dark_color.value(),
                players[2].tint().color,
                "the dark color should mix like a light color ");
            suite.expect_near(
                players[0].skeleton.transform_constraint_states().front().translate_mix,
                players[1].skeleton.transform_constraint_states().front().translate_mix,
                "the mix of the constraint " + when,
                1e-6);
        }
    }
}

void skipped_updates_keep_the_dark_color(TestSuite& suite) {
    const SkeletonDataPtr data = load(tinted_rig(R"json(
        "move": {"slots": {"tint": {"dark": [
          {"time": 0, "r": 0, "g": 0, "b": 0}, {"time": 4, "r": 1, "g": 1, "b": 1}]}}})json"));
    Skeleton skeleton(data);
    skeleton.set_update_interval(2);
    AnimationState state(data);
    state.set_animation(0, "move", false, 0.0);
    update_instance(skeleton, state, 1.0);
    update_instance(skeleton, state, 1.0);
    expect_dark(suite, skeleton, {0.5, 0.5, 0.5}, "between two full updates");
}

marrow::editor::ProjectData empty_project() {
    marrow::editor::ProjectData project;
    project.marrow_version = "1.0";
    project.runtime_assets.skeleton_path = "rig.mskl";
    project.runtime_assets.atlas_paths = {"rig.matl"};
    project.editor_metadata.name = "rig";
    return project;
}

/// The names of the constraints that `animation` keys, or an empty list.
std::vector<std::string> keyed_constraints(
    const json::Document& document,
    std::string_view animation,
    std::string_view kind) {
    std::vector<std::string> names;
    const json::Value* tracks = json::find_member(
        *json::find_member(*json::find_member(document.root, "animations"), animation), kind);
    if (tracks != nullptr) {
        for (const auto& track : tracks->as_object()) {
            names.push_back(track.first);
        }
    }
    return names;
}

void constraint_keys_follow_their_constraint(TestSuite& suite) {
    const json::Document base = keyed_rig(R"json(
        "both": {"ik": {"reach": [{"time": 0, "mix": 1}], "point": [{"time": 0, "mix": 0}]}},
        "one": {"ik": {"point": [{"time": 0, "mix": 0}]},
                "transform": {"carry": [{"time": 0, "translateMix": 1}]}})json");
    marrow::editor::ProjectData project = empty_project();
    using marrow::editor::ConstraintKind;
    using Names = std::vector<std::string>;
    const auto duplicate = [&](std::string_view from, std::string_view to) {
        const auto result = marrow::editor::duplicate_animation(&project, base, from, to);
        suite.expect(result.changed, "the animation should be duplicated: " + result.error);
    };
    const auto rename = [&](ConstraintKind kind, std::string_view from, std::string_view to) {
        const auto result = marrow::editor::rename_constraint(&project, base, kind, from, to);
        suite.expect(result.ok, "the constraint should be renamed: " + result.message);
    };
    const auto remove = [&](ConstraintKind kind, std::string_view name) {
        const auto result = marrow::editor::delete_constraint(&project, base, kind, name);
        suite.expect(result.ok, "the constraint should be deleted: " + result.message);
    };
    const auto built = [&](const char* when) {
        json::Document document = marrow::editor::build_project_runtime_document(project, base);
        const auto loaded = marrow::runtime::load_skeleton_data(document);
        suite.expect(
            static_cast<bool>(loaded),
            std::string("the project should load ") + when +
                (loaded ? std::string() : ": " + loaded.error->message));
        return document;
    };

    duplicate("both", "early copy");
    rename(ConstraintKind::Ik, "reach", "grab");
    rename(ConstraintKind::Transform, "carry", "lift");
    json::Document document = built("after two renames");
    for (const char* animation : {"both", "early copy"}) {
        suite.expect(
            keyed_constraints(document, animation, "ik") == Names{"grab", "point"},
            std::string("the track should have the new name in ") + animation);
    }
    suite.expect(
        keyed_constraints(document, "one", "transform") == Names{"lift"},
        "the track of the transform constraint should have the new name");

    // The name that the first constraint had goes to the second one.
    remove(ConstraintKind::Ik, "grab");
    rename(ConstraintKind::Ik, "point", "reach");
    duplicate("both", "late copy");
    remove(ConstraintKind::Transform, "lift");
    document = built("after the deletions");
    for (const char* animation : {"both", "early copy", "late copy", "one"}) {
        suite.expect(
            keyed_constraints(document, animation, "ik") == Names{"reach"},
            std::string("only the second constraint should have a track in ") + animation);
    }
    suite.expect(
        json::find_member(
            *json::find_member(*json::find_member(document.root, "animations"), "one"),
            "transform") == nullptr,
        "nothing should be left of the deleted constraint");
}

/// The editor shows neither `order` nor `space`; an edit of the mixes must not lose them.
void an_edited_constraint_keeps_order_and_space(TestSuite& suite) {
    json::Document base = keyed_rig(R"("idle": {})");
    const auto constraint = [](json::Document* document, const char* kind) -> json::Value& {
        return json::find_member(document->root, kind)->as_array().front();
    };
    constraint(&base, "ik").as_object().insert_or_assign("order", json::Value(3.0, {}));
    constraint(&base, "transform").as_object().insert_or_assign("order", json::Value(2.0, {}));
    constraint(&base, "transform")
        .as_object()
        .insert_or_assign("space", json::Value(std::string("world"), {}));

    marrow::editor::ProjectData project = empty_project();
    marrow::editor::IkConstraintEdit reach;
    reach.name = "reach";
    reach.bone_names = {"arm"};
    reach.target_bone_name = "goal";
    reach.mix = 0.75;
    project.ik_constraint_edits = {reach, reach};
    project.ik_constraint_edits.back().name = "made here";
    marrow::editor::TransformConstraintEdit carry;
    carry.name = "carry";
    carry.source_bone_name = "goal";
    carry.bone_names = {"box"};
    carry.translate_mix = 0.5;
    project.transform_constraint_edits = {carry};

    const SkeletonDataPtr data =
        load(marrow::editor::build_project_runtime_document(project, base));
    const auto& edited_ik = data->ik_constraints().front();
    suite.expect_near(edited_ik.mix, 0.75, "the edited mix of the IK constraint");
    suite.expect(edited_ik.order == 3, "the IK constraint should keep its order");
    const auto& edited_transform = data->transform_constraints().front();
    suite.expect_near(edited_transform.translate_mix, 0.5, "the edited translate mix");
    suite.expect(edited_transform.order == 2, "the transform constraint should keep its order");
    suite.expect(
        edited_transform.space == marrow::runtime::TransformConstraintSpace::World,
        "the transform constraint should stay in world space");
    suite.expect(
        data->ik_constraints().back().name == "made here" &&
            data->ik_constraints().back().order == 0,
        "a constraint that is made in the project has no order of its own");
}

/// The editor has no lane for the dark color, and its edits go beside it.
void a_color_edit_keeps_the_dark_keys(TestSuite& suite) {
    const json::Document base = tinted_rig(R"json(
        "fade": {"slots": {"tint": {
          "color": [{"time": 0, "r": 0, "g": 0, "b": 0, "a": 1}],
          "dark": [{"time": 0, "r": 0, "g": 0, "b": 0}, {"time": 2, "r": 1, "g": 1, "b": 1}]}}}
        )json");
    marrow::editor::ProjectData project = empty_project();
    auto* edit =
        marrow::editor::ensure_slot_color_timeline_edit(project, *load(base), "fade", "tint");
    edit->keyframes.front().color = {0.25F, 0.5F, 0.75F, 1.0F};
    const auto copied = marrow::editor::duplicate_animation(&project, base, "fade", "copy");
    suite.expect(copied.changed, "the animation should be duplicated: " + copied.error);

    const SkeletonDataPtr data =
        load(marrow::editor::build_project_runtime_document(project, base));
    Skeleton skeleton(data);
    for (const char* animation : {"fade", "copy"}) {
        skeleton.set_to_setup_pose();
        skeleton.apply_animation(*data->find_animation(animation), 1.0);
        const auto& tint = skeleton.slot_states().front();
        suite.expect_near(tint.color.g, 0.5, std::string("the edited green in ") + animation);
        suite.expect_near(
            tint.dark_color.value().g, 0.5, std::string("the dark green in ") + animation);
    }
}

/// The editor lists no keys of these tracks, so the counts are how an agent learns of them.
void the_description_counts_tracks_without_a_lane(TestSuite& suite) {
    const TemporaryDirectory directory("described");
    json::Document rig = tinted_rig(R"json(
        "all": {
          "slots": {"tint": {"dark": [
            {"time": 0, "r": 0, "g": 0, "b": 0}, {"time": 1, "r": 1, "g": 1, "b": 1}]}},
          "ik": {"reach": [{"time": 0, "mix": 0.5}], "point": [{"time": 0, "mix": 0.5}]},
          "transform": {"carry": [{"time": 0, "translateMix": 1}]}},
        "none": {"bones": {"box": {"rotate": [{"time": 0, "angle": 9}]}}})json");
    rig.root.as_object().emplace(
        "ik",
        parse(R"json([{"name": "reach", "bones": ["box"], "target": "goal"},
                      {"name": "point", "bones": ["goal"], "target": "box"}])json")
            .root);
    std::ofstream(directory / "rig.mskl") << json::serialize_compact(rig.root);
    fs::copy_file("assets/fixtures/player_idle.matl", directory / "rig.matl");
    marrow::editor::ProjectData project = empty_project();
    project.source_path = directory / "rig.marrow";
    suite.expect(
        static_cast<bool>(marrow::editor::save_project(project, project.source_path)),
        "the project should be saved");

    marrow::editor::EditorSession session;
    const auto opened = session.open(project.source_path);
    suite.expect(
        static_cast<bool>(opened),
        "the project should open" + (opened ? std::string() : ": " + opened.error->format()));
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{
        session, control, marrow::editor::AgentWritePolicy::Review};
    const auto expect_counts = [&](const char* animation, double dark, double ik, double transform) {
        json::Document command = parse(R"({"op": "timeline.describe", "args": {}})");
        json::find_member(command.root, "args")
            ->as_object()
            .emplace("animation", json::Value(std::string(animation), {}));
        const auto result = AgentCommandDispatcher::dispatch(context, command.root);
        suite.expect(result.ok, "the animation should be described: " + result.message);
        const auto expect_count = [&](const char* member, double expected) {
            const json::Value* count = json::find_member(result.scene_delta, member);
            suite.expect(
                count != nullptr && count->is_number() && count->as_number() == expected,
                std::string(animation) + " should have " + std::to_string(int(expected)) + " " +
                    member);
        };
        expect_count("slot_dark_color_timelines", dark);
        expect_count("ik_constraint_timelines", ik);
        expect_count("transform_constraint_timelines", transform);
    };
    expect_counts("all", 1.0, 2.0, 1.0);
    expect_counts("none", 0.0, 0.0, 0.0);
}

/// A lane that is kept in step with the loop moves its last key when the loop gets shorter. The
/// tracks that the editor does not show stay, so the loop cannot end before their last key.
void a_loop_covers_the_tracks_without_a_lane(TestSuite& suite) {
    for (const char* track : {
             R"("slots": {"tint": {"dark": [
                {"time": 0, "r": 0, "g": 0, "b": 0}, {"time": 1.5, "r": 1, "g": 1, "b": 1}]}})",
             R"("transform": {"carry": [{"time": 0}, {"time": 1.5, "translateMix": 1}]})"}) {
        const json::Document base = tinted_rig(
            R"("loop": {"duration": 2, "bones": {"box": {"rotate": [
                {"time": 0, "angle": 0}, {"time": 1, "angle": 9}, {"time": 2, "angle": 0}]}}, )" +
            std::string(track) + "}");
        const SkeletonDataPtr data = load(base);
        marrow::editor::ProjectData project = empty_project();
        marrow::editor::ensure_transform_timeline_edit(
            project,
            *data,
            "loop",
            "box",
            marrow::editor::TransformTimelineChannel::Rotate)
            ->loop_sync = true;
        suite.expect_near(
            marrow::editor::inferred_duration_excluding_loop_boundaries(
                project, *data, *data->find_animation("loop")),
            1.5,
            std::string("the shortest loop with ") + track);
    }
}

// --- Bone length

/// `arm` reaches to its child at (30, 40); `hand` has no child.
json::Document arm_rig(std::string_view arm_length, std::string_view hand_length) {
    const auto member = [](std::string_view length) {
        return length.empty() ? std::string() : R"(, "length": )" + std::string(length);
    };
    return parse(
        R"json({
  "marrow": "1.0", "version": 1,
  "skeleton": {"name": "length", "width": 1, "height": 1},
  "bones": [
    {"name": "root"},
    {"name": "arm", "parent": "root")json" +
        member(arm_length) + R"json(},
    {"name": "hand", "parent": "arm", "x": 30, "y": 40)json" +
        member(hand_length) + R"json(},
    {"name": "target", "parent": "root", "x": 10, "y": 60}
  ],
  "slots": [{"name": "slot", "bone": "arm", "attachment": ""}],
  "ik": [{"name": "reach", "bones": ["arm", "hand"], "target": "target", "mix": 1}],
  "skins": {"default": {}},
  "animations": {"idle": {}}
})json");
}

marrow::runtime::AttachmentVertex tip_of(const SkeletonData& data, std::string_view bone) {
    return data.bone_tip_local_vectors()[data.find_bone_index(bone).value()];
}

void bone_length_sets_the_tip(TestSuite& suite) {
    const auto arm_tip = [&](std::string_view length) {
        return tip_of(*load(arm_rig(length, "")), "arm");
    };
    suite.expect_near(arm_tip("50").x, 50.0, "the tip x with length 50");
    suite.expect_near(arm_tip("50").y, 0.0, "the tip y with length 50");
    for (const std::string_view length : {"", "0"}) {
        suite.expect_near(arm_tip(length).x, 30.0, "the tip x of the farthest child");
        suite.expect_near(arm_tip(length).y, 40.0, "the tip y of the farthest child");
    }

    for (const std::string_view length : {"-1", "1e39", "\"50\""}) {
        const auto result = marrow::runtime::load_skeleton_data(arm_rig(length, ""));
        suite.expect(
            !result &&
                result.error->message.find("$.bones[1].length") != std::string::npos,
            "length " + std::string(length) + " should be refused at $.bones[1].length");
    }
}

void ik_uses_the_length_of_the_last_bone(TestSuite& suite) {
    const SkeletonDataPtr data = load(arm_rig("", "25"));
    Skeleton skeleton(data);
    skeleton.update_world_transforms();
    const auto world =
        skeleton.bone_world_transforms().materialize()[data->find_bone_index("hand").value()];
    // Without the length the tip is 40 units off.
    suite.expect_near(world.world_x + 25.0 * world.a, 10.0, "the x of the hand's tip");
    suite.expect_near(world.world_y + 25.0 * world.c, 60.0, "the y of the hand's tip");
}

void bone_length_survives_export(TestSuite& suite) {
    const TemporaryDirectory directory("length");
    const auto expect_tip = [&](const fs::path& path, std::string_view bone, double length) {
        const auto result = marrow::runtime::load_skeleton_data(path);
        suite.expect(static_cast<bool>(result), path.filename().string() + " should load");
        if (result) {
            const std::string what = path.filename().string() + " tip ";
            suite.expect_near(tip_of(*result.skeleton_data, bone).x, length, what + "x");
            suite.expect_near(tip_of(*result.skeleton_data, bone).y, 0.0, what + "y");
        }
    };

    suite.expect(
        !marrow::runtime::write_skeleton_binary_document(
            arm_rig("50", ""), directory / "rig.mbin"),
        "the binary file should be written");
    expect_tip(directory / "rig.mbin", "arm", 50.0);

    const marrow::editor::ProjectData project = load_project_fixture();
    json::LoadResult base = json::load_document("assets/fixtures/player_idle.mskl");
    suite.expect(static_cast<bool>(base), "the fixture should load");
    for (json::Value& bone : json::find_member(base.document->root, "bones")->as_array()) {
        if (json::find_member(bone, "name")->as_string() == "ik_lower") {
            bone.as_object().insert_or_assign("length", json::Value(35.0, {}));
        }
    }
    marrow::editor::ProjectExportOptions options;
    options.skeleton_output_path = directory / "export.mskl";
    options.binary_output_path = directory / "export.mbin";
    const auto exported =
        marrow::editor::export_runtime_assets(project, *base.document, options);
    suite.expect(static_cast<bool>(exported), "the project should export");
    expect_tip(directory / "export.mskl", "ik_lower", 35.0);
    expect_tip(directory / "export.mbin", "ik_lower", 35.0);
}

// --- Binary file

/// Packed key times are 1/65535 of the animation apart: a jump at 0.15 would come early, one at
/// 0.25 late, and two keys that are 0.00001 s apart would meet.
void jumps_survive_the_binary_file(TestSuite& suite) {
    const TemporaryDirectory directory("jumps");
    const json::Document rig = parse(R"json({
      "marrow": "1.0", "version": 1,
      "skeleton": {"name": "jumps", "width": 1, "height": 1},
      "bones": [{"name": "root"}, {"name": "early"}, {"name": "late"}, {"name": "steep"}],
      "slots": [{"name": "slot", "bone": "root", "attachment": ""}], "skins": {"default": {}},
      "animations": {"jump": {"duration": 1, "bones": {
        "early": {
          "rotate": [{"time": 0, "angle": 0, "curve": "stepped"}, {"time": 0.15, "angle": 90}],
          "translate": [{"time": 0, "x": 0, "y": 0, "curve": "stepped"},
                        {"time": 0.15, "x": 100, "y": 0}]},
        "late": {
          "rotate": [{"time": 0, "angle": 0, "curve": "stepped"}, {"time": 0.25, "angle": 90}],
          "translate": [{"time": 0, "x": 0, "y": 0, "curve": "stepped"},
                        {"time": 0.25, "x": 100, "y": 0}]},
        "steep": {
          "rotate": [{"time": 0, "angle": 0}, {"time": 0.5, "angle": 10, "curve": "stepped"},
                     {"time": 0.50001, "angle": 90}, {"time": 1, "angle": 0}],
          "translate": [{"time": 0, "x": 0, "y": 0},
                        {"time": 0.5, "x": 10, "y": 0, "curve": "stepped"},
                        {"time": 0.50001, "x": 100, "y": 0}, {"time": 1, "x": 0, "y": 0}]}
      }}}
    })json");
    const auto error =
        marrow::runtime::write_skeleton_binary_document(rig, directory / "rig.mbin");
    suite.expect(
        !error, "the binary file should be written" + (error ? ": " + error->message : ""));
    const auto loaded = marrow::runtime::load_skeleton_data(directory / "rig.mbin");
    suite.expect(static_cast<bool>(loaded), "the binary file should load");
    if (error || !loaded) {
        return;
    }
    const auto comparison =
        marrow::runtime::compare_animation_roundtrip(*load(rig), *loaded.skeleton_data);
    suite.expect(static_cast<bool>(comparison), "the tracks should be the same");
    suite.expect(
        comparison.metrics.max_rotation_error_degrees <= 0.1,
        "the rotation should jump at the same time");
    suite.expect(
        comparison.metrics.max_translation_error_pixels <= 0.5,
        "the translation should jump at the same time");
}

// --- A curve for y

/// In the middle of its first second x of `mover` has gone 5/16 of its way and y 7/8. In the next
/// second x moves evenly and y waits. `jumper` holds a key for 0.00001 s, as an imported jump does.
json::Document two_curve_rig() {
    const std::string mover = R"json([
        {"time": 0, "x": 1, "y": 2, "curve": [0.25, 0, 0.75, 0.5], "curve_y": [0.4, 1, 0.6, 1]},
        {"time": 1, "x": 17, "y": 34, "curve": "linear", "curve_y": "stepped"},
        {"time": 2, "x": 1, "y": 2}])json";
    return parse(R"json({
      "marrow": "1.0", "version": 1,
      "skeleton": {"name": "curves", "width": 1, "height": 1},
      "bones": [{"name": "root"}, {"name": "mover"}, {"name": "jumper"}],
      "slots": [{"name": "slot", "bone": "root", "attachment": ""}], "skins": {"default": {}},
      "animations": {"move": {"duration": 2, "bones": {
        "mover": {"translate": )json" + mover + R"json(, "scale": )json" + mover +
        R"json(, "shear": )json" + mover + R"json(},
        "jumper": {"translate": [
          {"time": 0, "x": 0, "y": 0, "curve": [0.25, 0, 0.75, 0.5], "curve_y": [0.4, 1, 0.6, 1]},
          {"time": 0.5, "x": 16, "y": 32, "curve": "stepped"},
          {"time": 0.50001, "x": 100, "y": 50},
          {"time": 1, "x": 0, "y": 0}]}
      }}}
    })json");
}

void expect_two_curves(TestSuite& suite, const SkeletonData& data, const std::string& where) {
    const AnimationData& move = *data.find_animation("move");
    const std::size_t mover = data.find_bone_index("mover").value();
    const auto expect_sample = [&](const char* channel, double time, double x, double y) {
        const std::string_view name = channel;
        const auto sample = name == "translate" ? move.sample_bone_translation(mover, time)
            : name == "scale"                   ? move.sample_bone_scale(mover, time)
                                                : move.sample_bone_shear(mover, time);
        const std::string what =
            where + ": " + channel + " at " + std::to_string(time) + " s, ";
        suite.expect_near(sample.value().x, x, what + "x", 1e-4);
        suite.expect_near(sample.value().y, y, what + "y", 1e-4);
    };
    for (const char* channel : {"translate", "scale", "shear"}) {
        expect_sample(channel, 0.5, 6.0, 30.0);
        expect_sample(channel, 1.5, 9.0, 34.0);
    }
}

void x_and_y_have_a_curve_each(TestSuite& suite) {
    const TemporaryDirectory directory("curves");
    const json::Document rig = two_curve_rig();
    expect_two_curves(suite, *load(rig), "the rig");

    const auto error =
        marrow::runtime::write_skeleton_binary_document(rig, directory / "rig.mbin");
    suite.expect(
        !error, "the binary file should be written" + (error ? ": " + error->message : ""));
    const auto loaded = marrow::runtime::load_skeleton_data(directory / "rig.mbin");
    suite.expect(static_cast<bool>(loaded), "the binary file should load");
    if (loaded) {
        expect_two_curves(suite, *loaded.skeleton_data, "the binary file");
    }

    json::Document wrong = two_curve_rig();
    json::Value& keys = *json::find_member(
        *json::find_member(
            *json::find_member(
                *json::find_member(*json::find_member(wrong.root, "animations"), "move"), "bones"),
            "mover"),
        "scale");
    keys.as_array().front().as_object().insert_or_assign(
        "curve_y", json::Value(std::string("bouncy"), {}));
    const auto refused = marrow::runtime::load_skeleton_data(wrong);
    suite.expect(
        !refused && refused.error->message.find("scale[0].curve_y") != std::string::npos,
        "a curve_y that is no curve should be refused by its path");
}

/// Neither the second curve nor the two keys of a jump may be lost by an edit of another key.
void an_edited_lane_keeps_its_curves_and_jumps(TestSuite& suite) {
    const TemporaryDirectory directory("lane");
    std::ofstream(directory / "rig.mskl") << json::serialize_compact(two_curve_rig().root);
    fs::copy_file("assets/fixtures/player_idle.matl", directory / "rig.matl");
    marrow::editor::ProjectData project = empty_project();
    project.source_path = directory / "rig.marrow";
    suite.expect(
        static_cast<bool>(marrow::editor::save_project(project, project.source_path)),
        "the project should be saved");

    marrow::editor::EditorSession session;
    const auto open = [&](const char* when) {
        const auto opened = session.open(project.source_path);
        suite.expect(
            static_cast<bool>(opened),
            std::string("the project should open ") + when +
                (opened ? "" : ": " + opened.error->format()));
        return static_cast<bool>(opened);
    };
    if (!open("at first")) {
        return;
    }
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{
        session, control, marrow::editor::AgentWritePolicy::Review};
    const auto set_key = [&](const char* bone, const char* channel, double time) {
        const auto make = [](auto content) { return json::Value(std::move(content), {}); };
        const auto result = AgentCommandDispatcher::dispatch(
            context,
            make(json::Value::Object{
                {"op", make(std::string("set_transform"))},
                {"args",
                 make(json::Value::Object{
                     {"animation", make(std::string("move"))},
                     {"bone", make(std::string(bone))},
                     {"channel", make(std::string(channel))},
                     {"time", make(time)},
                     {"x", make(1.0)},
                     {"y", make(2.0)}})}}));
        suite.expect(result.ok, std::string(bone) + " should be edited: " + result.message);
    };
    for (const char* channel : {"translate", "scale", "shear"}) {
        set_key("mover", channel, 2.0);
    }
    set_key("jumper", "translate", 1.0);
    suite.expect(static_cast<bool>(session.save()), "the edited project should be saved");
    if (!open("again")) {
        return;
    }

    marrow::editor::ProjectExportOptions options;
    options.skeleton_output_path = directory / "export.mskl";
    options.binary_output_path = directory / "export.mbin";
    const auto exported = session.export_runtime(options);
    suite.expect(
        static_cast<bool>(exported),
        "the project should export" + (exported ? "" : ": " + exported.error->message));
    for (const char* file : {"export.mskl", "export.mbin"}) {
        const auto result = marrow::runtime::load_skeleton_data(directory / file);
        suite.expect(static_cast<bool>(result), std::string(file) + " should load");
        if (!result) {
            continue;
        }
        expect_two_curves(suite, *result.skeleton_data, file);
        const AnimationData& move = *result.skeleton_data->find_animation("move");
        const std::size_t jumper = result.skeleton_data->find_bone_index("jumper").value();
        suite.expect(
            move.find_translate_timeline(jumper)->keyframes.size() == 4U,
            std::string(file) + " should have both keys of the jump");
        for (const auto& [time, x, y] :
             {std::array{0.25, 5.0, 28.0}, {0.50000, 16.0, 32.0}, {0.50002, 100.0, 50.0}}) {
            const auto sample = move.sample_bone_translation(jumper, time);
            const std::string what =
                std::string(file) + ": the jump at " + std::to_string(time) + " s, ";
            suite.expect_near(sample.value().x, x, what + "x", 0.01);
            suite.expect_near(sample.value().y, y, what + "y", 0.01);
        }
    }
}

/// A curve that the editor sets is for both axes; the key at the end of a loop copies both curves.
void a_curve_of_the_editor_is_for_both_axes(TestSuite& suite) {
    using marrow::editor::TransformTimelineChannel;
    const SkeletonDataPtr data = load(two_curve_rig());
    marrow::editor::TimelineKeySelector key;
    key.animation_name = "move";
    key.bone_name = "mover";
    key.transform_channel = TransformTimelineChannel::Scale;
    const auto first_key = [&](marrow::editor::ProjectData* project) -> auto& {
        return marrow::editor::ensure_transform_timeline_edit(
                   *project, *data, "move", "mover", TransformTimelineChannel::Scale)
            ->keyframes.front();
    };

    marrow::editor::ProjectData project = empty_project();
    suite.expect(
        first_key(&project).interpolation_y.has_value(), "the lane should have the curve of y");
    const auto set = marrow::editor::set_keyframe_interpolation(
        &project,
        {key},
        marrow::runtime::InterpolationKind::CubicBezier,
        {0.25, 0.0, 0.75, 0.5});
    suite.expect(
        set.changed && set.changed_key_count == 1U,
        "the curve that x has already should be a change for y");
    suite.expect(!first_key(&project).interpolation_y.has_value(), "y should follow the curve of x");

    project = empty_project();
    first_key(&project);
    const auto automatic = marrow::editor::set_keyframe_curve_mode(
        &project, {key}, marrow::editor::TimelineCurveMode::Auto);
    suite.expect(automatic.changed, "the curve should be automatic: " + automatic.error);
    suite.expect(
        !first_key(&project).interpolation_y.has_value(), "y should follow an automatic curve");

    project = empty_project();
    first_key(&project);
    marrow::editor::TimelineLaneSelector lane;
    lane.animation_name = "move";
    lane.bone_name = "mover";
    lane.transform_channel = TransformTimelineChannel::Scale;
    const auto duration = marrow::editor::set_animation_duration(&project, *data, "move", 2.0);
    const auto looped = marrow::editor::set_timeline_loop_sync(&project, *data, {lane}, true);
    suite.expect(
        duration.error.empty() && looped.changed,
        "the lane should loop: " + duration.error + looped.error);
    const auto& last = project.transform_timeline_edits.front().keyframes.back();
    suite.expect(
        last.interpolation_y.has_value() &&
            last.interpolation_y->cubic_bezier().cx1 == 0.4F,
        "the key at the end of the loop should have the curve of y, too");
}

void the_commands_tell_of_a_curve_for_y(TestSuite& suite) {
    const TemporaryDirectory directory("told");
    std::ofstream(directory / "rig.mskl") << json::serialize_compact(two_curve_rig().root);
    fs::copy_file("assets/fixtures/player_idle.matl", directory / "rig.matl");
    marrow::editor::ProjectData project = empty_project();
    project.source_path = directory / "rig.marrow";
    suite.expect(
        static_cast<bool>(marrow::editor::save_project(project, project.source_path)),
        "the project should be saved");
    marrow::editor::EditorSession session;
    const auto opened = session.open(project.source_path);
    suite.expect(
        static_cast<bool>(opened),
        "the project should open" + (opened ? std::string() : ": " + opened.error->format()));
    marrow::editor::AgentControlState control;
    marrow::editor::AgentCommandContext context{
        session, control, marrow::editor::AgentWritePolicy::Review};
    const auto dispatch = [&](const std::string& command) {
        auto result = AgentCommandDispatcher::dispatch(context, parse(command).root);
        suite.expect(result.ok, command + " should work: " + result.message);
        return result;
    };
    const auto text = [](const json::Value* value) {
        return value == nullptr ? std::string("nothing") : json::serialize_compact(*value);
    };
    const auto expect_listed = [&](std::array<const char*, 3> curves_of_y, const char* when) {
        const auto result = dispatch(R"({"op": "timeline.keys", "args": {
            "animation": "move", "kind": "transform", "bone": "mover"}})");
        const json::Value* lanes = json::find_member(result.scene_delta, "lanes");
        for (const json::Value& lane : lanes->as_array()) {
            if (json::find_member(lane, "channel")->as_string() != "scale") {
                continue;
            }
            const auto& keys = json::find_member(lane, "keys")->as_array();
            for (std::size_t index = 0U; index < curves_of_y.size(); ++index) {
                const std::string listed =
                    text(json::find_member(keys.at(index), "interpolation_y"));
                suite.expect(
                    listed == curves_of_y[index],
                    std::string(when) + " key " + std::to_string(index) + " should list " +
                        curves_of_y[index] + ", not " + listed);
            }
        }
    };
    expect_listed({"[0.4,1,0.6,1]", "\"stepped\"", "nothing"}, "at first");

    // The first two keys get the curve that x of the first one has already.
    const auto set_curve = [&](const char* dry_run) {
        const auto result = dispatch(
            R"({"op": "timeline.set_interpolation", "args": {"keys": [
                {"kind": "transform", "animation": "move", "bone": "mover", "channel": "scale",
                 "time": 0},
                {"kind": "transform", "animation": "move", "bone": "mover", "channel": "scale",
                 "time": 2}], "interpolation": [0.25, 0, 0.75, 0.5], "dry_run": )" +
            std::string(dry_run) + "}}");
        const auto& keys = json::find_member(result.scene_delta, "keys")->as_array();
        const json::Value* lost = json::find_member(keys.at(0), "previous_interpolation_y");
        suite.expect(
            text(json::find_member(keys.at(0), "changed")) == "true" && lost != nullptr &&
                std::abs(lost->as_array().at(0).as_number() - 0.4) < 1e-6,
            "the first key should have lost the curve of y: " + text(&keys.at(0)));
        suite.expect(
            json::find_member(keys.at(1), "previous_interpolation_y") == nullptr,
            "the last key never had a curve of y: " + text(&keys.at(1)));
    };
    set_curve("true");
    expect_listed({"[0.4,1,0.6,1]", "\"stepped\"", "nothing"}, "after a dry run");
    set_curve("false");
    expect_listed({"nothing", "\"stepped\"", "nothing"}, "after the edit");
}

} // namespace

int main() {
    TestSuite suite;
    suite.run("a skin never fills an empty slot", empty_slots_stay_empty);
    suite.run("a setup attachment needs its skin", setup_attachment_needs_its_skin);
    suite.run("a slot shows only its own attachments", same_name_in_another_slot);
    suite.run("a skin replaces a setup attachment", skin_replaces_a_setup_attachment);
    suite.run("attachment keys win over skins", keys_win_over_skins);
    suite.run("a setup key is kept for skins", a_setup_key_is_kept_for_skins);
    suite.run("transform mixes are not limited", transform_mixes_are_not_limited);
    suite.run("transform mixes of zero do nothing", transform_mixes_of_zero_do_nothing);
    suite.run("path mixes stay limited", path_mixes_stay_limited);
    suite.run("project edits keep free mixes", project_edits_keep_free_mixes);
    suite.run("an operation keeps the other mixes", operation_keeps_the_other_mixes);
    suite.run("a constraint follows an earlier one", a_constraint_follows_an_earlier_one);
    suite.run(
        "a constraint follows a skin that switches another",
        a_constraint_follows_a_skin_that_switches_another);
    suite.run("a constraint follows its own bone", a_constraint_follows_its_own_bone);
    suite.run(
        "a constraint follows the parent of its bone", a_constraint_follows_the_parent_of_its_bone);
    suite.run("order decides what a constraint sees", order_decides_what_a_constraint_sees);
    suite.run("a world constraint follows its rule", a_world_constraint_follows_its_rule);
    suite.run("a mix takes its part after one turn", a_mix_takes_its_part_after_one_turn);
    suite.run(
        "a world constraint leaves bones without room",
        a_world_constraint_leaves_bones_without_room);
    suite.run(
        "a skeleton scale applies to every inherit mode",
        a_skeleton_scale_applies_to_every_inherit_mode);
    suite.run("kept results equal a new solve", kept_results_equal_a_new_solve);
    suite.run("constraint keys belong to one instance", constraint_keys_belong_to_one_instance);
    suite.run("constraint keys are checked", constraint_keys_are_checked);
    suite.run("constraint keys alone move the bones", constraint_keys_alone_move_the_bones);
    suite.run("animations mix constraint keys", animations_mix_constraint_keys);
    suite.run("a layer mixes constraint keys", a_layer_mixes_constraint_keys);
    suite.run(
        "setup values return after constraint keys", setup_values_return_after_constraint_keys);
    suite.run(
        "an interrupted fade keeps constraint values",
        an_interrupted_fade_keeps_constraint_values);
    suite.run("skipped updates keep constraint values", skipped_updates_keep_constraint_values);
    suite.run("dark color keys are checked", dark_color_keys_are_checked);
    suite.run("dark color keys belong to one instance", dark_color_keys_belong_to_one_instance);
    suite.run("animations mix dark colors", animations_mix_dark_colors);
    suite.run("the setup dark color returns after keys", setup_dark_color_returns_after_keys);
    suite.run("dark colors mix like light ones", dark_colors_mix_like_light_ones);
    suite.run("skipped updates keep the dark color", skipped_updates_keep_the_dark_color);
    suite.run("constraint keys follow their constraint", constraint_keys_follow_their_constraint);
    suite.run(
        "an edited constraint keeps order and space", an_edited_constraint_keeps_order_and_space);
    suite.run("a color edit keeps the dark keys", a_color_edit_keeps_the_dark_keys);
    suite.run(
        "the description counts tracks without a lane",
        the_description_counts_tracks_without_a_lane);
    suite.run("a loop covers the tracks without a lane", a_loop_covers_the_tracks_without_a_lane);
    suite.run("a bone's length sets its tip", bone_length_sets_the_tip);
    suite.run("IK uses the length of the last bone", ik_uses_the_length_of_the_last_bone);
    suite.run("a bone's length survives export", bone_length_survives_export);
    suite.run("jumps survive the binary file", jumps_survive_the_binary_file);
    suite.run("x and y have a curve each", x_and_y_have_a_curve_each);
    suite.run("an edited lane keeps its curves", an_edited_lane_keeps_its_curves_and_jumps);
    suite.run("a curve of the editor is for both axes", a_curve_of_the_editor_is_for_both_axes);
    suite.run("the commands tell of a curve for y", the_commands_tell_of_a_curve_for_y);
    return suite.finish();
}
