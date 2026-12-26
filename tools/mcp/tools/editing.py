import mcp.types as types

_NOT_NEGATIVE = {"type": "number", "minimum": 0}
_FROM_0_TO_1 = {"type": "number", "minimum": 0, "maximum": 1}
_TRANSFORM_MIX = {
    "type": "number",
    "description": "0 has no effect, 1 reaches the source; not limited to that range.",
}
_VERTEX_INDEX = {"type": "integer", "minimum": 0}
_SNAP = {
    "type": "boolean",
    "default": False,
    "description": "Move to whole frames instead of the exact time.",
}
_FRAMES_PER_SECOND = {
    "type": "number",
    "exclusiveMinimum": 0,
    "description": "The frames of snap. Default: the frame rate of the project, 60 unless changed.",
}


def _bezier_points_schema() -> dict:
    return {
        "type": "array",
        "prefixItems": [_FROM_0_TO_1, {"type": "number"}, _FROM_0_TO_1, {"type": "number"}],
        "minItems": 4,
        "maxItems": 4,
    }


def _interpolation_schema() -> dict:
    """The easing from one key to the next.

    The tuple form expresses the x constraint the C++ primitive enforces:
    ``cx1``/``cx2`` must stay in ``[0, 1]`` because that is exactly what makes
    the runtime's ``X(t) = alpha`` inverse well posed and what both file
    loaders already require. ``cy1``/``cy2`` are unbounded so finite overshoot
    stays authorable. MCP clients and the marrow command refuse what does not
    fit; the agent socket does not look at the schema, so the C++ primitive
    remains the authority.

    The string form names one of the six fixed MAR-170 curve presets, spelled
    snake_case only: ``linear``, ``stepped``, ``ease`` ``[0.25, 0.1, 0.25, 1]``,
    ``ease_in`` ``[0.42, 0, 1, 1]``, ``ease_out`` ``[0, 0, 0.58, 1]``, and
    ``ease_in_out`` ``[0.42, 0, 0.58, 1]``. None of them overshoots.
    """
    return {
        "oneOf": [
            {
                "type": "string",
                "enum": [
                    "linear",
                    "stepped",
                    "ease",
                    "ease_in",
                    "ease_out",
                    "ease_in_out",
                ],
                "description": (
                    "One of the six fixed curve presets: linear, stepped, "
                    "ease [0.25, 0.1, 0.25, 1], ease_in [0.42, 0, 1, 1], "
                    "ease_out [0, 0, 0.58, 1], ease_in_out [0.42, 0, 0.58, 1]."
                ),
            },
            _bezier_points_schema(),
        ]
    }


def _timeline_curve_mode_key_schema() -> dict:
    """Only the two families that carry both an easing and a scalar series.

    Deliberately not a reuse of ``_timeline_interpolation_key_schema()``, which
    also admits ``deform``: a deform key's value is a vertex-offset vector with
    no canonical scalar to drive a tangent, so it has no automatic curve mode.
    """
    common = {
        "animation": {"type": "string", "minLength": 1},
        "time": {"type": "number", "minimum": 0},
    }
    return {
        "oneOf": [
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "transform"},
                    "bone": {"type": "string", "minLength": 1},
                    "channel": {
                        "type": "string",
                        "enum": ["rotate", "translate", "scale", "shear"],
                    },
                },
                "required": ["kind", "animation", "bone", "channel", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "slot_color"},
                    "slot": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "time"],
            },
        ]
    }


def _timeline_loop_sync_lane_schema() -> dict:
    """The three continuous families, named as whole lanes rather than keys.

    Deliberately not a reuse of ``_timeline_interpolation_key_schema()``, whose
    entries require a ``time``: loop synchronization is a property of a whole
    timeline, and its identity is exactly the part no retime, insertion,
    deletion, or paste can change. Draw-order, event, and slot-attachment lanes
    are piecewise constant and are absent on purpose.
    """
    common = {"animation": {"type": "string", "minLength": 1}}
    return {
        "oneOf": [
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "transform"},
                    "bone": {"type": "string", "minLength": 1},
                    "channel": {
                        "type": "string",
                        "enum": ["rotate", "translate", "scale", "shear"],
                    },
                },
                "required": ["kind", "animation", "bone", "channel"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "slot_color"},
                    "slot": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "deform"},
                    "slot": {"type": "string", "minLength": 1},
                    "attachment": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "attachment"],
            },
        ]
    }


def _timeline_interpolation_key_schema() -> dict:
    """Only the three families whose keys carry an ``interpolation`` field.

    Deliberately not a reuse of ``_timeline_retime_key_schema()``, which also
    admits ``draw_order``, ``event``, and ``slot_attachment`` keys - those
    structs have no easing at all.
    """
    common = {
        "animation": {"type": "string", "minLength": 1},
        "time": {"type": "number", "minimum": 0},
    }
    return {
        "oneOf": [
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "transform"},
                    "bone": {"type": "string", "minLength": 1},
                    "channel": {
                        "type": "string",
                        "enum": ["rotate", "translate", "scale", "shear"],
                    },
                },
                "required": ["kind", "animation", "bone", "channel", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "deform"},
                    "slot": {"type": "string", "minLength": 1},
                    "attachment": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "attachment", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "slot_color"},
                    "slot": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "time"],
            },
        ]
    }


def _color_schema() -> dict:
    return {
        "type": "object",
        "properties": {
            "r": _FROM_0_TO_1,
            "g": _FROM_0_TO_1,
            "b": _FROM_0_TO_1,
            "a": _FROM_0_TO_1,
        },
        "required": ["r", "g", "b", "a"],
    }


def _xy_schema() -> dict:
    return {
        "type": "object",
        "properties": {
            "x": {"type": "number"},
            "y": {"type": "number"},
        },
    }


def _influence_schema() -> dict:
    return {
        "type": "object",
        "properties": {
            "bone": {"type": "string"},
            "x": {"type": "number"},
            "y": {"type": "number"},
            "weight": {"type": "number"},
        },
        "required": ["bone", "x", "y", "weight"],
    }


def _timeline_retime_key_schema() -> dict:
    common = {
        "animation": {"type": "string", "minLength": 1},
        "time": {"type": "number", "minimum": 0},
    }
    return {
        "oneOf": [
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "transform"},
                    "bone": {"type": "string", "minLength": 1},
                    "channel": {
                        "type": "string",
                        "enum": ["rotate", "translate", "scale", "shear"],
                    },
                },
                "required": ["kind", "animation", "bone", "channel", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "deform"},
                    "slot": {"type": "string", "minLength": 1},
                    "attachment": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "attachment", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "draw_order"},
                },
                "required": ["kind", "animation", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "event"},
                    "ordinal": {"type": "integer", "minimum": 0},
                },
                "required": ["kind", "animation", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "slot_color"},
                    "slot": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "slot_attachment"},
                    "slot": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "slot", "time"],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "inherit"},
                    "bone": {"type": "string", "minLength": 1},
                },
                "required": ["kind", "animation", "bone", "time"],
            },
        ]
    }


def _parameter_binding_schema(axis_values: list[str]) -> dict:
    return {
        "type": "object",
        "properties": {
            "parameter": {"type": "string", "minLength": 1},
            "axis": {"type": "string", "enum": axis_values},
        },
        "required": ["parameter", "axis"],
        "additionalProperties": False,
    }


def _deformer_schema() -> dict:
    common = {
        "id": {"type": "string", "minLength": 1},
        "name": {"type": "string", "minLength": 1},
        "parent": {"type": "string", "minLength": 1},
        "target_slots": {
            "type": "array",
            "items": {"type": "string", "minLength": 1},
            "uniqueItems": True,
        },
    }
    return {
        "oneOf": [
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "warp"},
                    "parameter_bindings": {
                        "type": "array",
                        "prefixItems": [
                            _parameter_binding_schema(["x", "y"]),
                            _parameter_binding_schema(["x", "y"]),
                        ],
                        "minItems": 2,
                        "maxItems": 2,
                    },
                    "grid_cols": {"type": "integer", "minimum": 2},
                    "grid_rows": {"type": "integer", "minimum": 2},
                    "control_points": {
                        "type": "array",
                        "items": {"type": "number"},
                        "minItems": 8,
                    },
                    "keyforms": {
                        "type": "array",
                        "minItems": 4,
                        "items": {
                            "type": "object",
                            "properties": {
                                "x": {"type": "number"},
                                "y": {"type": "number"},
                                "control_points": {
                                    "type": "array",
                                    "items": {"type": "number"},
                                    "minItems": 8,
                                },
                            },
                            "required": ["x", "y", "control_points"],
                        },
                    },
                },
                "required": [
                    "id", "name", "kind", "target_slots",
                    "parameter_bindings", "grid_cols", "grid_rows",
                    "control_points", "keyforms",
                ],
            },
            {
                "type": "object",
                "properties": {
                    **common,
                    "kind": {"type": "string", "const": "rotation"},
                    "parameter_bindings": {
                        "type": "array",
                        "items": _parameter_binding_schema(["angle"]),
                        "minItems": 1,
                        "maxItems": 1,
                    },
                    "pivot": {
                        "type": "array",
                        "items": {"type": "number"},
                        "minItems": 2,
                        "maxItems": 2,
                    },
                    "influence": {"type": "number", "minimum": 0, "maximum": 1},
                    "keyforms": {
                        "type": "array",
                        "minItems": 1,
                        "items": {
                            "type": "object",
                            "properties": {
                                "value": {"type": "number"},
                                "angle": {"type": "number"},
                            },
                            "required": ["value", "angle"],
                        },
                    },
                },
                "required": [
                    "id", "name", "kind", "target_slots",
                    "parameter_bindings", "pivot", "influence", "keyforms",
                ],
            },
        ]
    }


def _expression_schema() -> dict:
    return {
        "type": "object",
        "properties": {
            "id": {"type": "string", "minLength": 1},
            "name": {"type": "string", "minLength": 1},
            "targets": {
                "type": "array",
                "minItems": 1,
                "items": {
                    "type": "object",
                    "properties": {
                        "parameter": {"type": "string", "minLength": 1},
                        "value": {"type": "number"},
                    },
                    "required": ["parameter", "value"],
                    "additionalProperties": False,
                },
            },
            "duration": {"type": "number", "minimum": 0},
            "blend": {"type": "string", "enum": ["additive", "override"]},
            "priority": {"type": "integer"},
            "reset_policy": {"type": "string", "enum": ["restore", "hold"]},
        },
        "required": [
            "id", "name", "targets", "duration", "blend", "priority",
            "reset_policy",
        ],
    }


def _lip_mapping_schema() -> dict:
    return {
        "type": "object",
        "properties": {
            "source": {"type": "string", "enum": ["amplitude", "phoneme"]},
            "parameter": {"type": "string", "minLength": 1},
            "scale": {"type": "number"},
            "bias": {"type": "number"},
            "attack": {"type": "number", "minimum": 0},
            "release": {"type": "number", "minimum": 0},
            "smoothing": {"type": "number", "minimum": 0},
            "phoneme_map": {
                "type": "object",
                "additionalProperties": {"type": "number"},
            },
        },
        "required": ["source", "parameter"],
    }


def get_tools() -> list[types.Tool]:
    return [
        types.Tool(
            name="undo",
            description="Undo the last action in Marrow editor",
            inputSchema={"type": "object", "properties": {}}
        ),
        types.Tool(
            name="redo",
            description="Redo the last undone action in Marrow editor",
            inputSchema={"type": "object", "properties": {}}
        ),
        types.Tool(
            name="batch",
            description=(
                "Apply a list of edit operations in order as one undo step, or none of them. "
                "When a command fails, everything before it is undone and the error names the "
                "command by its 0-based index. A command that finds its state already in place "
                "is listed in unchanged and does not fail the batch. changes reports the "
                "animations and keys that differ afterwards, side effects included: before is "
                "null for an added key, after for a removed one. At most 64 keys are listed, "
                "key_count is the full number. Other edits only show in project_changed and "
                "preview_changed. results holds what the commands themselves answered and is left "
                "out of a batch of more than 20. With dry_run the commands run and the same report is "
                "returned, then everything is undone. undo, redo and batch cannot be commands."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "commands": {
                        "type": "array",
                        "minItems": 1,
                        "maxItems": 2000,
                        "items": {
                            "type": "object",
                            "properties": {
                                "op": {
                                    "type": "string",
                                    "description": "An operation of category edit.",
                                },
                                "args": {
                                    "type": "object",
                                    "description": "Its arguments, without dry_run.",
                                },
                            },
                            "required": ["op"],
                            "additionalProperties": False,
                        },
                    },
                    "dry_run": {"type": "boolean"},
                    "label": {
                        "type": "string",
                        "description": "Name of the undo step.",
                    },
                },
                "required": ["commands"],
                "additionalProperties": False,
            }
        ),
        types.Tool(
            name="parameter.set",
            description=(
                "Set one direct parameter preview value without dirtying or "
                "serializing the project."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "id": {"type": "string", "minLength": 1},
                    "value": {"type": "number"},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["id", "value"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="deformer.create",
            description="Create and validate one complete warp or rotation deformer.",
            inputSchema={
                "type": "object",
                "properties": {
                    "deformer": _deformer_schema(),
                    "dry_run": {"type": "boolean"},
                },
                "required": ["deformer"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="keyform.capture",
            description=(
                "Capture one deformer keyform at the current preview parameter "
                "coordinate."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "deformer": {"type": "string", "minLength": 1},
                    "replace": {"type": "boolean", "default": False},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["deformer"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="expression.create",
            description="Create and validate one complete expression definition.",
            inputSchema={
                "type": "object",
                "properties": {
                    "expression": _expression_schema(),
                    "dry_run": {"type": "boolean"},
                },
                "required": ["expression"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="lip_sync.map",
            description="Upsert one lip-sync mapping by target parameter.",
            inputSchema={
                "type": "object",
                "properties": {
                    "mapping": _lip_mapping_schema(),
                    "dry_run": {"type": "boolean"},
                },
                "required": ["mapping"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="animation.create",
            description="Create an empty animation in the project animation edit log.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["name"],
            },
        ),
        types.Tool(
            name="animation.duplicate",
            description="Deep-copy an effective animation under a new name.",
            inputSchema={
                "type": "object",
                "properties": {
                    "source": {"type": "string", "minLength": 1},
                    "name": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["source", "name"],
            },
        ),
        types.Tool(
            name="animation.rename",
            description="Rename an animation and cascade project references.",
            inputSchema={
                "type": "object",
                "properties": {
                    "from": {"type": "string", "minLength": 1},
                    "to": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["from", "to"],
            },
        ),
        types.Tool(
            name="animation.delete",
            description="Delete an animation unless it is the last remaining animation.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["name"],
            },
        ),
        types.Tool(
            name="animation.set_duration",
            description=(
                "Set one animation's explicit duration in seconds without allowing "
                "it to end before its last authored key."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string", "minLength": 1},
                    "duration": {"type": "number", "minimum": 0},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["animation", "duration"],
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="timeline.retime_keyframes",
            description=(
                "Shift timeline keys by one delta, all of them or none. The operation refuses a "
                "delta that would take a key before time 0 or as far as another key of its "
                "timeline, and the message says how far the keys can go. A key that "
                "synchronization with the loop keeps in place cannot move."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "delta": {"type": "number"},
                    "keys": {
                        "type": "array",
                        "items": _timeline_retime_key_schema(),
                        "minItems": 1,
                        "maxItems": 4096,
                    },
                    "snap": _SNAP,
                    "frames_per_second": _FRAMES_PER_SECOND,
                    "dry_run": {"type": "boolean"},
                },
                "required": ["delta", "keys"],
            },
        ),
        types.Tool(
            name="timeline.set_interpolation",
            description=(
                "Replace the outgoing easing of timeline keys. The easing is shared by "
                "every component of a key, so this never creates per-component curves. "
                "Bezier x control points must stay in [0, 1]; finite y overshoot is "
                "allowed. A dry run reports each key's current curve without mutating."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "keys": {
                        "type": "array",
                        "items": _timeline_interpolation_key_schema(),
                        "minItems": 1,
                        "maxItems": 4096,
                    },
                    "interpolation": _interpolation_schema(),
                    "dry_run": {"type": "boolean"},
                },
                "required": ["keys", "interpolation"],
            },
        ),
        types.Tool(
            name="timeline.set_curve_mode",
            description=(
                "Record manual or automatic curve intent on transform and slot-colour "
                "timeline keys. An automatic key's easing is recomputed from the "
                "driver's neighbouring keys whenever they move, and never overshoots "
                "its segment endpoints; dragging a handle, applying a preset, or "
                "writing an absolute easing switches that segment back to manual. "
                "`driver` names which scalar series drives the computation and is "
                "rejected with `manual`; omitted, it is the family's lowest-indexed "
                "component. Deform keys have no automatic mode. A dry run reports each "
                "key's current mode, driver, and curve without mutating."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "keys": {
                        "type": "array",
                        "items": _timeline_curve_mode_key_schema(),
                        "minItems": 1,
                        "maxItems": 4096,
                    },
                    "mode": {"type": "string", "enum": ["manual", "auto"]},
                    "driver": {
                        "type": "string",
                        "enum": ["angle", "x", "y", "r", "g", "b", "a"],
                    },
                    "dry_run": {"type": "boolean"},
                },
                "required": ["keys", "mode"],
            },
        ),
        types.Tool(
            name="timeline.set_loop_sync",
            description=(
                "Enable or disable loop-boundary synchronization on whole transform, "
                "slot-colour, and deform timelines. An opted-in lane always carries "
                "exactly one managed key at the animation's explicit duration whose "
                "value and easing mirror that lane's key at time zero, so a looping "
                "clip wraps without a pop, and the editor re-establishes that on every "
                "edit. Enabling requires an explicit clip duration of at least one "
                "millisecond and a key exactly at time zero, and creates or adopts the "
                "managed key immediately. Disabling evaluates no prerequisite and "
                "leaves the managed key in place as an ordinary key. Draw-order, "
                "event, and slot-attachment lanes are piecewise constant and are not "
                "supported. Lane entries carry no `time`. A dry run reports each "
                "lane's current flag and boundary key, and the resulting one, without "
                "mutating."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "lanes": {
                        "type": "array",
                        "items": _timeline_loop_sync_lane_schema(),
                        "minItems": 1,
                        "maxItems": 4096,
                    },
                    "enabled": {"type": "boolean"},
                    "dry_run": {"type": "boolean"},
                },
                "required": ["lanes", "enabled"],
            },
        ),
        types.Tool(
            name="timeline.scale_key_times",
            description=(
                "Scale the times of a timeline key selection about one edge of its own "
                "range. `pivot` names which edge stays fixed -- \"start\" pins the "
                "earliest selected time and moves the late edge, \"end\" pins the "
                "latest and moves the early edge -- and every selected key lands at "
                "pivot + (time - pivot) * scale, so the pivot key never moves. Only "
                "finite, strictly positive ratios are accepted; there is no time "
                "reversal. As in timeline.retime_keyframes, a collision "
                "REJECTS the whole call: any projected pair that would fall closer than "
                "the family's one-millisecond minimum -- including a selected key "
                "intruding on an unselected neighbour -- leaves the project untouched. "
                "Event keys sharing a time move together, and a selection naming only "
                "part of such a tie is rejected by name. Every key must belong to one "
                "animation, and a key pinned by loop synchronization rejects. `snap` "
                "reshapes the ratio so the MOVED EDGE ONLY lands on a frame boundary, "
                "leaving interior keys where the ratio puts them. A dry run reports the "
                "pivot, both spans, and each key's previous and resulting time without "
                "mutating."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "keys": {
                        "type": "array",
                        "items": _timeline_retime_key_schema(),
                        "minItems": 1,
                        "maxItems": 4096,
                    },
                    "scale": {"type": "number", "exclusiveMinimum": 0},
                    "pivot": {"type": "string", "enum": ["start", "end"]},
                    "snap": _SNAP,
                    "frames_per_second": _FRAMES_PER_SECOND,
                    "dry_run": {"type": "boolean"},
                },
                "required": ["keys", "scale", "pivot"],
            },
        ),
        types.Tool(
            name="save",
            description=(
                "Save the project. In a running editor this queues a request that somebody approves "
                "there. The marrow command does so only while the editor holds unsaved changes; "
                "otherwise it saves at once, inside the project's directory only, and returns the "
                "path and a backup holding what the file held before."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "path": {
                        "type": "string",
                        "description": (
                            "Optional, only for the marrow command: save to this .marrow file instead "
                            "of the project's own."
                        )
                    }
                }
            }
        ),
        types.Tool(
            name="export_runtime",
            description=(
                "Export the runtime assets (.mskl, .matl, optional .mbin) to the project's export "
                "directory. In a running editor this queues a request that somebody approves there. "
                "The marrow command exports at once, inside the project's directory only, and lists "
                "the files."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "binary": {
                        "type": "boolean",
                        "description": "Optional: Export as binary (.mbin) instead of JSON (.mskl)"
                    }
                }
            }
        ),
        types.Tool(
            name="set_transform",
            description=(
                "Set a keyframe for a bone's transform at a specific time. rotate needs angle; "
                "translate, scale and shear need x, y or both, and the one left out keeps its "
                "value: that of the key at that time or, where there is none, the one the "
                "animation has there. All values are local to the parent bone and replace the "
                "setup value instead of adding to it, as bones.describe and timeline.keys print "
                "them. The y axis points up."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "bone": {"type": "string"},
                    "channel": {"type": "string", "enum": ["rotate", "translate", "scale", "shear"]},
                    "time": _NOT_NEGATIVE,
                    "angle": {
                        "type": "number",
                        "description": "Rotation in degrees, growing counter-clockwise."
                    },
                    "x": {
                        "type": "number",
                        "description": (
                            "translate: position on the parent's x axis. scale: factor, 1 for the "
                            "size as drawn. shear: degrees."
                        ),
                    },
                    "y": {
                        "type": "number",
                        "description": "The same for y.",
                    },
                    "interpolation": {
                        **_interpolation_schema(),
                        "description": (
                            "The easing from this key to the next. Left out, a key that exists "
                            "keeps its easing and a new one is linear."
                        ),
                    },
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "bone", "channel", "time"]
            }
        ),
        types.Tool(
            name="set_draw_order_keyframe",
            description="Create or replace a draw-order keyframe with the complete slot stack.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "slots": {
                        "type": "array",
                        "items": {"type": "string"},
                        "description": "Every skeleton slot exactly once, in draw order."
                    },
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "time", "slots"]
            }
        ),
        types.Tool(
            name="remove_draw_order_keyframe",
            description="Remove a draw-order keyframe at an exact time.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "time": {"type": "number"}
                },
                "required": ["animation", "time"]
            }
        ),
        types.Tool(
            name="remove_transform_keyframe",
            description="Remove a transform keyframe for a bone at a specific time.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "bone": {"type": "string"},
                    "channel": {"type": "string", "enum": ["rotate", "translate", "scale", "shear"]},
                    "time": {"type": "number"}
                },
                "required": ["animation", "bone", "channel", "time"]
            }
        ),
        types.Tool(
            name="edit_ik_constraint",
            description="Edit properties of an IK constraint.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string"},
                    "target": {"type": ["string", "null"]},
                    "mix": {"type": ["number", "null"], "minimum": 0, "maximum": 1},
                    "bend_positive": {"type": ["boolean", "null"]},
                    "softness": {"type": ["number", "null"], "minimum": 0},
                    "compress": {"type": ["boolean", "null"]},
                    "stretch": {"type": ["boolean", "null"]},
                    "bone_names": {"type": "array", "items": {"type": "string"}},
                    # The C++ handler has always read bool_arg(args, "merge"),
                    # and the path/transform/physics schemas below all declare
                    # it -- only this one never did.
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["name"]
            }
        ),
        types.Tool(
            name="edit_path_constraint",
            description="Partially edit a path constraint using project constraint-edit fields.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string"},
                    "slot": {"type": "string"},
                    "bone_names": {"type": "array", "items": {"type": "string"}},
                    "bones": {"type": "array", "items": {"type": "string"}},
                    "position": _FROM_0_TO_1,
                    "spacing": _NOT_NEGATIVE,
                    "spacing_mode": {"type": "string", "enum": ["length", "percent"]},
                    "rotate_mix": _FROM_0_TO_1,
                    "translate_mix": _FROM_0_TO_1,
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["name"]
            }
        ),
        types.Tool(
            name="edit_transform_constraint",
            description="Partially edit a transform constraint using project constraint-edit fields.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string"},
                    "source": {"type": "string"},
                    "bone_names": {"type": "array", "items": {"type": "string"}},
                    "bones": {"type": "array", "items": {"type": "string"}},
                    "rotate_mix": _TRANSFORM_MIX,
                    "translate_mix": _TRANSFORM_MIX,
                    "scale_mix": _TRANSFORM_MIX,
                    "shear_mix": _TRANSFORM_MIX,
                    "offset": {
                        "type": "object",
                        "properties": {
                            "rotation": {"type": "number"},
                            "x": {"type": "number"},
                            "y": {"type": "number"},
                            "scale_x": {"type": "number"},
                            "scale_y": {"type": "number"},
                            "shear_x": {"type": "number"},
                            "shear_y": {"type": "number"}
                        }
                    },
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["name"]
            }
        ),
        types.Tool(
            name="edit_physics_constraint",
            description="Partially edit a physics constraint using project constraint-edit fields.",
            inputSchema={
                "type": "object",
                "properties": {
                    "name": {"type": "string"},
                    "bone_names": {"type": "array", "items": {"type": "string"}},
                    "bones": {"type": "array", "items": {"type": "string"}},
                    "step": {"type": "number", "exclusiveMinimum": 0},
                    "x": _NOT_NEGATIVE,
                    "y": _NOT_NEGATIVE,
                    "rotate": _NOT_NEGATIVE,
                    "scale_x": _NOT_NEGATIVE,
                    "shear_x": _NOT_NEGATIVE,
                    "limit": _NOT_NEGATIVE,
                    "inertia": _FROM_0_TO_1,
                    "damping": _NOT_NEGATIVE,
                    "strength": _NOT_NEGATIVE,
                    "mass_inverse": _NOT_NEGATIVE,
                    "gravity": _xy_schema(),
                    "wind": _xy_schema(),
                    "mix": _FROM_0_TO_1,
                    "merge": {"type": "boolean"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["name"]
            }
        ),
        types.Tool(
            name="constraint.rename",
            description="Rename one constraint and cascade its skin references.",
            inputSchema={
                "type": "object",
                "properties": {
                    "family": {
                        "type": "string",
                        "enum": ["ik", "path", "transform", "physics"]
                    },
                    "from": {"type": "string", "minLength": 1},
                    "to": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["family", "from", "to"],
                "additionalProperties": False
            }
        ),
        types.Tool(
            name="constraint.delete",
            description="Delete one constraint and prune it from every skin that names it.",
            inputSchema={
                "type": "object",
                "properties": {
                    "family": {
                        "type": "string",
                        "enum": ["ik", "path", "transform", "physics"]
                    },
                    "name": {"type": "string", "minLength": 1},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["family", "name"],
                "additionalProperties": False
            }
        ),
        types.Tool(
            name="set_event_keyframe",
            description="Create or replace an event keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "event": {"type": "string"},
                    "int": {"type": "integer", "minimum": -(2**31), "maximum": 2**31 - 1},
                    "float": {"type": "number"},
                    "string": {"type": "string"},
                    "audio_path": {"type": "string"},
                    "volume": {"type": "number"},
                    "balance": {"type": "number"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "time", "event"]
            }
        ),
        types.Tool(
            name="remove_event_keyframe",
            description="Remove an event keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "time": {"type": "number"},
                    "event": {"type": "string"}
                },
                "required": ["animation", "time", "event"]
            }
        ),
        types.Tool(
            name="set_deform_keyframe",
            description="Create or replace a mesh deform keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "offsets": {
                        "type": "array",
                        "items": {"type": "number"},
                        "maxItems": 65536
                    },
                    "interpolation": _interpolation_schema(),
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "slot", "attachment", "time", "offsets"]
            }
        ),
        types.Tool(
            name="remove_deform_keyframe",
            description="Remove a mesh deform keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "time": {"type": "number"}
                },
                "required": ["animation", "slot", "attachment", "time"]
            }
        ),
        types.Tool(
            name="set_vertex_weights",
            description="Set weighted-mesh influences for selected vertices.",
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "vertices": {
                        "type": "array",
                        "items": {
                            "type": "object",
                            "properties": {
                                "index": _VERTEX_INDEX,
                                "influences": {
                                    "type": "array",
                                    "items": _influence_schema(),
                                    "minItems": 1,
                                    "maxItems": 4
                                }
                            },
                            "required": ["index", "influences"]
                        },
                        "minItems": 1
                    },
                    "normalize": {
                        "type": "boolean",
                        "description": (
                            "Deprecated. Weight writes are always canonicalized, so "
                            "true and omission behave as before and an explicit false "
                            "is rejected with invalid_request."
                        )
                    },
                    "dry_run": {"type": "boolean"}
                },
                "required": ["skin", "slot", "attachment", "vertices"]
            }
        ),
        types.Tool(
            name="normalize_weights",
            description=(
                "Canonicalize weighted-mesh influences for an attachment: drop "
                "non-positive weights, merge duplicate bones, sort by descending "
                "weight then skeleton order, cap at four, and normalize the sum."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "vertices": {
                        "type": "array",
                        "items": _VERTEX_INDEX,
                        "minItems": 1,
                        "description": "Vertex indices to normalize. Absent means every vertex."
                    },
                    "dry_run": {"type": "boolean"}
                },
                "required": ["skin", "slot", "attachment"]
            }
        ),
        types.Tool(
            name="mesh.rebind_weights",
            description=(
                "Re-express weighted-mesh bind offsets in each bone's setup frame "
                "without changing which bones influence a vertex, any weight, or "
                "mesh topology."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "vertices": {
                        "type": "array",
                        "items": _VERTEX_INDEX,
                        "minItems": 1,
                        "description": "Vertex indices to rebind. Absent means every vertex."
                    },
                    "dry_run": {"type": "boolean"}
                },
                "required": ["skin", "slot", "attachment"]
            }
        ),
        types.Tool(
            name="mesh.generate_weights",
            description=(
                "Generate deterministic top-four weights for a weighted mesh from an "
                "explicit candidate-bone list, using inverse-square distance to each "
                "candidate's setup-pose bone segment."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"},
                    "bones": {
                        "type": "array",
                        "items": {"type": "string"},
                        "minItems": 1,
                        "description": (
                            "Candidate bone names. Required; never expanded to the whole "
                            "skeleton."
                        )
                    },
                    "vertices": {
                        "type": "array",
                        "items": _VERTEX_INDEX,
                        "minItems": 1,
                        "description": "Vertex indices to regenerate. Absent means every vertex."
                    },
                    "dry_run": {"type": "boolean"}
                },
                "required": ["skin", "slot", "attachment", "bones"]
            }
        ),
        types.Tool(
            name="set_slot_color_keyframe",
            description="Create or replace a slot RGBA color keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "color": _color_schema(),
                    "interpolation": _interpolation_schema(),
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "slot", "time", "color"]
            }
        ),
        types.Tool(
            name="remove_slot_color_keyframe",
            description="Remove a slot color keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "time": {"type": "number"}
                },
                "required": ["animation", "slot", "time"]
            }
        ),
        types.Tool(
            name="set_attachment_keyframe",
            description="Create or replace a slot attachment keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "attachment": {"type": ["string", "null"]},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "slot", "time", "attachment"]
            }
        ),
        types.Tool(
            name="remove_attachment_keyframe",
            description="Remove a slot attachment keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "slot": {"type": "string"},
                    "time": {"type": "number"}
                },
                "required": ["animation", "slot", "time"]
            }
        ),
        types.Tool(
            name="set_inherit_keyframe",
            description="Create or replace a stepped bone inherit keyframe.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "bone": {"type": "string"},
                    "time": _NOT_NEGATIVE,
                    "inherit": {
                        "type": "string",
                        "enum": [
                            "normal",
                            "onlyTranslation",
                            "noRotationOrReflection",
                            "noScale",
                            "noScaleOrReflection"
                        ]
                    },
                    "dry_run": {"type": "boolean"}
                },
                "required": ["animation", "bone", "time", "inherit"]
            }
        ),
        types.Tool(
            name="remove_inherit_keyframe",
            description="Remove a stepped bone inherit keyframe by exact time.",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "bone": {"type": "string"},
                    "time": {"type": "number"}
                },
                "required": ["animation", "bone", "time"]
            }
        ),
        types.Tool(
            name="import.spine_json",
            description="Validate or queue a reviewed Spine JSON import.",
            inputSchema={
                "type": "object",
                "properties": {
                    "input": {"type": "string"},
                    "output": {"type": "string"},
                    "skeleton_output": {"type": "string"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["input"]
            }
        ),
        types.Tool(
            name="import.spine_atlas",
            description="Validate or queue a reviewed Spine atlas import.",
            inputSchema={
                "type": "object",
                "properties": {
                    "input": {"type": "string"},
                    "output": {"type": "string"},
                    "atlas_output": {"type": "string"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["input"]
            }
        ),
        types.Tool(
            name="import.psd_layers",
            description=(
                "Plan or queue a reviewed PSD reimport of the project's own bundle. "
                "Returns scene_delta.plan with the ordered layer rows and the "
                "added/updated/missing counts. 'output' and 'atlas_output' are "
                "optional and must name the project's own skeleton and atlas; any "
                "other path is refused with not_project_bundle. Approval is "
                "editor-only, following agent.resume's precedent."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "input": {"type": "string"},
                    "output": {"type": "string"},
                    "skeleton_output": {"type": "string"},
                    "atlas_output": {"type": "string"},
                    "staging_root": {"type": "string"},
                    "dry_run": {"type": "boolean"}
                },
                "required": ["input"]
            }
        ),
        types.Tool(
            name="atlas.pack",
            description="Validate or queue a reviewed atlas pack operation.",
            inputSchema={
                "type": "object",
                "properties": {
                    "output": {"type": "string"},
                    "atlas_output": {"type": "string"},
                    "dry_run": {"type": "boolean"}
                }
            }
        )
    ]
