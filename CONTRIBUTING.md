# Contributing

## Adding an extractor

One site, one pair of files. Do not add new extractors to the
existing `src/extractors_group*.cpp`, `src/extractors_final*.cpp`
or other multi-site batch files — they are frozen ports, kept
as-is.

1. `src/extractors_<site>.hpp` / `src/extractors_<site>.cpp`
   - Declare `void register_<site>_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);`
     in the header (namespace `ytdlp`), define it in the `.cpp`.
   - Note deviations from upstream yt-dlp in a comment at the
     top of the `.cpp`, like the existing extractors do.
2. Register it in `all_extractors()` in `src/extractor_base.cpp`:
   add the forward declaration and the call. Order matters —
   more specific URL patterns before broader ones, everything
   before Generic (registered last).
3. Add `src/extractors_<site>.cpp` to the `ytdlp_cpp` source
   list in `CMakeLists.txt`.
4. Tests: `tests/test_extractors_<site>.cpp`, added to the
   `foreach(t ...)` list in `CMakeLists.txt` as
   `extractors_<site>`.
   - A fixture is required: serve a canned response (trimmed
     from a real one, values synthetic) through an injected
     fetcher. Tests never touch real sites.
   - Cover at least URL dispatch (`_VALID_URL` match / no
     match) and one extraction against the fixture.

## Before sending

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

All tests must pass. Keep changes scoped: no drive-by
refactors of the batch extractor files.

## Cutting a release

Keep notable changes under `## Unreleased` in CHANGELOG.md as
they land (Added / Changed / Fixed / Known limits). To release
vX.Y.Z:

1. Rename `## Unreleased` to `## vX.Y.Z - YYYY-MM-DD`, then add a
   fresh empty `## Unreleased` skeleton above it (subheadings
   only, no placeholder bullets).
2. Bump `VERSION` in the `project(...)` line of CMakeLists.txt
   to X.Y.Z; that is what `--version` prints.
3. Check the notes exactly as they will be published:
   `scripts/extract-release-notes.sh vX.Y.Z`
   It fails if the section is missing, duplicated or bullet-free.
4. Tag `vX.Y.Z` last. The release workflow re-checks tag, CMake
   version and the CHANGELOG section before building, and the
   section becomes the GitHub Release notes verbatim.
