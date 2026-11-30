# TERRY v1 language contract

TERRY is the assembly language of the TAYLOR v1 processor. TERRYC assembles `.try` source into `.ter`
programs. Machine semantics (registers, views, instructions, faults, host calls, calling convention and the
`.ter` format) are defined by TAYLOR's contract (`taylor/spec/contract.md` and `taylor/spec/isa.json`), and
this document doesn't repeat them.

The executable parts of this contract are:

- `grammar.ebnf`: the grammar. The accept and reject corpus in `tests/syntax/` is checked against TERRYC.
- `semantics.py`: the meaning of every expression operator as a predicate over balanced integers modulo
  `3^n`. Property tests evaluate random expressions with it, assemble and run them on TAYLOR, and compare.

## Source structure

- A source file is UTF-8 text made of lines. `#` starts a comment that runs to the end of the line.
- Lines before the first label are the **external area** and may only hold declarations. Lines after it
  are the **internal area** and may only hold statements and labels.
- One declaration, label or statement per line. A quaternary operator may continue on the following
  lines (see below).

## Names

| Kind | Form | Notes |
|---|---|---|
| Label | `[A-Z][A-Za-z0-9]*` | PascalCase. `Continue` and `End` are reserved. A label may not be spelled like an instruction mnemonic. |
| Variable or constant | `[a-z_][a-z0-9_]*` | Not a keyword, not register-shaped. |

Labels, variables and constants have at most 63 characters.
| Register | `1a`..`1i`, `2a`..`2i`, `3a`..`3i`, `9a`, `9b`, `9c` | Views as defined by TAYLOR. |
| Keyword | `tryte word triple const store load call goto gosub return push pop` | |
| Mnemonic | Any `isa.json` mnemonic or alias, upper case | Starts an instruction statement. |

## Literals

| Form | Meaning |
|---|---|
| `123` | Decimal integer. |
| `0t1202` | Unsigned base 3 integer, digits `0 1 2`. |
| `0bN10` | Balanced base 3 integer, digits `N 0 1` (`N` is -1). |
| `0hK7` | Unsigned base 27 integer in Jones's alphabet `0123456789ABCDEFGHKMNPRTVXZ`, case-insensitive. |
| `'A'` | The Unicode code point of one character. `\n`, `\t`, `\\`, `\'` and `\"` are escapes. |
| `"text"` | A string, only as an array initializer. |

Every literal denotes an integer, whatever width it is stored at. Storing a value outside the target's
range is an error. A literal whose magnitude exceeds `3^162` is an error.

## Declarations (external area)

```
tryte sugar = 0h5F9
word milk = 0t210 * 2
triple egg = 4
const flour = 0bN10N1
tryte message[] = "Hello"
word table[] = {1, 2, 3}
word buffer[100]
```

- `tryte`, `word` and `triple` reserve memory of that width, initialized from a constant expression
  (default zero). Arrays reserve `N` elements, or as many as the initializer has.
- `const` reserves nothing. Its value is a constant expression, folded at assembly time.
- Constant expressions may use literals, constants, `@name` and every operator except `<=>` and the
  quaternary operator. Constants that refer to each other in a cycle are an error. Folding a constant may nest
  at most 1024 levels, counting every operator and every step to a constant declared later.
- The whole program (code, then data) must fit in 14,348,907 trytes (3 metri, TAYLOR's default memory).
- Variables live after the code, in declaration order.

## Statements (internal area)

| Statement | Effect |
|---|---|
| `Label` | Marks the next address. |
| `target = expr` | Evaluates `expr` at the target's width and stores it. |
| `target op= expr` | Same as `target = target op (expr)` for every dyadic operator `op`. |
| `store address reg` | `[address] = reg` at the register's width (thesis form). |
| `load reg address` | `reg = [address]` at the register's width (thesis form). |
| `call service` | Host call `SYS service`. The service must be a constant expression that fits in a word. Arguments are whatever is in `3a`, `3b`, `3c`. |
| `goto target` | Jumps to a label. `target` may be a quaternary expression yielding labels. |
| `gosub Label` / `return` | Subroutine call (`JSR`) and return (`RET`). |
| `push reg` / `pop reg` | Stack push and pop at the register's width. |
| `MNEMONIC operands` | One machine instruction (see below). |

Targets are registers, variables, array elements `name[index]`, or memory: `[address]` (one tryte),
`word[address]` or `triple[address]`.

`goto End` stops the program with exit status `0`. `Continue` means "the next statement". It is only
meaningful as a quaternary outcome.

## Expressions

Operators, from tightest to loosest binding. Every dyadic level is left-associative.

| Level | Operators | Meaning |
|---|---|---|
| 1 | literals, names, registers, `(e)`, `name[e]`, `[e]`, `word[e]`, `triple[e]`, `@name` | `@name` is the address of a variable. |
| 2 | prefix `-` `~` `+/` `-/` `%\|` `%/` `%-` `/\` `\/` | negate, tritwise not (same as negate), increment, decrement, is-true, is-unknown, is-false, clamp up, clamp down |
| 3 | `*` `/` `%` | multiply, divide (truncating), modulo (sign of the dividend) |
| 4 | `+` `-` | add, subtract |
| 5 | `&` `\|` `^` `~&` `~\|` `**` `/%` `/+` and their logical forms `=&` `=\|` ... | tritwise min, max, xor, nand, nor, any, consensus, sum. The `=` form yields the sign of the tritwise result (a trilean). |
| 6 | `<=>` | the sign of the exact difference |
| 7 | `cond ? outcomes` | the quaternary operator |

An expression nests at most 256 levels deep. Every operator, prefix, parenthesis, quaternary operator and
bracket adds a level, so a chain of 257 additions is as deep as 257 nested parentheses.

Operators are read by longest match. Every operation computes at the width of the value being produced
(the assignment target, or a word for `goto`, `call` and addresses), with the semantics of the matching
TAYLOR instruction. Each operand is wrapped to that width.

### The quaternary operator

```
x = a <=> b ?
    < 10
    == 20
    : 30
goto flag =& mask ? > Ready : Continue
```

The condition is evaluated at word width (a `<=>` condition compares its operands as words) and its
sign selects an outcome. Outcomes are `<`, `==`, `>`, `<=`, `>=`, `!=`
and `:` (the rest). Together they must cover each of the three signs exactly once, and `:` may only come
last. In a `goto`, outcomes are labels, `Continue` or `End`. Otherwise they are expressions. Outcomes may
sit on the same line or on the following lines.

## Instruction statements

An instruction statement writes one machine instruction directly. Operands follow the disassembler's
syntax:

```
ADD 3a, 3b
LDI 3c, 0h3K
LD 1a, [3b + 4]
ST 3a, [@buffer]
BRT <=, Loop
BR3 Less, Equal, Greater
JMP Loop
SYS 1
```

Immediates are constant expressions, branch targets are labels, and aliases (`AND`, `OR`, `JMPN`, ...) are
accepted. The assembler picks the short or long immediate form.

## Lowering

- Expression temporaries use the scratch rows `g`, `h` and `i` and, for nested right operands, the stack
  (pushed and popped within the statement). This policy is documented here, so a program can rely on it:
  scratch rows are clobbered by any statement with an expression, and `sp` is restored by the end of every
  statement.
- Triple-width expressions accept at most one operator, and its operands must be triple registers or
  constants. Anything larger is an error. A constant right operand goes through `9a` (or `9b` when the
  left operand is in rows `a` to `c`), which is pushed before and popped after, so it keeps its value.
- A `BR3` whose targets are out of its 9-trit range goes through nearby `JMP` stubs.
- `goto End` jumps to a `HALT` placed after the code. Data follows it.

## Output

- `.ter` with one load segment (code, then data), a symbols segment and a source-map segment.
- Symbols: `{"labels": {"Name": address}, "variables": {"name": {"address": a, "width": trits, "count": n}}}`.
- Source map: `[[address, line, column], ...]`, one entry per emitted instruction.
- Listing (optional): one line per instruction with its address, heptavintimal words, disassembly and
  source line.

## Diagnostics

- Every problem is reported as `file:line:column: error: message`, all of them in one run. Exit status is
  `1` when there are errors.
- A character the language doesn't use is reported as itself, a control character as `U+XXXX`, and a byte
  that isn't UTF-8 as `0xXX`.
- `--json` prints `[{"line": l, "column": c, "message": "..."}]` instead, for editors and the playground.
