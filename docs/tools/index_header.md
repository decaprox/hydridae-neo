# Documentation index

What is where, with line ranges. **Do not read whole files**: find the section and read its range: `sed -n 'A,Bp' file`.

This file is generated: `make docs-index` (file descriptions are in `docs/tools/index_summaries.tsv`).

- A node is in the `nodes.md` block below: `name@line`; the entry ends one line before the next one. `make docs` generates `nodes.md`.
- "Why so" is in `adr/`; where `internals/` says otherwise, `internals/` is right.
- What is not done is in `TODO.md`. Golden traces and vectors are in `tests/golden/`, `tests/vectors/`: hundreds of files, open only the one you need.

Notation: `lines · size in thousands of characters · section`; `≈ tok` is a rough estimate of tokens.
