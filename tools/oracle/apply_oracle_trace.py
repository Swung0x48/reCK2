# -*- coding: utf-8 -*-
"""Adds the reCK2 oracle trace (BMMO_DIAG_ORACLE=<out file>) to a BallanceMMO experiment tree.

Re-runnable: every anchor is asserted, and a second run changes nothing.
DIAG ONLY: off unless the environment variable is set, and it refuses to run
unless the plain interpreter is on (BMMO_CK_PLAN=0, BMMO_CK_NATIVE=0).

    python apply_oracle_trace.py --tree <experiment tree>

The tree is a BallanceMMO checkout with the headless engine. Two kinds are
known: one whose submodule/Ballanced is Ballanced with the experiment code of
the strip-presentation branch (CKContext::SetBehaviorPlanMode, native tiers,
other diagnostics), and one with a plain Ballanced (the x87-soft branch), where
CKContext gets two stand-ins that report the plain interpreter (plan mode 0,
native mode 0), the only one such a tree has. Where the two differ, an edit
lists one anchor per kind. The format of the trace is in
docs/spec/oracle-trace.md: the records come from hooks in CKBehavior.cpp,
the frame records from hooks in CKBehaviorManager.cpp, CKContext.cpp,
CKBeObject.cpp, CKScene.cpp and CKMessageManager.cpp. In a tree whose
physics_world.cpp turns the particle manager's light update on, it also gives
physics_world.cpp the switch
BMMO_PARTICLE_LIGHT (0: no particle light update), so that run_trace.ps1 can
export a level and a public-test replay with the same host switches; a tree
without that update needs no switch.
"""
import argparse
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "BMMO_DIAG_ORACLE"


def patch(path, edits):
    """edits: (old, new, probe), or a list of such alternatives (one per kind of tree, see the head
    comment): the first whose anchor is in the file once is applied. An edit any of whose probes is
    already in the file is skipped."""
    with io.open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    crlf = "\r\n" in s
    if crlf:
        s = s.replace("\r\n", "\n")
    before = s
    for edit in edits:
        alts = edit if isinstance(edit, list) else [edit]
        if any(probe in s for _, _, probe in alts):
            continue
        fit = [(old, new) for old, new, _ in alts if s.count(old) == 1]
        if not fit:
            sys.exit("%s: anchor counts %s for %s" % (path, [s.count(old) for old, _, _ in alts],
                                                      " / ".join(repr(old[:70]) for old, _, _ in alts)))
        old, new = fit[0]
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


def after_any(anchors, added):
    """after() at the first of the anchors (one per kind of tree) that the file has once."""
    return [after(a, added) for a in anchors]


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
        [after("        CKBehaviorNative.cpp\n", "        CKDiagOracle.cpp\n"),
         after("        CKBehavior.cpp\n", "        CKDiagOracle.cpp\n")],
    ])

    # The members after the experiment's own diagnostics; in a plain Ballanced
    # after the last field, with the two stand-ins DiagOracleEnable reads.
    members = ("    // DIAG ONLY: BMMO_DIAG_ORACLE (reCK2 oracle trace, CKDiagOracle.cpp)\n"
               "    void *m_DiagOracle;\n"
               "    DLL_EXPORT void DiagOracleEnable(const char *path);\n"
               "    DLL_EXPORT void DiagOracleClose();\n")
    patch(os.path.join(ck2, "include", "CKContext.h"), [
        [after("    unsigned long long m_DiagRepeatCycles;\n", members),
         after("    XObjectPointerArray m_ObjectsUnused;\n",
               members +
               "    // DIAG ONLY: this Ballanced has no static plan and no compiled frames, only the plain\n"
               "    // interpreter; DiagOracleEnable reads its modes from these two.\n"
               "    int GetBehaviorPlanMode() { return 0; }\n"
               "    static constexpr int m_NativeMode = 0;\n")],
    ])
    patch(os.path.join(ck2, "src", "CKContext.cpp"), [
        [after("    m_DiagTimedName = nullptr;\n", "    m_DiagOracle = nullptr;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
         after("    m_Init = FALSE;\n    m_InDynamicCreationMode = FALSE;\n",
               "    m_DiagOracle = nullptr;   // DIAG ONLY: BMMO_DIAG_ORACLE\n")],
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
        after_any(("#include \"CKBehaviorPlan.h\"\n", "#include \"CKDebugContext.h\"\n"),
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
        # Frame records: every CKBehavior::Activate outside a record (the
        # activation pass, the host, a block of another script).
        after_any(("#include \"CKBehaviorPlan.h\"\n", "#include \"CKDebugContext.h\"\n"),
                  "void CKDiagOracleFlags(CKObject *obj, CKDWORD before, const char *write);   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
        after("void CKBehavior::Activate(CKBOOL Active, CKBOOL breset) {\n",
              "    const CKDWORD oracleBefore = m_Flags;   // DIAG ONLY: BMMO_DIAG_ORACLE\n"),
        ("        m_Flags &= ~CKBEHAVIOR_ACTIVE;\n}\n\nCKERROR CKBehavior::AddSubBehavior(",
         "        m_Flags &= ~CKBEHAVIOR_ACTIVE;\n"
         "    if (m_Context->m_DiagOracle) CKDiagOracleFlags(this, oracleBefore, breset || oracleBefore == CKBEHAVIOR_NONE ? \"activate-reset\" : \"activate\");   // DIAG ONLY: BMMO_DIAG_ORACLE\n"
         "}\n\nCKERROR CKBehavior::AddSubBehavior(",
         "CKDiagOracleFlags(this, oracleBefore, breset"),
    ])

    # Frame records (H10a): where a frame and the behaviour manager's pass
    # begin and end, the next-frame table, the order of the pass, and the
    # writes of state bits outside a record with the messages behind them.
    def decl(*lines):
        return "// DIAG ONLY: BMMO_DIAG_ORACLE (reCK2 oracle trace frame records, CKDiagOracle.cpp)\n" + \
               "".join(l + ";\n" for l in lines)
    tag = "   // DIAG ONLY: BMMO_DIAG_ORACLE\n"
    flags = "void CKDiagOracleFlags(CKObject *obj, CKDWORD before, const char *write)"
    nextframe = "                beh->ModifyFlags(0, CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_DEACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME);\n"
    patch(os.path.join(ck2, "src", "CKBehaviorManager.cpp"), [
        after_any(("#include \"CKProfileTimer.h\"\n", "#include \"CKCharacter.h\"\n"),
              decl("void CKDiagOracleFrame(CKContext *ctx, int point)",
                   "void CKDiagOracleNextFrame(CKContext *ctx, CK_ID id, int count, CKBOOL table)", flags)),
        after("    // Update object activation states\n    ManageObjectsActivity();\n",
              "    if (m_Context->m_DiagOracle) CKDiagOracleFrame(m_Context, 1);" + tag),
        # The Activate before it has a line of its own (CKBehavior.cpp).
        (nextframe,
         "                const CKDWORD oracleBefore = beh->GetFlags();" + tag + nextframe +
         "                if (m_Context->m_DiagOracle) CKDiagOracleFlags(beh, oracleBefore, \"nextframe\");" + tag,
         "CKDiagOracleFlags(beh, oracleBefore, \"nextframe\")"),
        before("    m_Context->m_Stats.TotalBehaviorExecution = totalProfiler.Current();\n",
               "    if (m_Context->m_DiagOracle) CKDiagOracleFrame(m_Context, 2);" + tag),
        after("        CKBeObject *beo = (CKBeObject *) m_Context->GetObject(it.GetKey());\n\n        if (!beo) {\n            continue;\n        }\n",
              "        if (m_Context->m_DiagOracle) CKDiagOracleNextFrame(m_Context, it.GetKey(), *it, TRUE);" + tag),
        after("int CKBehaviorManager::AddObjectNextFrame(CKBeObject *beo) {\n    if (!beo)\n        return CKERR_INVALIDOBJECT;\n",
              "    if (m_Context->m_DiagOracle) CKDiagOracleNextFrame(m_Context, beo->GetID(), 1, FALSE);" + tag),
        after("int CKBehaviorManager::RemoveObjectNextFrame(CKBeObject *beo) {\n    if (!beo)\n        return CKERR_INVALIDOBJECT;\n",
              "    if (m_Context->m_DiagOracle) CKDiagOracleNextFrame(m_Context, beo->GetID(), -1, FALSE);" + tag),
        after("    m_Behaviors.Resize(0);\n",
              "    if (m_Context->m_DiagOracle) CKDiagOracleFrame(m_Context, 0);" + tag),
    ])
    patch(os.path.join(ck2, "src", "CKContext.cpp"), [
        after("#include \"CKContext.h\"\n", decl("void CKDiagOracleFrame(CKContext *ctx, int point)")),
        after("        m_BehaviorManager->Execute(m_TimeManager->GetLastDeltaTime());\n\n        ExecuteManagersPostProcess();\n",
              "        if (m_DiagOracle) CKDiagOracleFrame(this, 3);" + tag),
    ])
    patch(os.path.join(ck2, "src", "CKBeObject.cpp"), [
        after("#include \"CKMessage.h\"\n",
              decl("void CKDiagOracleRun(CKBehavior *script)", "void CKDiagOracleDeliver(CKBeObject *beo, CKMessage *msg)")),
        before("                beh->Execute(delta);\n                m_LastExecutionTime += beh->GetLastExecutionTime();\n",
               "                if (m_Context->m_DiagOracle) CKDiagOracleRun(beh);" + tag),
        after("        m_LastFrameMessages->PushBack(msg);\n        msg->AddRef();\n",
              "        if (m_Context->m_DiagOracle) CKDiagOracleDeliver(this, msg);" + tag),
    ])
    scene_on = "            beh->ModifyFlags(addFlags, CKBEHAVIOR_DEACTIVATENEXTFRAME);\n"
    scene_off = "            beh->ModifyFlags(CKBEHAVIOR_DEACTIVATENEXTFRAME, CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME);\n"
    scene_hook = "            if (m_Context->m_DiagOracle) CKDiagOracleFlags(beh, oracleBefore, \"scene\");" + tag
    patch(os.path.join(ck2, "src", "CKScene.cpp"), [
        after("#include \"CKScene.h\"\n", decl(flags)),
        (scene_on, "            const CKDWORD oracleBefore = beh->GetFlags();" + tag + scene_on + scene_hook,
         "oracleBefore = beh->GetFlags();" + tag + scene_on),
        (scene_off, "            const CKDWORD oracleBefore = beh->GetFlags();" + tag + scene_off + scene_hook,
         "oracleBefore = beh->GetFlags();" + tag + scene_off),
    ])
    io_on = "                                it->m_Output->Activate();\n"
    wait_off = "                            it->m_Behavior->ModifyFlags(0, CKBEHAVIOR_WAITSFORMESSAGE);\n"
    patch(os.path.join(ck2, "src", "CKMessageManager.cpp"), [
        after("#include \"CKParameterManager.h\"\n",
              decl(flags, "void CKDiagOracleSend(CKContext *ctx, int type, int sending, CK_ID sender, CKDWORD to)")),
        after("    msg->AddRef();\n    m_ReceivedMsgThisFrame.PushBack(msg);\n",
              "    if (m_Context->m_DiagOracle) CKDiagOracleSend(m_Context, msg->m_MessageType, msg->m_SendingType, msg->m_Sender, (CKDWORD)msg->m_Recipient);" + tag),
        (io_on,
         "                                const CKDWORD oracleIo = it->m_Output->GetObjectFlags();" + tag + io_on +
         "                                if (m_Context->m_DiagOracle) CKDiagOracleFlags(it->m_Output, oracleIo, \"io\");" + tag,
         "CKDiagOracleFlags(it->m_Output, oracleIo"),
        (wait_off,
         "                            const CKDWORD oracleWait = it->m_Behavior->GetFlags();" + tag + wait_off +
         "                            if (m_Context->m_DiagOracle) CKDiagOracleFlags(it->m_Behavior, oracleWait, \"wake\");" + tag,
         "CKDiagOracleFlags(it->m_Behavior, oracleWait"),
    ])

    # The public-test replay boots through physics_world, which turns the
    # particle manager's light update on; a --level run never does. With
    # BMMO_PARTICLE_LIGHT=0 (run_trace.ps1 sets it) both keep the full update,
    # so the two levels are exported with the same host switches.
    world = os.path.join(root, "BallanceMMOServer", "sim", "physics_world.cpp")
    light = "        if (auto* particles = ParticleManager::GetManager(engine_->context())) particles->SetBmmoLightUpdate(TRUE);\n"
    with io.open(world, encoding="utf-8", newline="") as f:
        s = f.read()
    if "SetBmmoLightUpdate" not in s:
        print("unchanged", world, "(no particle light update, no switch needed)")
    else:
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
