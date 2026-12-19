"""DIAG ONLY: log every read of a user-boxed entity's box (particle emitters set VX_MOVEABLE_USERBOX in
UpdateParticles) and every hierarchical-box read, to env BMMO_DIAG_BBOX_TRACE.
python apply_bbox_diag.py WORKTREE"""
import pathlib, sys

p = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/RenderEngine/src/CK3dEntity.cpp'
raw = p.read_bytes().decode('utf-8')
crlf = '\r\n' in raw
text = raw.replace('\r\n', '\n')

helper = '''
#include <cstdio>
#include <cstdlib>
static void BmmoDiagBox(RCK3dEntity *e, const char *what, CKBOOL always)
{
    static FILE *trace = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        if (const char *p = std::getenv("BMMO_DIAG_BBOX_TRACE")) trace = std::fopen(p, "w");
    }
    if (!trace) return;
    if (!always && !(e->GetMoveableFlags() & VX_MOVEABLE_USERBOX)) return;
    CK3dEntity *parent = e->GetParent();
    std::fprintf(trace, "%s %u %s userbox=%d parent=%s\\n", what, (unsigned)e->GetID(), e->GetName() ? e->GetName() : "?",
                 (e->GetMoveableFlags() & VX_MOVEABLE_USERBOX) ? 1 : 0, parent && parent->GetName() ? parent->GetName() : "-");
}

const VxBbox &RCK3dEntity::GetBoundingBox(CKBOOL Local) {
    BmmoDiagBox(this, "GetBoundingBox", FALSE);'''
old = '''
const VxBbox &RCK3dEntity::GetBoundingBox(CKBOOL Local) {'''
assert text.count(old) == 1
text = text.replace(old, helper)
for sig, what in (('const VxBbox &RCK3dEntity::GetHierarchicalBox(CKBOOL Local) {', 'GetHierarchicalBox", TRUE'),
                  ('CKBOOL RCK3dEntity::GetBaryCenter(VxVector *Pos) {', 'GetBaryCenter", FALSE'),
                  ('float RCK3dEntity::GetRadius() {', 'GetRadius", FALSE')):
    assert text.count(sig) == 1, sig
    text = text.replace(sig, sig + '\n    BmmoDiagBox(this, "' + what + ');')
if crlf:
    text = text.replace('\n', '\r\n')
p.write_bytes(text.encode('utf-8'))
print('patched', p)
