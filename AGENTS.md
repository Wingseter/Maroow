# Marrow

An open-source 2D skeletal animation toolchain, aiming to be a Spine Pro
alternative: a C++17 runtime with a C ABI, a Dear ImGui / SDL3 / Sokol editor,
and an MCP server (`marrow mcp`) through which agents read, edit and draw a project.

## Working here

Use your own judgment. Edit, refactor, rename, move or delete code, tests and
docs as the work calls for, and choose your own approach and milestone size; you
don't need to ask before changing something. Plans, the PRD and the notes under
`docs/` record what was decided at the time and why. They are context, not
constraints: when you find a better design, build it and update the document.

## Layout

| Path | What is there |
| --- | --- |
| `src/runtime`, `src/c_api` | Skeleton, animation, constraints, `.mskl` / `.mbin` / `.matl` loading, C ABI. Independent of the editor and renderer |
| `src/renderer` | sokol_gfx scene renderer and shaders |
| `src/editor` | `marrow_editor`, the UI-free library (project, session, authoring, diagnostics, agent dispatch), plus the ImGui app in `shell_*` |
| `src/cli` | `marrow`, the command that reads, edits and draws a project without a window, and serves all that to MCP clients (`marrow mcp`) |
| `src/samples`, `src/tests` | CLIs, smoke tests, unit tests |
| `tools/mcp` | The older MCP server, in Python: it drives a running editor over its socket. Also the check of `marrow mcp` with the MCP SDK, run by hand |
| `assets/fixtures` | Sample rigs and projects; `player_idle.marrow` is the main end-to-end one |

Project edits go through `EditorSession` / `EditTransaction`, so the GUI and
agents share the same operations, validation and undo history.

## Build and test

```bash
cmake -S . -B build
cmake --build build -j 8
ctest --test-dir build --output-on-failure      # narrow with -L runtime, -L editor, or -R <name>
./build/marrow_editor_shell --project assets/fixtures/player_idle.marrow
./build/marrow help                             # works while the project is open in the editor
```

## Where to look

| For | Read |
| --- | --- |
| Architecture and why it is this way | `docs/root1/discription.md` |
| Runtime usage, concepts, file formats, fixtures | `docs/root1/quick-start.md`, `concepts.md`, `format-spec.md`, `fixtures.md` |
| Reading, editing and drawing a project from the shell | `docs/root1/cli.md` |
| Roadmap and open milestones | `.agents/tasks/prd-marrow-runtime.json` |
| Every focused validation, benchmark and platform command | `docs/agent-notes/validation.md` |
| Pitfalls, known limitations, past results | `docs/agent-notes/README.md` |

New findings and results go in `docs/agent-notes/`, so this page stays short.
