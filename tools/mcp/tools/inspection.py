import mcp.types as types

def get_tools() -> list[types.Tool]:
    return [
        types.Tool(
            name="operations.list",
            description="List supported C++ agent operations and metadata",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="scene.describe",
            description="Get information about the currently loaded scene",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="bones.list",
            description="List all bones in the current skeleton",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="bones.describe",
            description=(
                "List every bone in skeleton order with its parent and setup pose. "
                "Values are local to the parent, in the units set_transform takes. "
                "world is where that puts the bone, constraints included: its origin in the "
                "coordinates of render's frame, y pointing up, and as rotation the direction of "
                "its x axis in degrees counter-clockwise from the right. "
                "scale_x and scale_y are omitted when 1, shear_x and shear_y when 0, "
                "and inherit when normal."
            ),
            inputSchema={
                "type": "object",
                "properties": {},
                "additionalProperties": False,
            }
        ),
        types.Tool(
            name="animation.list",
            description="List all animations in the current skeleton",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="slots.list",
            description="List all slots in the current skeleton",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="skins.list",
            description="List skins and attachment counts",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="attachments.list",
            description="List attachments, optionally filtered by skin and slot",
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"}
                }
            }
        ),
        types.Tool(
            name="constraints.list",
            description="List IK, path, transform, and physics constraints",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="parameters.list",
            description=(
                "List parameter definitions and groups with direct and final "
                "preview values."
            ),
            inputSchema={
                "type": "object",
                "properties": {},
                "additionalProperties": False,
            },
        ),
        types.Tool(
            name="timeline.describe",
            description="Describe timeline counts for one animation",
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"}
                },
                "required": ["animation"]
            }
        ),
        types.Tool(
            name="timeline.keys",
            description=(
                "List the keys of one animation with their values, lane by lane. "
                "A lane's kind and target together with a key's time select that key in "
                "the timeline.* and remove_* operations, and key values use the argument "
                "names of the matching set_* operation; rotate angles are absolute. "
                "interpolation is linear, stepped or [cx1, cy1, cx2, cy2]. kind, bone and "
                "slot narrow the list, and a lane must match all that are given. Deform "
                "keys carry offsets only with include_offsets. A lane whose only key sits "
                "at time 0 and equals the setup pose is not listed, as in the GUI timeline. "
                "loop_sync marks a lane whose last key timeline.set_loop_sync keeps equal to the "
                "first."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "animation": {"type": "string"},
                    "kind": {
                        "type": "string",
                        "enum": [
                            "transform",
                            "inherit",
                            "slot_attachment",
                            "slot_color",
                            "deform",
                            "draw_order",
                            "event",
                        ],
                    },
                    "bone": {
                        "type": "string",
                        "description": "Only transform and inherit lanes of this bone.",
                    },
                    "slot": {
                        "type": "string",
                        "description": (
                            "Only slot_attachment, slot_color and deform lanes of this slot."
                        ),
                    },
                    "include_offsets": {"type": "boolean"},
                },
                "required": ["animation"],
                "additionalProperties": False,
            }
        ),
        types.Tool(
            name="mesh.describe",
            description="Describe one mesh attachment",
            inputSchema={
                "type": "object",
                "properties": {
                    "skin": {"type": "string"},
                    "slot": {"type": "string"},
                    "attachment": {"type": "string"}
                },
                "required": ["skin", "slot", "attachment"]
            }
        ),
        types.Tool(
            name="project.diagnostics",
            description=(
                "Return structured project diagnostics: the legacy error/warning/"
                "dirty/review-queue summary plus an issues list, each issue "
                "carrying a stable code, severity, identity, message, typed "
                "navigation target and an optional safe-fix id"
            ),
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="export.preview",
            description="Preview runtime export targets without writing files",
            inputSchema={
                "type": "object",
                "properties": {
                    "binary": {"type": "boolean"}
                }
            }
        ),
        types.Tool(
            name="runtime.validate",
            description="Build current project runtime data and return consistency diagnostics",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="compare_runtime_export",
            description="Temporarily export JSON/binary runtime assets and compare roundtrip metrics",
            inputSchema={
                "type": "object",
                "properties": {
                    "binary": {"type": "boolean"}
                }
            }
        ),
        types.Tool(
            name="agent.permissions.describe",
            description="Describe agent permission state, pause state, and pending reviews",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="agent.pause",
            description="Pause mutating and management operations",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="agent.resume",
            description="Resume mutating and management operations",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        ),
        types.Tool(
            name="agent.terminate",
            description="Terminate the current agent session and clear the running operation marker",
            inputSchema={
                "type": "object",
                "properties": {}
            }
        )
    ]
