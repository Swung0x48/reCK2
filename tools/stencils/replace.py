"""Reuse a generated table while recompiling a single site. Its code and fixups
can be smaller than before without moving the following rows. Keep the original
entry point and engine table, so the calling convention and slots must agree.
"""

import re
import sys


def numbers(s):
    return [int(v) for v in re.findall(r"-?\d+", s)]


def read(text, said, site):
    fields = dict(re.findall(r"constexpr [\w* ]+ (\w+)\[\] = \{\n(.*?)^\};", text, re.M | re.S))
    head = re.search(r'StencilSet set = \{\n\s+"(.*?)",\n\s+R"\((.*?)\)",\n\s+"(.*?)", ".*?",\n\s+"(.*?)"', text)
    engine, options, fixed, compiler = head.groups()
    if engine.partition("-")[2] != said["engine"].partition("-")[2] or options != said["options"] or fixed != said["fixed"]:
        sys.exit("the old table is for another target, options or steps")
    if compiler != said["compiler"]:
        said["compiler"] = f'{compiler}, {site} by {said["compiler"]}'
    forms = re.findall(r'"(.*?)"', fields["Forms"])
    changed = {f"site_{i}" for i, f in enumerate(forms) if f.startswith(site + ": ")}
    new = {f"site_{i}" for i, f in enumerate(said["forms"]) if f.startswith(site + ": ")}
    if not new or not new <= changed or any(f != said["forms"][i] for i, f in enumerate(forms) if f"site_{i}" not in changed):
        sys.exit("only the replaced site may differ, at the same index")

    def holes(name):
        return [(int(a), int(b), w, h, int(n)) for a, b, w, h, n in re.findall(
            r"\{(\d+), (-?\d+), What::(\w+), How::(\w+), (\d+)\}", fields[name])]

    def stack(name):
        return [tuple(numbers(s)) for s in re.findall(r"\{[^{}]+\}", fields.get(name, ""))]

    rows = {line.split('"')[1]: line.strip().removesuffix(",") for line in fields["Rows"].splitlines()}
    code = bytearray(numbers(fields["Code"]))
    fixups, depths = holes("Holes"), stack("Stacks")
    for name in changed:
        for part in re.findall(r"\{([^{}]+)\}", rows[name]):
            at, size, first, count, offset, length = numbers(part)
            code[at:at + size] = bytes(size)
            fixups[first:first + count] = [(0, 0, "Value", "Absolute32", 0)] * count
            depths[offset:offset + length] = [(0, 0)] * length
    imports = [(int(a), n) for a, n in re.findall(r'\{(\d+), "(.*?)"\}', fields["Imports"])]
    executable, start = map(int, re.search(r" Support, (\d+), (\d+), SupportHoles", text).groups())
    support = bytearray(numbers(fields["Support"]))
    relocations = holes("SupportHoles")
    # The first data address in reck2_start is the destination of its engine table copy.
    engine_at = next(add for at, add, _, _, _ in relocations if at >= start and add >= executable)
    end = max(at + 8 for at, _ in imports)
    if any(support[end:executable]):
        sys.exit("unexpected code after the import jumps")
    return dict(rows=rows, code=code, holes=fixups, stack=depths, data=support[executable:], text=support[:end],
                executable=executable, start=start, engine=engine_at, imports=imports, relocations=relocations,
                support_stack=stack("SupportStack"), new=new)


def merge(old, names, generated, code, holes, stacks):
    rows = old["rows"]
    for row in generated:
        name = row.split('"')[1]
        # Hot and cold parts are consecutive. Reuse both spans, appending only if a span grew.
        def parts(r):
            return [numbers(p) for p in re.findall(r"\{([^{}]+)\}", r)]
        original, fresh = parts(rows[name]), parts(row)
        for i, (base, incoming) in enumerate(zip((old["code"], old["holes"], old["stack"]), (code, holes, stacks))):
            slot = i * 2
            begin = fresh[0][slot]
            count = sum(p[slot + 1] for p in fresh)
            where = original[0][slot] if count <= sum(p[slot + 1] for p in original) else len(base)
            base[where:where + count] = incoming[begin:begin + count]
            for part in fresh:
                part[slot] += where - begin
        for before, after in zip(parts(row), fresh):
            row = row.replace(str(before)[1:-1] + ",", str(after)[1:-1] + ",", 1)
        rows[name] = row
    return [rows[name] for name in names], old["code"], old["holes"], old["stack"]
