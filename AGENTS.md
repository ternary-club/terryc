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

CMake fetches TAYLOR's `v1` branch for the shared core. To build against a local checkout, add
`-DFETCHCONTENT_SOURCE_DIR_TAYLOR=$PWD/../taylor`.

## Checks

```sh
python3 tests/syntax_test.py               # accept and reject corpus, exact diagnostics
python3 tests/semantics_test.py 1000       # random expressions against spec/semantics.py, run on TAYLOR
python3 ../taylor/tests/conformance.py     # the shared conformance corpus
```

## Branching

All v1 work lives on the `v1` branch. Nothing merges into `main` until every Ternary Club repository's
v1 work is done. Releases, image publishing and deploys happen only after that joint merge.

## Repository rules

The README is the product showcase. Update it and the GitHub description, topics and homepage whenever
a user-facing feature, the stack or the release status changes. No code comments; no em dashes.
