# The MCP server

The Model Context Protocol (MCP) server of Marrow is the command itself, `marrow mcp`
(`src/cli/mcp.cpp`). This directory holds only a check of it with the client of the official
Python SDK.

```sh
cmake -S . -B build && cmake --build build --target marrow
claude mcp add --transport stdio marrow -- "$PWD/build/marrow" mcp /path/to/hero/player_idle.marrow
```

- Tools, arguments and results: [cli.md](../../docs/root1/cli.md#as-an-mcp-server)
- Other clients, and what changed for users of the Python server that was here:
  [agent-control.md](../../docs/root1/agent-control.md#configuration)

## By hand

The server reads one JSON message a line and answers in lines. The end of its input ends it
and stops the calls that still run, so keep the input open until the answer is there:

```sh
(echo '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"marrow_read","arguments":{"op":"bones.list"}}}'
 sleep 1) | build/marrow mcp assets/fixtures/player_idle.marrow
```

## Tests

`tools/tests/test_marrow_mcp.py` talks to the server in such lines and is the CTest
`marrow.mcp`. It needs only the standard library.

`check_with_sdk.py` asks the server through the client of the SDK, as an application would.
CTest does not run it, because it needs the SDK. Run it after a change of `mcp.cpp`, once
with the newest SDK and once with SDK 1, whose client speaks only the older revisions of the
protocol. Keep the virtual environments outside of the repository:

```sh
python3 -m venv ~/mcp-new && ~/mcp-new/bin/pip install -r tools/mcp/requirements.txt
~/mcp-new/bin/python tools/mcp/check_with_sdk.py build/marrow

python3 -m venv ~/mcp-old && ~/mcp-old/bin/pip install 'mcp<2'
~/mcp-old/bin/python tools/mcp/check_with_sdk.py build/marrow
```

Each run ends with `all ok`. SDK 1 has one `skip`: its client does not tell the server when
it gives a call up, so that call, even an edit, runs to its end.
