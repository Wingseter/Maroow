# Git and shared worktrees

Incidents from several agents working in one worktree, and what avoided each.

## Story commit checklist

As practised through the September refactoring. Commits since then carry only the
`Co-Authored-By` trailer.

- Stage **only your own paths**, explicitly named. Once a path is shared with
  another in-flight story, that is not enough -- stage only your own **hunks**
  with `git apply --cached` (see below).
- Every story commit carries **both** trailers, in **one contiguous block with no
  blank line between them**:

  ```
  Co-Authored-By: Claude Opus 5 (1M context) <noreply@anthropic.com>
  Claude-Session: <the session URL>
  ```

  A blank line between them makes git parse only the last, which is how MAR-186
  lost the session trailer the first time. Copy the session value from the parent
  commit: `git log -1 --format='%(trailers)' HEAD`.

  **MAR-186, MAR-187 and MAR-188 each shipped without `Claude-Session:` and each
  needed a follow-up amend.** Three independent agents making the same omission is
  a missing procedure step, not three mistakes -- which is why the convention is
  written here now rather than left to be inferred from `git log`.
- Verify before committing, and re-measure every baseline number **at the commit's
  actual parent**. Numbers do not survive a baseline change; that is the same
  class as a stale line anchor.

## A stale line anchor fails to resolve. A stale RESTORE TARGET resolves perfectly and destroys work.

The team lead instructed an agent to park its edits by restoring three files from
`git show <sha>:<path>`, naming a SHA that was current when the message was
written. **HEAD moved before the message was read.** One of the three files had
just received another story's required review fix, so the restore would have
reverted it -- leaving a clean tree, a passing suite, and two inversions that had
just been made to fail by name silently passing again. It was caught only because
the story that shipped the fix recognised its own committed guard about to fire
against its own change.

- **Never restore from a copy taken before the current HEAD.** Re-derive from
  `git show <current-HEAD>:<path>` **at the moment of restoring**, and `cmp`
  against **that blob** rather than against the copy.
- **Never pin a SHA inside an instruction that will be executed later.** Name the
  file and say "current HEAD".

**"Stage only your own paths" stops working the moment a path is shared.** The
hazard is another agent's uncommitted **hunks inside a file you own**: MAR-187's
landing was about to overwrite ~493 lines of MAR-188's in-progress work in
`src/samples/editor_project_smoke.cpp`, because git stages whole files. The
technique is **`git apply --cached`** -- stage your own *hunks*, landing the change
as a unified diff proven byte-identical to the tree you actually built and ran,
never as a file copy. Use it whenever two stories hold the same path.

## An editing tool's cached file state is a stale restore target

The entry above is about a stale SHA and a stale line anchor. This is the same
class with **no SHA to be suspicious of and no anchor that fails to resolve**,
which is why it is worse than either.

**The mechanism.** An implementer read `src/samples/psd_import_smoke.cpp`, and
some minutes later edited it with an editing tool. The edit's anchor was correct
and unique, the edit reported success -- and the **write-back used the content the
tool had cached at read time**, silently reverting the rewrite another agent had
committed to that file in between. Nothing in the edit was wrong. The base it was
applied to was.

**The detector is free, and it is the reason this was caught at all.** *On an
append-only edit, a non-zero deletion count in `git diff --numstat` is a SIGNAL
TO INVESTIGATE -- never a verdict.* No judgement, no cost, works every time. Run
it after **every** edit to a file another story is touching, and re-read the file
immediately before each edit rather than relying on a read from earlier in the
task. Better still, on a contended file, make the edit through a tool that reads
from disk at write time.

**"Always a bug" is how this entry was first written, and that phrasing is itself
a hazard.** The same number means two opposite things: *I clobbered someone*, and
*someone else is mid-refactor in a file I share*. Only the first wants a repair.
The story that found this hazard then met a **19-deletion** diff against HEAD an
hour later; its post-incident reflex said *I did it again*, and reconstructing
"HEAD + my hunks" would have **destroyed a live refactor** another agent was in
the middle of. The detector fired correctly and the verdict would have been wrong.

**A free detector with a confident verdict attached becomes a reflex, and a reflex
fires on the false positives too.** So the disambiguator is part of the rule, not
an optional follow-up: **read the deleted lines and establish whether they are
yours** before repairing anything. Deletions that are your own text, or that
replace a construct you can see the other story rewriting, are theirs to keep --
`git log -1 --format=%s` and a glance at the surrounding hunk answer it in
seconds.

**A red run is evidence only once the TREE is known to be what you think it is** --
not merely once the build is sound. This is the sharpening the incident forced.
The clobber made another story's case fail *before* the implementer's own code
ran, and it was nearly filed as a broken tip. The build was sound; the tree was
wrong. The same story then hit the identical symptom from a **second** cause an
hour later (below), and the correct diagnosis differed both times.

**The repair trap, which is the subtle half.** The instinct is to rebuild the file
as `HEAD + my hunks`. That is wrong whenever the other agent has **staged** work:
it discards their staged content a second time, by a different route, and the
first repair attempt here did exactly that. **The correct base for a shared file
is `git show :<path>` -- the INDEX, not HEAD.** Verify afterwards that the result
is a pure insertion: every hunk in the `@@ -N,0 +M,K @@` form and zero deletions.

*Rule: on a contended file, re-read immediately before editing, `git diff --numstat`
immediately after, and repair from the index rather than from HEAD.*

**The family, and what caught every member of it.** MAR-190 hit four distinct
routes to *a green or red run that describes a tree you are not looking at*: an
editing tool's cached write-back, `git archive`'s commit-time mtimes, a tree
assembled from two reads of "HEAD", and a regenerated file left stale when its
anchor stopped resolving (build and suite both **green on a file 132 lines behind
HEAD**). **Every one was caught by an assertion about the TREE, not about the
product** -- a deletion count, an mtime, a pristine rebuild of the same SHA, a
`deletions vs HEAD` check. None of the product's own assertions could see any of
them, because from the suite's point of view nothing was wrong. Budget a cheap
tree-assertion beside every verification run; the product's assertions cannot
cover this class even in principle.

## `git archive | tar -x` restores commit-time mtimes, so an existing build tests stale code

Measured in MAR-190 immediately after the entry above, from the identical
symptom -- another story's case failing before this story's code ran -- and with a
completely different cause, which is why both are recorded rather than one.

An isolated verification tree is refreshed with `rm -rf tree && git archive HEAD |
tar -x`. **`git archive` stamps each file with the commit's timestamp**, not the
current time. Against a build directory whose objects were compiled minutes ago,
those sources are *older* than their own `.o` files, `make` considers them up to
date, and the binary keeps linking the **previous tip's** object files. The suite
then reports failures belonging to code that is no longer in the tree, with the
sources on disk provably correct -- and a pristine build of the same commit passes,
which is the measurement that separates this from a genuine regression.

Measured: source `22:04:48`, its object `22:16:53`, no recompilation, a red case
that a fresh build of the same SHA ran green.

- **`touch` the tree after extracting it**, or delete the objects **scoped**:
  `find "<build>/CMakeFiles" -name '*.o' -delete`. The unscoped
  `find <build> -name '*.o' -delete` also deletes vendored SDL3's objects,
  `libSDL3.a` is re-created incrementally at 96 bytes, and the link then fails
  with the story's sources untouched.
- **When a case outside your story fails, build the same SHA pristine before
  reporting anything.** It costs one build and it is the difference between "the
  tip is broken" and "my build directory is lying to me".

**The nastiest part is that the extraction is the thing people do to be safe.**
`git archive` into a scratch tree is the standard way to verify a story in
isolation, and it is sound -- but **only while the build directory is fresh too**,
and neither half of that is obvious from either half. A reviewer who extracts into
a *new* build directory every time is immune by luck rather than by design; the
moment a build directory is reused across two extractions, the guarantee is gone
and nothing announces it.

**A third route to the same place, measured in the same task: a tree assembled
from two reads of "HEAD".** Regenerating one file from current HEAD while the rest
of the tree came from an earlier extraction produced a tree whose *case* expected a
message its *production code* did not yet emit -- a red run attributable to **no
commit that exists**, and one whose first symptom (every concurrent run failing)
pointed at a race that was not there. A single run reproduced it, which is what
broke the wrong hypothesis. Capture the SHA **once**, with
`SHA="$(git rev-parse HEAD)"`, and derive the tree and every regenerated file from
that one value.

## A tree assembled from two reads of "HEAD" belongs to no commit that exists

The two entries above describe a tree that is **some** real commit -- an older one.
This one describes a tree that is **none of them**, which is worse, because every
instinct that says *"work out which commit this is"* fails.

Measured in MAR-190. An isolated verification tree was refreshed from
`git archive HEAD`, and one file inside it was separately regenerated from
`git show HEAD:<path>` a few minutes later. Another story committed in between. The
result was a tree whose **case** expected a rejection message the newer commit
introduced, and whose **production code** still emitted the older one -- a red run
that no commit in the repository would ever produce, and that no amount of asking
"is the tip broken?" could explain.

**The symptom pointed away from the cause, and one measurement redirected it.**
The first observation was *eight concurrent runs, eight failures*, which reads
unmistakably as a race. What settled it was that **a single run reproduced it**.
That discriminator belongs beside the one in the entry above:

- a fresh build of the same SHA passes and the incremental one fails -> **stale objects**;
- a single run reproduces what looked like a concurrency failure -> **not a race**;
  suspect the tree before the timing.

*Rule: capture the SHA ONCE -- `SHA="$(git rev-parse HEAD)"` -- and derive the tree
and every regenerated file from that one value. In a worktree with other agents in
it, "HEAD" is not a constant, and two reads of it minutes apart are two different
trees.*

## `git apply --cached` is necessary and NOT sufficient: `git commit --only` re-stages from the worktree

**The sharpest form first: the index check passed, and only the COMMIT check caught
it.** A verified index is not a verified commit.

This chain has had this incident **four times** and every previous post-mortem
concluded *"stage hunks, not files"* and stopped. That advice is right and it is
insufficient, and the gap between it and the damage is this entry.

**The mechanism.** MAR-190 hunk-staged a shared `AGENTS.md`: constructed
HEAD-plus-its-own-blocks, applied it with `git apply --cached`, verified the index
held **zero** of the other story's markers, and ran a **planted-marker control**
proving that verification could see one. All correct. It then committed with
`git commit --only -- <paths>`.

**`--only` commits the named paths from the WORKING TREE, not the index.** It
silently re-staged the shared file and swept in ~800 lines of another story's
uncommitted work, including a Project State sentence that was not yet true. The
commit was 5893 insertions / 108 deletions where the staged content was 224.

**The full trap list, because `--only` is not the only spelling:**

- `git commit --only -- <paths>`
- `git commit -i` / `--include`
- `git commit <path>` (the bare pathspec form)

All three re-stage from the worktree and discard `git apply --cached`.

- **After hunk-staging a shared file, commit from the INDEX**: bare `git commit`,
  or `git commit --amend` with **no pathspec**.
- **Verify the COMMIT, not the index.** `git show HEAD:<path> | grep -c <the other
  story's marker>` -- and run that check against a planted marker first, so a zero
  is known to be capable of being non-zero.

**The repair, which must not re-enter the trap.** Fix it by writing the intended
content to a blob and moving only that index entry, then amending from the index:

```
blob=$(git hash-object -w <constructed-file>)
git update-index --cacheinfo "100644,$blob,<path>"
git commit --amend --no-edit          # no pathspec: uses the index
```

Re-staging the file to fix a bad stage is how the second occurrence happens.

*Rule, and it generalises past git: **verify the artefact, not the intermediate.**
Every step upstream of the artefact can be correct and verified, and the artefact
still wrong, if the last step reads from somewhere else.*

**The same substitution recurred within the hour, from the agent that had just
learned it -- which is why this entry states the general form and not only the git
mechanics.** Committing a one-row PRD status flip, MAR-190 re-parsed the file and
reported the project's invariant held: *"zero `done` rows without a
`completedAt`."* It measured the **worktree**. Against **HEAD -- the artefact it
had just produced -- there were two**, `MAR-157` and `MAR-188`, whose date fixes
were sitting uncommitted in a parallel story's working copy. The commit itself was
correct and staging only its own hunk was right; the *claim about it* was measured
against the wrong tree.

**A stated invariant that does not hold is worse than no claim, because someone
will trust it.** When you assert a property of a commit, read it out of the commit:
`git show <sha>:<path>`, never the file on disk. **Index, worktree, staged patch,
build directory -- all intermediates, all the same sentence.** Naming only one of
them is how the rule gets learned and then missed.

**Why the two instances were caught by different means, which is the part that
does not reduce to trying harder.** The first was caught by a control the author
had built; the second was caught by a REVIEWER. **A control only catches the error
you anticipated well enough to build a control for** -- so the residual after every
control you can think of is not shrinkable by diligence. It shrinks only when
someone with different assumptions looks. That is the argument for review as a
mechanism rather than a courtesy, and it is why two people found things in each
other's work here that neither found alone.

## Two agents share one scratchpad, and a restore is only verified by an absolute path

Both were measured in MAR-188's Task 0 and both silently produce a *confident wrong
answer* rather than an error.

**The session scratchpad is shared across every agent in the session.** MAR-188's
implementer extracted an isolated tree into `<scratchpad>/t188` and found it
already populated: the planner agent had used the same path and left a `build/`
directory and its own probe sources there. `git archive HEAD | tar -x` **overlays**
rather than replaces, so the extraction landed on top of another agent's build
output. A tree seeded that way can compile against stale objects and report either
colour wrongly.

**Name the directory after your own agent or task, never after the story.** Every
agent working a story reaches for the story's own number, which is exactly why
they collide. If a directory you did not create is already there, discard it --
`rm -rf` and re-extract -- rather than trusting it.

The same reasoning applies to the shared worktree itself: while a review is live it
mutates and restores tracked files continuously (MAR-188 watched
` M src/editor/safe_fix.cpp` appear and vanish twice). A build tree seeded from
`git archive HEAD` and overlaid with **only your own story's files** is immune to
that, and is what MAR-188 used for every one of its verification builds.

**A restore is only verified if the `cmp` names an ABSOLUTE path.** MAR-188 neutered
four assertions, ran a probe, restored them, and got `cmp ... IDENTICAL`. The
restore had in fact written into the *build tree*, because an earlier `cd` in the
same shell command was still in effect, and the `cmp` then compared the baseline
against the copy it had just made. The assertions stayed neutered for two more
inversions, which is what made their attribution wrong -- and the wrongness was
only visible because a later inversion blamed the wrong case.

Relative paths in a restore step follow whatever `cd` ran earlier in the same
command. Use absolute paths for the file, the baseline and the `cmp`, and prefer a
script over an inline shell sequence: MAR-188's `invert.py` used absolute paths
throughout and every one of its twenty restores is trustworthy for that reason
alone.

**And the absolute path is only half of it: a `cmp` whose FAILURE is silent is not
a verification.** MAR-191's planner found the third instance of this family in
`tools/inversion/invert.sh` while MAR-189 was using the harness. The construct was

```
cmp -s "$copy" "${root}/${file}" && echo "  restore verified by cmp"
```

in a script with `set -uo pipefail` and **no `-e`**, with `rebuild.sh` running
last -- so a failed restore printed no verdict of its own and returned
`rebuild.sh`'s status. **Exit 2 is also what a clean "the mutation did not
compile, tree restored" abort returns**, so the two were indistinguishable, and
the tree that the *next* inversion ran against was not the tree anyone believed
it was. That is worse than the two call-site bugs fixed at `23b326e`: those made
a restore skip recompilation; this one **attributes a failure to innocent code**.

MAR-189 fixed it as GUARD 3 and demonstrated it in both shapes, on a throwaway
subject outside the source tree, because *"the code is present"* is not the check:

| Restore failure | Old script | With guard 3 |
| --- | --- | --- |
| `cp` cannot write (read-only target) | `cp`'s own stderr, **no verdict**, exit 2, mutation left in the tree | `RESTORE FAILED` naming both absolute paths, **exit 4** |
| `cp` **succeeds** and the file still differs (target is a symlink to `/dev/null`) | **nothing at all**, exit 2 | `RESTORE FAILED`, **exit 4** |

The second row is the one that matters, because it is the shape with no `cp`
error to notice. *Rule: any check whose whole job is to catch a rare failure must
be shown failing before it is trusted -- and a check written as `cond && echo`
cannot fail, it can only go quiet.* This is the same argument as *"a case green
before the implementation exists is a witness, not a gate"* and *"a zero is
evidence only once the pattern matches a known-present instance"*, applied to a
shell conditional.

**The independent check that saves you meanwhile**, and the one that retrospectively
validated all sixteen of MAR-189's restores: `invert.sh`'s **guard 2** re-runs the
baseline `cmp` before every mutation, so a restore that failed makes the *next*
inversion abort with `stale baseline`. A chain of inversions that all ran is a
chain whose restores all succeeded -- except the last one, which needs its own
`cmp` against `git show <current-HEAD>:<path>`, re-derived at the moment of
comparing rather than from any earlier copy.

## A pattern-based filter over another agent's live code is worth exactly as much as the check you run after it

MAR-189's implementer used a pattern-based cutter to reconstruct hunks around a
collaborator's code. It failed **three times in one story**: a `\n}\n` matched
early inside a neighbouring function body; a `namespace` block boundary shifted;
and the block's shape changed because MAR-190 adopted the `ScratchRoot` guard.
**Every one was caught by the check that ran after it — none by the script's own
success report.**

The aggravating condition is worth stating plainly: the third failure was
triggered by a **legitimate** change in the other agent's code. The cutter breaks
when your collaborator does something correct, which is why *"it worked last
time"* carries no information on a contended file. Re-read the file immediately
before each edit rather than relying on a read from earlier in the task, and
prefer an edit that matches an exact string and **refuses** when the match count
is not what you expect. MAR-191 anchored every documentation edit that way; the
guard earned its place immediately, refusing a basis-list edit whose anchor
turned out to wrap between `MAR-167` and `Synchronized`.
