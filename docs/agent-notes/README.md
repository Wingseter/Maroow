# Agent notes

Reference material collected while building Marrow. Look things up here when they
are relevant; none of it is required reading, and none of it limits what you may
change.

| File | Useful when |
| --- | --- |
| [validation.md](validation.md) | You want the exact command for one area: a smoke, benchmark, importer, platform build or fixture check |
| [code-facts.md](code-facts.md) | You are adding an enum value, computing from timeline key times, round-tripping doubles, or touching mesh weights |
| [frame-smoke.md](frame-smoke.md) | You are writing a test that renders real ImGui frames with a synthesized mouse or keyboard |
| [verification-lessons.md](verification-lessons.md) | You are writing tests or mutation checks and want to know how a passing one can still prove nothing |
| [git-and-worktrees.md](git-and-worktrees.md) | Several agents share this worktree, or you are staging part of a file |
| [psd-record-order.md](psd-record-order.md) | You are changing the PSD importer or its fixtures and need the order in which Photoshop stores layers and groups |
| [psd-layer-masks.md](psd-layer-masks.md) | You need to know how a PSD stores the masks of layers and groups, which of them the importer applies, or why it refuses a file for one |
| [known-limitations.md](known-limitations.md) | You are looking for known defects, coverage gaps, or behaviour that is deliberate |
| [history/](history/) | You want what a specific milestone measured, one file per `MAR-NNN` |

Everything here used to be sections of the root `AGENTS.md`. Older documents and
the history files still use those names:

| Old name | Now |
| --- | --- |
| `## Current Validation`, `## Runtime and Renderer Unit Cases` | `validation.md` |
| `## Headless Frame Smoke Notes` | `frame-smoke.md` |
| `## Repo facts that outlive their story`, "the durable section" | `code-facts.md`, `verification-lessons.md`, `git-and-worktrees.md` |
| `## Methodology hazards worth recording`, H1–H4 | `verification-lessons.md` |
| `## Editing P1 Limitation Inventory`, `L-*` rows | `known-limitations.md` |
| `## MAR-NNN … Validation Results` | `history/MAR-NNN.md` |

The history files are records of what was true at each milestone's commit, so
their numbers and `file:line` anchors are left as measured.
