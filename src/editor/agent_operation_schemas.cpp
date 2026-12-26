// The arguments of every operation: its name, what it does, and the JSON Schema of its `args`.
// `marrow help <operation>` prints a row, src/cli/argument_check.cpp enforces it, and the agent
// socket does not look at it. Written by hand: this file is the only place that says it.
//
// - Use only the keywords that argument_check.cpp checks; tools/tests/test_marrow_cli.py names
//   them and fails on any other.
// - No operation lists `dry_run`: with `marrow` that is the option --dry-run.
// - A schema that several operations share is written once, in kSharedSchemas, and named where
//   it is used: {"$ref":"interpolation"}. Members beside "$ref" are added to the shared schema.
//   `marrow help` prints the schema with every reference written out.

#include "agent_dispatch_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <utility>

namespace marrow::editor {

namespace json = marrow::runtime::json;

namespace {

struct SharedSchema {
    std::string_view name;
    std::string_view schema_json;
};

constexpr SharedSchema kSharedSchemas[] = {
{"frames_per_second",
 R"json({
   "type":"number",
   "exclusiveMinimum":0,
   "description":"The frames of snap. Default: the frame rate of the project, 60 unless changed."})json"},
{"interpolation",
 R"json({
   "oneOf":[
     {
       "type":"string",
       "enum":["linear","stepped","ease","ease_in","ease_out","ease_in_out"],
       "description":"One of the six fixed curve presets: linear, stepped, ease [0.25, 0.1, 0.25, 1], ease_in [0.42, 0, 1, 1], ease_out [0, 0, 0.58, 1], ease_in_out [0.42, 0, 0.58, 1]."},
     {
       "type":"array",
       "prefixItems":[
         {"type":"number","minimum":0,"maximum":1},
         {"type":"number"},
         {"type":"number","minimum":0,"maximum":1},
         {"type":"number"}],
       "minItems":4,
       "maxItems":4}]})json"},
{"parameter_binding",
 R"json({
   "type":"object",
   "properties":{"parameter":{"type":"string","minLength":1},"axis":{"type":"string","enum":["x","y"]}},
   "required":["parameter","axis"],
   "additionalProperties":false})json"},
{"snap",
 R"json({"type":"boolean","default":false,"description":"Move to whole frames instead of the exact time."})json"},
{"timeline_keys",
 R"json({
   "type":"array",
   "items":{
     "oneOf":[
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"transform"},
           "bone":{"type":"string","minLength":1},
           "channel":{"type":"string","enum":["rotate","translate","scale","shear"]}},
         "required":["kind","animation","bone","channel","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"deform"},
           "slot":{"type":"string","minLength":1},
           "attachment":{"type":"string","minLength":1}},
         "required":["kind","animation","slot","attachment","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"draw_order"}},
         "required":["kind","animation","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"event"},
           "ordinal":{"type":"integer","minimum":0}},
         "required":["kind","animation","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"slot_color"},
           "slot":{"type":"string","minLength":1}},
         "required":["kind","animation","slot","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"slot_attachment"},
           "slot":{"type":"string","minLength":1}},
         "required":["kind","animation","slot","time"]},
       {
         "type":"object",
         "properties":{
           "animation":{"type":"string","minLength":1},
           "time":{"type":"number","minimum":0},
           "kind":{"type":"string","const":"inherit"},
           "bone":{"type":"string","minLength":1}},
         "required":["kind","animation","bone","time"]}]},
   "minItems":1,
   "maxItems":4096})json"},
{"transform_mix",
 R"json({"type":"number","description":"0 has no effect, 1 reaches the source; not limited to that range."})json"},
};

constexpr AgentOperationDoc kOperationDocs[] = {
{"operations.list",
 "List supported C++ agent operations and metadata",
 R"json({"type":"object","properties":{}})json"},
{"scene.describe",
 "Get information about the currently loaded scene",
 R"json({"type":"object","properties":{}})json"},
{"bones.list",
 "List all bones in the current skeleton",
 R"json({"type":"object","properties":{}})json"},
{"bones.describe",
 "List every bone in skeleton order with its parent and setup pose. Values are local to the "
 "parent, in the units set_transform takes. world is where that puts the bone, constraints "
 "included: its origin in the coordinates of render's frame, y pointing up, and as rotation the "
 "direction of its x axis in degrees counter-clockwise from the right. scale_x and scale_y are "
 "omitted when 1, shear_x and shear_y when 0, and inherit when normal.",
 R"json({"type":"object","properties":{},"additionalProperties":false})json"},
{"animation.list",
 "List all animations in the current skeleton",
 R"json({"type":"object","properties":{}})json"},
{"slots.list",
 "List all slots in the current skeleton",
 R"json({"type":"object","properties":{}})json"},
{"skins.list",
 "List skins and attachment counts",
 R"json({"type":"object","properties":{}})json"},
{"attachments.list",
 "List attachments, optionally filtered by skin and slot",
 R"json({"type":"object","properties":{"skin":{"type":"string"},"slot":{"type":"string"}}})json"},
{"constraints.list",
 "List IK, path, transform, and physics constraints",
 R"json({"type":"object","properties":{}})json"},
{"parameters.list",
 "List parameter definitions and groups with direct and final preview values.",
 R"json({"type":"object","properties":{},"additionalProperties":false})json"},
{"timeline.describe",
 "Describe timeline counts for one animation",
 R"json({"type":"object","properties":{"animation":{"type":"string"}},"required":["animation"]})json"},
{"timeline.keys",
 "List the keys of one animation with their values, lane by lane. A lane's kind and target "
 "together with a key's time select that key in the timeline.* and remove_* operations, and key "
 "values use the argument names of the matching set_* operation; rotate angles are absolute. "
 "interpolation is linear, stepped or [cx1, cy1, cx2, cy2]. interpolation_y is there where y has a "
 "curve of its own, as in a rig from Spine; no operation sets it, and setting interpolation on that "
 "key replaces both curves. kind, bone and slot narrow the list, "
 "and a lane must match all that are given. Deform keys carry offsets only with include_offsets. "
 "A lane whose only key sits at time 0 and equals the setup pose is not listed, as in the GUI "
 "timeline. loop_sync marks a lane whose last key timeline.set_loop_sync keeps equal to the "
 "first.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "kind":{
       "type":"string",
       "enum":["transform","inherit","slot_attachment","slot_color","deform","draw_order","event"]},
     "bone":{"type":"string","description":"Only transform and inherit lanes of this bone."},
     "slot":{
       "type":"string",
       "description":"Only slot_attachment, slot_color and deform lanes of this slot."},
     "include_offsets":{"type":"boolean"}},
   "required":["animation"],
   "additionalProperties":false})json"},
{"mesh.describe",
 "Describe one mesh attachment",
 R"json({
   "type":"object",
   "properties":{"skin":{"type":"string"},"slot":{"type":"string"},"attachment":{"type":"string"}},
   "required":["skin","slot","attachment"]})json"},
{"project.diagnostics",
 "Return structured project diagnostics: the legacy error/warning/dirty/review-queue summary "
 "plus an issues list, each issue carrying a stable code, severity, identity, message, typed "
 "navigation target and an optional safe-fix id",
 R"json({"type":"object","properties":{}})json"},
{"export.preview",
 "Preview runtime export targets without writing files",
 R"json({"type":"object","properties":{"binary":{"type":"boolean"}}})json"},
{"runtime.validate",
 "Build current project runtime data and return consistency diagnostics",
 R"json({"type":"object","properties":{}})json"},
{"compare_runtime_export",
 "Temporarily export JSON/binary runtime assets and compare roundtrip metrics",
 R"json({"type":"object","properties":{"binary":{"type":"boolean"}}})json"},
{"agent.permissions.describe",
 "Describe agent permission state, pause state, and pending reviews",
 R"json({"type":"object","properties":{}})json"},
{"agent.pause",
 "Pause mutating and management operations",
 R"json({"type":"object","properties":{}})json"},
{"agent.resume",
 "Resume mutating and management operations",
 R"json({"type":"object","properties":{}})json"},
{"agent.terminate",
 "Terminate the current agent session and clear the running operation marker",
 R"json({"type":"object","properties":{}})json"},
{"undo",
 "Undo the last action in Marrow editor",
 R"json({"type":"object","properties":{}})json"},
{"redo",
 "Redo the last undone action in Marrow editor",
 R"json({"type":"object","properties":{}})json"},
{"batch",
 "Apply a list of edit operations in order as one undo step, or none of them. When a command "
 "fails, everything before it is undone and the error names the command by its 0-based index. A "
 "command that finds its state already in place is listed in unchanged and does not fail the "
 "batch. changes reports the animations and keys that differ afterwards, side effects included: "
 "before is null for an added key, after for a removed one. At most 64 keys are listed, "
 "key_count is the full number. Other edits only show in project_changed and preview_changed. "
 "results holds what the commands themselves answered and is left out of a batch of more than "
 "20. With dry_run the commands run and the same report is returned, then everything is undone. "
 "undo, redo and batch cannot be commands.",
 R"json({
   "type":"object",
   "properties":{
     "commands":{
       "type":"array",
       "minItems":1,
       "maxItems":2000,
       "items":{
         "type":"object",
         "properties":{
           "op":{"type":"string","description":"An operation of category edit."},
           "args":{"type":"object","description":"Its arguments, without dry_run."}},
         "required":["op"],
         "additionalProperties":false}},
     "label":{"type":"string","description":"Name of the undo step."}},
   "required":["commands"],
   "additionalProperties":false})json"},
{"parameter.set",
 "Set one direct parameter preview value without dirtying or serializing the project.",
 R"json({
   "type":"object",
   "properties":{"id":{"type":"string","minLength":1},"value":{"type":"number"}},
   "required":["id","value"],
   "additionalProperties":false})json"},
{"deformer.create",
 "Create and validate one complete warp or rotation deformer.",
 R"json({
   "type":"object",
   "properties":{
     "deformer":{
       "oneOf":[
         {
           "type":"object",
           "properties":{
             "id":{"type":"string","minLength":1},
             "name":{"type":"string","minLength":1},
             "parent":{"type":"string","minLength":1},
             "target_slots":{"type":"array","items":{"type":"string","minLength":1},"uniqueItems":true},
             "kind":{"type":"string","const":"warp"},
             "parameter_bindings":{
               "type":"array",
               "prefixItems":[{"$ref":"parameter_binding"},{"$ref":"parameter_binding"}],
               "minItems":2,
               "maxItems":2},
             "grid_cols":{"type":"integer","minimum":2},
             "grid_rows":{"type":"integer","minimum":2},
             "control_points":{"type":"array","items":{"type":"number"},"minItems":8},
             "keyforms":{
               "type":"array",
               "minItems":4,
               "items":{
                 "type":"object",
                 "properties":{
                   "x":{"type":"number"},
                   "y":{"type":"number"},
                   "control_points":{"type":"array","items":{"type":"number"},"minItems":8}},
                 "required":["x","y","control_points"]}}},
           "required":[
             "id",
             "name",
             "kind",
             "target_slots",
             "parameter_bindings",
             "grid_cols",
             "grid_rows",
             "control_points",
             "keyforms"]},
         {
           "type":"object",
           "properties":{
             "id":{"type":"string","minLength":1},
             "name":{"type":"string","minLength":1},
             "parent":{"type":"string","minLength":1},
             "target_slots":{"type":"array","items":{"type":"string","minLength":1},"uniqueItems":true},
             "kind":{"type":"string","const":"rotation"},
             "parameter_bindings":{
               "type":"array",
               "items":{
                 "type":"object",
                 "properties":{
                   "parameter":{"type":"string","minLength":1},
                   "axis":{"type":"string","enum":["angle"]}},
                 "required":["parameter","axis"],
                 "additionalProperties":false},
               "minItems":1,
               "maxItems":1},
             "pivot":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
             "influence":{"type":"number","minimum":0,"maximum":1},
             "keyforms":{
               "type":"array",
               "minItems":1,
               "items":{
                 "type":"object",
                 "properties":{"value":{"type":"number"},"angle":{"type":"number"}},
                 "required":["value","angle"]}}},
           "required":["id","name","kind","target_slots","parameter_bindings","pivot","influence","keyforms"]}]}},
   "required":["deformer"],
   "additionalProperties":false})json"},
{"keyform.capture",
 "Capture one deformer keyform at the current preview parameter coordinate.",
 R"json({
   "type":"object",
   "properties":{"deformer":{"type":"string","minLength":1},"replace":{"type":"boolean","default":false}},
   "required":["deformer"],
   "additionalProperties":false})json"},
{"expression.create",
 "Create and validate one complete expression definition.",
 R"json({
   "type":"object",
   "properties":{
     "expression":{
       "type":"object",
       "properties":{
         "id":{"type":"string","minLength":1},
         "name":{"type":"string","minLength":1},
         "targets":{
           "type":"array",
           "minItems":1,
           "items":{
             "type":"object",
             "properties":{"parameter":{"type":"string","minLength":1},"value":{"type":"number"}},
             "required":["parameter","value"],
             "additionalProperties":false}},
         "duration":{"type":"number","minimum":0},
         "blend":{"type":"string","enum":["additive","override"]},
         "priority":{"type":"integer"},
         "reset_policy":{"type":"string","enum":["restore","hold"]}},
       "required":["id","name","targets","duration","blend","priority","reset_policy"]}},
   "required":["expression"],
   "additionalProperties":false})json"},
{"lip_sync.map",
 "Upsert one lip-sync mapping by target parameter.",
 R"json({
   "type":"object",
   "properties":{
     "mapping":{
       "type":"object",
       "properties":{
         "source":{"type":"string","enum":["amplitude","phoneme"]},
         "parameter":{"type":"string","minLength":1},
         "scale":{"type":"number"},
         "bias":{"type":"number"},
         "attack":{"type":"number","minimum":0},
         "release":{"type":"number","minimum":0},
         "smoothing":{"type":"number","minimum":0},
         "phoneme_map":{"type":"object","additionalProperties":{"type":"number"}}},
       "required":["source","parameter"]}},
   "required":["mapping"],
   "additionalProperties":false})json"},
{"animation.create",
 "Create an empty animation in the project animation edit log.",
 R"json({"type":"object","properties":{"name":{"type":"string","minLength":1}},"required":["name"]})json"},
{"animation.duplicate",
 "Deep-copy an effective animation under a new name.",
 R"json({
   "type":"object",
   "properties":{"source":{"type":"string","minLength":1},"name":{"type":"string","minLength":1}},
   "required":["source","name"]})json"},
{"animation.rename",
 "Rename an animation and cascade project references.",
 R"json({
   "type":"object",
   "properties":{"from":{"type":"string","minLength":1},"to":{"type":"string","minLength":1}},
   "required":["from","to"]})json"},
{"animation.delete",
 "Delete an animation unless it is the last remaining animation.",
 R"json({"type":"object","properties":{"name":{"type":"string","minLength":1}},"required":["name"]})json"},
{"animation.set_duration",
 "Set one animation's explicit duration in seconds without allowing it to end before its last "
 "authored key.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string","minLength":1},"duration":{"type":"number","minimum":0}},
   "required":["animation","duration"],
   "additionalProperties":false})json"},
{"timeline.retime_keyframes",
 "Shift timeline keys by one delta, all of them or none. The operation refuses a delta that "
 "would take a key before time 0 or as far as another key of its timeline, and the message says "
 "how far the keys can go. A key that synchronization with the loop keeps in place cannot move.",
 R"json({
   "type":"object",
   "properties":{
     "delta":{"type":"number"},
     "keys":{"$ref":"timeline_keys"},
     "snap":{"$ref":"snap"},
     "frames_per_second":{"$ref":"frames_per_second"}},
   "required":["delta","keys"]})json"},
{"timeline.set_interpolation",
 "Replace the outgoing easing of timeline keys. The easing is shared by every component of a "
 "key, so this never creates per-component curves. Bezier x control points must stay in [0, 1]; "
 "finite y overshoot is allowed. A dry run reports each key's current curve without mutating.",
 R"json({
   "type":"object",
   "properties":{
     "keys":{
       "type":"array",
       "items":{
         "oneOf":[
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "time":{"type":"number","minimum":0},
               "kind":{"type":"string","const":"transform"},
               "bone":{"type":"string","minLength":1},
               "channel":{"type":"string","enum":["rotate","translate","scale","shear"]}},
             "required":["kind","animation","bone","channel","time"]},
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "time":{"type":"number","minimum":0},
               "kind":{"type":"string","const":"deform"},
               "slot":{"type":"string","minLength":1},
               "attachment":{"type":"string","minLength":1}},
             "required":["kind","animation","slot","attachment","time"]},
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "time":{"type":"number","minimum":0},
               "kind":{"type":"string","const":"slot_color"},
               "slot":{"type":"string","minLength":1}},
             "required":["kind","animation","slot","time"]}]},
       "minItems":1,
       "maxItems":4096},
     "interpolation":{"$ref":"interpolation"}},
   "required":["keys","interpolation"]})json"},
{"timeline.set_curve_mode",
 "Record manual or automatic curve intent on transform and slot-colour timeline keys. An "
 "automatic key's easing is recomputed from the driver's neighbouring keys whenever they move, "
 "and never overshoots its segment endpoints; dragging a handle, applying a preset, or writing "
 "an absolute easing switches that segment back to manual. `driver` names which scalar series "
 "drives the computation and is rejected with `manual`; omitted, it is the family's "
 "lowest-indexed component. Deform keys have no automatic mode. A dry run reports each key's "
 "current mode, driver, and curve without mutating.",
 R"json({
   "type":"object",
   "properties":{
     "keys":{
       "type":"array",
       "items":{
         "oneOf":[
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "time":{"type":"number","minimum":0},
               "kind":{"type":"string","const":"transform"},
               "bone":{"type":"string","minLength":1},
               "channel":{"type":"string","enum":["rotate","translate","scale","shear"]}},
             "required":["kind","animation","bone","channel","time"]},
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "time":{"type":"number","minimum":0},
               "kind":{"type":"string","const":"slot_color"},
               "slot":{"type":"string","minLength":1}},
             "required":["kind","animation","slot","time"]}]},
       "minItems":1,
       "maxItems":4096},
     "mode":{"type":"string","enum":["manual","auto"]},
     "driver":{"type":"string","enum":["angle","x","y","r","g","b","a"]}},
   "required":["keys","mode"]})json"},
{"timeline.set_loop_sync",
 "Enable or disable loop-boundary synchronization on whole transform, slot-colour, and deform "
 "timelines. An opted-in lane always carries exactly one managed key at the animation's explicit "
 "duration whose value and easing mirror that lane's key at time zero, so a looping clip wraps "
 "without a pop, and the editor re-establishes that on every edit. Enabling requires an explicit "
 "clip duration of at least one millisecond and a key exactly at time zero, and creates or "
 "adopts the managed key immediately. Disabling evaluates no prerequisite and leaves the managed "
 "key in place as an ordinary key. Draw-order, event, and slot-attachment lanes are piecewise "
 "constant and are not supported. Lane entries carry no `time`. A dry run reports each lane's "
 "current flag and boundary key, and the resulting one, without mutating.",
 R"json({
   "type":"object",
   "properties":{
     "lanes":{
       "type":"array",
       "items":{
         "oneOf":[
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "kind":{"type":"string","const":"transform"},
               "bone":{"type":"string","minLength":1},
               "channel":{"type":"string","enum":["rotate","translate","scale","shear"]}},
             "required":["kind","animation","bone","channel"]},
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "kind":{"type":"string","const":"slot_color"},
               "slot":{"type":"string","minLength":1}},
             "required":["kind","animation","slot"]},
           {
             "type":"object",
             "properties":{
               "animation":{"type":"string","minLength":1},
               "kind":{"type":"string","const":"deform"},
               "slot":{"type":"string","minLength":1},
               "attachment":{"type":"string","minLength":1}},
             "required":["kind","animation","slot","attachment"]}]},
       "minItems":1,
       "maxItems":4096},
     "enabled":{"type":"boolean"}},
   "required":["lanes","enabled"]})json"},
{"timeline.scale_key_times",
 "Scale the times of a timeline key selection about one edge of its own range. `pivot` names "
 "which edge stays fixed -- \"start\" pins the earliest selected time and moves the late edge, "
 "\"end\" pins the latest and moves the early edge -- and every selected key lands at pivot + "
 "(time - pivot) * scale, so the pivot key never moves. Only finite, strictly positive ratios "
 "are accepted; there is no time reversal. As in timeline.retime_keyframes, a collision REJECTS "
 "the whole call: any projected pair that would fall closer than the family's one-millisecond "
 "minimum -- including a selected key intruding on an unselected neighbour -- leaves the project "
 "untouched. Only a jump may get shorter: a stepped transform key that is closer than that to the "
 "next one already, as the Spine import writes it. "
 "Event keys sharing a time move together, and a selection naming only part of such a "
 "tie is rejected by name. Every key must belong to one animation, and a key pinned by loop "
 "synchronization rejects. `snap` reshapes the ratio so the MOVED EDGE ONLY lands on a frame "
 "boundary, leaving interior keys where the ratio puts them. A dry run reports the pivot, both "
 "spans, and each key's previous and resulting time without mutating.",
 R"json({
   "type":"object",
   "properties":{
     "keys":{"$ref":"timeline_keys"},
     "scale":{"type":"number","exclusiveMinimum":0},
     "pivot":{"type":"string","enum":["start","end"]},
     "snap":{"$ref":"snap"},
     "frames_per_second":{"$ref":"frames_per_second"}},
   "required":["keys","scale","pivot"]})json"},
{"save",
 "Save the project. In a running editor this queues a request that somebody approves there. The "
 "marrow command does so only while the editor holds unsaved changes; otherwise it saves at "
 "once, inside the project's directory only, and returns the path and a backup holding what the "
 "file held before.",
 R"json({
   "type":"object",
   "properties":{
     "path":{
       "type":"string",
       "description":"Optional, only for the marrow command: save to this .marrow file instead of the project's own."}}})json"},
{"export_runtime",
 "Export the runtime assets (.mskl, .matl, optional .mbin) to the project's export directory. In "
 "a running editor this queues a request that somebody approves there. The marrow command "
 "exports at once, inside the project's directory only, and lists the files.",
 R"json({
   "type":"object",
   "properties":{
     "binary":{"type":"boolean","description":"Optional: Export as binary (.mbin) instead of JSON (.mskl)"}}})json"},
{"set_transform",
 "Set a keyframe for a bone's transform at a specific time. rotate needs angle; translate, scale "
 "and shear need x, y or both, and the one left out keeps its value: that of the key at that "
 "time or, where there is none, the one the animation has there. All values are local to the "
 "parent bone and replace the setup value instead of adding to it, as bones.describe and "
 "timeline.keys print them. The y axis points up.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "bone":{"type":"string"},
     "channel":{"type":"string","enum":["rotate","translate","scale","shear"]},
     "time":{"type":"number","minimum":0},
     "angle":{"type":"number","description":"Rotation in degrees, growing counter-clockwise."},
     "x":{
       "type":"number",
       "description":"translate: position on the parent's x axis. scale: factor, 1 for the size as drawn. shear: degrees."},
     "y":{"type":"number","description":"The same for y."},
     "interpolation":{
       "$ref":"interpolation",
       "description":"The easing from this key to the next. Left out, a key that exists keeps its easing and a new one is linear."},
     "merge":{"type":"boolean"}},
   "required":["animation","bone","channel","time"]})json"},
{"set_draw_order_keyframe",
 "Create or replace a draw-order keyframe with the complete slot stack.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "slots":{
       "type":"array",
       "items":{"type":"string"},
       "description":"Every skeleton slot exactly once, in draw order."},
     "merge":{"type":"boolean"}},
   "required":["animation","time","slots"]})json"},
{"remove_draw_order_keyframe",
 "Remove a draw-order keyframe at an exact time.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string"},"time":{"type":"number"}},
   "required":["animation","time"]})json"},
{"remove_transform_keyframe",
 "Remove a transform keyframe for a bone at a specific time.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "bone":{"type":"string"},
     "channel":{"type":"string","enum":["rotate","translate","scale","shear"]},
     "time":{"type":"number"}},
   "required":["animation","bone","channel","time"]})json"},
{"edit_ik_constraint",
 "Edit properties of an IK constraint.",
 R"json({
   "type":"object",
   "properties":{
     "name":{"type":"string"},
     "target":{"type":["string","null"]},
     "mix":{"type":["number","null"],"minimum":0,"maximum":1},
     "bend_positive":{"type":["boolean","null"]},
     "softness":{"type":["number","null"],"minimum":0},
     "compress":{"type":["boolean","null"]},
     "stretch":{"type":["boolean","null"]},
     "bone_names":{"type":"array","items":{"type":"string"}},
     "merge":{"type":"boolean"}},
   "required":["name"]})json"},
{"edit_path_constraint",
 "Partially edit a path constraint using project constraint-edit fields.",
 R"json({
   "type":"object",
   "properties":{
     "name":{"type":"string"},
     "slot":{"type":"string"},
     "bone_names":{"type":"array","items":{"type":"string"}},
     "bones":{"type":"array","items":{"type":"string"}},
     "position":{"type":"number","minimum":0,"maximum":1},
     "spacing":{"type":"number","minimum":0},
     "spacing_mode":{"type":"string","enum":["length","percent"]},
     "rotate_mix":{"type":"number","minimum":0,"maximum":1},
     "translate_mix":{"type":"number","minimum":0,"maximum":1},
     "merge":{"type":"boolean"}},
   "required":["name"]})json"},
{"edit_transform_constraint",
 "Partially edit a transform constraint using project constraint-edit fields.",
 R"json({
   "type":"object",
   "properties":{
     "name":{"type":"string"},
     "source":{"type":"string"},
     "bone_names":{"type":"array","items":{"type":"string"}},
     "bones":{"type":"array","items":{"type":"string"}},
     "rotate_mix":{"$ref":"transform_mix"},
     "translate_mix":{"$ref":"transform_mix"},
     "scale_mix":{"$ref":"transform_mix"},
     "shear_mix":{"$ref":"transform_mix"},
     "offset":{
       "type":"object",
       "properties":{
         "rotation":{"type":"number"},
         "x":{"type":"number"},
         "y":{"type":"number"},
         "scale_x":{"type":"number"},
         "scale_y":{"type":"number"},
         "shear_x":{"type":"number"},
         "shear_y":{"type":"number"}}},
     "merge":{"type":"boolean"}},
   "required":["name"]})json"},
{"edit_physics_constraint",
 "Partially edit a physics constraint using project constraint-edit fields.",
 R"json({
   "type":"object",
   "properties":{
     "name":{"type":"string"},
     "bone_names":{"type":"array","items":{"type":"string"}},
     "bones":{"type":"array","items":{"type":"string"}},
     "step":{"type":"number","exclusiveMinimum":0},
     "x":{"type":"number","minimum":0},
     "y":{"type":"number","minimum":0},
     "rotate":{"type":"number","minimum":0},
     "scale_x":{"type":"number","minimum":0},
     "shear_x":{"type":"number","minimum":0},
     "limit":{"type":"number","minimum":0},
     "inertia":{"type":"number","minimum":0,"maximum":1},
     "damping":{"type":"number","minimum":0},
     "strength":{"type":"number","minimum":0},
     "mass_inverse":{"type":"number","minimum":0},
     "gravity":{"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"}}},
     "wind":{"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"}}},
     "mix":{"type":"number","minimum":0,"maximum":1},
     "merge":{"type":"boolean"}},
   "required":["name"]})json"},
{"constraint.rename",
 "Rename one constraint and cascade its skin references.",
 R"json({
   "type":"object",
   "properties":{
     "family":{"type":"string","enum":["ik","path","transform","physics"]},
     "from":{"type":"string","minLength":1},
     "to":{"type":"string","minLength":1}},
   "required":["family","from","to"],
   "additionalProperties":false})json"},
{"constraint.delete",
 "Delete one constraint and prune it from every skin that names it.",
 R"json({
   "type":"object",
   "properties":{
     "family":{"type":"string","enum":["ik","path","transform","physics"]},
     "name":{"type":"string","minLength":1}},
   "required":["family","name"],
   "additionalProperties":false})json"},
{"set_event_keyframe",
 "Create or replace an event keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "event":{"type":"string"},
     "int":{"type":"integer","minimum":-2147483648,"maximum":2147483647},
     "float":{"type":"number"},
     "string":{"type":"string"},
     "audio_path":{"type":"string"},
     "volume":{"type":"number"},
     "balance":{"type":"number"}},
   "required":["animation","time","event"]})json"},
{"remove_event_keyframe",
 "Remove an event keyframe.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string"},"time":{"type":"number"},"event":{"type":"string"}},
   "required":["animation","time","event"]})json"},
{"set_deform_keyframe",
 "Create or replace a mesh deform keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "offsets":{"type":"array","items":{"type":"number"},"maxItems":65536},
     "interpolation":{"$ref":"interpolation"}},
   "required":["animation","slot","attachment","time","offsets"]})json"},
{"remove_deform_keyframe",
 "Remove a mesh deform keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "time":{"type":"number"}},
   "required":["animation","slot","attachment","time"]})json"},
{"set_vertex_weights",
 "Set weighted-mesh influences for selected vertices.",
 R"json({
   "type":"object",
   "properties":{
     "skin":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "vertices":{
       "type":"array",
       "items":{
         "type":"object",
         "properties":{
           "index":{"type":"integer","minimum":0},
           "influences":{
             "type":"array",
             "items":{
               "type":"object",
               "properties":{
                 "bone":{"type":"string"},
                 "x":{"type":"number"},
                 "y":{"type":"number"},
                 "weight":{"type":"number"}},
               "required":["bone","x","y","weight"]},
             "minItems":1,
             "maxItems":4}},
         "required":["index","influences"]},
       "minItems":1},
     "normalize":{
       "type":"boolean",
       "description":"Deprecated. Weight writes are always canonicalized, so true and omission behave as before and an explicit false is rejected with invalid_request."}},
   "required":["skin","slot","attachment","vertices"]})json"},
{"normalize_weights",
 "Canonicalize weighted-mesh influences for an attachment: drop non-positive weights, merge "
 "duplicate bones, sort by descending weight then skeleton order, cap at four, and normalize the "
 "sum.",
 R"json({
   "type":"object",
   "properties":{
     "skin":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "vertices":{
       "type":"array",
       "items":{"type":"integer","minimum":0},
       "minItems":1,
       "description":"Vertex indices to normalize. Absent means every vertex."}},
   "required":["skin","slot","attachment"]})json"},
{"mesh.rebind_weights",
 "Re-express weighted-mesh bind offsets in each bone's setup frame without changing which bones "
 "influence a vertex, any weight, or mesh topology.",
 R"json({
   "type":"object",
   "properties":{
     "skin":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "vertices":{
       "type":"array",
       "items":{"type":"integer","minimum":0},
       "minItems":1,
       "description":"Vertex indices to rebind. Absent means every vertex."}},
   "required":["skin","slot","attachment"]})json"},
{"mesh.generate_weights",
 "Generate deterministic top-four weights for a weighted mesh from an explicit candidate-bone "
 "list, using inverse-square distance to each candidate's setup-pose bone segment.",
 R"json({
   "type":"object",
   "properties":{
     "skin":{"type":"string"},
     "slot":{"type":"string"},
     "attachment":{"type":"string"},
     "bones":{
       "type":"array",
       "items":{"type":"string"},
       "minItems":1,
       "description":"Candidate bone names. Required; never expanded to the whole skeleton."},
     "vertices":{
       "type":"array",
       "items":{"type":"integer","minimum":0},
       "minItems":1,
       "description":"Vertex indices to regenerate. Absent means every vertex."}},
   "required":["skin","slot","attachment","bones"]})json"},
{"set_slot_color_keyframe",
 "Create or replace a slot RGBA color keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "slot":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "color":{
       "type":"object",
       "properties":{
         "r":{"type":"number","minimum":0,"maximum":1},
         "g":{"type":"number","minimum":0,"maximum":1},
         "b":{"type":"number","minimum":0,"maximum":1},
         "a":{"type":"number","minimum":0,"maximum":1}},
       "required":["r","g","b","a"]},
     "interpolation":{"$ref":"interpolation"}},
   "required":["animation","slot","time","color"]})json"},
{"remove_slot_color_keyframe",
 "Remove a slot color keyframe.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string"},"slot":{"type":"string"},"time":{"type":"number"}},
   "required":["animation","slot","time"]})json"},
{"set_attachment_keyframe",
 "Create or replace a slot attachment keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "slot":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "attachment":{"type":["string","null"]}},
   "required":["animation","slot","time","attachment"]})json"},
{"remove_attachment_keyframe",
 "Remove a slot attachment keyframe.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string"},"slot":{"type":"string"},"time":{"type":"number"}},
   "required":["animation","slot","time"]})json"},
{"set_inherit_keyframe",
 "Create or replace a stepped bone inherit keyframe.",
 R"json({
   "type":"object",
   "properties":{
     "animation":{"type":"string"},
     "bone":{"type":"string"},
     "time":{"type":"number","minimum":0},
     "inherit":{
       "type":"string",
       "enum":["normal","onlyTranslation","noRotationOrReflection","noScale","noScaleOrReflection"]}},
   "required":["animation","bone","time","inherit"]})json"},
{"remove_inherit_keyframe",
 "Remove a stepped bone inherit keyframe by exact time.",
 R"json({
   "type":"object",
   "properties":{"animation":{"type":"string"},"bone":{"type":"string"},"time":{"type":"number"}},
   "required":["animation","bone","time"]})json"},
{"import.spine_json",
 "Validate or queue a reviewed Spine JSON import.",
 R"json({
   "type":"object",
   "properties":{"input":{"type":"string"},"output":{"type":"string"},"skeleton_output":{"type":"string"}},
   "required":["input"]})json"},
{"import.spine_atlas",
 "Validate or queue a reviewed Spine atlas import.",
 R"json({
   "type":"object",
   "properties":{"input":{"type":"string"},"output":{"type":"string"},"atlas_output":{"type":"string"}},
   "required":["input"]})json"},
{"import.psd_layers",
 "Plan or queue a reviewed PSD reimport of the project's own bundle. Returns scene_delta.plan "
 "with the ordered layer rows and the added/updated/missing counts. 'output' and 'atlas_output' "
 "are optional and must name the project's own skeleton and atlas; any other path is refused "
 "with not_project_bundle. Approval is editor-only, following agent.resume's precedent.",
 R"json({
   "type":"object",
   "properties":{
     "input":{"type":"string"},
     "output":{"type":"string"},
     "skeleton_output":{"type":"string"},
     "atlas_output":{"type":"string"},
     "staging_root":{"type":"string"}},
   "required":["input"]})json"},
{"atlas.pack",
 "Validate or queue a reviewed atlas pack operation.",
 R"json({"type":"object","properties":{"output":{"type":"string"},"atlas_output":{"type":"string"}}})json"},
};

/// Writes out every reference in `schema`. False when one names no shared schema.
bool write_out_references(json::Value* schema) {
    if (schema->is_array()) {
        for (json::Value& item : schema->as_array()) {
            if (!write_out_references(&item)) {
                return false;
            }
        }
        return true;
    }
    if (!schema->is_object()) {
        return true;
    }
    json::Value::Object& members = schema->as_object();
    if (const auto reference = members.find("$ref"); reference != members.end()) {
        const json::Value& name = reference->second;
        const SharedSchema* shared = std::find_if(
            std::begin(kSharedSchemas), std::end(kSharedSchemas), [&](const SharedSchema& entry) {
                return name.is_string() && name.as_string() == entry.name;
            });
        json::LoadResult parsed = shared != std::end(kSharedSchemas)
            ? json::parse_document(shared->schema_json)
            : json::LoadResult{};
        if (!parsed || !parsed.document->root.is_object()) {
            return false;
        }
        members.erase(reference);
        // What the place says itself wins over the shared schema.
        members.merge(parsed.document->root.as_object());
    }
    for (auto& [name, value] : members) {
        if (!write_out_references(&value)) {
            return false;
        }
    }
    return true;
}

} // namespace

const AgentOperationDoc* find_agent_operation_doc(std::string_view name) noexcept {
    for (const AgentOperationDoc& doc : kOperationDocs) {
        if (doc.name == name) {
            return &doc;
        }
    }
    return nullptr;
}

json::Value agent_operation_args_schema(const AgentOperationDoc& doc) {
    json::LoadResult parsed = json::parse_document(doc.args_schema_json);
    if (!parsed || !write_out_references(&parsed.document->root)) {
        return {};
    }
    return std::move(parsed.document->root);
}

namespace agent_detail {

const AgentOperationDoc* operation_docs() noexcept {
    return kOperationDocs;
}

std::size_t operation_doc_count() noexcept {
    return std::size(kOperationDocs);
}

} // namespace agent_detail

} // namespace marrow::editor
