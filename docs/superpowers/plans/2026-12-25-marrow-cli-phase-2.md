# Marrow CLI — Phase 2: the live editor

**Goal:** when the editor has the project open, a `marrow` command works on what the
editor holds and its edit appears there at once, as one undo step. When no editor has
it open, the command works as it does today. The sentence "close the project in the
editor first" leaves the manual: an agent and a person can work on one project at the
same time and neither loses work.

**Not in this phase:** new operations for bones, slots or meshes; PSD and Spine import
faults; turning the MCP server into a wrapper of the command (phase 3). The MCP server
and the TCP socket in `src/editor/agent_socket.cpp` keep working as they are.

**Baseline:** before M1, run `cmake --build build -j 8` and
`ctest --test-dir build --output-on-failure` and write the count under
[Progress](#progress). The working tree holds much uncommitted work of the owner and
of phase 1.

**How the work is done.** A Worker builds and tests in a copy of the tree of its own
under the scratchpad, never in the owner's tree, and commits nothing; the lead merges
each milestone. Two Workers: **A** does M1, M3, M5, M6 and **B** does M2, M4, M4b, M7.
Eight milestones; each ends with the build and `ctest` green in the Worker's copy.

```
A:  M1 ──┬── M3 ──┬── M5 ── M6 ───┐
         │        │               ├── M7 (B)
B:  M2 ──┘        └── M4 ── M4b ──┘
```

M3 needs M1 and M2 merged, and M4 needs M3 merged for its tests against the host; M3,
M4 and M4b each say what can be written before that. M1 and M2 share no file. A's M5
and M6 share no file with B's M4 and M4b; the files of each are listed in its section
and it stays inside them. `CMakeLists.txt` is changed by M2 and M3, and by one line in
M4b.

**Every test file finishes in less than a minute** on this machine. A test that needs
time to pass sets it with a host line or polls for the state it waits for; only the
busy tests of M4 wait out the two seconds an editor is given.

| | What | Lines, about (code + tests) |
| --- | --- | --- |
| M1 | The session takes a project as text | 130 + 170 |
| M2 | Locks and the live folder | 520 + 390 |
| M3 | The editor serves; the host without a window | 500 + 340 host + 300 Python |
| M4 | The command takes the live route | 330 + 560 |
| M4b | `marrow undo` | 170 + 260 |
| M5 | Changes from outside; Save looks first | 260 + 260 |
| M6 | The window: chip, undo labels, panel, minimized loop | 220 |
| M7 | The manual | 170 |

## How it works, in one page

- **Meeting place.** A sandboxed agent cannot reach `127.0.0.1` or a Unix socket, but it
  can write files beside the project. So the editor and the command meet in
  `.marrow-backups/` beside the project file. The editor holds an operating-system lock
  on a file there for as long as it has the project open; a command that finds the lock
  held knows that a live editor is there. Requests and answers are small files, published
  by rename and looked for once per editor loop.
- **The command does the work.** It asks the editor for the project as the editor holds
  it now (the *snapshot*, unsaved changes included), opens it in its own session exactly
  as it opens a file today, runs the operation there, and hands the finished project text
  back (the *commit*). The editor takes it only if its project is still the one the
  snapshot showed, as one undo step; otherwise the command starts over on the new state.
  Reads, dry runs and `render` need the snapshot only. A long batch therefore never
  freezes the window: the editor's part is a few milliseconds.
- **Nobody's unsaved work is written without being asked.** A commit into an editor
  with no unsaved changes is saved at once, with the same backups as today. A commit into
  an editor with unsaved changes stays unsaved, and the result says so. An editor in
  which the person only took an agent's saved edit back with Ctrl+Z holds no unsaved work
  of the person: the agent's next edit is saved again.
- **The editor notices the file changing under it** (git, an older `marrow`, a second
  editor) and never overwrites a version it has not seen.
- **`marrow undo` takes back marrow's own last edit and nothing else.** The command
  keeps the text each of its edits started from, and puts it back only while the project
  is exactly as that edit left it. It is an ordinary edit: in the editor one more undo
  step, never a step back in the person's history.

## What the code does today

Checked on 2026-12-25; line numbers are of that day.

- **The command.** `run_command` (`src/cli/main.cpp:227`) refuses `undo`, `redo` and
  `agent.*` with `needs_running_editor`, resolves the project with `real_project_path`
  (`:151`), takes the writer lock for commands that write (`can_write`, `:98`;
  `lock_project`, `src/editor/project_lock.cpp:101`), opens an `EditorSession` from the
  file and dispatches with `AgentWritePolicy::DirectInProject`. `run_edits` (`:189`) wraps
  every edit as one `batch` and dispatches `save` when `project_changed`.
- **What an edit reports.** `changes` of a batch is
  `timeline_changes_value(all_timeline_keys before, after)`
  (`agent_handlers_batch.cpp:162`, declared in `agent_dispatch_internal.hpp:267-273`):
  animations whose duration changed, and at most 64 keys (`kMaxListedKeyChanges`,
  `agent_timeline_keys.cpp:19`). Nothing but keys and durations, so the opposite edit
  often cannot be built from it. The registry has `undo` and `redo` operations of
  category `edit` for the socket; a batch refuses them (`agent_handlers_batch.cpp:45`).
- **Kept versions.** `write_file_atomically` (`src/editor/atomic_file_write.hpp`) writes
  through a temporary named `<file>.tmp.<random>` and gives the new file the permission
  bits of a file named to it; the backups are written with it
  (`project_backup.cpp:108`). A backup is `<stem>.<number>.<UTC time>.<kind>.marrow`, and
  only names of that shape are listed or pruned (`parse_backup`, `:40`).
- **The fixture's file is not the text the serializer writes:**
  `assets/fixtures/player_idle.marrow` has no `editor.timeline`, and
  `serialize_project` of it adds `"timeline": {"fps": 60}` (6070 against 6111 bytes).
  A session that opened it is clean all the same. So "the editor's text" and "the
  file's bytes" are equal only after something saved; tests compare each with its like.
- **Direct save.** `save_directly` (`src/editor/agent_handlers_management.cpp:93`)
  compares the file with `EditorSession::project_file_text()`, keeps what it replaces in
  `.marrow-backups/` (`project_backup.hpp`), writes atomically with a second check
  (`session.save(path, may_replace)`), and keeps what it wrote.
- **The lock.** `project_lock.cpp` locks `.marrow-backups/<file name>.lock` exclusively:
  `flock` on POSIX, `LockFileEx` on Windows. The file is never deleted.
  `create_backup_directory` (`project_backup.cpp:114`) makes the directory and a
  `.gitignore` holding `*`.
- **The session.** History entries are whole before and after snapshots
  (`session.cpp:1186`, `apply_history` `:1604`, `push_history` `:1417`, 100 entries).
  `dirty()` is `serialize_project(project) != saved_serialized_project` (`:1206`).
  `open` (`:1831`) keeps the file's text. `save` (`:2051`) sets both to what it wrote.
  `revert_last_edit`, `stash_redo_stack`, `restore_stashed_redo` and `drop_redo_stash`
  (`session.hpp:409-433`) take a speculative edit back with the redo stack intact.
  `project_detail::parse_project_document` (`src/editor/project_internal.hpp`) parses a
  project without touching its assets.
- **The editor loop** (`src/editor/shell_main.cpp:719-774`) drains the agent socket once
  per iteration unless `authoring_gesture_active` (`shell_gesture_lifecycle.cpp:89`).
  `render_shell_frame` (`:529`) returns at once for a minimized window, so the loop then
  spins without a pause.
- **After a project replacement the shell refreshes itself** as `undo_project_change`
  does (`shell_preview.cpp:147-175`). `adopt_session_project_into_shell`
  (`shell_core.cpp:462`) is the other way and resets camera, selection and timeline; it
  is for Open and Reload only.
- **What the project text holds of the view.** `editor.viewport` pan and zoom,
  `active_animation` and `preview_skins` are read into the window only at Open and Reload
  (`shell_core.cpp:490-506`) and never written back. Onion skin and the debug overlay
  are written through undoable edits (`shell_viewport_ui.cpp:405-421`,
  `shell_viewport_ui.hpp:98-128`). The live view (camera, selection, playhead, playback)
  is in `ShellState` and `PreviewState`, not in the project text.
- **Saving in the editor** (`save_project_file`, `shell_core.cpp:573`) overwrites the
  file without looking at it. The editor watches the skeleton and atlas files four times
  a second (`shell_asset_watch.cpp:192`, `shell_frame.cpp:27-31`) and not the project
  file. Pending decisions of the person are `file_path_request`, `new_project_form`,
  `pending_file_application` and `dirty_intent` in `ShellState`
  (`shell_state.hpp:927-948`).
- **The agent state.** `AgentControlState` (`include/marrow/editor/agent_control.hpp`)
  has `paused`, `terminated`, the activity log and the review queue. The dispatcher
  refuses mutating operations while `paused` (`agent_dispatch.cpp:1046`); `terminated`
  cannot be cleared by an agent (`agent_handlers_management.cpp:374-392`). `save` under
  the default policy queues `AgentReviewKind::SaveProject`; approving it in the Agent
  panel calls `save_project_file`.
- **What a person sees of an agent today.** At the default layout the Agent panel is
  hidden; the eye button (`shell_project_panels.cpp:704`) and Ctrl+L
  (`shell_preview.cpp:256`) toggle it, and a toggle resets the dock layout
  (`shell_frame.cpp:76-79`). Always visible is the chip at the right end of the menu
  bar, "AGENT · OFF" unless the socket listens (`shell_project_panels.cpp:912-940`).
  `status_message` is drawn in one place only: in faint text left of that chip
  (`:924-937`), until the next action of any kind replaces it. There is no status bar.
  Edit > Undo shows no label (`:774-780`). The viewport overlay names the animation and
  the time; the Timeline tab is behind the Problems tab.
- **Hosts without a window.** `marrow_shell_lifecycle_tests`
  (`src/tests/shell_lifecycle_tests.cpp`, `CMakeLists.txt:1034`) links
  `marrow_editor_shell_core`, defines the four font globals and drives a real
  `ShellState`. `PreferenceStore` honours `MARROW_CONFIG_HOME`
  (`shell_recent_projects.cpp:31`).

## What was measured

All on macOS, default (unoptimized) build of 2026-12-25, with programs that are not in
the repository. The numbers are for orientation; the statements are what the plan
relies on.

| Statement | Result |
| --- | --- |
| A session opened from the editor's text, edited by a batch and serialized gives a text that the editor adopts and serializes **byte for byte the same**, also when the batch extends a duration, enables loop synchronization, adds an event key and creates an animation | Holds. Adoption 3 to 5 ms on `player_idle`; 20 ms for the result of 600 edits (83 KB) |
| Adoption is one undo step with the given label; undo and redo return to the exact texts; animation, time and playback are as before, playback keeps running | Holds |
| Adoption through `commit_external_edit` (`session.cpp:2781`) | **Fails** on a text with a loop-synchronized lane: it runs the duration and loop passes again on a project that already had them. Adoption goes through `apply_history` instead (M1) |
| A text that does not build, names other assets or is not what this build writes is refused and changes nothing, undo and redo included | Holds |
| Deleting the animation the person looks at: adoption works, the view moves to another animation, undo brings both back | Holds |
| Clean editor: adopt, then `save` with `DirectInProject` in the editor's own session writes exactly the committed text and the two backups. When that save is refused, `revert_last_edit` plus `restore_stashed_redo` leave project, undo, redo and dirty flag as before | Holds, measured with a history below its limit. With all 100 steps in use the adoption pushes the oldest one out and taking it back does not return that step (found in M1's review and left so) |
| A file reformatted by hand is adopted and the editor is clean afterwards; undoing it makes the editor dirty | Holds |
| `flock`: a shared, non-blocking attempt on a read-only descriptor fails while another process holds the exclusive lock and succeeds after that process is killed with `SIGKILL`. A missing file reads as "nobody" | Holds |
| The same inside `sandbox-exec` with the network denied and writes allowed only in the project folder; publishing, withdrawing and holding an own lock there | Holds; TCP to `127.0.0.1` is refused there |
| Claim against withdraw: two processes rename the same file at the same instant, 20 000 times | Exactly one wins every time: 10 155 to 9 845, never both, never neither |
| Round trip through a folder that the other side lists once per frame | 60 frames a second: 12 ms median, 21 ms 95th percentile. 2 MB payload: 18 ms median. Listing the empty folder: 13 µs |
| A project text carried as one JSON string by `runtime::json` comes back byte for byte (Unicode, control characters, quotes, NUL) | Holds. 2 MB: 96 ms to write and 27 ms to read in the default build |
| `serialize_project(parse(text)) == text` for every text an edit produces | Holds in about 9 000 successful random calls covering every edit operation on three projects (the lead's run) |
| An agent's commit is saved; the person undoes it, so the editor is dirty and at the text the commit started from. The next commit from there, adopted and saved with the command's `save`, is written; the backup it names holds the undone edit; the editor is clean. With an edit of the person's own on top the commit is left unsaved. A plain `save` from the remembered text writes it | Holds |
| `undo` by the command: a session at the end text of an edit adopts the kept start text (`exact` false) and saves: the file is the start text byte for byte. In an editor the same text arrives as a commit and is one more undo step, which the person can undo. For a start file formatted by hand, the result is the same project as the serializer writes it | Holds |
| `git clean -fdx` in the project's repository while a process holds the presence lock | Removes `.marrow-backups/` whole; `git clean -fd` leaves it. Listing `<name>.live/` then fails, and the holder keeps a lock on a file without a name, which no command can find |
| Probe editors nobody touched for 180 s, then 50 round trips over the socket: first / median / worst in ms (the lead's run) | Visible 6.4 / 2.7 / 10.2. Hidden 6.6 / 3.8 / 8.9. Minimized 1.9 / 1.3 / 1.9 at a full core (98.9 %); with `SDL_Delay(10)` per loop 7.1 / 5.2 / 13.9 at 0.2 %. Covered by another window 6.6 / 7.3 / 10.4 in a short run; its 180 s run is repeated as W13. Nothing comes near a second, so the loop needs nothing against App Nap |

## Decisions

| Decision | Why |
| --- | --- |
| The meeting place is `.marrow-backups/` beside the project. Presence is a held lock, never a process id or a time stamp | It is the one place a sandboxed agent can reach, it already exists and ignores itself in git. A lock is dropped by the system when its holder dies, also where a sandbox hides process ids |
| Two locks. The writer lock of phase 1, `<name>.lock`, is taken by writing commands on both routes and never by the editor. A new presence lock, `<name>.editor.lock`, is held exclusively by the editor and only probed by commands | Commands keep queueing exactly as today, so the only conflicts left on the live route come from the person. A command never creates the presence file, so a command without an editor leaves the same files as today |
| The command does the work on a snapshot and commits a whole project text. The editor only hands out and takes in | The editor loop spends milliseconds whatever the batch size (1000 edits take 2 to 40 s in the command). Reads and renders need no second mechanism. Every operation works on the live route with no per-operation code |
| The base of a commit is checked by content: the editor compares a digest of its current text with the one it gave with the snapshot | Survives an editor restart and "edit, then undo". A revision counter would have to be trusted to move on every change |
| A commit must parse, name the same runtime assets (the same files, however their paths are written), build, and be exactly the text this editor would write for it | The last check costs one comparison and catches a command and an editor of different builds before one of them drops what the other wrote |
| A claimed request is answered in the same loop iteration. A command gives up only by renaming its unclaimed request away | Rename makes "claimed" and "withdrawn" exclude each other, so a command that gave up knows that nothing was applied, with no clock in the protocol |
| Every command holds a lock on a file of its own while it lives; the editor drops requests whose command is dead | A request left by a killed command is never applied an hour later |
| Clean editor: adopt, then save with the command's own `save` (`DirectInProject`) inside the editor. Dirty editor: adopt and leave unsaved | One writer of the project file while an editor is open. Same backups and same `saved` as today |
| `save` from the command in a dirty editor goes to the review queue that exists, and the command returns at once with `review_required` | Saving the person's unsaved work is the person's decision; an agent that waits for a person hangs |
| One switch in the Agent panel blocks agents. It sets `terminated` and `paused` | The state exists, an agent cannot clear it, and it blocks the socket and the command alike. The command checks it and never writes the file itself instead |
| Requests wait while a gesture, transaction or edit group is open, as the socket's do. Commits and saves also wait while the person is deciding about the session (Open, New, Save As, the unsaved-changes prompt, the changed-on-disk prompt). The same goes while a widget is in use: the text cursor is in a field, a button is pressed, a drop-down is open. A field writes its old text over a value that changed under it, and panels address rows by index, so an agent's saved edit would be lost or a click would hit the wrong row (found by the review). Snapshots are answered meanwhile. A field or drop-down that was left alone for 10 seconds is closed when something waits, as if the person had clicked elsewhere, so that a forgotten cursor does not lock agents out; a pressed mouse button is never cut off. After that, keys go nowhere until the next mouse press (except Cmd/Ctrl+S), because what somebody types on would otherwise act as shortcuts. The rule holds for every widget, for adopting an outside change, for the reload of a changed rig and for the socket, whose commands also wait for the dialogs above. The socket's listener gives a command up after 25 seconds with `editor_busy`, before its client stops waiting after 30: a command that ran later would be one that the agent believes lost. | A commit that lands under "Save changes?" would change what the answer means. One rule for all fields cannot forget a new one. Closing a field on loss of focus instead would take the cursor from somebody who fetches text from another program |
| A commit is saved when the editor is clean, and also when it is dirty only because the person undid agents' saved edits: the editor remembers the texts from which saved commits started, for as long as the file is what the last of them wrote. `save` follows the same rule. `editor.unsaved` keeps meaning "differs from the file" | The common exchange is: the agent edits, the person presses Ctrl+Z, the agent tries again. Without this the editor is dirty from then on and nothing the agent does reaches the file. Such a text was the file's content before, so writing on from it writes nothing the person never saved. Once the person saves or the file changes outside, the texts are forgotten: undoing past one's own saved edit is one's own unsaved state |
| The view follows an agent's edit (animation and time, never camera or selection) when "Follow agent edits" in the Agent panel is on (the default, not stored), nothing is playing, the person has no unsaved work, and gave the editor no input for 3 seconds. Input is a key, text, a mouse button or the wheel; pointer motion alone is not. Otherwise the status text and the Agent panel say what changed, with a button to go there | Whoever works in the editor keeps the view. The usual watcher starts the agent, clicks into the editor and then only looks; a rule by window focus would show them nothing. Unsaved work was added after the trial with a first-time agent: its edit moved the view of a person who was only thinking to another animation, where their next key would have landed |
| The chip in the menu bar shows the most pressing of: `BLOCKED`; `<n> TO REVIEW`, the approvals that wait; `READY`, with the port when the socket runs; `OFF`. A click on it opens the Agent panel. What an agent did is said by the status text left of it, by the undo label and by the panel's activity list | Before this phase the chip said `OFF` whenever the socket was off, which would be untrue while commands edit through the live folder. The review count is the one thing the person has to act on, and its queue exists. A count of unseen edits was considered and left out: one more state to keep right for a notice the status text gives |
| `undo` is done by the command alone: after an edit took effect it keeps the text it started from, and `undo` puts that text back as an ordinary edit, only while the project is exactly as that edit left it. The same on both routes; no message of the protocol and no entry of the person's history is involved | Try, look, take back is the core loop of an agent, and `changes` cannot carry it (64 keys, nothing but keys). Checking by content means it can never take back what a person did |
| The editor serves only from real directories, acts only on regular files whose names have exactly the protocol's shape, and stops serving when the folder is gone | A downloaded project can bring a prepared `.marrow-backups`, or a link in its place, and the editor deletes files there. `git clean -fdx` removes the folder under a running editor (measured) |
| The editor makes `.marrow-backups/` beside every project it opens, also when no command ever comes | The presence lock has to be there before the first command looks for it. The folder ignores itself in git, and it is where the first `marrow` edit would make it anyway. A folder that appears beside a project a person only opened is a cost; the user has not been asked about it |
| The editor's home is derived every tick from the session (`source_path` once a file text is known), not hooked into Open, New, Save As and close | Those paths need no change. A never-saved project is simply not served |
| The editor opens the file a symbolic link names, as the command does | Otherwise `save` refuses the link (`forbidden_path`) and every commit into a clean editor fails |
| The editor's own Save compares the file with the text it knows and repeats the comparison at the replacement (`may_replace`). It takes no lock | The same guard the command's save has against programs that take no lock |
| `--lock-wait` is accepted by every command that names a project. An editor gets at least 2 seconds | A read can now wait for a busy editor. An editor needs a frame or two even when the caller said 0 |

### In or out

| Thing | | Reason |
| --- | --- | --- |
| `undo` from the command | in | M4b. The agent's own last edits, up to 20, on both routes |
| `redo` from the command | out | The agent has the edit it took back and sends it again |
| `restore` of a backup | out | Copying `saved.backup` over the project is the documented way, and with M5 a live editor takes that as one undo step or asks. A second way to do it is not needed |
| `diff` of two versions | out | `changes` reports every edit, and the files are canonical text for `diff` and `git diff` |
| Default `render` times at the animation's keys | out | Independent of the live editor; `render` is being worked on elsewhere |
| Speed of long batches | out | The window no longer waits for them. What is left is that a batch taking long is more likely to find the project changed; the manual says to split |
| The minimized busy loop | in | The loop now serves agents while minimized; a full core for that is not acceptable, and it is a pause of five lines (M6) |
| `agent.pause`, `agent.resume`, `agent.terminate` from the command | out | The person's switch is in the editor |
| A count of unseen agent edits in the chip | out | See the decision about the chip |
| Preview-only operations (`parameter.set`, …) | unchanged | Still `no_persistent_change`; driving the person's view is a new operation |

## The contract

### Routing

Every command that names a project:

1. Resolves the project file (`real_project_path`). Commands that write, `undo` among
   them, take the writer lock as today.
2. Probes: opens `<dir>/.marrow-backups/<name>.editor.lock` read-only, never creating
   it, and tries a shared lock without waiting. No file, or lock obtained (released at
   once): **file route**, today's behaviour. Lock held by another: **live route**. Any
   other failure: file route.
3. Live route: snapshot, own session from the snapshot text, the operation, and for an
   edit that changed the project a commit.
4. Starts over at step 2, at most 3 times in all, when the editor answered `conflict`
   or went away without having taken a commit. After the third:
   `project_changed_in_editor` or `editor_closed`.

A command that finds an editor but cannot write in `<name>.live/` fails with
`lock_failed` and does nothing. It does not fall back to the file: that would go around
the editor.

`<dir>` is the directory of the real project file and `<name>` its file name, for
example `player_idle.marrow`.

### Files

All in `<dir>/.marrow-backups/`. Nothing in `<name>.live/` is ever fsynced: the
protocol needs rename to be atomic, not durable.

| File | Made by | Meaning |
| --- | --- | --- |
| `<name>.lock` | command | Writer lock of phase 1. Unchanged |
| `<name>.editor.lock` | editor | Held exclusively while the editor serves. Never deleted |
| `<name>.live/` | editor | Folder for the files below. Never deleted; the editor empties it of dead commands' files |
| `<name>.live/<id>.lock` | command | Held exclusively while the command lives. `<id>` is `<pid>-<8 random hex digits>` and has no dot |
| `<name>.live/<id>.<n>.<kind>.request.json` | command | Request number `n` (1, 2, …) of that command. `kind` is `snapshot`, `commit` or `save`. Written as `….tmp`, then renamed |
| `<name>.live/<id>.<n>.<kind>.claimed.json` | editor | The request, renamed by the editor: it is being handled |
| `<name>.live/<id>.<n>.answer.json` | editor | The answer. Written as `….tmp`, then renamed |
| `<name>.live/<id>.<n>.withdrawn` | command | A request the command took back, for the moment before it deletes it |
| `<name>.undo/<n>.<token>.json` | command | M4b. The text one marrow edit started from; `<token>` is the token of the text it ended with |

**Names.** In `<name>.live/` the protocol's files are exactly these, with `<id>` one
to ten digits, a hyphen and eight lower-case hexadecimal digits, `<n>` one to nine
digits, and `<kind>` one to sixteen lower-case letters:

```
<id>.lock
<id>.<n>.<kind>.request.json        <id>.<n>.<kind>.request.json.tmp
<id>.<n>.<kind>.claimed.json
<id>.<n>.answer.json                <id>.<n>.answer.json.tmp
<id>.<n>.withdrawn
```

The editor renames, reads and deletes only regular files (`symlink_status`, so not a
link, a pipe or a directory) with such a name. Everything else in the folder is not
there for it: it is never opened, never deleted and never counted. It serves only when
`.marrow-backups` and `<name>.live` are real directories and not links, and
`try_lock_file` locks regular files only. A request that was put there in advance is
never handled anyway: no living process holds its `<id>.lock`.

### One request

The command, after creating and locking `<id>.lock`:

1. Publishes the request.
2. Until done, every 1 ms growing to 10 ms:
   - The answer exists: read it, delete it, done (**answered**).
   - Every 50 ms: probe the presence lock. Obtained, or no such file any more, means
     the editor is gone: go to 3.
   - Every 50 ms: none of request, claimed and answer exists: the editor that claimed it
     is gone and another one cleaned up. Result **editor gone, claimed**.
   - The wait is over and the request is not known to be claimed: rename the request to
     `<id>.<n>.withdrawn`. Success: delete it, result **busy**; nothing was or will be
     applied. Failure because it is gone: it was claimed; wait for the answer for at most
     30 seconds more, then **editor gone, claimed**. A claimed request is answered within
     one editor loop, so only an editor that hangs, or cannot write its answer, takes so
     long. Any other failure for 2 seconds: drop `<id>.lock`, which makes the request a
     dead command's, and look whether it is still there: **editor gone, unclaimed** if so,
     else **claimed**.
3. Editor gone: rename the request away as above. Success: **editor gone, unclaimed**.
   Failure: look once more for the answer (**answered**), else **editor gone, claimed**.
4. On every way out the command deletes its own files: the names above with its `<id>`.

The editor, once per loop iteration while it serves and no gesture, transaction or edit
group is open:

1. Lists the folder, keeping the protocol's files only. The folder cannot be listed, or
   `<name>.editor.lock` is gone or no longer the file whose lock the editor holds
   (somebody deleted them, as `git clean -fdx` does): stop serving and release the presence
   lock; the next start, a quarter of a second later, makes folder and lock file anew.
   Nothing of the protocol there: done.
2. For every `<id>` that has a request, claimed or answer file: if `<id>.lock` is
   missing or a shared lock on it can be obtained, the command is dead; delete the
   protocol's files of that `<id>`.
3. Deletes every claimed file: nothing is being handled at this point, so it is what a
   crashed editor left.
4. For each `*.request.json` in name order: a `commit` or `save` waits while the person
   is deciding or uses a widget. Otherwise rename it to `….claimed.json` (gone: the
   command withdrew it; any other failure: try again next iteration), look at `<id>.lock`
   once more (free: the command gave up meanwhile; delete the claimed file), read it,
   handle it, write the answer, delete the claimed file.

When the editor starts serving it also deletes the `.tmp`, `.withdrawn` and lock files
of dead commands.

### When one side dies

| When | What the other side does | Was the edit applied? |
| --- | --- | --- |
| Command dies before its request is claimed | Editor finds its lock free and deletes the request | No |
| Command dies after the claim | Editor finishes and writes an answer nobody reads; it is deleted on a later iteration | Yes, as one undo step. Killing a command of phase 1 during its save is as undecided |
| Editor dies or closes before the claim | Command withdraws and starts over; without an editor that is the file route | No |
| Editor dies after claiming a snapshot | Command starts over | Nothing to apply |
| Editor dies after claiming a commit, before answering | Command compares the project file with the text it committed. Equal: success, `saved` with `"backup":null`, and the message says that the editor closed after saving. Not equal: `editor_closed`, exit 1 | Equal: yes, on disk. Not equal: no; what the editor held in memory is gone with it |
| Editor dies after claiming a `save` | `editor_closed`, exit 1 | No content changed either way: a clean editor's save rewrites what the file already says, and a dirty editor's was only queued |
| Editor answers, then dies | Command reads the answer | As the answer says |
| Editor claims, then hangs or cannot write its answer | After 30 seconds as if it had died | Not known: `editor_closed` tells the caller to read the project again |

A normal quit never leaves a claimed request: claim, handling and answer happen inside
one call on the main thread.

### Messages

Every message is one JSON object with `"v":1`. A request the editor cannot read, or
whose `v` or kind it does not know, is answered
`{"v":1,"ok":false,"code":"version_mismatch","message":…}`; the command answers an
unknown `v` the same way to its caller.

```
snapshot request   {"v":1,"kind":"snapshot"}
snapshot answer    {"v":1,"ok":true,"text":"<project text>","base":"<token>","editor":{…}}

commit request     {"v":1,"kind":"commit","base":"<token>","text":"<project text>",
                    "label":"Agent: set_transform","op":"set_transform",
                    "focus":{"animation":"idle","time":0.25}}        focus may be null, time may be absent
commit answer      {"v":1,"ok":true,"saved":{"path":…,"backup":…}|null,"editor":{"unsaved":false}}
                   {"v":1,"ok":false,"code":"<code>","message":"…"}

save request       {"v":1,"kind":"save"}
save answer        {"v":1,"ok":true,"saved":{"path":…,"backup":…}}
                   {"v":1,"ok":false,"code":"<code>","message":"…"}
```

- `text` is `serialize_project` of the sender's project.
- `base` is opaque to the command, which sends back what it got. The editor makes it
  as `<byte count>-<16 hex digits of FNV-1a 64 over the bytes>` of the snapshot text.
- `editor` in a snapshot answer:
  `{"unsaved":bool,"save_waits":bool,"last_step":"Agent: set_transform"|null,"agents_blocked":bool,"animation":"idle"|null,"time":0.25,"playing":false,"selection":{"bones":["arm_l"],"slots":[],"keys":[…]}}`.
  A key is printed in the form the `keys` argument of `timeline.retime_keyframes` takes
  (`marrow help timeline.retime_keyframes`).
- Codes of a refused commit: `conflict` (the base is not the current project; the
  command starts over and never shows this code), `agents_blocked`, `version_mismatch`
  (not the text this editor would write), `editor_refused` (does not parse, other
  assets, does not build; the message says which), and the codes of a refused save
  (`project_changed_on_disk`, `backup_failed`, `save_failed`, `forbidden_path`), after
  which the adoption has been taken back.

### What the editor does

**Snapshot.** `text = serialize_project(*session.project())`, the token, the `editor`
object. Nothing changes.

**Whose unsaved work.** The editor keeps `saved_from`, the tokens of the texts from
which saved commits started (the newest 100), and `saved_last`, the token of the file
text the last of them wrote. `may_save(text token)`, asked by a commit and by a save:

1. `saved_last` is not the token of `session.project_file_text()`: somebody else wrote
   the file since (the person saved, or it changed outside). Empty `saved_from`.
2. True when `!session.dirty()`, or when `saved_from` holds the token: the editor
   differs from the file only by agents' saved edits that the person took back.

After a save made for an agent, `saved_last` is the token of `project_file_text()`.
Both are emptied when the home changes.

**Commit**, in this order:

1. `agent_control.paused || agent_control.terminated`: `agents_blocked`.
2. Token of the current text differs from `base`: `conflict`.
3. `saves = may_save(base)`. `session.stash_redo_stack()`.
4. `session.adopt_project_text(text, {label}, /*exact=*/true)` (M1). Failure:
   `restore_stashed_redo()`, then `version_mismatch` for
   `SessionErrorCode::TextNotCanonical`, else `editor_refused` with the error's text.
   Unchanged: `restore_stashed_redo()`, answer ok with `"saved":null`.
5. If `saves`: dispatch `{"op":"save"}` with
   `AgentCommandContext{session, agent_control, AgentWritePolicy::DirectInProject}`. If
   it fails: `session.revert_last_edit()`, `session.restore_stashed_redo()`, refresh the
   shell, answer with the save's `error_code` and message. Else `saved` is its
   `scene_delta`, `base` joins `saved_from` and `saved_last` is set.
6. `session.drop_redo_stash()`. Refresh the shell (M3). Follow the view if allowed. Set
   the status line. Record the activity. Answer ok.

**Save.** Blocked: `agents_blocked`. `may_save(token of the current text)`: dispatch
`save` with `DirectInProject`, set `saved_last` and relay it. Otherwise, unless a
`SaveProject` review for this project is already queued, dispatch `save` with the
default policy, which queues it; answer `review_required` with the message "The editor
holds unsaved changes. The save waits for approval in its Agent panel; nothing was
written." The person's own Save answers such a request: `save_project_file` drops the
`SaveProject` reviews of the file it wrote (M5).

### The agent's side

Results keep the shape of phase 1. On the live route every successful result gains
`"editor":{"unsaved":bool}` beside `scene_delta`; the member is absent on the file
route and in `editor.describe`, whose `scene_delta` holds all of it. For an edit,
`saved` is as today when the editor saved it. When the edit went into an editor with
unsaved changes, `saved` is `null`, `editor.unsaved` is `true` and the message ends
with "The editor holds unsaved changes, so the file was not written."

New word, a read, on both routes: `marrow editor.describe <project>`. `scene_delta` is
`{"open":false}` without a serving editor, else `{"open":true, …}` with the members of
the snapshot's `editor` object.

`marrow undo <project> [--dry-run] [--lock-wait <seconds>]` (M4b) takes back the last
marrow edit of the project, on both routes, as long as the project is exactly as that
edit left it; up to 20 in a row. Its result has the shape of an edit's: `scene_delta`
is `{"dry_run":bool,"project_changed":true,"changes":{…}}`, with `saved` and, on the
live route, `editor` beside it. In an editor with unsaved work it is, like any edit,
adopted and not saved.

| Exit code | Meaning |
| --- | --- |
| 0 | Done |
| 1 | Refused or failed. Neither the project file nor the project in the editor was changed. For `save`, see `review_required` |
| 2 | The command line is wrong and nothing was run |

| `error.code` | When | What to do |
| --- | --- | --- |
| `editor_busy` | The editor did not take the request in time: the person is in the middle of a drag, of typing, of a choice or of a dialog. The request was withdrawn | Try again, or wait longer with `--lock-wait` |
| `project_changed_in_editor` | The person changed the project during each of three attempts | Try again; split a long `run` |
| `agents_blocked` | The person blocked agents in the editor. Reads still work | Stop, and tell whoever gave the task |
| `version_mismatch` | The editor and the command are different builds | Build both from the same source |
| `editor_refused` | The editor could not take the edit; the message says why | Usually the rig files changed meanwhile; try again |
| `editor_closed` | The editor went away while it held the request, or could not write its answer | Read the project again, and repeat the command if it had no effect |
| `review_required` | `save`, and the editor holds unsaved changes: the save waits for the person | `editor.describe` shows `save_waits` until the person decides, and then `unsaved` false if they approved |
| `nothing_to_undo` | `undo`, and marrow keeps no edit of this project, or the project is not as its last edit left it: a person or another program changed it since | Nothing of anybody's is taken back. Send the opposite edit, or ask the person |
| `unsupported` | `redo`, `agent.*`: the code replaces `needs_running_editor` | Send the edit again; the switch is the person's |

`project_busy`, `project_changed_on_disk`, `lock_failed`, `backup_failed`,
`save_failed` and the others keep their meaning.

Three assertions of phase 1 change knowingly: `--lock-wait` is accepted on reads, dry
runs, imports and `render`; `redo` and `agent.*` answer `unsupported` and `undo` works;
the help text. Every other test of `tools/tests/test_marrow_cli.py` stays as it is.

### Settled cases

| Case | What happens |
| --- | --- |
| Person edits, undoes or reloads between snapshot and commit | The base differs: `conflict`, the command starts over on the new state |
| Person saves between snapshot and commit | Same content, the commit goes in; the editor is clean now, so it is saved |
| An agent's `save` waits for approval and the person presses Ctrl+S | The save has happened: the request leaves the queue and the chip |
| Person undoes an agent's saved edit, then the agent edits again | The editor is at a text a saved commit started from and the file is what that commit wrote: saved, as in a clean editor |
| Person undoes an agent's saved edit and edits on top | The text is not a remembered one: the commit stays unsaved, as with any unsaved work |
| Person saves their own work, then undoes past it and past an agent's edit | The person's save emptied the remembered texts: unsaved. The file keeps what the person saved |
| `undo` after the person changed the project, or already pressed Ctrl+Z on the edit | `nothing_to_undo`; nothing changes, and the kept texts stay. It works again once the project is back at what the edit left |
| `undo` of an edit that went into an editor with unsaved work | Works: the kept start text holds that unsaved work. Adopted and not saved, like the edit |
| An edit by marrow after somebody else changed the project | The kept texts are dropped from the newest down to one that ends where the new edit starts: all of them after a change from outside, only the last after the person pressed Ctrl+Z on it. `undo` never crosses a change marrow did not make |
| `.marrow-backups` or `<name>.live` is a link, or holds prepared files | A link: the editor does not serve and says so in the Agent panel; commands take the file route, where an edit is refused with `lock_failed` when `.marrow-backups` itself is the link, because its lock and backups would land behind it. Prepared files: left alone, or deleted as a dead command's without being read |
| The folder, or only the editor's lock file, is deleted or replaced under a running editor (`git clean -fdx`) | The editor stops serving at its next loop and starts anew within a quarter of a second. A command whose request went with the folder cannot tell that from a claim: a read starts over, a commit reports `editor_closed` and is run again |
| Save As, Open, New, close, quit while a command waits | The home moves or ends; the old presence lock is released. An unclaimed request is withdrawn and the command starts over, for the old file without an editor |
| Two editors on one project | The second cannot get the presence lock, serves nothing and says so in its Agent panel. Commands go to the first. M5 protects each from the other's saves |
| Project named by a symbolic link | Command and editor both work on the real file (M3) |
| Never-saved project | Not served; it has no file a command could name |
| Folder that cannot be written | The editor cannot hold the lock and says why in the Agent panel. Commands behave as today |
| Editor built before this phase | Holds no lock, so commands take the file route and the old hazard remains. The manual says so |
| `marrow` built before this phase with a new editor | It writes the file; M5 makes the editor notice |
| Command killed while it waits | Its request is dropped by the lock check |
| `save path=<copy>`, `export_runtime` with an editor open | Written by the command from the snapshot, unsaved changes of the editor included; refused with `agents_blocked` when blocked. `save path=` naming the project file itself is plain `save` |
| The 100-entry undo history | Every command is one entry, so 100 single commands push out the person's older entries. The manual tells agents to group edits with `run` |

## M1 — The session takes a project as text

**Files:** `include/marrow/editor/session.hpp`, `src/editor/session.cpp`,
`src/tests/project_subsystem_tests.cpp`.

Three members of `EditorSession`, and one value of `SessionErrorCode`,
`TextNotCanonical`.

- `ProjectLoadResult open_text(const std::filesystem::path& path, std::string text)`.
  As `open`, with the text given instead of read: `json::parse_document(text, path)`,
  then `load_project(document)`. `open(path)` becomes "read the file, then the same
  tail"; move the shared tail (`session.cpp:1846-1869`) into one private function.
  `project_file_text()` is `text` afterwards.
- `SessionResult adopt_project_text(std::string_view text, EditDescriptor descriptor, bool exact)`.
  Replaces the project by the one `text` describes, as one undo step, with assets,
  preview state and playback as they are. In this order, each failure leaving the
  session exactly as it was:
  1. No project: `NoProject`. Transaction or edit group open: `TransactionAlreadyActive`.
  2. `json::parse_document(text, current source_path)` and
     `project_detail::parse_project_document`; a failure is `InvalidTransaction` with
     the parse error as `detail`. Set the parsed project's `source_path` to the current
     one.
  3. `runtime_assets.skeleton_path` or `atlas_paths` differ from the current project:
     `InvalidTransaction`, "The project text names other runtime assets."
  4. `project_detail::validate_project_for_save` fails: `InvalidTransaction` with its
     message.
  5. `exact` and `serialize_project(parsed) != text`: `TextNotCanonical`.
  6. Build a history entry: `before = capture_history()`; `after.project` the parsed
     project, `after.serialized_project` its serialization, `after.preview_state` the
     one of `before`. Descriptor: the caller's label ("Edit project" when empty),
     `allow_merge` false, impacts project, runtime and preview. `projects_equal(before,
     after)`: return success with `changed` false and no entry.
  7. `apply_history(entry, false)`; on failure return its error (it has put the project
     back). Then set `entry.after.preview_state` to the preview's state now and
     `push_history(entry)`. Return success with `changed` true.

  Do not go through `commit` or `commit_external_edit`: they run the duration and loop
  passes again, which refuses a text that already had them (measured).
- `void note_project_file_text(std::string text)`. "The project file holds `text`
  now": `project_file_text` becomes `text`; `saved_serialized_project` becomes the
  serialization of the project `text` parses to, or empty when it does not parse (then
  the session is dirty against it); then `update_dirty()`.

**Tests** (in `project_subsystem_tests.cpp`, on a temporary copy of `player_idle`; each
is the measured statement of the same name above):

1. A second session opened with `open_text` from the first one's serialization; a batch
   there with `animation.set_duration` 2, a rotate key at 0 on `arm_l`,
   `timeline.set_loop_sync` for that lane, a `spine` translate key at 2.75, a new
   animation with a key, and an event key. The first session adopts the result with
   `exact` true: success, its serialization equals the text, one more undo entry with the
   label, preview animation, time and `playing` as before, the runtime has the new
   animation. Undo and redo return to the two texts.
2. Adopting the same text again: success, `changed` false, undo count unchanged.
3. Refusals change nothing (text, undo count, redo availability): text plus `"\n\n"`
   with `exact` true (`TextNotCanonical`); the skeleton path replaced; a bone name
   replaced by one that does not exist; text that is not JSON; an open transaction.
4. The animation the session shows is deleted by the adopted text: success; undo brings
   back the animation and the preview state.
5. `note_project_file_text`: after adopting another session's text and noting it, not
   dirty; after undo, dirty; a reformatted text (every `": "` widened, blank lines
   appended) adopted with `exact` false and noted: not dirty and equal in content; noting
   text that does not parse: dirty.
6. Speculative edit: with a redo entry present, `stash_redo_stack`, adopt,
   `revert_last_edit`, `restore_stashed_redo`: text, undo count, redo label and dirty
   flag as before.

**Done when** the six pass, and breaking step 5 or step 3 of `adopt_project_text`
makes test 3 fail.

## M2 — Locks and the live folder

**Files:** `src/editor/project_lock.{hpp,cpp}`; new `src/editor/project_live.{hpp,cpp}`
(private header, added to `marrow_editor` in `CMakeLists.txt` beside
`project_lock.cpp`); `src/cli/main.cpp` (only to call the moved `real_project_path`);
new `src/tests/project_live_tests.cpp` with a CTest entry `marrow.project_live`, labels
`editor;agent;unit;noninteractive`.

- **Locks.** In `project_lock.{hpp,cpp}` add
  `FileLockResult try_lock_file(path, LockMode mode, bool create)` with
  `LockMode {Shared, Exclusive}` and an outcome of `Held`, `Busy`, `Absent` (no file and
  `create` false) or `Failed` with the system's message. One attempt, no waiting.
  POSIX: `open` with `O_RDONLY` for a shared attempt without `create`, else
  `O_RDWR | O_CREAT`; `flock` with `LOCK_SH` or `LOCK_EX`, and `LOCK_NB`. Windows:
  `OPEN_EXISTING` or `OPEN_ALWAYS` with the sharing flags the file already uses;
  `LockFileEx` with `LOCKFILE_FAIL_IMMEDIATELY`, plus `LOCKFILE_EXCLUSIVE_LOCK` for
  exclusive. `lock_project` keeps its signature and behaviour and uses the same code.
  Regular files only: when `symlink_status(path)` says that something is there and it is
  not a regular file (a link, a pipe, a directory), the outcome is `Failed`, "not a
  regular file", and nothing is opened: opening a prepared pipe would hang.
- **Paths.** Move `real_project_path` from `src/cli/main.cpp:151` into
  `project_live.cpp` (namespace `marrow::editor::live`) unchanged, and
  `paths_for(real project path)` giving the three paths of the contract.
  `bool real_directory(const path&)`: `symlink_status` says directory, so a link to one
  is not. `bool protocol_name(std::string_view file name)` for the list under "Names" in
  the contract, written by hand or with `std::regex`, and the only way a file of the
  folder becomes something the server touches.
- **`live::Client`**, the command's side:
  - `static Client connect(const path& real_project_path)` probes as "Routing" says.
    When live, it creates `<id>.lock` with `try_lock_file(…, Exclusive, true)` and keeps
    it. `bool live() const`; `const std::string& error() const` is not empty when an
    editor is there and the lock file could not be made.
  - `Reply request(std::string_view kind, json::Value::Object body, std::chrono::milliseconds wait)`
    adds `v` and `kind`, and follows "One request". `Reply` is
    `{Status status; json::Value answer; bool claimed;}` with `Status {Answered, Busy, EditorGone}`.
  - The destructor deletes the command's own files: the names of the contract with
    its `<id>`.
- **`live::Server`**, the editor's side:
  - `Start start(const path& real_project_path, std::string* why)`. First the two
    directories, creating nothing behind a link: `.marrow-backups` exists and is not a
    `real_directory`: `Unavailable`, "`.marrow-backups` is not a directory of its own."
    Else `create_backup_directory`. The same for `<name>.live`, then create it. Then
    `try_lock_file(presence, Exclusive, true)`.
    `Held`: clean up as the contract says, return `Serving`. `Busy`: `HeldByOther`, with
    `why` "Another editor has this project open." A directory or lock failure:
    `Unavailable` with the system's message. `stop()` releases the lock.
    `serving()`, `home()`.
  - `std::vector<Pending> pending()`: steps 1 to 3 of the editor's side; each entry has
    the file name and the kind. Only regular files with a `protocol_name` exist for it.
    When the folder cannot be listed it calls `stop()` and returns nothing, so the
    caller's next `start` makes folder and lock file anew.
  - `bool serve(const Pending&, const std::function<json::Value(const json::Value&)>& handle)`:
    step 4 for one request. False when the command withdrew it first. A request that is
    not a JSON object with `"v":1` and a known kind is answered `version_mismatch`
    without calling `handle`.
  - `std::function<void(std::string_view point, std::string_view kind)> probe`, unset
    outside tests, called with `"claimed"` after the rename and `"handled"` after the
    handler returned and before the answer is written.
- `std::string live::token(std::string_view text)` as the contract defines it.
- Write files with `std::ofstream` and `std::filesystem::rename`, under the `.tmp`
  names of the contract; not `write_file_atomically`, whose temporary names are its own
  and would be left in the folder as files that are not the protocol's.

**Tests** (`project_live_tests.cpp`, a temporary directory per case; a client runs on a
second thread where it has to wait, because two descriptors of one process exclude each
other like two processes):

1. `try_lock_file`: shared on a missing file without `create` is `Absent` and creates
   nothing; exclusive then shared is `Busy`; two shared are both `Held`; exclusive under
   a shared one is `Busy`; after the holder is destroyed, `Held`.
2. No server: `connect` is not live and the directory tree is unchanged, also when
   `.marrow-backups/` does not exist.
3. Snapshot round trip: the handler sees the request, the client gets the answer, the
   folder holds only the command's lock until the client is destroyed, then nothing.
4. Busy: no `pending`/`serve` calls for the wait; `Busy`, `claimed` false; a later
   `pending()` is empty and the handler was never called. And an entry that `pending()`
   listed before the command withdrew: `serve` on it returns false without calling the
   handler.
5. Claim wins: a probe at `"claimed"` blocks for longer than the client's wait; the
   client keeps waiting and returns `Answered`.
6. Editor gone, unclaimed: `stop()` while the client waits: `EditorGone`, `claimed`
   false.
7. Editor gone, claimed: the test renames the request to `….claimed.json` itself and
   stops the server; the client returns `EditorGone`, `claimed` true. With the claimed
   file left in place, a new `start` deletes it. With all three files deleted while the
   server keeps serving, the client returns the same.
8. Dead command: files of an id whose lock nobody holds (request, answer, lock) are
   deleted by `pending()` and never handled; a request without any lock file as well.
9. A second server on the same project: `HeldByOther`; after the first stops, `Serving`.
10. A request with `"v":2`, one that is not JSON, and an unknown kind in the file name:
    `version_mismatch`, handler not called.
11. `token`: equal for equal texts, different after one byte changes, stable value for
    a literal (so both platforms agree).
12. Links (skipped where the test cannot make one): `.marrow-backups` is a symbolic link
    to a directory: `start` is `Unavailable` and that directory is still empty.
    `<name>.live` is a link to a directory that holds
    `7-0123abcd.1.commit.request.json` and `notes.txt`: `Unavailable`, both files still
    there. A presence lock file that is a link to another file: `Unavailable`, and
    `try_lock_file` on it is `Failed`.
13. Other people's files. Before `start`, the folder holds `notes.txt`,
    `x.request.json`, `7-0123abcd.1.commit.request.json.bak`,
    `7-0123ABCD.1.commit.request.json` (upper case), a directory named
    `8-0123abcd.1.snapshot.request.json`, a symbolic link named
    `9-0123abcd.1.answer.json` to a file outside, and a real dead command's
    `5-0123abcd.1.commit.request.json` with its `5-0123abcd.lock` and a file
    `5-0123abcd.keep` beside them. After `start`, `pending()` and one served round trip
    of a living client: the dead command's request and lock are gone and were never
    handled; every other entry and the link's target are as they were.
14. The folder goes away: while serving, delete `.marrow-backups` with everything in it.
    `pending()` returns nothing and `serving()` is false. `start` again: `Serving`, the
    folder and the lock file exist, a round trip works. A client that was waiting when
    the folder went returns `EditorGone`.
15. `protocol_name`: true for one name of each of the seven shapes; false for an `<id>`
    without the hyphen, seven or nine hexadecimal digits, `<n>` empty, a kind with a
    digit, a trailing `.tmp` on a claimed file, and the empty name.

**Done when** the fifteen pass, and each of these makes one fail: handling a request
without renaming it first (4); skipping the lock check of step 2 (8); not looking for
the three files while waiting (7); deleting a dead command's files by the prefix
`<id>.` instead of by name (13); following a link to the folder (12).

## M3 — The editor serves

**Files:** new `src/editor/shell_live_project.{hpp,cpp}` (in
`marrow_editor_shell_core`); `src/editor/shell_state.hpp` (one member);
`src/editor/shell_main.cpp`; `src/editor/shell_file_paths.cpp`;
`src/editor/shell_preview.cpp`, `src/editor/shell_timeline.cpp` (playback);
`include/marrow/editor/agent_control.hpp`, `include/marrow/editor/agent_dispatch.hpp`,
`src/editor/agent_dispatch.cpp`; `src/editor/agent_dispatch_internal.hpp`,
`src/editor/agent_timeline_keys.cpp`; new `src/tests/live_host.cpp`,
`tools/tests/live_host.py`, `tools/tests/test_marrow_live.py`,
`tools/tests/test_editor_disk_changes.py`; `CMakeLists.txt`.

**Before M2 is merged,** on top of M1, everything that names nothing of `live::` can
be written and run: the refresh function, `person_deciding`, the input time and the
follow rule, `agent_chip`, `record_activity` with the two activity fields, the `editor`
object with `timeline_key_selector_value`, and the host with `live_host.py` and every
script line that does not touch the server (`state`, `text`, `edit`, `undo`, `redo`,
`save`, `reload`, `saveas`, `open`, the view lines). With M2 in: the server in the
state, the tick, the three handlers with `may_save`, the probes, the two places that
resolve a link, `StandInCommand` and the tests.

- **State.** `struct LiveProjectState` in `shell_live_project.hpp`, a member `live` of
  `ShellState`: the `live::Server`, the home wanted at the last tick,
  `std::string not_serving_reason`, a 0.25 s
  accumulator, `double seconds_since_input{kFollowAfterSeconds}` with
  `kFollowAfterSeconds = 3.0`, `bool follow_agent_edits{true}`,
  `std::vector<std::string> saved_from`, `std::string saved_last`, and for M5
  `std::optional<DiskChangePrompt> disk_prompt` and the file signature last seen.
  Declare `DiskChangePrompt` (the file's text when readable, and a message) here; M5
  fills in its use.
- **The person's input.** `void note_person_input(ShellState*)` sets
  `seconds_since_input` to 0; the tick adds its `elapsed_seconds`. The value starts at
  the limit, so an editor nobody has touched yet follows from the first moment. The
  main loop's event callback calls `note_person_input` (below); the host has a line for
  it.
- **The chip.** `AgentChip agent_chip(const ShellState&)` gives the text and the tone
  (`widgets::ChipTone`) of the menu bar's chip, first match:

  | When | Text | Tone |
  | --- | --- | --- |
  | `agent_control.paused` or `terminated`: what makes a command answer `agents_blocked` | `AGENT · BLOCKED` | Warn |
  | The review queue is not empty | `AGENT · <n> TO REVIEW` | Warn |
  | The socket runs (`agent_server->is_running()`) | `AGENT · READY :<port>` | Prim |
  | The editor serves commands | `AGENT · READY` | Prim |
  | Otherwise | `AGENT · OFF` | Neutral |

  M6 draws the chip from this function.
- **`bool person_deciding(const ShellState&)`:** any of `file_path_request`,
  `new_project_form`, `pending_file_application`, `dirty_intent`, `live.disk_prompt`.
- **`void tick_live_project(ShellState* state, double elapsed_seconds)`:** adds
  `elapsed_seconds` to `seconds_since_input`, then
  1. The wanted home: `live::real_project_path(session.project()->source_path)` when a
     project is loaded and `session.project_file_text()` is not empty; else none.
     Recompute when `source_path` changes and every 0.25 s.
  2. The wanted home is not the one of the last tick: `stop()`, and empty `saved_from`
     and `saved_last`. A wanted home and not serving (never started, held by another
     editor, or stopped because its folder went away): every 0.25 s `start()`, keeping
     `why` in `not_serving_reason`.
  3. A gesture (`authoring_gesture_active`), transaction or edit group is open: return.
  4. (M5 puts the file check here.)
  5. Serving: for each of `pending()`, skip a `commit` or `save` while
     `person_deciding`, else `serve` it with the handlers of "What the editor does".
- **Refreshing the shell after an adoption or its reversal**, one function:
  `sync_shell_from_editor_session`; copy `editor_metadata.viewport.onion_skin` and
  `.debug_overlay` into `state->viewport` and `editor_metadata.timeline.frames_per_second`
  into `state->timeline_editor.frames_per_second`;
  `normalize_shell_preview_composition_to_runtime`;
  `apply_current_animation_state_to_preview`; `viewport_ffd::reconcile_selection`;
  `reconcile_constraint_selection`; `reconcile_selection_to_runtime(state->selection, …)`
  and `reconcile_hierarchy_anchor_to_runtime`; reset `viewport_ffd_box_selection` and
  `viewport_box_selection`; `update_project_dirty_state`. Never
  `adopt_session_project_into_shell`, and never `state->viewport.pan_x`, `pan_y` or
  `zoom`.
- **Playback is told to the session.** The Space key (`shell_preview.cpp:241`) and the
  Play button (`shell_timeline.cpp:2686`) flip `state->timeline_playing` and tell the
  session nothing, while every other place that stops playback also calls
  `session.set_playing`. `sync_shell_from_editor_session` copies the session's flag back
  (`shell_core.cpp:271`), so any refresh would start or stop playback against the
  person's last key. Both go through one function that sets the flag in the shell and
  in the session. That is the cause; the commit handler has no line about playback.
  The host's `play on` and `play off` use the same function.
- **Following the view.** After a commit with a `focus`, when
  `live.follow_agent_edits && !state->timeline_playing &&
  live.seconds_since_input >= kFollowAfterSeconds`:
  `set_selected_animation(state, focus.animation, "agent", false, false)` when it is
  another animation, then `scrub_timeline_time(state, focus.time, "agent", false)` when a
  time is given. In every case `status_message` is the label, then
  " · <animation> at <time>" when there is a focus, then " · saved" or " · not saved".
- **`may_save`** as "Whose unsaved work" in the contract defines it, one function used
  by the commit and the save handler.
- **Activity.** `AgentActivityEntry` gains `std::string focus_animation` and
  `std::optional<double> focus_time`. Add
  `static void AgentCommandDispatcher::record_activity(AgentControlState&, AgentActivityEntry)`
  which gives the id, appends, keeps the log's limit and sets `last_result`; the
  internal `append_activity` (`agent_dispatch.cpp:727`) uses it. Every commit that is
  not a `conflict` records one: `op` from the request, category `edit`, `mutating`
  true, `ok`, the status text or the refusal's message.
- **The `editor` object.** Bones and slots from `state->selection.items()`. Keys from
  `state->timeline_editor.selected_keys` through `build_timeline_tracks`,
  `timeline_key_index` and `timeline_key_selector`
  (`timeline_controller.hpp:23,29,62`), printed by a new
  `agent_detail::timeline_key_selector_value(const TimelineKeySelector&)` in
  `agent_timeline_keys.cpp`, the inverse of the parser the `keys` argument uses
  (`agent_handlers_editing.cpp:927`).
- **Probes.** The commit handler calls `state->live.server.probe` (when set) with
  `("adopted", "commit")` after step 4 and `("saved", "commit")` after step 5.
- **`shell_main.cpp`:** call `tick_live_project(&shell_state, delta_time)` once per loop
  iteration, after `delta_time` is computed and before `render_shell_frame`, also when
  no frame is drawn. After the loop, `shell_state.live.server.stop()`. In the loop's
  event callback (`:720`), call `note_person_input(&shell_state)` for
  `SDL_EVENT_KEY_DOWN`, `SDL_EVENT_TEXT_INPUT`, `SDL_EVENT_MOUSE_BUTTON_DOWN`,
  `SDL_EVENT_MOUSE_BUTTON_UP` and `SDL_EVENT_MOUSE_WHEEL`, and for
  `SDL_EVENT_MOUSE_MOTION` only while a button is held (`event.motion.state != 0`), so
  that a long drag counts and a pointer passing over the window does not. Events, not a
  query per frame, so that a script can drive it.
- **Symbolic links.** Where the shell takes a project path to open
  (`shell_main.cpp:674` and the Open branch of `apply_pending_file_action`,
  `shell_file_paths.cpp:848`), replace it by `live::real_project_path(path)` when that
  succeeds; otherwise leave it, so the existing error is shown.
- **The host,** `marrow_live_host <project>`, built only with tests, linking
  `marrow_editor_shell_core`, with the font globals as in
  `shell_lifecycle_tests.cpp:7-12`. It sets `state.project_path`, calls
  `reload_project`, then loops about 250 times a second: run the script lines that
  arrived on stdin (read by a second thread into a queue), call `tick_live_project`,
  sleep. Each script line is answered by one line of JSON on stdout, after it took
  effect. It prints one line when it first serves or cannot.

  | Line | Does |
  | --- | --- |
  | `state` | Prints serving, the reason when not, dirty, undo count and label, redo label, animation, time, playing, `[pan_x, pan_y, zoom]`, selection, the status line, the chip's text, `seconds_since_input`, the last activity entry, the review queue length, whether a disk prompt is up |
  | `input`; `idle <seconds>`; `follow on`, `follow off` | `note_person_input`; sets `seconds_since_input`; sets `follow_agent_edits` |
  | `text` | Prints the project text as a JSON string |
  | `edit <bone> <time> <angle>` | The person's edit: `set_transform` rotate on `idle` through the dispatcher with an `AgentControlState` of its own, then `sync_shell_from_editor_session` |
  | `undo`, `redo`, `save`, `reload` | `undo_project_change`, `redo_project_change`, `save_project_file`, `reload_project` |
  | `saveas <path>`, `open <path>` | `apply_save_as`; `pending_file_application` with `FileAction::Open` and `apply_pending_file_action` |
  | `gesture begin`, `gesture end` | Opens a transaction in a gesture owner as `exercise_transaction_owner` does (`shell_lifecycle_tests.cpp:71`); `cancel_authoring_gestures` |
  | `deciding on`, `deciding off` | Sets and clears `dirty_intent` |
  | `block on`, `block off` | Sets and clears `terminated` and `paused` |
  | `play on`, `play off`; `animation <name>`; `seek <time>`; `select bone <name>`; `select key <bone> <time>` | The view |
  | `on-snapshot <count> edit <bone> <time> <angle>` | At each of the next `count` probes `("handled", "snapshot")`, makes that edit with the time raised by 0.01 each time: the person edits right after the snapshot was taken |
  | `crash <kind> <point>` | `_exit(9)` at that probe: kind `snapshot` or `commit`, point `claimed`, `adopted`, `saved` or `handled` |
  | `wait <ticks>`, `quit` | |

- **`tools/tests/live_host.py`:** `LiveHost(host, project)` starts the host with
  `MARROW_CONFIG_HOME` set to a temporary directory, so that no test writes the
  settings of the person at this machine; `say(line)` returns the parsed answer;
  `state()`, `text()`, `kill()` (SIGKILL) and `close()`. And `StandInCommand(project)`,
  the command's side of "One request" in about 40 lines of Python (`fcntl.flock` on its
  own lock file, publish, wait, withdraw), for the tests of this milestone.
- **`CMakeLists.txt`:** the host target; CTest entries `marrow.live` and
  `marrow.editor_disk_changes` running the two Python files with
  `$<TARGET_FILE:marrow> $<TARGET_FILE:marrow_live_host>`, labels as `marrow.cli`,
  timeout 180. Both files import `CliTestCase` from `test_marrow_cli` and set its
  `MARROW`. `test_editor_disk_changes.py` starts with test 1 below only; M5 fills it.

**Tests** in `test_marrow_live.py`, driving the host with a small Python stand-in for
the command (publish a file, wait for the answer; the real command comes in M4):

1. The host serves: the presence lock is held (a shared `flock` from Python fails), the
   folder exists, `state` says serving.
2. Snapshot: the answer's text equals `text`, also after `edit`; `editor.unsaved`
   follows.
3. Commit into a clean host. The text to commit comes from the command of phase 1: copy
   the project folder, run `marrow set_transform` on the copy, read the copy's file.
   Afterwards the host's file equals it, two backups exist, the host is not dirty, undo
   count is one higher with the label, camera triple and selection as before.
4. Commit into a dirty host: adopted, file unchanged, `saved` null, `editor.unsaved`
   true.
5. A stale base: `conflict`, nothing changed.
6. `gesture begin`: a request stays unclaimed; after `gesture end` it is answered.
   `deciding on`: a snapshot is answered and a commit is not.
7. `block on`: commit `agents_blocked`, snapshot answered.
8. Follow. A host nobody touched, not playing: after a commit with a focus its
   animation and time are the focus. After `input` (the commit follows at once), after
   `idle 10` with `play on`, and after `idle 10` with `follow off`, they stay; each
   time the status line names the edit and says whether it was saved. The tick counts:
   `input`, then `state` a third of a second later shows `seconds_since_input` between
   0.2 and 3. The chip reads `AGENT · READY`; `AGENT · 1 TO REVIEW` after a `save`
   request into a dirty host, and still that after a second one; `AGENT · BLOCKED`
   after `block on`.
9. A commit of text plus a blank line: `version_mismatch`, nothing changed, redo label
   kept.
10. A clean host with a redo entry (`edit`, `save`, `edit`, `undo`, `save`), whose file
    was then overwritten with text that is not a project: the commit answers
    `project_changed_on_disk`; the host's text, undo count and redo label are as before
    and the overwritten file is untouched. (Text that is not a project, so that M5 does
    not change this test: the editor cannot load it.)
11. `saveas`: the old presence lock is free, the new one held.
12. A project opened through a symbolic link is served in the real file's folder.
13. The person takes an agent's edit back. Clean host; commit A: saved. Host `undo`:
    dirty, the file still holds A, a snapshot says `unsaved` true. Commit B from that
    snapshot: `saved` names the file, the file is B's text, the host is clean. Host
    `undo`, then `edit` (the person's own): commit C from there has `saved` null and the
    file is unchanged. Host `undo` twice, back at the remembered text: a `save` request
    writes it and the host is clean.
14. The person's own saved work is not written over. Clean host; commit A: saved. Host
    `edit`, `save`, then `undo` twice: the host is at the text A started from. A commit
    from there has `saved` null, and the file still holds what the person saved.
15. The folder goes away: delete `.marrow-backups` under the serving host. Within a
    second `state` says serving again, the presence lock is held, and a snapshot is
    answered.
16. Playback survives an adoption: `play on`, a commit: `state` says `playing` true.
    `play off`, a commit: `playing` false.

**Done when** the sixteen pass in less than a minute; the shell tests that need no
display stay green
(`ctest --test-dir build -L shell`; do not run `marrow_editor_shell` itself, which opens
a window on the owner's screen); and each of these makes a named test fail: dropping
the base check (5), saving when the host was dirty (4), calling
`adopt_session_project_into_shell` in the refresh (3, by the camera), asking only
`session.dirty()` before saving (13), keeping `saved_from` when the file is no longer
what the last commit wrote (14), following without looking at the input time (8),
flipping `timeline_playing` alone in the function for Space and Play (16). The
lines in the main loop are reached by no test, because `run_headless_smoke` returns
before the loop; window checks W1 to W3 cover them. `marrow.shell_frame_boundary` guards the shape
of that loop: if it objects to the call, place the call where it accepts it.

## M4 — The command takes the live route

**Files:** `src/cli/main.cpp`, `src/cli/commands.cpp`,
`tools/tests/test_marrow_live.py`, `tools/tests/test_marrow_cli.py`.

**Before the host exists** (M3 not merged yet), with M2 in: the file route moved into
its function, `misused_option`, the `unsupported` refusals, `editor.describe` answering
`{"open":false}`, the help text, and the three knowing changes of `test_marrow_cli.py`,
all green under `marrow.cli`. The live route can be written against `live::Client`; its
tests need the host. The file route of M4b can be done in that time as well.

- `run_command` becomes: the refusals; the real path; the writer lock; then up to three
  times `live::Client::connect`. An error of `connect`: `lock_failed`. Not live: today's
  body, unchanged in behaviour, in a function of its own; there `editor.describe`
  answers `{"open":false}`. Live: the steps below. `wait` is `--lock-wait` or 30 s, and
  at least 2 s.
- Live:
  1. `request("snapshot")`. `Busy`: `editor_busy`. `EditorGone`: start over.
     `session.open_text(project_path, text)`; failure is `project_open_failed`.
  2. `editor.describe`: print and finish.
  3. `can_write(line)` and `editor.agents_blocked`: `agents_blocked`.
  4. An edit: the batch as today. Not ok, or a dry run: finish. `project_changed`:
     commit with `text = serialize_project(*session.project())`,
     `label = session.undo_label()`, `op` the command, and `focus` from the batch's
     `changes`: the animation and time of the first of `keys` whose `after` is not null,
     else the name of the first of `animations` whose `after` is not null, else null.
     `Busy`: `editor_busy`. `conflict`: start over. `EditorGone` unclaimed: start over;
     claimed: the comparison with the file of "When one side dies". Another code: fail
     with it and the editor's message. Ok: today's answer with `saved` from the editor,
     plus `editor`. Only `preview_changed`: `no_persistent_change` as today.
  5. `save` without `path`, or with a `path` that is the project file: `request("save")`
     and relay; the result has the shape of today's `save`. With another `path`: as
     today, from the own session.
  6. Everything else (reads, `render`, imports, `export_runtime`): as today on the own
     session.
  Successful results gain `"editor":{"unsaved":…}`.
- A single operation gets the batch label `"Agent: <operation>"`; `run` keeps its own
  or the default.
- `misused_option`: `--lock-wait` is accepted by every command that names a project.
- `redo`: `unsupported`, "marrow has no redo: send the edit again." `agent.*`:
  `unsupported`, "The switch for agents is the person's, in the editor's Agent panel."
  `undo` is refused the same way until M4b, "comes with M4b".
- `commands.cpp`: `editor.describe` in `kCliCommands` (category `inspection`, not
  mutating, an empty object schema). In `kIntroduction` the usage lines gain
  `marrow editor.describe <project.marrow>` and `[--lock-wait <seconds>]` for `render`,
  and the exit-code line and the last two paragraphs become:

  ```
  Exit code: 0 done; 1 refused or failed, and neither the project file nor the project in
    the editor was changed; 2 the command line is wrong and nothing was run.

  Saving: an edit saves the project by itself, and "saved" names the file and a backup of what
    it held before; "saved":null means that nothing was written. With --dry-run it reports
    what would change and writes nothing. Use --dry-run even where a schema lists a dry_run
    argument.
  With the editor open: marrow works on what the editor holds, unsaved changes included,
    and an edit appears there at once as one undo step. "editor" is then in the result. If
    "editor.unsaved" is true the edit is in the editor and not in the file: the person
    saves. marrow editor.describe <project> tells what the person looks at.
  Waiting: up to 30 seconds for another marrow edit of the same project and for a busy
    editor; --lock-wait changes that.
  ```

**Tests.** In `test_marrow_cli.py` only the three knowing changes, and
`editor.describe` where a test lists the command's own words. In
`test_marrow_live.py`, with the real `marrow` against the host:

1. **The contract is the same on both routes.** A subclass of `MarrowCliTests` whose
   `setUp` also starts a host on the copy, loaded for an explicit list of phase 1 tests:
   every one that does not assert on the directory tree, the lock or `.marrow-backups`
   being absent. Start with `test_read_from_a_relative_path`,
   `test_arguments_reach_the_operation`, `test_read_bones_and_keys`,
   `test_edit_saves_the_project`, `test_run_applies_all_commands_or_none`,
   `test_results_of_a_long_batch_are_left_out`,
   `test_keys_move_by_the_whole_delta_or_not_at_all`,
   `test_printed_keys_can_be_passed_back`, `test_unknown_arguments_are_refused`,
   `test_argument_values_are_checked`, `test_preview_state_is_not_persistent`,
   `test_parallel_edits_all_arrive`, `test_dry_run_writes_nothing`. A test left out gets
   one line saying why. After each, the host is not dirty, and where the test edited,
   the host's text equals the file. (Not after a read: the fixture's file is not the
   serializer's text.)
2. Edit with a clean host: exit 0, `saved.backup` is a file, `editor.unsaved` false, the
   host's undo label is `Agent: set_transform`, one undo in the host returns its text to
   the one before.
3. Edit with a dirty host: exit 0, `saved` null, `editor.unsaved` true, the message says
   so, the file's bytes are unchanged, a read by `marrow` shows the new key and the
   person's edit.
4. Person and agent: `on-snapshot 1 edit …`: exit 0, both keys present, the host has two
   more undo entries. `on-snapshot 3 edit …`: exit 1 `project_changed_in_editor`, the
   three edits of the person are there and nothing of the agent.
5. Busy: `gesture begin`, edit with `--lock-wait 0`: exit 1 `editor_busy` after about 2 s;
   after `gesture end` and `wait 5` the host's text is unchanged and the folder holds no
   request. A read waits the same way. Without the option the command waits and goes
   through when the gesture ends.
6. Blocked: edit, `save` and `export_runtime` answer `agents_blocked`, exit 1; a read and
   a dry run work.
7. `save`: clean host, written; dirty host, exit 1 `review_required`, file unchanged,
   review queue length 1, and still 1 after a second `save`. `save path=copy.marrow`
   writes the copy with the person's unsaved edit in it.
8. `editor.describe`: without a host `{"open":false}`; with one, animation, time,
   playing, unsaved and the selection after `select bone` and `select key`; the printed
   key is accepted by `timeline.retime_keyframes --dry-run`.
9. The editor dies. `crash snapshot claimed`: exit 0 by the file route, the edit is in
   the file. `crash commit claimed` and `crash commit adopted`: exit 1 `editor_closed`,
   file unchanged. `crash commit saved` and `crash commit handled` on a clean host: exit
   0, the file holds the edit, `saved.backup` is null. Host killed while the command
   waits behind a gesture: exit 0 by the file route, the edit is in the file.
10. The command dies: behind a gesture, `SIGKILL` the command; after `gesture end` the
    host's text is unchanged and the folder is empty of its files.
11. Eight commands at once against a clean host: all exit 0, all eight keys in the file
    and in the host, eight undo entries.
12. In a sandbox (macOS; skipped where `sandbox-exec` is missing): the command under a
    profile that denies the network and allows writing only in the project's folder
    reads and edits through the host. With this profile the command of phase 1 reads
    and edits (measured):

    ```
    (version 1)(deny default)(allow process*)(allow sysctl-read)(allow mach-lookup)
    (allow file-read*)(allow file-write* (subpath "<project folder>"))
    (allow file-write* (literal "/dev/null"))(deny network*)
    ```
13. `render` (where it can draw) shows the host's unsaved edit: the image differs from
    one drawn before the edit, and the file's bytes are unchanged.
14. Edit, Ctrl+Z, edit again. `marrow set_transform … angle=40` into a clean host:
    saved. Host `undo`; `marrow editor.describe`: `unsaved` true. `marrow set_transform
    … angle=45`: exit 0, `saved.backup` is a file, `editor.unsaved` false, the file
    holds 45. Host `undo`, `marrow save`: exit 0, and the file holds neither.

**Done when** these pass in less than a minute together with all of `marrow.cli`, and
each of these makes a named test fail: writing the file from the command on the live
route (3, by the
bytes); not starting over on `conflict` (4); leaving the request in place when the wait
is over (5, by the edit that lands after `gesture end`); ignoring `agents_blocked` for
`export_runtime` (6).

## M4b — `marrow undo`

**Files:** new `src/cli/undo_store.{hpp,cpp}` (one line in the `marrow` target of
`CMakeLists.txt`), `src/cli/main.cpp`, `src/cli/commands.cpp`,
`tools/tests/test_marrow_cli.py`, `tools/tests/test_marrow_live.py`.

**Before the host exists:** the store, the file route, the help and tests 1 to 7. The
live route is the commit M4 already makes, with another text; tests 8 to 12 need the
host.

"The text" of a command's session is `serialize_project(*session.project())`, on both
routes, so that the same project gives the same token whether it was read from a file
or from an editor. A token is `live::token` (M2). For the store it is taken of the text as
a save would write it (`undo_token`), because a save writes the paths of the rig and the
atlases its own way.

- **The store,** `.marrow-backups/<name>.undo/`, changed only under the writer lock
  (a dry run of `undo` reads it without) and used only when `.marrow-backups` and
  `<name>.undo` are real directories (`live::real_directory`); otherwise nothing is
  kept and `undo` finds nothing. An
  entry is a regular file `<n>.<token>.json` with `<n>` one to nine digits without a
  leading zero and `<token>` as `live::token` prints it; it holds the text an edit
  started from, and `<token>` is of the text the edit ended with. No other name in the
  folder is read or deleted. Written with `write_file_atomically(entry, text, "undo
  entry", project_path)`, so that a private project keeps private copies.
  - `keep(start text, end text)`: list the entries. They are a chain: each ends where
    the next one starts. Delete entries from the newest down until one's token is the
    token of `start text`, or none is left: what is deleted are edits that somebody
    took back or built over by other means, and `undo` must never cross a change
    marrow did not make. Write the new entry with the next number after the highest
    left (1 when none), then delete the oldest beyond 20. A failure here is not a
    failure of the edit, which has taken effect; nothing is reported.
  - `newest()`: the entry with the highest number, or none. `remove(entry)`.
- **Keeping.** In `run_edits`, on both routes: the start text is taken after the
  session is opened and before the batch. When the edit took effect, `keep(start, end)`
  with the session's text after the batch. "Took effect" is: the file route's `save`
  succeeded; the live route's commit was answered ok, saved or not; the editor died
  after the claim and the file equals the committed text. Not for a dry run, an
  unchanged project or a failure. `run` is one entry however many commands it holds.
  `undo` itself keeps nothing.
- **`undo`,** handled before `is_edit` sends it to the batch. It is an edit as far as
  `can_write`, `--dry-run`, `--lock-wait`, the writer lock and `agents_blocked` go. On
  the live route it runs inside the attempt that follows a snapshot, so that a
  `conflict` starts it over from step 1:
  1. `newest()` is none: `nothing_to_undo`, "marrow keeps no edit of this project to
     take back." Its token is not the token of the session's text: `nothing_to_undo`,
     "The project is not as the last marrow edit left it, so nothing is taken back.
     Somebody changed it since: a person in the editor, or another program." The entry
     stays.
  2. `before = agent_detail::all_timeline_keys(*session.runtime_data(), *session.project())`
     (`../editor/agent_dispatch_internal.hpp`, as `main.cpp` already includes
     `../editor/project_lock.hpp`).
     `session.adopt_project_text(entry text, {"Agent: undo"}, /*exact=*/false)`; a
     failure is `project_open_failed`, "The version kept for undo cannot be put back: "
     and the error.
  3. `changes = agent_detail::timeline_changes_value(before, the same after)`. A dry
     run prints the result and ends here; the entry stays.
  4. File route: `save` as `run_edits` does. Live route: the commit of M4 step 4 with
     this text, the label "Agent: undo", `op` "undo" and the focus from `changes`.
  5. When it took effect: `remove(entry)`. Message "Took back the last marrow edit.",
     or "Would take back the last marrow edit; nothing was written." for a dry run.
- **`commands.cpp`:** `undo` in `kCliCommands`: category `edit`, mutating, an empty
  object schema, "Take back the last marrow edit of the project. Works only while the
  project is exactly as that edit left it, so it never takes back what a person did;
  up to 20 edits in a row." `overview_text` prints a name that is both an operation and
  one of `kCliCommands` once, with the command's text. `kIntroduction` gains the usage
  line `marrow undo <project.marrow> [--dry-run] [--lock-wait <seconds>]`, and after
  the paragraph "Saving":

  ```
  Taking back: marrow undo <project> takes back the last marrow edit, and the one before
    it when called again, as long as nobody else changed the project in between.
  ```

**Tests.** In `test_marrow_cli.py`, the file route:

1. Three edits, then `undo` three times: after each the file is byte for byte what it
   was before the edit it took back (after the last: the same project as the fixture,
   as the serializer writes it), `saved.backup` is a file, and `changes` holds the key
   with `before` and `after` exchanged. A fourth `undo`: exit 1 `nothing_to_undo`, the
   file unchanged.
2. `run` with five commands is taken back by one `undo`.
3. `--dry-run`: `changes` as the real one, the file and the store unchanged; the real
   `undo` then works.
4. Another program changed the project: edit, keep a copy of the file, replace the file
   by another version, `undo`: `nothing_to_undo`, the file is the other program's. Put
   the copy back: `undo` works.
5. The chain is dropped: edit A, replace the file, edit B, `undo` (the other program's
   version is back), `undo`: `nothing_to_undo`.
6. Twenty-two edits: twenty `undo` work, the twenty-first answers `nothing_to_undo`,
   and the folder never held more than 20 entries.
7. Safety: with `<name>.undo` a symbolic link to a directory holding a file named like
   an entry, an edit works, that file is still there and `undo` answers
   `nothing_to_undo`. A file `notes.txt` in a real `<name>.undo/` survives edits and
   undos. A dry-run edit, an edit that changed nothing and a refused edit keep nothing.
   `redo` answers `unsupported`.

In `test_marrow_live.py`, with the host:

8. Clean host: edit, edit, `undo`, `undo`. Each `undo`: exit 0, `saved.backup` is a
   file, `editor.unsaved` false, the host's text and the file are what they were before
   that edit, the host's undo count is one higher and its label is "Agent: undo". Host
   `undo` then brings the edit back: the person can undo the agent's undo.
9. The person edited in between: edit, host `edit`, `undo`: exit 1 `nothing_to_undo`,
   host and file unchanged. Host `undo` (the person takes their own edit back), `undo`:
   works.
10. The person already took it back: edit, host `undo`, `undo`: `nothing_to_undo`, the
    host's text and the file unchanged. Host `redo`, `undo`: works. And the agent tries
    again: edit A, edit B, host `undo` (B is gone), edit C, `undo`, `undo`: both work,
    C and then A are taken back, and the host is at the text before A. A third:
    `nothing_to_undo`.
11. An edit that was not saved: host `edit` (unsaved), `marrow set_transform` (`saved`
    null), `undo`: exit 0, `saved` null, `editor.unsaved` true, the host's text is the
    one after the person's edit, the file's bytes never changed.
12. Across the routes: an edit into a clean host, host `quit`, `undo` by the file route
    works. And the other way: an edit by the file route, start a host, `undo` through
    it works. Blocked host: `undo` answers `agents_blocked`, and `--dry-run` works.

**Done when** these pass with `marrow.cli` and `marrow.live` each below a minute (if
`test_marrow_live.py` comes near it, tests 8 to 12 move into a file and a CTest entry
of their own), and each of these makes a named test fail: comparing nothing before putting the text back
(9, 10); keeping the entries when the start does not continue the chain (5); keeping
an entry for the `undo` itself (1, by the fourth call); deleting by the suffix `.json`
instead of by name (7).

## M5 — Changes from outside

**Files:** `src/editor/shell_live_project.{hpp,cpp}`, `src/editor/shell_core.cpp`,
`src/editor/shell_file_paths.cpp`, `src/editor/shell_agent_panel.cpp` (the Approve
button only), `src/tests/live_host.cpp`, `tools/tests/test_editor_disk_changes.py`.

- **The check,** step 4 of the tick, every 0.25 s and always before serving requests,
  unless `person_deciding`: compare the file's size and write time with the signature
  last seen; if they differ read the bytes and remember the signature. Bytes equal
  `session.project_file_text()`, or the file is missing: nothing. Otherwise the file
  changed outside:
  - It does not parse as a project: status line "The project file on disk cannot be
    read; the editor keeps its version". Nothing else; the next check is at the next
    change. The person's Save refuses to replace it unseen, as any other version.
  - The editor is clean: `adopt_project_text(bytes, {"Changes from outside the
    editor"}, false)`, `note_project_file_text(bytes)`, refresh as in M3, status line
    "Loaded changes made outside the editor; undo goes back". When the adoption reports
    no change (the same project, written differently), only note the text and say
    nothing. When it fails (other assets, or it does not build in place):
    `reload_project`. When that fails too, its error is shown and the session stays.
  - The editor is dirty: set `live.disk_prompt`.
- **The prompt,** drawn with the other modals in `draw_file_path_modals`: "The project
  file changed on disk." with **Load from disk** and **Keep mine**. Both call
  `resolve_disk_change(state, choice)`, which reads the file again.
  - Load: `keep_replaced_version` with the person's unsaved state first, because the undo
    history that also holds it ends with the editor; then as the clean case. A backup that
    fails stops only a reload, which undo cannot cross; otherwise the status line says so.
    An Open, New, Reload or Quit that waited for the person's save is dropped and the
    editor stays open.
  - Keep: `detail::keep_replaced_version(path, bytes)` so the file's version is among
    the backups, `note_project_file_text(bytes)`; the editor stays dirty and its next
    Save replaces the file knowingly.
- **Save looks first.** In `save_project_file`, when the target is the session's
  `source_path` and `project_file_text()` is not empty: read the file. It exists and
  differs: do not write; status line "The project file changed on disk"; raise the
  prompt; return false. Otherwise `session.save(path, may_replace)` with a callback that
  reads the file again and allows the replacement only if it is still what was read; a
  refusal is handled the same way. The approval of an agent's `save` goes through the
  same function.
- **The person's Save answers the agent's.** After `save_project_file` wrote a file it
  drops the `SaveProject` reviews whose `target_path` is that file: what they asked for
  has happened. The Approve button calls `save_project_file` from inside its loop over
  the queue and reads `request.id` afterwards (`shell_agent_panel.cpp:122-163`); it has
  to copy the id before the call and leave the loop after it, because the queue has
  changed under it.
- **Host:** `disk load`, `disk keep`, and `save-after-replacing <file>`, which renames
  `<file>` over the project and calls `save_project_file` in the same step, so that no
  tick comes between.

**Tests** (`test_editor_disk_changes.py`; "another program" is the test replacing the
file by rename, as git and editors do, except where it says otherwise):

1. Nothing changed: after a second of ticks, no undo entry, no status line.
2. Clean host, file replaced by an edited version: within a second the host's text has
   the edit, one undo entry "Changes from outside the editor", not dirty, camera,
   animation and time as before. Undo: the old text, dirty.
3. Clean host, file replaced by a hand-formatted version of the same project: no undo
   entry, not dirty.
4. Dirty host, file replaced: prompt up, text unchanged, a commit request waits and a
   snapshot is answered. `disk load`: the file's version, one undo back is the person's
   state. In a second run `disk keep`: the person's state, dirty, a backup holds the
   file's version, `save` then writes.
5. Save over an unseen change, with a dirty host: `save-after-replacing`. Not written,
   prompt up, the file still the other program's.
6. A file written in place and caught half way (truncate, write the first half, let a
   second of ticks pass, write the rest): session unchanged and no prompt in between;
   the complete file is adopted.
7. The file names another skeleton that exists: the host reloads and shows it.
8. The file is deleted: nothing happens; `save` writes it again.
9. `git checkout` of an older version in a temporary repository: as 2.
10. The person's Save answers the agent's: dirty host, a `save` request (review queue
    length 1, chip `AGENT · 1 TO REVIEW`), host `save`: the file is written, the queue
    is empty and the chip reads `AGENT · READY`.

"Clean" and "dirty" here are `session.dirty()`, not `may_save`: an editor in which the
person took an agent's edit back is asked like any other when the file changes under
it. Keeping one's version empties the remembered texts by itself, because the file is
then no longer what an agent's commit wrote.

**Done when** these pass in less than a minute with `marrow.live` still green, and each
of these makes a named test fail: Save without the comparison (5); adopting while
dirty (4); calling `reload_project` in the clean case (2, by the undo entry).

## M6 — The window

**Files:** `src/editor/shell_agent_panel.cpp`, `src/editor/shell_project_panels.cpp`,
`src/editor/shell_main.cpp`.

- **The chip** (`shell_project_panels.cpp:912-940`): text and tone from `agent_chip`
  (M3), so that it no longer reads `OFF` while commands are served. A click on it
  toggles `show_agent_panel`, as the eye button does (`:704`).
- **Edit menu** (`shell_project_panels.cpp:774-787`): the items read "Undo <label>" and
  "Redo <label>" from `session.undo_label()` and `redo_label()`, with a fixed ImGui id
  after `###` so that nothing that finds them by id changes.
- **Agent panel.** Under the status card one line: "Command line: serving this
  project", or "Command line: " and `live.not_serving_reason` ("the project has not
  been saved yet" when there is no home). A button **Block agents** that sets
  `terminated` and `paused`, shown as **Allow agents** when they are set and clearing
  both. A checkbox **Follow agent edits** bound to `live.follow_agent_edits`; it is not
  stored. In the activity list, entries with a `focus_animation` get a small **Show**
  button that calls `set_selected_animation` and `scrub_timeline_time`.
- **Minimized.** `ShellFrameOutcome` says when the window is minimized; the loop then
  calls `SDL_Delay(10)`. Only then: an unacquired surface keeps today's pacing, so the
  1000-attempt limit of `--auto-close` keeps its meaning.

**Done when** the build, `marrow.shell_lifecycle` and the shell smoke tests that need
no display are green (a smoke test that finds Edit > Undo by its text has to follow the
new text), and the [checks in the real window](#checks-in-the-real-window) W1 to W13
give what they say. The Worker does not run those: they open a window. It reports that
M6 is built, and the lead runs them.

## M7 — The manual

**Files:** `docs/root1/cli.md`, `docs/root1/agent-control.md`, `AGENTS.md`,
`docs/agent-notes/validation.md`, `docs/agent-notes/known-limitations.md`,
`.agents/tasks/prd-marrow-runtime.json` if it lists the phases.

- `cli.md`: delete the paragraph "Close the project in the Marrow editor…". Results:
  the exit-code table and the new codes of this plan; `saved` is `null` "when nothing
  was written: the project already was as requested, or the edit went into an editor
  with unsaved changes". Saving: "The editor and git do not take the lock" becomes what
  the editor does now; `--lock-wait` on every command. A new section **With the editor
  open**, short: what the command sees (the editor's state, unsaved included, for
  reads and `render` too); what an edit does there (at once, one undo step, saved or
  not and how to tell, and that an edit is saved again after the person only took an
  agent's edit back); when the person's view follows (the checkbox, nothing playing,
  three seconds without input); `editor.describe` with one example line; grouping edits
  with `run` because the editor keeps 100 undo steps; the switch; that it works from a
  sandbox that can write in the project folder; that an editor built before this phase
  does not take part and the project must be closed in it as before. And a section
  **Taking an edit back** in place of "There is no `undo` here" (`cli.md:96`):
  `marrow undo`, what it takes back and when it refuses (`nothing_to_undo`), that it is
  one more undo step for the person and never a step back in their history, that
  `.marrow-backups/<name>.undo/` holds the 20 texts, and that older versions are in the
  backups as before.
- `agent-control.md`: replace the last bullet of "Security & Safety" by what holds now,
  and add the switch.
- `AGENTS.md`: drop "close the project in the editor before editing it with this".
- `validation.md`: the three new CTest names (`marrow.project_live`, `marrow.live`,
  `marrow.editor_disk_changes`) and what each needs.
- `known-limitations.md`: the risks under [Risks that remain](#risks-that-remain).

**Done when** no document says to close the project first, and a reader of `cli.md` and
`marrow help` alone can tell from a result whether an edit is on disk.

## Final check

`tools/tests/test_marrow_live.py` ends with this sequence against the host, using only
`marrow` commands and host lines. `<copy>` is a fresh copy of `player_idle`.

1. Host: `edit arm_l 0.1 33`. The file is unchanged.
2. `marrow timeline.keys <copy> animation=idle bone=arm_l` shows the key at 0.1.
3. `marrow editor.describe <copy>`: `open` true, `unsaved` true.
4. `marrow set_transform <copy> animation=idle bone=spine channel=rotate time=0.25 angle=40`:
   exit 0, `saved` null, `editor.unsaved` true. Host: both keys, undo label
   `Agent: set_transform`, the file unchanged.
5. Host: `save`. `marrow editor.describe`: `unsaved` false. The file holds both keys.
6. `marrow set_transform … angle=45`: exit 0, `saved.backup` is a file holding the text
   of step 5.
7. Host: `undo`. Its text is the one of step 5 and it is dirty; the file holds 45.
8. `marrow set_transform … angle=47`: exit 0, `saved.backup` is a file, `editor.unsaved`
   false; the file holds 47. (From M4b on: `marrow undo`: exit 0, the file and the host
   hold the text of step 5 again. `marrow undo` once more: exit 0; the edit of step 4
   is taken back, so that only the key of step 1 is left, in the host and in the file.
   A third: exit 1 `nothing_to_undo`.)
9. Host: `quit`. `marrow timeline.keys` reads the file. `marrow set_transform …
   angle=50` works by the file route and leaves no file in `<name>.live/`.

## Checks in the real window

Run by the lead, not by a Worker, with the lead's probe: a private copy of the tree
patched by `probe_patch.py`, which keeps the window from taking the focus, runs script
lines one per frame (`move x y`, `down`, `up`, `key <name> [cmd] [shift]`, `text …`,
`wait <frames>`, `shot <file>`, `size w h`, `pos x y`, `hide`, `show`, `flags <file>`,
`minimize`, `restore`, `quit`) and saves the window's picture. Its events go through `SDL_PushEvent` and so through the loop's event
callback: a `key`, `down` or `text` line is input of the person for the follow rule.
Nothing of the probe goes into the product.

`P` is a fresh copy of `player_idle.marrow` with its files; `M` is `marrow` of the same
build; the editor runs on `P` without `--agent-port` and with `MARROW_CONFIG_HOME` in
a temporary directory.
Positions are window points in the default 1440 × 900 layout: the Clip Duration field
(97, 427), the chip (1385, 11), the Edit menu (123, 12). The viewport is the region x
326 to 1432, y 118 to 620. Buttons inside the Agent panel and the prompt are found from
a picture taken after they appear. `keys` stands for
`M timeline.keys P animation=idle bone=spine`, `describe` for `M editor.describe P`, and
`edit <animation> <time> <angle>` for
`M set_transform P animation=<animation> bone=spine channel=rotate time=<time> angle=<angle>`.
"Rest" is 3.5 seconds in the driving script without a line that is input (frames do not
measure it: the display may run faster than 60 a second); "touch" is `key Escape`, an
input that changes nothing. The fixture's rotate key of `spine` at 0.5 in `idle` is 8.
The Agent panel is closed in W1 and open from the click on the chip in W2 on. A toggle
resets the dock layout, so positions other than the chip's are taken from a fresh
picture after it.

| | Steps | What must be seen |
| --- | --- | --- |
| W1 | The recording of the fault, again. No input since the start. `shot a`; `edit idle 0.5 -60`; `wait 10`; `shot b`; `describe`; `key S cmd`; `wait 30`; `keys`; `key Z cmd`; `wait 10`; `keys`; `describe`; `edit idle 0.5 -30`; `keys` | The chip reads `AGENT · READY` in `a`, where it read `AGENT · OFF` before this phase. The edit: exit 0, `saved.backup` is a file, `editor.unsaved` false. `b` differs from `a` inside the viewport, and left of the chip it names the edit and says "saved". `describe`: `open` true, `idle`, time 0.5. After Cmd+S the key is -60 and the file's bytes are those of after the edit (it was 8 before this phase). After Cmd+Z `keys` says 8, `unsaved` is true and the file still holds -60. The second edit: exit 0, `saved.backup` is a file, `editor.unsaved` false, the file holds -30 |
| W2 | The person at the editor keeps the view. Touch; `shot a`; `edit attack 0.2 15`; `wait 10`; `shot b`; `describe`. Click the chip; `wait 30`; `shot c`; click **Show** in the newest row; `describe` | `describe` after the edit: animation and time as before it. `a` and `b` are equal inside the viewport; left of the chip `b` names the edit and `attack`. `c` shows the Agent panel with a row naming the edit, the line "Command line: serving this project" and the checked box "Follow agent edits". After **Show**: `attack`, time 0.2 |
| W3 | Whoever only watches sees the edit, and playing is not disturbed. Click into the viewport's empty corner (340, 130); rest; `edit idle 0.1 5`; `describe`. Then uncheck **Follow agent edits**; rest; `edit attack 0.3 6`; `describe`; check it again. Then `key Space`; rest; `edit aim 0.1 5`; `describe`; `key Space`; `edit aim 0.2 5`; `describe` | After the rest: `idle`, time 0.1, although the editor was clicked into. Unchecked: still `idle` 0.1. Playing: `playing` true and still `idle`. After the second Space: `playing` false, and it stays false after the edit |
| W4 | A drag holds a command. `move 97 427`; `down`; `move 140 427`; `wait 5`. `edit idle 0.3 7 --lock-wait 0`. Then start `edit idle 0.3 7` in the background; `wait 60`; `up` | The first: exit 1 `editor_busy` after about 2 s, and `keys` has no key at 0.3. The second is still running before `up` and exits 0 within a second after it; `keys` has 7 at 0.3 and `M timeline.describe P animation=idle` has the dragged duration |
| W5 | Typing. Double-click the Clip Duration field; `key A cmd`; `text 1.5`; `edit idle 0.4 9 --lock-wait 0`; then `edit idle 0.4 9` in the background; `key Return`. Then click **Create…**; `text walk`; `edit idle 0.45 10` in the background; `key Return`. Then type into the field again and leave the cursor there; `edit idle 0.5 11` | A field being typed in holds commands: the first edit exits 1 `editor_busy` after about 2 s, the second goes on within a second after Return; the duration is 1.5 and `keys` has 9 at 0.4. The name does the same: after Return both the animation `walk` and the key are there. The last edit arrives by itself about 10 s after the last key, and the typed value is kept |
| W6 | Saving the person's work asks. The editor is unsaved from W5. `M save P`; `shot a`; click **Approve** in the review row of the Agent panel; `wait 30`; `describe`. Then drag the Clip Duration field and release (unsaved again); `M save P`; `key S cmd`; `wait 30`; `shot b`; `describe` | `save`: exit 1 `review_required`, the file's bytes unchanged; in `a` the chip reads `AGENT · 1 TO REVIEW` and the panel shows the request. After **Approve**: `unsaved` false, the file holds the duration 1.5 and the chip reads `AGENT · READY`. The second time the person's own Cmd+S answers the request: in `b` the review row is gone and the chip reads `AGENT · READY`; `unsaved` false |
| W7 | The switch. Click **Block agents**; `edit idle 0.6 3`; `keys`; `shot a`; click **Allow agents**; `edit idle 0.6 3`; `shot b` | Blocked: exit 1 `agents_blocked`, `keys` works, the chip in `a` reads `AGENT · BLOCKED`. Allowed: exit 0, and the chip in `b` reads `AGENT · READY` |
| W8 | The file changes under the editor. Clean editor: replace `P` by the file `saved.backup` of W1 named (by rename); `wait 60`; `describe`; `keys`. Then drag the Clip Duration field and release (unsaved); replace `P` again by another backup; `wait 60`; `shot a`; `edit idle 0.7 1 --lock-wait 0`; click **Keep mine**; `key S cmd`. Once more with **Load from disk**, then `key Z cmd` | Clean: `keys` shows the backup's keys, `unsaved` false, and Edit > Undo names "Changes from outside the editor". Unsaved: `a` shows the prompt; the edit answers `editor_busy`. **Keep mine**: the file's version is among the backups, and after Cmd+S the file holds the editor's duration. **Load from disk**: `keys` shows the file's; after Cmd+Z the dragged duration is back |
| W9 | Minimized. `minimize`; three seconds of `ps -o %cpu= -p <pid>`; time `keys`; `edit idle 0.8 2`; `restore`; `wait 30`; `shot a` | CPU below 5 % (it was 98.9 % before this phase). `keys` answers within 0.15 s; the edit exits 0; `a` shows the key's pose and the edit named left of the chip |
| W10 | Two editors. Start a second probe editor on `P`; `describe`; `edit idle 0.9 4`; open the second's Agent panel; `shot` of both | `describe`: `open` true. The first editor names the edit left of its chip. The second's panel says that another editor has this project, and within a second it has loaded the saved edit: its Edit > Undo names "Changes from outside the editor" |
| W11 | The undo entry is named. After any edit: click Edit; `shot a` | The item reads "Undo Agent: set_transform" |
| W12 | The agent takes its own edit back. `keys`; `edit idle 0.55 21`; `M undo P`; `keys`; click Edit; `shot a`; `key Escape`; `key Z cmd`; `keys`; `M undo P` | `undo`: exit 0, `saved.backup` is a file; `keys` is as before the edit. The Edit item reads "Undo Agent: undo". After Cmd+Z the key at 0.55 is back (the person undid the agent's undo). The last `undo`: exit 1 `nothing_to_undo`, and `keys` still has the key |
| W13 | Covered for three minutes. Put another window over the editor until `flags <file>` says `covered`; leave both alone for 180 s; time `keys` five times; `flags <file>` again | Still `covered`. Each `keys` answers within 0.15 s |

Left for the owner's own eyes: whether the status text is notice enough of an edit that
arrives while they work, whether three seconds is the right rest, and the wording of
the prompt.

## Portability

Only macOS can be run here. What the other systems need is written where it applies;
in one place:

- **Windows.** Shared lock: `LockFileEx` without `LOCKFILE_EXCLUSIVE_LOCK`; the probe
  opens with `OPEN_EXISTING` and `GENERIC_READ`. Lock files are opened with
  `FILE_SHARE_DELETE` (as `project_lock.cpp:33` does) so the command can delete its own.
  A rename that fails because a scanner holds the file is "try again next iteration" for
  the editor and "not yet" for a withdrawing command; only "the file is gone" means that
  the other side won. `marrow.project_live` is the coverage there; the Python tests use
  `fcntl` and `SIGKILL` and are skipped as `test_marrow_cli.py` skips its POSIX cases.
  "A real directory" is `symlink_status(path).type() == file_type::directory`, which a
  symbolic link and a junction are not. The tests that make links are skipped where
  making one needs a privilege.
- **Linux.** `flock` as on macOS. Nothing reads a process id. On a network file system
  without locks every probe fails, and the command takes the file route as today.

## Risks that remain

- An edit that arrives while the person works is announced by the faint status text
  until their next action replaces it, by the undo label and by a row in the Agent
  panel, which is hidden by default. Nothing counts such edits. Whether that is notice
  enough, and whether three seconds is the right rest, is for the owner to judge; the
  window checks only show that they do what the plan says.
- An adoption drops the person's redo steps, as any new edit does. A person who stepped
  back through their history to look loses the way forward when an agent's edit arrives
  in that moment.
- With all 100 undo steps in use, every adoption pushes the oldest one out, also an
  adoption that is taken back because its save was refused.
- `.marrow-backups/` deleted in the instant between the editor's claim of a commit and
  its answer, in an editor with unsaved work: the command says `editor_closed` although
  the edit is in the editor.
- `undo` restores the project text. An edit of the future that also writes another
  file (a rig, an atlas) would not be taken back whole; none does today, because a
  commit is a project text and nothing else.
- An editor that dies in the instant between its save and its answer, while another
  program replaces the file before the command looks: the command says `editor_closed`
  although the edit was on disk for a moment. The version is among the backups.
- A command killed after its request was claimed still lands, as a kill during a save
  of phase 1 does.
- A batch that takes long is likely to find the project changed by a person who keeps
  editing; after three attempts it fails.
- One hundred single commands push the person's older undo steps out.
- Multi-megabyte projects in an unoptimized build: each request costs the editor about
  0.1 s per 2 MB.
- Windows and Linux are untested.

## Progress

- Baseline — done.
- M1 — done.
- M2 — done.
- M3 — done.
- M4 — done.
- M4b — done.
- M5 — done.
- M6 — done.
- M7 — done.
- Final check, and W1 to W12 in the real window — done, on macOS. W13 could not be done as
  written: the display was off, and macOS then calls no window covered. A hidden window
  answered reads in 15 to 49 ms and an edit in 24 ms after 185 s.
- Trials and review after M7 — done. Two agents that had only the manual worked beside a
  person, and a reviewer tried to lose work, to hang and to crash either side. The
  decisions and the contract above say how it works since then. What that changed:
  - Everything waits while the person uses a widget, and one that was left alone is closed.
  - The view stays where it is while the person has unsaved work.
  - There are limits for an editor that hangs, for a lock file that is replaced, for a
    linked `.marrow-backups` and for socket commands whose client gave up.
  - "Load from disk" keeps the person's version among the backups and the editor open.
  - The preview advances by at most 36000 steps (`kMaxPreviewSteps`). One key at a far time
    had stopped the editor for minutes.
  - Replaced runtime data lives until the end of the frame
    (`docs/agent-notes/code-facts.md`). That ends two crashes older than this phase: the
    drop-down of an event key, and "Add IK Constraint".
  - `editor.describe` has `save_waits` and `last_step`.

  What is known to remain is in `docs/agent-notes/known-limitations.md`: L-E33 to L-E37,
  L-I20 and L-I21.
