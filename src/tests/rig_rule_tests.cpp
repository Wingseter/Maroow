#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/project.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/runtime/json.hpp"
#include "marrow/runtime/skeleton.hpp"

namespace {

namespace fs = std::filesystem;
namespace json = marrow::runtime::json;
using marrow::editor::AgentCommandDispatcher;
using marrow::runtime::Skeleton;
using marrow::runtime::SkeletonData;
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
    // IK works with approximate angles, up to about 0.3 degrees off.
    suite.expect_near(std::remainder(degrees - wanted_degrees, 360.0), 0.0, message, 0.5);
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
    expect_arm("turned", 79.6, "the skin turns the parent, so the arm is at (28, -42)");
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
    // IK works with approximate angles; without the length the tip is 40 units off.
    suite.expect_near(world.world_x + 25.0 * world.a, 10.0, "the x of the hand's tip", 0.2);
    suite.expect_near(world.world_y + 25.0 * world.c, 60.0, "the y of the hand's tip", 0.2);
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
    suite.run("a bone's length sets its tip", bone_length_sets_the_tip);
    suite.run("IK uses the length of the last bone", ik_uses_the_length_of_the_last_bone);
    suite.run("a bone's length survives export", bone_length_survives_export);
    return suite.finish();
}
