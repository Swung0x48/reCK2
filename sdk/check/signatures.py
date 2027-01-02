"""The public interface of CK2's headers with the patches of sdk/patches against the one without them.

    python sdk/check/signatures.py --ck2 <clone of CK2> --headers DIR/engine/src/submodule/Ballanced/Source/CK2/include
                                   [--allow sdk/check/signatures.tsv]

A host is one source for CK2 and for reCK2, so what it can name has to stay: every function, method, field, type and
enumerator that a header declares for everybody, with its parameters and their defaults, its type and its constness.
So has what it declares for classes made from its own: a protected member is compared as well, and says that it is one.
The headers without patches are those of the commit in sdk/inputs.txt, from the clone; the patched ones are in the
sources that sdk/engine.py makes. The classes of sdk/ck take the place of some of CK2's: members.py compares those.

signatures.tsv lists the differences that are wanted, each with its reason. Anything else fails, as does a row there
that no longer names a difference. Lists of parameters are compared as they are written, with the parameters' names.
Both sides of an #if count. What a macro makes is not seen.
Exit status 0: no difference but the listed ones.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import inputs  # noqa: E402  (../inputs.py)

TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|[\w.]+|::|->|<<|\+\+|--|&&|\|\||[=!<>|&+*/-]=|.', re.S)
IGNORED = {"DLL_EXPORT", "inline", "extern"}  # as `virtual`, `static` and `explicit` are not
CLOSING = {"(": ")", "{": "}", "[": "]"}


def tokens(text):
    text = re.sub(r"/\*.*?\*/|//[^\n]*", " ", text.replace("\r\n", "\n"), flags=re.S)
    text = re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)
    return [t for t in TOKEN.findall(text) if not t.isspace()]


def skip(ts, i):
    """Behind the bracket that closes the one at i."""
    open_, close, depth = ts[i], CLOSING[ts[i]], 0
    while True:
        depth += (ts[i] == open_) - (ts[i] == close)
        i += 1
        if not depth:
            return i


def words(ts):
    text = " ".join(t for t in ts if t not in IGNORED)
    text = re.sub(r" ?(::|[(\[<]) ?", r"\1", text)
    text = re.sub(r" ([,)\]>])", r"\1", text)
    text = re.sub(r"(~|\boperator) ", r"\1", text)
    return re.sub(r"([*&]) (?=[\w*&])", r"\1", text)


def name_of(ts):
    """What a declaration declares: the word before its parameters, its operator, or its last word."""
    if ts[0] == "using":  # a name of a base, operators included
        return " ".join(ts)
    if "operator" in ts:
        i = ts.index("operator")
        return " ".join(ts[i:ts.index("(", i + 2)])
    if "typedef" in ts and "(" in ts and ts[ts.index("(") + 1] == "*":
        return ts[ts.index("(") + 2]
    if "(" in ts:
        i = ts.index("(")
        return ("~" if i > 1 and ts[i - 2] == "~" else "") + ts[i - 1]
    end = next((i for i, t in enumerate(ts) if t in "=[:"), len(ts))
    return ts[end - 1] if end else ""


def without_initializers(ts):
    """A constructor's head without what it sets its members to."""
    depth = 0
    for i, t in enumerate(ts):
        depth += (t == "(") - (t == ")")
        if t == ":" and not depth and ")" in ts[:i]:
            return ts[:i]
    return ts


def counts(head):
    """A friend function is for everybody, a friend class is not."""
    return head and (head[0] != "friend" or "(" in head)


def declarations(ts, scope="", access="public"):
    """Yields (scope, name, text) of everything in these tokens that is not private; of what is protected, text says so."""
    def declared(name, text):
        return scope, name, f"protected {text}" if access == "protected" else text

    i, start = 0, 0
    while i < len(ts):
        t = ts[i]
        if t in ("public", "protected", "private") and ts[i + 1] == ":" and i == start:
            access = t
            i = start = i + 2
        elif t in "([" and len(t) == 1:
            i = skip(ts, i)
        elif t == ";":
            head = [x for x in ts[start:i] if x not in IGNORED]
            if access != "private" and counts(head):
                yield declared(name_of(head), words(head))
            i = start = i + 1
        elif t == "{":
            head, body, i = [x for x in ts[start:i] if x not in IGNORED], ts[i + 1:skip(ts, i) - 1], skip(ts, i)
            kind = next((x for x in head if x in ("class", "struct", "union", "enum", "namespace")), None)
            if not head or head[0].startswith('"'):  # extern "C"
                yield from declarations(body, scope, access)
                start = i
            elif kind and "(" not in head:
                after = ts[i:ts.index(";", i)] if kind != "namespace" else []
                k = head.index(kind)
                name = head[k + 1] if len(head) > k + 1 else after[0] if after else ""
                inner = f"{scope}{name}: " if name else scope
                if access != "private" and kind != "namespace":
                    yield declared(name or kind, words(head + after))
                if access != "private" and kind == "enum":
                    for row in re.split(r" ?, ?", words(body)):
                        if row:
                            yield inner, row.split()[0], row
                elif access != "private":
                    # A union without a name has the access that it stands in itself.
                    yield from declarations(body, inner, "private" if kind == "class" else "public" if name else access)
                i = start = i + len(after) + (kind != "namespace")
            elif "=" in head and "(" not in head:  # a field's value: up to the semicolon
                continue
            else:  # a function with its body
                head = without_initializers(head)
                if access != "private" and counts(head):
                    yield declared(name_of(head), words(head))
                i += i < len(ts) and ts[i] == ";"
                start = i
        else:
            i += 1


def differences(before, after):
    """Rows (header, before, after) of two {header: text}; nothing on one side is '-'."""
    rows = []
    for header in sorted(before.keys() | after.keys()):
        if header not in before or header not in after:
            rows.append((header, *(("-", "a new header") if header in after else ("the header", "-"))))
            continue
        old, new = ({f"{d[0]}\t{d[1]}\t{d[2]}": None for d in declarations(tokens(side[header]))}
                    for side in (before, after))
        gone, came = ([row.split("\t") for row in a if row not in b] for a, b in ((old, new), (new, old)))
        for scope, name, text in gone:
            match = next((c for c in came if c[:2] == [scope, name]), None)
            if match:
                came.remove(match)
            rows.append((header, scope + text, scope + match[2] if match else "-"))
        rows += [(header, "-", scope + text) for scope, _, text in came]
    return rows


def pinned(clone):
    """{header: text} of CK2's include folder at the commit of inputs.txt."""
    def git(*a):
        return subprocess.run(["git", "-C", str(clone), *a], check=True, capture_output=True).stdout
    commit = inputs.COMMIT["CK2"]
    names = git("ls-tree", "--name-only", f"{commit}:include").decode().split()
    return {n: git("show", f"{commit}:include/{n}").decode("utf-8", "replace") for n in names if n.endswith(".h")}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--ck2", type=Path, required=True)
    p.add_argument("--headers", type=Path, required=True)
    p.add_argument("--allow", type=Path, default=HERE / "signatures.tsv")
    a = p.parse_args()
    after = {h.name: h.read_text(encoding="utf-8", errors="replace") for h in a.headers.glob("*.h")}
    before = pinned(a.ck2)
    allowed = {}
    for line in a.allow.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            header, old, new, reason = line.split("\t")
            assert reason, line
            allowed[header, old, new] = reason
    found = differences(before, after)
    wrong = [row for row in found if row not in allowed]
    stale = [row for row in allowed if row not in found]
    for what, rows in (("not listed", wrong), ("listed, but there is no such difference", stale)):
        for header, old, new in rows:
            print(f"{what}: {header}\n    {old}\n    {new}")
    count = sum(len(list(declarations(tokens(t)))) for t in before.values())
    print(f"signatures: {count} declarations in {len(before)} headers, {len(found)} differences, "
          f"{len(wrong)} not listed, {len(stale)} rows without one")
    return 1 if wrong or stale else 0


if __name__ == "__main__":
    sys.exit(main())
