"""DIAG ONLY: log every particle birth's lifetime bits (first rand-dependent value) into the particle trace.
python apply_particle_birth_diag.py WORKTREE   (after apply_particle_trace_diag.py)"""
import pathlib, sys

WT = pathlib.Path(sys.argv[1])
PS = WT / 'submodule/Ballanced/Source/BuildingBlocks/TT_ParticleSystems_RT'


def rw(path, fn):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    text = fn(raw.replace('\r\n', '\n'))
    if crlf:
        text = text.replace('\n', '\r\n')
    path.write_bytes(text.encode('utf-8'))
    print('patched', path)


def gps(text):
    old = '''    static FILE *trace = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        if (const char *p = std::getenv("BMMO_DIAG_PARTICLE_TRACE")) trace = std::fopen(p, "w");
    }
'''
    assert text.count(old) == 1
    text = text.replace(old, '''    FILE *trace = BmmoDiagParticleTrace();
''')
    text = text.replace('''#include <cstdio>
#include <cstdlib>
#include <cstring>
int GeneralParticleSystem(''', '''#include <cstdio>
#include <cstdlib>
#include <cstring>
FILE *BmmoDiagParticleTrace()
{
    static FILE *trace = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        if (const char *p = std::getenv("BMMO_DIAG_PARTICLE_TRACE")) trace = std::fopen(p, "w");
    }
    return trace;
}
int GeneralParticleSystem(''')
    return text


def pe(text):
    n = text.count('if (p->m_Life <= 0.0f)')
    assert n == 3, n
    text = text.replace('if (p->m_Life <= 0.0f)', '''if (FILE *bt = BmmoDiagParticleTrace())
                std::fprintf(bt, "B %u %08x\\n", (unsigned)m_Context->GetTimeManager()->GetMainTickCount(), *(unsigned *)&p->m_Life);
            if (p->m_Life <= 0.0f)''')
    return '#include <cstdio>\nFILE *BmmoDiagParticleTrace();\n' + text


rw(PS / 'GeneralParticleSystem.cpp', gps)
rw(PS / 'ParticleEmitter.cpp', pe)
