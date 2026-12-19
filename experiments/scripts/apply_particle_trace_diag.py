"""DIAG ONLY (never product): per-call trace of every particle block's script-visible result, and an
env switch BMMO_PARTICLE_LIGHT=0 that leaves the server's world in full updates.
python apply_particle_trace_diag.py WORKTREE   (after apply_particle_light.py)
Trace file: env BMMO_DIAG_PARTICLE_TRACE (one line a call: frame, behaviour id, return, outputs mask, live
particle count, activity, emission time bits)."""
import pathlib, sys

WT = pathlib.Path(sys.argv[1])
PS = WT / 'submodule/Ballanced/Source/BuildingBlocks/TT_ParticleSystems_RT'


def patch(path, edits, append=''):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    text = raw.replace('\r\n', '\n')
    for old, new in edits:
        n = text.count(old)
        if n != 1:
            sys.exit(f'{path}: anchor found {n} times:\n{old}')
        text = text.replace(old, new)
    text += append
    if crlf:
        text = text.replace('\n', '\r\n')
    path.write_bytes(text.encode('utf-8'))
    print('patched', path)


patch(PS / 'GeneralParticleSystem.cpp', [(
    '''int GeneralParticleSystem(const CKBehaviorContext &behcontext)
{
    CKBehavior *beh = behcontext.Behavior;''',
    '''static int GeneralParticleSystemBody(const CKBehaviorContext &behcontext)
{
    CKBehavior *beh = behcontext.Behavior;''')],
    append='''
#include <cstdio>
#include <cstdlib>
#include <cstring>
int GeneralParticleSystem(const CKBehaviorContext &behcontext)
{
    const int ret = GeneralParticleSystemBody(behcontext);
    static FILE *trace = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        if (const char *p = std::getenv("BMMO_DIAG_PARTICLE_TRACE")) trace = std::fopen(p, "w");
    }
    if (trace)
    {
        CKBehavior *beh = behcontext.Behavior;
        ParticleEmitter *pe = *(ParticleEmitter **)beh->GetLocalParameterReadDataPtr(0);
        int activity = 0;
        beh->GetLocalParameterValue(1, &activity);
        float et = 0.0f;
        beh->GetLocalParameterValue(2, &et);
        unsigned int etb = 0;
        std::memcpy(&etb, &et, 4);
        unsigned int outs = 0;
        for (int i = 0; i < beh->GetOutputCount() && i < 32; ++i)
            if (beh->IsOutputActive(i)) outs |= 1u << i;
        std::fprintf(trace, "%u %u %d %x %d %d %08x\\n", (unsigned)behcontext.Context->GetTimeManager()->GetMainTickCount(),
                     (unsigned)beh->GetID(), ret, outs, pe ? pe->particleCount : -1, activity, etb);
    }
    return ret;
}
''')

patch(WT / 'BallanceMMOServer/sim/physics_world.cpp', [(
    '''        if (auto* particles = ParticleManager::GetManager(engine_->context())) particles->SetBmmoLightUpdate(TRUE);''',
    '''        if (auto* particles = ParticleManager::GetManager(engine_->context()))
            particles->SetBmmoLightUpdate(!(std::getenv("BMMO_PARTICLE_LIGHT") && *std::getenv("BMMO_PARTICLE_LIGHT") == '0'));''')])
