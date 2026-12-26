"""Run the `marrow` executable the way an agent does, on temporary project copies.

Usage: test_marrow_cli.py <path to marrow> [unittest options]
"""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zlib

if os.name == "posix":
    import fcntl
    import resource
    import signal

FIXTURES = Path(__file__).resolve().parents[2] / "assets" / "fixtures"
PLAYER_IDLE = ("player_idle.marrow", "player_idle.mskl", "player_idle.matl", "player_fixture.png")
SPINE_KEY = ("animation=idle", "bone=spine", "channel=rotate")
NOT_IN_MARROW = (
    "redo", "agent.permissions.describe", "agent.pause", "agent.resume", "agent.terminate")
# What src/cli/argument_check.cpp enforces, and what only explains. It ignores any other.
SCHEMA_KEYWORDS = {
    "type", "properties", "required", "additionalProperties", "items", "prefixItems", "minItems",
    "maxItems", "uniqueItems", "oneOf", "enum", "const", "minimum", "maximum", "exclusiveMinimum",
    "minLength", "description", "default"}
MARROW = ""


def unchecked_part(schema):
    """Returns the first part of a schema that says what marrow would not check, or None."""
    properties = schema.get("properties", {})
    forms = schema.get("oneOf", [])
    rest = schema.get("additionalProperties", False)
    if not (schema.keys() <= SCHEMA_KEYWORDS
            and properties.keys() >= set(schema.get("required", []))
            and (rest is False or not properties)
            and isinstance(schema.get("items", {}), dict)
            and all("const" in form["properties"].get("kind", {})
                    for form in forms if "properties" in form)):
        return schema
    parts = [*properties.values(), *forms, *schema.get("prefixItems", [])]
    parts += [schema[name] for name in ("items", "additionalProperties") if schema.get(name)]
    return next(filter(None, map(unchecked_part, parts)), None)


def rotate(angle, time=0.25, bone="spine"):
    return {"op": "set_transform", "args": {
        "animation": "idle", "bone": bone, "channel": "rotate", "time": time, "angle": angle}}


class CliTestCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="marrow-cli-")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name).resolve()
        for name in PLAYER_IDLE:
            shutil.copyfile(FIXTURES / name, self.directory / name)
        self.project = self.directory / "player_idle.marrow"

    def marrow(self, *arguments, exit_code=0, stdin="", **options):
        """Returns stdout after checking the exit code."""
        completed = subprocess.run(
            [MARROW, *map(str, arguments)], cwd=self.directory, timeout=60,
            input=stdin, capture_output=True, text=True, encoding="utf-8", **options)
        self.assertEqual(
            completed.returncode, exit_code, completed.stdout + completed.stderr)
        self.assertEqual(completed.stderr, "")
        return completed.stdout

    def result(self, *arguments, exit_code=0, **options):
        """Returns the one JSON line every command except the bare `help` prints."""
        output = self.marrow(*arguments, exit_code=exit_code, **options)
        self.assertEqual(output.count("\n"), 1, output)
        self.assertTrue(output.endswith("\n"), output)
        return json.loads(output)

    def assert_refused(self, code, *arguments, exit_code, **options):
        result = self.result(*arguments, exit_code=exit_code, **options)
        self.assertIs(result["ok"], False)
        self.assertEqual(result["error"]["code"], code, result)
        self.assertTrue(result["message"])
        return result

    def render_if_possible(self, *arguments, **options):
        """Returns `scene_delta`, or None where this machine cannot draw."""
        completed = subprocess.run(
            [MARROW, "render", *arguments], cwd=self.directory, timeout=60,
            stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding="utf-8", **options)
        result = json.loads(completed.stdout)
        code = result.get("error", {}).get("code")
        if code == "render_unavailable" or (
                code == "render_unsupported" and sys.platform != "darwin"):
            print("SKIP render:", result["message"])
            return None
        self.assertEqual((completed.returncode, completed.stderr), (0, ""), result)
        self.assertEqual((result["ok"], result["op"]), (True, "render"))
        return result["scene_delta"]

    def tree(self):
        """Every path in the directory, with the bytes of the files."""
        return {path: path.read_bytes() if path.is_file() else None
                for path in self.directory.rglob("*")}

    def backups(self):
        return sorted((self.directory / ".marrow-backups").glob("*.marrow"))

    def added_angles(self, project=None):
        """The rotate keys of `spine` that the fixture does not have, read by a new process."""
        lanes = self.result(
            "timeline.keys", project or self.project, "animation=idle", "bone=spine")
        angles = {key["time"]: key["angle"] for lane in lanes["scene_delta"]["lanes"]
                  if lane["channel"] == "rotate" for key in lane["keys"]}
        for time_, angle in ((0, 0), (0.5, 8), (1, -2)):
            self.assertEqual(angles.pop(time_), angle)
        return angles

    def write_commands(self, commands):
        path = self.directory / "commands.json"
        path.write_text(json.dumps(commands), encoding="utf-8")
        return path


class MarrowCliTests(CliTestCase):
    def test_help_lists_every_operation(self):
        text = self.marrow("help")
        listed = {line.split()[0]: line.split()[1]
                  for line in text.splitlines() if line.startswith("  ") and len(line.split()) > 2}
        operations = self.result("operations.list", self.project)["scene_delta"]
        self.assertIn("set_transform", [operation["name"] for operation in operations])
        for operation in operations:
            name = operation["name"]
            expected = "edit" if operation["mutating"] else "read"
            self.assertEqual(
                listed.get(name), None if name in NOT_IN_MARROW else expected, name)
        self.assertEqual(listed["editor.describe"], "read")
        self.assertEqual(text.count("\n  undo "), 1)
        self.assertIn("With the editor open: marrow works on what the editor holds", text)

    def test_help_describes_one_command(self):
        help_value = self.result("help", "set_transform")
        self.assertEqual(
            set(help_value), {"name", "category", "mutating", "description", "args"})
        self.assertEqual(help_value["name"], "set_transform")
        self.assertIs(help_value["mutating"], True)
        self.assertIn("angle", help_value["args"]["properties"])
        self.assertIn("channel", help_value["args"]["properties"])
        for command in ("run", "undo", "render", "editor.describe"):
            self.assertEqual(set(self.result("help", command)), set(help_value))
        self.assert_refused("unknown_operation", "help", "nope", exit_code=2)

    def test_schemas_say_only_what_marrow_checks(self):
        names = [operation["name"]
                 for operation in self.result("operations.list", self.project)["scene_delta"]]
        self.assertGreater(len(names), 60)
        # The operations of the registry: `run` reads its input by rules of its own.
        for name in names:
            if name in NOT_IN_MARROW:
                continue
            with self.subTest(operation=name):
                schema = self.result("help", name)["args"]
                self.assertIsNone(unchecked_part(schema))
                # --dry-run is an option of the command, for every edit.
                self.assertNotIn("dry_run", schema["properties"])
                self.assertNotIn("$ref", json.dumps(schema))
        self.assertIsNotNone(unchecked_part({"type": "object", "pattern": "a"}))
        self.assertIsNotNone(unchecked_part(
            {"type": "object", "properties": {"a": {"type": "string", "format": "date"}}}))

    def test_schemas_that_earlier_work_relies_on(self):
        # The command checks every argument against these, so a property that is missing
        # here cannot be sent at all.
        solver = self.result("help", "edit_ik_constraint")["args"]
        self.assertEqual(solver["required"], ["name"])
        self.assertEqual(
            {name: solver["properties"][name]
             for name in ("softness", "compress", "stretch", "merge")},
            {"softness": {"type": ["number", "null"], "minimum": 0},
             "compress": {"type": ["boolean", "null"]},
             "stretch": {"type": ["boolean", "null"]},
             "merge": {"type": "boolean"}})
        layers = self.result("help", "import.psd_layers")["args"]
        self.assertEqual(layers["required"], ["input"])
        self.assertEqual(layers["properties"]["staging_root"], {"type": "string"})
        self.assertEqual(self.result("help", "project.diagnostics")["args"]["properties"], {})
        # A schema that several operations share is written out for each.
        for name in ("set_transform", "set_slot_color_keyframe", "timeline.set_interpolation"):
            forms = self.result("help", name)["args"]["properties"]["interpolation"]["oneOf"]
            self.assertEqual(forms[0]["enum"][0], "linear", name)
        self.assertIn("The easing from this key", self.result(
            "help", "set_transform")["args"]["properties"]["interpolation"]["description"])

    def test_arguments_from_standard_input(self):
        described = self.result(
            "timeline.describe", self.project, "--args", "-", stdin='{"animation":"idle"}')
        self.assertEqual(
            described["scene_delta"],
            self.result("timeline.describe", self.project, "animation=idle")["scene_delta"])
        for stdin in ("", "[]", "{"):
            with self.subTest(stdin=stdin):
                self.assertIn("stdin", self.assert_refused(
                    "usage", "timeline.describe", self.project, "--args", "-",
                    stdin=stdin, exit_code=2)["message"])

    def test_read_from_a_relative_path(self):
        result = self.result("scene.describe", "player_idle.marrow")
        self.assertIs(result["ok"], True)
        self.assertEqual(result["scene_delta"]["bone_count"], 16)
        self.assertEqual(result["scene_delta"]["path"], str(self.project))

    def test_arguments_reach_the_operation(self):
        def animation(*arguments):
            result = self.result("timeline.describe", self.project, *arguments)
            return result["scene_delta"]["animation"], result["scene_delta"]["exists"]

        self.assertEqual(animation("animation=idle"), ("idle", True))
        self.assertEqual(animation("--args", '{"animation":"idle"}'), ("idle", True))
        # Only the first `=` separates, and text that is not JSON is a string.
        self.assertEqual(animation("animation=a=b c"), ("a=b c", False))
        self.assertEqual(animation("--args", '{"animation":"12"}'), ("12", False))
        self.assert_refused(
            "usage", "timeline.describe", self.project, "animation=12", exit_code=2)

    def test_read_bones_and_keys(self):
        bones = {bone["name"]: bone
                 for bone in self.result("bones.describe", self.project)["scene_delta"]}
        self.assertEqual(len(bones), 16)
        self.assertEqual(
            bones["spine"], {"name": "spine", "parent": "root", "x": 0, "y": 50, "rotation": 0,
                             "world": {"x": 0, "y": 50, "rotation": 0}})
        self.assertEqual(bones["transform_source"]["scale_x"], 1.3)
        self.assertEqual(
            self.result("timeline.keys", self.project, "animation=idle", "bone=arm_l")
            ["scene_delta"],
            {"animation": "idle", "duration": 1, "lanes": [
                {"kind": "transform", "bone": "arm_l", "channel": "rotate", "keys": [
                    {"time": 0.25, "angle": 90, "interpolation": "linear"},
                    {"time": 0.5, "angle": 45, "interpolation": "linear"}]}]})
        self.assert_refused(
            "not_found", "timeline.keys", self.project, "animation=nope", exit_code=1)

    def test_parallel_export_comparisons(self):
        temporary = self.directory / "tmp"
        temporary.mkdir()
        environment = {**os.environ, "TMPDIR": str(temporary), "TEMP": str(temporary),
                       "TMP": str(temporary)}
        command = [MARROW, "compare_runtime_export", str(self.project)]
        for _ in range(5):
            processes = [
                subprocess.Popen(command, env=environment, stdout=subprocess.PIPE, text=True)
                for _ in range(8)]
            outputs = [process.communicate(timeout=60)[0] for process in processes]
            self.assertEqual([process.returncode for process in processes], [0] * 8, outputs)
        summary = json.loads(outputs[0])["scene_delta"]
        self.assertEqual(summary["bone_count"], 16)
        self.assertGreater(summary["binary_bytes"], 0)
        self.assertNotIn("json_path", summary)
        self.assertNotIn("binary_path", summary)
        self.assertEqual(list(temporary.iterdir()), [])

    def test_wrong_command_line(self):
        self.assertIn("marrow help", self.assert_refused(
            "unknown_operation", "nope", self.project, exit_code=2)["message"])
        for arguments in (
                (),
                ("scene.describe",),
                ("timeline.describe", "animation=idle"),
                ("timeline.describe", self.project, "idle"),
                ("timeline.describe", self.project, "=idle"),
                ("timeline.describe", self.project, "animation=idle", "animation=aim"),
                ("timeline.describe", self.project, "--args"),
                ("timeline.describe", self.project, "--args", "[]"),
                ("timeline.describe", self.project, "--args", "{"),
                ("timeline.describe", self.project, "--args", "{}", "animation=idle"),
                ("scene.describe", self.project, "--verbose"),
                ("scene.describe", self.project, "--dry-run"),
                ("set_transform", self.project, "--lock-wait", "-1"),
                ("set_transform", self.project, "--lock-wait", "86401"),
                ("save", self.project, "--dry-run"),
                ("run", self.project, "missing.json"),
                ("run", self.project, "."),
                ("run", self.project),
                ("run", self.project, "a.json", "b.json"),
                ("help", "run", "render")):
            with self.subTest(arguments=arguments):
                self.assert_refused("usage", *arguments, exit_code=2)
        for arguments in (("dry_run=true",), ("--args", '{"dry_run":true}')):
            with self.subTest(arguments=arguments):
                result = self.assert_refused(
                    "usage", "set_transform", self.project, *arguments, exit_code=2)
                self.assertIn("--dry-run", result["message"])

    def test_project_that_does_not_open(self):
        broken = self.directory / "broken.marrow"
        broken.write_text("{", encoding="utf-8")
        (self.directory / "directory").mkdir()
        for command in ("scene.describe", "save"):
            for path in ("missing.marrow", "directory"):
                with self.subTest(command=command, path=path):
                    self.assert_refused("project_open_failed", command, path, exit_code=1)
            self.assertFalse((self.directory / "missing.marrow").exists())
            self.assertFalse((self.directory / ".marrow-backups").exists())
            self.assert_refused("project_open_failed", command, broken, exit_code=1)

    def test_an_error_in_a_one_line_project_shows_the_place(self):
        project = json.loads(self.project.read_text(encoding="utf-8"))
        text = json.dumps({"note": "\uac00" * 500, **project}, ensure_ascii=False)
        self.project.write_text(text.replace('"spine"', 'x"spine"', 1), encoding="utf-8")
        message = self.assert_refused(
            "project_open_failed", "scene.describe", self.project, exit_code=1)["message"]
        *_, line, caret = message.split("\n")
        self.assertLessEqual(len(line), 126)
        self.assertTrue(line[len(caret) - 1:].startswith('x"spine"'), message)

    def test_what_is_left_to_the_person(self):
        for operation in NOT_IN_MARROW:
            with self.subTest(operation=operation):
                self.assert_refused("unsupported", operation, self.project, exit_code=1)
                self.assert_refused("unsupported", "help", operation, exit_code=1)

    def test_dry_run_writes_nothing(self):
        before = self.tree()
        result = self.result(
            "set_transform", self.project, *SPINE_KEY, "time=0.25", "angle=40", "--dry-run")
        self.assertEqual(
            [(key["time"], key["after"]["angle"])
             for key in result["scene_delta"]["changes"]["keys"]], [(0.25, 40)])
        self.assertIs(result["scene_delta"]["dry_run"], True)
        self.assertNotIn("saved", result)
        self.result(
            "run", self.project, "-", "--dry-run", stdin=json.dumps([rotate(1), rotate(2)]))
        self.result("batch", self.project, "--dry-run", "--args",
                    json.dumps({"commands": [rotate(1)]}))
        self.assertEqual(self.tree(), before)

    def test_edit_saves_the_project(self):
        original = self.project.read_bytes()
        edit = ("set_transform", self.project, *SPINE_KEY, "time=0.25", "angle=40")
        result = self.result(*edit)
        self.assertEqual(set(result["saved"]), {"path", "backup"})
        self.assertEqual(result["saved"]["path"], str(self.project))
        self.assertEqual(Path(result["saved"]["backup"]).read_bytes(), original)
        self.assertEqual(self.added_angles(), {0.25: 40})

        # The project already is as requested, so there is nothing to write.
        before = self.tree()
        result = self.result(*edit)
        self.assertEqual(result["scene_delta"]["unchanged"], [0])
        self.assertIsNone(result["saved"])
        self.assertEqual(self.tree(), before)

    def test_run_applies_all_commands_or_none(self):
        self.result("run", self.project, self.write_commands([rotate(1, 0.1)]))
        before = self.tree()
        commands = self.write_commands([rotate(2, 0.2), rotate(3, 0.3, bone="nope")])
        result = self.assert_refused("not_found", "run", self.project, commands, exit_code=1)
        self.assertEqual(result["scene_delta"]["failed_index"], 1)
        commands.unlink()
        before.pop(commands)
        self.assertEqual(self.tree(), before)

        backups = len(self.backups())
        result = self.result("run", self.project, self.write_commands(
            {"label": "Two keys", "commands": [rotate(2, 0.2), rotate(3, 0.3)]}))
        self.assertEqual(result["saved"]["path"], str(self.project))
        self.assertEqual(self.added_angles(), {0.1: 1, 0.2: 2, 0.3: 3})
        self.assertEqual(len(self.backups()), backups + 1)
        self.result("run", self.project, "-", stdin=json.dumps([rotate(4, 0.4)]))
        self.result("batch", self.project, "commands=" + json.dumps([rotate(5, 0.6)]))
        self.assertEqual(self.added_angles(), {0.1: 1, 0.2: 2, 0.3: 3, 0.4: 4, 0.6: 5})

    def test_results_of_a_long_batch_are_left_out(self):
        events = [{"op": "set_event_keyframe", "args": {
            "animation": "idle", "event": "footstep", "time": index / 100}} for index in range(21)]
        listed = self.result("run", self.project, "-", "--dry-run", stdin=json.dumps(events[:20]))
        self.assertEqual(len(listed["scene_delta"]["results"]), 20)
        self.assertNotIn("dry_run", listed["scene_delta"]["results"][0]["scene_delta"])
        left_out = self.result("run", self.project, "-", stdin=json.dumps(events))["scene_delta"]
        self.assertNotIn("results", left_out)
        self.assertEqual((left_out["count"], left_out["changes"]["key_count"]), (21, 21))

    def test_keys_move_by_the_whole_delta_or_not_at_all(self):
        keys = "keys=" + json.dumps([{
            "kind": "transform", "animation": "idle", "bone": "spine", "channel": "rotate",
            "time": 0}])
        before = self.project.read_bytes()
        refused = self.assert_refused(
            "invalid_request", "timeline.retime_keyframes", self.project, "delta=0.7", keys,
            exit_code=1)
        self.assertIn("delta can be at most 0.499, not 0.7", refused["message"])
        self.assertEqual(self.project.read_bytes(), before)
        self.result("timeline.retime_keyframes", self.project, "delta=0.3", keys)
        lanes = self.result("timeline.keys", self.project, "animation=idle", "bone=spine")
        rotation, = (lane for lane in lanes["scene_delta"]["lanes"] if lane["channel"] == "rotate")
        self.assertEqual([key["time"] for key in rotation["keys"]], [0.3, 0.5, 1])

        arguments = json.loads(self.marrow("help", "timeline.retime_keyframes"))["args"]
        self.assertIs(arguments["properties"]["snap"]["default"], False)

    def test_printed_keys_can_be_passed_back(self):
        self.result("set_transform", self.project, *SPINE_KEY, "time=0.25", "angle=12.5",
                    "interpolation=ease_in_out")
        lanes = self.result("timeline.keys", self.project, "animation=idle", "bone=spine")
        commands = [
            {"op": "set_transform", "args": {
                "animation": "idle", "bone": lane["bone"], "channel": lane["channel"], **key}}
            for lane in lanes["scene_delta"]["lanes"] if lane["kind"] == "transform"
            and lane["channel"] != "inherit" for key in lane["keys"]]
        self.assertGreater(len(commands), 5)
        self.assertIn([0.42, 0, 0.58, 1],
                      [command["args"]["interpolation"] for command in commands])
        self.result("run", self.project, "-", stdin=json.dumps(commands))
        self.assertEqual(
            self.result("timeline.keys", self.project, "animation=idle", "bone=spine")
            ["scene_delta"], lanes["scene_delta"])

    def test_unknown_arguments_are_refused(self):
        before = self.tree()
        edit = ("set_transform", self.project, *SPINE_KEY, "time=0.25")
        misspelled = rotate(2)
        misspelled["args"]["angel"] = misspelled["args"].pop("angle")
        misplaced = {**rotate(2), "time": 0.5}
        sub_dry_run = rotate(2)
        sub_dry_run["args"]["dry_run"] = True
        for named, arguments, stdin in (
                (["'angel'", "angle"], (*edit, "angle=1", "angel=40"), ""),
                (["'bone'"], ("bones.describe", self.project, "bone=spine"), ""),
                (["'sise'", "size"], ("render", self.project, "sise=64"), ""),
                (["'pathh'", "path"], ("save", self.project, "pathh=x.marrow"), ""),
                (["'dryrun'"], ("run", self.project, "-"),
                 {"commands": [rotate(1)], "dryrun": True}),
                (["'dry_run'", "--dry-run"], ("run", self.project, "-"),
                 {"commands": [rotate(1)], "dry_run": True}),
                (["'angel'", "commands[1]"], ("run", self.project, "-"), [rotate(1), misspelled]),
                (["'time'", "commands[1]"], ("run", self.project, "-"), [rotate(1), misplaced]),
                (["--dry-run", "commands[0]"], ("run", self.project, "-"), [sub_dry_run]),
                (["'angel'", "commands[0]"],
                 ("batch", self.project, "commands=" + json.dumps([misspelled])), ""),
                (["'lable'"], ("batch", self.project, "commands=[]", "lable=x"), ""),
                (["array"], ("run", self.project, "-"), 12),
                (["1:3"], ("run", self.project, "-"), "[}")):
            with self.subTest(arguments=arguments, stdin=stdin):
                text = stdin if isinstance(stdin, str) else json.dumps(stdin)
                if stdin == "[}":
                    text = "[ }"
                result = self.assert_refused("usage", *arguments, exit_code=2, stdin=text)
                for name in named:
                    self.assertIn(name, result["message"])
                self.assertEqual(result["mutating"], arguments[0] not in (
                    "bones.describe", "render"))
        self.assertEqual(self.tree(), before)

    def test_argument_values_are_checked(self):
        before = self.tree()
        key = {"kind": "transform", "animation": "idle", "bone": "spine", "channel": "rotate",
               "time": 0.5}
        lane = {name: value for name, value in key.items() if name != "time"}
        missing_time = rotate(1)
        del missing_time["args"]["time"]
        edit = ("set_transform", *SPINE_KEY, "angle=1")
        retime = ("timeline.retime_keyframes", "delta=0.1")
        ease = ("timeline.set_interpolation", "keys=" + json.dumps([key]))
        deformer = {
            "id": "roll", "name": "Roll", "kind": "rotation", "target_slots": ["body", "body"],
            "parameter_bindings": [{"parameter": "p", "axis": "angle"}], "pivot": [0, 0],
            "influence": 1, "keyforms": [{"value": 0, "angle": 0}]}

        def keys(*values):
            return "keys=" + json.dumps(values)

        for message, command, *arguments in (
                ("time must be a number of at least 0, not -1.", *edit, "time=-1"),
                ('time must be a number of at least 0, not "0,5".', *edit, "time=0,5"),
                ("set_transform needs time (a number of at least 0).", *edit),
                ("set_transform needs bone (a string) and time (a number of at least 0).",
                 "set_transform", "animation=idle", "channel=rotate"),
                ('merge must be true or false, not "yes".', *edit, "time=1", "merge=yes"),
                ("merge must be true or false, not a string of 61 bytes.",
                 *edit, "time=1", "merge=" + 61 * "y"),
                ('channel must be rotate, translate, scale or shear, not "rotatte".',
                 "set_transform", "animation=idle", "bone=spine", "channel=rotatte", "time=1"),
                ("name must be a string that is not empty, not \"\".", "animation.create", "name="),
                ("int must be a whole number from -2147483648 to 2147483647, not 1.5.",
                 "set_event_keyframe", "animation=idle", "event=footstep", "time=1", "int=1.5"),
                ("scale must be a number above 0, not 0.",
                 "timeline.scale_key_times", keys(key), "scale=0", "pivot=start"),
                ("mix must be a number from 0 to 1 or null, not 2.",
                 "edit_ik_constraint", "name=editor_arm_reach", "mix=2"),
                ("color.a must be a number from 0 to 1, not 1.5.",
                 "set_slot_color_keyframe", "animation=idle", "slot=body", "time=1",
                 'color={"r":1,"g":1,"b":1,"a":1.5}'),
                ("offset takes no argument 'scale'; it takes rotation, scale_x, scale_y, "
                 "shear_x, shear_y, x, y.",
                 "edit_transform_constraint", "name=editor_transform_follow",
                 'offset={"scale":2}'),
                ("keys must be an array of 1 to 4096 items, not an array of 0 items.",
                 *retime, "keys=[]"),
                ("keys[0] must be an object, not 7.", *retime, "keys=[7]"),
                ("keys[1] needs kind (transform, deform, draw_order, event, slot_color, "
                 "slot_attachment or inherit).", *retime, keys(key, {"animation": "idle"})),
                ('keys[0].kind must be transform or slot_color, not "deform".',
                 "timeline.set_curve_mode", "mode=auto", keys({**key, "kind": "deform"})),
                ("keys[0] needs channel (rotate, translate, scale or shear) and time (a number of "
                 "at least 0).",
                 *retime, keys({"kind": "transform", "animation": "idle", "bone": "spine"})),
                ('keys[1].time must be a number of at least 0, not "1".',
                 *retime, keys(key, {**key, "time": "1"})),
                ("lanes[0] takes no argument 'time'; it takes animation, bone, channel, kind.",
                 "timeline.set_loop_sync", "enabled=true", "lanes=" + json.dumps([key])),
                ('enabled must be true or false, not "on".',
                 "timeline.set_loop_sync", "enabled=on", "lanes=" + json.dumps([lane])),
                ("interpolation must be linear, stepped, ease, ease_in, ease_out or ease_in_out or "
                 'an array of 4 numbers, not "smooth".', *ease, "interpolation=smooth"),
                ("interpolation must be an array of 4 numbers, not an array of 1 item.",
                 *ease, "interpolation=[0]"),
                ("interpolation[2] must be a number from 0 to 1, not 1.5.",
                 *ease, "interpolation=[0,-2,1.5,2]"),
                ('deformer.target_slots[1] repeats "body".',
                 "deformer.create", "deformer=" + json.dumps(deformer)),
                ("mapping.phoneme_map.AA must be a number, not null.",
                 "lip_sync.map",
                 'mapping={"source":"phoneme","parameter":"p","phoneme_map":{"AA":null}}'),
                ("size must be a whole number from 64 to 2048, not 32.", "render", "size=32"),
                ("times must be an array of 1 to 64 numbers, not an array of 65 items.",
                 "render", "times=" + json.dumps([0] * 65)),
                ("batch needs commands (an array of 1 to 2000 objects).", "batch"),
                ("run needs commands (an array of 1 to 2000 objects).", "run", {}),
                ("label must be a string, not 1.", "run", {"commands": [rotate(1)], "label": 1}),
                ("commands[0] must be an object, not 7.", "run", [7]),
                ("commands[1] needs op (a string).", "run", [rotate(1), {}]),
                ("commands[1]: set_transform needs time (a number of at least 0).",
                 "run", [rotate(1), missing_time]),
                ("commands[0]: animation.create needs name (a string that is not empty).",
                 "run", [{"op": "animation.create"}]),
                ("commands[1]: keys[0].time must be a number of at least 0, not -1.",
                 "run", [rotate(1), {"op": "timeline.retime_keyframes",
                                     "args": {"delta": 1, "keys": [{**key, "time": -1}]}}])):
            stdin = ""
            if command == "run":
                stdin = json.dumps(arguments[0])
                arguments = ["-"]
            with self.subTest(message=message):
                result = self.assert_refused(
                    "usage", command, self.project, *arguments, exit_code=2, stdin=stdin)
                self.assertEqual(result["message"], message + " `marrow help` shows the grammar.")
        self.assertEqual(self.tree(), before)

    def test_fitting_argument_values_are_accepted(self):
        inherit = {"animation": "idle", "bone": "spine", "time": 0.5}
        for command in (
                {"op": "set_transform", "args": {
                    "animation": "idle", "bone": "spine", "channel": "scale", "time": 0, "x": -1,
                    "merge": False}},
                {"op": "set_attachment_keyframe", "args": {
                    "animation": "idle", "slot": "body", "time": 0.3, "attachment": None}},
                {"op": "set_event_keyframe", "args": {
                    "animation": "idle", "event": "footstep", "time": 0.3, "int": -3.0}},
                {"op": "edit_ik_constraint", "args": {
                    "name": "editor_arm_reach", "mix": None, "softness": 2}},
                {"op": "timeline.set_interpolation", "args": {
                    "interpolation": [0, -2, 1, 3],
                    "keys": [{"kind": "transform", "channel": "rotate", **inherit}]}}):
            with self.subTest(command=command):
                self.result("run", self.project, "-", "--dry-run", stdin=json.dumps([command]))
        self.result("run", self.project, "-", stdin=json.dumps([
            {"op": "set_inherit_keyframe", "args": {**inherit, "inherit": "noScale"}},
            {"op": "timeline.retime_keyframes", "args": {
                "delta": 0.25, "snap": False, "keys": [{"kind": "inherit", **inherit}]}}]))
        lanes = self.result(
            "timeline.keys", self.project, "animation=idle", "kind=inherit")["scene_delta"]["lanes"]
        self.assertIn(0.75, [key["time"] for key in lanes[0]["keys"]])

    def test_the_batch_itself_refuses_what_it_does_not_run(self):
        for command, reason in (
                ({"op": "nope", "args": {"a": 1}}, "unknown operation: nope"),
                ({"op": "save", "args": {"a": 1}}, "save cannot run in a batch"),
                ({"op": "timeline.describe"}, "timeline.describe cannot run in a batch"),
                ({"op": "batch"}, "batch cannot run in a batch")):
            with self.subTest(command=command):
                result = self.assert_refused("invalid_request", "run", self.project, "-",
                                             exit_code=1, stdin=json.dumps([rotate(1), command]))
                self.assertIn("commands[1]: " + reason, result["message"])

    def test_a_new_key_is_not_before_zero(self):
        operations = self.result("operations.list", self.project)["scene_delta"]
        limits = {}
        for name in {operation["name"] for operation in operations}.difference(NOT_IN_MARROW):
            time_ = self.result("help", name)["args"]["properties"].get("time")
            if time_ is not None:
                limits[name] = time_.get("minimum")
        self.assertEqual(len(limits), 14)
        for name, minimum in limits.items():
            self.assertEqual(minimum, None if name.startswith("remove_") else 0, name)

    def test_a_key_before_zero_can_go(self):
        self.result("set_transform", self.project, *SPINE_KEY, "time=0.25", "angle=40")
        project = json.loads(self.project.read_text(encoding="utf-8"))
        keys = project["timeline_edits"]["animations"]["idle"]["bones"]["spine"]["rotate"]
        keys.insert(0, {**keys.pop(1), "time": -1})
        self.project.write_text(json.dumps(project), encoding="utf-8")
        self.assertEqual(self.added_angles(), {-1: 40})
        self.result("remove_transform_keyframe", self.project, *SPINE_KEY, "time=-1")
        self.assertEqual(self.added_angles(), {})

    def test_preview_state_is_not_persistent(self):
        for name in ("parameter_face_basic.marrow", "parameter_face_basic.mskl",
                     "parameter_face_basic.matl"):
            shutil.copyfile(FIXTURES / name, self.directory / name)
        project = self.directory / "parameter_face_basic.marrow"
        before = project.read_bytes()
        self.assert_refused(
            "no_persistent_change", "parameter.set", project, "id=mouth.open", "value=0.5",
            exit_code=1)
        self.assertEqual(project.read_bytes(), before)
        self.assertEqual(self.backups(), [])

    def test_parallel_edits_all_arrive(self):
        angles = {0.1: 1, 0.2: 2, 0.3: 3, 0.4: 4, 0.6: 5, 0.7: 6, 0.8: 7, 0.9: 8}
        processes = [
            subprocess.Popen(
                [MARROW, "set_transform", self.project, *SPINE_KEY,
                 f"time={time}", f"angle={angle}"],
                stdout=subprocess.PIPE, text=True)
            for time, angle in angles.items()]
        outputs = [process.communicate(timeout=60)[0] for process in processes]
        self.assertEqual([process.returncode for process in processes], [0] * 8, outputs)
        self.assertEqual(self.added_angles(), angles)

    def test_a_version_written_meanwhile_is_kept(self):
        commands = self.write_commands([rotate(index, index / 200) for index in range(1, 90)])
        original = self.project.read_bytes()
        replacement = self.directory / "replacement"
        process = subprocess.Popen(
            [MARROW, "run", self.project, commands], stdout=subprocess.PIPE, text=True)
        version = 0
        # The run takes much longer than one turn, so some of these come after it has loaded.
        while process.poll() is None:
            version += 1
            replacement.write_bytes(original + b"\n" * version)
            os.replace(replacement, self.project)
            time.sleep(0.01)
        result = json.loads(process.communicate()[0])
        self.assertEqual(result["error"]["code"], "project_changed_on_disk", result)
        self.assertEqual(process.returncode, 1)
        self.assertEqual(self.project.read_bytes(), original + b"\n" * version)

    def test_save_and_export_stay_in_the_project_directory(self):
        with tempfile.TemporaryDirectory(prefix="marrow-cli-outside-") as outside:
            before = self.tree()
            self.assert_refused(
                "forbidden_path", "save", self.project, f"path={outside}/x.marrow", exit_code=1)
            self.assertEqual(list(Path(outside).iterdir()), [])
            after = self.tree()
            # The lock is taken before the project is opened.
            self.assertEqual({path: after[path] for path in before}, before)
            self.assertEqual(self.backups(), [])
        other = self.directory / "other.marrow"
        result = self.result("save", self.project, "path=other.marrow")
        self.assertEqual(result["scene_delta"], {"path": str(other), "backup": None})
        self.assertEqual(self.added_angles(other), {})
        exported = self.result("export_runtime", self.project, "binary=true")["scene_delta"]
        files = [exported["skeleton"], exported["binary"], *exported["atlases"],
                 *exported["textures"]]
        self.assertEqual(len(files), 4)
        for name in files:
            self.assertGreater(Path(name).stat().st_size, 0)

    def test_imports_write_nothing(self):
        for name in ("spine_import_sample.json", "spine_import_sample.atlas",
                     "psd_import_sample.psd"):
            shutil.copyfile(FIXTURES / name, self.directory / name)
        (self.directory / "staging").mkdir()
        before = self.tree()
        only_checks = "only checks its arguments, with --dry-run; nothing was written."
        by_hand = only_checks + " `spine_to_marrow <in> <out>` does the import."
        for operation, code, text, arguments in (
                ("import.spine_json", "unsupported", by_hand,
                 ("input=spine_import_sample.json", f"output={self.directory / 'x.mskl'}")),
                ("import.spine_atlas", "unsupported", by_hand,
                 ("input=spine_import_sample.atlas", f"output={self.directory / 'x.matl'}")),
                ("atlas.pack", "unsupported", only_checks,
                 (f"output={self.directory / 'x.matl'}",)),
                ("import.psd_layers", "review_required",
                 "needs approval in a running editor; nothing was written.",
                 ("input=psd_import_sample.psd", f"staging_root={self.directory / 'staging'}"))):
            with self.subTest(operation=operation):
                command = (operation, self.project, *arguments)
                result = self.assert_refused(code, *command, exit_code=1)
                self.assertEqual(result["message"], f"{operation} {text}")
                # Only a request that somebody can approve is described as one.
                self.assertEqual("review" in result, code == "review_required")
                result = self.result(*command, "--dry-run")
                self.assertIs(result["scene_delta"]["dry_run"], True)
                self.assertEqual(self.tree(), before)

    def test_projects_with_nothing_to_back_up_to(self):
        (self.directory / ".marrow-backups").write_text("a file")
        before = self.tree()
        self.assert_refused("lock_failed", "set_transform", self.project, *SPINE_KEY,
                            "time=0.25", "angle=40", exit_code=1)
        self.assertEqual(self.tree(), before)


class MarrowUndoTests(CliTestCase):
    def setUp(self):
        super().setUp()
        self.store = self.directory / ".marrow-backups" / "player_idle.marrow.undo"

    def edit(self, angle, time=0.25):
        return self.result(
            "set_transform", self.project, *SPINE_KEY, f"time={time}", f"angle={angle}")

    def undo(self, *arguments):
        result = self.result("undo", self.project, *arguments)
        self.assertEqual((result["op"], result["mutating"]), ("undo", True))
        return result

    def nothing_to_undo(self):
        """Checks that `undo` is refused and leaves everything as it is."""
        before = self.tree()
        message = self.assert_refused(
            "nothing_to_undo", "undo", self.project, exit_code=1)["message"]
        self.assertEqual(self.tree(), before)
        return message

    def text(self):
        return self.project.read_bytes()

    def entries(self):
        return sorted(self.store.iterdir()) if self.store.exists() else []

    def test_undo_goes_back_edit_by_edit(self):
        self.result("save", self.project)
        self.assertIn("keeps no edit", self.nothing_to_undo())
        texts = [self.text()]
        for angle in (1, 2, 3):
            self.edit(angle)
            texts.append(self.text())
        for angle in (3, 2, 1):
            result = self.undo()
            self.assertEqual(Path(result["saved"]["backup"]).read_bytes(), texts.pop())
            self.assertEqual(self.text(), texts[-1])
            self.assertIs(result["scene_delta"]["project_changed"], True)
            key, = result["scene_delta"]["changes"]["keys"]
            self.assertEqual(key["before"]["angle"], angle)
            self.assertEqual(
                key["after"] and key["after"]["angle"], angle - 1 if angle > 1 else None)
        self.assertEqual(self.added_angles(), {})
        self.nothing_to_undo()

    def test_the_first_edit_of_a_project_written_by_hand(self):
        described = ("timeline.keys", self.project, "animation=idle")
        before = self.result(*described)["scene_delta"]
        self.edit(1)
        self.undo()
        self.assertEqual(self.result(*described)["scene_delta"], before)
        self.nothing_to_undo()

    def test_undo_takes_a_whole_run_back(self):
        self.result("run", self.project, self.write_commands(
            [rotate(index, index / 10) for index in (1, 2, 3, 4, 6)]))
        self.assertEqual(self.undo()["scene_delta"]["changes"]["key_count"], 5)
        self.assertEqual(self.added_angles(), {})

    def test_dry_run_of_undo(self):
        self.edit(1)
        before = self.tree()
        checked = self.undo("--dry-run")
        self.assertNotIn("saved", checked)
        self.assertIs(checked["scene_delta"]["dry_run"], True)
        self.assertEqual(self.tree(), before)
        done = self.undo()
        self.assertEqual(checked["scene_delta"]["changes"], done["scene_delta"]["changes"])

    def test_undo_takes_back_no_change_of_others(self):
        original = self.text()
        self.edit(1)
        edited = self.text()
        self.project.write_bytes(original)
        self.assertIn("Somebody changed it", self.nothing_to_undo())
        self.project.write_bytes(edited)
        self.undo()
        self.assertEqual(self.added_angles(), {})

    def test_undo_does_not_cross_a_change_of_others(self):
        self.edit(1)
        self.edit(2)
        between = self.text().replace(b'"angle": 2', b'"angle": 3')
        self.project.write_bytes(between)
        self.edit(4)
        self.undo()
        self.assertEqual(self.text(), between)
        self.assertIn("keeps no edit", self.nothing_to_undo())

    def assert_undone_twice(self):
        described = ("timeline.keys", self.project, "animation=idle")
        before = self.result(*described)["scene_delta"]
        self.edit(1)
        self.edit(2)
        self.undo()
        self.assertEqual(self.added_angles(), {0.25: 1})
        self.undo()
        self.assertEqual(self.result(*described)["scene_delta"], before)
        self.nothing_to_undo()

    def test_undo_when_a_save_writes_the_asset_paths_differently(self):
        text = self.project.read_text(encoding="utf-8")
        self.project.write_text(
            text.replace('"player_idle.m', '"./player_idle.m'), encoding="utf-8")
        self.assert_undone_twice()

        folder = self.directory / "hero"
        folder.mkdir()
        self.project = folder / "player_idle.marrow"
        self.project.write_text(
            text.replace('"player_idle.m', '"../player_idle.m'), encoding="utf-8")
        self.store = folder / ".marrow-backups" / "player_idle.marrow.undo"
        self.assert_undone_twice()

    def test_the_last_twenty_edits_are_kept(self):
        for angle in range(1, 23):
            self.edit(angle)
            self.assertLessEqual(len(self.entries()), 20)
        for angle in range(21, 1, -1):
            self.undo()
        self.assertEqual(self.added_angles(), {0.25: 2})
        self.nothing_to_undo()

    def test_only_edits_that_took_effect_are_kept(self):
        self.edit(1)
        kept = self.entries()
        self.assertEqual(len(kept), 1)
        self.edit(1)
        self.result(
            "set_transform", self.project, *SPINE_KEY, "time=0.25", "angle=2", "--dry-run")
        self.assert_refused("not_found", "run", self.project, "-", exit_code=1,
                            stdin=json.dumps([rotate(2), rotate(3, bone="nope")]))
        self.assertEqual(self.entries(), kept)
        self.undo()
        self.assertEqual(self.entries(), [])

    def test_other_files_in_the_store_stay(self):
        self.edit(1)
        token = self.entries()[0].name.split(".")[1]
        others = {self.store / name: name.encode() for name in (
            "notes.txt", "notes.json", f"01.{token}.json", f"9.{token}.json.bak", "9.x.json")}
        for path, content in others.items():
            path.write_bytes(content)
        (self.store / f"8.{token}.json").mkdir()
        self.undo()
        self.edit(2)
        self.project.write_bytes(self.text() + b"\n")
        self.edit(3)
        for path, content in others.items():
            self.assertEqual(path.read_bytes(), content)
        self.assertTrue((self.store / f"8.{token}.json").is_dir())


@unittest.skipUnless(os.name == "posix", "uses POSIX file locks, links, modes and limits")
class PosixTests(CliTestCase):
    EDIT = (*SPINE_KEY, "time=0.25")

    def lock(self):
        directory = self.directory / ".marrow-backups"
        directory.mkdir(exist_ok=True)
        handle = open(directory / "player_idle.marrow.lock", "w")
        self.addCleanup(handle.close)
        fcntl.flock(handle, fcntl.LOCK_EX)
        return handle

    def test_busy_project(self):
        handle = self.lock()
        edit = ("set_transform", self.project, *self.EDIT, "angle=40")
        start = time.monotonic()
        result = self.assert_refused("project_busy", *edit, "--lock-wait", "0", exit_code=1)
        self.assertLess(time.monotonic() - start, 20)
        self.assertIn(handle.name, result["message"])
        before = self.tree()
        start = time.monotonic()
        self.assert_refused("project_busy", *edit, "--lock-wait", "0.5", exit_code=1)
        self.assertGreaterEqual(time.monotonic() - start, 0.5)
        self.assert_refused("project_busy", "save", self.project, "--lock-wait", "0", exit_code=1)
        self.assertEqual(self.added_angles(), {})
        self.result(*edit, "--dry-run")
        self.assertEqual(self.tree(), before)
        # It waits by itself, and goes on when the lock is free.
        waiting = subprocess.Popen([MARROW, *map(str, edit)], stdout=subprocess.PIPE, text=True)
        time.sleep(0.3)
        self.assertIsNone(waiting.poll())
        handle.close()
        output = waiting.communicate(timeout=60)[0]
        self.assertEqual(waiting.returncode, 0, output)
        self.assertEqual(self.added_angles(), {0.25: 40})

    def test_project_named_by_a_link(self):
        elsewhere = self.directory / "links"
        elsewhere.mkdir()
        link = elsewhere / "current.marrow"
        link.symlink_to(self.project)
        original = self.project.read_bytes()
        handle = self.lock()
        self.assert_refused("project_busy", "set_transform", link, *self.EDIT, "angle=40",
                            "--lock-wait", "0", exit_code=1)
        handle.close()
        result = self.result("set_transform", link, *self.EDIT, "angle=40")
        self.assertEqual(result["saved"]["path"], str(self.project))
        self.assertEqual(Path(result["saved"]["backup"]).read_bytes(), original)
        self.assertTrue(link.is_symlink())
        self.assertEqual(list(elsewhere.iterdir()), [link])
        self.assertEqual(self.added_angles(), {0.25: 40})

    def test_undo_keeps_nothing_behind_a_link(self):
        edit = ("set_transform", self.project, *self.EDIT)
        self.result(*edit, "angle=1")
        store = self.directory / ".marrow-backups" / "player_idle.marrow.undo"
        elsewhere = self.directory / "elsewhere"
        store.rename(elsewhere)
        store.symlink_to(elsewhere)
        before = {path: path.read_bytes() for path in elsewhere.iterdir()}
        self.assertEqual(len(before), 1)
        self.assert_refused("nothing_to_undo", "undo", self.project, exit_code=1)
        self.result(*edit, "angle=2")
        self.assertEqual({path: path.read_bytes() for path in elsewhere.iterdir()}, before)

        # The kept texts are as private as the project.
        store.unlink()
        self.project.chmod(0o600)
        self.result(*edit, "angle=3")
        entry, = store.iterdir()
        self.assertEqual(entry.stat().st_mode & 0o777, 0o600)

    def test_undo_with_a_linked_rig(self):
        shared = self.directory / "shared"
        shared.mkdir()
        for name in ("player_idle.mskl", "player_idle.matl", "player_fixture.png"):
            (self.directory / name).rename(shared / name)
            (self.directory / name).symlink_to(Path("shared") / name)
        self.result("set_transform", self.project, *self.EDIT, "angle=1")
        self.result("undo", self.project)
        self.assertEqual(self.added_angles(), {})

    def test_nothing_is_written_behind_a_linked_backup_directory(self):
        elsewhere = self.directory / "elsewhere"
        elsewhere.mkdir()
        (self.directory / ".marrow-backups").symlink_to(elsewhere)
        before = self.tree()
        self.result("bones.list", self.project)
        for command in ("set_transform", *self.EDIT, "angle=1"), ("save",), ("undo",):
            with self.subTest(command=command[0]):
                refused = self.assert_refused(
                    "lock_failed", command[0], self.project, *command[1:], exit_code=1)
                self.assertIn(".marrow-backups is a link", refused["message"])
        self.assertEqual(self.tree(), before)

    def limited(self, size):
        """Options that make a write fail beyond `size` bytes in one file, as a full disk does."""
        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (size, size))
        return {"preexec_fn": limit}

    def test_full_disk(self):
        edit = ("set_transform", self.project, *self.EDIT)
        # No room for the backup, and then room for it but not for the longer project.
        before = self.project.read_bytes()
        self.assert_refused(
            "backup_failed", *edit, "angle=40", exit_code=1, **self.limited(100))
        self.assertEqual((self.project.read_bytes(), self.backups()), (before, []))
        self.assert_refused("save_failed", *edit, "angle=40", exit_code=1,
                            **self.limited(len(before) + 10))
        self.assertEqual(self.project.read_bytes(), before)
        # Only what is still in a buffer when the export closes the file does not fit.
        skeleton = Path(self.result("export_runtime", self.project)["scene_delta"]["skeleton"])
        size = skeleton.stat().st_size
        shutil.rmtree(skeleton.parent)
        self.assert_refused("export_failed", "export_runtime", self.project, exit_code=1,
                            **self.limited(size - 1))

    @unittest.skipIf(os.name == "posix" and os.geteuid() == 0, "root writes everywhere")
    def test_read_only_directory(self):
        edit = ("set_transform", self.project, *self.EDIT, "angle=40")
        before = self.tree()
        self.addCleanup(self.directory.chmod, 0o755)
        self.directory.chmod(0o555)
        self.assert_refused("lock_failed", *edit, exit_code=1)
        self.assertEqual(self.tree(), before)
        self.directory.chmod(0o755)
        self.lock().close()
        self.directory.chmod(0o555)
        self.assert_refused("save_failed", *edit, exit_code=1)
        self.assertEqual(self.project.read_bytes(), before[self.project])

    def test_lost_output(self):
        """Exit code 0 needs a reader's answer to arrive, but not a report of what was saved."""
        unwritable = open(os.devnull, "rb")
        self.addCleanup(unwritable.close)
        run = {"cwd": self.directory, "stdout": unwritable}
        self.assertEqual(subprocess.run([MARROW, "bones.list", self.project], **run).returncode, 1)
        self.assertEqual(subprocess.run([MARROW, "help"], **run).returncode, 1)
        edit = [MARROW, "set_transform", self.project, *self.EDIT, "angle=40"]
        self.assertEqual(subprocess.run(edit, **run).returncode, 0)
        self.assertEqual(self.added_angles(), {0.25: 40})


def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def write_png(path, width, height, pixel):
    """Writes an RGBA PNG whose pixels are `pixel(x, y)`."""
    rows = b"".join(
        b"\0" + b"".join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n" +
        png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
        png_chunk(b"IDAT", zlib.compress(rows)) + png_chunk(b"IEND", b""))


def read_png(path):
    """Returns the rows of an unfiltered RGBA PNG, the kind `marrow render` writes."""
    data = path.read_bytes()
    position, compressed = 8, b""
    while position < len(data):
        length, kind = struct.unpack_from(">I4s", data, position)
        body = data[position + 8:position + 8 + length]
        position += length + 12
        if kind == b"IHDR":
            width, height, depth, color_type = struct.unpack_from(">IIBB", body)
            assert (depth, color_type) == (8, 6), path
        elif kind == b"IDAT":
            compressed += body
    pixels = zlib.decompress(compressed)
    stride = 1 + width * 4
    rows = [pixels[row * stride:(row + 1) * stride] for row in range(height)]
    assert not any(row[0] for row in rows), path
    return [[tuple(row[at:at + 4]) for at in range(1, stride, 4)] for row in rows]


class MarrowRenderTests(CliTestCase):
    BACKGROUND = (0x80, 0x88, 0x90, 0xFF)

    def setUp(self):
        super().setUp()
        self.temporary = self.directory / "tmp"
        self.temporary.mkdir()

    def render(self, *arguments):
        """Returns `scene_delta`, or skips the test where this machine cannot draw."""
        result = self.render_if_possible(
            self.project, *arguments, env={**os.environ, "TMPDIR": str(self.temporary)})
        if result is None:
            self.skipTest("render cannot draw here")
        return result

    def image_bytes(self, *arguments):
        """The contents of the one image that `arguments` draw."""
        image, = self.render(*arguments)["images"]
        return Path(image["path"]).read_bytes()

    def assert_complete_and_centred(self, path, size):
        rows = read_png(Path(path))
        self.assertEqual((len(rows), len(rows[0])), (size, size))
        self.assertEqual({pixel[3] for row in rows for pixel in row}, {0xFF})
        drawn = [(x, y) for y, row in enumerate(rows) for x, pixel in enumerate(row)
                 if pixel != self.BACKGROUND]
        low = min(min(position) for position in drawn)
        high = max(max(position) for position in drawn)
        self.assertGreater(low, 0)
        self.assertLess(high, size - 1)
        return high - low

    def test_images_and_result(self):
        result = self.render("animation=idle", "times=[0,0.5]", "size=128", "out=shots")
        frame = result.pop("frame")
        self.assertEqual(result, {
            "animation": "idle", "duration": 1, "size": 128, "images": [
                {"time": 0, "path": str(self.directory / "shots" / "idle_00_t0.000.png")},
                {"time": 0.5, "path": str(self.directory / "shots" / "idle_01_t0.500.png")}]})
        self.assertEqual(len(frame), 3)
        self.assertEqual(
            {str(path) for path in (self.directory / "shots").iterdir()},
            {image["path"] for image in result["images"]})
        first, second = (Path(image["path"]) for image in result["images"])
        self.assertNotEqual(first.read_bytes(), second.read_bytes())

    def test_everything_drawn_is_inside_the_frame(self):
        for options in (("animation=idle",), ("animation=idle", "bones=true"),
                        (), ("bones=true",)):
            with self.subTest(options=options):
                images = self.render(*options, "size=128")["images"]
                self.assertEqual(len(images), 4 if "animation=idle" in options else 1)
                widest = max(self.assert_complete_and_centred(image["path"], 128)
                             for image in images)
                self.assertGreater(widest, 90)

    def test_the_printed_frame_repeats_an_image(self):
        first = self.render("animation=idle", "times=[0.1,0.3]", "size=128")
        frame = "frame=" + json.dumps(first["frame"])
        for image in first["images"]:
            # A pose does not depend on which other times were asked for.
            again = self.image_bytes(
                "animation=idle", f"times=[{image['time']}]", "size=128", frame)
            self.assertEqual(Path(image["path"]).read_bytes(), again)
        self.assertNotEqual(self.image_bytes(
            "animation=idle", "times=[0.3]", "size=128", "frame=[0,0,500]"), again)

    def test_the_last_time_shows_the_end_of_the_animation(self):
        images = self.render("animation=idle", "times=[0,0.99,1]", "size=128")["images"]
        start, before, end = (Path(image["path"]).read_bytes() for image in images)
        self.assertNotIn(end, (start, before))

    def draw_known_rig(self, *options):
        """Draws the setup pose one pixel to the unit; returns a lookup by world position."""
        image, = self.render("size=192", "frame=[0,50,192]", *options)["images"]
        rows = read_png(Path(image["path"]))
        return lambda x, y: rows[146 - y - 1][x + 96][:3]

    def test_art_is_drawn_where_the_rig_puts_it(self):
        red, green, yellow, white = (255, 0, 0), (0, 200, 0), (255, 220, 0), (255, 255, 255)

        def atlas(x, y):
            if y < 96 and 128 <= x < 192:  # arm_l
                return (red if x < 160 else green) + (255,)
            if 192 <= y < 224 and x >= 128:  # spark_fx, clipped to 20 x 20 around the spine
                return yellow + (255,)
            return white + (255,)

        write_png(self.directory / "player_fixture.png", 256, 256, atlas)
        at = self.draw_known_rig("background=#102030")
        for position, color in {
                (-44, 82): red, (-44, -10): red, (-18, 82): red,
                (-10, 82): green, (16, -10): green, (-10, 50): green, (4, 65): green,
                (-4, 50): yellow, (12, 42): yellow, (12, 58): yellow,
                (-66, 50): (0x10, 0x20, 0x30), (0, 132): (0x10, 0x20, 0x30)}.items():
            with self.subTest(position=position):
                self.assertEqual(at(*position), color)
        # Around the arm is the body, tinted by its slot.
        for position in ((-44, 86), (-44, -14), (-48, 50), (20, 50)):
            with self.subTest(position=position):
                self.assertNotIn(at(*position), (red, green, yellow, (0x10, 0x20, 0x30)))

    def draw_with_arm(self, arm, rotate=0):
        """Draws the setup pose; `arm(column, row)` is a pixel of the upright 64 x 96 image."""
        turned = {  # where the turned image has a pixel of the upright one
            0: lambda column, row: (column, row),
            90: lambda column, row: (row, 63 - column),
            180: lambda column, row: (63 - column, 95 - row),
            270: lambda column, row: (95 - row, column)}[rotate]
        page = {(128 + x, y): (*arm(column, row), 255)
                for column in range(64) for row in range(96)
                for x, y in [turned(column, row)]}
        write_png(self.directory / "player_fixture.png", 256, 256,
                  lambda x, y: page.get((x, y), (255, 255, 255, 255)))
        path = self.directory / "player_idle.matl"
        document = json.loads(path.read_text(encoding="utf-8"))
        document["atlas"].update(filter_min="nearest", filter_mag="nearest")
        region, = (region for region in document["regions"] if region["name"] == "arm_l")
        region["rotate"] = rotate
        path.write_text(json.dumps(document), encoding="utf-8")
        return self.draw_known_rig("background=#102030")

    def test_art_is_drawn_upright(self):
        red, green = (255, 0, 0), (0, 200, 0)
        at = self.draw_with_arm(lambda column, row: red if row < 48 else green)
        self.assertEqual([at(-40, y) for y in (82, 38, 34, -10)], [red, red, green, green])

    def test_a_region_stored_turned_draws_the_same_picture(self):
        def arm(column, row):
            return column * 4, row * 2, 128

        def picture(rotate):
            at = self.draw_with_arm(arm, rotate)
            return [at(x, y) for y in range(-40, 140) for x in range(-90, 90)]

        upright = picture(0)
        self.assertIn(arm(63, 0), upright)
        for rotate in (90, 180, 270):
            with self.subTest(rotate=rotate):
                self.assertTrue(picture(rotate) == upright, "the picture differs")

    def test_a_part_that_the_rig_hides_is_not_drawn(self):
        red = (255, 0, 0)
        shown = self.draw_with_arm(lambda column, row: red)
        path = self.directory / "player_idle.mskl"
        document = json.loads(path.read_text(encoding="utf-8"))
        slot, = (slot for slot in document["slots"] if slot["name"] == "arm_l")
        slot["attachment"] = ""  # the default skin still has the art
        path.write_text(json.dumps(document), encoding="utf-8")
        hidden = self.draw_known_rig("background=#102030")

        places = [(x, y) for y in range(-40, 140) for x in range(-90, 90)]
        arm = {place for place in places if shown(*place) == red}
        changed = {place for place in places if hidden(*place) != shown(*place)}
        self.assertGreater(len(arm), 4000)
        self.assertTrue(
            changed == arm, f"{len(changed)} pixels changed, the arm has {len(arm)}")

    def test_trimming_a_packed_atlas_does_not_move_the_art(self):
        def sprite(left, top, right, bottom):
            return lambda x, y: (x * 5, y * 5, 200, 255) if (
                left <= x < right and top <= y < bottom) else (0, 0, 0, 0)

        write_png(self.directory / "a.png", 40, 30, sprite(6, 2, 20, 25))
        write_png(self.directory / "b.png", 20, 50, sprite(1, 20, 18, 49))
        names = ("a", "b")
        (self.directory / "rig.mskl").write_text(json.dumps({
            "marrow": "1.0", "version": 1, "skeleton": {"name": "rig", "width": 99, "height": 99},
            "bones": [{"name": "root"}, {"name": "a", "parent": "root", "x": -20},
                      {"name": "b", "parent": "root", "x": 30, "y": 10}],
            "slots": [{"name": name, "bone": name, "attachment": name} for name in names],
            "animations": {"idle": {}}}), encoding="utf-8")
        shutil.copyfile(self.directory / "a.png", self.directory / "page.png")
        (self.directory / "packed.matl").write_text(json.dumps({
            "marrow": "1.0", "version": 1,
            "atlas": {"name": "packed", "image": "page.png", "width": 40, "height": 30,
                      "filter_min": "nearest", "filter_mag": "nearest",
                      "wrap_x": "clamp_to_edge", "wrap_y": "clamp_to_edge"},
            "regions": [{"name": name, "x": 0, "y": 0, "width": 9, "height": 9}
                        for name in names]}), encoding="utf-8")
        pictures = []
        for trim in (False, True):
            project = {"marrow": "1.0", "editor": {"name": "rig"},
                       "runtime": {"skeleton": "rig.mskl", "atlases": ["packed.matl"]},
                       "atlas_packs": [{
                           "atlas": "packed.matl", "atlas_name": "packed", "trim": trim,
                           "filter_min": "nearest", "filter_mag": "nearest",
                           "sprites": [{"name": "a", "image": "a.png"},
                                       {"name": "b", "image": "b.png",
                                        "origin_x": 4, "origin_y": 45}]}]}
            self.project = self.directory / f"trim_{trim}.marrow"
            self.project.write_text(json.dumps(project), encoding="utf-8")
            exported = self.result("export_runtime", self.project)["scene_delta"]
            atlas, = exported["atlases"]
            widths = [region["width"]
                      for region in json.loads(Path(atlas).read_text())["regions"]]
            self.assertEqual(sorted(widths), [14, 17] if trim else [20, 40])
            del project["atlas_packs"]
            project["runtime"] = {"skeleton": exported["skeleton"], "atlases": [atlas]}
            self.project.write_text(json.dumps(project), encoding="utf-8")
            at = self.draw_known_rig()
            pictures.append([at(x, y) for y in range(-40, 140) for x in range(-90, 90)])
        self.assertIn((6 * 5, 2 * 5, 200), pictures[0])
        self.assertTrue(pictures[0] == pictures[1], "the picture differs")

    def test_bones_are_drawn_on_the_joints(self):
        plain = self.draw_known_rig()
        bones = self.draw_known_rig("bones=true")
        root, spine, arm = (0, 0), (0, 50), (-30, 60)
        joint, line = bones(*root), bones(0, 25)
        self.assertEqual([bones(*spine), bones(*arm), bones(-15, 55)], [joint, joint, line])
        self.assertNotEqual(joint, line)
        for color in (joint, line):
            self.assertNotIn(color, (plain(*root), plain(0, 25)))
        self.assertEqual(bones(10, 25), plain(10, 25))
        self.assertEqual(bones(-30, 40), plain(-30, 40))

    def test_described_bones_are_where_they_are_drawn(self):
        result = self.render("bones=true", "size=1024")
        (x, y, side), (image,) = result["frame"], result["images"]
        rows = read_png(Path(image["path"]))
        bones = self.result("bones.describe", self.project)["scene_delta"]
        joints = {
            rows[int(512 - (bone["world"]["y"] - y) * 1024 / side)]
                [int(512 + (bone["world"]["x"] - x) * 1024 / side)] for bone in bones}
        self.assertEqual(len(joints), 1)
        self.assertNotIn(self.BACKGROUND, joints)

    def test_default_output(self):
        images = [self.render("animation=attack", "size=64")["images"] for _ in range(2)]
        self.assertEqual([image["time"] for image in images[0]], [0, 0.1, 0.2, 0.3])
        directories = {Path(image["path"]).parent for run in images for image in run}
        self.assertEqual(len(directories), 2)
        self.assertEqual({path.parent.resolve() for path in directories},
                         {self.temporary / "marrow-render"})

    def test_sheet_has_the_poses_in_reading_order(self):
        result = self.render("animation=idle", "times=[0,0.2,0.4,0.6,0.8]", "size=64",
                             "bones=true", "background=#102030", "sheet=true", "out=shots")
        sheet = self.directory / "shots" / "idle_sheet.png"
        self.assertEqual(result["sheet"], {"path": str(sheet), "columns": 3})
        rows = read_png(sheet)
        self.assertEqual((len(rows), {len(row) for row in rows}), (2 * 64, {3 * 64}))
        poses = [read_png(Path(image["path"])) for image in result["images"]]
        self.assertEqual(len({str(pose) for pose in poses}), 5)
        poses.append([[(0x10, 0x20, 0x30, 0xFF)] * 64] * 64)
        for index, pose in enumerate(poses):
            top, left = index // 3 * 64, index % 3 * 64
            self.assertEqual(
                [row[left:left + 64] for row in rows[top:top + 64]], pose, f"cell {index}")

    def test_sheet_size(self):
        for count, columns in ((1, 1), (2, 2), (4, 2), (5, 3), (64, 8)):
            with self.subTest(count=count):
                result = self.render("animation=idle", f"times={[0] * count}", "size=64",
                                     "frame=[0,0,9]", "sheet=true", "out=shots")
                self.assertEqual(result["sheet"]["columns"], columns)
                self.assertEqual(len(result["images"]), count)
        self.assertEqual(self.render("size=64", "sheet=true", "out=shots")["sheet"]["path"],
                         str(self.directory / "shots" / "setup_sheet.png"))
        message = self.assert_refused(
            "invalid_request", "render", self.project, "animation=idle", "size=2048", "sheet=true",
            "times=[0,0,0,0,0]", exit_code=1)["message"]
        self.assertIn("size may be at most 1365, not 2048", message)
        self.assertNotIn("sheet", self.render("size=64", "out=plain"))
        self.assertEqual([path.name for path in (self.directory / "plain").iterdir()],
                         ["setup.png"])

    def test_defaults_are_the_documented_ones(self):
        properties = self.result("help", "render")["args"]["properties"]
        defaults = {name: schema["default"] for name, schema in properties.items()
                    if "default" in schema}
        self.assertEqual(set(defaults), {"size", "background", "bones", "sheet"})
        self.assertEqual(self.image_bytes(), self.image_bytes(
            *(f"{name}={json.dumps(value)}" for name, value in defaults.items())))

    def test_file_name_of_an_unusual_animation_name(self):
        skeleton = self.directory / "player_idle.mskl"
        document = json.loads(skeleton.read_text(encoding="utf-8"))
        document["animations"]["../at tack"] = document["animations"].pop("attack")
        skeleton.write_text(json.dumps(document), encoding="utf-8")
        image, = self.render("animation=../at tack", "times=[0]", "out=shots")["images"]
        self.assertEqual(
            image["path"], str(self.directory / "shots" / "___at_tack_00_t0.000.png"))

    def test_animation_and_skin_choice(self):
        frame = "frame=[0,50,300]"
        attack = self.image_bytes("animation=attack", "times=[0.4]", frame)
        aim = self.image_bytes("animation=aim", "times=[0.4]", frame)
        self.assertNotEqual(attack, aim)

        setup = self.image_bytes(frame)
        mage = self.image_bytes(frame, 'skins=["mage"]')
        self.assertNotEqual(setup, mage)
        project = json.loads(self.project.read_text(encoding="utf-8"))
        project["editor"]["preview_skins"] = ["mage"]
        self.project.write_text(json.dumps(project), encoding="utf-8")
        self.assertEqual(self.image_bytes(frame), mage)
        self.assertEqual(self.image_bytes(frame, 'skins=["default"]'), setup)

    def test_an_output_path_that_is_a_file(self):
        self.render("size=64")
        self.assert_refused(
            "render_failed", "render", self.project, "size=64", "out=player_idle.matl", exit_code=1)

    def test_refusals_write_nothing(self):
        before = {path: path.stat().st_mtime_ns for path in self.directory.rglob("*")}
        idle = "animation=idle"
        for arguments in (
                ("tims=[0]",), ("dry_run=true",), ("--dry-run",),
                (idle, "times=[]"), (idle, "times=0.5"), (idle, 'times=["0"]'),
                (idle, f"times={[0] * 65}"), (idle, "times=[-0.1]"), ("animation=12",),
                ("size=63",), ("size=2049",), ("size=100.5",), ("size=big",), ("skins=mage",),
                ("skins=[1]",), ("background=1",), ("bones=1",), ("sheet=1",), ("frame=[0,0]",), ("out=1",)):
            with self.subTest(arguments=arguments):
                self.assert_refused("usage", "render", self.project, *arguments, exit_code=2)
        message = self.assert_refused(
            "usage", "render", "missing.marrow", "tims=[0]", exit_code=2)["message"]
        self.assertIn("'tims'", message)
        self.assertIn("times", message)

        for arguments in (
                (idle, "times=[0,1.01]"), ("times=[0]",), ("background=red",),
                ("background=#12345",), ("background=#12345G",), ("frame=[0,0,0]",), ("out=",),
                (idle, "size=820", "sheet=true", f"times={[0] * 17}")):
            with self.subTest(arguments=arguments):
                self.assert_refused(
                    "invalid_request", "render", self.project, *arguments, exit_code=1)
        for argument in ("animation=nope", 'skins=["default","nope"]'):
            with self.subTest(argument=argument):
                self.assertIn("nope", self.assert_refused(
                    "not_found", "render", self.project, argument, exit_code=1)["message"])
        self.assert_refused("project_open_failed", "render", "missing.marrow", exit_code=1)
        self.assertEqual(
            {path: path.stat().st_mtime_ns for path in self.directory.rglob("*")}, before)

    def test_atlas_image_that_does_not_load(self):
        image = self.directory / "player_fixture.png"
        image.write_bytes(image.read_bytes()[:100])
        self.assertIn(str(image), self.assert_refused(
            "atlas_image_missing", "render", self.project, "out=shots", exit_code=1)["message"])
        image.unlink()
        self.assertIn(str(image), self.assert_refused(
            "atlas_image_missing", "render", self.project, "out=shots", exit_code=1)["message"])
        self.assertFalse((self.directory / "shots").exists())


class MarrowWorkflowTests(CliTestCase):
    def test_edit_a_pose_and_compare_the_images(self):
        """From reading the project to a saved and checked edit, with nothing but `marrow`."""
        directory = self.directory / "project"
        directory.mkdir()
        for name in PLAYER_IDLE:
            (self.directory / name).rename(directory / name)
        project = directory / "player_idle.marrow"

        def draw(name, *options):
            result = self.render_if_possible(
                project, "animation=idle", "times=[0.25]", f"out={self.directory / name}", *options)
            if result is None:
                return None, None
            image, = result["images"]
            return Path(image["path"]).read_bytes(), "frame=" + json.dumps(result["frame"])

        bones = {bone["name"]: bone
                 for bone in self.result("bones.describe", project)["scene_delta"]}
        self.assertEqual(bones["spine"]["parent"], "root")
        self.assertEqual(self.added_angles(project), {})
        before, frame = draw("before")
        if before is not None:
            self.assertEqual(draw("before2", frame)[0], before)

        saved = self.result(
            "set_transform", project, *SPINE_KEY, "time=0.25", "angle=40")["saved"]
        self.assertTrue(Path(saved["backup"]).is_file())
        if before is not None:
            self.assertNotEqual(draw("after", frame)[0], before)
        self.assertEqual(self.added_angles(project), {0.25: 40})

        elsewhere = self.directory / "elsewhere"
        self.assert_refused(
            "forbidden_path", "save", project, f"path={elsewhere / 'x.marrow'}", exit_code=1)
        self.assertFalse(elsewhere.exists())


if __name__ == "__main__":
    MARROW = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
