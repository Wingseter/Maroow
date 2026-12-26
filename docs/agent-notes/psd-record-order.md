# PSD record order

In which order a PSD stores its layers and groups, and how we know. The importer
(`src/editor/psd_import.cpp`), its two fixtures and the synthesiser in
`src/samples/psd_import_smoke.cpp` all depend on it.

**The bottom layer comes first. A group is stored as its divider, then its contents,
then its header, which carries the name and the eye of the group.** Read from the last
record to the first, that is the layer panel from top to bottom.

## What is documented

Adobe's [Photoshop File Formats Specification](https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/)
(November 2019) describes the records but not their order:

- "Section divider setting (Photoshop 6.0)", key `lsct`: type 0 is any other layer, 1 an
  open folder, 2 a closed folder, 3 a "bounding section divider, hidden in the UI". So 1
  and 2 are the header of a group and 3 is its other end.
- "Layer records", flags: "bit 1 = visible". In files the bit means the opposite: it is
  set when the layer or group is hidden.

[psd-tools](https://github.com/psd-tools/psd-tools) reads and writes the order above
(`PSDImage._init` opens a group at type 3 and closes it at 1 or 2). It also knows a second
key for nested groups, `lsdk`. The specification does not list it, no file below has it,
and the importer does not read it.

## What files show

The first five were written by Photoshop and are test files of psd-tools (MIT licence), in
`tests/psd_files/` at commit `7f9218b`. The writer is the one named in the file.

| File | Written by | Records, first to last |
| --- | --- | --- |
| `group.psd` | Photoshop CS3 Windows | `Background`, divider, `Shape 1`, header `Group 1` |
| `hidden-groups.psd` | Photoshop CS3 Windows | `Background`, divider, `Shape 1`, header `Group 1` (hidden), divider, `Shape 2`, header `Group 2` |
| `empty-group.psd` | Photoshop CC (Macintosh) | `Background`, divider, header `group` |
| `layers/group.psd` | Photoshop CC 2018 (Macintosh) | divider, header `Group 1` |
| `transparency/transparency-group.psd` | Photoshop 21.0 (Macintosh) | `Background`, then four groups, two of them with a group inside: divider, two layers, divider, three layers, header, header |
| `2layers.psd` | not named | the layer that covers the canvas, then the smaller one |
| two layers written here | ImageMagick 7.1.2 | `bottom`, `top` |

In `hidden-groups.psd` only the header of `Group 1` is hidden; `Shape 1` keeps its own eye.
The flattened picture that Photoshop stored in the file shows `Shape 2` and not `Shape 1`,
so a hidden group hides its layers without marking them.

Imported and drawn with `marrow render`, against that flattened picture (measured on
2026-12-25, pixels clearly off): `group.psd`, `hidden-groups.psd` and `empty-group.psd`
0.0 %. `transparency-group.psd` has every layer in its place and order but differs in
34 %, because the importer reads no opacity and no blend mode.

Before that date the importer expected the header first. It refused every file with a group
in the table and stacked flat layers in reverse. The fixtures and the synthesiser were
written in that same inverse order, so all tests passed. No program was found that writes
it. A file with groups in the inverse order is refused; flat layers in the inverse order
cannot be told apart.

No file written by Photoshop is checked in. What guards the order is O1 in
`marrow_psd_import_smoke`, which reads the records of the fixture and of a synthesised file
without the importer; see [validation.md](validation.md).
