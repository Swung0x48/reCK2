# -*- coding: utf-8 -*-
"""N0 census, second round: change patterns per top-level sub-graph ("region") of each root script.

Run after apply_n0_census.py (it edits that script's code in place).  Re-runnable.  DIAG ONLY.
Region 0 is the root graph's own items; region i+1 is sub-behaviour i with everything below it.
Output adds "region" lines after each "root" line of the BMMO_DIAG_FRAMEDIFF file.
"""
import io
import sys

CK2 = "D:/repos/BallanceMMO-strip/submodule/Ballanced/Source/CK2/"


def patch(path, edits):
    with io.open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    crlf = "\r\n" in s
    if crlf:
        s = s.replace("\r\n", "\n")
    before = s
    for old, new, probe in edits:
        if probe in s:
            continue  # already applied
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


patch(CK2 + "include/CKBehavior.h", [(
    "    void DiagItems(void *items, void *kinds);                 // DIAG ONLY (BMMO_DIAG_FRAMEDIFF): one value per state item\n",
    "    void DiagItems(void *items, void *kinds, CKBOOL recurse = TRUE);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF): one value per state item\n"
    "    void DiagItemsByRegion(void *items, void *kinds, void *regions);   // DIAG ONLY: the same items, with the top-level sub-graph of each\n",
    "DiagItemsByRegion(void *items",
)])

patch(CK2 + "src/CKBehavior.cpp", [
    # records
    ("struct FdRoot {\n    std::string name, owner;\n",
     "struct FdRegion {\n"
     "    std::string name;\n"
     "    int items = 0;\n"
     "    long long changedExecs = 0, changedItems = 0, overflow = 0;\n"
     "    std::vector<FdSig> sigs;\n"
     "};\n"
     "struct FdRoot {\n    std::string name, owner;\n"
     "    std::vector<FdRegion> regions;   // per top-level sub-graph (0 = the root graph's own items)\n",
     "struct FdRegion {"),
    ("    std::vector<unsigned char> kinds;\n    unsigned long long overhead = 0;\n",
     "    std::vector<unsigned char> kinds;\n"
     "    std::vector<unsigned short> regs;\n"
     "    std::vector<DiagHash> regSig;\n"
     "    std::vector<int> regChanged;\n"
     "    unsigned long long overhead = 0;\n",
     "std::vector<unsigned short> regs;"),
    # FdAfter: walk with regions, per-region signatures
    ("    r.cycles += spent > nested ? spent - nested : 0;\n    fd->items.clear(); fd->kinds.clear();\n    root->DiagItems(&fd->items, &fd->kinds);\n",
     "    r.cycles += spent > nested ? spent - nested : 0;\n    fd->items.clear(); fd->kinds.clear(); fd->regs.clear();\n"
     "    root->DiagItemsByRegion(&fd->items, &fd->kinds, &fd->regs);\n"
     "    const size_t regionCount = (size_t)root->GetSubBehaviorCount() + 1;\n"
     "    if (r.regions.size() != regionCount) {\n"
     "        r.regions.assign(regionCount, FdRegion());\n"
     "        r.regions[0].name = \"(root graph)\";\n"
     "        for (size_t i = 1; i < regionCount; ++i) {\n"
     "            CKBehavior *sub = root->GetSubBehavior((int)i - 1);\n"
     "            r.regions[i].name = sub && sub->GetName() ? sub->GetName() : \"?\";\n"
     "        }\n"
     "        for (unsigned short g : fd->regs) if (g < regionCount) ++r.regions[g].items;\n"
     "    }\n"
     "    fd->regSig.assign(regionCount, DiagHash());\n"
     "    fd->regChanged.assign(regionCount, 0);\n",
     "root->DiagItemsByRegion(&fd->items"),
    ("            if (fd->items[i] != r.post[i]) { ++n; ++r.kindChanged[fd->kinds[i]]; sig.Mix((unsigned)i); }\n",
     "            if (fd->items[i] != r.post[i]) {\n"
     "                ++n; ++r.kindChanged[fd->kinds[i]]; sig.Mix((unsigned)i);\n"
     "                const unsigned short g = fd->regs[i];\n"
     "                if (g < regionCount) { fd->regSig[g].Mix((unsigned)i); ++fd->regChanged[g]; }\n"
     "            }\n"
     "        for (size_t g = 0; g < regionCount; ++g) {\n"
     "            if (!fd->regChanged[g]) continue;\n"
     "            FdRegion &reg = r.regions[g];\n"
     "            ++reg.changedExecs; reg.changedItems += fd->regChanged[g];\n"
     "            bool hit = false;\n"
     "            for (FdSig &s : reg.sigs) if (s.h == fd->regSig[g].h) { ++s.n; hit = true; break; }\n"
     "            if (!hit) { if (reg.sigs.size() < kFdSigs) reg.sigs.push_back({fd->regSig[g].h, 1, fd->regChanged[g]}); else ++reg.overflow; }\n"
     "        }\n",
     "fd->regSig[g].Mix((unsigned)i)"),
    # the walker
    ("void CKBehavior::DiagItems(void *itemsPtr, void *kindsPtr) {\n",
     "void CKBehavior::DiagItemsByRegion(void *itemsPtr, void *kindsPtr, void *regionsPtr) {\n"
     "    std::vector<unsigned long long> &items = *(std::vector<unsigned long long> *)itemsPtr;\n"
     "    std::vector<unsigned short> &regions = *(std::vector<unsigned short> *)regionsPtr;\n"
     "    DiagItems(itemsPtr, kindsPtr, FALSE);\n"
     "    regions.assign(items.size(), 0);\n"
     "    if (!m_GraphData) return;\n"
     "    for (int i = 0; i < m_GraphData->m_SubBehaviors.Size(); ++i) {\n"
     "        CKBehavior *sub = (CKBehavior *)m_GraphData->m_SubBehaviors[i];\n"
     "        if (sub && sub != this) sub->DiagItems(itemsPtr, kindsPtr, TRUE);\n"
     "        regions.resize(items.size(), (unsigned short)(i + 1));\n"
     "    }\n"
     "}\n\n"
     "void CKBehavior::DiagItems(void *itemsPtr, void *kindsPtr, CKBOOL recurse) {\n",
     "void CKBehavior::DiagItemsByRegion(void *itemsPtr"),
    ("        items.push_back(d.h); kinds.push_back(6);\n    }\n    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {\n        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];\n        if (sub && sub != this) sub->DiagItems(itemsPtr, kindsPtr);\n",
     "        items.push_back(d.h); kinds.push_back(6);\n    }\n    if (!recurse) return;\n    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {\n        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];\n        if (sub && sub != this) sub->DiagItems(itemsPtr, kindsPtr, TRUE);\n",
     "    if (!recurse) return;\n    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {\n        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];\n        if (sub && sub != this) sub->DiagItems(itemsPtr, kindsPtr, TRUE);"),
    # output
    ("        for (size_t i = 0; i < r.sigs.size(); ++i) fprintf(f, \"%s%016llx:%lld:%d\", i ? \";\" : \"\", r.sigs[i].h, r.sigs[i].n, r.sigs[i].changed);\n        fprintf(f, \"\\n\");\n",
     "        for (size_t i = 0; i < r.sigs.size(); ++i) fprintf(f, \"%s%016llx:%lld:%d\", i ? \";\" : \"\", r.sigs[i].h, r.sigs[i].n, r.sigs[i].changed);\n        fprintf(f, \"\\n\");\n"
     "        for (size_t g = 0; g < r.regions.size(); ++g) {\n"
     "            const FdRegion &reg = r.regions[g];\n"
     "            long long top3 = 0, best[3] = {0, 0, 0};\n"
     "            for (const FdSig &s : reg.sigs) { long long v = s.n; for (int k = 0; k < 3; ++k) if (v > best[k]) { long long t = best[k]; best[k] = v; v = t; } }\n"
     "            top3 = best[0] + best[1] + best[2];\n"
     "            fprintf(f, \"region\\t%u\\t%s\\t%zu\\t%s\\titems=%d\\tchanged_execs=%lld\\tchanged_items=%lld\\tnsigs=%zu\\toverflow=%lld\\ttop3=%lld\\n\",\n"
     "                    r.id, r.name.c_str(), g, reg.name.c_str(), reg.items, reg.changedExecs, reg.changedItems, reg.sigs.size(), reg.overflow, top3);\n"
     "        }\n",
     "fprintf(f, \"region\\t%u"),
])
print("done")
