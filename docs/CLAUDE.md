# docs/

- Read through `INDEX.md`: find the section and read its line range. Do not read whole chapters.
- `nodes.md` is generated (`make docs`): do not edit it, read one node by its line in the index.
- `guide/nodes/*.md` is generated too (`make guide-nodes`): the words are in `node_texts/<category>.md`, the pictures are `make guide-node-shots NODES="…"`.
- `internals/` describes how things are now, not their history. When behaviour changes, edit the chapter in the same commit; keep chapter and section numbers, the code refers to them.
- A notable decision is a line in `internals/09-changes.md`; a change of a public contract is an ADR (the next number, the header as in `adr/0009`).
- What is not done is in `TODO.md`.
- After editing any `.md` here: `make docs-index`.
- Documentation, code, comments and strings are in English.
