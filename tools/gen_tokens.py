import json
import os
import pathlib

root = pathlib.Path(__file__).resolve().parent.parent
isa_path = pathlib.Path(os.environ.get("ISA", root.parent / "taylor" / "spec" / "isa.json"))
isa = json.loads(isa_path.read_text())
mnemonics = sorted({i["mnemonic"] for i in isa["instructions"]} | set(isa["aliases"]))
tokens = {
    "language": "terry",
    "fileExtensions": [".try"],
    "lineComment": "#",
    "keywords": ["store", "load", "call", "goto", "gosub", "return", "push", "pop"],
    "sizes": ["tryte", "word", "triple", "const"],
    "reservedLabels": ["Continue", "End"],
    "mnemonics": mnemonics,
    "patterns": {
        "register": r"\b(?:[123][a-i]|9[a-c])\b",
        "label": r"\b[A-Z][A-Za-z0-9]*\b",
        "name": r"\b[a-z_][a-z0-9_]*\b",
        "decimal": r"\b[0-9]+\b",
        "ternary": r"\b0t[0-2]+\b",
        "balanced": r"\b0b[N01]+\b",
        "heptavintimal": r"\b0h[0-9A-HKMNPRTVXZa-hkmnprtvxz]+\b",
        "char": r"'(?:[^'\\]|\\.)'",
        "string": r'"(?:[^"\\]|\\.)*"',
    },
    "operators": ["<=>", "=~&", "=~|", "=**", "=/%", "=/+", "~&=", "~|=", "**=", "/%=", "/+=", "=&", "=|", "=^",
                  "~&", "~|", "**", "/%", "/+", "+/", "-/", "%|", "%/", "%-", "/\\", "\\/", "<=", ">=", "==", "!=",
                  "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "+", "-", "*", "/", "%", "&", "|", "^", "~", "<",
                  ">", "=", ":", "?", "@"],
}
(root / "spec" / "tokens.json").write_text(json.dumps(tokens, indent=1) + "\n")
