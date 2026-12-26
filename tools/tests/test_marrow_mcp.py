"""Talk to `marrow mcp` in hand-written JSON-RPC lines, on temporary project copies.

Usage: test_marrow_mcp.py <path to marrow> [unittest options]

Needs no MCP package and no editor. tools/mcp/check_with_sdk.py asks the same of the server
through the client of the official SDK and is run by hand.
"""
import base64
import json
import os
from pathlib import Path
import random
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import zlib

if os.name == "posix":
    import fcntl
    import resource
    import signal

FIXTURES = Path(__file__).resolve().parents[2] / "assets" / "fixtures"
PLAYER_IDLE = ("player_idle.marrow", "player_idle.mskl", "player_idle.matl", "player_fixture.png")
MARROW = ""
TOOLS = ["marrow_help", "marrow_read", "marrow_edit", "marrow_render"]
MODERN = "2026-07-28"
HANDSHAKE = ["2024-11-05", "2025-06-18", "2025-11-25"]
VERSION_KEY = "io.modelcontextprotocol/protocolVersion"
CAPABILITIES_KEY = "io.modelcontextprotocol/clientCapabilities"
SERVER_KEY = "io.modelcontextprotocol/serverInfo"
EDIT = {"animation": "idle", "bone": "spine", "channel": "rotate", "time": 0.25}


def write_noise_png(path, side):
    """An RGBA picture that no compression makes small."""
    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body +
                struct.pack(">I", zlib.crc32(kind + body)))

    noise = random.Random(1)
    rows = b"".join(b"\x00" + noise.randbytes(side * 4) for _ in range(side))
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n" +
        chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 6, 0, 0, 0)) +
        chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class Server:
    """One `marrow mcp` process and the lines it answers with."""

    def __init__(self, test, *arguments, **options):
        self.test = test
        self.process = subprocess.Popen(
            [MARROW, "mcp", *map(str, arguments)], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", **options)
        test.addCleanup(self.close)
        self.next_id = 0
        self.answers = {}
        self.arrived = threading.Condition()
        self.order = []
        self.ended = False
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()

    def read(self):
        try:
            with self.process.stdout:
                for line in self.process.stdout:
                    message = json.loads(line)
                    with self.arrived:
                        self.answers[message.get("id")] = message
                        self.order.append(message.get("id"))
                        self.arrived.notify_all()
        finally:
            with self.arrived:
                self.ended = True
                self.arrived.notify_all()

    def close(self):
        """Ends the input, which ends the server. Returns its exit code."""
        if not self.process.stdin.closed:
            try:
                self.process.stdin.close()
            except BrokenPipeError:
                pass
            self.stderr = self.process.stderr.read()
            self.process.stderr.close()
            self.reader.join(timeout=20)
        return self.process.wait(timeout=20)

    def line(self, text):
        try:
            self.process.stdin.write(text + "\n")
            self.process.stdin.flush()
        except BrokenPipeError:
            pass  # The server is gone; `answer` says so.

    def send(self, method, params=None, modern=False, **members):
        """Sends a request without waiting. Returns its id."""
        self.next_id += 1
        if modern:
            params = {**(params or {}), "_meta": {VERSION_KEY: MODERN, CAPABILITIES_KEY: {}}}
        message = {"jsonrpc": "2.0", "id": self.next_id, "method": method, **members}
        if params is not None:
            message["params"] = params
        self.line(json.dumps(message, ensure_ascii=False))
        return self.next_id

    def notify(self, method, params):
        self.line(json.dumps({"jsonrpc": "2.0", "method": method, "params": params}))

    def answer(self, request_id, timeout=30):
        with self.arrived:
            self.arrived.wait_for(lambda: request_id in self.answers or self.ended, timeout)
            self.test.assertIn(
                request_id, self.answers,
                "the server ended without an answer" if self.ended else "no answer in time")
            return self.answers[request_id]

    def result(self, method, params=None, **options):
        answer = self.answer(self.send(method, params, **options))
        self.test.assertNotIn("error", answer)
        return answer["result"]

    def error(self, method, params=None, **options):
        answer = self.answer(self.send(method, params, **options))
        self.test.assertNotIn("result", answer)
        return answer["error"]

    def send_call(self, tool, **options):
        modern = options.pop("modern", False)
        return self.send("tools/call", {"name": tool, "arguments": options}, modern=modern)

    def call(self, tool, **arguments):
        """Returns (isError, the JSON of the first text block, the other blocks)."""
        result = self.answer(self.send_call(tool, **arguments))["result"]
        first = result["content"][0]
        self.test.assertEqual(first["type"], "text")
        return result["isError"], json.loads(first["text"]), result["content"][1:]


class McpTestCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="marrow-mcp-")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name).resolve()
        for name in PLAYER_IDLE:
            shutil.copyfile(FIXTURES / name, self.directory / name)
        self.project = self.directory / "player_idle.marrow"

    def server(self, *arguments, **options):
        return Server(self, *arguments, cwd=self.directory, **options)

    def marrow(self, *arguments):
        return json.loads(subprocess.run(
            [MARROW, *map(str, arguments)], cwd=self.directory, timeout=60,
            capture_output=True, text=True, encoding="utf-8").stdout)

    def angles(self):
        """The spine's rotate keys at 0.25 s."""
        lanes = self.marrow("timeline.keys", self.project, "animation=idle", "bone=spine",
                            "kind=transform")["scene_delta"]["lanes"]
        keys = next(lane for lane in lanes if lane["channel"] == "rotate")["keys"]
        return [key["angle"] for key in keys if key["time"] == 0.25]


class ProtocolTests(McpTestCase):
    def test_handshake_picks_a_version_the_client_knows(self):
        server = self.server()
        for asked, given in (("2025-11-25", "2025-11-25"), ("2025-06-18", "2025-06-18"),
                             ("2025-03-26", "2024-11-05"), ("2024-11-05", "2024-11-05"),
                             ("2099-01-01", "2025-11-25"), ("2000-01-01", "2025-11-25")):
            with self.subTest(asked=asked):
                result = server.result("initialize", {
                    "protocolVersion": asked, "capabilities": {},
                    "clientInfo": {"name": "test", "version": "0"}})
                self.assertEqual(result["protocolVersion"], given)
                self.assertEqual(result["capabilities"], {"tools": {}})
                self.assertEqual(result["serverInfo"]["name"], "marrow")
                self.assertNotIn("resultType", result)
        self.assertEqual(server.result("initialize")["protocolVersion"], HANDSHAKE[-1])
        # An id comes back as it was written, with every digit.
        server.line('{"jsonrpc":"2.0","method":"ping","id":9007199254740993}')
        self.assertEqual(server.answer(9007199254740993)["result"], {})
        server.notify("notifications/initialized", {})
        self.assertEqual(server.result("ping"), {})
        # What Claude Code shows of the instructions.
        self.assertLess(len(result["instructions"]), 4096)
        for tool in TOOLS:
            self.assertIn(tool, result["instructions"])

    def test_modern_requests_carry_their_version(self):
        server = self.server(self.project)
        discovered = server.result("server/discover", modern=True)
        self.assertEqual(discovered["supportedVersions"], [MODERN, *reversed(HANDSHAKE)])
        self.assertEqual(discovered["capabilities"], {"tools": {}})
        self.assertIn(str(self.project), discovered["instructions"])
        listed = server.result("tools/list", modern=True)
        for result in (discovered, listed):
            self.assertEqual(result["resultType"], "complete")
            self.assertEqual((result["ttlMs"], result["cacheScope"]), (0, "private"))
            self.assertEqual(result["_meta"][SERVER_KEY]["name"], "marrow")
        called = server.answer(server.send_call("marrow_read", op="scene.describe", modern=True))
        self.assertEqual(called["result"]["resultType"], "complete")
        self.assertIs(called["result"]["isError"], False)

        error = server.error("tools/list", {"_meta": {VERSION_KEY: "2027-01-01",
                                                      CAPABILITIES_KEY: {}}})
        self.assertEqual(error["code"], -32022)
        self.assertEqual(error["data"]["requested"], "2027-01-01")
        self.assertEqual(error["data"]["supported"], [MODERN, *reversed(HANDSHAKE)])
        for method, meta, wrong in (
                ("tools/list", {VERSION_KEY: MODERN}, CAPABILITIES_KEY),
                ("tools/list", {VERSION_KEY: MODERN, CAPABILITIES_KEY: 1}, CAPABILITIES_KEY),
                ("tools/list", {VERSION_KEY: 2026, CAPABILITIES_KEY: {}}, VERSION_KEY),
                ("server/discover", {}, VERSION_KEY)):
            with self.subTest(method=method, meta=meta):
                error = server.error(method, {"_meta": meta})
                self.assertEqual(error["code"], -32602)
                self.assertIn(wrong, error["message"])

    def test_what_is_not_a_request_of_this_server(self):
        server = self.server()
        self.assertEqual(server.error("resources/list")["code"], -32601)
        error = server.error("tools/call", {"name": "set_transform", "arguments": {}})
        self.assertEqual((error["code"], error["message"]), (-32602, "Unknown tool: set_transform"))
        server.line("{not json")
        self.assertEqual(server.answer(None)["error"]["code"], -32700)
        server.line("[]")
        server.line("")
        server.notify("notifications/unknown", {})
        server.notify("notifications/cancelled", {"requestId": 999})
        server.line(json.dumps({"jsonrpc": "2.0", "id": "answer", "result": {}}))
        server.line(json.dumps({"jsonrpc": "2.0", "id": {"an": "object"}, "method": "ping"}))
        for wrong in {"id": "no method"}, {"id": "a number", "method": 5}:
            server.line(json.dumps({"jsonrpc": "2.0", **wrong}))
            self.assertEqual(server.answer(wrong["id"])["error"]["code"], -32600)
        self.assertEqual(server.result("ping"), {})
        self.assertNotIn("answer", server.answers)
        self.assertEqual(server.close(), 0)
        self.assertEqual(server.stderr, "")
        # Not JSON, not an object, and an id that is neither text nor a number.
        self.assertEqual(server.order.count(None), 3)
        self.assertEqual(server.answers[None]["error"]["code"], -32600)

    def test_command_line(self):
        for arguments in (("a.marrow", "b.marrow"), ("--project",)):
            completed = subprocess.run(
                [MARROW, "mcp", *arguments], stdin=subprocess.DEVNULL, capture_output=True,
                text=True)
            self.assertEqual((completed.returncode, completed.stdout), (2, ""))
            self.assertIn("marrow mcp [<project.marrow>]", completed.stderr)


class ToolTests(McpTestCase):
    def test_tool_list(self):
        without = self.server().result("tools/list")["tools"]
        with_default = self.server("player_idle.marrow").result("tools/list")["tools"]
        self.assertEqual([tool["name"] for tool in without], TOOLS)
        for tool in without:
            with self.subTest(tool=tool["name"]):
                # The Claude API takes these names, and no oneOf at the top of a schema.
                self.assertRegex(tool["name"], r"\A[a-zA-Z0-9_-]{1,64}\Z")
                schema = tool["inputSchema"]
                self.assertEqual(schema["type"], "object")
                self.assertFalse({"oneOf", "anyOf", "allOf"} & set(schema))
                self.assertLess(len(tool["description"]), 1024)
                self.assertIs(tool["annotations"]["openWorldHint"], False)
                needs_project = tool["name"] != "marrow_help"
                self.assertEqual("project" in schema["properties"], needs_project)
                self.assertEqual("project" in schema.get("required", []), needs_project)
        hints = {tool["name"]: tool["annotations"] for tool in without}
        self.assertIs(hints["marrow_help"]["readOnlyHint"], True)
        self.assertIs(hints["marrow_read"]["readOnlyHint"], True)
        self.assertEqual((hints["marrow_edit"]["readOnlyHint"],
                          hints["marrow_edit"]["destructiveHint"]), (False, True))
        self.assertEqual((hints["marrow_render"]["readOnlyHint"],
                          hints["marrow_render"]["destructiveHint"],
                          hints["marrow_render"]["idempotentHint"]), (False, False, True))
        # marrow_render takes what `marrow help render` lists.
        render = without[3]["inputSchema"]["properties"]
        listed = self.marrow("help", "render")["args"]["properties"]
        self.assertEqual({name: render[name] for name in listed}, listed)
        self.assertEqual(set(render) - set(listed), {"project", "lock_wait", "attach"})

        for tool in with_default[1:]:
            self.assertNotIn("project", tool["inputSchema"].get("required", []))
            self.assertIn(str(self.project),
                          tool["inputSchema"]["properties"]["project"]["description"])
        # One tool per operation was 40 kB. Four tools stay a tenth of that.
        self.assertLess(len(json.dumps(without, separators=(",", ":"))), 6000)

    def test_help(self):
        server = self.server()
        result = server.result("tools/call", {"name": "marrow_help"})
        self.assertIs(result["isError"], False)
        overview = result["content"][0]["text"]
        self.assertEqual(overview + "\n", subprocess.run(
            [MARROW, "help"], capture_output=True, text=True, encoding="utf-8").stdout)
        is_error, one, _ = server.call("marrow_help", operation="set_transform")
        self.assertEqual((is_error, one), (False, self.marrow("help", "set_transform")))
        is_error, unknown, _ = server.call("marrow_help", operation="set_transfrom")
        self.assertEqual((is_error, unknown["error"]["code"]), (True, "unknown_operation"))
        is_error, usage, _ = server.call("marrow_help", operation=5)
        self.assertEqual((is_error, usage["error"]["code"]), (True, "usage"))

    def test_read_and_edit(self):
        server = self.server()
        is_error, scene, rest = server.call(
            "marrow_read", project=str(self.project), op="scene.describe")
        self.assertEqual((is_error, rest), (False, []))
        self.assertEqual(scene, self.marrow("scene.describe", self.project))
        # A relative path counts from where the server was started.
        is_error, keys, _ = server.call(
            "marrow_read", project="player_idle.marrow", op="timeline.keys",
            args={"animation": "idle", "bone": "spine"})
        self.assertEqual((is_error, keys["ok"]), (False, True))

        edit = {"project": str(self.project), "op": "set_transform", "args": {**EDIT, "angle": 33}}
        is_error, tried, _ = server.call("marrow_edit", dry_run=True, **edit)
        self.assertEqual((is_error, tried["scene_delta"]["dry_run"]), (False, True))
        self.assertNotIn("saved", tried)
        self.assertEqual(self.angles(), [])
        is_error, done, _ = server.call("marrow_edit", **edit)
        self.assertEqual((is_error, done["saved"]["path"]), (False, str(self.project)))
        self.assertEqual(self.angles(), [33])
        is_error, undone, _ = server.call("marrow_edit", project=str(self.project), op="undo")
        self.assertEqual((is_error, undone["ok"]), (False, True))
        self.assertEqual(self.angles(), [])

        # `marrow run` is op batch here, under either name.
        for op in ("batch", "run"):
            is_error, batch, _ = server.call(
                "marrow_edit", project=str(self.project), op=op, dry_run=True,
                args={"commands": [{"op": "set_transform", "args": {**EDIT, "angle": 1}}]})
            self.assertEqual((is_error, batch["op"], batch["scene_delta"]["count"]),
                             (False, "batch", 1))

    def test_names_outside_ascii(self):
        folder = self.directory / "한글 폴더"
        folder.mkdir()
        for name in PLAYER_IDLE:
            shutil.copyfile(FIXTURES / name, folder / name)
        project = folder / "기사 1.marrow"
        (folder / "player_idle.marrow").rename(project)
        server = self.server(project.relative_to(self.directory))
        is_error, done, _ = server.call(
            "marrow_edit", op="animation.duplicate", args={"source": "idle", "name": "숨 쉬기"})
        self.assertEqual((is_error, done["saved"]["path"]), (False, str(project)), done)
        is_error, listed, _ = server.call("marrow_read", op="animation.list")
        self.assertIn("숨 쉬기", listed["scene_delta"])
        self.assertEqual(listed, self.marrow("animation.list", project))

    def test_a_name_that_is_not_utf_8(self):
        # The protocol is UTF-8. A strict client ends the session over any other byte.
        for name in PLAYER_IDLE[:3]:
            path = self.directory / name
            path.write_bytes(path.read_bytes().replace(
                b'"arm_l"', b'"\xfc \xed\xa0\x80 \xc0\xaf \xea\xb0 \xea\xb0\x80 \xf0\x9d\x84\x9e"'))
        is_error, listed, _ = self.server(self.project).call("marrow_read", op="bones.list")
        self.assertIs(is_error, False)
        # Latin-1, a surrogate, a longer form than needed and half a character; then two right ones.
        self.assertEqual(listed["scene_delta"][2],
                         "\ufffd \ufffd\ufffd\ufffd \ufffd\ufffd \ufffd\ufffd 가 \U0001d11e")

    def test_refusals_are_results_the_model_reads(self):
        server = self.server(self.project)
        for message, tool, arguments in (
                ("call it with marrow_edit", "marrow_read",
                 {"op": "set_transform", "args": {**EDIT, "angle": 5}}),
                ("call it with marrow_read", "marrow_edit", {"op": "scene.describe"}),
                ("marrow_render", "marrow_read", {"op": "render"}),
                ("marrow_help", "marrow_read", {"op": "help"}),
                ("beside op and args", "marrow_edit",
                 {"op": "set_transform", "args": {**EDIT, "angle": 5, "dry_run": True}}),
                ("only marrow_edit", "marrow_read", {"op": "scene.describe", "dry_run": True}),
                ("only marrow_edit", "marrow_render", {"dry_run": False}),
                ("needs op", "marrow_edit", {"args": {}}),
                ("args", "marrow_edit", {"op": "undo", "args": []}),
                ("lock_wait", "marrow_edit", {"op": "undo", "lock_wait": -1}),
                ("'sise'", "marrow_render", {"sise": 64}),
                ("op holds a NUL", "marrow_read", {"op": "scene.describe\0"})):
            with self.subTest(tool=tool, arguments=arguments):
                is_error, refused, _ = server.call(tool, **arguments)
                self.assertEqual((is_error, refused["ok"], refused["error"]["code"]),
                                 (True, False, "usage"), refused)
                self.assertIn(message, refused["message"])
        # What the command refuses itself comes back as it printed it.
        is_error, refused, _ = server.call(
            "marrow_edit", op="set_transform", args={**EDIT, "angel": 5})
        self.assertEqual(refused, self.marrow(
            "set_transform", self.project, "--args", json.dumps({**EDIT, "angel": 5})))
        self.assertEqual((is_error, refused["error"]["code"]), (True, "usage"))
        # `marrow mcp` is a command, and no operation.
        for tool in "marrow_read", "marrow_edit":
            for op in "bones.descripe", "mcp", "--dry-run", "":
                with self.subTest(tool=tool, op=op):
                    is_error, refused, _ = server.call(tool, op=op, args={"a": 1})
                    self.assertEqual((is_error, refused["error"]["code"]),
                                     (True, "unknown_operation"))
                    self.assertIn(f"'{op}'", refused["message"])
        is_error, refused, _ = server.call("marrow_edit", op="redo")
        self.assertEqual((is_error, refused["error"]["code"]), (True, "unsupported"))
        is_error, refused, _ = server.call("marrow_read", project="none.marrow", op="bones.list")
        self.assertIs(is_error, True)
        self.assertEqual(self.angles(), [])

        is_error, refused, _ = self.server().call("marrow_read", op="scene.describe")
        self.assertEqual((is_error, refused["error"]["code"]), (True, "usage"))
        self.assertIn("project", refused["message"])

    def test_arguments_that_are_no_object(self):
        server = self.server(self.project)
        for arguments, message in (
                (None, "marrow_read needs op"),
                ([], "The arguments of marrow_read must be an object, not an array"),
                ("op=undo", "The arguments of marrow_read must be an object")):
            with self.subTest(arguments=arguments):
                result = server.result(
                    "tools/call", {"name": "marrow_read", "arguments": arguments})
                self.assertIs(result["isError"], True)
                self.assertIn(message, json.loads(result["content"][0]["text"])["message"])
        manual = server.result("tools/call", {"name": "marrow_help", "arguments": None})
        self.assertIs(manual["isError"], False)

    def test_arguments_larger_than_a_command_line(self):
        # The arguments go to the command through its input: a command line takes 32 kB on
        # Windows, one argument 128 kB on Linux, and all of them 1 MB on macOS.
        name = "x" * 1_100_000
        is_error, refused, _ = self.server(self.project).call(
            "marrow_read", op="timeline.keys", args={"animation": "idle", "bone": name})
        self.assertEqual((is_error, refused["error"]["code"]), (True, "not_found"))
        self.assertIn(name, refused["message"])
        # A command that ends without reading them is answered all the same.
        is_error, refused, _ = self.server(self.project).call(
            "marrow_read", op="bones.descripe", args={"bone": name})
        self.assertEqual((is_error, refused["error"]["code"]), (True, "unknown_operation"))
        # The same route by hand.
        completed = subprocess.run(
            [MARROW, "timeline.keys", str(self.project), "--args", "-"],
            input='{"animation":"idle"}', capture_output=True, text=True, encoding="utf-8")
        self.assertEqual((completed.returncode, json.loads(completed.stdout)["ok"]), (0, True))

    def test_render_returns_the_pictures(self):
        server = self.server(self.project)
        # A relative directory counts from where the server was started, like a project.
        is_error, drawn, pictures = server.call(
            "marrow_render", animation="idle", times=[0, 0.5], size=128, out="shots")
        code = drawn.get("error", {}).get("code")
        if code == "render_unavailable" or (
                code == "render_unsupported" and sys.platform != "darwin"):
            self.assertIs(is_error, True)
            self.skipTest(drawn["message"])
        self.assertIs(is_error, False)
        images = drawn["scene_delta"]["images"]
        self.assertEqual(len(pictures), 2)
        for picture, image in zip(pictures, images):
            self.assertEqual(Path(image["path"]).parent, self.directory / "shots")
            self.assertEqual((picture["type"], picture["mimeType"]), ("image", "image/png"))
            self.assertEqual(base64.b64decode(picture["data"]), Path(image["path"]).read_bytes())

        is_error, named, pictures = server.call(
            "marrow_render", animation="idle", times=[0, 0.5], size=128, out="shots",
            attach=False)
        self.assertEqual((is_error, pictures), (False, []))
        self.assertEqual(named["scene_delta"]["images"], images)

        is_error, drawn, pictures = server.call(
            "marrow_render", animation="idle", times=[0, 0.5], size=128, sheet=True)
        self.assertEqual(len(pictures), 1)
        self.assertEqual(base64.b64decode(pictures[0]["data"]),
                         Path(drawn["scene_delta"]["sheet"]["path"]).read_bytes())

        # More than 700 kB of pictures: those that fit, in order, and a line that says so.
        # A texture of noise does not compress, so its pictures are large.
        write_noise_png(self.directory / "player_fixture.png", 256)
        is_error, drawn, rest = server.call(
            "marrow_render", animation="idle", times=[0, 0.25, 0.5, 0.75], size=512)
        sizes = [Path(image["path"]).stat().st_size for image in drawn["scene_delta"]["images"]]
        self.assertGreater(sum(sizes), 700_000, sizes)
        fitting = next(count for count in range(5) if sum(sizes[:count + 1]) > 700_000)
        self.assertEqual([block["type"] for block in rest], ["image"] * fitting + ["text"])
        self.assertIn(f"{fitting} of 4 pictures follow", rest[-1]["text"])
        self.assertIs(is_error, False)


@unittest.skipUnless(os.name == "posix", "uses POSIX file locks, signals and limits")
class ProcessTests(McpTestCase):
    """What becomes of the commands when calls wait, fail or are given up."""

    WAITING_EDIT = {"op": "set_transform", "args": {**EDIT, "angle": 44}, "lock_wait": 30}

    def lock(self):
        """Holds the project's lock, for which every edit waits."""
        directory = self.directory / ".marrow-backups"
        directory.mkdir(exist_ok=True)
        handle = open(directory / "player_idle.marrow.lock", "w")
        self.addCleanup(handle.close)
        fcntl.flock(handle, fcntl.LOCK_EX)
        return handle

    def commands(self, process):
        return [int(pid) for pid in subprocess.run(
            ["pgrep", "-P", str(process.pid)], capture_output=True, text=True).stdout.split()]

    def wait_for_commands(self, process, count):
        deadline = time.monotonic() + 20
        while len(running := self.commands(process)) != count:
            self.assertIsNone(process.poll(), "the server ended")
            self.assertLess(time.monotonic(), deadline, f"{running} run, not {count} commands")
            time.sleep(0.02)
        return running

    def assert_ends_at_once(self, server):
        """A command that is not stopped waits for the lock, longer than this."""
        started = time.monotonic()
        self.assertEqual(server.close(), 0)
        self.assertLess(time.monotonic() - started, 15)

    def raw_server(self):
        """A server whose answers nobody reads yet. It is ended if the test hangs."""
        process = subprocess.Popen(
            [MARROW, "mcp", str(self.project)], cwd=self.directory, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        watchdog = threading.Timer(30, process.kill)
        watchdog.start()
        for pipe in process.stderr, process.stdout, process.stdin:
            self.addCleanup(pipe.close)
        for action in watchdog.cancel, process.wait, process.kill:
            self.addCleanup(action)
        return process

    @staticmethod
    def raw_call(process, number, tool, arguments):
        process.stdin.write(json.dumps({
            "jsonrpc": "2.0", "id": number, "method": "tools/call",
            "params": {"name": tool, "arguments": arguments}}).encode() + b"\n")
        process.stdin.flush()

    def fill_the_output(self, process):
        """Asks for more than a pipe holds, so that the server cannot write it all."""
        for number in range(20):
            self.raw_call(process, number, "marrow_help", {})
        self.assertTrue(select.select([process.stdout], [], [], 20)[0])
        time.sleep(0.5)

    def test_calls_run_side_by_side(self):
        server = self.server(self.project)
        handle = self.lock()
        waiting = server.send_call("marrow_edit", **self.WAITING_EDIT)
        self.wait_for_commands(server.process, 1)
        is_error, scene, _ = server.call("marrow_read", op="scene.describe")
        self.assertIs(is_error, False)
        self.assertEqual(server.result("ping"), {})
        self.assertNotIn(waiting, server.answers)
        fcntl.flock(handle, fcntl.LOCK_UN)
        self.assertIs(server.answer(waiting)["result"]["isError"], False)
        self.assertEqual(self.angles(), [44])

    def test_a_cancelled_call_is_stopped_and_not_answered(self):
        server = self.server(self.project)
        handle = self.lock()
        for request_id in ("text-id", 7):
            with self.subTest(request_id=request_id):
                server.send("tools/call", {
                    "name": "marrow_edit", "arguments": self.WAITING_EDIT}, id=request_id)
                self.wait_for_commands(server.process, 1)
                server.notify("notifications/cancelled",
                              {"requestId": request_id, "reason": "test"})
                self.wait_for_commands(server.process, 0)
        fcntl.flock(handle, fcntl.LOCK_UN)
        self.assertEqual(server.result("ping"), {})
        self.assertEqual(self.angles(), [])
        self.assertEqual(server.close(), 0)
        self.assertFalse({"text-id", 7} & set(server.order))

    def test_an_id_belongs_to_one_running_call(self):
        server = self.server(self.project)
        self.lock()
        edit = {"name": "marrow_edit", "arguments": self.WAITING_EDIT}
        server.send("tools/call", edit, id="one")
        running = self.wait_for_commands(server.process, 1)
        # Of two under one id only one could be cancelled, or stopped at the end.
        server.send("tools/call", edit, id="one")
        self.assertEqual(server.answer("one")["error"]["code"], -32600)
        self.assertEqual(self.commands(server.process), running)
        server.notify("notifications/cancelled", {"requestId": "one"})
        self.wait_for_commands(server.process, 0)
        # The id is free again.
        del server.answers["one"]
        server.send("tools/call", {
            "name": "marrow_read", "arguments": {"op": "scene.describe"}}, id="one")
        self.assertIs(server.answer("one")["result"]["isError"], False)
        self.assertEqual(self.angles(), [])

    def test_the_end_of_input_stops_the_commands(self):
        server = self.server(self.project)
        self.lock()
        server.send_call("marrow_edit", **self.WAITING_EDIT)
        self.wait_for_commands(server.process, 1)
        self.assert_ends_at_once(server)
        self.assertEqual(server.order, [])
        self.assertEqual(self.angles(), [])

    def test_a_client_that_leaves_in_the_middle_of_an_answer(self):
        process = self.raw_server()
        handle = self.lock()
        self.raw_call(process, "edit", "marrow_edit", self.WAITING_EDIT)
        self.wait_for_commands(process, 1)
        self.fill_the_output(process)
        process.stdout.close()
        process.stdin.close()
        self.assertEqual(process.wait(timeout=20), 0)
        self.assertEqual(process.stderr.read(), b"")
        fcntl.flock(handle, fcntl.LOCK_UN)
        self.assertEqual(self.angles(), [])

    def test_a_client_that_writes_before_it_reads(self):
        process = self.raw_server()
        self.fill_the_output(process)
        # An answer that cannot go out must not keep the server from reading, say, a cancel.
        process.stdin.write(json.dumps({
            "jsonrpc": "2.0", "method": "notifications/x", "params": {"x": "x" * 1_000_000}
        }).encode() + b"\n")
        process.stdin.flush()
        answered = {json.loads(process.stdout.readline())["id"] for _ in range(20)}
        self.assertEqual(answered, set(range(20)))

    def test_a_command_that_answers_before_it_reads(self):
        # It refuses the option at once, with more text than a pipe holds, while its arguments,
        # which are as large, are still on their way to it.
        is_error, refused, _ = self.server().call(
            "marrow_read", project="--" + "x" * 100_000, op="timeline.keys",
            args={"animation": "x" * 1_000_000})
        self.assertEqual((is_error, refused["error"]["code"]), (True, "usage"))
        self.assertIn("Unknown option", refused["message"])

    def test_a_command_that_dies_ends_one_call(self):
        server = self.server(self.project)
        self.lock()
        call = server.send_call("marrow_edit", **self.WAITING_EDIT)
        command, = self.wait_for_commands(server.process, 1)
        os.kill(command, signal.SIGKILL)
        result = server.answer(call)["result"]
        failed = json.loads(result["content"][0]["text"])
        self.assertEqual((result["isError"], failed["ok"], failed["error"]["code"]),
                         (True, False, "internal_error"))
        self.assertIn("Read the project again", failed["message"])
        is_error, _, _ = server.call("marrow_read", op="scene.describe")
        self.assertIs(is_error, False)

    def test_a_command_that_cannot_start_ends_one_call(self):
        # Two pipes for every call, until there are none left.
        server = self.server(self.project, preexec_fn=lambda: resource.setrlimit(
            resource.RLIMIT_NOFILE, (16, 16)))
        handle = self.lock()
        calls = [server.send_call("marrow_edit", **self.WAITING_EDIT) for _ in range(12)]
        with server.arrived:
            self.assertTrue(server.arrived.wait_for(lambda: server.answers, 20))
        self.assertEqual(server.result("ping"), {})
        fcntl.flock(handle, fcntl.LOCK_UN)
        codes = [json.loads(server.answer(call)["result"]["content"][0]["text"])
                 .get("error", {}).get("code") for call in calls]
        self.assertEqual(set(codes), {None, "internal_error"}, codes)
        self.assertEqual(self.angles(), [44])

    def test_signals_that_the_client_ignores(self):
        def ignore():
            for name in signal.SIGCHLD, signal.SIGTERM:
                signal.signal(name, signal.SIG_IGN)

        server = self.server(self.project, preexec_fn=ignore)
        # Where SIGCHLD is ignored, some systems keep no exit code of a command.
        is_error, refused, _ = server.call("marrow_read", project="none.marrow", op="bones.list")
        self.assertEqual((is_error, refused["ok"]), (True, False))
        self.lock()
        server.send_call("marrow_edit", **self.WAITING_EDIT)
        self.wait_for_commands(server.process, 1)
        self.assert_ends_at_once(server)
        self.assertEqual(self.angles(), [])


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    MARROW = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
