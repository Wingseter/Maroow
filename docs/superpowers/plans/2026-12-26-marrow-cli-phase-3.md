# Phase 3: the MCP server is `marrow mcp`

**Goal:** an agent that speaks MCP gets exactly what `marrow` gives. It works on a project
file with no editor running, and on what the editor holds when one is open. The server is
part of the `marrow` program (`marrow mcp`), speaks the protocol over stdin and stdout, and
runs one `marrow` command for every tool call. The argument schemas are written once, in
C++. The Python server, its socket client, its copies of the schemas and its three test
files go.

Three milestones. Each ends with a build without warnings and `ctest` green; M1 can be
merged alone, M2 after M1, M3 after M2. Do not commit unless asked. What came out differently
is under Progress.

A prototype of all code of the three milestones was built and passed the whole suite before the
work began. Its tools are not in the project.

Files outside the job's own list that this plan changes, none of them owned by another
job: `include/marrow/editor/agent_dispatch.hpp`, `tools/tests/test_marrow_cli.py`,
`tools/tests/test_marrow_mcp.py` (new), `AGENTS.md`. Shared with the other jobs:
`CMakeLists.txt` (one source line, three tests) and `docs/`.

## Not in this plan

- The editor's TCP socket (`src/editor/agent_socket.*`, `--agent-port`, `--agent-token`)
  stays as it is. See Decisions.
- No operation changes what it does. No registry row is added or removed (69).
- `marrow` gains nothing but `mcp` and `--args -`.
- No MCP resources, prompts, sampling, logging, progress messages or HTTP transport.
- Windows and Linux are written for but only macOS is run here. See Portability.

## What the code does today (checked at `b129301`)

- `tools/mcp/server.py` (68 lines) is a `mcp.server.Server("marrow-control")`. Its
  `handle_list_tools` returns `inspection.get_tools() + editing.get_tools()`, 69 tools, one
  per registry operation and named like it. `handle_call_tool` sends `{op, args}` through
  `MarrowClient.send_command` (`marrow_client.py`, 137 lines) to the socket of a **running
  editor** and returns `json.dumps(result, indent=2)` as one text block. `isError` is never
  set. It also serves the resource `marrow://scene` (the result of `scene.describe`) and the
  prompt `create-idle-loop`, whose text ends with "save".
- Without an editor started with `--agent-port` nothing works. The editor serves one
  client at a time. `save`, `export_runtime`, `import.*` and `atlas.pack` queue a review in
  the Agent panel there; `marrow` writes by itself.
- The schemas: `tools/mcp/tools/inspection.py` (244 lines) and `editing.py` (1,445) build
  `types.Tool` objects. `export_operation_schemas.py` writes them to
  `src/editor/agent_operation_schemas.inc` (208 lines, 40,557 bytes, "Generated … Do not
  edit"), which `src/editor/agent_operation_schemas.cpp` includes into `kOperationDocs`.
  CTest `marrow.operation_schemas` runs the exporter with `--check`. The exporter's
  `check_schema` also refuses a schema keyword that `src/cli/argument_check.cpp` would not
  check (`KEYWORDS`).
- Readers of the table: `command_help` and `overview_text` in `src/cli/commands.cpp`
  (`marrow help`), `arguments_problem` in `src/cli/argument_check.cpp` (every `marrow`
  call), and `validate_agent_operation_registry` in `src/editor/agent_dispatch.cpp` (every
  registry row has a schema row and the other way round; run by
  `marrow.agent_dispatch_smoke`). The socket never looks at a schema.
- 37 of the 69 schemas list a top-level `dry_run` boolean. The command refuses it:
  `unknown_name` in `argument_check.cpp` answers "Use --dry-run instead of a dry_run
  argument." before it looks at the schema, and `marrow help` and `docs/root1/cli.md` both
  tell the reader to use `--dry-run` even where a schema lists `dry_run`. So the schemas
  that `marrow help` prints list an argument that `marrow` never takes.
- `marrow` (`src/cli/main.cpp`, `run`): `help` first, then `command_help(command)` decides
  whether the command exists, then `parse_command_line` (`command_line.cpp`), then
  `misused_option`, `read_run_input`, `arguments_problem`. Arguments come as `key=value`
  or as `--args '<json object>'`, so always on the command line.
- `render` writes one PNG per pose into `out`, or a new temporary directory, and names the
  files in `scene_delta.images[].path`, and `scene_delta.sheet.path` with `sheet=true`.
- Who uses the socket besides the Python server: the editor (`shell_main.cpp` reads
  `--agent-port` and `--agent-token`, `shell_agent_panel.cpp` starts and stops the
  listener, `shell_live_project.cpp` drains it); `src/tests/agent_socket_tests.cpp` (CTest
  `marrow.agent_socket_transport`); `src/tests/live_host.cpp` with two tests of
  `tools/tests/test_editor_text_fields.py` (CTest `marrow.editor_text_fields`). Nothing
  else in the repository connects to it.
- Tests of the Python side: `test_transport.py` (534 lines, 20 tests of `MarrowClient`
  against a stand-in peer, CTest `marrow.mcp_transport`), `test_stdio.py` (107 lines,
  needs the venv), `test_client.py` (2,026 lines, by hand). `test_client.py` does not
  speak MCP at all: it imports `MarrowClient` and sends 195 commands of 59 operations to
  the socket of a live editor, and it asserts four things about the Python tool objects:
  69 names equal to the registry's, four properties and `required` of
  `edit_ik_constraint`, `staging_root` and `required` of `import.psd_layers`, no
  properties on `project.diagnostics`.
- The suite has 38 tests.

## Measured

On this Mac, in the clone, on copies of `player_idle` and of the converted Spine examples
(from `EsotericSoftware/spine-runtimes`, `examples/`).

| What | Result |
| --- | --- |
| Current MCP specification | Revision `2026-07-28`. It has no `initialize`: every request carries `params._meta["io.modelcontextprotocol/protocolVersion"]` and `…/clientCapabilities`, results carry `resultType`, `server/discover` is mandatory, an unknown version is error `-32022` with `data.supported`. The revisions that open with `initialize` are `2024-11-05`, `2025-03-26`, `2025-06-18`, `2025-11-25`; a client that knows both kinds asks `server/discover` first and falls back to `initialize` |
| MCP Python SDK | The owner's venv has `mcp 1.27.1`, which speaks up to `2025-11-25`. PyPI's newest is `mcp 2.4.1`: needs Python 3.11, installs 29 packages, 54 MB, and has a different API. Today's `server.py` does not import with it (`'Server' object has no attribute 'list_resources'`) |
| The tool list of today, as `tools/list` sends it | 69 tools, 40,069 bytes: schemas 26,190, descriptions 9,719. 43 names hold a dot. MCP allows dots; the Claude API takes tool names of `^[a-zA-Z0-9_-]{1,128}$` only, so a client has to rename them |
| The tool list of the prototype | 4 tools, 4,925 bytes (about 90 more with a default project): 12 %. Instructions: 830 characters. On demand: the manual (`marrow help`) is 9,472 bytes; `marrow help <operation>` is 364 bytes in the median and 3,475 at most (`timeline.scale_key_times`) |
| One call through the prototype server, median of 10 | `marrow_help` 16 ms, `marrow_read scene.describe` 20 ms, `marrow_edit` with `dry_run` 30 ms, `marrow_render` 167 ms. The same commands started by hand: 17, 21, 31, 174 ms. The server adds nothing that can be measured |
| Many calls at once (`stress_mcp.py`) | 300 `marrow_read` written before the first answer is read: 300 answers in 0.83 s, also with 256 open files allowed. 300 with every third cancelled at once: 200 answers, none for a cancelled id |
| Thread sanitizer (`marrow` built with `-fsanitize=thread`) | No report in the 13 tests of `test_marrow_mcp.py` and in the stress runs |
| A real client, SDK 2.4.1, `Client(..., mode="auto")` | Negotiates `2026-07-28`; all checks of `check_with_sdk.py` pass. It refused the first prototype: `tools/list` and `server/discover` must carry `ttlMs` and `cacheScope` in that revision |
| A real client, SDK 2.4.1 `mode="legacy"` and SDK 1.27.1 | Negotiate `2025-11-25`; all checks pass. SDK 1 never sends `notifications/cancelled`: a call that its caller gives up runs to its end |
| Arguments of 1.1 MB | As `--args '<json>'` the program does not start: "Argument list too long". Through `--args -` they arrive. (Not measured: Linux allows 128 kB for one argument, Windows 32 kB for a command line) |
| Request ids | The runtime's JSON writer prints 15 digits: id `9007199254740993` came back as `9.00719925474099e+15`. The server now repeats the id as the client wrote it |
| PNGs of `render`, real art, 4 poses of `walk` | spineboy and raptor, bytes per picture: 256 px 28 and 38 kB; 512 px 99 and 135 kB; 1024 px 351 and 476 kB; 2048 px 1.2 and 1.6 MB. A sheet of 8 poses at 256 px: 213 kB. The fixture: 3 to 5.5 kB at 512 px |
| With the stand-in editor (`marrow_live_host`) holding unsaved work (`check_live_mcp.py`) | A `marrow_edit` answers `saved: null`, `editor: {unsaved: true}`; the editor shows `Agent: set_transform` as its last step; the file is not written |
| Input ends while a call runs | The server stops the command and exits 0 without an answer. `printf '…' \| marrow mcp` therefore shows no answer of a tool call; keep the input open until the answer is there |
| Schemas after the conversion (`verify_schemas.py`) | 69 of 69 rows equal the Python definitions apart from `dry_run`, read from the new source file and, for the 64 that `marrow help` prints, from the program |
| The suite with the prototype | 37 of 37 pass (119 s). `tools/tests/test_marrow_cli.py` passes with no existing assertion changed |
| M1 alone, in a fresh clone: the patch's parts for M1, the exporter and its test removed | Configures to 37 tests; `marrow` and `marrow_agent_dispatch_smoke` build without warnings; `marrow.cli`, `marrow.agent_dispatch_smoke`, `marrow.mcp_transport`, `marrow.registry_claims` pass. The other 33 tests were not run in that state |
| The new tests against the binary of `b129301` | `test_marrow_mcp.py`: all 13 fail, in 0.5 s. Of the three new tests in `test_marrow_cli.py` two fail and `test_schemas_that_earlier_work_relies_on` passes |
| What `test_client.py` covers | It sends 195 commands of 59 operations. Each of its story sections (MAR-169 to 173, 175, 176, 178, 179, 186, 189) has a section in `src/samples/agent_dispatch_smoke.cpp`, and each of the 59 operations is called there. Compared by section and operation, not assertion by assertion |

## Decisions

| Decision | Why |
| --- | --- |
| The server is `marrow mcp [<project.marrow>]`, in C++, in `src/cli/mcp.cpp`. No Python | The user configures one path and installs nothing. The Python route needs Python 3.11, a venv and 54 MB, and the SDK broke its API once already. A test in CTest can then start the real server; a Python server on the SDK could not be started there without the venv. 940 lines of C++ come, 4,729 lines of Python go; the whole change adds 2,762 lines and removes 4,975 |
| Every tool call starts one `marrow` process, the program itself (`own_path`), and returns what it printed | One implementation: the locks, the route into an open editor, saving, backups and every message are those of `marrow`, with no second caller of the dispatcher. A crash ends one call. The cost is 16 to 30 ms a call, the same as by hand |
| The arguments go to the command through its stdin: `--args -` | Measured: 1.1 MB of arguments do not fit a command line. A batch of 2000 commands is that large |
| One thread per call; `notifications/cancelled` stops the command (`SIGTERM`, `TerminateProcess`) and sends no answer; the end of input stops all commands and exits 0 | A call may wait 30 s for the project or a busy editor, so the server must keep reading: other calls, and the cancel itself. A stopped `marrow` is safe: a save is one rename, and the editor drops the request of a command that died (phase 2). After the end of input nobody reads an answer, and an edit must not land after its client left |
| No limit on calls at once | 300 at once work, also with 256 files. If a process or a pipe cannot be had, that call answers `internal_error` and the others go on |
| Both kinds of protocol. `initialize` answers with the newest of `2024-11-05`, `2025-06-18`, `2025-11-25` that is not newer than what the client asked, else with `2025-11-25`. A request with `_meta` version must say `2026-07-28` | Today's clients ask for `2025-11-25` or older; SDK 2 asks for `2026-07-28`. Giving an older client the version it asked for, or an older one, is what it can surely read. The server keeps no state between requests, so one code path serves both |
| `2025-03-26` is not offered; a client asking for it gets `2024-11-05` | That revision alone obliges a server to accept several requests in one line (batches), which would need a second way to answer |
| Kept current by `tools/mcp/check_with_sdk.py`, run by hand with the newest SDK and with `mcp<2` | The SDK's client is what applications are built on. When the specification gets a newer revision, a failure of this check with the newest SDK is the signal to extend `kModernVersion`; until then a client that speaks only the newer one gets `-32022` with the list of what the server speaks |
| Four tools: `marrow_help`, `marrow_read`, `marrow_edit`, `marrow_render` | 12 % of the bytes in every session. The names are valid everywhere; operation names with dots travel as values, so MCP and the shell share one vocabulary and one manual. `marrow help` already explains everything. Reading and editing are separate tools, so a client can allow the one and ask for the other |
| Which tool an operation belongs to comes from the registry: `mutating` false is `marrow_read`, true is `marrow_edit`; `undo` is an edit, `editor.describe` a read, `run` another name of `batch`. The wrong tool is refused with the name of the right one | The annotation of a tool is then true for every call of it. `marrow_read`: `readOnlyHint`. `marrow_edit`: `destructiveHint`. `marrow_render`: not read-only, because it writes PNG files, not destructive, `idempotentHint`. All: `openWorldHint` false |
| The project is the argument `project` of every call, and `marrow mcp <project.marrow>` sets the one used when it is left out. Without that setting `project` is required | One agent, one project is the common case and should not repeat the path; several projects in one session need no second server |
| `marrow_render` returns the command's JSON and then the pictures as `image/png` blocks: the sheet alone with `sheet`, else the poses in order while their PNG bytes stay within 700,000 together. A last text block says how many were left out. `attach: false` returns no pictures | The agent sees what it drew. 700 kB is 933 kB in base64, below the 1 MiB that Claude Desktop is reported to take for one result; four poses of real art at 512 px fit. `attach` is the way out for a client that takes no pictures: the files are named either way |
| A result is one text block: the line the command printed, unchanged. `isError` is true when the exit code is not 0. No `structuredContent` | The JSON line is the contract of `marrow` and documented in `cli.md`; a model reads it as text. There is no schema that fits every operation, and a client that passes both forms on would pay twice |
| Protocol errors only for protocol faults: `-32700` not JSON, `-32600` not a request, `-32601` unknown method, `-32602` unknown tool or missing client capabilities, `-32022` unknown version. Wrong arguments of a tool are a result with `isError` and `error.code` `usage` | The specification wants argument errors as results, so that the model can read them and try again |
| `dry_run` is a boolean of `marrow_edit`, beside `op` and `args`. No operation schema lists `dry_run` any more | It is `--dry-run`, an option of the command for every edit. One checker (`argument_check.cpp`) then validates the tools and the operations by the same rule: an argument is known when its schema lists it |
| The schema table is hand-kept C++: `src/editor/agent_operation_schemas.cpp`, one row per operation, schemas as readable JSON in raw strings. A schema that several operations share is written once in `kSharedSchemas` and named `{"$ref":"name"}` | The direction phase 1 decided. The six shared schemas were functions and constants in Python; without them the key selector list (1,863 bytes) would stand in the file twice and the easing three times. `$ref` is the JSON Schema word for it, so a reader knows it; `marrow help` prints every schema written out |
| The keyword guard of the exporter moves into `tools/tests/test_marrow_cli.py` | It reads the schemas through `marrow help`, the way an agent does, and needs no source parser |
| The resource `marrow://scene` and the prompt `create-idle-loop` go | The resource is `marrow_read` with `scene.describe`. The prompt tells the agent to save, which is wrong now. Two capabilities less to keep right in two protocol kinds |
| The socket stays. `tools/mcp/marrow_client.py` and its tests go; `agent-control.md` describes the lines of the socket instead | It is the owner's published interface and the only way to `redo`, to the four `agent.*` operations and to an import that a person approves. Removing it would save 716 lines and 502 of tests and take those away. Nothing in the repository would use the Python client any more |
| `test_client.py`, `test_transport.py`, `test_stdio.py` go. The three schema assertions of `test_client.py` move to `test_marrow_cli.py` | What `test_client.py` sends, `agent_dispatch_smoke` sends in the same sections, in CTest. The other two test the deleted client and the deleted server |
| Server name `marrow`, version `0.2.0` | The Python server was `marrow-control` 0.1.0. The project has no version number of its own |

## The contract of `marrow mcp`

`marrow mcp [<project.marrow>]`. More arguments or an option: a line on stderr, exit 2.
The path is made absolute. Messages are lines of JSON on stdin and stdout; stderr is
left to the commands. An empty line is skipped.

| Request | Answer |
| --- | --- |
| `initialize` | `protocolVersion` by the rule above, `capabilities: {"tools":{}}`, `serverInfo: {"name":"marrow","version":"0.2.0"}`, `instructions` |
| `server/discover` | `supportedVersions: ["2026-07-28","2025-11-25","2025-06-18","2024-11-05"]`, `capabilities`, `instructions`, `ttlMs: 0`, `cacheScope: "private"` |
| `ping` | `{}` |
| `tools/list` | `tools`; for a request with `_meta` version also `ttlMs: 0`, `cacheScope: "private"` |
| `tools/call` | `content`, `isError` |
| `notifications/cancelled` with `requestId` | Stops that call. No answer to it |
| Any other notification, any answer | Ignored |
| Any other request | `-32601` |

A request whose `params._meta` holds `io.modelcontextprotocol/protocolVersion` is of the new
kind: the version must be `2026-07-28` (else `-32022` with `data.supported` and
`data.requested`), `…/clientCapabilities` must be there (else `-32602`), and its result
also carries `resultType: "complete"` and
`_meta: {"io.modelcontextprotocol/serverInfo": {name, version}}`. The server does not
check that `initialize` came first. An id is repeated as written; an id that is neither
text nor a number is `-32600` with id `null`.

The tools (the texts are in `kTools` and `kInstructions` of the prototype; keep them):

| Tool | Arguments | Runs |
| --- | --- | --- |
| `marrow_help` | `operation?` | `marrow help [<operation>]` |
| `marrow_read` | `project`, `op`, `args?`, `lock_wait?` | `marrow <op> <project> --args - [--lock-wait n]` |
| `marrow_edit` | `project`, `op`, `args?`, `dry_run?`, `lock_wait?` | the same, with `--dry-run` |
| `marrow_render` | `project`, what `marrow help render` lists, `attach?`, `lock_wait?` | `marrow render <project> --args - [--lock-wait n]` |

- `project` is required in the schema only when the server has no default. The default is
  named in the description of `project` and at the end of `instructions`.
- The arguments of a tool are checked with `value_problem` against the tool's own schema;
  `args` only has to be an object, and the command checks it as always.
- Refused by the server, as a result with `isError` and a `usage` JSON built with
  `AgentCommandDispatcher::result_to_json`: `dry_run` on a tool other than `marrow_edit`;
  `dry_run` inside `args`; `op` `render` or `help`; an operation on the wrong tool; no
  project. An operation that `command_help` does not know is passed on, and the command
  answers `unknown_operation`.
- The command printed nothing (it crashed or did not start): `internal_error` with the
  exit code or the reason, and "Read the project again before you repeat an edit."

## M1 — The schema table becomes the source

Can be merged alone. The Python server keeps working: it has its own lists, which from
now on nothing checks until M3 deletes them.

1. In the Worker's clone run
   `python3 -B <tools>/convert_schemas.py <clone> --write`. It writes
   `src/editor/agent_operation_schemas.cpp` (1,023 lines: `kSharedSchemas`,
   `kOperationDocs`, `write_out_references`, `find_agent_operation_doc`,
   `agent_operation_args_schema`, `operation_docs`, `operation_doc_count`) and deletes
   `agent_operation_schemas.inc`. The file is the source from then on; its head comment
   holds the rules for whoever edits it. Do not run the converter again after that.
2. `include/marrow/editor/agent_dispatch.hpp`: declare
   `runtime::json::Value agent_operation_args_schema(const AgentOperationDoc& doc)`: the
   schema with every reference written out, null when the row is not JSON or names a
   shared schema that does not exist. `AgentOperationDoc::args_schema_json` stays the
   text as written; its comment no longer says "as the MCP server states them".
3. `src/editor/agent_dispatch.cpp`, `validate_agent_operation_registry`: also fail, with
   the operation's name, when `agent_operation_args_schema` is not an object. A typing
   error in the table is then caught by `marrow.agent_dispatch_smoke`.
4. `src/cli/commands.cpp`: `help_value` takes the parsed schema; `command_help` passes
   `agent_operation_args_schema(*doc)` for an operation and parses the text for the four
   commands of `kCliCommands`. In `kIntroduction` add the line
   `  --args - reads the JSON object from standard input.` after the `--args` line, and
   end the Saving paragraph after "writes nothing." (the sentence about a schema that
   lists `dry_run` goes).
5. `src/cli/argument_check.cpp`, `unknown_name`: a name that the schema lists is known;
   only for a name it does not list keep the `dry_run` message, then the general one. The
   list of accepted names no longer has to leave `dry_run` out.
6. `src/cli/command_line.cpp`, `parse_command_line`: `--args -` reads all of stdin as the
   JSON object. The message for a missing or wrong value becomes "--args needs a JSON
   object, or - to read one from stdin" plus what follows today.
7. Delete `tools/mcp/export_operation_schemas.py` and, in `CMakeLists.txt`, the test
   `marrow.operation_schemas`. (The patch removes `marrow.mcp_transport` in the same
   place; that one stays until M3.)
8. Check: build, then
   `python3 -B <tools>/verify_schemas.py <tree at b129301> build/marrow <clone>` prints
   69 operations, 69 rows, 6 shared schemas and exits 0.

**Tests**, in `tools/tests/test_marrow_cli.py` (in the prototype):

- `SCHEMA_KEYWORDS` and `unchecked_part(schema)`: the exporter's `KEYWORDS` and
  `check_schema`, returning the offending part instead of raising.
- `test_schemas_say_only_what_marrow_checks`: for every operation of `operations.list`
  that `marrow` runs, `unchecked_part` of `marrow help <op>` is `None`, no `dry_run`
  among the properties, no `$ref` in the text; and two schemas with a keyword outside the
  set are caught. Fails today at `dry_run` (37 operations).
- `test_schemas_that_earlier_work_relies_on`: the assertions from `test_client.py` on
  `edit_ik_constraint`, `import.psd_layers` and `project.diagnostics`, and that a shared
  schema is written out (`interpolation` of three operations starts with `linear`;
  `set_transform` keeps its own description beside it). Passes today; it moves coverage.
- `test_arguments_from_standard_input`: `--args -` gives the same result as `key=value`;
  empty input, `[]` and `{` are `usage`, exit 2, and the message names stdin. Fails today.

**Existing assertions:** none changes. `("dry_run=true",)` and
`("--args", '{"dry_run":true}')` in `test_wrong_command_line` still get the `--dry-run`
message, now because no schema lists the name.

**Documents:** `docs/root1/cli.md`, Arguments: add
"`--args -` reads that object from stdin, for arguments too large for a command line."
and end the `--dry-run` bullet with "It is an option, never an argument: no schema lists
`dry_run`." After M1 the suite has 37 tests.

## M2 — `marrow mcp`

Needs M1. Can be merged before M3: the Python server still works beside it.

- New `src/cli/mcp.hpp`: `int run_mcp_server(const std::vector<std::string>& arguments)`.
- New `src/cli/mcp.cpp`, from the prototype:
  - `Command`: `start(arguments)` (pipes for stdin and stdout, close-on-exec, started with
    `posix_spawn` or `CreateProcessW` under the mutex of `starting()`, so that no command
    inherits the pipes of another), `exchange(input)` (write, close, read to the end),
    `wait()` (the exit code, -1 when it did not end by itself), `stop()`.
  - `Server`: `serve` (reads lines; at the end of input gives up every call and waits for
    the threads), `handle`, `answer`, `refuse`, `id_text`, `instructions`, `tool_list`,
    `plan_of` (tool arguments to a command line, or a refusal), `call_tool`, `run` (the
    thread of one call), `tool_result`, `attach_images`, `cancel`, `give_up`.
  - Keep these orders, which the sanitizer run rests on: a call is entered in `calls_`
    before its thread starts; `run` starts the command with `calls_mutex_` held and only
    if the call is not cancelled; after `exchange` it reads `cancelled` and takes the call
    out of `calls_` **before** `wait`, so `stop` never reaches a process that was reaped;
    the thread lowers `running_` and notifies with the mutex held.
  - `SIGPIPE` is ignored, so a command that ends without reading its input costs one
    failed write.
- `src/cli/argument_check.hpp/.cpp`: `value_problem(value, schema, name)`, the checker
  for one value and one schema.
- `src/cli/main.cpp`, `run`: `mcp` after `help`, before `command_help`.
- `src/cli/commands.cpp`, `kIntroduction`: the line `  marrow mcp [<project.marrow>]`
  under the others, and at the end the paragraph that starts "For an MCP client:" (in the
  prototype). `marrow_help` returns this text, so the paragraph tells an agent how the
  options of the command are named in the tools even when its client shows no
  `instructions`.
- `CMakeLists.txt`: `src/cli/mcp.cpp` in the sources of `marrow`; the test `marrow.mcp`
  (`tools/tests/test_marrow_mcp.py $<TARGET_FILE:marrow>`, with
  `-W error::ResourceWarning`, timeout 60).
- New `tools/mcp/check_with_sdk.py`, run by hand.

**Tests**, `tools/tests/test_marrow_mcp.py` (13 tests, 2 to 3 s, standard library, no
editor; all fail today because `marrow mcp` is an unknown operation):

- `ProtocolTests`: the version that `initialize` answers for six requested versions and
  for none; an id of 16 digits comes back unchanged; `ping`; instructions shorter than
  4,096 characters (what Claude Code shows) that name the four tools; the new kind:
  `server/discover`, `resultType`, `ttlMs`, `cacheScope`, server info, `-32022`, `-32602`;
  unknown method, unknown tool, a line that is not JSON, `[]`, an empty line, unknown and
  stray messages, a wrong id, then exit 0 with nothing on stderr; the command line.
- `ToolTests`: the list (names fit `[a-zA-Z0-9_-]{1,64}`, no `oneOf` at the top, the
  annotations, `project` required or not, `marrow_render` holds what `marrow help render`
  lists, under 6,000 bytes); help; read, edit with `dry_run`, edit, `undo`, `batch` and
  `run`; eleven refusals with their messages, and what the command refuses itself comes
  back as it printed it; 1.1 MB of arguments, also to a command that does not read them;
  pictures: two poses, `attach: false`, the sheet, and with a texture of noise four poses
  of 512 px of which those that fit follow with the note. Where no GPU can be had the
  render test skips itself as `test_marrow_cli.py` does.
- `WaitingTests` (POSIX: they hold the project's lock with `flock`): a read and a `ping`
  are answered while an edit waits, then the edit; a cancelled call, with a text id and a
  number id, ends its command, is never answered and changes nothing; the end of input
  ends the command and the server exits 0.

`tools/mcp/check_with_sdk.py <marrow>` does the same through the SDK's client: SDK 2 in
`auto` and `legacy` mode, SDK 1 with its handshake. It prints one line per check and
`all ok`.

**Documents:** `docs/root1/cli.md`, a section "As an MCP server" before "Imports": what
`marrow mcp` is, the configuration (below), the four tools and how the options are named
there, that calls run side by side and a cancelled call is stopped, and a link to
`agent-control.md`. `docs/agent-notes/validation.md`: the two commands. After M2 the suite
has 38 tests.

## M3 — The Python server goes

Needs M2.

- Delete in `tools/mcp/`: `server.py`, `marrow_client.py`, `tools/`, `resources/`,
  `prompts/`, `test_client.py`, `test_transport.py`, `test_stdio.py`, `pyproject.toml`.
  Keep `.gitignore` (the owner's `venv/` there stays unlisted), `requirements.txt` (`mcp`,
  for the check) and `check_with_sdk.py`.
- `CMakeLists.txt`: delete the test `marrow.mcp_transport`.
- After M3 the suite has 37 tests. `tools/docs/check_registry_claims.py` needs no change:
  the registry and the pinned texts are untouched (`marrow.registry_claims` passes).

**Documents:**

- `tools/mcp/README.md`, rewritten, short: the server is `marrow mcp`; the configuration;
  how to try it by hand (keep the input open: the end of input stops running calls); the
  check with the SDK (`python3 -m venv`, `pip install mcp`, then `pip install 'mcp<2'`);
  where the tests are.
- `docs/root1/agent-control.md`:
  - Overview and "Implemented Scope": agents reach Marrow through `marrow` and through
    `marrow mcp`, which is the same; the socket is a third way, for a program that wants
    the editor itself.
  - "MCP Tools" becomes "Operations": the list stays, its intro says that `op` takes
    these names and `marrow help <operation>` the arguments.
  - "Configuration": the two forms below.
  - A new section "What changed for users of the Python server" with the table below.
  - A new section "The socket": the lines it speaks, taken from `marrow_client.py`:
    after connecting, the token and a line feed if the editor has one, answered with
    `{"jsonrpc":"2.0","id":"auth","result":{"ok":true}}`; then one request a line,
    `{"jsonrpc":"2.0","id":"<unique text>","op":"…","args":{…}}`, answered with
    `{"jsonrpc":"2.0","id":…,"result":{…}}`; one request at a time; never send a command
    again without reading the project first. `dry_run` is an argument there, for the
    operations whose `dry_run_supported` is true in `operations.list`.
  - "Developer Guide": to add an operation, add its row to `kOperationSpecs`
    (`agent_dispatch.cpp`), its row to `kOperationDocs` (`agent_operation_schemas.cpp`)
    and its entry to `kExpectedOperations` (`agent_dispatch_smoke.cpp`). Nothing else:
    `marrow help`, the argument check and both MCP tools read these.
  - "Validation": `ctest -R 'marrow\.(mcp|cli|agent_dispatch_smoke)'` and the SDK check.
  - "Protocol Examples" becomes "Examples" and starts with: the examples show a request
    as the socket takes it; with `marrow` and `marrow_edit`, `op` and `args` are the
    same, and `dry_run` is the option `--dry-run` or the argument `dry_run` of the tool,
    never a member of `args`.
  - "Security & Safety": the bullet "The `marrow` Command Writes Directly" also names the
    MCP tools, which are that command.
- `docs/root1/cli.md`: the first paragraph links "agent control" as before; nothing else
  beyond M1 and M2.
- `docs/agent-notes/validation.md`, "Agent and MCP": replace the five entries about
  `server.py`, `py_compile`, `test_client.py`, `test_transport.py` and `test_stdio.py` by
  `python3 tools/tests/test_marrow_mcp.py build/marrow` (CTest `marrow.mcp`) and the SDK
  check. Keep the registry entry. Do not write "64 ops" or "64-operation" into this file
  or `AGENTS.md`: the registry gate counts them.
- `docs/agent-notes/known-limitations.md`: L-A9 is closed (the command checks every
  argument against the schema; the pinned ones are in `test_marrow_cli.py`). L-G2 is
  closed and replaced by: the socket has no end-to-end test with the real editor window;
  `marrow.agent_socket_transport` and `marrow.editor_text_fields` cover it without one.
  Add: the Windows branch of `src/cli/mcp.cpp` was never compiled; no MCP application
  was run, only the SDK's clients; how Claude Code counts a picture against
  `MAX_MCP_OUTPUT_TOKENS` is not measured.
- `AGENTS.md`: the `tools/mcp` row becomes "The hand-run check of `marrow mcp` with the
  MCP SDK"; the `src/cli` row gains "and serves it to MCP clients (`marrow mcp`)"; the
  first paragraph's "an MCP server that lets agents drive the editor" becomes "an MCP
  server (`marrow mcp`) through which agents read, edit and draw a project".

Configuration, for the documents:

```json
{
  "mcpServers": {
    "marrow": {
      "command": "/path/to/Maroow/build/marrow",
      "args": ["mcp", "/path/to/hero/player_idle.marrow"]
    }
  }
}
```

```sh
claude mcp add --transport stdio marrow -- /path/to/Maroow/build/marrow mcp /path/to/hero/player_idle.marrow
```

Leave the project path out to name `project` in every call. In Claude Code the tools are
`mcp__marrow__marrow_help`, `…_read`, `…_edit`, `…_render`; allowing the first two always
and being asked for `marrow_edit` is a sensible start.

What changed for users of the Python server:

| Before | Now |
| --- | --- |
| `python3 tools/mcp/server.py`, a venv with the `mcp` package | `build/marrow mcp [<project.marrow>]`, nothing to install |
| The editor must run with `--agent-port`; `MARROW_AGENT_PORT`, `MARROW_AGENT_TOKEN` | No editor needed, no port, no token. If the editor has the project open, edits appear there at once as undo steps |
| Works on whatever the editor has open | Works on the project named by `project` or at the start of the server |
| 69 tools named like the operations | 4 tools; the operation is the value of `op`, its arguments are `args`. `marrow_help` lists them |
| An edit stays in the editor until somebody saves | An edit saves the project by itself and keeps a backup in `.marrow-backups/`, unless the editor holds unsaved work of the person: then `editor.unsaved` is true and the person saves |
| `save`, `export_runtime` wait for approval in the Agent panel | They write at once, inside the project's directory |
| `"dry_run": true` among the arguments | `dry_run` of `marrow_edit`, for every edit |
| `undo` and `redo` of the editor's history | `undo` takes back the last `marrow` edit; no `redo`: send the edit again |
| `agent.pause`, `agent.resume`, `agent.terminate`, `agent.permissions.describe` | Not there: the switch is the person's, and `editor.describe` tells its state |
| `import.psd_layers` queued for approval | Answers `review_required`; approving needs the socket or the editor |
| One call at a time | Calls run side by side; edits of one project still take turns |
| Resource `marrow://scene`, prompt `create-idle-loop` | Gone: `marrow_read` with `scene.describe` |
| Results as indented JSON, errors look like results | The command's one line of JSON; `isError` is set when it failed |

## Portability

Only macOS is built and run here. The POSIX branch uses `posix_spawn`, `environ`, `pipe`,
`fcntl`, `kill`, `waitpid`, and `/proc/self/exe` on Linux, `_NSGetExecutablePath` on
macOS.

The Windows branch (`CreatePipe`, `CreateProcessW` with `CREATE_NO_WINDOW`, `quoted` for
the command line, `TerminateProcess`, stdin and stdout in binary mode) is in the
prototype and was never compiled. Keep it, and say so in `known-limitations.md`. When a
Windows build exists: compile it, run `test_marrow_mcp.py` (its `WaitingTests` skip), and
check a project path with characters outside ASCII, which depends on how `main` of
`marrow` reads its arguments there.

## How to accept

```sh
cmake -S . -B build && cmake --build build -j 8          # no warnings
ctest --test-dir build --output-on-failure               # 37 tests pass
python3 tools/tests/test_marrow_mcp.py build/marrow      # 13 tests, about 3 s
python3 -m venv /tmp/mcp-new && /tmp/mcp-new/bin/pip install mcp
/tmp/mcp-new/bin/python tools/mcp/check_with_sdk.py build/marrow
#   two runs, protocol 2026-07-28 and 2025-11-25, 15 lines "ok" each, "all ok"
python3 -m venv /tmp/mcp-old && /tmp/mcp-old/bin/pip install 'mcp<2'
/tmp/mcp-old/bin/python tools/mcp/check_with_sdk.py build/marrow
#   protocol 2025-11-25, 14 lines "ok", one "skip", "all ok"
```

- `git grep -n "tools/mcp/server.py\|marrow_client\|test_client.py\|export_operation_schemas"`
  finds nothing outside `docs/superpowers/` and `docs/agent-notes/history/`, which record
  the past.
- `marrow help set_transform` lists no `dry_run`; `marrow help` names `marrow mcp` and
  `--args -`.
- Once, with the thread sanitizer:
  `cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_FLAGS=-fsanitize=thread -DCMAKE_C_FLAGS=-fsanitize=thread -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread`,
  build the target `marrow`, then
  `TSAN_OPTIONS=log_path=/tmp/tsan python3 tools/tests/test_marrow_mcp.py build-tsan/marrow`
  passes and writes no `/tmp/tsan.*` file.
- By the owner, in a real application: add the server to Claude Code or Claude Desktop,
  ask for the bones of a project, one edit with a dry run first, and a render. The
  pictures must be visible to the model. If the application refuses a result with
  pictures as too large, `kAttachedImageBytes` in `mcp.cpp` is the number to lower.

## Other jobs

The psd and spine jobs do not own a file of this plan. If one of them changes the
arguments of an operation, it does so today in `tools/mcp/tools/editing.py` and
regenerates the `.inc`. After M1 the place is the operation's row in
`src/editor/agent_operation_schemas.cpp`. Merge such a change before M1 and run the
converter after it, or make it by hand in the new file.

## Found, not in this plan

- **An import that needs approval cannot be approved through `marrow`.**
  `import.psd_layers` without a dry run answers `review_required` (`cli.md`, Imports). An
  MCP user has no way to it any more except the socket. Carrying the review through the
  folder that `marrow` and the editor already share would close it.
- **The runtime's JSON writer prints 15 digits** (`src/runtime/json.cpp`, the spine job's
  file). The server works around it for request ids. Numbers in `args` pass through the
  same writer; what `marrow` printed comes back to it unchanged, a number an agent
  computed itself is rounded to 15 digits.
- **A dry run has no `saved` member**, while `marrow help` and `cli.md` say that
  `"saved":null` means nothing was written. Both mean the same to a reader; the text or
  the result could be made to agree.
- **`render` without `out` makes a new temporary directory every time** and never removes
  one. A long session of an agent leaves many.
- **SDK 1 clients never cancel.** A call that such a client gave up runs to its end, an
  edit included. Nothing the server can do; the README says it.
- **A server that is killed outright** (not by the end of its input) leaves its running
  commands, which finish by themselves.
- **The schema of `run`** (`kCliCommands`) has a `oneOf` at its top that the keyword guard
  would refuse; `run` reads its input by rules of its own (`read_run_input`), so the guard
  covers the 64 registry operations that `marrow` runs.
- **Five operations have a schema row that nothing prints:** `redo` and the four
  `agent.*`. `marrow` refuses them, the socket does not look at schemas. The rows stay
  because `validate_agent_operation_registry` wants one per operation.

## Decided without an answer of the owner

1. The socket stays, and its Python client goes with the Python server. Somebody who scripts
   the editor through `MarrowClient` today has to keep a copy of `marrow_client.py` (137
   lines, standard library).
2. Through MCP there is no `redo`, no `agent.*`, no approval of a PSD re-import, no resource
   and no prompt any more, as with `marrow`.

## Progress

- M1 and M2: done in a copy and reviewed, 2026-12-26. The schemas that `marrow help` prints were
  compared before and after M1: the same 67 operations, only `dry_run` left 37 of them.
- Faults of the prototype that the server does not have:
  - It hung when a command printed more than a pipe holds before it read its input. The server
    writes and reads a command at the same time, and reading a request no longer waits behind an
    answer that is still being written.
  - A second call with an id that still runs is refused. Otherwise the first could not be stopped.
  - A name that is not UTF-8 ended the session of an SDK 1 client. Such bytes become U+FFFD. On
    the shell `marrow` still prints them as they are.
  - Commands are stopped with `SIGKILL` and `SIGCHLD` has its default: a client that ignores
    signals hands that on to all it starts.
  - A thread that cannot start, or an exception in a call, ends that call only.
- Checked with the thread sanitizer (no report), with the SDK in both protocol kinds (2.4.1: 15
  and 15 checks, 1.30.0: 14, one skipped), and in Claude Code 2.1.358 with Haiku 5.5: help, list,
  a dry run, a rename to a Korean name, four pictures of 640 pixels (about 600 kB) and an undo,
  each right at the first try. The server code compiles for Windows and Linux and ran on neither.
- M3: done in a copy and reviewed, 37 of 37 tests. Not in the project: the deletion of the Python
  server waits for the owner.
