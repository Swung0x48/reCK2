"""Light particle updates in the server's world (strip-presentation worktree).

python apply_particle_light.py WORKTREE
Exact-string patches; every anchor must occur once. CRLF files stay CRLF."""
import pathlib, sys

WT = pathlib.Path(sys.argv[1])
PS = WT / 'submodule/Ballanced/Source/BuildingBlocks/TT_ParticleSystems_RT'


def patch(path, edits):
    raw = path.read_bytes().decode('utf-8')
    if 'BmmoLightUpdate' in raw or 'TT_ParticleSystems_RT"' in raw:
        print('already patched', path)
        return
    crlf = '\r\n' in raw
    text = raw.replace('\r\n', '\n')
    for old, new in edits:
        n = text.count(old)
        if n != 1:
            sys.exit(f'{path}: anchor found {n} times:\n{old}')
        text = text.replace(old, new)
    if crlf:
        text = text.replace('\n', '\r\n')
    path.write_bytes(text.encode('utf-8'))
    print('patched', path)


patch(PS / 'ParticleManager.h', [(
    '''    // Particle System Creation
    ParticleEmitter *CreateNewEmitter(CKGUID guid, CK_ID entity);''',
    '''    // BallanceMMO: light updates for a context that never renders (the
    // server's worlds).  A particle's position, direction, colour, size,
    // angle and texture frame are read only by the render callbacks and the
    // deflectors; in light mode ParticleEmitter::UpdateParticles keeps what a
    // script can observe - births (unchanged, with their rand() draws),
    // lifetimes, deaths and so the moment the block finishes - and skips the
    // rest, unless the emitter has deflectors (they kill particles and set
    // outputs by position) or a disruption box (it draws rand()).  Off by
    // default: the retail behaviour.
    void SetBmmoLightUpdate(CKBOOL on) { m_BmmoLightUpdate = on; }
    CKBOOL IsBmmoLightUpdate() const { return m_BmmoLightUpdate; }

    // Particle System Creation
    ParticleEmitter *CreateNewEmitter(CKGUID guid, CK_ID entity);'''), (
    '''    ///
    // Members
    // Particle Systems Attributes''',
    '''    ///
    // Members
    CKBOOL m_BmmoLightUpdate = FALSE;
    // Particle Systems Attributes''')])

patch(PS / 'ParticleEmitter.h', [(
    '''    void UpdateParticles(float deltat);
''',
    '''    void UpdateParticles(float deltat);
    void UpdateParticlesLight(float deltat);   // BallanceMMO: ParticleManager::SetBmmoLightUpdate
''')])

patch(PS / 'ParticleEmitter.cpp', [(
    '''void ParticleEmitter::UpdateParticles(float rdeltat)
{
    ParticleManager *pm = (ParticleManager *)m_Context->GetManagerByGuid(PARTICLE_MANAGER_GUID);

    // We clear the impact array
    m_Impacts.Clear();
    m_CurrentImpact = 0;

    float deltat;
    Particle *particle = particles;
    // If there is no particles yet, we buzz off
    if (!particles)
        return;

    VxVector minv(100000, 100000, 100000), maxv(-100000, -100000, -100000);''',
    '''void ParticleEmitter::UpdateParticles(float rdeltat)
{
    ParticleManager *pm = (ParticleManager *)m_Context->GetManagerByGuid(PARTICLE_MANAGER_GUID);

    // We clear the impact array
    m_Impacts.Clear();
    m_CurrentImpact = 0;

    float deltat;
    Particle *particle = particles;
    // If there is no particles yet, we buzz off
    if (!particles)
        return;

    if (pm->IsBmmoLightUpdate() && !m_DeflectorsFlags && !(m_InteractorsFlags & PI_DISRUPTIONBOX))
    {
        UpdateParticlesLight(rdeltat);
        return;
    }

    VxVector minv(100000, 100000, 100000), maxv(-100000, -100000, -100000);'''), (
    '''void ParticleEmitter::UpdateParticles2(float rdeltat)
{''',
    '''// BallanceMMO (ParticleManager::SetBmmoLightUpdate): UpdateParticles' lifetime
// and pool arithmetic alone, operation for operation, so the list holds the
// same particles every frame and GeneralParticleSystem finishes on the same
// frame; positions, colours, sizes, angles, texture frames, the interactors
// that move particles and the entity's bounding box are left as they are.
void ParticleEmitter::UpdateParticlesLight(float rdeltat)
{
    float deltat;
    Particle *particle = particles;
    while (particle)
    {
        if (particle->m_Life > 0)
        {
            if (particle->m_Life < rdeltat)
            {
                deltat = particle->m_Life;
            }
            else
            {
                deltat = rdeltat;
            }
            particle->m_Life -= deltat;
            particle->m_DeltaTime = deltat;
            particle = particle->next;
        }
        else
        {
            Particle *tmp = particle->next;
            if (particle->prev)
                particle->prev->next = particle->next;
            else
                particles = particle->next;
            if (particle->next)
                particle->next->prev = particle->prev;
            particle->next = m_Pool;
            m_Pool = particle;
            particleCount--;
            particle = tmp;
        }
    }
}

void ParticleEmitter::UpdateParticles2(float rdeltat)
{''')])

patch(WT / 'cmake/BallancedHeadless.cmake', [(
    '''        "${_src}/BuildingBlocks/TT_InterfaceManager_RT"
        ${_ivp_include_dirs})''',
    '''        "${_src}/BuildingBlocks/TT_InterfaceManager_RT"
        "${_src}/BuildingBlocks/TT_ParticleSystems_RT"
        ${_ivp_include_dirs})''')])

patch(WT / 'BallanceMMOServer/sim/physics_world.cpp', [(
    '''#include "CKIpionManager.h"
#include "PhysicsCallback.h"
''',
    '''#include "CKIpionManager.h"
#include "ParticleManager.h"
#include "PhysicsCallback.h"
'''), (
    '''        engine_ = headless_engine::create(eo, error);
        if (!engine_) return false;
        if (!engine_->load_composition(error)) return false;''',
    '''        engine_ = headless_engine::create(eo, error);
        if (!engine_) return false;
        // The server's world never renders: particles update their lifetimes
        // only (ParticleManager::SetBmmoLightUpdate).
        if (auto* particles = ParticleManager::GetManager(engine_->context())) particles->SetBmmoLightUpdate(TRUE);
        else warn("world: no particle manager - particles update in full");
        if (!engine_->load_composition(error)) return false;''')])
