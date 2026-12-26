# The `marrow` command

`marrow` reads, edits and draws a Marrow project without opening a window. Each
call opens the project, does one thing, prints one line of JSON and exits. The
operations and their names are those of [agent control](agent-control.md).

**Close the project in the Marrow editor before you edit it here.** The editor
does not notice that the `.marrow` file changed, and its next save overwrites
your edits. If it was open, choose **Reload Project** there before you save;
that drops the unsaved changes of the editor.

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
  JSON.
- `run` reads its file, or stdin for `-`: an array of up to 2000
  `{"op":…,"args":{…}}`, or `{"commands":[…],"label":"…"}`.
- `--dry-run` applies an edit in memory, reports what would change and writes
  nothing. It is an option, never an argument, also where a schema lists `dry_run`.

## Results

`ok` says whether it worked, `scene_delta` is the result, `error.code` the reason
when it did not work and `message` the explanation.

| Exit code | Meaning |
| --- | --- |
| 0 | Done |
| 1 | Refused or failed; the project file is unchanged |
| 2 | The command line is wrong and nothing was run: `usage` or `unknown_operation`. Arguments that do not fit the schema count as that, in a `run` file too |

An edit that finds everything as requested also counts as done: `saved` is `null`,
and `unchanged` lists the commands that had nothing to do. More than 20 commands get no
`results`. In a dry run, `project_changed` means that the project would change.
`timeline.retime_keyframes` refuses a move that would reach another key, and says how
far the keys can go.

| `error.code` | What to do |
| --- | --- |
| `project_open_failed` | The message names the file and the place in it |
| `project_busy` | Another `marrow` edit still runs. Try again, or wait longer with `--lock-wait` |
| `project_changed_on_disk` | Another program wrote the project during the command. Read it again, then repeat the edit |
| `lock_failed`, `backup_failed`, `save_failed` | The project's directory cannot be written, or the disk is full |
| `unsupported`, `review_required` | See [Imports](#imports) |
| `render_failed`, `atlas_image_missing`, `render_unsupported`, `render_unavailable` | See [Drawing](#drawing) |

## Saving, backups and the lock

- An edit, `batch` or `run` saves the project once, after its last command.
- Before a save replaces the project, the old version is kept in `.marrow-backups/`
  beside it. There is no `undo` here: to go back, copy the file that `saved.backup`
  names over the project. The newest file there is not the old version but the one just
  written. The newest 20 versions written by `marrow` stay, and separately the newest 20
  written by anything else. Git ignores the directory.
- Edits of one project wait for each other, up to 30 seconds or `--lock-wait <seconds>`.
  Reads and dry runs do not wait. The editor and git do not take the lock.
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
- Art that is upside down or shows a wrong part of the atlas is a fault of the renderer,
  in the editor too: leave the rig as it is. A part that is drawn although the rig hides
  it, such as closed eyelids, goes away with a `set_attachment_keyframe` at `time=0` with
  `attachment=null`. See L-E17 to L-E19 in
  [known limitations](../agent-notes/known-limitations.md).

## Imports

`marrow` imports nothing yet. With `--dry-run`, `import.*` and `atlas.pack` check their
arguments and report the files they would write.

- Spine: `./build/spine_to_marrow <in.json> <out.mskl>` and `<in.atlas> <out.matl>` do
  the import. Without `--dry-run`, `import.spine_json`, `import.spine_atlas` and
  `atlas.pack` answer `unsupported`.
- A changed PSD: the dry run of `import.psd_layers` lists what would change. Applying it
  needs approval in the editor, so without `--dry-run` it answers `review_required`.
