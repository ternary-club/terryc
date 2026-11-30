import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
TERRYC = os.environ.get("TERRYC", str(ROOT / "build" / "terryc"))
CORPUS = pathlib.Path(os.environ.get("CONFORMANCE", ROOT.parent / "taylor" / "conformance"))


def diagnostics(path):
    out = subprocess.run([TERRYC, str(path), "--json", "--check"], capture_output=True)
    try:
        return out.returncode, json.loads(out.stdout.decode())
    except ValueError:
        return out.returncode, f"invalid JSON {out.stdout[:200]!r}"


def chain(terms):
    return "Start\n    3a = " + " + ".join(["3b"] * terms) + "\n"


def statements(count):
    return "Start\n" + "".join(f"    3a = 3b + {i % 1000}\n" for i in range(count))


GENERATED = [
    ("deep_parentheses", "Start\n    3a = " + "(" * 20000 + "1" + ")" * 20000 + "\n",
     "this expression nests deeper than 256 levels", 10),
    ("long_operator_chain", chain(300000), "this expression nests deeper than 256 levels", 10),
    ("long_prefix_chain", "Start\n    3a = " + "-" * 20000 + "1\n", "this expression nests deeper than 256 levels", 10),
    ("chain_at_the_limit", chain(256), None, 10),
    ("constant_with_long_chain", "const k = " + " + ".join(["1"] * 100) + "\nStart\n    3a = k\n", None, 10),
    ("long_constant_chain", "const c0 = 1\n" + "".join(f"const c{i} = c{i - 1} + 1\n" for i in range(1, 2000)) +
     "Start\n    3a = c1999\n", None, 10),
    ("constants_nested_through_later_ones", "".join(f"const c{i} = " + "-" * 250 + f"c{i + 1}\n" for i in range(250)) +
     "const c250 = 1\nStart\n    3a = c0\n", "constant definitions nest deeper than 1024 levels", 10),
    ("many_huge_arrays", "".join(f"triple x{i}[14348907]\n" for i in range(9000)) + "Start\n    HALT\n",
     "the program does not fit in 14348907 trytes of memory", 10),
    ("twenty_huge_arrays", "".join(f"triple x{i}[14348907]\n" for i in range(20)) + "Start\n    HALT\n",
     "the program does not fit in 14348907 trytes of memory", 10),
    ("forty_thousand_statements", statements(40000), None, 5),
]


def generated(tmp):
    failures = 0
    for name, source, message, seconds in GENERATED:
        path = pathlib.Path(tmp) / f"{name}.try"
        path.write_text(source)
        start = time.monotonic()
        code, diags = diagnostics(path)
        elapsed = time.monotonic() - start
        if message is None:
            ok = code == 0 and diags == []
        else:
            ok = code == 1 and isinstance(diags, list) and any(d["message"] == message for d in diags)
        if not ok or elapsed > seconds:
            failures += 1
            shown = diags[:3] if isinstance(diags, list) else diags
            print(f"FAIL generated {name}: exit {code} after {elapsed:.1f} s, {shown}")
    return failures


def main():
    failures = 0
    accept = sorted((ROOT / "tests" / "syntax" / "accept").glob("*.try")) + sorted(CORPUS.glob("*.try"))
    for path in accept:
        code, diags = diagnostics(path)
        if code != 0:
            failures += 1
            print(f"FAIL accept {path.name}: {diags}")
    reject = sorted((ROOT / "tests" / "syntax" / "reject").glob("*.try"))
    for path in reject:
        m = re.match(r"# error: (\d+):(\d+) (.*)", path.read_bytes().decode(errors="replace").splitlines()[0])
        want = {"line": int(m.group(1)), "column": int(m.group(2)), "message": m.group(3)}
        code, diags = diagnostics(path)
        if code != 1 or not isinstance(diags, list) or want not in diags:
            failures += 1
            print(f"FAIL reject {path.name}: expected {want}, got {diags}")
    with tempfile.TemporaryDirectory() as tmp:
        failures += generated(tmp)
    total = len(accept) + len(reject) + len(GENERATED)
    print(f"{total - failures}/{total} syntax cases pass")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
