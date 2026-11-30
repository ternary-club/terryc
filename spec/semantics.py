def half(n):
    return (3 ** n - 1) // 2


def wrap(x, n):
    return (x + half(n)) % (3 ** n) - half(n)


def digits(x, n):
    out = []
    for _ in range(n):
        d = wrap(x, 1)
        out.append(d)
        x = (x - d) // 3
    return out


def from_digits(ds):
    return sum(d * 3 ** i for i, d in enumerate(ds))


def sign(x):
    return (x > 0) - (x < 0)


def tritwise(f, x, y, n):
    return from_digits([f(a, b) for a, b in zip(digits(x, n), digits(y, n))])


def monadic(f, x, n):
    return from_digits([f(a) for a in digits(x, n)])


def trunc_div(x, y):
    q = abs(x) // abs(y)
    return q if (x < 0) == (y < 0) else -q


TRITWISE = {
    "&": lambda a, b: min(a, b),
    "|": lambda a, b: max(a, b),
    "~&": lambda a, b: -min(a, b),
    "~|": lambda a, b: -max(a, b),
    "^": lambda a, b: -(a * b),
    "**": lambda a, b: sign(a + b),
    "/%": lambda a, b: a if a == b else 0,
    "/+": lambda a, b: wrap(a + b, 1),
}

MONADIC = {
    "-": lambda x, n: wrap(-x, n),
    "~": lambda x, n: wrap(-x, n),
    "+/": lambda x, n: wrap(x + 1, n),
    "-/": lambda x, n: wrap(x - 1, n),
    "%|": lambda x, n: monadic(lambda a: 1 if a == 1 else -1, x, n),
    "%/": lambda x, n: monadic(lambda a: 1 if a == 0 else -1, x, n),
    "%-": lambda x, n: monadic(lambda a: 1 if a == -1 else -1, x, n),
    "/\\": lambda x, n: monadic(lambda a: max(a, 0), x, n),
    "\\/": lambda x, n: monadic(lambda a: min(a, 0), x, n),
}


def dyadic(op, x, y, n):
    x, y = wrap(x, n), wrap(y, n)
    if op == "+":
        return wrap(x + y, n)
    if op == "-":
        return wrap(x - y, n)
    if op == "*":
        return wrap(x * y, n)
    if op in ("/", "%"):
        if y == 0:
            raise ZeroDivisionError
        q = trunc_div(x, y)
        return q if op == "/" else x - q * y
    if op == "<=>":
        return sign(x - y)
    if op.startswith("=") and op[1:] in TRITWISE:
        return sign(tritwise(TRITWISE[op[1:]], x, y, n))
    return tritwise(TRITWISE[op], x, y, n)


def quaternary(condition, outcomes):
    return outcomes[sign(condition)]
