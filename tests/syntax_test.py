import json
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TERRYC = os.environ.get("TERRYC", str(ROOT / "build" / "terryc"))
CORPUS = pathlib.Path(os.environ.get("CONFORMANCE", ROOT.parent / "taylor" / "conformance"))


def diagnostics(path):
    out = subprocess.run([TERRYC, str(path), "--json", "--check"], capture_output=True, text=True)
    return out.returncode, json.loads(out.stdout)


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
        m = re.match(r"# error: (\d+):(\d+) (.*)", path.read_text().splitlines()[0])
        want = {"line": int(m.group(1)), "column": int(m.group(2)), "message": m.group(3)}
        code, diags = diagnostics(path)
        if code != 1 or want not in diags:
            failures += 1
            print(f"FAIL reject {path.name}: expected {want}, got {diags}")
    total = len(accept) + len(reject)
    print(f"{total - failures}/{total} syntax cases pass")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
