# TERRYC

**The TERRY assembler.** Part of [Ternary Club](https://ternary.cdias.dev).

TERRY is the assembly language of the TAYLOR ternary processor, and TERRYC turns `.try` source into
`.ter` programs that TAYLOR runs. It's meant for people learning how a ternary machine works from the
instructions up.

## Features

**Language**
- Numbers in decimal, ternary, balanced ternary and heptavintimal, plus characters and strings.
- Expressions with arithmetic, Kleene logic and the ternary-only operators (consensus, accept-anything,
  ternary sum), with a documented precedence.
- The quaternary operator: one construct that picks among less, equal and greater.
- Variables, arrays, constants, subroutines and the stack, plus every machine instruction by name.

**Tooling**
- Reports every error in one pass, with line and column, in plain text or JSON for editors.
- Listings that show each address, its machine words and the source line it came from.
- Symbols and a source map embedded in every program for debuggers and the playground.

## Parts

| Part | What it is |
|---|---|
| `spec/` | The TERRY v1 language contract, grammar and executable semantics |
| `src/`, `include/` | The assembler library, also used by TRUMAN and the playground |
| `cli/` | The `terryc` command |
| `examples/` | Example programs |

## Status

v1 in development on the `v1` branch.

Building, testing and contributing: see [AGENTS.md](AGENTS.md).
