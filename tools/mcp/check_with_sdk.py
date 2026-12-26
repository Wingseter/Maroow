"""Talk to `marrow mcp` with the client of the official MCP SDK, the way an application does.

Usage: <python with the mcp package> check_with_sdk.py <path to marrow>

Run by hand, in a virtual environment that has `pip install mcp`: once with the newest SDK and
once with `pip install 'mcp<2'`, which speaks only the older revisions of the protocol. The test
in CTest, tools/tests/test_marrow_mcp.py, needs no package and writes its JSON by hand; this one
shows that a real client reads the answers the same way. Works on copies of the fixtures.
"""
import asyncio
import importlib.metadata
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import anyio
from mcp import StdioServerParameters

FIXTURES = Path(__file__).resolve().parents[2] / "assets" / "fixtures"
PLAYER_IDLE = ("player_idle.marrow", "player_idle.mskl", "player_idle.matl", "player_fixture.png")
SDK = importlib.metadata.version("mcp")
EDIT = {"animation": "idle", "bone": "spine", "channel": "rotate", "time": 0.25}
TOOLS = ["marrow_help", "marrow_read", "marrow_edit", "marrow_render"]


def check(condition, what):
    print(("ok   " if condition else "FAIL ") + what)
    if not condition:
        check.failed += 1


check.failed = 0


def either(thing, camel, snake):
    """A member that SDK 1 names like the protocol and SDK 2 like Python."""
    return getattr(thing, camel) if hasattr(thing, camel) else getattr(thing, snake)


class Connection:
    """The same few calls for SDK 1 (`ClientSession`) and SDK 2 (`Client`)."""

    def __init__(self, marrow, project, mode):
        self.parameters = StdioServerParameters(command=marrow, args=["mcp", str(project)])
        self.mode = mode

    async def __aenter__(self):
        if SDK.startswith("1."):
            from mcp import ClientSession
            from mcp.client.stdio import stdio_client

            self.stack = stdio_client(self.parameters)
            read, write = await self.stack.__aenter__()
            self.client = ClientSession(read, write)
            await self.client.__aenter__()
            opened = await self.client.initialize()
            self.version, self.server = opened.protocolVersion, opened.serverInfo
            self.instructions = opened.instructions
        else:
            from mcp import Client

            self.client = Client(self.parameters, mode=self.mode)
            await self.client.__aenter__()
            self.version, self.server = self.client.protocol_version, self.client.server_info
            self.instructions = self.client.instructions
        return self

    async def __aexit__(self, *error):
        await self.client.__aexit__(*error)
        if SDK.startswith("1."):
            await self.stack.__aexit__(*error)

    async def call(self, tool, **arguments):
        """Returns (isError, the command's JSON or text, the other content blocks)."""
        result = await self.client.call_tool(tool, arguments)
        text = result.content[0].text
        is_error = either(result, "isError", "is_error")
        try:
            return is_error, json.loads(text), result.content[1:]
        except ValueError:
            return is_error, text, result.content[1:]


async def talk(marrow, directory, mode):
    project = directory / "player_idle.marrow"

    def angle():
        """The spine's rotate keys at 0.25 s, read with the command itself."""
        listed = json.loads(subprocess.run(
            [marrow, "timeline.keys", str(project), "animation=idle", "bone=spine",
             "kind=transform"], capture_output=True, text=True, check=True).stdout)
        lane = next(lane for lane in listed["scene_delta"]["lanes"] if lane["channel"] == "rotate")
        return [key["angle"] for key in lane["keys"] if key["time"] == 0.25]

    async with Connection(marrow, project, mode) as connection:
        print(f"-- SDK {SDK}, mode {mode}: protocol {connection.version}, "
              f"server {connection.server.name} {connection.server.version}")
        check(bool(connection.instructions) and "marrow_help" in connection.instructions,
              "the server gives its instructions")
        listed = (await connection.client.list_tools()).tools
        check([tool.name for tool in listed] == TOOLS, f"tools are {TOOLS}")
        read_only = {tool.name: either(tool.annotations, "readOnlyHint", "read_only_hint")
                     for tool in listed}
        check(read_only["marrow_read"] is True and read_only["marrow_edit"] is False,
              "marrow_read is marked read-only, marrow_edit is not")

        is_error, text, _ = await connection.call("marrow_help")
        check(not is_error and "set_transform" in text, "marrow_help gives the manual")
        is_error, help_one, _ = await connection.call("marrow_help", operation="set_transform")
        check(not is_error and "angle" in help_one["args"]["properties"],
              "marrow_help with an operation gives its schema")
        is_error, scene, _ = await connection.call("marrow_read", op="scene.describe")
        check(not is_error and scene["ok"] is True, "marrow_read answers on the default project")

        before = angle()
        is_error, tried, _ = await connection.call(
            "marrow_edit", op="set_transform", args={**EDIT, "angle": 33}, dry_run=True)
        check(not is_error and tried["scene_delta"]["dry_run"] is True and angle() == before,
              "dry_run reports and writes nothing")
        is_error, edited, _ = await connection.call(
            "marrow_edit", op="set_transform", args={**EDIT, "angle": 33})
        check(not is_error and edited["saved"] and angle() == [33], "marrow_edit saves the edit")
        is_error, undone, _ = await connection.call("marrow_edit", op="undo")
        check(not is_error and angle() == before, "op undo takes it back")

        is_error, refused, _ = await connection.call(
            "marrow_read", op="set_transform", args={**EDIT, "angle": 5})
        check(is_error is True and refused["error"]["code"] == "usage" and angle() == before,
              "an edit sent to marrow_read is an error the model can read")
        is_error, refused, _ = await connection.call(
            "marrow_edit", op="set_transform", args={**EDIT, "angel": 5})
        check(is_error is True and "angel" in refused["message"],
              "a wrong argument is an error that names it")
        try:
            result = await connection.client.call_tool("set_transform", {})
            unknown = either(result, "isError", "is_error")
        except Exception as error:  # SDK 1 raises McpError, SDK 2 MCPError
            unknown = "Unknown tool" in str(error)
        check(unknown, "a tool that does not exist is refused")

        is_error, drawn, pictures = await connection.call(
            "marrow_render", animation="idle", times=[0, 0.5], size=256,
            out=str(directory / "shots"))
        if is_error and drawn["error"]["code"] in ("render_unavailable", "render_unsupported"):
            print("skip render:", drawn["message"])
        else:
            kinds = [(block.type, either(block, "mimeType", "mime_type")) for block in pictures]
            check(not is_error and kinds == [("image", "image/png")] * 2,
                  f"marrow_render returns the two pictures themselves: {kinds}")

        if sys.platform != "win32":
            import fcntl

            # The lock that every edit of the project takes: while it is held, an edit waits.
            with open(directory / ".marrow-backups" / "player_idle.marrow.lock", "w") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                order = []

                async def one(name, tool, **arguments):
                    await connection.call(tool, **arguments)
                    order.append(name)

                async with anyio.create_task_group() as group:
                    group.start_soon(lambda: one(
                        "edit", "marrow_edit", op="set_transform",
                        args={**EDIT, "angle": 44}, lock_wait=20))
                    await anyio.sleep(0.5)
                    group.start_soon(lambda: one("read", "marrow_read", op="timeline.keys",
                                                 args={"animation": "idle"}))
                    while not order:
                        await anyio.sleep(0.05)
                    fcntl.flock(lock, fcntl.LOCK_UN)
                check(order == ["read", "edit"] and angle() == [44],
                      "a read is answered while an edit waits for the project")

                if SDK.startswith("1."):
                    # Its client drops the call without a notifications/cancelled, so the edit
                    # would still run. tools/tests/test_marrow_mcp.py sends that line by hand.
                    print("skip giving up a call: SDK 1 does not tell the server")
                    return
                fcntl.flock(lock, fcntl.LOCK_EX)
                with anyio.move_on_after(1) as scope:
                    await connection.call("marrow_edit", op="set_transform",
                                          args={**EDIT, "angle": 55}, lock_wait=20)
                fcntl.flock(lock, fcntl.LOCK_UN)
                await anyio.sleep(1)
                is_error, scene, _ = await connection.call("marrow_read", op="scene.describe")
                check(scope.cancelled_caught and angle() == [44] and not is_error,
                      "a call that the client gives up is stopped and the server goes on")


def main():
    marrow = str(Path(sys.argv[1]).resolve())
    modes = ["handshake"] if SDK.startswith("1.") else ["auto", "legacy"]
    for mode in modes:
        with tempfile.TemporaryDirectory(prefix="marrow-mcp-sdk-") as temporary:
            directory = Path(temporary).resolve()
            for name in PLAYER_IDLE:
                shutil.copyfile(FIXTURES / name, directory / name)
            asyncio.run(talk(marrow, directory, mode))
    print("FAILED" if check.failed else "all ok")
    return 1 if check.failed else 0


if __name__ == "__main__":
    sys.exit(main())
