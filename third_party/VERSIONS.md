# Vendored libraries

The versions are pinned (01-architecture §5). The checksums of all files are in `SHA256SUMS`; the check is `make third-party-check` (a part of `make check`).

| Library | Version | Source | Files | License |
|---|---|---|---|---|
| nlohmann/json | v3.12.0 | https://github.com/nlohmann/json/tree/v3.12.0 | `nlohmann_json/include/nlohmann/json.hpp` (= `single_include/nlohmann/json.hpp`; the same as `json.hpp` of the release archive) | MIT |
| Catch2 | v3.16.1 | https://github.com/catchorg/Catch2/tree/v3.16.1 | `catch2/catch_amalgamated.hpp`, `catch2/catch_amalgamated.cpp` (from `extras/`) | BSL-1.0 |
| toml++ | v3.4.0 | https://github.com/marzer/tomlplusplus/tree/v3.4.0 | `tomlplusplus/toml.hpp` (single header) | MIT |
| pocketfft (C++) | commit `4d865cba24359b05b37da4e75aee24498c3b78e7`, branch `cpp` (2026-10-18) | https://github.com/mreineck/pocketfft/tree/4d865cba24359b05b37da4e75aee24498c3b78e7 | `pocketfft/pocketfft_hdronly.h` | BSD-3-Clause |

The license texts are beside the files (`LICENSE*`). The files were taken on 2026-11-30 from `https://raw.githubusercontent.com/<repository>/<tag or commit>/<path>` and were not changed.

## Updating a library

1. Download the new files by a tag or commit (for `pocketfft` by the full commit hash, not the branch name).
2. Replace the files and compute `SHA256SUMS` again (`sha256sum <files> > SHA256SUMS` in `third_party/`).
3. Update the table above (version, source, date).
4. `make check`.

The other libraries of 01 §5 (RtMidi, pybind11, …) come from the system's packages.
