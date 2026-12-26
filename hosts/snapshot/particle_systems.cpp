#include "particle_systems.hpp"

#include <cstring>
#include <type_traits>
#include <vector>

#include "CKAll.h"
#include "GeneralParticleSystem.h"
#include "ParticleEmitter.h"
#include "TimePointEmitter.h"
#include "WaveEmitter.h"

namespace snapshot {

using reck2::own::ByteReader;
using reck2::own::ByteWriter;

namespace {

// The block's own function may be a stand-in, so its prototype says what it is.
ParticleEmitter *emitter_of(CKBehavior *block) {
    CKBehaviorPrototype *const kind = block->IsUsingFunction() ? CKGetPrototypeFromGuid(block->GetPrototypeGuid()) : nullptr;
    if (!kind || kind->GetFunction() != GeneralParticleSystem) return nullptr;
    ParticleEmitter *emitter = nullptr;
    std::memcpy(&emitter, block->GetLocalParameterReadDataPtr(0), sizeof emitter);
    return emitter;
}

// Member by member, in both directions: `number` takes integers and CK_IDs, `real` floats.
template <typename Number, typename Real>
struct Members {
    Number number;
    Real real;

    void vector(VxVector &v) { real(v.x), real(v.y), real(v.z); }
    void color(VxColor &c) { real(c.r), real(c.g), real(c.b), real(c.a); }

    void emitter(ParticleEmitter &e) {
        number(e.m_Entity), number(e.m_Texture), number(e.m_Group), number(e.m_MessageType), number(e.m_Mesh);
        for (float *const x :
             {&e.m_YawVariation, &e.m_PitchVariation, &e.m_Speed, &e.m_SpeedVariation, &e.m_AngularSpeed, &e.m_AngularSpeedVariation,
              &e.m_StartSize, &e.m_StartSizeVar, &e.m_EndSize, &e.m_EndSizeVar, &e.m_Weight, &e.m_WeightVariation, &e.m_Surface,
              &e.m_SurfaceVariation, &e.m_Bounce, &e.m_BounceVariation, &e.m_Life, &e.m_LifeVariation, &e.m_DeltaTime})
            real(*x);
        for (int *const n :
             {&e.totalParticles, &e.emitsPerFrame, &e.emitsVar, &e.m_InitialTextureFrame, &e.m_InitialTextureFrameVariance,
              &e.m_SpeedTextureFrame, &e.m_SpeedTextureFrameVariance, &e.m_TextureFrameCount, &e.m_TextureFrameloop,
              &e.m_EvolutionsFlags, &e.m_VariancesFlags, &e.m_InteractorsFlags, &e.m_DeflectorsFlags, &e.m_RenderMode,
              &e.m_CurrentImpact})
            number(*n);
        number(e.m_SrcBlend), number(e.m_DestBlend);
        for (VxColor *const c : {&e.m_StartColor, &e.m_StartColorVar, &e.m_EndColor, &e.m_EndColorVar}) color(*c);
        number(e.m_Active), number(e.m_FewInputs);
        if (e.m_IsTimePointEmitter) {
            auto &timed = static_cast<TimePointEmitter &>(e);
            vector(timed.m_Position), real(timed.m_EmissionDelay), real(timed.m_Time);
        }
        if (e.m_IsWaveEmitter) {
            auto &wave = static_cast<WaveEmitter &>(e);
            vector(wave.m_Position), real(wave.m_Angle);
        }
    }

    void particle(Particle &p) {
        color(p.m_Color), color(p.deltaColor);
        vector(p.pos), vector(p.dir), vector(p.prevpos);
        for (float *const x : {&p.m_Angle, &p.m_DeltaAngle, &p.m_Life, &p.m_DeltaTime, &p.m_Size, &p.m_DeltaSize, &p.m_Bounce,
                               &p.m_Weight, &p.m_Surface, &p.m_CurrentFrametime, &p.m_DeltaFrametime, &p.m_Density})
            real(*x);
        number(p.m_CurrentFrame);
    }

    void impact(ParticleImpact &i) {
        vector(i.m_Position), vector(i.m_Direction);
        real(i.m_UVs.x), real(i.m_UVs.y);
    }
};

auto writing(ByteWriter &out) {
    return Members{[&out](auto &n) { out.word(static_cast<std::uint32_t>(n)); }, [&out](float &x) { out.real(x); }};
}
auto reading(ByteReader &in) {
    return Members{[&in](auto &n) { n = static_cast<std::remove_reference_t<decltype(n)>>(in.word()); }, [&in](float &x) { x = in.real(); }};
}

// Particles of the pool for a list of so many, in its order. The list may have any place in the pool.
void take_from_pool(ParticleEmitter &e, int count) {
    e.InitParticleSystem();
    e.particleCount = count;
    Particle *last = nullptr;
    for (int i = 0; i < count; ++i) {
        Particle *const p = e.m_Pool;
        e.m_Pool = p->next;
        p->prev = last;
        p->next = nullptr;
        (last ? last->next : e.particles) = p;
        last = p;
    }
}

}  // namespace

void write_particle_systems(CKContext &ck, ByteWriter &out) {
    auto members = writing(out);
    const XObjectPointerArray blocks = ck.GetObjectListByType(CKCID_BEHAVIOR, FALSE);
    for (CKObject *const block : blocks) {
        ParticleEmitter *const e = emitter_of(static_cast<CKBehavior *>(block));
        if (!e) continue;
        out.word(block->GetID());
        out.number(e->m_MaximumParticles), out.number(e->m_PlaceDraws);
        members.emitter(*e);
        out.number(e->particleCount);
        if (e->m_PlaceDraws != 0)
            for (int i = 0; i < e->particleCount; ++i) out.real(e->GetLives()[i]);
        else
            for (Particle *p = e->particles; p; p = p->next) members.particle(*p);
        out.number(e->m_Impacts.Size());
        for (ParticleImpact &i : e->m_Impacts) {
            members.impact(i);
            out.word(i.m_Object ? i.m_Object->GetID() : 0);
        }
    }
    out.word(0);
}

std::string read_particle_systems(CKContext &ck, ByteReader in) {
    auto members = reading(in);
    while (const CK_ID number = in.word()) {
        CKObject *const block = ck.GetObject(number);
        ParticleEmitter *const e =
            block && block->GetClassID() == CKCID_BEHAVIOR ? emitter_of(static_cast<CKBehavior *>(block)) : nullptr;
        if (!e) return "a particle system that is not here";
        const int most = in.number(), draws = in.number();
        if (most != e->m_MaximumParticles || draws != e->m_PlaceDraws)
            return "the particle system " + std::to_string(number) + " has other settings";
        members.emitter(*e);
        const int count = in.number();
        if (count < 0 || count > most) return "the particle system " + std::to_string(number) + " has more particles than it can";
        if (draws != 0) {
            e->particleCount = count;
            for (int i = 0; i < count; ++i) e->GetLives()[i] = in.real();
        } else {
            take_from_pool(*e, count);
            for (Particle *p = e->particles; p; p = p->next) members.particle(*p);
        }
        e->m_Impacts.Resize(0);
        for (int n = in.number(); n > 0 && in.good(); --n) {
            ParticleImpact impact{};
            members.impact(impact);
            impact.m_Object = CK3dEntity::Cast(ck.GetObject(in.word()));
            e->m_Impacts.PushBack(impact);
        }
    }
    return in.at_end() ? "" : "the particle systems end elsewhere";
}

}  // namespace snapshot
