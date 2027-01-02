#include "state_export.h"

#include "CKAll.h"
#include "CKIpionManager.h"
#include "CKSceneGraph.h"
#include "PhysicsSnapshotState.h"
#include "RCK2dEntity.h"
#include "RCK3dEntity.h"
#include "RCKCamera.h"
#include "RCKLight.h"
#include "RCKMaterial.h"
#include "RCKMesh.h"
#include "RCKRenderManager.h"
#include "RCKRenderObject.h"
#include "RCKTargetCamera.h"
#include "RCKTargetLight.h"
#include "Snapshot/BehaviorState.h"
#include "TT_Gravity_RT/Behaviors/SimpleShadowState.h"
#include "TT_Gravity_RT/Behaviors/SkyState.h"
#include "TT_ParticleSystems_RT/ParticleManager.h"
#include "TimeManager.h"
#include "headless_engine.hpp"
#include "ivp_compact_surface.hxx"
#include "ivp_surman_polygon.hxx"
#include "ivu_x87.hxx"
#include "null_managers.hpp"

#include <game/script_replay.hpp>
#include <physics/physics_direct.hpp>
#include <physics/physics_state.hpp>
#include <session/session_host_world.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

// BallanceMMOServer/sim/null_managers.cpp declares these for itself only.
namespace bmmo::sim {
struct null_sound_source {
    int exists, type, play_position, playing;
    CKWaveFormat format;
    CKWaveSoundSettings settings;
    CKWaveSound3DSettings settings_3d;
};
struct null_sound_minion {
    void *original_source;
    CK_ID entity, original_sound;
    VxVector position, direction, old_position;
    float time_stamp;
    null_sound_source source;
};
bool null_sound_source_get(void *source, null_sound_source &out);
bool null_sound_minions_get(CKContext *context, std::vector<null_sound_minion> &out);
}  // namespace bmmo::sim

int GeneralParticleSystem(const CKBehaviorContext &);

namespace {

const CKGUID kExtra(0x36106bd9, 0x51813906), kShadow(0x7f0517c2, 0x52cc76bb), kSky(0x36691920, 0x3b261630),
    kSpring(0x24a06a3a, 0x7100fce);

uint64_t fnv(const void *p, size_t n, uint64_t h = 1469598103934665603ull) {
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 1099511628211ull;
    return h;
}

uint32_t id_of(CKObject *o) { return o ? static_cast<uint32_t>(o->GetID()) : 0u; }
template <class T> uint32_t id_of(T *o) { return id_of(reinterpret_cast<CKObject *>(o)); }
const char *name_of(CKObject *o) { return o && o->GetName() ? o->GetName() : ""; }

// Calls f(object) for every object of a class and of those derived from it.
template <class T, class F> int each(CKContext *ctx, CK_CLASSID c, F &&f) {
    const XObjectPointerArray &all = ctx->GetObjectListByType(c, TRUE);
    for (int i = 0; i < all.Size(); ++i) f(static_cast<T *>(all[i]));
    return all.Size();
}

bool is_block(CKBehavior *b, const char *prototype) {
    return b->IsUsingFunction() && b->GetPrototypeName() && !std::strcmp(b->GetPrototypeName(), prototype);
}
bool is_block(CKBehavior *b, const CKGUID &prototype) { return b->IsUsingFunction() && b->GetPrototypeGuid() == prototype; }

// The value of a parameter that holds exactly a T, else T{}.
template <class T> T value_of(CKParameter *p) {
    T out{};
    const void *v = p ? p->GetReadDataPtr(FALSE) : nullptr;
    if (v && p->GetDataSize() == static_cast<int>(sizeof(T))) std::memcpy(&out, v, sizeof(T));
    return out;
}
void *pointer_in(CKParameter *p) {
    void *v = nullptr;
    if (p->GetDataSize() >= static_cast<int>(sizeof(v))) std::memcpy(&v, p->GetReadDataPtr(FALSE), sizeof(v));
    return v;
}

bool is_dependencies(const CKGUID &g) {
    return g == CKPGUID_COPYDEPENDENCIES || g == CKPGUID_DELETEDEPENDENCIES || g == CKPGUID_SAVEDEPENDENCIES ||
           g == CKPGUID_REPLACEDEPENDENCIES;
}
// These two block locals hold plain records. Other buffers may hold addresses.
bool is_record(CKParameter *p) {
    CKBehavior *b = CKBehavior::Cast(p->GetOwner());
    return b && ((b->GetPrototypeGuid() == kShadow && b->GetLocalParameter(0) == p) ||
                 (b->GetPrototypeGuid() == kExtra && b->GetLocalParameter(1) == p));
}
// Its type keeps memory of its own and says how to save it. (The save of structures and dependencies reads a null chunk.)
bool owns_memory(CKParameter *p) {
    const CKParameterTypeDesc *t = p->GetParameterType();
    return t && (t->CreateDefaultFunction || t->DeleteFunction) && t->SaveLoadFunction &&
           !(t->dwFlags & CKPARAMETERTYPE_STRUCT) && !is_dependencies(t->Guid);
}
// Its bytes are its value.
bool is_plain(CKParameter *p) {
    const CKGUID g = p->GetGUID();
    if (g == CKPGUID_VOIDBUF) return is_record(p);
    return g != CKPGUID_POINTER && g != CKPGUID_OBJECTARRAY && g != CKPGUID_2DCURVE && !is_dependencies(g) && !owns_memory(p);
}
bool is_address(CKParameter *p) {
    return p && (p->GetGUID() == CKPGUID_POINTER || (p->GetGUID() == CKPGUID_VOIDBUF && !is_record(p)));
}
bool is_set(CKParameter *p) {
    const auto *v = static_cast<const uint8_t *>(p->GetReadDataPtr(FALSE));
    return v && std::any_of(v, v + std::max(p->GetDataSize(), 0), [](uint8_t b) { return b != 0; });
}

ParticleEmitter *emitter_of(CKBehavior *b) {
    // The prototype's function: the block's own may be a stand-in.
    CKBehaviorPrototype *proto = b->IsUsingFunction() ? CKGetPrototypeFromGuid(b->GetPrototypeGuid()) : nullptr;
    if (!proto || proto->GetFunction() != GeneralParticleSystem || b->GetLocalParameterCount() < 1) return nullptr;
    CKParameter *p = b->GetLocalParameter(0);
    return p ? static_cast<ParticleEmitter *>(pointer_in(p)) : nullptr;
}

template <class... Classes> size_t size_among(ParticleEmitter *em) {
    size_t size = 0;
    ((size || (size = dynamic_cast<Classes *>(em) ? sizeof(Classes) : 0)), ...);
    return size;
}

// A Calculator's parsed expression, as Calculator.h has it. That header defines the block's variables, too.
struct CalculatorNode {
    enum { OPERATION = 1, FLOAT, VECTOR, FLOAT_PARAMETER, VECTOR_PARAMETER };
    int type;
    union {
        int operation;
        CKObject *parameter;
        float value[3];
    };
};
struct CalculatorNodes {
    int count;
    const CalculatorNode *nodes;
};

// The callbacks' functions are known by their distance from this one: the player is one program.
void anchor() {}
uint64_t function(const void *f) {
    return f ? static_cast<uint64_t>(reinterpret_cast<intptr_t>(f) - reinterpret_cast<intptr_t>(&anchor)) : 0x8000000000000000ull;
}

// "Class name(prototype) < parent < ... < root script"
std::string path_of(CKObject *o) {
    std::string path;
    for (int depth = 0; o && depth < 12; ++depth) {
        path += (depth ? " < " : std::string(CKClassIDToString(o->GetClassID())) + " ") + name_of(o);
        CKObject *up = nullptr;
        if (CKIsChildClassOf(o, CKCID_BEHAVIOR)) {
            auto *b = static_cast<CKBehavior *>(o);
            if (b->IsUsingFunction() && b->GetPrototypeName()) path += std::string("(") + b->GetPrototypeName() + ")";
            up = b->GetParent();
        } else if (CKIsChildClassOf(o, CKCID_PARAMETER)) {
            up = static_cast<CKParameter *>(o)->GetOwner();
        } else if (o->GetClassID() == CKCID_PARAMETEROPERATION) {
            up = static_cast<CKParameterOperation *>(o)->GetOwner();
        } else if (o->GetClassID() == CKCID_BEHAVIORIO) {
            up = static_cast<CKBehaviorIO *>(o)->GetOwner();
        } else if (o->GetClassID() == CKCID_BEHAVIORLINK) {   // from the output it starts at
            up = static_cast<CKBehaviorLink *>(o)->GetInBehaviorIO();
        }
        o = up;
    }
    std::ranges::replace_if(path, [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    return path;
}

// A scene graph node: the parent and the children by their entities. Its draw stamp is not here.
template <class W> void node(W &w, CKSceneGraphNode *n) {
    w.put(static_cast<uint8_t>(n ? 1 : 0));
    if (!n) return;
    w.put(n->m_Flags), w.put(n->m_Index), w.put(n->m_Bbox), w.put(n->m_Priority), w.put(n->m_MaxPriority);
    w.put(n->m_RenderContextMask), w.put(n->m_EntityMask), w.put(n->m_ChildToBeParsedCount);
    w.put(n->m_Parent ? id_of(n->m_Parent->m_Entity) : 0u);
    w.put(n->m_Children.Size());
    for (int k = 0; k < n->m_Children.Size(); ++k) w.put(n->m_Children[k] ? id_of(n->m_Children[k]->m_Entity) : 0u);
}

template <class W> void source(W &w, const bmmo::sim::null_sound_source &s) {
    w.put(s.exists), w.put(s.type), w.put(s.play_position), w.put(s.playing);
    w.put(s.settings.m_Gain), w.put(s.settings.m_Eq), w.put(s.settings.m_Pitch), w.put(s.settings.m_Priority);
    w.put(s.settings.m_Pan), w.put(s.settings_3d.m_Position);
}

template <class W, class T> void items(W &w, const XArray<T> &a) { w.raw(a.Begin(), a.Size() * sizeof(T)); }

// The three containers of a render context, whose class cannot be named here: a temporary callback is added to each, and
// the render manager's list of temporary ones says where it went. Both are taken away again.
void probe(CKRenderContext *, void *) {}
bool containers_of(CKContext *ctx, CKRenderContext *rc, CKCallbacksContainer *(&out)[3]) {
    static int tag;
    auto *rm = static_cast<RCKRenderManager *>(ctx->GetRenderManager());
    if (!rm) return false;
    auto &pre = rm->m_TemporaryPreRenderCallbacks, &post = rm->m_TemporaryPostRenderCallbacks;
    const int pre0 = pre.Size(), post0 = post.Size();
    rc->AddPreRenderCallBack(probe, &tag, TRUE);
    rc->AddPostRenderCallBack(probe, &tag, TRUE, TRUE);
    rc->AddPostSpriteRenderCallBack(probe, &tag, TRUE);
    const bool found = pre.Size() == pre0 + 1 && post.Size() == post0 + 2;
    if (found) {
        out[0] = static_cast<CKCallbacksContainer *>(pre[pre0].callback);
        out[1] = static_cast<CKCallbacksContainer *>(post[post0].callback);
        out[2] = static_cast<CKCallbacksContainer *>(post[post0 + 1].callback);
    }
    rc->RemovePreRenderCallBack(probe, &tag);
    rc->RemovePostRenderCallBack(probe, &tag);
    rc->RemovePostSpriteRenderCallBack(probe, &tag);
    pre.Resize(pre0), post.Resize(post0);
    return found;
}

}  // namespace

CKStateExport::CKStateExport(bmmo::sim::headless_engine &engine, double interval_ms, std::filesystem::path folder)
    : engine_(engine), ctx_(engine.context()), interval_ms_(interval_ms), folder_(std::move(folder)), next_ms_(interval_ms) {
    after_tick(-1);   // the physics keeps a log of its bodies from the first time it is asked for
}

void CKStateExport::after_tick(int64_t frame) {
    CKIpionManager *physics = engine_.physics();
    if (!physics) return;
    bmmo::session::parse_event_log(bmmo::physics::drain_event_log(physics), [&](const std::string &kind, const std::string &entry) {
        bmmo::session::local_birth body;
        if (kind != "recipe" || !bmmo::session::parse_recipe_event(entry, body)) return;
        lifetimes_[body.name] = birth_count_++;
        const char *surface = body.recipe.collision_surface;
        if (*surface) surfaces_.emplace(surface, std::find(surface, surface + sizeof(body.recipe.collision_surface), '\0'));
        Writer w{births_};
        w.put(frame), w.part(body.name), w.part(body.group), w.put(body.recipe);
        w.part(body.matrix, sizeof(body.matrix)), w.part(body.local_matrix, sizeof(body.local_matrix));
        w.put(static_cast<uint8_t>(body.has_parent)), w.put(static_cast<uint8_t>(body.has_local));
    });
}

bool CKStateExport::before_frame(int64_t frame, double game_time_ms, const std::vector<uint8_t> &host, uint32_t random,
                                 std::string &error) {
    // An object that waits for its deletion is neither there nor gone: the next frame is taken.
    if ((!first_ && game_time_ms < next_ms_) || deletions_pending()) return true;
    next_ms_ = (std::floor(game_time_ms / interval_ms_) + 1) * interval_ms_;
    name_addresses();
    if (first_) {
        names_.open(folder_ / "names.txt", std::ios::binary);
        names_ << "sizes " << sizeof(bmmo_physics_globals) << ' ' << sizeof(IVP_X87_Control) << '\n';
        take_baseline();
        if (!write_first_picture()) return error = "cannot write into " + folder_.string(), false;
        first_ = false;
    }
    const IVP_X87_Control x87 = IVP_X87_Control::current();
    Bytes file, one;
    Writer w{file}, part{one};
    w.put(base_.hash()), w.put(frame), w.part(host);
    using X = CKStateExport;
    for (void (X::*fill)(Writer &) :
         {&X::time, &X::tt_time, &X::behaviors, &X::links, &X::parameters, &X::beobjects, &X::messages, &X::behavior_manager,
          &X::scenes, &X::arrays, &X::entities, &X::render, &X::entities_2d, &X::shadow, &X::particles, &X::input, &X::sound,
          &X::groups, &X::attributes, &X::heap_parameters, &X::opaque, &X::derived_2d, &X::picture<CKCID_MATERIAL>,
          &X::picture<CKCID_LIGHT>, &X::picture<CKCID_CAMERA>, &X::picture<CKCID_TEXTURE>, &X::picture<CKCID_SCENE>,
          &X::picture<CKCID_MESH>, &X::sky, &X::callbacks, &X::render_contexts, &X::dependencies, &X::objects, &X::allocator}) {
        one.clear();
        (this->*fill)(part);
        w.part(one);
    }
    new_objects(w);
    w.put(initial_conditions());
    if (!physics(w, error)) return false;
    w.put(x87), w.put(random), w.put(engine_.ticks()), w.put(birth_count_), w.raw(births_.data(), births_.size());
    note_names(frame);
    std::ofstream out(folder_ / ("state_" + std::to_string(frame) + ".snap"), std::ios::binary);
    out.write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
    out.close();
    if (!out || !names_) return error = "cannot write into " + folder_.string(), false;
    return true;
}

bool CKStateExport::deletions_pending() const {
    return std::ranges::any_of(ctx_->m_ObjectManager->m_DeferredDeletions, [](const auto &d) { return d.Size() != 0; });
}

// A line "state F", then the objects that are new or have another path since the state before, "id<tab>path"; one that is
// gone has no path. Ids are used again after a level is left or started again, so a name holds for its state only.
void CKStateExport::note_names(int64_t frame) {
    names_ << "state " << frame << '\n';
    std::unordered_map<uint32_t, std::string> now;
    each<CKObject>(ctx_, CKCID_OBJECT, [&](CKObject *o) { now[id_of(o)] = path_of(o); });
    for (const auto &[id, path] : now)
        if (auto had = paths_.find(id); had == paths_.end() || had->second != path) names_ << id << '\t' << path << '\n';
    for (const auto &[id, path] : paths_)
        if (!now.count(id)) names_ << id << "\t\n";
    names_.flush();
    paths_ = std::move(now);
}

// By id: the class and what tells one object of the class from another, then the flags. 0: no object.
std::vector<uint64_t> CKStateExport::object_table() const {
    CKObjectManager *om = ctx_->m_ObjectManager;
    std::vector<uint64_t> out(static_cast<size_t>(om->m_ObjectCount) + 1, 0);
    for (int id = 1; id <= om->m_ObjectCount; ++id) {
        CKObject *o = om->GetObject(id);
        if (!o) continue;
        CKGUID g(0, 0);
        if (CKIsChildClassOf(o, CKCID_PARAMETER)) g = static_cast<CKParameter *>(o)->GetGUID();
        else if (CKIsChildClassOf(o, CKCID_PARAMETERIN)) g = static_cast<CKParameterIn *>(o)->GetGUID();
        else if (o->GetClassID() == CKCID_BEHAVIOR) g = static_cast<CKBehavior *>(o)->GetPrototypeGuid();
        const uint32_t h = (g.d1 * 2654435761u) ^ (g.d2 * 40503u);
        const uint32_t kind = (static_cast<uint32_t>(o->GetClassID() + 1) & 0xFFFFu) | (h ^ (h >> 16)) << 16;
        out[id] = static_cast<uint64_t>(kind) << 32 | o->GetObjectFlags();
    }
    return out;
}

void CKStateExport::take_baseline() {
    CKObjectManager *om = ctx_->m_ObjectManager;
    base_.objects = object_table();
    for (int id = 0; id <= om->m_ObjectCount; ++id) base_.lifetimes.push_back(id ? ctx_->GetObjectHandle(id).Lifetime : 0);
    for (int c = 0; c < om->m_ClassLists.Size(); ++c)
        base_.class_lists.emplace_back(om->m_ClassLists[c].Begin(), om->m_ClassLists[c].End());
    base_.dynamic.assign(om->m_DynamicObjects.Begin(), om->m_DynamicObjects.End());
    for (CK_CLASSID c : {CKCID_MATERIAL, CKCID_LIGHT, CKCID_CAMERA, CKCID_TEXTURE, CKCID_SCENE, CKCID_MESH})
        each<CKObject>(ctx_, c, [&](CKObject *o) { record(o, base_.picture[id_of(o)]); });
}

uint64_t CKStateExport::Baseline::hash() const {
    uint64_t h = fnv(objects.data(), objects.size() * sizeof(uint64_t));
    std::set<uint32_t> ids;
    for (const auto &[id, bytes] : picture) ids.insert(id);
    for (uint32_t id : ids) h = fnv(&id, sizeof(id), h);
    for (const auto &l : class_lists) {
        const uint64_t n = l.size();
        h = fnv(l.data(), l.size() * sizeof(uint32_t), fnv(&n, sizeof(n), h));
    }
    return fnv(dynamic.data(), dynamic.size() * sizeof(uint32_t), h);
}

bool CKStateExport::write_first_picture() {
    Bytes bytes;
    Writer w{bytes};
    for (const auto &[id, one] : base_.picture) w.put(id), w.part(one);
    std::ofstream out(folder_ / "first_picture.bin", std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

void CKStateExport::name_addresses() {
    addresses_.clear();
    const auto name = [&](const void *p, uint64_t kind, uint32_t value) {
        if (p) addresses_.emplace(p, kind << 56 | value);
    };
    std::vector<std::pair<const void *, uint32_t>> buffers;
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        if (!b->IsUsingFunction()) return;
        name(emitter_of(b), 2, id_of(b));
        for (int k = 0; k < b->GetLocalParameterCount() && k < 255; ++k) {
            CKParameter *p = b->GetLocalParameter(k);
            const uint32_t local = id_of(b) | static_cast<uint32_t>(k) << 24;
            if (p && p->GetGUID() == CKPGUID_VOIDBUF) buffers.emplace_back(p->GetReadDataPtr(FALSE), local);
            else if (p && p->GetGUID() == CKPGUID_POINTER) name(pointer_in(p), 2, local);
        }
    });
    each<CKObject>(ctx_, CKCID_OBJECT, [&](CKObject *o) { name(o, 1, id_of(o)); });
    for (const auto &[p, local] : buffers) name(p, 6, local);
    for (int i = 0; i < ctx_->GetManagerCount(); ++i) name(ctx_->GetManager(i), 5, static_cast<uint32_t>(i));
}

uint64_t CKStateExport::argument(const void *address) {
    if (!address) return 0;
    if (const auto known = addresses_.find(address); known != addresses_.end()) return known->second;
    // Many callbacks take their block's id as the argument.
    if (const auto v = reinterpret_cast<uintptr_t>(address); v < 1u << 24 && ctx_->GetObject(static_cast<CK_ID>(v))) return 4ull << 56 | v;
    return 0xFEull << 56 | unnamed_.emplace(address, unnamed_.size()).first->second;
}

void CKStateExport::container(Writer &w, const CKCallbacksContainer *c) {
    w.put(static_cast<uint8_t>(c ? 1 : 0));
    if (!c) return;
    for (const XClassArray<VxCallBack> *list : {&c->m_PreCallBacks, &c->m_PostCallBacks}) {
        w.put(list->Size());
        for (int i = 0; i < list->Size(); ++i) {
            const VxCallBack &cb = (*list)[i];
            w.put(function(cb.callback)), w.put(argument(cb.argument)), w.put(static_cast<int32_t>(cb.temp));
        }
    }
    w.put(static_cast<uint8_t>(c->m_Callback ? 1 : 0));
    if (c->m_Callback) w.put(function(c->m_Callback->callback)), w.put(argument(c->m_Callback->argument));
}

void CKStateExport::objects(Writer &w) {
    const std::vector<uint64_t> now = object_table();
    w.put(ctx_->m_ObjectManager->m_ObjectCount);
    for (size_t id = 1; id < std::max(now.size(), base_.objects.size()); ++id) {
        const uint64_t is = id < now.size() ? now[id] : 0, was = id < base_.objects.size() ? base_.objects[id] : 0;
        if (is != was) w.put(static_cast<uint32_t>(id)), w.put(is);
    }
}

// Those the first state did not have, or had another of under the number.
void CKStateExport::new_objects(Writer &w) {
    const std::vector<uint64_t> now = object_table();
    std::vector<uint32_t> ids;
    for (uint32_t id = 1; id < now.size(); ++id)
        if (now[id] && (id >= base_.objects.size() || now[id] >> 32 != base_.objects[id] >> 32 ||
                        ctx_->GetObjectHandle(id).Lifetime != base_.lifetimes[id]))
            ids.push_back(id);
    w.put(static_cast<uint64_t>(ids.size()));
    for (uint32_t id : ids) w.put(id), w.part(std::string(name_of(ctx_->GetObject(id))));
}

void CKStateExport::allocator(Writer &w) {
    CKObjectManager *om = ctx_->m_ObjectManager;
    // The length, how much of it is the baseline's, and the rest.
    const auto put_list = [&](const auto &ids, const std::vector<uint32_t> &was) {
        const int same = static_cast<int>(std::mismatch(ids.Begin(), ids.End(), was.begin(), was.end()).first - ids.Begin());
        w.put(ids.Size()), w.put(same);
        for (int k = same; k < ids.Size(); ++k) w.put(static_cast<uint32_t>(ids[k]));
    };
    w.put(om->m_FreeObjectIDs.Size());
    for (int k = 0; k < om->m_FreeObjectIDs.Size(); ++k) w.put(static_cast<uint32_t>(om->m_FreeObjectIDs[k]));
    w.put(om->m_ClassLists.Size());
    for (int c = 0; c < om->m_ClassLists.Size(); ++c)
        put_list(om->m_ClassLists[c], c < static_cast<int>(base_.class_lists.size()) ? base_.class_lists[c] : std::vector<uint32_t>{});
    put_list(om->m_DynamicObjects, base_.dynamic);
}

void CKStateExport::time(Writer &w) {
    CKTimeManager *tm = ctx_->GetTimeManager();
    w.put(ctx_->GetRandomSeed());
    // The others are the wall clock.
    w.put(tm->m_MainTickCount), w.put(tm->m_PlayTime), w.put(tm->m_DeltaTime), w.put(tm->m_LimitFrameRate);
    w.put(tm->m_LimitBehRate), w.put(tm->m_MaximumDeltaTime), w.put(tm->m_MinimumDeltaTime);
    w.put(tm->m_LimitOptions), w.put(tm->m_LimitFPSDeltaTime), w.put(tm->m_LimitBehDeltaTime);
    w.put(tm->m_Paused), w.put(tm->m_TimeScaleFactor);
}

void CKStateExport::tt_time(Writer &w) {
    TimeManager *tt = TimeManager::GetManager(ctx_);
    w.put(static_cast<uint8_t>(tt ? 1 : 0));
    if (tt) w.put(tt->m_Timing), w.put(tt->m_Time);
}

void CKStateExport::behaviors(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_BEHAVIOR, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *b = static_cast<CKBehavior *>(all[i]);
        w.put(id_of(b)), w.put(b->m_Flags), w.put(b->m_LastExecutionTime);
        for (const auto *ports : {&b->m_InputArray, &b->m_OutputArray}) {
            w.put(ports->Size());
            for (int k = 0; k < ports->Size(); ++k) w.put((*ports)[k]->GetObjectFlags());
        }
        const int waiting = b->m_GraphData ? b->m_GraphData->m_Links.Size() : -1;
        w.put(waiting);
        for (int k = 0; k < waiting; ++k) w.put(id_of(b->m_GraphData->m_Links[k]));
    }
}

void CKStateExport::links(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_BEHAVIORLINK, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *l = static_cast<CKBehaviorLink *>(all[i]);
        w.put(id_of(l)), w.put(l->m_ActivationDelay), w.put(l->m_InitialActivationDelay), w.put(l->m_OldFlags);
    }
}

void CKStateExport::parameters(Writer &w) {
    each<CKParameter>(ctx_, CKCID_PARAMETER, [&](CKParameter *p) {
        if (is_plain(p)) w.put(id_of(p)), w.block(p->m_Buffer, p->m_Buffer ? std::max(p->m_Size, 0) : 0);
    });
}

void CKStateExport::heap_parameters(Writer &w) {
    Bytes value;
    each<CKParameter>(ctx_, CKCID_PARAMETER, [&](CKParameter *p) {
        if (!owns_memory(p)) return;
        value.clear();
        if (p->GetGUID() == CKPGUID_OBJECTARRAY) {
            const auto *ids = value_of<XObjectArray *>(p);
            Writer v{value};
            v.put(ids ? ids->Size() : -1);
            for (int k = 0; ids && k < ids->Size(); ++k) v.put(static_cast<uint32_t>((*ids)[k]));
        } else {
            CKStateChunk *chunk = nullptr;
            p->GetParameterType()->SaveLoadFunction(p, &chunk, FALSE);
            if (chunk) {
                value.resize(static_cast<size_t>(std::max(chunk->ConvertToBuffer(nullptr), 0)));
                if (!value.empty()) chunk->ConvertToBuffer(value.data());
                DeleteCKStateChunk(chunk);
            }
        }
        w.put(id_of(p)), w.block(value.data(), value.size());
    });
}

void CKStateExport::dependencies(Writer &w) {
    each<CKParameter>(ctx_, CKCID_PARAMETER, [&](CKParameter *p) {
        if (!is_dependencies(p->GetGUID())) return;
        const auto *d = value_of<CKDependencies *>(p);
        w.put(id_of(p)), w.put(d ? static_cast<int>(d->m_Flags) : -1), w.put(d ? d->Size() : -1);
        for (int k = 0; d && k < d->Size(); ++k) w.put((*d)[k]);
    });
}

// The blocks with an address or a buffer in a local. For those whose local is set once: whether it is, and its size. The
// expression of a Calculator as values. What the others point to is in the parts of the physics, the particles and the sky.
void CKStateExport::opaque(Writer &w) {
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        if (!b->IsUsingFunction()) return;
        const auto local = [&](int k) { return b->GetLocalParameter(k); };
        const int count = b->GetLocalParameterCount();
        bool any = false;
        for (int k = 0; k < count && !any; ++k) any = is_address(local(k)) && is_set(local(k));
        if (!any) return;
        const bool constant = is_block(b, "Op") || is_block(b, "Text Display") || is_block(b, "TT_TextureSine");
        w.put(id_of(b)), w.put(static_cast<uint8_t>(constant ? 1 : 0));
        for (int k = 0; constant && k < count; ++k) {
            if (!local(k) || (local(k)->GetGUID() != CKPGUID_POINTER && local(k)->GetGUID() != CKPGUID_VOIDBUF)) continue;
            const uint32_t size = local(k)->GetReadDataPtr(FALSE) ? std::max(local(k)->GetDataSize(), 0) : 0;
            w.put(k), w.put(static_cast<uint32_t>(1 + sizeof(size)));
            w.put(static_cast<uint8_t>(is_set(local(k)) ? 1 : 0)), w.put(size);
        }
        if (is_block(b, "Calculator")) {
            const auto *all = static_cast<const CalculatorNodes *>(local(1)->GetReadDataPtr(FALSE));
            w.put(1000), w.put(static_cast<uint32_t>(all->count * 4 * sizeof(int)));
            for (int i = 0; i < all->count; ++i) {
                const CalculatorNode &n = all->nodes[i];
                int v[4] = {n.type};
                if (n.type == n.OPERATION) v[1] = n.operation;
                else if (n.type == n.FLOAT_PARAMETER || n.type == n.VECTOR_PARAMETER) v[1] = static_cast<int>(id_of(n.parameter));
                else std::memcpy(v + 1, n.value, n.type == n.FLOAT ? sizeof(float) : sizeof(n.value));
                w.put(v);
            }
        }
        w.put(-1);
    });
}

void CKStateExport::message(Writer &w, CKMessage *m) {
    w.put(static_cast<int32_t>(m->GetMsgType())), w.put(id_of(m->GetSender())), w.put(static_cast<int32_t>(m->GetSendingType()));
    w.put(static_cast<uint32_t>(m->m_Recipient)), w.put(static_cast<int32_t>(m->GetParameterCount()));
    for (int i = 0; i < m->GetParameterCount(); ++i) w.put(id_of(m->GetParameter(i)));
}

void CKStateExport::beobjects(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_BEOBJECT, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *b = static_cast<CKBeObject *>(all[i]);
        w.put(id_of(b)), w.put(b->m_Waiting), w.put(b->m_Priority), w.put(b->m_LastExecutionTime);
        const int n = b->m_LastFrameMessages ? b->m_LastFrameMessages->Size() : 0;
        w.put(n);
        for (int k = 0; k < n; ++k) message(w, (*b->m_LastFrameMessages)[k]);
    }
}

void CKStateExport::messages(Writer &w) {
    CKMessageManager *mm = ctx_->GetMessageManager();
    w.put(mm->GetMessageTypeCount());
    for (int t = 0; t < mm->GetMessageTypeCount(); ++t) {
        const CKWaitingObjectArray *a = mm->m_MsgWaitingList ? mm->m_MsgWaitingList[t] : nullptr;
        const int n = a && a->Size() ? a->Size() : -1;   // no list and an empty one wait for the same: nothing
        w.put(n);
        for (int k = 0; k < n; ++k) w.put(id_of((*a)[k].m_BeObject)), w.put(id_of((*a)[k].m_Behavior)), w.put(id_of((*a)[k].m_Output));
    }
    w.put(mm->m_ReceivedMsgThisFrame.Size());
    for (int k = 0; k < mm->m_ReceivedMsgThisFrame.Size(); ++k) message(w, mm->m_ReceivedMsgThisFrame[k]);
    w.put(mm->m_LastFrameObjects.Size());
    for (int k = 0; k < mm->m_LastFrameObjects.Size(); ++k) w.put(id_of(mm->m_LastFrameObjects[k]));
}

void CKStateExport::behavior_manager(Writer &w) {
    CKBehaviorManager &bm = *ctx_->GetBehaviorManager();
    for (const auto *list : {&bm.m_BeObjects, &bm.m_Behaviors}) {
        w.put(list->Size());
        for (int i = 0; i < list->Size(); ++i) w.put(id_of((*list)[i]));
    }
    std::map<uint32_t, int> next;   // the table's own order is no state
    for (auto it = bm.m_BeObjectNextFrame.Begin(); it != bm.m_BeObjectNextFrame.End(); ++it) next[it.GetKey()] = *it;
    w.put(static_cast<int>(next.size()));
    for (auto [id, value] : next) w.put(id), w.put(value);
}

void CKStateExport::scenes(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_SCENE, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *scene = static_cast<CKScene *>(all[i]);
        std::map<uint32_t, CKDWORD> flags;
        for (CKSODHashIt it = scene->m_SceneObjects.Begin(); it != scene->m_SceneObjects.End(); ++it) flags[it.GetKey()] = (*it).m_Flags;
        w.put(id_of(scene)), w.put(static_cast<int>(flags.size()));
        for (auto [id, f] : flags) w.put(id), w.put(f);
    }
}

// The chunks Restore IC reads, by scene and object, as a hash of their size and checksum. A chunk is replaced, never edited.
uint64_t CKStateExport::initial_conditions() {
    std::map<uint64_t, uint64_t> all;
    each<CKScene>(ctx_, CKCID_SCENE, [&](CKScene *scene) {
        for (CKSODHashIt it = scene->m_SceneObjects.Begin(); it != scene->m_SceneObjects.End(); ++it) {
            CKStateChunk *c = (*it).m_InitialValue;
            if (!c) continue;
            const uint64_t size = static_cast<uint64_t>(c->GetDataSize());
            uint64_t &content = chunks_[reinterpret_cast<uintptr_t>(c) * 31 + size];
            if (!content) content = size << 32 | c->ComputeCRC(0);
            all[static_cast<uint64_t>(id_of(scene)) << 32 | it.GetKey()] = content;
        }
    });
    uint64_t h = fnv(nullptr, 0);
    for (auto &[key, content] : all) h = fnv(&content, sizeof(content), fnv(&key, sizeof(key), h));
    return h;
}

void CKStateExport::arrays(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_DATAARRAY, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *a = static_cast<CKDataArray *>(all[i]);
        const int columns = a->GetColumnCount(), rows = a->GetRowCount();
        w.put(id_of(a)), w.put(columns), w.put(rows);
        for (int c = 0; c < columns; ++c) w.put(static_cast<int>(a->GetColumnType(c)));
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                const CKUINTPTR v = (*a->m_DataMatrix[r])[c];
                if (a->GetColumnType(c) == CKARRAYTYPE_STRING) {
                    const char *text = reinterpret_cast<const char *>(v);
                    w.put(static_cast<uint8_t>(text ? 1 : 0)), w.block(text, text ? std::strlen(text) : 0);
                } else if (a->GetColumnType(c) == CKARRAYTYPE_PARAMETER) {
                    w.put(id_of(reinterpret_cast<CKParameter *>(v)));   // its value is among the parameters'
                } else {
                    w.put(static_cast<uint32_t>(v));
                }
            }
    }
}

void CKStateExport::groups(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_GROUP, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *g = static_cast<CKGroup *>(all[i]);
        w.put(id_of(g)), w.put(g->GetObjectCount());
        for (int k = 0; k < g->GetObjectCount(); ++k) w.put(id_of(g->GetObject(k)));
    }
}

void CKStateExport::attributes(Writer &w) {
    each<CKBeObject>(ctx_, CKCID_BEOBJECT, [&](CKBeObject *b) {
        if (!b->GetAttributeCount()) return;
        std::set<int> types;   // the object's own table is a hash
        for (int k = 0; k < b->GetAttributeCount(); ++k) types.insert(b->GetAttributeType(k));
        w.put(id_of(b)), w.put(static_cast<int>(types.size()));
        for (int t : types) w.put(t);
    });
    w.put(-1);
    CKAttributeManager *am = ctx_->GetAttributeManager();
    for (int t = 0; t < am->GetAttributeCount(); ++t)
        for (const XObjectPointerArray *l : {&am->GetAttributeListPtr(t), &am->GetGlobalAttributeListPtr(t)}) {
            if (!l->Size()) continue;
            w.put(t), w.put(l->Size());
            for (int k = 0; k < l->Size(); ++k) w.put(id_of((*l)[k]));
        }
}

void CKStateExport::entities(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_3DENTITY, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *e = static_cast<RCK3dEntity *>(all[i]);
        w.put(id_of(e)), w.put(id_of(e->m_Parent)), w.put(e->m_Children.Size());
        for (int k = 0; k < e->m_Children.Size(); ++k) w.put(id_of(e->m_Children[k]));
        w.put(e->m_LocalMatrix), w.put(e->m_WorldMatrix), w.put(e->m_InverseWorldMatrix);
        w.put(e->m_MoveableFlags), w.put(e->m_3dEntityFlags);
        w.put(e->m_LocalBoundingBox), w.put(e->m_WorldBoundingBox), w.put(e->m_HierarchicalBox);
        w.put(e->m_RenderExtents), w.put(id_of(e->m_CurrentMesh));
        node(w, e->m_SceneGraphNode);
    }
}

void CKStateExport::entities_2d(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_2DENTITY, TRUE);
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *e = static_cast<RCK2dEntity *>(all[i]);
        w.put(id_of(e)), w.put(id_of(e->m_Parent)), w.put(id_of(e->m_Material)), w.put(e->m_Children.Size());
        for (int k = 0; k < e->m_Children.Size(); ++k) w.put(id_of(e->m_Children[k]));
        w.put(e->m_Rect), w.put(e->m_SourceRect), w.put(e->m_Flags), w.put(e->m_ZOrder);
        w.put(static_cast<uint8_t>(e->m_HomogeneousRect ? 1 : 0));
        if (e->m_HomogeneousRect) w.put(*e->m_HomogeneousRect);
    }
}

void CKStateExport::derived_2d(Writer &w) {
    each<RCK2dEntity>(ctx_, CKCID_2DENTITY, [&](RCK2dEntity *e) { w.put(id_of(e)), w.put(e->m_VtxPos), w.put(e->m_SrcRect); });
}

void CKStateExport::render(Writer &w) {
    auto *rm = static_cast<RCKRenderManager *>(ctx_->GetRenderManager());
    w.put(static_cast<uint8_t>(rm ? 1 : 0));
    if (!rm) return;
    w.put(rm->m_MovedEntities.Size());
    for (int k = 0; k < rm->m_MovedEntities.Size(); ++k) w.put(id_of(rm->m_MovedEntities[k]));
    w.put(rm->m_Entities.Size());
    for (int k = 0; k < rm->m_Entities.Size(); ++k) w.put(id_of(rm->m_Entities[k]));
    node(w, &rm->m_SceneGraphRootNode);
    const auto &transparent = rm->m_SceneGraphRootNode.m_TransparentObjects;   // of the last draw
    w.put(transparent.Size());
    for (int k = 0; k < transparent.Size(); ++k) w.put(transparent[k].m_Node ? id_of(transparent[k].m_Node->m_Entity) : 0u);
    std::vector<std::pair<uint32_t, CKDWORD>> stamps;
    each<RCK3dEntity>(ctx_, CKCID_3DENTITY, [&](RCK3dEntity *e) {
        if (e->m_SceneGraphNode && e->m_SceneGraphNode->m_TimeFpsCalc) stamps.emplace_back(id_of(e), e->m_SceneGraphNode->m_TimeFpsCalc);
    });
    w.put(static_cast<int>(stamps.size()));
    for (auto [id, stamp] : stamps) w.put(id), w.put(stamp);
}

void CKStateExport::shadow(Writer &w) {
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        if (is_block(b, kShadow)) w.put(id_of(b)), w.put(GetTTSimpleShadowMaterialID(b));
    });
}

void CKStateExport::sky(Writer &w) {
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        if (!is_block(b, kSky)) return;
        SkyImage x;
        GetSkyImage(b, &x);
        w.put(id_of(b)), w.put(x.exists), w.put(x.effect), w.put(x.projmat), w.put(x.entity), w.put(x.orientation), w.put(x.is_on);
    });
}

// An emitter without the addresses it holds, then its particles with their links as indices, or only their lives when it
// keeps no more. An index is -1 for a free particle's old link out of the pool, too.
void CKStateExport::particles(Writer &w) {
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        ParticleEmitter *em = emitter_of(b);
        if (!em) return;
        Bytes one;
        Writer e{one};
        const size_t size = size_among<TimePointEmitter, WaveEmitter, CubicEmitter, CurveEmitter, CylindricalEmitter, DiscEmitter,
                                       LineEmitter, ObjectEmitter, PlanarEmitter, SphericalEmitter, PointEmitter>(em);
        e.block(em, size);
        const auto clear = [&](const auto &field) {
            std::memset(one.data() + 4 + (reinterpret_cast<const char *>(&field) - reinterpret_cast<const char *>(em)), 0, sizeof(field));
        };
        std::memset(one.data() + 4, 0, sizeof(void *));   // the virtual table
        clear(em->particles), clear(em->m_BackPool), clear(em->m_Pool), clear(em->m_Context), clear(em->m_Impacts);
        clear(em->m_RenderParticlesCallback), clear(em->m_Changes);
        if (em->m_PlaceDraws) {
            e.put(-2 - em->m_MaximumParticles), e.raw(em->GetLives(), em->particleCount * sizeof(float));
        } else {
            const int count = em->m_BackPool ? em->m_MaximumParticles : -1;
            const auto *pool = reinterpret_cast<const Particle *>(reinterpret_cast<uintptr_t>(em->m_BackPool + 15) & ~uintptr_t{15});
            const auto index = [&](const Particle *p) { return count > 0 && p >= pool && p < pool + count ? static_cast<int>(p - pool) : -1; };
            e.put(count);
            for (int i = 0; i < count; ++i) {
                Particle p;
                std::memcpy(&p, pool + i, sizeof(p));
                const int links[2] = {index(p.prev), index(p.next)};
                p.prev = p.next = nullptr;
                auto *bytes = reinterpret_cast<char *>(&p);   // its padding holds what the memory held
                std::fill(bytes + offsetof(Particle, m_Life) + sizeof(p.m_Life), bytes + offsetof(Particle, prev), 0);
                std::fill(bytes + offsetof(Particle, prevpos) + sizeof(p.prevpos), bytes + sizeof(p), 0);
                e.put(p), e.put(links);
            }
            e.put(index(em->particles)), e.put(index(em->m_Pool)), e.put(em->m_Impacts.Size());
            for (int i = 0; i < em->m_Impacts.Size(); ++i) {
                ParticleImpact x = em->m_Impacts[i];
                const uint32_t object = id_of(x.m_Object);
                x.m_Object = nullptr;
                e.put(x), e.put(object);
            }
        }
        w.put(id_of(b)), w.block(one.data(), one.size());
    });
}

void CKStateExport::sound(Writer &w) {
    const XObjectPointerArray &all = ctx_->GetObjectListByType(CKCID_WAVESOUND, TRUE);
    std::unordered_map<void *, uint32_t> by_source;
    w.put(all.Size());
    for (int i = 0; i < all.Size(); ++i) {
        auto *s = static_cast<CKWaveSound *>(all[i]);
        by_source[s->m_Source] = id_of(s);
        w.put(id_of(s)), w.put(s->m_State), w.put(s->m_AttachedObject), w.put(s->m_OldPosition), w.put(s->m_Position);
        w.put(s->m_Direction), w.put(s->m_FinalGain), w.put(s->m_FadeTime), w.put(s->m_CurrentTime), w.put(s->m_BufferPos);
        w.put(s->m_BufferSize), w.put(s->m_DataRead), w.put(s->m_DataToRead), w.put(s->m_DataPlayed), w.put(s->m_OldCursorPos);
        w.put(s->m_Duration);
        bmmo::sim::null_sound_source played;
        bmmo::sim::null_sound_source_get(s->m_Source, played);
        source(w, played);
    }
    std::vector<bmmo::sim::null_sound_minion> instances;
    w.put(bmmo::sim::null_sound_minions_get(ctx_, instances) ? static_cast<int>(instances.size()) : -1);
    for (const auto &m : instances) {
        const auto of = by_source.find(m.original_source);
        w.put(of == by_source.end() ? 0u : of->second), w.put(m.entity), w.put(m.original_sound), w.put(m.position);
        w.put(m.direction), w.put(m.old_position), w.put(m.time_stamp);
        source(w, m.source);
    }
}

void CKStateExport::input(Writer &w) {
    bmmo::sim::null_input_state keys{};
    const bool have = bmmo::sim::null_input_state_get(ctx_, keys);
    w.put(static_cast<uint8_t>(have ? 1 : 0));
    if (have) w.put(keys);
}

void CKStateExport::render_contexts(Writer &w) {
    each<CKRenderContext>(ctx_, CKCID_RENDERCONTEXT, [&](CKRenderContext *rc) {
        w.put(id_of(rc)), w.put(rc->GetAmbientLight()), w.put(static_cast<int32_t>(rc->GetFogMode())), w.put(rc->GetFogStart());
        w.put(rc->GetFogEnd()), w.put(rc->GetFogDensity()), w.put(rc->GetFogColor()), w.put(id_of(rc->GetAttachedCamera()));
        CKCallbacksContainer *three[3];
        const bool found = containers_of(ctx_, rc, three);
        w.put(static_cast<uint8_t>(found ? 1 : 0));
        for (int k = 0; found && k < 3; ++k) container(w, three[k]);
    });
}

void CKStateExport::callbacks(Writer &w) {
    Bytes one;
    Writer c{one};
    each<RCKRenderObject>(ctx_, CKCID_RENDEROBJECT, [&](RCKRenderObject *o) {
        one.clear();
        container(c, o->m_Callbacks);
        if (one.size() > 1) w.put(id_of(o)), w.block(one.data(), one.size());
    });
    each<RCKMesh>(ctx_, CKCID_MESH, [&](RCKMesh *m) {
        one.clear();
        container(c, m->m_RenderCallbacks), container(c, m->m_SubMeshCallbacks);
        if (one.size() > 2) w.put(id_of(m)), w.block(one.data(), one.size());
    });
}

template <int CLASS> void CKStateExport::picture(Writer &w) {
    Bytes now;
    each<CKObject>(ctx_, CLASS, [&](CKObject *o) {
        record(o, now);
        const auto was = base_.picture.find(id_of(o));
        if (was == base_.picture.end() || was->second != now) w.put(id_of(o)), w.block(now.data(), now.size());
    });
}

// What scripts and drawing change in an object of the picture.
void CKStateExport::record(CKObject *o, Bytes &out) {
    out.clear();
    Writer w{out};
    if (CKIsChildClassOf(o, CKCID_MATERIAL)) {
        auto *m = static_cast<RCKMaterial *>(o);
        w.put(m->m_MaterialData), w.put(m->m_SpecularColor);
        for (CKTexture *t : m->m_Textures) w.put(id_of(t));
        w.put(m->m_TextureBlendMode), w.put(m->m_TextureMinMode), w.put(m->m_TextureMagMode), w.put(m->m_SourceBlend);
        w.put(m->m_DestBlend), w.put(m->m_ShadeMode), w.put(m->m_FillMode), w.put(m->m_TextureAddressMode);
        w.put(m->m_TextureBorderColor), w.put(m->m_Flags), w.put(m->m_AlphaRef), w.put(id_of(m->m_EffectParameter));
        w.put(function(reinterpret_cast<const void *>(m->m_Callback))), w.put(argument(m->m_CallbackArgument));
    } else if (CKIsChildClassOf(o, CKCID_LIGHT)) {
        auto *l = static_cast<RCKLight *>(o);
        w.put(l->m_LightData), w.put(l->m_Flags), w.put(l->m_LightPower);
        w.put(o->GetClassID() == CKCID_TARGETLIGHT ? static_cast<uint32_t>(static_cast<RCKTargetLight *>(o)->m_Target) : 0u);
    } else if (CKIsChildClassOf(o, CKCID_CAMERA)) {
        auto *c = static_cast<RCKCamera *>(o);
        w.put(c->m_Fov), w.put(c->m_FrontPlane), w.put(c->m_BackPlane), w.put(c->m_ProjectionType);
        w.put(c->m_OrthographicZoom), w.put(c->m_Width), w.put(c->m_Height);
        w.put(o->GetClassID() == CKCID_TARGETCAMERA ? static_cast<uint32_t>(static_cast<RCKTargetCamera *>(o)->m_Target) : 0u);
    } else if (CKIsChildClassOf(o, CKCID_TEXTURE)) {
        auto *t = static_cast<CKTexture *>(o);
        w.put(t->m_CurrentSlot), w.put(t->m_TransColor), w.put(t->m_BitmapFlags);
    } else if (CKIsChildClassOf(o, CKCID_SCENE)) {
        auto *s = static_cast<CKScene *>(o);
        w.put(s->m_BackgroundColor), w.put(s->m_BackgroundTexture), w.put(s->m_AmbientLightColor), w.put(s->m_FogColor);
        w.put(s->m_FogMode), w.put(s->m_FogStart), w.put(s->m_FogEnd), w.put(s->m_FogDensity);
    } else {
        auto *m = static_cast<RCKMesh *>(o);
        const auto &channels = m->m_MaterialChannels;
        w.put(m->m_Vertices.Size()), w.put(m->m_VertexColors.Size()), w.put(m->m_Faces.Size()), w.put(m->m_FaceVertexIndices.Size());
        w.put(m->m_LineIndices.Size()), w.put(m->m_VertexWeights ? m->m_VertexWeights->Size() : -1), w.put(channels.Size());
        for (int c = 0; c < channels.Size(); ++c) w.put(id_of(channels[c].m_Material)), w.put(channels[c].m_UVs ? 1 : 0);
        w.put(m->m_Flags), w.put(m->m_BaryCenter), w.put(m->m_Radius), w.put(m->m_LocalBox), w.put(m->m_Valid);
        w.put(m->m_DrawFlags), w.put(m->m_FaceChannelMask);
        items(w, m->m_Vertices), items(w, m->m_VertexColors), items(w, m->m_Faces), items(w, m->m_FaceVertexIndices), items(w, m->m_LineIndices);
        if (m->m_VertexWeights) items(w, *m->m_VertexWeights);
        for (int c = 0; c < channels.Size(); ++c) {
            w.put(channels[c].m_Flags), w.put(channels[c].m_SourceBlend), w.put(channels[c].m_DestBlend);
            if (channels[c].m_UVs) w.raw(channels[c].m_UVs, m->m_Vertices.Size() * sizeof(Vx2DVector));
        }
        // What drawing keeps in the mesh.
        w.put(m->m_ActiveTextureChannels.Size()), items(w, m->m_ActiveTextureChannels);
        for (int c = 0; c < channels.Size(); ++c) {
            const XArray<CKWORD> *faces = channels[c].m_FaceIndices;
            w.put(faces ? faces->Size() : -1);
            if (faces) items(w, *faces);
        }
        w.put(m->m_MaterialGroups.Size());
        for (int g = 0; g < m->m_MaterialGroups.Size(); ++g) w.put(m->m_MaterialGroups[g] ? id_of(m->m_MaterialGroups[g]->m_Material) : 0u);
    }
}

bool CKStateExport::physics(Writer &w, std::string &error) {
    CKIpionManager *physics = engine_.physics();
    Bytes world;
    if (!physics->CaptureSnapshot(world, error, nullptr)) return false;
    physics_rt::ClearSnapshotIdentity(world);
    std::vector<bmmo_physics_callback> queue;
    bmmo_physics_globals globals{};
    if (!bmmo::physics::callbacks_get(physics, queue, error) || !bmmo::physics::get_physics_globals(physics, globals, error)) return false;
    w.part(world), w.part(queue);
    std::set<std::string> bodies;
    for (const auto &b : bmmo::physics::physics_direct(physics).list_bodies()) bodies.emplace(b.name);
    w.put(static_cast<uint64_t>(bodies.size()));
    for (const std::string &name : bodies) w.part(name);

    std::vector<std::pair<uint32_t, bmmo_physics_force_block>> forces;
    std::vector<std::pair<uint32_t, bmmo_physics_joint_image>> joints;
    std::vector<std::pair<uint32_t, PhysicsCollisionListenerState>> listeners;
    std::vector<std::pair<uint32_t, PhysicsContactState>> contacts;
    std::vector<std::pair<uint32_t, PhysicsSpringState>> springs;
    std::vector<uint32_t> handles;   // the blocks that hold one
    each<CKBehavior>(ctx_, CKCID_BEHAVIOR, [&](CKBehavior *b) {
        const uint32_t id = id_of(b);
        std::string why;
        if (is_block(b, "PhysicsCollDetection")) GetPhysicsCollisionListener(b, &listeners.emplace_back(id, PhysicsCollisionListenerState{}).second);
        if (is_block(b, "PhysicsContinuousContact")) GetPhysicsContact(b, &contacts.emplace_back(id, PhysicsContactState{}).second);
        if (is_block(b, kSpring)) GetPhysicsSpring(b, &springs.emplace_back(id, PhysicsSpringState{}).second);
        bmmo_physics_force_block force{};
        bmmo_physics_joint_image joint{};
        if (bmmo::game::script_replay::is_force_block(b) && bmmo::physics::force_block_get(physics, id, force, why)) forces.emplace_back(id, force);
        else if (bmmo::game::script_replay::is_joint_block(b) && bmmo::physics::joint_block_get(physics, id, joint, why)) joints.emplace_back(id, joint);
        for (int k = 0; b->IsUsingFunction() && k < b->GetLocalParameterCount(); ++k)
            if (CKParameter *p = b->GetLocalParameter(k); p && p->GetGUID() == CKPGUID_POINTER && pointer_in(p)) {
                handles.push_back(id);
                break;
            }
    });
    std::ranges::sort(handles);
    w.part(forces), w.part(joints), w.part(handles);
    w.put(static_cast<uint64_t>(lifetimes_.size()));
    for (const auto &[name, birth] : lifetimes_) w.part(name), w.put(birth);
    std::vector<PhysicsContactRecordState> records(static_cast<size_t>(std::max(GetPhysicsContactRecords(ctx_, nullptr, 0), 0)));
    if (!records.empty()) GetPhysicsContactRecords(ctx_, records.data(), static_cast<int>(records.size()));
    w.part(listeners), w.part(contacts), w.part(springs), w.part(records);

    // The named collision surfaces in the physics' cache: the hash of their bytes and how many.
    std::vector<std::pair<const std::string *, const IVP_Compact_Surface *>> surfaces;
    for (const std::string &name : surfaces_) {
        IVP_SurfaceManager *manager = physics->GetCollisionSurface(name.c_str());
        if (!manager) continue;
        surfaces.emplace_back(&name, nullptr);
        for (int i = 0; i < physics->m_CollisionSurfaceOwners.len() && !surfaces.back().second; ++i)
            if (const PhysicsCollisionSurface *o = physics->m_CollisionSurfaceOwners.element_at(i); o && o->m_SurfaceManager == manager)
                surfaces.back().second = o->m_CompactSurface;
    }
    w.put(static_cast<uint64_t>(surfaces.size()));
    for (auto [name, compact] : surfaces) {
        const uint64_t size = compact ? static_cast<uint64_t>(compact->get_size()) : 0;
        w.part(*name), w.put(fnv(compact, size)), w.put(size);
    }
    w.put(globals);
    return true;
}
