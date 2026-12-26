#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "marrow/runtime/animation.hpp"
#include "marrow/runtime/json.hpp"

namespace marrow::runtime {

class AnimationState;
class ParameterState;
class Skeleton;

struct SkeletonInfo {
    std::string name;
    double width{0.0};
    double height{0.0};
};

struct BoneTransform {
    constexpr BoneTransform() = default;
    constexpr BoneTransform(
        double x_in,
        double y_in,
        double rotation_in,
        double scale_x_in,
        double scale_y_in,
        double shear_x_in,
        double shear_y_in)
        : x(static_cast<float>(x_in)),
          y(static_cast<float>(y_in)),
          rotation(static_cast<float>(rotation_in)),
          scale_x(static_cast<float>(scale_x_in)),
          scale_y(static_cast<float>(scale_y_in)),
          shear_x(static_cast<float>(shear_x_in)),
          shear_y(static_cast<float>(shear_y_in)) {}

    float x{0.0f};
    float y{0.0f};
    float rotation{0.0f};
    float scale_x{1.0f};
    float scale_y{1.0f};
    float shear_x{0.0f};
    float shear_y{0.0f};
};
static_assert(
    sizeof(BoneTransform) == sizeof(float) * 7U,
    "BoneTransform should pack down to seven floats.");

struct BoneData {
    std::string name;
    std::optional<std::size_t> parent_index;
    BoneTransform setup_pose;
    BoneInherit inherit{BoneInherit::Normal};
    /// Distance from the origin to the tip on the x axis, or 0 when the farthest child is the tip.
    float length{0.0F};
};

struct IkConstraintData {
    std::string name;
    std::vector<std::size_t> bone_indices;
    std::size_t target_bone_index{0};
    double mix{1.0};
    double softness{0.0};
    bool bend_positive{true};
    bool compress{false};
    bool stretch{false};
    /// Path, transform and IK constraints are solved by rising order; see `SkeletonData`.
    int order{0};

    /// @brief Returns the values that hold while no animation keys the constraint.
    IkConstraintState setup_state() const {
        return {
            static_cast<AnimationScalar>(mix),
            static_cast<AnimationScalar>(softness),
            bend_positive,
            compress,
            stretch};
    }
};

enum class PathConstraintSpacingMode {
    Length,
    Percent,
};

struct PathConstraintData {
    std::string name;
    std::size_t slot_index{0};
    std::vector<std::size_t> bone_indices;
    double position{0.0};
    double spacing{0.0};
    PathConstraintSpacingMode spacing_mode{PathConstraintSpacingMode::Length};
    double rotate_mix{1.0};
    double translate_mix{1.0};
    /// Path, transform and IK constraints are solved by rising order; see `SkeletonData`.
    int order{0};
};

enum class TransformConstraintSpace {
    /// Mixes the local rotation, scale and shear of the source; its offsets x and y are world axes.
    Local,
    /// Mixes the world transform of the source, as Spine does; its offsets turn with the source.
    World,
};

struct TransformConstraintOffsets {
    double rotation{0.0};
    double x{0.0};
    double y{0.0};
    double scale_x{0.0};
    double scale_y{0.0};
    double shear_x{0.0};
    double shear_y{0.0};
};

struct TransformConstraintData {
    std::string name;
    std::size_t source_bone_index{0};
    std::vector<std::size_t> target_bone_indices;
    double rotate_mix{0.0};
    double translate_mix{0.0};
    double scale_mix{0.0};
    double shear_mix{0.0};
    TransformConstraintOffsets offsets{};
    TransformConstraintSpace space{TransformConstraintSpace::Local};
    /// Path, transform and IK constraints are solved by rising order; see `SkeletonData`.
    int order{0};

    /// @brief Returns the values that hold while no animation keys the constraint.
    TransformConstraintState setup_state() const {
        return {
            static_cast<AnimationScalar>(rotate_mix),
            static_cast<AnimationScalar>(translate_mix),
            static_cast<AnimationScalar>(scale_mix),
            static_cast<AnimationScalar>(shear_mix)};
    }
};

enum class BlendMode {
    Normal,
    Additive,
    Multiply,
    Screen,
};

struct SlotData {
    std::string name;
    std::size_t bone_index{0};
    std::string setup_attachment;
    BlendMode blend_mode{BlendMode::Normal};
    SlotColor color{};
    std::optional<SlotColor> dark_color;
};

enum class AttachmentKind {
    Region,
    Mesh,
    LinkedMesh,
    Point,
    BoundingBox,
    Clipping,
    Path,
};

enum class SequencePlaybackMode {
    Hold,
    Once,
    Loop,
    PingPong,
    OnceReverse,
    LoopReverse,
    PingPongReverse,
};

struct AttachmentVertex {
    constexpr AttachmentVertex() = default;
    constexpr AttachmentVertex(float x_in, float y_in)
        : x(x_in),
          y(y_in) {}
    constexpr AttachmentVertex(double x_in, double y_in)
        : x(static_cast<float>(x_in)),
          y(static_cast<float>(y_in)) {}

    float x{0.0f};
    float y{0.0f};
};
static_assert(
    sizeof(AttachmentVertex) == sizeof(float) * 2U,
    "AttachmentVertex should pack down to two floats.");

struct PathDistanceSample {
    float distance{0.0f};
    AttachmentVertex point{};
    AttachmentVertex tangent{};
};
static_assert(
    sizeof(PathDistanceSample) == sizeof(float) * 5U,
    "PathDistanceSample should pack down to five floats.");

struct PhysicsConstraintData {
    std::string name;
    std::vector<std::size_t> bone_indices;
    double step{1.0 / 60.0};
    double x{1.0};
    double y{1.0};
    double rotate{1.0};
    double scale_x{1.0};
    double shear_x{0.0};
    double limit{500.0};
    double inertia{0.0};
    double damping{0.0};
    double strength{0.0};
    double mass_inverse{1.0};
    AttachmentVertex gravity{};
    AttachmentVertex wind{};
    double mix{1.0};
};

enum class PhysicsMode {
    None,
    Reset,
    Update,
    Pose,
};

struct WorldTransformTimingBreakdown {
    double transform_seconds{0.0};
    double constraint_seconds{0.0};
    std::size_t full_skeleton_passes{0};
    std::size_t evaluated_ik_constraints{0};
    std::size_t skipped_ik_constraints{0};
    std::size_t evaluated_transform_constraints{0};
    std::size_t skipped_transform_constraints{0};
};

struct MeshGeometry {
    std::vector<double> vertices;
    std::vector<std::size_t> triangles;
    std::vector<double> uvs;
    struct VertexWeight {
        std::size_t bone_index{0};
        double x{0.0};
        double y{0.0};
        double weight{0.0};
    };

    struct VertexWeights {
        std::vector<VertexWeight> influences;
    };

    std::vector<VertexWeights> weights;
};

struct LinkedMeshData {
    std::string parent_attachment;
    std::optional<std::string> parent_skin_name;
    std::optional<std::size_t> parent_skin_index;
    bool deform{false};
};

struct PointAttachmentData {
    AttachmentVertex local_position{};
    double rotation{0.0};
};

struct BoundingBoxAttachmentData {
    std::vector<AttachmentVertex> polygon;
};

struct AttachmentSequenceData {
    std::vector<std::string> frame_regions;
    double fps{0.0};
    SequencePlaybackMode playback_mode{SequencePlaybackMode::Hold};
    std::size_t setup_frame{0};
};

struct ClippingAttachmentData {
    std::vector<AttachmentVertex> polygon;
    std::optional<std::size_t> end_slot_index;
    std::string end_slot_name;
};

struct PathAttachmentData {
    std::vector<AttachmentVertex> control_points;
};

struct AttachmentData {
    std::string name;
    AttachmentKind kind{AttachmentKind::Region};
    std::string region_name;
    std::shared_ptr<const MeshGeometry> mesh_geometry;
    std::optional<LinkedMeshData> linked_mesh;
    std::optional<PointAttachmentData> point_attachment;
    std::optional<BoundingBoxAttachmentData> bounding_box;
    std::optional<AttachmentSequenceData> sequence;
    std::optional<ClippingAttachmentData> clipping_attachment;
    std::optional<PathAttachmentData> path_attachment;
};

struct SkinSlotData {
    std::size_t slot_index{0};
    AttachmentData attachment;
};

struct SkinData {
    std::string name;
    std::vector<std::size_t> bone_indices;
    std::vector<SkinSlotData> slot_attachments;
    std::vector<std::size_t> ik_constraint_indices;
    std::vector<std::size_t> path_constraint_indices;
    std::vector<std::size_t> transform_constraint_indices;
    std::vector<std::size_t> physics_constraint_indices;

    /**
     * @brief Finds the default attachment bound to a slot in this skin.
     * @param slot_index Slot index to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(std::size_t slot_index) const;
    /**
     * @brief Finds a named attachment bound to a slot in this skin.
     * @param slot_index Slot index to search.
     * @param attachment_name Attachment name to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(
        std::size_t slot_index,
        std::string_view attachment_name) const;
    /**
     * @brief Finds a named attachment anywhere in this skin.
     * @param attachment_name Attachment name to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(std::string_view attachment_name) const;
};

struct AnimationData {
    struct BoneTimelineIndexEntry {
        const BoneRotateTimeline* rotate{nullptr};
        const BoneInheritTimeline* inherit{nullptr};
        const BoneTranslateTimeline* translate{nullptr};
        const BoneScaleTimeline* scale{nullptr};
        const BoneShearTimeline* shear{nullptr};
    };

    AnimationData() = default;
    AnimationData(const AnimationData& other);
    AnimationData& operator=(const AnimationData& other);
    AnimationData(AnimationData&& other) noexcept = default;
    AnimationData& operator=(AnimationData&& other) noexcept = default;

    std::string name;
    std::optional<double> explicit_duration;
    std::vector<std::size_t> targeted_bone_indices;
    std::vector<BoneRotateTimeline> bone_rotate_timelines;
    std::vector<BoneInheritTimeline> bone_inherit_timelines;
    std::vector<BoneTranslateTimeline> bone_translate_timelines;
    std::vector<BoneScaleTimeline> bone_scale_timelines;
    std::vector<BoneShearTimeline> bone_shear_timelines;
    std::vector<SlotAttachmentTimeline> slot_attachment_timelines;
    std::vector<SlotColorTimeline> slot_color_timelines;
    /// Tracks of the dark colors of slots that have one in their setup. The alpha has no meaning.
    std::vector<SlotColorTimeline> slot_dark_color_timelines;
    std::vector<MeshDeformTimeline> mesh_deform_timelines;
    std::vector<IkConstraintTimeline> ik_constraint_timelines;
    std::vector<TransformConstraintTimeline> transform_constraint_timelines;
    std::optional<DrawOrderTimeline> draw_order_timeline_data;
    std::optional<EventTimeline> event_timeline_data;
    std::vector<BoneTimelineIndexEntry> bone_timeline_index;

    /**
     * @brief Rebuilds the cached bone-timeline lookup table for one skeleton.
     * @param bone_count Total number of bones in the owning skeleton.
     */
    void rebuild_bone_timeline_index(std::size_t bone_count);
    /**
     * @brief Prepares cached keyframe cursors for one sampling step.
     * @param context Sampling context to prime, or `nullptr` to skip caching.
     * @param time Sample time in seconds.
     */
    void prepare_sampling_context(SamplingContext* context, double time) const;
    /**
     * @brief Removes single-key timelines that always resolve to setup or identity values.
     * @param bones Immutable bone setup data for identity comparisons.
     * @param slots Immutable slot setup data for identity comparisons.
     * @param skins Skins that decide whether a slot shows its setup attachment.
     */
    void prune_constant_timelines(
        const std::vector<BoneData>& bones,
        const std::vector<SlotData>& slots,
        const std::vector<SkinData>& skins);

    /**
     * @brief Finds the rotate timeline targeting one bone.
     * @param bone_index Bone index to search.
     * @return Matching rotate timeline, or `nullptr` when none exists.
     */
    const BoneRotateTimeline* find_rotate_timeline(std::size_t bone_index) const;
    /**
     * @brief Finds the inherit timeline targeting one bone.
     * @param bone_index Bone index to search.
     * @return Matching inherit timeline, or `nullptr` when none exists.
     */
    const BoneInheritTimeline* find_inherit_timeline(std::size_t bone_index) const;
    /**
     * @brief Finds the translate timeline targeting one bone.
     * @param bone_index Bone index to search.
     * @return Matching translate timeline, or `nullptr` when none exists.
     */
    const BoneTranslateTimeline* find_translate_timeline(std::size_t bone_index) const;
    /**
     * @brief Finds the scale timeline targeting one bone.
     * @param bone_index Bone index to search.
     * @return Matching scale timeline, or `nullptr` when none exists.
     */
    const BoneScaleTimeline* find_scale_timeline(std::size_t bone_index) const;
    /**
     * @brief Finds the shear timeline targeting one bone.
     * @param bone_index Bone index to search.
     * @return Matching shear timeline, or `nullptr` when none exists.
     */
    const BoneShearTimeline* find_shear_timeline(std::size_t bone_index) const;
    /**
     * @brief Finds the attachment timeline targeting one slot.
     * @param slot_index Slot index to search.
     * @return Matching attachment timeline, or `nullptr` when none exists.
     */
    const SlotAttachmentTimeline* find_attachment_timeline(std::size_t slot_index) const;
    /**
     * @brief Finds the color timeline targeting one slot.
     * @param slot_index Slot index to search.
     * @return Matching color timeline, or `nullptr` when none exists.
     */
    const SlotColorTimeline* find_color_timeline(std::size_t slot_index) const;
    /**
     * @brief Finds the deform timeline targeting one slot attachment.
     * @param slot_index Slot index to search.
     * @param attachment_name Attachment name to search.
     * @return Matching deform timeline, or `nullptr` when none exists.
     */
    const MeshDeformTimeline* find_deform_timeline(
        std::size_t slot_index,
        std::string_view attachment_name) const;
    /// @brief Returns the draw-order timeline when the animation authors one.
    /// @return Draw-order timeline, or `nullptr` when none exists.
    const DrawOrderTimeline* find_draw_order_timeline() const;
    /// @brief Returns the event timeline when the animation authors one.
    /// @return Event timeline, or `nullptr` when none exists.
    const EventTimeline* find_event_timeline() const;
    /**
     * @brief Samples bone rotation from the animation at a given time.
     * @param bone_index Bone index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Rotation in degrees, or `std::nullopt` when no timeline exists.
     */
    std::optional<double> sample_bone_rotation(
        std::size_t bone_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples bone inherit state from the animation at a given time.
     * @param bone_index Bone index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Active inherit keyframe, or `nullptr` when no timeline exists.
     */
    const InheritKeyframe* sample_bone_inherit(
        std::size_t bone_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples bone translation from the animation at a given time.
     * @param bone_index Bone index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Translation sample, or `std::nullopt` when no timeline exists.
     */
    std::optional<VectorSample> sample_bone_translation(
        std::size_t bone_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples bone scale from the animation at a given time.
     * @param bone_index Bone index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Scale sample, or `std::nullopt` when no timeline exists.
     */
    std::optional<VectorSample> sample_bone_scale(
        std::size_t bone_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples bone shear from the animation at a given time.
     * @param bone_index Bone index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Shear sample, or `std::nullopt` when no timeline exists.
     */
    std::optional<VectorSample> sample_bone_shear(
        std::size_t bone_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples slot attachment selection at a given time.
     * @param slot_index Slot index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Active attachment keyframe, or `nullptr` when no timeline exists.
     */
    const AttachmentKeyframe* sample_slot_attachment(
        std::size_t slot_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples slot color at a given time.
     * @param slot_index Slot index to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Slot color, or `std::nullopt` when no timeline exists.
     */
    std::optional<SlotColor> sample_slot_color(
        std::size_t slot_index,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples slot deform offsets at a given time.
     * @param slot_index Slot index to sample.
     * @param attachment_name Attachment name to sample.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Vertex offsets, or `std::nullopt` when no timeline exists.
     */
    std::optional<std::vector<double>> sample_slot_deform(
        std::size_t slot_index,
        std::string_view attachment_name,
        double time,
        SamplingContext* context = nullptr) const;
    /**
     * @brief Samples draw order at a given time.
     * @param time Sample time in seconds.
     * @param context Optional cached keyframe cursor state.
     * @return Active draw-order keyframe, or `nullptr` when no timeline exists.
     */
    const DrawOrderKeyframe* sample_draw_order(
        double time,
        SamplingContext* context = nullptr) const;
    /// @brief Returns the maximum key-derived duration of the animation.
    /// @return Last authored timeline-key time in seconds, or zero for an empty clip.
    double inferred_duration() const;
    /// @brief Returns the effective explicit-or-inferred clip duration.
    /// @return Authored explicit duration when present; otherwise inferred duration.
    double duration() const;
};

struct AnimationMixDefinition {
    std::string from_animation;
    std::string to_animation;
    double duration{0.0};
    bool from_any{false};
};

enum class ParameterType {
    Continuous,
    Discrete,
};

struct ParameterDefinition {
    std::string id;
    std::string name;
    double min_value{0.0};
    double max_value{1.0};
    double default_value{0.0};
    ParameterType type{ParameterType::Continuous};
    bool clamp{true};
    std::optional<double> ui_step;
    std::optional<std::string> units;
};

struct ParameterGroupDefinition {
    std::string id;
    std::string name;
    std::vector<std::string> parameter_ids;
    bool collapsed{false};
    std::optional<std::string> color_tag;
    std::optional<std::string> exclusive_mode;
};

enum class ParameterShapeBlendMode {
    AdditiveClamped,
    NormalizedOverride,
};

struct ParameterShapeKeyform {
    double value{0.0};
    std::vector<double> vertices;
};

struct ParameterShapeDefinition {
    std::string id;
    std::string target_slot;
    std::size_t target_slot_index{0};
    std::string target_attachment;
    std::string parameter;
    std::optional<std::size_t> parameter_index;
    ParameterShapeBlendMode blend_mode{ParameterShapeBlendMode::AdditiveClamped};
    std::vector<ParameterShapeKeyform> keyforms;
};

enum class ParameterDeformerKind {
    Warp,
    Rotation,
};

enum class ParameterDeformerAxis {
    X,
    Y,
    Angle,
};

struct ParameterBindingDefinition {
    std::string parameter;
    std::optional<std::size_t> parameter_index;
    ParameterDeformerAxis axis{ParameterDeformerAxis::X};
};

struct WarpDeformerKeyform {
    double x{0.0};
    double y{0.0};
    std::vector<AttachmentVertex> control_points;
};

struct RotationDeformerKeyform {
    double value{0.0};
    double angle{0.0};
};

struct ParameterDeformerDefinition {
    std::string id;
    std::string name;
    ParameterDeformerKind kind{ParameterDeformerKind::Warp};
    std::optional<std::string> parent;
    std::optional<std::size_t> parent_index;
    std::vector<std::string> target_slots;
    std::vector<std::size_t> target_slot_indices;
    std::vector<ParameterBindingDefinition> parameter_bindings;

    std::size_t grid_cols{0};
    std::size_t grid_rows{0};
    std::vector<AttachmentVertex> control_points;
    std::vector<WarpDeformerKeyform> warp_keyforms;

    AttachmentVertex pivot{};
    double influence{1.0};
    std::vector<RotationDeformerKeyform> rotation_keyforms;
};

enum class ArtPathCap {
    Butt,
    Square,
    Round,
};

enum class ArtPathJoin {
    Miter,
    Bevel,
    Round,
};

struct ArtPathKeyform {
    double value{0.0};
    std::vector<AttachmentVertex> points;
    double width{1.0};
    SlotColor color{};
};

struct ArtPathParameterKeyforms {
    std::string parameter;
    std::optional<std::size_t> parameter_index;
    std::vector<ArtPathKeyform> keyforms;
};

struct ArtPathDefinition {
    std::string id;
    std::string name;
    std::optional<std::string> parent_deformer;
    std::optional<std::size_t> parent_deformer_index;
    std::vector<AttachmentVertex> points;
    double width{1.0};
    SlotColor color{};
    ArtPathCap cap{ArtPathCap::Butt};
    ArtPathJoin join{ArtPathJoin::Miter};
    std::optional<ArtPathParameterKeyforms> parameter_keyforms;
};

enum class ExpressionBlend {
    Additive,
    Override,
};

enum class ExpressionResetPolicy {
    Restore,
    Hold,
};

struct ExpressionTargetDefinition {
    std::string parameter;
    std::optional<std::size_t> parameter_index;
    double value{0.0};
};

struct ExpressionDefinition {
    std::string id;
    std::string name;
    std::vector<ExpressionTargetDefinition> targets;
    double duration{0.0};
    ExpressionBlend blend{ExpressionBlend::Additive};
    int priority{0};
    ExpressionResetPolicy reset_policy{ExpressionResetPolicy::Restore};
};

enum class LipSyncSource {
    Amplitude,
    Phoneme,
};

struct PhonemeValueDefinition {
    std::string phoneme;
    double value{0.0};
};

struct LipSyncMappingDefinition {
    LipSyncSource source{LipSyncSource::Amplitude};
    std::string parameter;
    std::optional<std::size_t> parameter_index;
    double scale{1.0};
    double bias{0.0};
    double smoothing{0.0};
    double attack{0.0};
    double release{0.0};
    std::vector<PhonemeValueDefinition> phoneme_map;
};

struct LipSyncDefinition {
    std::vector<LipSyncMappingDefinition> mappings;
};

struct ParameterModelDefinitions {
    std::vector<ParameterDefinition> parameters;
    std::vector<ParameterGroupDefinition> parameter_groups;
    std::vector<ParameterShapeDefinition> parameter_shapes;
    std::vector<ParameterDeformerDefinition> parameter_deformers;
    std::vector<ArtPathDefinition> art_paths;
    std::vector<ExpressionDefinition> expressions;
    LipSyncDefinition lip_sync;

    bool empty() const {
        return parameters.empty() && parameter_groups.empty() && parameter_shapes.empty() &&
            parameter_deformers.empty() && art_paths.empty() && expressions.empty() &&
            lip_sync.mappings.empty();
    }
};

struct EvaluatedArtPath {
    std::string id;
    std::string name;
    std::vector<AttachmentVertex> points;
    double width{1.0};
    SlotColor color{};
    ArtPathCap cap{ArtPathCap::Butt};
    ArtPathJoin join{ArtPathJoin::Miter};
};

class SkeletonData {
public:
    // Immutable setup data shared by Skeleton and AnimationState instances.
    // After load or construction completes, callers may read one SkeletonData
    // object from multiple threads concurrently without extra synchronization.
    //
    // Path, transform and IK constraints are solved by their `order`. Constraints with the same
    // order follow each other by kind (path, transform, IK), then by their place in the list.
    // Physics constraints come last.
    /**
     * @brief Constructs immutable runtime skeleton data.
     * @param info Skeleton metadata.
     * @param bones Bone hierarchy and setup pose.
     * @param ik_constraints IK constraints authored on the skeleton.
     * @param path_constraints Path constraints authored on the skeleton.
     * @param transform_constraints Transform constraints authored on the skeleton.
     * @param physics_constraints Physics constraints authored on the skeleton.
     * @param slots Slot bindings and presentation defaults.
     * @param events Event definitions referenced by animations.
     * @param animations Authored animations and timelines.
     * @param skins Authored skins and attachments.
     * @param default_mix_duration Default crossfade duration for `AnimationState`.
     * @param mix_definitions Per-animation mix overrides.
     */
    SkeletonData(
        SkeletonInfo info,
        std::vector<BoneData> bones,
        std::vector<IkConstraintData> ik_constraints,
        std::vector<PathConstraintData> path_constraints,
        std::vector<TransformConstraintData> transform_constraints,
        std::vector<PhysicsConstraintData> physics_constraints,
        std::vector<SlotData> slots,
        std::vector<EventDefinition> events,
        std::vector<AnimationData> animations,
        std::vector<SkinData> skins,
        double default_mix_duration,
        std::vector<AnimationMixDefinition> mix_definitions,
        ParameterModelDefinitions parameter_model = {});

    /// @brief Returns skeleton metadata.
    /// @return Immutable skeleton info.
    const SkeletonInfo& info() const;
    /// @brief Returns authored bones.
    /// @return Immutable bone list.
    const std::vector<BoneData>& bones() const;
    /// @brief Returns authored IK constraints.
    /// @return Immutable IK constraint list.
    const std::vector<IkConstraintData>& ik_constraints() const;
    /// @brief Returns authored path constraints.
    /// @return Immutable path constraint list.
    const std::vector<PathConstraintData>& path_constraints() const;
    /// @brief Returns authored transform constraints.
    /// @return Immutable transform constraint list.
    const std::vector<TransformConstraintData>& transform_constraints() const;
    /// @brief Returns authored physics constraints.
    /// @return Immutable physics constraint list.
    const std::vector<PhysicsConstraintData>& physics_constraints() const;
    /// @brief Returns authored slots.
    /// @return Immutable slot list.
    const std::vector<SlotData>& slots() const;
    /// @brief Returns authored event definitions.
    /// @return Immutable event definition list.
    const std::vector<EventDefinition>& events() const;
    /// @brief Returns authored animations.
    /// @return Immutable animation list.
    const std::vector<AnimationData>& animations() const;
    /// @brief Returns authored skins.
    /// @return Immutable skin list.
    const std::vector<SkinData>& skins() const;
    /// @brief Returns per-animation mix overrides.
    /// @return Immutable mix-definition list.
    const std::vector<AnimationMixDefinition>& mix_definitions() const;
    /// @brief Returns authored parameter definitions.
    const std::vector<ParameterDefinition>& parameters() const;
    /// @brief Returns authored parameter groups.
    const std::vector<ParameterGroupDefinition>& parameter_groups() const;
    /// @brief Returns authored one-dimensional mesh shapes.
    const std::vector<ParameterShapeDefinition>& parameter_shapes() const;
    /// @brief Returns authored warp and rotation deformers.
    const std::vector<ParameterDeformerDefinition>& parameter_deformers() const;
    /// @brief Returns authored renderable art paths.
    const std::vector<ArtPathDefinition>& art_paths() const;
    /// @brief Returns authored expression presets.
    const std::vector<ExpressionDefinition>& expressions() const;
    /// @brief Returns authored lip-sync mappings.
    const LipSyncDefinition& lip_sync() const;
    /// @brief Returns the cached bone evaluation order for world-transform solving.
    /// @return Bone evaluation order indices.
    const std::vector<std::size_t>& bone_evaluation_order() const;
    /// @brief Returns the cached child adjacency list for each bone.
    /// @return Per-parent child index lists.
    const std::vector<std::vector<std::size_t>>& children_map() const;
    /// @brief Returns the cached setup-pose tip vectors for each bone.
    /// @return Per-bone local tip vectors, or `{0, 0}` when a bone has no children.
    const std::vector<AttachmentVertex>& bone_tip_local_vectors() const;
    /// @brief Returns the default skin index when one exists.
    /// @return Default skin index, or `std::nullopt` when no default skin exists.
    std::optional<std::size_t> default_skin_index() const;
    /// @brief Returns the default crossfade duration for animation mixing.
    /// @return Default mix duration in seconds.
    double default_mix_duration() const;

    /**
     * @brief Finds a bone index by name.
     * @param name Bone name to search.
     * @return Matching bone index, or `std::nullopt` when none exists.
     */
    std::optional<std::size_t> find_bone_index(std::string_view name) const;
    /**
     * @brief Finds a slot index by name.
     * @param name Slot name to search.
     * @return Matching slot index, or `std::nullopt` when none exists.
     */
    std::optional<std::size_t> find_slot_index(std::string_view name) const;
    /**
     * @brief Finds a skin index by name.
     * @param name Skin name to search.
     * @return Matching skin index, or `std::nullopt` when none exists.
     */
    std::optional<std::size_t> find_skin_index(std::string_view name) const;
    /// @brief Finds a parameter definition by stable id.
    std::optional<std::size_t> find_parameter_index(std::string_view id) const;
    /// @brief Finds a parameter group by stable id.
    std::optional<std::size_t> find_parameter_group_index(std::string_view id) const;
    /// @brief Finds a parameter shape by stable id.
    std::optional<std::size_t> find_parameter_shape_index(std::string_view id) const;
    /// @brief Finds a parameter deformer by stable id.
    std::optional<std::size_t> find_parameter_deformer_index(std::string_view id) const;
    /// @brief Finds an art path by stable id.
    std::optional<std::size_t> find_art_path_index(std::string_view id) const;
    /// @brief Finds an expression by stable id.
    std::optional<std::size_t> find_expression_index(std::string_view id) const;
    /**
     * @brief Returns slots whose final mesh deformation depends on one parameter.
     * @param parameter_index Parameter definition index.
     * @return Ordered affected-slot indices, or an empty list when the index is invalid.
     */
    const std::vector<std::size_t>& parameter_affected_slots(
        std::size_t parameter_index) const;
    /**
     * @brief Tests the precomputed parameter dependency bitset for one slot.
     * @param slot_index Slot index to inspect.
     * @param parameter_index Parameter definition index to inspect.
     * @return True when a shape or leaf/parent deformer chain creates the dependency.
     */
    bool parameter_affects_slot(
        std::size_t parameter_index,
        std::size_t slot_index) const;
    /**
     * @brief Finds an animation by name.
     * @param name Animation name to search.
     * @return Matching animation, or `nullptr` when none exists.
     */
    const AnimationData* find_animation(std::string_view name) const;
    /**
     * @brief Finds a skin by name.
     * @param name Skin name to search.
     * @return Matching skin, or `nullptr` when none exists.
     */
    const SkinData* find_skin(std::string_view name) const;
    /**
     * @brief Finds the default attachment for a skin and slot index.
     * @param skin_index Skin index to search.
     * @param slot_index Slot index to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(std::size_t skin_index, std::size_t slot_index) const;
    /**
     * @brief Finds a named attachment for a skin and slot index.
     * @param skin_index Skin index to search.
     * @param slot_index Slot index to search.
     * @param attachment_name Attachment name to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(
        std::size_t skin_index,
        std::size_t slot_index,
        std::string_view attachment_name) const;
    /**
     * @brief Finds the default attachment for a skin name and slot index.
     * @param skin_name Skin name to search.
     * @param slot_index Slot index to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(std::string_view skin_name, std::size_t slot_index) const;
    /**
     * @brief Finds a named attachment for a skin name and slot index.
     * @param skin_name Skin name to search.
     * @param slot_index Slot index to search.
     * @param attachment_name Attachment name to search.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment(
        std::string_view skin_name,
        std::size_t slot_index,
        std::string_view attachment_name) const;
    /**
     * @brief Finds the first skin that contributes a named attachment for one slot.
     * @param slot_index Slot index to search.
     * @param attachment_name Attachment name to search.
     * @param skin_index_out Optional output receiving the skin index that provided the result.
     * @return Matching attachment, or `nullptr` when none exists.
     */
    const AttachmentData* find_attachment_source(
        std::size_t slot_index,
        std::string_view attachment_name,
        std::optional<std::size_t>* skin_index_out = nullptr) const;
    /**
     * @brief Resolves a mix duration for a transition between two animations.
     * @param from_animation Source animation name.
     * @param to_animation Destination animation name.
     * @return Transition duration in seconds.
     */
    double mix_duration(std::string_view from_animation, std::string_view to_animation) const;

    friend class Skeleton;

private:
    enum class ConstraintKind { Path, Transform, Ik };

    struct ConstraintStep {
        ConstraintKind kind;
        std::size_t index;
    };

    SkeletonInfo info_;
    std::vector<BoneData> bones_;
    std::vector<std::size_t> bone_evaluation_order_;
    std::vector<std::vector<std::size_t>> children_map_;
    std::size_t bone_subtree_word_count_{0};
    std::vector<std::uint64_t> bone_subtree_word_masks_;
    std::vector<AttachmentVertex> bone_tip_local_vectors_;
    std::vector<IkConstraintData> ik_constraints_;
    std::vector<PathConstraintData> path_constraints_;
    std::vector<TransformConstraintData> transform_constraints_;
    std::vector<PhysicsConstraintData> physics_constraints_;
    std::vector<ConstraintStep> constraint_solve_order_;
    std::vector<SlotData> slots_;
    std::vector<EventDefinition> events_;
    std::vector<AnimationData> animations_;
    std::vector<SkinData> skins_;
    std::optional<std::size_t> default_skin_index_;
    double default_mix_duration_{0.0};
    std::vector<AnimationMixDefinition> mix_definitions_;
    ParameterModelDefinitions parameter_model_;
    std::unordered_map<std::string, std::size_t> parameter_indices_;
    std::unordered_map<std::string, std::size_t> parameter_group_indices_;
    std::unordered_map<std::string, std::size_t> parameter_shape_indices_;
    std::unordered_map<std::string, std::size_t> parameter_deformer_indices_;
    std::unordered_map<std::string, std::size_t> art_path_indices_;
    std::unordered_map<std::string, std::size_t> expression_indices_;
    std::vector<std::vector<std::size_t>> slot_parameter_shape_indices_;
    std::vector<std::optional<std::size_t>> slot_parameter_deformer_indices_;
    std::vector<std::vector<std::size_t>> slot_parameter_dependencies_;
    std::size_t parameter_dependency_word_count_{0};
    std::vector<std::uint64_t> slot_parameter_dependency_words_;
    std::vector<std::vector<std::size_t>> parameter_affected_slots_;
    std::vector<std::vector<std::size_t>> art_path_parameter_dependencies_;

    void order_constraints();
    void initialize_parameter_model();
};

struct BonePose {
    BoneTransform local_pose;
    BoneInherit inherit{BoneInherit::Normal};
};

struct BoneWorldTransform {
    float a{1.0f};
    float b{0.0f};
    float c{0.0f};
    float d{1.0f};
    float world_x{0.0f};
    float world_y{0.0f};
};
static_assert(
    sizeof(BoneWorldTransform) == sizeof(float) * 6U,
    "BoneWorldTransform should pack down to six floats.");

class BoneWorldTransformsView {
public:
    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = BoneWorldTransform;
        using difference_type = std::ptrdiff_t;
        using reference = BoneWorldTransform;
        using pointer = void;

        BoneWorldTransform operator*() const {
            return view_->operator[](index_);
        }

        Iterator& operator++() {
            ++index_;
            return *this;
        }

        Iterator operator++(int) {
            Iterator copy = *this;
            ++(*this);
            return copy;
        }

        bool operator==(const Iterator& other) const {
            return view_ == other.view_ && index_ == other.index_;
        }

        bool operator!=(const Iterator& other) const {
            return !(*this == other);
        }

    private:
        friend class BoneWorldTransformsView;

        Iterator(const BoneWorldTransformsView* view, std::size_t index)
            : view_(view),
              index_(index) {}

        const BoneWorldTransformsView* view_{nullptr};
        std::size_t index_{0};
    };

    BoneWorldTransform operator[](std::size_t index) const {
        BoneWorldTransform transform;
        transform.a = (*a_)[index];
        transform.b = (*b_)[index];
        transform.c = (*c_)[index];
        transform.d = (*d_)[index];
        transform.world_x = (*world_x_)[index];
        transform.world_y = (*world_y_)[index];
        return transform;
    }

    std::size_t size() const {
        return size_;
    }

    bool empty() const {
        return size_ == 0U;
    }

    BoneWorldTransform front() const {
        return (*this)[0U];
    }

    BoneWorldTransform back() const {
        return (*this)[size_ - 1U];
    }

    Iterator begin() const {
        return Iterator(this, 0U);
    }

    Iterator end() const {
        return Iterator(this, size_);
    }

    std::vector<BoneWorldTransform> materialize() const {
        std::vector<BoneWorldTransform> transforms(size_);
        for (std::size_t index = 0; index < size_; ++index) {
            transforms[index] = (*this)[index];
        }
        return transforms;
    }

    operator std::vector<BoneWorldTransform>() const {
        return materialize();
    }

private:
    friend class Skeleton;

    BoneWorldTransformsView(
        const std::vector<float>* a,
        const std::vector<float>* b,
        const std::vector<float>* c,
        const std::vector<float>* d,
        const std::vector<float>* world_x,
        const std::vector<float>* world_y,
        std::size_t size)
        : a_(a),
          b_(b),
          c_(c),
          d_(d),
          world_x_(world_x),
          world_y_(world_y),
          size_(size) {}

    const std::vector<float>* a_{nullptr};
    const std::vector<float>* b_{nullptr};
    const std::vector<float>* c_{nullptr};
    const std::vector<float>* d_{nullptr};
    const std::vector<float>* world_x_{nullptr};
    const std::vector<float>* world_y_{nullptr};
    std::size_t size_{0U};
};

struct SlotState {
    std::string attachment_name;
    std::optional<std::size_t> attachment_skin_index;
    SlotColor color{};
    std::optional<SlotColor> dark_color;
};

struct MeshWorldVertex {
    double x{0.0};
    double y{0.0};
};

struct MeshAttachmentPose {
    std::size_t slot_index{0};
    std::string attachment_name;
    std::string region_name;
    std::vector<MeshWorldVertex> vertices;
    std::vector<std::size_t> triangles;
    std::vector<double> uvs;
};

struct MeshDeformState {
    std::string attachment_name;
    std::vector<double> vertex_offsets;
};

struct PointAttachmentPose {
    std::size_t slot_index{0};
    std::string attachment_name;
    AttachmentVertex position{};
    double rotation{0.0};
};

struct BoundingBoxAttachmentPose {
    std::size_t slot_index{0};
    std::string attachment_name;
    std::vector<AttachmentVertex> polygon;
};

struct ClippingAttachmentPose {
    std::size_t slot_index{0};
    std::string attachment_name;
    std::optional<std::size_t> end_slot_index;
    std::string end_slot_name;
    std::vector<AttachmentVertex> polygon;
};

class Skeleton;

class SkeletonBounds {
public:
    /**
     * @brief Rebuilds bounding-box poses from the skeleton's current attachments.
     * @param skeleton Skeleton to evaluate.
     * @param compute_aabb Whether to also recompute the aggregate AABB.
     */
    void update(const Skeleton& skeleton, bool compute_aabb = true);

    /**
     * @brief Tests whether a point lies inside any active bounding box.
     * @param x Point x coordinate.
     * @param y Point y coordinate.
     * @return `true` when the point is inside an active bounding box.
     */
    bool contains_point(double x, double y);
    /**
     * @brief Tests whether a point lies inside any active bounding box and reports the match.
     * @param x Point x coordinate.
     * @param y Point y coordinate.
     * @param bounding_box Receives the matching bounding box when one is found.
     * @return `true` when the point is inside an active bounding box.
     */
    bool contains_point(
        double x,
        double y,
        const BoundingBoxAttachmentPose** bounding_box);
    /**
     * @brief Tests whether a segment intersects any active bounding box.
     * @param x1 First segment endpoint x coordinate.
     * @param y1 First segment endpoint y coordinate.
     * @param x2 Second segment endpoint x coordinate.
     * @param y2 Second segment endpoint y coordinate.
     * @return `true` when the segment intersects an active bounding box.
     */
    bool intersects_segment(double x1, double y1, double x2, double y2);
    /**
     * @brief Tests whether a segment intersects any active bounding box and reports the match.
     * @param x1 First segment endpoint x coordinate.
     * @param y1 First segment endpoint y coordinate.
     * @param x2 Second segment endpoint x coordinate.
     * @param y2 Second segment endpoint y coordinate.
     * @param bounding_box Receives the matching bounding box when one is found.
     * @return `true` when the segment intersects an active bounding box.
     */
    bool intersects_segment(
        double x1,
        double y1,
        double x2,
        double y2,
        const BoundingBoxAttachmentPose** bounding_box);

    /// @brief Returns the most recent matching bounding box, if any.
    /// @return Pointer to the last matched bounding box, or `nullptr`.
    const BoundingBoxAttachmentPose* get_bounding_box() const;
    /// @brief Returns every active bounding box pose.
    /// @return Active bounding box list.
    const std::vector<BoundingBoxAttachmentPose>& bounding_boxes() const;
    /**
     * @brief Returns one bounding-box polygon by index.
     * @param bounding_box_index Bounding-box index to inspect.
     * @return Pointer to the polygon vertices, or `nullptr` when out of range.
     */
    const std::vector<AttachmentVertex>* get_polygon(std::size_t bounding_box_index) const;
    /**
     * @brief Returns one bounding-box polygon by attachment name.
     * @param attachment_name Attachment name to search.
     * @return Pointer to the polygon vertices, or `nullptr` when no match exists.
     */
    const std::vector<AttachmentVertex>* get_polygon(std::string_view attachment_name) const;

    /// @brief Reports whether an aggregate AABB has been computed.
    /// @return `true` when the aggregate AABB is valid.
    bool has_aabb() const;
    /// @brief Returns the aggregate AABB minimum x value.
    /// @return Minimum x coordinate.
    double min_x() const;
    /// @brief Returns the aggregate AABB minimum y value.
    /// @return Minimum y coordinate.
    double min_y() const;
    /// @brief Returns the aggregate AABB maximum x value.
    /// @return Maximum x coordinate.
    double max_x() const;
    /// @brief Returns the aggregate AABB maximum y value.
    /// @return Maximum y coordinate.
    double max_y() const;

private:
    std::vector<BoundingBoxAttachmentPose> bounding_boxes_;
    std::optional<std::size_t> last_bounding_box_index_;
    bool has_aabb_{false};
    double min_x_{0.0};
    double min_y_{0.0};
    double max_x_{0.0};
    double max_y_{0.0};
};

using AnimationEventCallback = std::function<void(const AnimationEvent& event)>;
using SkeletonErrorCallback = std::function<void(std::string_view message)>;

/**
 * @brief Samples the current sequence frame for a sequence attachment.
 * @param sequence Sequence attachment metadata to sample.
 * @param time_seconds Playback time in seconds.
 * @return Active frame index, or `std::nullopt` when the sequence has no frames.
 */
std::optional<std::size_t> sample_sequence_frame(
    const AttachmentSequenceData& sequence,
    double time_seconds);

/**
 * @brief Advances an animation state and applies it to a matching skeleton instance.
 * @param skeleton Mutable skeleton instance to update.
 * @param animation_state Playback state created from the same `SkeletonData`.
 * @param delta_seconds Frame delta in seconds.
 */
void update_instance(
    Skeleton& skeleton,
    AnimationState& animation_state,
    double delta_seconds);

class Skeleton {
public:
    // Mutable per-instance pose state. Skeleton is not internally
    // synchronized; use each instance from one thread at a time. Distinct
    // Skeleton instances that share the same immutable SkeletonData may update
    // concurrently from different threads.
    /**
     * @brief Creates mutable pose state for one shared `SkeletonData`.
     * @param data Shared immutable skeleton data used by this instance.
     */
    explicit Skeleton(std::shared_ptr<const SkeletonData> data);

    /// @brief Returns the immutable skeleton data used by this instance.
    /// @return Shared skeleton-data handle.
    const std::shared_ptr<const SkeletonData>& data() const;
    /**
     * @brief Installs an error callback for recoverable skeleton errors.
     * @param callback Callback invoked when runtime errors are reported.
     */
    void set_error_callback(SkeletonErrorCallback callback);
    /// @brief Returns the most recent runtime error, if any.
    /// @return Optional last-error string.
    const std::optional<std::string>& last_error() const;
    /// @brief Clears the stored last-error message.
    void clear_last_error();
    /**
     * @brief Sets global x/y scaling applied to the skeleton.
     * @param scale_x Scale applied on the x axis.
     * @param scale_y Scale applied on the y axis.
     */
    void set_scale(double scale_x, double scale_y);
    /// @brief Returns the current x scale applied to the skeleton.
    /// @return Skeleton x scale.
    double scale_x() const;
    /// @brief Returns the current y scale applied to the skeleton.
    /// @return Skeleton y scale.
    double scale_y() const;
    /**
     * @brief Sets whether animation and transform updates should run for this instance.
     * @param visible Visibility flag used by update throttling and rendering.
     */
    void set_visible(bool visible);
    /// @brief Reports whether the skeleton is visible.
    /// @return `true` when the skeleton participates in updates and rendering.
    bool visible() const;
    /**
     * @brief Sets the frame interval used for update throttling.
     * @param interval Number of frames between full updates. `1` disables throttling.
     */
    void set_update_interval(std::size_t interval);
    /// @brief Returns the current update-throttling interval.
    /// @return Number of frames between full updates.
    std::size_t update_interval() const;
    /// @brief Resets mutable pose state in preparation for animation application.
    void prepare_animation_pose();
    /// @brief Restores bones, slots, and draw order to setup pose.
    void set_to_setup_pose();
    /// @brief Resets accumulated physics state to setup pose.
    void reset_physics();
    /**
     * @brief Applies one animation at a specific time without event callbacks.
     * @param animation Animation to apply.
     * @param time Sample time in seconds.
     */
    void apply_animation(const AnimationData& animation, double time);
    /**
     * @brief Applies one animation over a time range and dispatches event callbacks.
     * @param animation Animation to apply.
     * @param previous_time Previous sample time in seconds.
     * @param time Current sample time in seconds.
     * @param event_callback Callback invoked for event keys crossed in the range.
     */
    void apply_animation(
        const AnimationData& animation,
        double previous_time,
        double time,
        const AnimationEventCallback& event_callback);
    /**
     * @brief Advances authored physics constraints for this instance.
     * @param delta_seconds Simulation step in seconds.
     */
    void update_physics(double delta_seconds);
    /**
     * @brief Sets global playback time for sequence attachments.
     * @param time_seconds Sequence playback time in seconds.
     */
    void set_attachment_playback_time(double time_seconds);
    /**
     * @brief Advances sequence-attachment playback time.
     * @param delta_seconds Time step in seconds.
     */
    void advance_attachment_playback(double delta_seconds);
    /// @brief Returns the current sequence-attachment playback time.
    /// @return Sequence playback time in seconds.
    double attachment_playback_time() const;
    /**
     * @brief Recomputes world transforms and optional constraint timing totals.
     * @param physics Physics evaluation mode to use during the solve.
     * @param timing_breakdown Optional output receiving transform and constraint timings.
     */
    void update_world_transforms(
        PhysicsMode physics = PhysicsMode::Pose,
        WorldTransformTimingBreakdown* timing_breakdown = nullptr);
    /**
     * @brief Returns the number of hot-path scratch-buffer growth allocations observed so far.
     * @return Cumulative hot-path allocation count for this skeleton instance.
     */
    std::size_t constraint_allocation_count() const;
    /// @brief Returns mutable-local bone pose state.
    /// @return Immutable bone-pose list.
    const std::vector<BonePose>& bone_poses() const;
    /// @brief Returns mutable-local bone pose state for in-place editing.
    /// @return Mutable bone-pose list.
    std::vector<BonePose>& bone_poses();
    /// @brief Returns computed world transforms.
    /// @return Immutable world-transform list.
    BoneWorldTransformsView bone_world_transforms() const;
    /// @brief Returns current slot state.
    /// @return Immutable slot-state list.
    const std::vector<SlotState>& slot_states() const;
    /// @brief Returns current slot state for in-place editing.
    /// @return Mutable slot-state list.
    std::vector<SlotState>& slot_states();
    /// @brief Returns current mesh deform state.
    /// @return Immutable mesh-deform list.
    const std::vector<MeshDeformState>& mesh_deform_states() const;
    /// @brief Returns current mesh deform state for in-place editing.
    /// @return Mutable mesh-deform list.
    std::vector<MeshDeformState>& mesh_deform_states();
    /// @brief Returns the current values of the IK constraints, in the order of the data.
    /// @return Immutable list of IK constraint values.
    const std::vector<IkConstraintState>& ik_constraint_states() const;
    /// @brief Returns the current mixes of the transform constraints, in the order of the data.
    /// @return Immutable list of transform constraint mixes.
    const std::vector<TransformConstraintState>& transform_constraint_states() const;
    /// @brief Returns final composed parameter values for this instance.
    const std::vector<double>& parameter_values() const;
    /// @brief Returns finite direct preview inputs before expression/lip composition and normalization.
    const std::vector<double>& direct_parameter_values() const;
    /// @brief Sets one direct parameter value by stable id.
    bool set_parameter_value(std::string_view id, double value);
    /// @brief Sets one direct parameter value by definition index.
    bool set_parameter_value(std::size_t index, double value);
    /// @brief Restores direct and final parameter values to authored defaults.
    void reset_parameters();
    /// @brief Returns the revision of the final composed parameter buffer.
    std::uint64_t parameter_revision() const;
    /// @brief Returns current draw order.
    /// @return Immutable draw-order list.
    const std::vector<std::size_t>& draw_order() const;
    /// @brief Returns current draw order for in-place editing.
    /// @return Mutable draw-order list.
    std::vector<std::size_t>& draw_order();
    /**
     * @brief Activates one skin by name, beside the default skin, and resets the slots to the
     *        setup pose.
     *
     * A slot shows its setup attachment when an active skin holds one of that name for it, or
     * else the only attachment that an active skin holds for it. A slot whose setup attachment
     * is empty, or is held only by skins that are not active, stays empty until an attachment
     * key fills it. A key may also name an attachment of a skin that is not active.
     * @param skin_name Skin name to activate.
     * @return `true` when the skin exists and activation succeeded.
     */
    bool set_skin(std::string_view skin_name);
    /**
     * @brief Activates a composed set of skins by name.
     * @param skin_names Skin names to compose in order.
     * @return `true` when every skin exists and composition succeeded.
     */
    bool set_skin_composition(const std::vector<std::string_view>& skin_names);
    /**
     * @brief Reports whether a bone is active under the current skin scopes.
     * @param bone_index Bone index to inspect.
     * @return `true` when the bone is currently active.
     */
    bool is_bone_active(std::size_t bone_index) const;
    /**
     * @brief Returns the current attachment resolved for one slot.
     * @param slot_index Slot index to inspect.
     * @return Current attachment, or `nullptr` when none is active.
     */
    const AttachmentData* current_attachment(std::size_t slot_index) const;
    /**
     * @brief Returns the current sequence frame for one slot, when applicable.
     * @param slot_index Slot index to inspect.
     * @return Current frame index, or `std::nullopt` when the slot is not a sequence attachment.
     */
    std::optional<std::size_t> current_sequence_frame(std::size_t slot_index) const;
    /**
     * @brief Returns the current region name resolved for one slot.
     * @param slot_index Slot index to inspect.
     * @return Region name, or an empty view when no region is active.
     */
    std::string_view current_region_name(std::size_t slot_index) const;
    /**
     * @brief Returns current mesh vertex offsets for one slot.
     * @param slot_index Slot index to inspect.
     * @return Vertex offset array, or `nullptr` when no deform data is active.
     */
    const std::vector<double>* current_mesh_vertex_offsets(std::size_t slot_index) const;
    /**
     * @brief Returns animation FFD combined with parameter shapes and deformers.
     * @param slot_index Slot index to inspect.
     * @return Final attachment-local offsets, or `nullptr` when no deformation is active.
     */
    const std::vector<double>* current_final_mesh_vertex_offsets(std::size_t slot_index) const;
    /// @brief Returns evaluated skeleton-local art-path states.
    const std::vector<EvaluatedArtPath>& current_art_paths() const;
    /// @brief Alias for current_art_paths().
    const std::vector<EvaluatedArtPath>& evaluated_art_paths() const {
        return current_art_paths();
    }
    /**
     * @brief Evaluates the current point attachment pose for one slot.
     * @param slot_index Slot index to inspect.
     * @return World-space point attachment pose, or `std::nullopt` when none is active.
     */
    std::optional<PointAttachmentPose> evaluate_current_point_attachment(std::size_t slot_index) const;
    /**
     * @brief Evaluates the current bounding-box attachment pose for one slot.
     * @param slot_index Slot index to inspect.
     * @return World-space bounding box pose, or `std::nullopt` when none is active.
     */
    std::optional<BoundingBoxAttachmentPose> evaluate_current_bounding_box_attachment(
        std::size_t slot_index) const;
    /**
     * @brief Evaluates the current clipping attachment pose for one slot.
     * @param slot_index Slot index to inspect.
     * @return World-space clipping pose, or `std::nullopt` when none is active.
     */
    std::optional<ClippingAttachmentPose> evaluate_current_clipping_attachment(
        std::size_t slot_index) const;
    /**
     * @brief Evaluates the current mesh attachment pose for one slot.
     * @param slot_index Slot index to inspect.
     * @return World-space mesh pose, or `std::nullopt` when none is active.
     */
    std::optional<MeshAttachmentPose> evaluate_current_mesh_attachment(std::size_t slot_index) const;

private:
    friend class AnimationState;
    friend class ParameterState;
    friend void update_instance(
        Skeleton& skeleton,
        AnimationState& animation_state,
        double delta_seconds);

    struct PhysicsBoneState {
        float ux{0.0f};
        float uy{0.0f};
        float cx{0.0f};
        float cy{0.0f};
        float tx{0.0f};
        float ty{0.0f};
        float x_offset{0.0f};
        float x_velocity{0.0f};
        float y_offset{0.0f};
        float y_velocity{0.0f};
        float rotate_offset{0.0f};
        float rotate_velocity{0.0f};
        float scale_offset{0.0f};
        float scale_velocity{0.0f};
    };
    static_assert(
        sizeof(PhysicsBoneState) == sizeof(float) * 14U,
        "PhysicsBoneState should pack down to fourteen floats.");

    struct PhysicsConstraintState {
        std::vector<PhysicsBoneState> bones;
        float remaining{0.0f};
        bool reset{true};
    };

    struct DisplayStateSnapshot {
        std::vector<BonePose> bone_poses;
        std::vector<float> bone_world_a;
        std::vector<float> bone_world_b;
        std::vector<float> bone_world_c;
        std::vector<float> bone_world_d;
        std::vector<float> bone_world_x;
        std::vector<float> bone_world_y;
        std::vector<SlotState> slot_states;
        std::vector<MeshDeformState> mesh_deform_states;
        std::vector<IkConstraintState> ik_constraint_states;
        std::vector<TransformConstraintState> transform_constraint_states;
        std::vector<std::size_t> draw_order;
        double attachment_playback_time{0.0};
    };

    struct UpdateThrottleState {
        std::size_t frames_since_update{0};
        double pending_delta_seconds{0.0};
        double last_full_update_delta_seconds{0.0};
        bool has_full_update_history{false};
        bool has_prediction{false};
        bool dirty{true};
        DisplayStateSnapshot source_snapshot;
        DisplayStateSnapshot target_snapshot;
    };

    void apply_setup_attachments();
    void apply_active_skin_attachments();
    bool apply_slot_attachment_keyframe(
        std::size_t slot_index,
        const std::optional<std::string>& attachment_name);
    bool apply_skin_indices(const std::vector<std::size_t>& skin_indices);
    void update_active_skin_scopes(const std::vector<std::size_t>& skin_indices);
    const AttachmentData* resolve_current_attachment(
        std::size_t slot_index,
        bool report_errors) const;
    void report_error(std::string message) const;
    void reset_physics_state();
    void reset_update_throttle_state();
    void capture_display_state(DisplayStateSnapshot* snapshot) const;
    void apply_interpolated_display_state(double alpha);
    void rebuild_predicted_display_state(
        const AnimationState& animation_state,
        double predicted_delta_seconds);
    SamplingContext& standalone_sampling_context(
        const AnimationData& animation,
        double sample_time);
    void begin_track_sampling_frame(std::size_t track_count);
    SamplingContext& track_sampling_context(
        std::size_t track_index,
        const void* owner,
        const AnimationData& animation,
        double sample_time);
    void end_track_sampling_frame(std::size_t active_track_count);

    struct TrackSamplingState {
        struct EntrySamplingContext {
            const void* owner{nullptr};
            SamplingContext sampling;
            std::size_t generation{0};
        };

        std::vector<EntrySamplingContext> entry_contexts;
    };

    struct ConstraintInputRevisionState {
        std::vector<std::size_t> input_revisions;
        std::vector<BoneTransform> output_local_poses;
        bool valid{false};
    };

    struct FinalMeshOffsetCache {
        const AttachmentData* attachment{nullptr};
        std::vector<double> animation_offsets;
        std::vector<std::uint64_t> parameter_revisions;
        std::vector<double> final_offsets;
        bool valid{false};
        bool has_offsets{false};
    };

    struct ArtPathEvaluationCache {
        std::vector<std::uint64_t> parameter_revisions;
        EvaluatedArtPath value;
        bool valid{false};
    };

    std::shared_ptr<const SkeletonData> data_;
    std::vector<BonePose> bone_poses_;
    std::vector<BonePose> input_pose_cache_;
    std::vector<float> bone_local_x_;
    std::vector<float> bone_local_y_;
    std::vector<float> bone_local_a_;
    std::vector<float> bone_local_b_;
    std::vector<float> bone_local_c_;
    std::vector<float> bone_local_d_;
    std::vector<float> bone_world_a_;
    std::vector<float> bone_world_b_;
    std::vector<float> bone_world_c_;
    std::vector<float> bone_world_d_;
    std::vector<float> bone_world_x_;
    std::vector<float> bone_world_y_;
    std::vector<BonePose> solved_poses_;
    std::vector<std::size_t> constraint_input_revisions_;
    std::vector<std::size_t> solved_local_pose_revisions_;
    std::vector<std::size_t> solved_applied_local_pose_revisions_;
    std::vector<std::size_t> solved_world_revisions_;
    std::vector<std::size_t> solved_applied_parent_world_revisions_;
    std::vector<std::uint64_t> constraint_dirty_bone_words_;
    std::vector<std::uint64_t> constraint_dirty_subtree_words_;
    std::vector<std::uint64_t> constraint_moved_subtree_words_;
    std::vector<std::vector<BoneTransform>> path_constraint_output_local_poses_;
    std::vector<ConstraintInputRevisionState> ik_constraint_revision_states_;
    std::vector<ConstraintInputRevisionState> transform_constraint_revision_states_;
    std::vector<AttachmentVertex> path_world_control_points_;
    std::vector<PathDistanceSample> path_distance_samples_;
    std::vector<SlotState> slot_states_;
    std::vector<MeshDeformState> mesh_deform_states_;
    std::vector<IkConstraintState> ik_constraint_states_;
    std::vector<TransformConstraintState> transform_constraint_states_;
    std::vector<double> direct_parameter_values_;
    std::vector<double> parameter_values_;
    std::vector<std::uint64_t> parameter_value_revisions_;
    std::uint64_t parameter_revision_{0};
    mutable std::vector<FinalMeshOffsetCache> final_mesh_offset_caches_;
    mutable std::vector<ArtPathEvaluationCache> art_path_evaluation_caches_;
    mutable std::vector<EvaluatedArtPath> evaluated_art_paths_;
    std::vector<std::size_t> draw_order_;
    std::vector<std::size_t> active_skin_indices_;
    std::vector<bool> active_bones_;
    std::vector<bool> active_ik_constraints_;
    std::vector<bool> active_path_constraints_;
    std::vector<bool> active_transform_constraints_;
    std::vector<bool> active_physics_constraints_;
    std::vector<PhysicsConstraintState> physics_constraint_states_;
    double scale_x_{1.0};
    double scale_y_{1.0};
    bool visible_{true};
    std::size_t update_interval_{1};
    double pending_physics_delta_seconds_{0.0};
    double attachment_playback_time_{0.0};
    SamplingContext standalone_sampling_context_;
    std::vector<TrackSamplingState> track_sampling_states_;
    std::size_t sampling_generation_{0};
    UpdateThrottleState update_throttle_state_{};
    std::size_t constraint_input_revision_{0};
    std::size_t constraint_scope_revision_{1};
    std::size_t solved_constraint_scope_revision_{0};
    double solved_constraint_scale_x_{1.0};
    double solved_constraint_scale_y_{1.0};
    std::vector<IkConstraintState> solved_ik_constraint_states_;
    std::vector<TransformConstraintState> solved_transform_constraint_states_;
    bool has_solved_constraint_state_{false};
    mutable SkeletonErrorCallback error_callback_;
    mutable std::optional<std::string> last_error_;
    std::size_t constraint_allocation_count_{0};

    void reset_to_setup_pose_state(bool reset_slots_and_draw_order);
    double normalize_parameter_value(std::size_t index, double value) const;
    bool apply_composed_parameter_values(const std::vector<double>& values);
};

struct SkeletonDataResult {
    std::shared_ptr<const SkeletonData> skeleton_data;
    std::optional<json::LoadError> error;

    /// @brief Reports whether skeleton loading succeeded.
    /// @return `true` when skeleton data is available; otherwise `false`.
    explicit operator bool() const {
        return skeleton_data != nullptr;
    }
};

struct BinaryAnimationOptimizationOptions {
    double rotation_error_tolerance_degrees{0.05};
    double translation_error_tolerance{0.25};
};

struct SkeletonBinaryInspection {
    std::uint64_t binary_version{0};
    bool has_optimized_animation_section{false};
    std::size_t animation_count{0};
    std::size_t rotate_channel_count{0};
    std::size_t translate_channel_count{0};
    std::size_t optimized_keyframe_count{0};
    bool keyframes_sorted_by_time_and_bone{false};
};

// `.mbin` stores the exact validated runtime document plus a versioned packed
// animation payload for quantized rotate/translate playback data.
/// @brief Returns the binary runtime skeleton file extension.
/// @return The `.mbin` file extension.
std::string_view skeleton_binary_extension();
/**
 * @brief Loads a runtime skeleton document from JSON or binary storage.
 * @param path Path to a `.mskl` or `.mbin` file.
 * @return Parsed runtime document or a load error.
 */
json::LoadResult load_skeleton_document(const std::filesystem::path& path);
/**
 * @brief Writes a runtime skeleton document to `.mbin`.
 * @param document Runtime JSON document to encode.
 * @param path Destination `.mbin` path.
 * @param options Quantization tolerances for packed animation channels.
 * @return Load-style error payload when encoding fails.
 */
std::optional<json::LoadError> write_skeleton_binary_document(
    const json::Document& document,
    const std::filesystem::path& path,
    const BinaryAnimationOptimizationOptions& options = {});
/**
 * @brief Inspects a `.mbin` file without constructing `SkeletonData`.
 * @param path Path to the `.mbin` file.
 * @param inspection_out Receives binary inspection details on success.
 * @return Load-style error payload when inspection fails.
 */
std::optional<json::LoadError> inspect_skeleton_binary(
    const std::filesystem::path& path,
    SkeletonBinaryInspection* inspection_out);

/**
 * @brief Loads immutable skeleton data from a parsed runtime document.
 * @param document Parsed runtime skeleton document.
 * @return Immutable skeleton data or a load error.
 */
SkeletonDataResult load_skeleton_data(const json::Document& document);
/**
 * @brief Loads immutable skeleton data from a `.mskl` or `.mbin` file.
 * @param path Path to the runtime skeleton asset.
 * @return Immutable skeleton data or a load error.
 */
SkeletonDataResult load_skeleton_data(const std::filesystem::path& path);

} // namespace marrow::runtime
