# The `marrow` command

`marrow` reads, edits and draws a Marrow project without opening a window. Each
call opens the project, does one thing, prints one line of JSON and exits. The
operations and their names are those of [agent control](agent-control.md).

A person may have the project open in the Marrow editor at the same time. The commands are
the same, and neither of you overwrites the other. Look at two things:

- `editor.unsaved` in the result of an edit. If it is `true`, the edit is in the editor but
  not yet in the file, and the person saves it.
- The project itself, before you say that you are done. The person can change your edits or
  take them back at any time, and nothing tells you.

More under [With the editor open](#with-the-editor-open).

```sh
cmake -S . -B build && cmake --build build --target marrow
./build/marrow help                  # grammar, rules and every operation
./build/marrow help set_transform    # one operation, its arguments as a JSON Schema
```

The default build is not optimized. `-DCMAKE_BUILD_TYPE=Release` makes long
batches about 5 times faster.

## Example

Bend the spine at 0.25 s and compare the pose before and after. The commands run
in `/work`, which holds a copy of the `player_idle` files from `assets/fixtures`
in `hero/`; `…` marks output left out here.

```console
$ marrow timeline.keys hero/player_idle.marrow animation=idle bone=spine
{…,"ok":true,"op":"timeline.keys","scene_delta":{"animation":"idle","duration":1,"lanes":[{"bone":"spine","channel":"rotate","keys":[{"angle":0,"interpolation":[0.33,0,0.67,1],"time":0},{"angle":8,"interpolation":"stepped","time":0.5},…
$ marrow render hero/player_idle.marrow animation=idle 'times=[0.25]' out=before
{…,"ok":true,"op":"render","scene_delta":{"animation":"idle","duration":1,"frame":[15,60,200.447],"images":[{"path":"/work/before/idle_00_t0.250.png","time":0.25}],"size":512}}
$ marrow set_transform hero/player_idle.marrow animation=idle bone=spine channel=rotate time=0.25 angle=20 interpolation=ease_in_out
{…,"ok":true,"op":"batch","saved":{"backup":"/work/hero/.marrow-backups/player_idle.000001.20261225T050427Z.user.marrow","path":"/work/hero/player_idle.marrow"},"scene_delta":{"changes":{"animations":[],"key_count":1,"keys":[{"after":{"angle":20,"interpolation":[0.42,0,0.58,1]},"animation":"idle","before":null,"bone":"spine","channel":"rotate","kind":"transform","time":0.25}],"truncated":false},…
$ marrow render hero/player_idle.marrow animation=idle 'times=[0.25]' 'frame=[15,60,200.447]' out=after
{…,"images":[{"path":"/work/after/idle_00_t0.250.png","time":0.25}],"size":512}}
```

Several edits go into one file and are applied together, or not at all:

```console
$ cat keys.json
[
  {"op":"set_transform","args":{"animation":"idle","bone":"spine","channel":"rotate","time":0.25,"angle":12}},
  {"op":"set_transform","args":{"animation":"idle","bone":"arm_l","channel":"rotate","time":0.75,"angle":70}}
]
$ marrow run hero/player_idle.marrow keys.json --dry-run
{…,"message":"Validated 2 commands; nothing was applied.","mutating":true,"ok":true,…
$ marrow run hero/player_idle.marrow keys.json
{…,"message":"Applied 2 commands.","mutating":true,"ok":true,"op":"batch","saved":{…
$ marrow render hero/player_idle.marrow animation=idle size=256 sheet=true out=all
{…,"sheet":{"columns":2,"path":"/work/all/idle_sheet.png"},"size":256}}
```

## Arguments

- `key=value` splits at the first `=`. The value is read as JSON, and as plain text
  when it is not JSON: `bone=spine`, `time=0.25`, `attachment=null`. Quote brackets
  for the shell: `'slots=["a","b"]'`.
- `--args '{"bone":"12"}'` gives all arguments as one object, for text that is also
  JSON. `--args -` reads that object from stdin, for arguments too large for a command
  line.
- `run` reads its file, or stdin for `-`: an array of up to 2000
  `{"op":…,"args":{…}}`, or `{"commands":[…],"label":"…"}`. The label names the undo step
  in the editor, so say there what the edit is for.
- `--dry-run` applies an edit in memory, reports what would change and writes
  nothing. It is an option, never an argument: no schema lists `dry_run`.

## Results

`ok` says whether it worked, `scene_delta` is the result, `error.code` the reason
when it did not work and `message` the explanation.

| Exit code | Meaning |
| --- | --- |
| 0 | Done |
| 1 | Refused or failed. Neither the project file nor the project in the editor was changed; only `editor_closed` cannot tell |
| 2 | The command line is wrong and nothing was run: `usage` or `unknown_operation`. Arguments that do not fit the schema count as that, in a `run` file too |

The result of an edit says whether it is on disk:

| `saved` | Meaning |
| --- | --- |
| `{"path":…,"backup":…}` | The file holds the edit, and `backup` what it held before |
| `null`, and `scene_delta.project_changed` is `true` | The edit is in the editor and not in the file, because the editor holds unsaved changes. The person saves |
| `null`, and `scene_delta.project_changed` is `false` | The project already was as requested. `unchanged` lists the commands that had nothing to do |

More than 20 commands get no `results`. In a dry run, `project_changed` means that the
project would change. `timeline.retime_keyframes` refuses a move that would reach another
key, and says how far the keys can go.

| `error.code` | What to do |
| --- | --- |
| `project_open_failed` | The message names the file and the place in it, such as the marks of a git conflict. Reading again does not help, and an open editor goes on showing the version it holds. A person has to repair the file, unless that is your task |
| `invalid_request`, `not_found`, `validation_failed` | The edit does not fit the project, and the message says why. It counts the commands of a `run` from 0, as `scene_delta.failed_index` does |
| `project_busy` | Another `marrow` edit still runs. Try again, or wait longer with `--lock-wait` |
| `project_changed_on_disk` | Another program wrote the project during the command. Read it again, then repeat the edit |
| `nothing_to_undo` | See [Taking an edit back](#taking-an-edit-back) |
| `editor_busy` | The person is in the middle of a drag, of typing, of a choice or of a dialog. Try again, or wait longer with `--lock-wait` |
| `project_changed_in_editor` | The person changed the project during each of three attempts. Try again; split a long `run` |
| `agents_blocked` | The person blocked agents in the editor. Reads and dry runs still work. Stop and say so to whoever gave you the task; `agents_blocked` in `editor.describe` tells when it is over |
| `editor_closed` | The editor closed during the command, or could not write its answer. Read the project again, and repeat the command if it had no effect |
| `editor_refused` | The editor could not take the edit, and the message says why. Usually the rig files changed meanwhile: try again |
| `version_mismatch` | The editor and `marrow` are different builds. Build both from the same source |
| `lock_failed`, `backup_failed`, `save_failed` | The project's directory cannot be written, the disk is full, or `.marrow-backups` is a link, behind which `marrow` writes nothing. The message says which |
| `review_required` | For `save`: the editor holds unsaved changes, and the save waits for the person's approval. For an import, see [Imports](#imports) |
| `unsupported` | `redo` and `agent.*` do not exist here: send the edit again, and leave the switch for agents to the person. For an import, see [Imports](#imports) |
| `render_failed`, `atlas_image_missing`, `render_unsupported`, `render_unavailable` | See [Drawing](#drawing) |

## With the editor open

`marrow` notices by itself that an editor has the project open. Every successful result
then also has `"editor":{"unsaved":…}`: whether the editor holds changes that are not in
the file.

- Reads, `--dry-run` and `render` show the project as it is in the editor, unsaved
  changes included. While `unsaved` is `false`, the file holds the same.
- An edit appears in the editor at once, as one undo step named after it, such as
  "Agent: set_transform". The person can take it back with Undo.
- The edit is saved too, unless the person has unsaved changes. Those are theirs to save,
  so the edit then waits in the editor with them. If the person only took your edit back,
  that does not count: your next one is saved.
- With unsaved changes in the editor, `save` asks the person and answers `review_required`;
  asking again changes nothing. They approve what the editor holds at that moment.
  `save_waits` in `editor.describe` is `true` until they decide. If `unsaved` is still
  `true` after that, they refused.
- The person's view moves to the edited animation and time only while **Follow agent
  edits** is on in the Agent panel, nothing is playing, and the person has no unsaved
  changes and has not touched keyboard or mouse buttons for three seconds. Camera and
  selection never change.
- **Block agents** in the Agent panel stops all edits until the person allows them again.
- The editor keeps 100 undo steps and each command takes one. Send related edits as one
  `run`, so that the person's own steps stay.

`editor.describe` tells what the person looks at and has selected, or `{"open":false}`:

```console
$ marrow editor.describe hero/player_idle.marrow
{…,"scene_delta":{"agents_blocked":false,"animation":"idle","last_step":null,"open":true,"playing":false,"save_waits":false,"selection":{"bones":["arm_l"],"keys":[],"slots":[]},"time":0,"unsaved":false}}
```

`last_step` is the newest undo step there, whether it was yours or the person's.

This needs no network, only a sandbox that may write in the project's directory.

If `editor.describe` says `{"open":false}` although an editor shows the project, its Agent
panel says why, in the line "Command line: …". An editor without that line is an older
build: close the project there before you edit it here, or its next save overwrites your
edits.

## Taking an edit back

`marrow undo <project>` takes back the last edit that `marrow` made, a whole `run` at
once, and the one before it when called again: up to 20 in a row.

**The last edit may be another agent's.** `undo` does not know who sent it. When several
work on one project, call it with `--dry-run` first: `scene_delta.changes` lists what
it would take back, as it does after the real call.

It works only while the project is exactly as that edit left it. Once a person or another
program changed it, or the person already took the edit back, the answer is
`nothing_to_undo` and nothing happens, so `undo` never takes back what a person did. Send
the opposite edit instead, or go back to a [backup](#saving-and-backups).

The opposite edit sets the keys to what `before` said in `scene_delta.changes`, and removes
those that had none. The last key of a lane cannot be removed. To empty a lane that your
edit gave a bone, set its key at time 0 to the setup pose, which `bones.describe` gives,
and remove the others. `timeline.keys` then no longer lists the lane, though the file keeps
that one key.

In the editor an `undo` is one more undo step, "Agent: undo", and not a step back in the
person's history. An `undo` is saved or not by the same rule as an edit. The person can take
it back like any other: your edit is then there again, `last_step` in `editor.describe` names
it, and `undo` answers `nothing_to_undo`. Leave it and say so, unless your task says that it
must go: then send the opposite edit.

## Saving and backups

- An edit, `batch` or `run` saves the project once, after its last command.
- Before `marrow` replaces the project, the old version is kept in `.marrow-backups/`
  beside it. The person's own Save keeps none. To go back further than `undo` does, copy
  the file that `saved.backup` names over the project. The newest file there is not the
  old version but the one just written. The newest 20 versions written by `marrow` stay,
  and separately the newest 20 written by anything else. The directory is marrow's own:
  read and copy from it, but change nothing in it. Git ignores it.
- Edits of one project wait for each other, and every command waits for a busy editor:
  up to 30 seconds, or `--lock-wait <seconds>`. An edit also waits while the person
  uses a control of the editor: a pressed button, an open drop-down or colour picker, a field
  with the text cursor in it. After ten seconds without a key or mouse button the editor
  closes it, and the edit goes on.
- When git or another program changes the file, an open editor loads the new version as
  one undo step, or asks the person if there are unsaved changes.
- `save path=<file>.marrow` writes a copy under another name, and `export_runtime`
  writes the runtime files. Both stay inside the project's directory; anything else is
  `forbidden_path`. An export keeps no backup.

## Drawing

`render` writes one PNG per pose: the setup pose, or with `animation` the poses at
`times`, by default at 0, 1/4, 1/2 and 3/4 of the duration.

- All images of a call show the same square part of the world, which `frame` in the
  result gives as centre x, centre y and side, with y pointing up. Pass it to a later
  call to compare the images; what moves out of it is cut off, so use a longer side
  for a large change. `world` in `bones.describe` has each bone's origin and direction
  in the setup pose, in the same coordinates.
- `sheet=true` also writes one image with all poses in reading order, up to 64 `times`
  and 4096 pixels wide: one look instead of many. Choose a small `size` for it.
- `bones=true` draws the bones on top and widens the frame to hold them all, unless
  `frame` is given.
- It works on macOS only so far. `render_unavailable` means that the process gets no
  GPU, as in some sandboxes.
- A Spine rig converted before 2026-12-26 has to be converted again to be drawn and to move as
  in Spine. A PSD bundle imported before 2026-12-25 has to be imported again as a new one;
  until then its art is drawn wrongly.

## As an MCP server

`marrow mcp [<project.marrow>]` serves the command to an MCP client, such as Claude Code,
over stdin and stdout. Nothing else has to be installed, and the editor does not have to
run. In Claude Code:

```sh
claude mcp add --transport stdio marrow -- /path/to/Maroow/build/marrow mcp /work/hero/player_idle.marrow
```

In the configuration file of another client:

```json
{
  "mcpServers": {
    "marrow": {
      "command": "/path/to/Maroow/build/marrow",
      "args": ["mcp", "/work/hero/player_idle.marrow"]
    }
  }
}
```

The tools work on the project named there unless a call names another as `project`. Leave
it out, and every call has to name one.

| Tool | Runs | Arguments |
| --- | --- | --- |
| `marrow_help` | `marrow help` | `operation` |
| `marrow_read` | An operation that changes nothing | `op`, `args`, `project`, `lock_wait` |
| `marrow_edit` | An operation that changes the project; `undo` is one, and `batch` is `marrow run` | The same, and `dry_run` |
| `marrow_render` | `marrow render` | Those of `render`, and `attach`, `project`, `lock_wait` |

- Every call runs one command and returns the JSON it printed, so this page holds for the
  tools too. `args` holds the `key=value` arguments, `dry_run` is `--dry-run`, and
  `lock_wait` is `--lock-wait`.
- `marrow_render` returns the pictures as well, as many as fit into 700 kB together; four
  poses of 512 pixels usually do. With `sheet` only the sheet follows, and with
  `attach` set to `false` no picture.
- A relative path, be it `project`, `out` of `marrow_render` or one in `args`, starts from
  the directory the server was started in. The client chooses that one, so absolute paths are
  safer.
- Calls run side by side: wait for the answer to an edit before you read what it did. A
  call that the client cancels is stopped, and so are all of them when the client closes
  the connection.

## Imports

`marrow` imports nothing yet. With `--dry-run`, `import.*` and `atlas.pack` check their
arguments and report the files they would write.

- Spine: `./build/spine_to_marrow <in.json> <out.mskl>` and `<in.atlas> <out.matl>` do
  the import. Without `--dry-run`, `import.spine_json`, `import.spine_atlas` and
  `atlas.pack` answer `unsupported`.
- A changed PSD: the dry run of `import.psd_layers` lists what would change. Applying it
  needs approval in the editor, so without `--dry-run` it answers `review_required`.
