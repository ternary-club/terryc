import json
import os
import pathlib
import random
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "spec"))
import semantics as S  # noqa: E402

TERRYC = os.environ.get("TERRYC", str(ROOT / "build" / "terryc"))
TAYLOR = os.environ.get("TAYLOR", str(ROOT.parent / "taylor" / "build" / "taylor"))
DYADIC = ["+", "-", "*", "/", "%", "&", "|", "^", "~&", "~|", "**", "/%", "/+", "=&", "=|", "=^", "=~&", "=~|", "=**",
          "=/%", "=/+", "<=>"]
TRIPLE_DYADIC = ["+", "-", "*", "/", "%", "&", "|", "^", "~&", "~|", "**", "/%", "/+"]
ROWS = "abcd"
VIEWS = ["1a", "2b", "3c", "3d", "1d", "2a", "9a"]
WORD_HALF = S.half(27)


def row_value(rng):
    return rng.choice([rng.randint(-WORD_HALF, WORD_HALF), rng.randint(-500, 500), rng.randint(-9841, 9841)])


def view_value(name, rows):
    if name[0] == "9":
        return rows["a"] + rows["b"] * 3 ** 27 + rows["c"] * 3 ** 54
    return S.wrap(rows[name[1]], 9 * int(name[0]))


def gen(rng, depth):
    roll = rng.random()
    if depth == 0 or roll < 0.3:
        if rng.random() < 0.5:
            return ("num", rng.randint(-60, 60))
        return ("reg", rng.choice(VIEWS))
    if roll < 0.45:
        return ("un", rng.choice(list(S.MONADIC)), gen(rng, depth - 1))
    if roll < 0.55 and depth > 1:
        return ("quat", gen(rng, depth - 1), gen(rng, depth - 1), gen(rng, depth - 1), gen(rng, depth - 1))
    op = rng.choice(DYADIC)
    left = gen(rng, depth - 1)
    right = gen(rng, depth - 1)
    if op == "<=>":
        left, right = ("par", left), ("par", right)
    return ("bin", op, left, right)


def text(e):
    k = e[0]
    if k == "num":
        return str(e[1]) if e[1] >= 0 else f"({e[1]})"
    if k == "reg":
        return e[1]
    if k == "par":
        return text(e[1])
    if k == "un":
        return f"{e[1]}({text(e[2])})"
    if k == "quat":
        return f"(({text(e[1])}) ? < ({text(e[2])}) == ({text(e[3])}) : ({text(e[4])}))"
    return f"({text(e[2])} {e[1]} {text(e[3])})"


def value(e, n, regs):
    k = e[0]
    if k == "num":
        return S.wrap(e[1], n)
    if k == "reg":
        return S.wrap(view_value(e[1], regs), n)
    if k == "par":
        return value(e[1], n, regs)
    if k == "un":
        return S.MONADIC[e[1]](value(e[2], n, regs), n)
    if k == "quat":
        cond = value(e[1], 27, regs)
        return value({-1: e[2], 0: e[3], 1: e[4]}[S.sign(cond)], n, regs)
    return S.dyadic(e[1], value(e[2], n, regs), value(e[3], n, regs), n)


def triple_constants(rng, tmp):
    failures = checked = 0
    src, ter, dump = tmp / "t.try", tmp / "t.ter", tmp / "t.jsonl"
    for op in TRIPLE_DYADIC:
        for left in ["9b", "9a", "3a", "3e"]:
            rows = [row_value(rng) for _ in range(6)]
            k = rng.choice([rng.randint(-WORD_HALF, WORD_HALF), rng.randint(-40, 40)]) or 7
            target = "9b" if left in ("9a", "3a") else "9a"
            lines = ["Start"] + [f"    3{r} = {v}" for r, v in zip("abcdef", rows)]
            lines += [f"    {target} = {left} {op} {k if k >= 0 else f'({k})'}", "    HALT"]
            src.write_text("\n".join(lines) + "\n")
            built = subprocess.run([TERRYC, str(src), "-o", str(ter)], capture_output=True, text=True)
            checked += 1
            if built.returncode:
                failures += 1
                print(f"FAIL triple {lines[-2].strip()}: does not assemble: {built.stderr.strip()}")
                continue
            subprocess.run([TAYLOR, "run", str(ter), "--memory", "6561", "--dump", str(dump)], capture_output=True)
            final = json.loads(dump.read_text().splitlines()[0])
            triple = {"9a": rows[0] + rows[1] * 3 ** 27 + rows[2] * 3 ** 54,
                      "9b": rows[3] + rows[4] * 3 ** 27 + rows[5] * 3 ** 54}
            x = triple[left] if left[0] == "9" else rows["abcdef".index(left[1])]
            want = S.dyadic(op, x, k, 81)
            base = 0 if target == "9a" else 3
            expected_rows = list(rows)
            for i in range(3):
                expected_rows[base + i] = S.wrap((want - S.wrap(want, 27 * i)) // 3 ** (27 * i), 27)
            if final["mode"] != "exit" or final["regs"][:6] != expected_rows or final["sp"] != 6561:
                failures += 1
                print(f"FAIL triple {lines[-2].strip()} with rows {rows}: expected {expected_rows}, got {final}")
    return failures, checked


def main():
    seed = int(os.environ.get("SEED", "1"))
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 300
    rng = random.Random(seed)
    failures = checked = 0
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "p.try"
        ter = pathlib.Path(tmp) / "p.ter"
        dump = pathlib.Path(tmp) / "d.jsonl"
        for i in range(count):
            regs = {r: row_value(rng) for r in ROWS}
            target, n = rng.choice([("1e", 9), ("2e", 18), ("3e", 27)])
            e = gen(rng, 3)
            try:
                want = value(e, n, regs)
                fault = None
            except ZeroDivisionError:
                want, fault = None, 4
            lines = ["Start"] + [f"    3{r} = {v}" for r, v in regs.items()] + [f"    {target} = {text(e)}", "    HALT"]
            src.write_text("\n".join(lines) + "\n")
            built = subprocess.run([TERRYC, str(src), "-o", str(ter)], capture_output=True, text=True)
            if built.returncode and fault and "division by zero in a constant" in built.stderr:
                checked += 1
                continue
            if built.returncode:
                failures += 1
                print(f"FAIL {i}: does not assemble: {built.stderr.strip()}\n  {lines[-2]}")
                continue
            subprocess.run([TAYLOR, "run", str(ter), "--memory", "6561", "--dump", str(dump)], capture_output=True)
            final = json.loads(dump.read_text().splitlines()[0])
            checked += 1
            got = S.wrap(final["regs"][4], n)
            ok = final["fault"] == 4 if fault else final["mode"] == "exit" and got == want
            if not ok:
                failures += 1
                print(f"FAIL {i}: {lines[-2].strip()} with {regs}: expected {want if not fault else 'DIVZERO'}, got {got} ({final['mode']})")
        triple_failures, triple_checked = triple_constants(rng, pathlib.Path(tmp))
    print(f"{checked - failures}/{checked} random expressions agree with the semantics")
    print(f"{triple_checked - triple_failures}/{triple_checked} triple expressions with a constant agree")
    sys.exit(1 if failures or triple_failures else 0)


if __name__ == "__main__":
    main()
