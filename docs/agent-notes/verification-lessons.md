# Verification lessons

How a check can report success, or failure, without having measured anything.
"This chain" is the MAR-154–191 series of stories; an "inversion" is a deliberate
defect applied to confirm that a named test goes red (`tools/inversion/`).

## Methodology hazards worth recording -- the comparison itself can lie

**This section generalises past MAR-183.** Sixteen stories in this chain have
scrutinised the *code under test* while treating the **comparison mechanics** as
trustworthy. An inversion result is not a claim about code; it is a claim about a
**comparison** -- "this case, built from this source, produced this message." Any
link in that chain can break without the code being wrong, and when one does the
result is a confident, false, and completely plausible-looking claim. Three
distinct instances were found here, two of them near-misses caught only by luck.
**H4 was added later**, by the review pass that read this section. It is H3's
sibling, not a restatement of it. **H3 is historical**: a recovery or rewrite
silently thinned a case that *was* once falsifiable, so its remedy is to re-run
every inversion after any recovery. **H4 is authorial**: the assertion was
**never** falsifiable and no recovery was involved, so its remedy is to trace
which writes actually survive to the assertion point. Both rest on the same
principle -- a passing case is no evidence that it detects anything.

**H1 -- a `cp` restore that does not rebuild.** Restoring an inverted source file
with `cp` can leave the restored file and its stale object sharing the **same
second** in their mtimes, in which case `make` does **not** rebuild and the next
run silently exercises the *inverted* binary. This bit once:
`marrow_preference_tests` reported two failures against a pristine source tree,
and C23 assertion 3 failed for the same reason. Every "the inversion bit" claim
across this whole chain rests on the restore actually rebuilding.
**MAR-184 found that `touch` is not sufficient, and that the failure is not
one-directional.** `touch` sets the source's mtime to *now*, and the object
written by the immediately preceding build is also from *now*; at one-second
granularity the object is not older than the source, so an automated loop that
restores, `touch`es, rebuilds, then mutates, `touch`es and rebuilds skips builds
anyway. Nine of sixteen inversions read as "did not bite" from this alone.

**Both directions are reachable, and the difference matters.** If the *mutation*
build is skipped, the stale object is the pristine one and the run is a false
**pass** -- a missed inversion. But if the *restore* build is skipped, the stale
object is the **mutated** one, and the next inversion in a **different**
translation unit compiles and links cleanly against it; its failure is then
attributed to the wrong mutation. That is a false **positive**, from a single
skipped build. MAR-184's mutations spanned four translation units, so this was
reachable rather than hypothetical. Do **not** reason that a stale binary can
only cost you a missed inversion -- under that belief, skipping the deletion when
you are in a hurry looks free, and it is not.

*Rule: do not rely on mtime. **Delete the object file before every verification
build** (`rm -f build/CMakeFiles/<target>.dir/<path>.o`), which removes the
comparison from the question entirely; `touch` is sufficient for a single
interactive restore and is **not** sufficient in an automated loop. Run final
verification against a from-scratch `rm -rf build`. What makes an inversion table
trustworthy is not any asymmetry argument but **H2** -- comparing each message
with `cmp` against an independently recorded first-run text. See the MAR-184
section for the nine-false-negative worked example.*

**H2 -- a hand-sliced reference line.** Comparing a measured message against a
recorded one with `sed -n '3p'` pulled the **wrong line** out of the reference
file and printed `DIFFERS` for a message that was in fact byte-identical. Caught
only because the diff output was visibly nonsense; had the off-by-one landed on a
*similar* line it would have passed unnoticed in either direction.
*Rule: compare with `cmp`/`diff` against a whole recorded string. Never
hand-slice line numbers out of a reference file, and never eyeball a
byte-identity claim.*

**H3 -- a recovered case can be thinner than the one the inversion was run
against.** After test code was lost and rebuilt, the recovered cases **passed**
-- but passing is not evidence, because *a thinned case passes too.* The property
destroyed by the loss was **falsifiability**, and falsifiability is invisible to a
passing run. Confirming C20/C24/C25 green after recovery proved nothing about
whether they still detect anything.
*Rule: after any recovery, restoration or rewrite of test code, **re-demonstrate
falsifiability** -- re-run the inversions against the recovered tree. Do not
substitute a green run for it.*

**H4 -- an assertion can be VACUOUS at the point it runs.** C25 assertion 4 read
three pieces of state after clicking a disabled entry (`dirty_intent`,
`pending_file_application`, `project_path`) and **none of them could have been
set on that click**, on a clean session, no matter what the menu did: the arm is
created and consumed inside the same `render_frame`, and the failed open returns
before it assigns the path. The case passed, the inversion table listed it, and
the property it named -- AC4's "visible but *disabled*" half -- had **no failing
detector anywhere**. Its author reasoned about what *should* be observable
instead of tracing what actually survives the frame.
*Rule: an assertion earns its place by FAILING under the mutation it names. Run
that mutation. Reading state that a passing run leaves at its default is not
evidence -- trace which writes survive to the assertion point, and assert on
those. The reusable shape to watch for, which H3 has nothing to say about: state
ARMED and CONSUMED inside a single `render_frame`, leaving every later reader at
a default it would have held anyway.*

**What was actually done here.** Every inversion restore in this story is followed
by `touch`. The final verification ran against a from-scratch rebuild. Two
inversion results (I7b, I6b) were re-run after H1 was found, and the three
headline inversions (I1, I2a, I2b) were re-verified against the clean build with
identical messages. After H3, **every** inversion originally run against the three
rebuilt cases (C20, C24, C25) was re-run against the committed tree: I6 -> C20;
I9, I10, I3 and the live-vector variant -> C25; the failed-save, fresh-preferences
and transaction variants -> C24. Five reproduced byte-identically (verified with
`cmp`, per H2), one reproduced its first detector with the second stated as
unchanged-by-inference only, and the live-vector variant **again did not
reproduce** -- reported as a second non-reproduction rather than converted into a
convenient bite. C21/C22/C23 were never exposed to H3: they were restored from a
byte-exact file copy rather than rewritten.

## A historical sentence carries its own anchor, and correcting it is a falsification

**A present-tense claim may be corrected; a historical measurement must not.**
The criterion for "historical" is wider than a date. A sentence is anchored, and
must be left alone, when it is bound by **a heading, a date, or a narrated
event** — and the third is the one that gets missed, because it looks
present-tense.

Two measured instances, in two different documents:

- `docs/root1/discription.md:59-60` open *"MAR-182는 2026-08-30에 … 완료했다"* and
  then state *"64-operation Agent/MCP surface는 모두 그대로다"*. The **date**
  anchors them. The registry has grown since; overwriting the 64 with today's
  total would make the sentence claim MAR-182 shipped against it, which is false.
- `AGENTS.md:500` — *"250 objects and 22/22"* — sits inside a **durable** entry,
  narrating MAR-186's review incident. `ctest` is **23** today. The **narrated
  event** anchors it; the number is correct for the moment it describes.

MAR-191 met the same shape a third time and nearly got it wrong from its own
plan. Its Task 5 table ordered three `64` sites overwritten to `66`, and all
three were consequences attributed to MAR-177, MAR-178 and MAR-179:

> MAR-178이 … 올렸다. 그래서 registry는 이제 정확히 64 ops다.

**MAR-185** raised the registry to 66. Overwriting would have traded a true stale
sentence for a false current one.

**The repair for an anchored sentence is to extend the narration, not to edit the
numeral**: put the historical clause in the past tense and append what happened
next. Every attribution stays true and the endpoint becomes current. Where even
that is too invasive, append a parenthetical and leave the original untouched.

**The corollary for gates.** A gate that asserts a stale string has *disappeared*
encodes the assumption that every instance was correctable, and that assumption
is false wherever a historical instance exists. MAR-191's X2 pre-registered
*"all six patterns return zero"* and **could not reach it** without either
falsifying history or rewording prose purely to defeat a string search — the
second being the self-satisfying shape, where the gate is satisfied by editing
the thing it searches rather than by fixing anything. It was recorded as
**falsified**, and replaced by a **derived** check
(`tools/docs/check_registry_claims.py`): present-tense totals must equal a count
**computed from `src/editor/agent_dispatch.cpp`**, never a literal, while
historical totals are pinned by anchor and count. Its proof is the inversion that
adds a 67th operation to the registry and reddens the gate **with no document
touched** — which a hardcoded `66` could never do.

**That gate reddened on this very entry**, because the paragraph above quotes the
stale sentence it is about. A gate over prose *claims* must not read quoted
*examples*, so it now skips fenced code and blockquotes — and the quotation above
is a blockquote for that reason. The cost was measured rather than assumed: a
genuine stale claim written inside a blockquote is now **invisible** to it. That
is the right trade for a repository whose methodology section exists to quote
stale claims, and it is recorded here so the next person knows the blind spot is
deliberate.

## `grep -c` counts lines, not occurrences — and a count without its scope is not a measurement

`grep -c` reports **matching lines**. A second occurrence on an already-matching
line is invisible. Measured instance: `64 ops` in
`docs/root1/editing-gap-analysis.md` was **2 lines but 3 occurrences**, so a gate
phrased over `grep -c` would have reported success while an occurrence survived.
Use `grep -o … | wc -l` wherever the expectation is a number.

**A zero is exempt** — no matching line means no occurrence — so this only
threatens **non-zero** expectations. MAR-191 swept the repo's existing gates and
found **none affected**: the `[ OK ]` census measures 437 lines and 437
occurrences; the registry census `^    {"` is line-anchored and immune by
construction; and the remaining stated expectations are zeros. The hazard is
real, the repo is clean today, and both halves of that sentence needed measuring.

**State the scope beside every count.** The same pattern `64 ops` measures **3
occurrences** across the four documents MAR-191 targeted and **13** across the
whole repository. Neither number is wrong; a number reported without its scope
is, and two people comparing scopeless counts will conclude one of them is
mistaken.

## A document has two kinds of sentence, and only one of them may be corrected

The validation records mix two kinds of claim, and the sweep that
updates one must not touch the other:

- a **present-tense claim** — "this is how you validate the repo", "the registry
  is 66" — which is about the tree as it stands and is simply *wrong* once it
  drifts. `validation.md` is entirely this kind;
- a **historical measurement** — "`marrow_agent_dispatch_smoke` prints 408
  `[ OK ]` cases against 64 operations" — which is a per-story record of what was
  observed **at that story's own commit**. Every `history/MAR-NNN.md` file
  is this kind.

**Correcting the second kind falsifies the record.** MAR-185's 64→66 sweep
updated the C++ and the Python and missed prose in two places; MAR-187 was told
to fix both and fixed only the first, because the second is MAR-183's accurate
measurement of its own run. The right repair for a historical line that has
become confusing is to make its anchoring **explicit** — name the commit, and put
today's value beside it — never to overwrite the number.

**Two agents reached this independently, and both landed on the same repair**,
which is why it is a rule here rather than a judgement call in one story's table.
MAR-186's own Tip row reads *"`68720d9` **at Task 0** … It was amended once more
during implementation and MAR-185's final SHA is `711231c`"* — the measurement
kept, the anchoring made explicit, today's value named beside it. MAR-187 applied
that identical shape to MAR-183's 408 without having seen it. MAR-185's D25 had already noticed the same shape from a third direction when
it recorded that its anchor checker's *"remaining flags are all correctly
historical."*

**The missing half, and it is the half that makes the rule safe.** "Do not edit a
historical measurement" has a consequence nobody had stated: **a lesson recorded
only inside story sections can never be generalised in place.** It accumulates as
instances — each one individually unmaintainable, because none may be edited —
and the *n*th instance then reads as a fresh measurement rather than as a
recurrence. Measured while planning MAR-190, on the rule *"a 'no hits' result is
evidence only once the command is known to have run"*: it had been recorded
**twice** inside `## MAR-186` and `## MAR-187` and referenced once as a
parenthetical, and was therefore durable **zero** times. A third instance arrived
with a different cause (a malformed BRE interval rather than zsh glob expansion)
and was nearly read as a new finding instead of the recurrence it was. The
general form now lives at *"A zero result is evidence only once the pattern is
known to match something"*, in this file, where it can be widened without
falsifying anything.

So the two halves work only together. The first without the second quietly
guarantees that recurring lessons stay invisible, since the only places they are
written are the only places that may not be touched.

*Rule, both halves: before "fixing" a number in these notes, decide which kind of
sentence it is — if it sits in a `history/` file it is almost certainly a
measurement, and the edit you want is a clarifying parenthetical, not a new value.
**And when you notice a second instance of the same lesson in a second story
section, lift its general form to this file or `code-facts.md`,
citing both instances.** Leave the originals untouched: the durable entry is the
maintainable one, and the story sections stay the record of what each story
actually saw.*

## A correction relayed from conversation is not a correction to the document

**How a wrong claim enters a document nobody ever measured against the code.** A
reviewer and a lead discuss a case, the lead relays "entry X says Y, narrow it",
and the implementer applies it — to text that does not exist, or that already
says the right thing. Nothing in that chain ever ran `grep`.

Measured instance: MAR-187 was asked to narrow a durable entry called **`F-4`**
whose characterisation of `std::sort` was said to be over-broad.
`grep -rn "F-4"` over `AGENTS.md`, `docs/superpowers/` and the sources resolves
to **exactly one hit: the MAR-187 errors-table row recording this finding.** (That
is worth stating, because a future reader will run that grep, see a hit, and
needs to know it is this record and not the entry being described.) No text
anywhere makes the claim being corrected — while the
record already states the sort's real detectors correctly (MAR-186's I3: deleting
the sort is caught by **G1**, with G9(c) independent). Two further claims in the
same message — that MAR-187 had added an eighth `DiagnosticOverlayFamily` value,
and that `safe_fix.hpp` carried `OverlayRecordKey` — were also inferences from a
diffstat and a summary, and `diff` and `grep -c` refuted both. Applying the first
would have put a phantom eighth identity into G1 and broken a passing assertion.

This is MAR-185's **D24** in a new setting: *a pattern entry whose own examples
cannot be verified is the very failure it describes.* D24's own first draft was
dropped for citing an "R1" that MAR-185 never had.

**A corollary about the evidence itself, which cost this entry two rewrites:
an entry that cites a search as its evidence becomes part of that search's
results.** The line above wanted to read *"`grep -rn "F-4"` returns nothing"* —
and writing that sentence into `AGENTS.md` is what made the grep return
something. Anyone verifying the entry would run the command, see a hit, and
conclude the entry was wrong. The fix is to say *what* the hits are, not how
many there should be. The same trap catches any document that quotes a symbol
name, an error string or a magic number as proof of its absence.

**And the constructive half, which is the part that scales.** "Check
everything" does not: nothing in this chain has the budget for it. What actually
made four wrong premises cost minutes rather than an investigation is that each
one **named a checkable artefact** — an entry id, a diffstat line, an enum
value, a prose string. A claim phrased that way is self-checking: refuting it is
one command. A claim phrased as "the sort keeps the payload stable" or "the
assert protects the list" is not, and those are the ones that survive unexamined
for several stories. So the obligation runs both ways — resolve the claims you
receive, and phrase the claims you issue so that resolving them is cheap.

*Rule: a correction names an artefact, so resolve it in the artefact before
applying it — `grep` the identifier, `diff` the construct. A correction whose
referent does not resolve is a finding to report, not an instruction to follow;
and refusing it is cheaper than the assertion it would have broken. When you
record such a finding, remember that your record joins the corpus it cites.*

## A gate that passes on unchanged code, and its mirror

Two defect classes, and a story is exposed to both. They are recorded here rather
than inside the story that named them, because the whole point is that the next
person checks **both directions** before writing a case.

| Direction | Symptom | How it is found |
| --- | --- | --- |
| **Fails on correct code** | Red before *and* after a correct implementation | Watch it fail, then watch it pass. It gets investigated, because red demands attention |
| **Passes on unchanged code** | Green before the implementation exists | **Only** by running the case against the pristine tree first, or by an inversion. Nothing else surfaces it |

**The second is the more dangerous, precisely because it is quiet.** A failing gate
gets investigated; a passing one does not. A red case is a question; a green case
is an answer nobody asked for.

MAR-186 hit the first (its D2, and an incoming three-vs-four parser-rule error).
MAR-188 hit the second, and hit it **twice**:

- **The storage layer pre-armed it.** `$.editor.import_sources.psd` already
  round-tripped verbatim through `preserved_root` before MAR-188 wrote a line, so
  an AC1 round-trip case written as a text search over `serialize_project()`
  would have passed on an empty commit. The countermeasure is structural, not
  vigilance: **assert the typed struct, never a substring of the serialization.**
- **The design document then committed the defect against its own case**, in the
  very section that defines the class: it claimed P1 "earns its place only through
  inversion I3" while both inversion registers attributed I3 to P4. P1 was green
  on the pristine tree and no inversion of twenty turned it red.

The rule that came out of it: **a case that is green before the implementation
exists is a WITNESS, not a gate.** Label it as one, and either name the inversion
that catches its subject or state plainly that none does. MAR-188's P1 is kept as
a compatibility witness -- a pre-story project serialising byte-identically is a
real claim nothing else makes -- with "no story-owned inversion" recorded rather
than repaired. Never read such a case being green as vindication of anything.

**A seam asserted only in its success direction is untested for its purpose.**
MAR-189 shipped a rollback failpoint that was declared, wired, and never fired:
`rollback_error` appeared in exactly **two** assertions before this was noticed
(`psd_import_smoke.cpp` at `7462f67`) and both asserted it **empty**. A seam exists to make a failure observable, so "no failure was
observed" is the one result that cannot validate it -- the same shape as a gate
green before the implementation exists, one level up from a case to a mechanism.
Its case (**R6b**) and the mutation that reddens that case alone (**I18b**) were
both added after the gap was noticed. *When you add a seam, write the case that
makes it fire before you write the case that checks it stayed quiet.*

**And check a "did not bite" before believing it.** MAR-188's I7 was a *provable
no-op*: it mutated `source` to read from `result`, but `result = project` is a
copy, so `source` and `target` aliased the same object and neither field was read
after being written. A mutation whose effect cannot be observed is not a weak
inversion; it is not an inversion at all, and recording "I7 did not bite" without
that reasoning would have told the next reader nothing.

## An AGGREGATE is blind to any mutation that PERMUTES its inputs rather than changing them

Three instances in this chain, each found the same way -- by running the gate
against the mutation it was written for, not by reading it.

| Aggregate | Invariant under | Instance |
|---|---|---|
| a **count** | a **move** | **MAR-190's S1.** It counted call sites of `draw_psd_reimport_modal(` under `src/editor/`. Its own inversion **I12** *moves* the call from `draw_project_window` into `render_shell_frame` -- both under `src/editor/` -- so the count stayed at exactly **1** and the gate reported green on the single mutation it existed to detect |
| a **sum** | a **swap** | **MAR-186's G10 / MAR-191's V6.** Its failure text says it outright: *"a one-of-each fixture cannot see the two accumulators swapped."* It bites only because the fixture was deliberately made asymmetric |
| a **set** | **reordering and duplication** | **MAR-187's frame-body gate.** `CheckFrameBodies.cmake` compares the two bodies with a set difference (`_missing_from_smoke` / `_missing_from_app`), so it cannot see a window drawn twice or the draw order changing. **Recorded as an observation, not a defect**: for *"do both lists mention the same windows"* a set may be exactly the right comparison, and whether multiplicity or order matter there is a real question rather than an assumed bug |

**The remedy is the same in all three: assert the STRUCTURE, not the aggregate.**
S1 gained the file the surviving line must be in; G10 needed an asymmetric fixture;
the frame-body gate would need multiplicity or order if either turned out to
matter.

*Rule: before trusting a gate that reduces its input to a number or a set, ask
what rearrangement of the input leaves that reduction unchanged -- and check
whether the mutation you are guarding against is exactly such a rearrangement.*
**A gate is a hypothesis until it has been run against the mutation it names.**
S1 needed restating twice, and both times running it rather than reading it is
what exposed the gap.

## A case that observes its own INPUT instead of the system's OUTPUT

Not the vacuous shape and not the self-satisfying one: the case does real work,
asserts a real value, and compares it against something **it computed itself** --
never reading the state the system actually built. A green result then means only
that the case agrees with itself.

**Measured in MAR-190.** The frame case F1 grouped `fixture.plan` -- the plan the
CASE had prepared -- while the production button path builds its own plan from the
project. `fixture.plan` was default-constructed, so F1 reported **0 Updated / 0
Missing while the modal on screen was drawing rows**. Nothing was broken; the case
was looking at the wrong object. The fix is to read
`state.psd_reimport.review->plan`, the plan the modal is actually showing.

*Rule: read the state the SYSTEM built, never the state you handed it.* This is the
failure a frame case is most likely to have while looking entirely correct, because
every line of it is doing something real.

## MASKING: a later step overwrites what the mutation changed, so the inversion reports "did not bite"

A sixth degenerate shape, and it is none of the five already catalogued -- not
*fails on correct code*, not *passes on unchanged code*, not a *provable no-op*,
not *self-satisfying*, not a *misplaced invariant*.

**The mutation IS applied and DOES change behaviour.** A later step then
overwrites the state it affected, so both variants produce identical observable
results. The inversion reports *"DID NOT BITE"*, which reads as **this clause is
redundant** when the truth is **this clause is unobservable from here**. Those two
readings lead to opposite actions: the first says delete the clause, the second
says fix the code around it.

**A provable no-op differs and the distinction is worth holding.** In a no-op the
mutation cannot change anything -- two names for one object, nothing cross-reads.
Under masking the mutation genuinely does something and something else undoes it.
The no-op is a defect in the *inversion*; masking is a defect in the *code's
ordering*, and it is the code that has to move.

**Measured in MAR-190.** A rollback called `revert_last_edit()` (drop the entry)
and then `restore_stashed_redo()` (put the user's branch back). An inversion
swapping in `undo()` -- which PUSHES a redo entry -- did not bite: `restore_stashed_redo`
**assigns** `redo_entries`, so it overwrote whatever the revert had left, and both
spellings produced the same final stack. Reordering to restore FIRST made each
primitive carry its own weight, and the same inversion then reddened the case by
name (redo `1 -> 2`).

**The diagnosis is the part that is not obvious: two CORRECT components in the
wrong order made each other unobservable.** Neither function was wrong. A reviewer
hunting the bug would have read both, found nothing, and concluded the inversion
was weak. Only the sequence was at fault.

- **Suspect masking whenever an inversion aimed at a real behavioural difference
  reports "did not bite".** Before deleting the clause, ask what runs *after* the
  mutated line and whether it assigns -- rather than merges into -- the same state.
- **Comment the ordering at the site.** An order that looks arbitrary and is not is
  exactly what the next refactorer tidies away, and the tidy-up is silent.

## A suite that shares a fixed scratch path is green only while nobody else runs it

Found by review during MAR-189, and the way it was found is the point:
`marrow.psd_import_smoke` **failed once** in a full `ctest`, then passed on an
isolated rerun and three direct reruns. The reviewer investigated instead of
re-running until green.

> **An intermittent failure is evidence about the HARNESS as often as about the
> code, and re-running until green destroys the evidence.** A failure that
> reproduces is a bug you can chase; a failure that does not is a fact about the
> conditions, and the conditions are the thing you have just learned something
> about. The rerun that passes is not a second opinion -- it is the deletion of
> the only run that had information in it.

This is the missing direction of two rules already here. *"A red run is evidence
only once the build is known sound"* and *"a zero is evidence only once the
pattern can match"* both say **do not trust a result until you trust the harness**.
This one says the converse: **a result you distrust is itself information about
the harness**, and the instinct to re-roll is what throws it away. The same
instinct, resisted, is what found the fixture class in the entry below -- an
inversion that "did not bite", investigated rather than recorded.

Every scratch root in `psd_import_smoke.cpp` was a **fixed** path
(`$TMPDIR/{marrow_psd_import_smoke,mar188_q0,mar188_plan,mar189_naming,mar189_commit}`,
`/tmp/mar189_agent`) and the cases `remove_all` their root on entry, so two
concurrent runs delete each other's trees mid-run. Measured: **four concurrent
runs of the pre-fix binary, four failures.** After giving every root a pid
suffix: **eight concurrent runs, eight passes.**

> A recorded pass that depends on nobody else running the same binary is not a
> result. Name every scratch root after the **process**, not after the story.

**And the repair has a second half that is easy to drop, because it was never
written down in the first place: the fixed roots were REUSED, so each run's
`remove_all` on entry disposed of the previous run's tree.** Making the names
unique removed the reuse and therefore removed the disposal -- and nothing
replaced it. Measured before it was noticed: **615 leaked roots, 299 MB**, growing
~2 MB per `ctest` and per inversion, permanently. *Removing reuse removes whatever
was implicitly cleaning up.* Anyone applying "make it per-process" to another fixed
path in this tree will reproduce this unless they add disposal in the same change.

The disposal is an **RAII guard**, and its failure behaviour is a choice rather
than an oversight: it removes the root on success and **keeps it on failure**,
printing the path -- a failing case is exactly when someone wants the tree it
built. *Leaking on failure by design is defensible; leaking on success is not.*
Both directions were demonstrated: a passing run adds **0** roots across all six
names, and a forced failure adds **1** and prints
`scratch kept for inspection: …/mar189_commit-30142`.

This is the sibling of the scratchpad rule already recorded above -- that one is
about two *agents* colliding on a directory, this one about two *processes* -- and
the same fix answers both.

**The part that was not a test problem at all.** Chasing the last concurrent
failure led into production code: `unique_staging_directory`
(`agent_handlers_management.cpp`) appended a counter that is `static` and
therefore **per-process**, under a **fixed** default root. Two editors on one
machine each planning a reimport both choose `<root>/plan-1`, and
`plan_psd_reimport` refuses a staging root that is not empty or absent -- so the
second user's approval fails with *"staging root must be empty or absent"*, for no
reason they can act on. The name now carries the pid. *A "unique" name is unique
only across the scope its uniquing mechanism spans; a process-local counter says
nothing about another process.*

**What the fix does NOT cover, measured rather than assumed.** Two concurrent
`ctest` runs still fail -- but on **other** tests: `marrow.project_smoke`,
`marrow.runtime_unit`, `marrow.agent_dispatch_smoke`, `marrow.editor_shell_smoke`.
`marrow.psd_import_smoke` failed **zero** times across both. `project_smoke` fails
the same way at the pre-fix commit, and `agent_dispatch_smoke` writes to fixed
`/tmp/agent_spine_import_sample.*` paths that predate this story. **Concurrent
`ctest` is flaky repo-wide and it is not this story's doing** -- recorded here
because the next validation sweep over this suite needs to know that "run the
tests twice at once" is not yet a supported operation.

## A non-biting inversion and a bad error message can be the same defect

Two symptoms arrived in MAR-189 as separate review items and turned out to be one
finding. Recorded because neither symptom, alone, identifies what is wrong -- one
reads as a wording problem and the other as an untestable corner:

- **A user-facing message with no good remedy to offer.** The skins refusal told
  the user to *"first remove those attachments from the project's skeleton"* --
  instructing them to destroy, by hand, exactly the data the refusal existed to
  protect.
- **An inversion that did not bite.** Dropping a `> 0U` guard in the prune's
  exclusion left the whole suite green.

The single cause: `if (erase(...) > 0U)` implemented *"the identity the prune
removed"* when the contract is *"the identity the user asked to delete"*, and
those diverge exactly where this importer always lands -- it erases `skins`
wholesale, so the prune never observes a removal. So the code **refused to delete
something the user had explicitly marked for deletion**, and the branch that
should have forgiven it was unreachable.

> **The message was bad because the good remedy was broken; the inversion did not
> bite because the broken code was unreachable.** A refusal whose advice is
> unhelpful is worth reading as evidence about the product, not about the prose --
> the missing remedy may be missing because it does not work.

Fixing it made the refusal message *better* as a side effect, because there was
now a non-destructive route to offer -- which is the tell that the wording was
never the problem.

**And the repair went wrong in a way worth naming: the corrected line was first
placed one `continue` too low**, inside the loop body it had just been diagnosed
out of, minutes after the diagnosis. A contract that must be evaluated **before**
an early exit is exactly the kind that gets reintroduced by the next person
restructuring the loop, so the reason lives in a comment at the site rather than
only in this file.

## A fixture in which two candidate rules agree cannot distinguish them

The three degenerate gate shapes recorded above are all properties of the
**assertion**. This one is a property of the **fixture**, it is invisible to every
review that reads the assertions, and it has now appeared three times in this
chain:

> **If the fixture is built so that the correct implementation and the wrong one
> produce identical output, no assertion over that fixture can ever fail.** The
> defect is not weakly covered; it is *unrepresentable*.

- **MAR-186's G12.** Its first attempt "asserted a count of two on a fixture where
  the count could never have been anything else" -- the collision it meant to
  prove was not constructible in the tokens it chose.
- **MAR-187's I10-bone.** Recorded in that story's own register as *"Did not bite
  before the bone sibling was added to the fixture"*: a bone-blind erase is
  indistinguishable from a correct one until the fixture contains two records that
  differ **only** by bone.
- **MAR-189's scenario bundle.** A PSD import names the atlas and its texture from
  one path (`bundle.matl` / `bundle.png`). The tracked fixture does not:
  `player_idle.matl` declares `"image": "player_fixture.png"`. On a same-stem
  bundle, *"derive the texture from the atlas's stem"* and *"derive it from the
  atlas document's own `image` member"* return the **same answer** -- so every case
  in the story was blind to the one distinction the story exists to get right.

**How the third one was found is the transferable part: an inversion did not
bite, and that was investigated instead of recorded.** The mutation switched the
committer to the stem rule and nothing went red where it should have. "Did not
bite" is a claim about the code; it is just as often a claim about the fixture.
This file already says to check a "did not bite" before believing it, for the
provably-no-op case -- this is the other reason a mutation can be inert.

**The countermeasure, and it has a confirmation step that must not be skipped:**
build the fixture so the candidate rules *disagree*, then confirm that **a
recorded expectation changes**. MAR-189 renamed the packed texture to
`bundle_tex.png` and repointed the atlas document at it; the evidence that this
was load-bearing rather than cosmetic is that an asserted message had to change
with it (`references 'bundle_tex.png'`, previously `'bundle.png'`). *A fixture
change that alters no expected value has not made anything newly observable.*

The general lesson beyond fixtures: **a fixture generated by the same code path
the production code uses will agree with that code about everything the two derive
together.** Reproduce the property the REAL data has, not the one the generator
happens to produce -- and when the real data is a tracked fixture, go and read it
rather than assuming the generator matches.

## A zero result is evidence only once the pattern is known to match something

The rule *"a 'no hits' result is evidence only once the command is known to have
run"* has been recorded twice inside story sections (MAR-186's and MAR-187's, both
about **zsh glob-expanding an unquoted `--include=*.cpp`** before `grep` ever saw
it) and referenced once as the mirror of *"a RED run is evidence only once the
build is known sound"*. It has never had a durable entry, which is why a third
instance arrived with a different cause and was nearly read as a real measurement.

**The command executing is not sufficient. The pattern must also be able to
match.** Measured while planning MAR-190, against the committed
`tools/inversion/rebuild.sh`, which plainly contains the string:

```
grep -c  'find "${build_dir}/CMakeFiles"' tools/inversion/rebuild.sh   ->  0
grep -cF 'find "${build_dir}/CMakeFiles"' tools/inversion/rebuild.sh   ->  1
```

`grep` ran, exited 1 for "no match", and printed a confident `0`. BSD `grep`
reads `{build_dir}` as a malformed BRE interval, so the pattern cannot match
anything. The probe was a Task 0 gate deciding whether an isolated tree had the
fixed inversion harness; a `0` read at face value would have selected the wrong
branch and silently disabled object deletion for every inversion in the story.

So the widened rule, which subsumes both causes:

> **A zero is evidence only once you have confirmed the pattern matches a
> known-present instance.**

Three mechanisms, one discipline:

- **the shell can eat the pattern** — quote every glob, every `*`, every
  `--include=`;
- **the regex engine can reject it** — `{`, `}`, `+`, `?`, `|`, `(` and `)` all
  mean different things in BRE, ERE and fixed-string mode, and a *malformed*
  construct fails to match rather than erroring. Prefer **`grep -F`** whenever the
  needle is a literal, which is most of the time in this tree, and reach for `-E`
  deliberately rather than by default;
- **the SUBJECT can be split even when the pattern is perfect.** `grep` is
  line-based and C++ concatenates adjacent string literals, so an asserted message
  long enough to wrap is not on any single line. Measured in MAR-189, verifying
  that its own record quoted the case correctly:

  ```
  grep -c "deform timeline references unknown attachment" src/samples/psd_import_smoke.cpp   ->  0
  ```

  while the assertion is plainly there, wrapped as `"… deform timeline "` /
  `"references unknown attachment 'shadow_mesh'"`. The zero was about to be read
  as "the case does not exist". The check that works joins the literals first —
  `python3 -c "import re; print(re.sub(r'\"\s*\n\s*\"','',open(f).read()).count(needle))"` —
  and it returned **1**. This is the mechanism that bites hardest in *this* repo
  specifically, because the house style is long asserted messages and those are
  exactly the strings a reviewer greps for.

  **It has a prose variant, met immediately afterwards while verifying the entry
  above.** A quotation from this very file returned `0` because the sentence wraps
  mid-phrase -- *"the count could never have\nbeen anything else"* -- and the
  joiner used was the C++ one (`"` newline `"`), which does not join wrapped
  prose. `re.sub(r'\s+',' ', text)` returns **1**. So the rule applies to
  these notes themselves, which are the documents most often searched for exactly this
  kind of quoted evidence: **flatten whitespace before believing a zero about
  prose, and join adjacent literals before believing one about code.**

The cheap countermeasure, and the one this chain should adopt: **run every
"expect zero" gate once against a deliberately planted hit, then remove it.** A
gate that has never returned non-zero has not been shown to be capable of it —
which is the same argument as *"a case that is green before the implementation
exists is a witness, not a gate"*, one section up, applied to a shell command
instead of to a test.

## A passing result is evidence only once you have seen the failing form fail

This chain has written this rule three times in three vocabularies without
noticing it was one rule:

- **"a case green before the implementation exists is a WITNESS"** -- test-side;
- **"a zero result is evidence only once the pattern is known to match something"**,
  hence running every "expect zero" gate against a **planted hit** -- grep-side;
- **a fix verified by a negative control** -- MAR-190 made a scratch root
  per-process and measured **both** forms: the fixed root gave **3 passes, 5
  failures of 8, 0 distinct roots**; the per-process one gave **8 passes, 8
  distinct roots**. Without the first row, the second is a story about timing
  rather than a measurement of the fix.

They are the same idea, and a reader meeting the **fourth** instance in a fourth
vocabulary will not recognise it as a recurrence -- which is precisely the failure
the "lift the general form" half of the historical-measurement rule exists to
prevent.

**The general form: a green result carries information only in proportion to what
would have made it red.** Before believing a pass, name the version of the world
that fails and run it. If you cannot construct one, the check is a witness and
must be labelled one.

**Its shell-side twin, which is the same shape once seen.** A concurrency harness
reported `passes=0 failures=1` because zsh's `nomatch` aborted the command before
`wait` ever ran; the numbers described no execution at all. And a pattern-based
hunk filter reporting "clean" is trustworthy exactly as far as its patterns are.
**A filter reporting clean, a vacuous clause reporting pass, and an aborted
harness reporting a count are one failure**: success reported about a check that
never executed. Assert that the check ran before reading what it says.

## Byte-identity is the wrong invariant when the bytes encode a path

The rule this repository's transactional stories are built on -- *compare bytes,
never a success flag* -- has an exception, and it is the one that makes a
byte-perfect copy **wrong**. Measured in MAR-189:

- `build_atlas_document_text` writes `"image"` from `image_path.filename()`
  (`atlas_packer.cpp:880`), and `build_packed_atlas_artifact` derives that image
  as the atlas path with `.png` (`:1024-1025`);
- `atlas.cpp` resolves that member against **the atlas file's own directory**.

So the `.matl` MAR-188 staged as `staged.matl` says `"image": "staged.png"`.
Copy it byte-identically onto a project's atlas and the copy is byte-perfect and
broken: it names a PNG that is not beside it. **Every byte-comparison clause
passes.** The general form, for anything committed by copying:

> Before asserting byte-identity between a source and a destination, ask which
> bytes are **location-dependent**. Those bytes need a *semantic* clause -- does
> the reference still resolve? -- and byte-identity is evidence *against*
> correctness for them, not for it.

**And the invariant has to be anchored on state captured BEFORE the operation.**
MAR-189's design first specified the semantic clause as three statements about
the committed bundle -- *"`image` equals the target png's file name"*, *"that
file exists beside the atlas"*, *"the atlas loads"* -- and all three pass on the
broken arm. The second is satisfied **because the commit's own `PlaceTexture`
step creates that file**, and the first is circular, because the staging rule is
what defines the target png. The clause that works compares the committed
atlas's `$.atlas.image` against the **pre-commit** atlas's, which is a fact the
operation cannot manufacture. This is a fourth degenerate gate shape beside the
three already recorded one section up: **self-satisfying** -- a clause checking
for an artefact the operation under test creates.

**The second half, which is where the target name actually comes from.** The
obvious fix -- stage under the target *atlas*'s stem -- is also wrong here, and
this repo's own fixture is the counter-example: `assets/fixtures/player_idle.matl`
declares `"image": "player_fixture.png"`. Staging as `player_idle.matl` produces
`player_idle.png`, the commit places it, and `player_fixture.png` is **orphaned**
while the atlas points at a file the project never had. The name has to come from
the **current texture's** stem, i.e. the pre-commit `$.atlas.image`, which is
also the only rule the runtime itself uses -- `atlas_path.parent_path() /
atlas.info().image`, at three sites, with no resolved-texture accessor on
`ProjectData`.

Refuting all of this is one command:

```
grep -n '"image"' assets/fixtures/player_idle.matl     ->  "image": "player_fixture.png"
```

MAR-189's **R1b** is the only case in the tree that sees any of it; its **R1c**
is the refusal a commit issues when the two names disagree. The
existing rule that *a case green before the implementation exists is a witness*
is the same argument applied to a test; this is it applied to an invariant.
