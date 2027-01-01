"""The members of the script side's classes: what the API map, the other implementation's headers and reCK2's say.

    members.py --headers <CK2 checkout>/include --own sdk/ck --map docs/spec/ck-api-map.tsv [--unit member_check.cpp]

Three questions, asked of the public part of the classes in sdk/ck:
  - has every member of the other implementation a row in the map, and every row a member?
  - does reCK2's header declare each one word for word, defaults and `virtual` included?
  - with --unit: a C++ file that names every one with its exact type. Compiled against a header folder it says that
    the folder has them; linked, that they have bodies (`extern` keeps the pointers in the object file).
Exit status 0: yes to both.
"""
import argparse
import re
import sys
from pathlib import Path

MEMBER = re.compile(r"(?P<what>virtual |static |)(?P<type>.*?)(?P<name>~?\w+)\((?P<parameters>.*)\)$")


def public_part(text, name):
    """The public declarations of class `name`, one string each, without comments, bodies and line breaks."""
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    body = re.search(r"class " + name + r"\b[^;{]*\{(.*?)\n\};", text, re.S)[1]
    while re.search(r"\{[^{}]*\}", body):
        body = re.sub(r"\s*\{[^{}]*\}", ";", body)
    public, result = False, []
    for declaration in re.split(r";|(?<=public:)|(?<=protected:)|(?<=private:)", body):
        declaration = re.sub(r" ?([*&]) ?", r" \1", " ".join(declaration.split())).replace("DLL_EXPORT ", "")
        if declaration.endswith(":"):
            public = declaration == "public:"
        elif public and declaration and not declaration.startswith("friend "):
            result.append(declaration)
    return result


def without_defaults(parameters):
    return re.sub(r" = [^,]*", "", parameters)


def key(name, declaration):
    """What the map writes in its columns `method` and `parameters`; a field has no parameters."""
    m = MEMBER.match(declaration)
    return (name, m["name"], m["parameters"]) if m else (name, declaration.split()[-1].lstrip("*&"), "(field)")


def named(name, declaration):
    """One line of the unit."""
    m = MEMBER.match(declaration)
    if not m:
        field = declaration.split()[-1].lstrip("*&")
        type_ = declaration.removeprefix("static ")[:-len(field)].strip()
        return f"static_assert(std::is_same_v<decltype({name}::{field}), {type_}>);"
    parameters = without_defaults(m["parameters"])
    if m["name"] == name:
        given = m["parameters"].split(", ")
        shorter = [i for i, p in enumerate(given) if " = " in p]
        forms = [parameters] + [without_defaults(", ".join(given[:i])) for i in shorter]
        return "\n".join(f"static_assert(makes<{name}, void({form})>);" for form in forms)
    if m["name"].startswith("~"):
        return f"static_assert(std::has_virtual_destructor_v<{name}>);"
    kind = "*" if m["what"] == "static " else f"{name}::*"
    return f"extern const auto member_{{}} = static_cast<{m['type'].strip()} ({kind})({parameters})>(&{name}::{m['name']});"


UNIT_HEAD = """// Written by sdk/check/members.py from docs/spec/ck-api-map.tsv and the other implementation's headers.
#include <type_traits>

#include "CKAll.h"

template <class C, class F>
inline constexpr bool makes = false;
template <class C, class... A>
inline constexpr bool makes<C, void(A...)> = std::is_constructible_v<C, A...>;

"""


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--headers", type=Path, required=True)
    p.add_argument("--own", type=Path, required=True)
    p.add_argument("--map", type=Path, required=True)
    p.add_argument("--unit", type=Path)
    a = p.parse_args()
    classes = sorted(h.stem for h in a.own.glob("*.h"))
    rows = [line.split("\t") for line in a.map.read_text(encoding="utf-8").splitlines()[1:]]
    rows = {(r[0], r[1], re.sub(r" ?([*&]) ?", r" \1", r[2])) for r in rows if r[0] in classes}

    wrong, unit, members = [], [], set()
    for name in classes:
        theirs = public_part((a.headers / f"{name}.h").read_text(encoding="utf-8", errors="replace"), name)
        own = (a.own / f"{name}.h").read_text(encoding="utf-8")
        ours = public_part(own.replace("CK_RAW_ADDRESSES:", "public:"), name)  # but for blocks (reck2/blocks/lend.hpp)
        for declaration in theirs:
            members.add(key(name, declaration))
            unit.append(named(name, declaration).replace("{}", str(len(unit))))
            if declaration not in ours:
                wrong.append(f"not in sdk/ck/{name}.h: {declaration}")
    wrong += [f"no row in the map: {' '.join(m)}" for m in sorted(members - rows)]
    wrong += [f"a row without a member: {' '.join(r)}" for r in sorted(rows - members)]
    if a.unit:
        a.unit.write_text(UNIT_HEAD + "\n".join(unit) + "\n\nint main() {}\n", encoding="utf-8", newline="\n")
    print(f"members: {len(members)} in {len(classes)} classes, {len(rows)} rows, {len(wrong)} wrong", *wrong,
          sep="\n  ")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
