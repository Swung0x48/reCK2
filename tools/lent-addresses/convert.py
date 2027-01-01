#!/usr/bin/env python3
"""Rewrites a block library's calls for an address of script state to the handles of its CKLent.h.

    convert.py [--dry] FOLDER|FILE...

    T *p = (T *)x->GetWriteDataPtr();                    auto p = CKWrite<T>(x);
    CKSTRING s = (CKSTRING)b->GetInputParameterReadDataPtr(0);    auto s = CKReadInput<char>(b, 0);   and f(s) -> f(s.CStr())
    *(T *)x->GetReadDataPtr()                            *CKRead<T>(x)
    T *p = ...; if (!p) p = "";   (a text)               auto p = CKRead<char>(x).Or("");
    f((CKSTRING)x->GetReadDataPtr())                     f(CKRead<char>(x).CStr())

For a merge of upstream: take upstream's version of these lines, run this again, and repair by hand what the compiler still
refuses. What is not one of the patterns is left as it is; a second run changes nothing. Lines made by hand carry the
comment "by hand". Prints per library: converted, left."""
import re, sys
from collections import Counter
from pathlib import Path

FORMS = {"GetReadDataPtr": "CKRead", "GetWriteDataPtr": "CKWrite", "GetInputParameterReadDataPtr": "CKReadInput",
         "GetOutputParameterWriteDataPtr": "CKWriteOutput", "GetLocalParameterReadDataPtr": "CKReadLocal",
         "GetLocalParameterWriteDataPtr": "CKWriteLocal"}
RAW = re.compile(r"(?:->|\.)(?:%s)\(" % "|".join(FORMS))
CALL = r"(?P<of>\w+)->(?P<form>%s)\((?P<args>[^()]*)\)" % "|".join(FORMS)
TYPE = r"(?:const\s+)?[\w:]+(?:\s*\*)*?"
CAST = r"\(\s*(?P<type>CKSTRING|%s\s*\*)\s*\)\s*" % TYPE
TEXT = ("char", "CKSTRING")
DECLARED = re.compile(r"(?P<left>(?:CKSTRING|%s\s*\*)\s*(?P<name>\w+)\s*=\s*)%s%s;" % (TYPE, CAST, CALL))
VALUE = re.compile(r"\*\s*(?P<open>\(\s*)?%s%s(?(open)\s*\))" % (CAST, CALL))
OR = re.compile(r'\s*if\s*\(\s*!\s*(?P<name>\w+)\s*\)\s*(?P=name)\s*=\s*(?P<none>"[^"\n]*")\s*;')
ARGUMENT = re.compile(r"(?P<before>[(,]\s*)%s%s(?=\s*[,)])" % (CAST, CALL))
ARGUMENT_IN = re.compile(r"(?P<before>\(\s*)\(\s*%s%s\s*\)(?=\s*\))" % (CAST, CALL))


def blanked(text):
    """The text with comments and literals blank, every other character at its place."""
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'',
                  lambda m: re.sub(r"[^\n]", " ", m[0]), text, flags=re.S)


def lent(m):
    """The handle's form of a call, and the type it holds."""
    kind = m["type"].strip()
    kind = "char" if kind == "CKSTRING" else re.sub(r"^const\s+", "", kind[:-1].strip())
    args = ", ".join(a for a in (m["of"], m["args"].strip()) if a)
    return f"{FORMS[m['form']]}<{kind}>({args})", kind


def scope_end(code, at):
    depth = 0
    for i in range(at, len(code)):
        depth += {"{": 1, "}": -1}.get(code[i], 0)
        if depth < 0:
            return i
    return len(code)


def declaration(text, code, m):
    """The text with one declaration converted, or None: the pointer is used as something a handle is not."""
    new, kind = lent(m)
    name = m["name"]
    end = scope_end(code, m.end())
    none = OR.match(text, m.end())
    after_it = none.end() if none and none["name"] == name and kind == "char" else m.end()
    by = f".Or({none['none']})" if after_it != m.end() else ""
    edits = [(m.start(), after_it, f"auto {name} = {new}{by};")]
    for use in re.finditer(r"(?<![\w.>])%s\b" % name, code[after_it:end]):
        a, b = after_it + use.start(), after_it + use.end()
        before, after = code[:a].rstrip(), code[b:].lstrip()
        value = re.search(r"(?:^|[^\w\s>])\s*\*$", before)  # *name, and no type before it
        if value and not re.match(r"\+(?!\+|=)|-(?![->=])", after):
            continue
        if re.search(r"\w$", before) and not re.search(r"\b(?:else|do|case)$", before):
            return None  # handed out, or another variable of that name
        if re.match(r"=(?!=)|\+\+|--|\+(?!\+)|-(?![->])", after) or before.endswith(("++", "--")) or re.search(r"[\w>]\s*(?:\*+|(?<!&)&)$", before) and re.match(r"[=;,)]", after):
            return None  # another pointer's value, arithmetic, or a pointer of that name
        if kind == "char" and re.search(r"\+=$|\bXString\s+\w+\s*=$", before) and after.startswith(";"):
            edits.append((b, b, ".CStr()"))
            continue
        if re.search(r"(?<![=!<>])=$", before) and not after.startswith(("[", "->", "?")):
            return None  # kept by another name
        asked = re.search(r"\b(?:if|while)\s*\($", before) and after.startswith(")")
        if kind == "char" and before.endswith("?") and after.startswith(":"):
            edits.append((b, b, ".CStr()"))
        elif before.endswith(("(", ",", "<<")) and after.startswith((")", ",", ";", "<<")) and not asked:
            if kind != "char":
                return None  # handed on whole
            edits.append((b, b, ".CStr()"))
    for a, b, by in reversed(edits):
        text = text[:a] + by + text[b:]
    return text


def convert(text):
    done = 0
    at = 0
    while m := DECLARED.search(blanked(text), at):
        new = declaration(text, blanked(text), m)
        at = m.start() + 1 if new else m.end()
        if new:
            text, done = new, done + 1
    for pattern, by in ((VALUE, lambda m: "*" + lent(m)[0]),
                        (ARGUMENT_IN, lambda m: m["before"] + lent(m)[0] + ".CStr()"),
                        (ARGUMENT, lambda m: m["before"] + lent(m)[0] + ".CStr()")):
        for m in reversed(list(pattern.finditer(blanked(text)))):
            if pattern is VALUE or lent(m)[1] == "char":
                text, done = text[:m.start()] + by(m) + text[m.end():], done + 1
    return text, done


def with_include(text, path, root):
    header = "/".join([".."] * (len(path.relative_to(root).parts) - 1) + ["CKLent.h"])
    if re.search(r'#include "[./]*CKLent\.h"', text):
        return text
    at = place = 0  # behind the first includes, before any code and any #if
    for line, seen in zip(text.splitlines(True), blanked(text).splitlines(True)):
        if seen.strip() and not re.match(r"\s*#\s*(include|define|ifndef|pragma)\b", seen):
            break
        place += len(line)
        if re.match(r"\s*#\s*include\b", seen):
            at = place
    return text[:at] + f'#include "{header}"\n' + text[at:]


def main():
    dry = "--dry" in sys.argv
    made, left = Counter(), Counter()
    for given in (Path(a).resolve() for a in sys.argv[1:] if a != "--dry"):
        # A library of its own (physics_RT) lies in the blocks' folder when it is built.
        root = next((p for p in (given, *given.parents) if (p / "CKLent.h").exists()), given.parent)
        for path in [given] if given.is_file() else sorted(given.rglob("*")):
            if path.suffix not in (".cpp", ".h") or "tests" in path.parts or path.name == "CKLent.h":
                continue
            raw = path.read_bytes()
            text = raw.decode("utf-8", "surrogateescape")
            if not RAW.search(blanked(text)):
                continue
            crlf = "\r\n" in text
            new, done = convert(text.replace("\r\n", "\n"))
            library = path.relative_to(root).parts[0] if len(path.relative_to(root).parts) > 1 else root.name
            made[library] += done
            for m in RAW.finditer(blanked(new)):
                left[library] += 1
                line = new.count("\n", 0, m.start())
                print(f"left: {path.relative_to(root).as_posix()}:{line + 1}: {new.split(chr(10))[line].strip()}")
            if done and not dry:
                new = with_include(new, path, root)
                path.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8", "surrogateescape"))
    for library in sorted(made | left):
        print(f"{library:28} converted {made[library]:4}  left {left[library]:4}")
    print(f"{'all':28} converted {sum(made.values()):4}  left {sum(left.values()):4}")


if __name__ == "__main__":
    main()
