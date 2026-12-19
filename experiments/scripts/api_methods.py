# -*- coding: utf-8 -*-
"""List the public methods of the script-side CK classes from Ballanced's CK2 headers with a first-guess class.

Usage: api_methods.py <CK2 include dir> > methods.tsv
Columns: class, guess, return type, name, parameters, header line.  The guess is by name only and is
reviewed by hand afterwards (overrides live in the spec's table, not here).
"""
import io
import re
import sys

HEADERS = ["CKBehavior", "CKBehaviorIO", "CKBehaviorLink", "CKParameter", "CKParameterIn", "CKParameterOut",
           "CKParameterLocal", "CKParameterOperation"]
DECL = re.compile(r"^\s*(?:DLL_EXPORT\s+)?(?:virtual\s+)?(?!return\b|if\b|for\b|while\b|typedef\b|friend\b|static\s+CK_CLASSID\b)"
                  r"([A-Za-z_][A-Za-z0-9_:<> ]*?[\*&\s]+)([A-Za-z_][A-Za-z0-9_]*)\s*\(([^;{}]*)\)\s*(?:const\s*)?(?:=\s*0\s*)?(?:[;{]|$)")


def guess(cls, ret, name, params):
    n = name
    if re.search(r"DataPtr$|^GetReadDataPtr|^GetWriteDataPtr", n):
        return "pointer"
    if re.match(r"^(Create|Add|Remove|Delete|Insert|Move|Clear)", n) or n in (
            "SetDirectSource", "ShareSourceWith", "SetInBehaviorIO", "SetOutBehaviorIO", "SetFunction", "UseGraph", "UseFunction",
            "InitFromPrototype", "InitFromGuid", "InitFctPtrFromGuid", "InitFctPtrFromPrototype", "SetType", "SetGUID", "SetOwner",
            "SetParent", "SetOperation", "SetAsTargetable", "UseTarget", "SetTarget", "SetAsParameter", "Reconstruct", "SetCompatibleClassID"):
        return "edit"
    if re.search(r"CallBack|Callback|Fct$|Function$", n):
        return "callback"
    if re.match(r"^(Activate|Deactivate)", n) or re.search(r"^Set.*Value$|^SetValue|^SetStringValue|^CopyValue|^SetActivationDelay|^ResetActivationDelay|^Reset$|^DoOperation|^DataChanged|^Enable$|^Execute", n):
        return "state write"
    if re.match(r"^Is", n) or re.search(r"^Get.*Value$|^GetValue|^GetStringValue|^GetActivationDelay|^GetDataSize|^GetLastExecutionTime", n):
        return "state read"
    if re.match(r"^(Get|Has|Find)", n):
        return "structure read"
    if re.match(r"^Set", n):
        return "edit?"
    return "?"


def main():
    inc = sys.argv[1]
    out = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8")
    for h in HEADERS:
        public = False
        in_class = False
        depth = 0   # brace depth inside the class: members are declared at depth 1
        for i, line in enumerate(io.open("%s/%s.h" % (inc, h), encoding="utf-8", errors="replace"), 1):
            s = line.rstrip("\n")
            if re.match(r"^class\s+(DLL_EXPORT\s+)?%s\b[^;]*$" % h, s):
                in_class = True
                public = False
                depth = s.count("{") - s.count("}")
                continue
            if not in_class:
                continue
            at = depth
            depth += s.count("{") - s.count("}")
            if at == 0 and "{" in s:
                continue
            if depth <= 0 and at >= 1 and s.startswith("}"):
                in_class = False
                continue
            if at != 1:
                continue
            if re.match(r"^\s*public\s*:", s):
                public = True
                continue
            if re.match(r"^\s*(protected|private)\s*:", s):
                public = False
                continue
            if re.match(r"^};", s):
                in_class = False
                continue
            if not public or "DIAG" in s or "Native" in s or "Plan" in s:
                continue
            m = DECL.match(s)
            if not m:
                continue
            ret, name, params = m.group(1).strip(), m.group(2), " ".join(m.group(3).split())
            if name in (h, "operator", "GetClassID", "PreSave", "Save", "Load", "PostLoad", "PreDelete", "CheckPreDeletion", "CheckPostDeletion",
                        "GetMemoryOccupation", "IsObjectUsed", "PrepareDependencies", "RemapDependencies", "Copy", "GetClassName",
                        "GetDependenciesCount", "GetDependencies", "Register", "CreateInstance", "DumpToString") or name.startswith("~"):
                continue
            out.write("%s\t%s\t%s\t%s\t%s\t%d\n" % (h, guess(h, ret, name, params), ret, name, params, i))
    out.flush()


main()
