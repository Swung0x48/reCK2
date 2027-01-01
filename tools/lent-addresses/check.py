"""Whether foreign code keeps an address of script state that CK lent it, or writes through one it asked for reading.

    python tools/lent-addresses/check.py DIR... [--list]

DIR: folders of C++ sources, such as those of CKBuildingBlocks, physics_RT and the managers that an engine is made of
(sdk/inputs.txt). Folders called tests are left out. Ends with status 1 if something is found that no exception names.

Why: a snapshot copies what was marked as written (include/reck2/state/mark.hpp). CKParameter::GetWriteDataPtr and the like
mark a value when they give its address (state::lend). GetReadDataPtr does not. So an address is good for writing until the
next snapshot only, one that was asked for reading never, and whoever keeps one past the call it was asked for in would
write without a mark.

How: every call of such a function is looked for in the text. An address used on the spot is fine: read or written through,
compared, given to a function that only reads it. One put into a local variable is followed by its name to the end of the
function, through other local variables, and into functions of these sources that it is given to. It is found out when it is

    kept     assigned to anything but a local variable, returned, or given to a function that registers a callback
    written  (asked for reading) assigned through, or given to a function that writes there
    given    to a function that neither these sources nor READERS and WRITERS below explain

What it cannot see: this is no C++ parser. It goes by names and by one statement at a time, so an address hidden in a macro, in
a structure that is copied whole, in a lambda's captures, or put together from numbers passes unseen, and so does a method of
the object there that writes its own members and has a name that does not say so (READ_METHOD). The complete copy of a snapshot test finds
what slips through if a record plays it (docs/snapshots.md).
"""
import argparse
import collections
import re
import sys
from pathlib import Path

# Who may do what is found out here, and why: file, what it does, the variable or the call, reason.
VOID = "a void buffer, which counts as an address: no snapshot copies its bytes, so no mark is missed"
READ = "kept, and only read from there"
CALL_ONLY = "written in the call that asked for it, and GetReadDataPtr marks for the sake of these"
EXCEPTIONS = [
    # for a render callback
    ("TT_Gravity_RT/Behaviors/Sky.cpp", "kept", "efp_ptr", VOID),
    ("TT_Toolbox_RT/Behaviors/SkyAround.cpp", "kept", "efp", VOID),
    ("Visuals/Behaviors/MotionBlur.cpp", "kept", "GetLocalParameterReadDataPtr", VOID),
    ("WorldEnvironment/Behaviors/CloudsAround.cpp", "kept", "efp_ptr", VOID),
    ("WorldEnvironment/Behaviors/SkyAround.cpp", "kept", "efp_ptr", VOID),
    ("WorldEnvironment/Behaviors/SkyAroundCubeMap.cpp", "kept", "efp_ptr", VOID),

    ("Characters/Behaviors/UnlimitedController.cpp", "written", "params", VOID),
    ("Characters/Behaviors/UnlimitedController.cpp", "written", "Params", VOID),
    ("Interface/Behaviors/BitmapTextDisplay.cpp", "written", "bf", VOID),
    ("Logics/Behaviors/Calculator.cpp", "written", "nts", VOID),
    ("Logics/Behaviors/Calculator.cpp", "written", "stack", VOID),
    ("Logics/Behaviors/DoOp.cpp", "written", "opstructtmp", VOID),
    ("TT_Toolbox_RT/Behaviors/PMSMeshdeform.cpp", "written", "waveY", VOID),
    ("WorldEnvironment/Behaviors/SkyAroundCubeMap.cpp", "written", "efp_ptr", VOID),
    ("TT_Gravity_RT/Behaviors/SimpleShadowState.h", "kept", "data", "returned to the block's own call, which asks anew in each"),

    ("Interface/CKTextureFont.cpp", "kept", "string", "in a structure on the stack of the call"),
    ("Logics/Behaviors/ArrayGeneralFunctions.cpp", "kept", "s", "the key of a search in the same call"),
    ("Logics/Behaviors/ArrayGeneralFunctions.cpp", "kept", "GetReadDataPtr", "the key of a search in the same call"),
    ("Logics/Behaviors/Test.cpp", "kept", "GetReadDataPtr", "in an array on the stack of the call"),
    ("Narratives/Behaviors/SpriteLoader.cpp", "kept", "GetInputParameterReadDataPtr", READ),
    ("Narratives/Behaviors/TextureLoader.cpp", "kept", "GetInputParameterReadDataPtr", READ),

    ("Logics/Behaviors/ReverseString.cpp", "written", "string", CALL_ONLY),
    ("SnapshotSupport.h", "given", "at", CALL_ONLY),
    ("Snapshot/Internal.h", "kept", "key", "a number for a hash"),
    ("MeshModifiers/Behaviors/LODManager.cpp", "kept", "GetReadDataPtr", "returned to who asks in the same call"),
    ("MeshModifiers/Behaviors/LODManager.cpp", "written", "lo", CALL_ONLY),
]
# Functions of no source here that only read what an argument points to, and those that write to the first one.
READERS = {
    "XString", "CKPathMaker", "CKStrdup", "strlen", "strcmp", "strncmp", "stricmp", "_stricmp", "strnicmp", "memcmp", "sscanf", "atoi",
    "atof", "strstr", "strchr", "strrchr", "strtol", "strtod", "strdup", "sizeof", "fopen", "fwrite", "getenv", "TTToolboxString",
    "SetValue", "SetLocalParameterValue", "SetOutputParameterValue", "GetObjectByNameAndClass", "CreateObject", "SetName", "GetTypeFromName",
    "OutputToConsole", "OutputToConsoleEx", "OutputToConsoleExBeep", "FindRowIndex", "InsertColumn", "WriteElements", "SaveImage",
    "ChangeProjectDirectory", "OpenSection", "CloseSection", "ReadStringEntry", "GetEntryType", "ReadFloatEntry", "ReadIntegerEntry",
    "WriteStringEntry", "WriteIntegerEntry", "m_RegistryObserver", "VxCopyFile", "VxMakeDirectory", "VxDeleteFile", "VxFileExists",
    "VxDirectoryExists", "VxRemoveDirectory", "VxSetCurrentDirectory", "WriteToLogFile", "DrawText", "try_emplace", "is_pointer",
    "add", "Add", "Remove",  # of lists by name, which copy it: collision surfaces, arrays
    "set_nocoll_group_ident"}
WRITERS = {"memcpy", "memmove", "memset", "strcpy", "strncpy", "strcat", "sprintf", "snprintf", "_snprintf"}
READ_METHOD = re.compile(r"(?:Get|Has|Is|Valid|StringWidth|Draw|Mask|Magnitude|opfct)")
CALLBACK = re.compile(r"Call[bB]ack|SetAppData|SetArg")

CALL = re.compile(r"(?:->|\.)\s*(Get\w*?(Read|Write)DataPtr)\s*\(")
Found = collections.namedtuple("Found", "what file line name text")


def blank(text):
    """Comments and strings as spaces, every other character where it was."""
    spaces = lambda m: re.sub(r"[^\n]", " ", m[0])
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|^[ \t]*#[^\n]*(?:\\\n[^\n]*)*', spaces, text, flags=re.S | re.M)


def closing(text, at, pair="()"):
    depth = 0
    for i in range(at, len(text)):
        depth += (text[i] == pair[0]) - (text[i] == pair[1])
        if depth == 0:
            return i
    return len(text)


def split_arguments(text):
    parts, depth, last = [], 0, 0
    for i, c in enumerate(text):
        depth += (c in "([{<") - (c in ")]}>" and text[i - 1:i + 1] != "->")
        if c == "," and depth == 0:
            parts.append(text[last:i])
            last = i + 1
    return [*parts, text[last:]]


class Source:
    def __init__(self, path, name):
        self.path, self.name = path, name
        self.text = blank(path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n"))
        # The bodies of functions: the outermost braces behind a closing parenthesis.
        self.bodies = []
        for m in re.finditer(r"(\w+)\s*\(([^;{}]*)\)\s*(?:const\s*)?(?:noexcept\s*)?(?::[^;{}]*)?\{", self.text):
            if m[1] in ("if", "for", "while", "switch", "catch") or self.bodies and m.end() <= self.bodies[-1][1]:
                continue
            self.bodies.append((m.end() - 1, closing(self.text, m.end() - 1, "{}"), m[1], m[2]))

    def body(self, at):
        return next((b for b in self.bodies if b[0] < at < b[1]), (0, len(self.text), "?", ""))

    def line(self, at):
        return self.text.count("\n", 0, at) + 1


class Checker:
    def __init__(self, sources):
        self.sources = sources
        self.functions = collections.defaultdict(list)
        for s in sources:
            for begin, end, name, parameters in s.bodies:
                self.functions[name].append((s, begin, end, split_arguments(parameters)))
        self.found, self.counts, self.done = [], collections.Counter(), set()

    def report(self, what, s, at, name):
        begin = s.text.rfind("\n", 0, at) + 1
        self.found.append(Found(what, s.name, s.line(at), name, " ".join(s.text[begin:s.text.find("\n", at)].split())))

    def given(self, s, at, callee, method, index, reading, name):
        """The address is argument `index` of a call."""
        if CALLBACK.search(callee):
            return self.report("kept", s, at, name)
        if callee in WRITERS:
            if index == 0 and reading:
                self.report("written", s, at, name)
            return
        if callee in READERS:
            return
        known = [f for f in self.functions.get(callee, []) if index < len(f[3])]
        # The file's own, if it has one of that name. Of several methods in other files, nobody knows here which one it is.
        known = [f for f in known if f[0] is s] or ([] if method and len(known) > 1 else known)
        if not known:
            return self.report("given", s, at, name)
        for source, begin, end, parameters in known:
            parameter = parameters[index].split("=")[0]
            variable = re.search(r"(\w+)\s*$", parameter)
            if variable and re.search(r"[*&]|CKSTRING", parameter):
                self.follow(source, begin, end, variable[1], reading)

    def follow(self, s, begin, end, name, reading):
        """Everything done with the variable `name`, which holds the address, in this part of a function."""
        if (s.name, begin, name, reading) in self.done:
            return
        self.done.add((s.name, begin, name, reading))
        text, body = s.text, s.body(begin + 1)
        whole = text[body[0]:body[1]]
        # The variable gets another value, or another one has its name: no longer the address.
        if other := re.compile(rf"[;{{}}]\s*(?:(?:const\s+)?[\w:<>]+\s*[*&]*\s*)?\b{name}\s*=(?!=)|[\w>]\s*\*+\s*{name}\s*[;,]").search(text, begin, end):
            own = text[other.end():text.find(";", other.end())]
            end = other.start() + 1 if not re.search(rf"\b{name}\b", own) else text.find(";", other.end())
        for m in re.compile(rf"(?<![\w.>]){name}\b").finditer(text, begin, end):
            before, after = text[max(body[0], m.start() - 300):m.start()], text[m.end():end]
            statement = re.split(r"[;{}]", before)[-1]
            # The address itself, not what lies there: nothing but casts and parentheses around it.
            bare = re.match(r"\s*(?:\+\s*\w+\s*)?[;,)]", after)
            if not bare:
                through = re.match(r"\s*(?:(?:->|\.)\s*\w+|\[[^\]]*\]|\s)*\s*(?:=(?!=)|[-+*/|&^]=|<<=|>>=|\+\+|--)", after)
                method = re.match(r"\s*->\s*(\w+)\s*\(", after)
                starred = re.search(r"(?:^|[;{}(,=]|\s)\*\s*$", before) is not None
                plain = re.match(r"\s*=(?!=)", after)  # the variable gets another value
                if method:
                    if reading and not READ_METHOD.match(method[1]):
                        self.report("written", s, m.start(), name)
                elif reading and through and (starred or not plain) and not re.match(r"\s*(\+\+|--|[-+]=)", after) and not re.search(r"\bchar\s*$", before):
                    self.report("written", s, m.start(), name)
                continue
            if re.search(r"(?:\+\+|--)\s*\(?\s*\*\s*$", before) and reading:
                self.report("written", s, m.start(), name)
            if re.search(r"[*&]\s*$", statement) and re.search(r"(?:^|[(,=!&|?:+\-*/<>]|return)\s*[*&]\s*$", statement):
                continue  # *name: what lies there
            if re.match(r"\s*return\s*(?:\([\w\s:*]*\)\s*)?\(?$", statement):
                self.report("kept", s, m.start(), name)
            elif target := re.search(r"([\w\]\)>.\-:]+)\s*=\s*(?:\([\w\s:*]+\)\s*|(?:static|reinterpret)_cast<[^>]*>\s*\(\s*)*$", statement):
                self.assigned(s, m.start(), statement, target[1], whole, end, reading, name)
            else:
                self.argument(s, m.start(), body[0], reading, name)

    def assigned(self, s, at, statement, target, whole, end, reading, name):
        if re.search(rf"\bXString\s+{target}\b", whole):
            return  # a copy
        local = re.fullmatch(r"\w+", target) and re.search(rf"[\w>,]\s*[*&]+\s*(?:const\s+)?{target}\b|\b(?:auto|CKSTRING)\s+{target}\b", whole)
        if not local or re.search(rf"\bstatic\b[^;]*[*&]\s*{target}\b", whole):
            return self.report("kept", s, at, name)
        self.follow(s, s.text.find(";", at), end, target, reading)

    def argument(self, s, at, begin, reading, name):
        """Which call it stands in, if it does."""
        depth, index = 0, 0
        for i in range(at - 1, begin, -1):
            c = s.text[i]
            if c == ")":
                depth += 1
            elif c == "(":
                if depth == 0:
                    callee = re.search(r"(\w+)\s*(?:<[^<>()]*>\s*)?$", s.text[max(0, i - 80):i])
                    if made := re.search(r"\b(XString|CKPathMaker|VxVector)\s+\w+\s*$", s.text[max(0, i - 80):i]):
                        callee = made  # a variable, by its constructor
                    if callee and callee[1] not in ("if", "while", "for", "switch", "return", "static_assert"):
                        if callee[1].endswith("_cast"):
                            continue
                        return self.given(s, at, callee[1], callee[0] == callee[1] and s.text[max(0, i - 80):i][:callee.start()].rstrip().endswith(("->", ".")), index, reading, name)
                    if callee:
                        return
                else:
                    depth -= 1
            elif c == "," and depth == 0:
                index += 1
            elif c in ";{}":
                return

    def check(self):
        for s in self.sources:
            for m in CALL.finditer(s.text):
                function, reading = m[1], m[2] == "Read"
                self.counts["read" if reading else "write"] += 1
                body = s.body(m.start())
                over = closing(s.text, m.end() - 1) + 1
                begin = max(s.text.rfind(c, 0, m.start()) for c in ";{}") + 1
                before, after = s.text[begin:m.start()], s.text[over:]
                # What stands before the object that is asked: an assignment, casts, a star.
                head = re.sub(r"[\w.>\-\[\]]*(?:\([^()]*\))?$", "", before)
                if re.search(r"(?:^|[=(,!&|?:<>]|return)\s*\(?\s*\*\s*\(", head):  # the value, on the spot
                    if reading and re.match(r"\s*\)?\s*(?:=(?!=)|[-+*/|&]=)", after) and not re.search(r"=\s*\(?\s*\*", head):
                        self.report("written", s, m.start(), function)
                    if re.search(r"&\s*\w+\s*=\s*\*", head):  # a reference to it
                        target = re.search(r"&\s*(\w+)\s*=", head)[1]
                        self.follow(s, over, body[1], target, reading)
                    continue
                if re.match(r"\s*return\b", head):
                    self.report("kept", s, m.start(), function)
                elif target := re.search(r"([\w\]\)>.\-:]+)\s*=(?!=)\s*(?:\(+[\w\s:*]*\)\s*|(?:static|reinterpret)_cast<[^>]*>\s*\(\s*|\(\s*)*$", head):
                    self.assigned(s, m.start(), head, target[1], s.text[body[0]:body[1]], body[1], reading, function)
                else:
                    self.argument(s, m.start(), body[0], reading, function)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("folders", nargs="+", type=Path)
    p.add_argument("--list", action="store_true", help="also the exceptions that were used")
    a = p.parse_args()
    sources = []
    for folder in a.folders:
        for path in sorted(folder.rglob("*")):
            name = path.relative_to(folder)
            if path.suffix in (".cpp", ".h", ".inl") and "tests" not in name.parts:
                sources.append(Source(path, name.as_posix()))
    checker = Checker(sources)
    checker.check()
    used, bad = set(), []
    for f in sorted(set(checker.found)):
        row = next((e for e in EXCEPTIONS if e[:3] == (f.file, f.what, f.name)), None)
        used.add(row) if row else bad.append(f)
    for f in bad:
        print(f"{f.file}({f.line}): {f.what}: {f.name}: {f.text}")
    if a.list:
        for file, what, name, reason in sorted(used):
            print(f"exception: {file}: {what}: {name}: {reason}")
    print(f"{len(sources)} sources, {checker.counts['write']} calls for a writable address, {checker.counts['read']} for a readable one; "
          f"{len(used)} exceptions, {len(bad)} found")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
