# -*- coding: utf-8 -*-
"""Adds the reCK2 oracle trace (BMMO_DIAG_ORACLE=<out file>) to a BallanceMMO experiment tree.

Re-runnable: every anchor is asserted, and a second run changes nothing.
DIAG ONLY: off unless the environment variable is set, and it refuses to run
unless the plain interpreter is on (BMMO_CK_PLAN=0, BMMO_CK_NATIVE=0).

    python apply_oracle_trace.py --tree <experiment tree>

The tree is a BallanceMMO checkout whose submodule/Ballanced is Ballanced with
the experiment code of the strip-presentation branch (headless engine,
CKContext::SetBehaviorPlanMode, native tiers). The format of the trace is in
docs/spec/oracle-trace.md. It also gives physics_world.cpp the switch
BMMO_PARTICLE_LIGHT (0: no particle light update), so that run_trace.ps1 can
export a level and a public-test replay with the same host switches.
"""
import argparse
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "BMMO_DIAG_ORACLE"


def patch(path, edits):
    """edits: (old, new, probe). An edit whose probe is already in the file is skipped."""
    with io.open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    crlf = "\r\n" in s
    if crlf:
        s = s.replace("\r\n", "\n")
    before = s
    for old, new, probe in edits:
        if probe in s:
            continue
        if s.count(old) != 1:
            sys.exit("%s: anchor count %d for %r" % (path, s.count(old), old[:70]))
        s = s.replace(old, new)
    if s != before:
        if crlf:
            s = s.replace("\n", "\r\n")
        with io.open(path, "w", encoding="utf-8", newline="") as f:
            f.write(s)
        print("patched", path)
    else:
        print("unchanged", path)


def copy(src, dst):
    with open(src, "rb") as f:
        data = f.read()
    if os.path.exists(dst):
        with open(dst, "rb") as f:
            if f.read() == data:
                print("unchanged", dst)
                return
    with open(dst, "wb") as f:
        f.write(data)
    print("copied", dst)


def after(anchor, added):
    return (anchor, anchor + added, added)


def before(anchor, added):
    return (anchor, added + anchor, added)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--tree", required=True, help="the BallanceMMO experiment tree")
    args = ap.parse_args()
    root = os.path.abspath(args.tree)
    ck2 = os.path.join(root, "submodule", "Ballanced", "Source", "CK2")
    engine = os.path.join(root, "BallanceMMOServer", "sim", "headless_engine.cpp")
    for p in (ck2, engine, os.path.join(root, "BallanceMMOServer", "sim", "physics_world.cpp")):
        if not os.path.exists(p):
            sys.exit("not an experiment tree (missing %s)" % p)

    copy(os.path.join(HERE, "CKDiagOracle.cpp"), os.path.join(ck2, "src", "CKDiagOracle.cpp"))
    patch(os.path.join(ck2, "src", "CMakeLists.txt"), [
        after("        CKBehaviorNative.cpp\n", "        CKDiagOracle.cpp\n"),
    ])

    patch(os.path.join(ck2, "include", "CKContext.h"), [
        after("    unsigned long long m_DiagRepeatCycles;\n",
              "    // DIAG ONLY: BMMO_DIAG_ORACLE (reCK2 oracle trace, CKDiagOracle.cpp)\n"
              "    void *m_DiagOracle;\n"
              "    DLL_EXPORT void DiagOracleEnable(const char *path);\n"
              "    DLL_EXPORT void DiagOracleClose();\n"),
    ])
    patch(os.path.join(ck2, "src", "CKContext.cpp"), [
        after("    m_DiagTimedName = nullptr;\n", "    m_DiagOracle = nullptr;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
    ])
    patch(os.path.join(ck2, "include", "CKBehavior.h"), [
        after("    friend class CKBeObject;\n", "    friend struct CKDiagOracle;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
    ])
    patch(os.path.join(ck2, "include", "CKBehaviorIO.h"), [
        after("    friend class CKBehaviorLink;\n", "    friend struct CKDiagOracle;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
    ])
    patch(os.path.join(ck2, "include", "CKBehaviorLink.h"), [
        after("    friend class CKBehaviorIO;\n", "    friend struct CKDiagOracle;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
    ])

    beh = os.path.join(ck2, "src", "CKBehavior.cpp")
    # The block function is called at four places, all inside ExecuteFunction
    # between the two anchors used below; the hooks bracket all of them.
    with io.open(beh, encoding="utf-8", newline="") as f:
        s = f.read().replace("\r\n", "\n")
    head = s.find("int CKBehavior::ExecuteFunction() {\n")
    tail = s.find("    if (!(result & CKBR_ACTIVATENEXTFRAME)) {\n        m_Flags &= ~CKBEHAVIOR_ACTIVE;\n", head)
    calls = s[head:tail].count("m_BlockData->m_Function(m_Context->m_BehaviorContext)")
    if head < 0 or tail < 0 or calls != 4:
        sys.exit("%s: ExecuteFunction is not the expected one (%d function calls)" % (beh, calls))
    patch(beh, [
        after("#include \"CKBehaviorPlan.h\"\n",
              "// DIAG ONLY: BMMO_DIAG_ORACLE (reCK2 oracle trace hooks, CKDiagOracle.cpp)\n"
              "bool CKDiagOracleRootBegin(CKBehavior *beh);\n"
              "void CKDiagOracleRootEnd(CKBehavior *beh, int result);\n"
              "bool CKDiagOracleCallBegin(CKBehavior *beh);\n"
              "void CKDiagOracleCallEnd(CKBehavior *beh, int result);\n"
              "void CKDiagOracleDestroyed(CKBehavior *beh);\n"),
        after("int CKBehavior::Execute(float delta) {\n    int retVal = 0;\n",
              "    const bool oracleRoot = m_Context->m_DiagOracle && !m_BehParent && CKDiagOracleRootBegin(this);   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
        ("    if (m_Context->m_ProfilingEnabled) {\n        m_LastExecutionTime += profiler.Current();\n    }\n\n    return retVal;\n}\n",
         "    if (m_Context->m_ProfilingEnabled) {\n        m_LastExecutionTime += profiler.Current();\n    }\n\n"
         "    if (oracleRoot) CKDiagOracleRootEnd(this, retVal);   // DIAG ONLY: BMMO_DIAG_ORACLE\n"
         "    return retVal;\n}\n",
         "    if (oracleRoot) CKDiagOracleRootEnd(this, retVal);"),
        after("    m_Context->m_BehaviorContext.Behavior = this;\n\n    int result = 0;\n",
              "    const bool oracleCall = m_Context->m_DiagOracle && CKDiagOracleCallBegin(this);   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
        before("    if (!(result & CKBR_ACTIVATENEXTFRAME)) {\n        m_Flags &= ~CKBEHAVIOR_ACTIVE;\n    }\n\n    return result;\n}\n",
               "    if (oracleCall) CKDiagOracleCallEnd(this, result);   // DIAG ONLY: BMMO_DIAG_ORACLE\n\n"),
        after("CKBehavior::~CKBehavior() {\n",
              "    if (m_Context && m_Context->m_DiagOracle) CKDiagOracleDestroyed(this);   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
    ])

    # The public-test replay boots through physics_world, which turns the
    # particle manager's light update on; a --level run never does. With
    # BMMO_PARTICLE_LIGHT=0 (run_trace.ps1 sets it) both keep the full update,
    # so the two levels are exported with the same host switches.
    world = os.path.join(root, "BallanceMMOServer", "sim", "physics_world.cpp")
    light = "        if (auto* particles = ParticleManager::GetManager(engine_->context())) particles->SetBmmoLightUpdate(TRUE);\n"
    patch(world, [
        after("#include <cstring>\n", "#include <cstdlib>   // DIAG ONLY: BMMO_PARTICLE_LIGHT\n"),
        (light,
         "        // DIAG ONLY (reCK2 oracle trace): BMMO_PARTICLE_LIGHT=0 keeps the full update, as a --level run has.\n"
         "        const char* bmmoLight = std::getenv(\"BMMO_PARTICLE_LIGHT\");\n"
         "        if (bmmoLight && std::strcmp(bmmoLight, \"0\") == 0) log(\"world: particle light update off (BMMO_PARTICLE_LIGHT=0)\");\n"
         "        else" + light[7:],
         "std::getenv(\"BMMO_PARTICLE_LIGHT\")"),
    ])

    patch(engine, [
        before("        context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);\n",
               "        if (const char* oracle = std::getenv(\"BMMO_DIAG_ORACLE\")) context->DiagOracleEnable(oracle);   // DIAG ONLY (reCK2 oracle trace)\n"),
        after("    headless_engine::~headless_engine() {\n",
              "        if (context_) context_->DiagOracleClose();   // DIAG ONLY (BMMO_DIAG_ORACLE)\n"),
    ])
    print("done")


if __name__ == "__main__":
    main()
