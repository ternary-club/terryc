# TERRYC

TERRYC assembles TERRY v1 into TAYLOR v1 programs.

## Contract

- `spec/terry.md`: the TERRY v1 language contract. Machine semantics come from TAYLOR's contract
  (`ternary-club/taylor`, `spec/contract.md` and `spec/isa.json`) and are not repeated here.
- `spec/grammar.ebnf`: the grammar. `spec/semantics.py`: the meaning of every expression operator.
- Project requirements: `~/dev/projects/ternary-club/SPEC.md`.

Language changes update `terry.md`, the grammar, `semantics.py` and the tests in the same change.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

CMake fetches TAYLOR's `v1.0.0` tag for the shared core. To build against a local checkout, add
`-DFETCHCONTENT_SOURCE_DIR_TAYLOR=$PWD/../taylor`.

## Checks

```sh
python3 tests/syntax_test.py               # accept and reject corpus, exact diagnostics
python3 tests/semantics_test.py 1000       # random expressions against spec/semantics.py, run on TAYLOR
python3 ../taylor/tests/conformance.py     # the shared conformance corpus
```

## Branching and releases

`main` is the released line. Changes land through a branch and a pull request, and CI runs on pull
requests and on `main`. A release is a `vX.Y.Z` tag on `main`. Sibling Ternary Club repositories are
consumed at their release tags (currently `v1.0.0`).
Pushing a tag builds the `terryc` binaries for Linux (x86-64, arm64), macOS (arm64) and Windows (x86-64)
and publishes them as a GitHub release.

## Repository rules

The README is the product showcase. Update it and the GitHub description, topics and homepage whenever
a user-facing feature, the stack or the release status changes. No code comments; no em dashes.
