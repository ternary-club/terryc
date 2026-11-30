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
DYADIC = ["+", "-", "*", "/", "%", "&", "|", "^", "~&", "~|", "**", "/%", "/+", "=&", "=|", "=^", "=**", "=/%", "<=>"]
REGS = ["3a", "3b", "3c", "3d"]


def gen(rng, depth):
    roll = rng.random()
    if depth == 0 or roll < 0.3:
        if rng.random() < 0.5:
            return ("num", rng.randint(-60, 60))
        return ("reg", rng.choice(REGS))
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
        return S.wrap(regs[e[1]], n)
    if k == "par":
        return value(e[1], n, regs)
    if k == "un":
        return S.MONADIC[e[1]](value(e[2], n, regs), n)
    if k == "quat":
        cond = value(e[1], 27, regs)
        return value({-1: e[2], 0: e[3], 1: e[4]}[S.sign(cond)], n, regs)
    return S.dyadic(e[1], value(e[2], n, regs), value(e[3], n, regs), n)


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
            regs = {r: rng.randint(-500, 500) for r in REGS}
            target, n = rng.choice([("1e", 9), ("2e", 18), ("3e", 27)])
            e = gen(rng, 3)
            try:
                want = value(e, n, regs)
                fault = None
            except ZeroDivisionError:
                want, fault = None, 4
            lines = ["Start"] + [f"    {r} = {v}" for r, v in regs.items()] + [f"    {target} = {text(e)}", "    HALT"]
            src.write_text("\n".join(lines) + "\n")
            built = subprocess.run([TERRYC, str(src), "-o", str(ter)], capture_output=True, text=True)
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
    print(f"{checked - failures}/{checked} random expressions agree with the semantics")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
