// A complete copy of the world, for tests: the service keeps one with each snapshot if its needs say `whole`, and a Load
// with CKSNAPSHOT_VERIFY compares the world with it. The records of image.cpp cannot tell of a member they do not name.
// Here it is the other way round: every byte of an object and of a manager counts, but for the members named below. Those
// are pointers, whose target is copied in their place, and what a restore may leave different, with the reason.
//
// Not in it: what supports keep (their sections are compared as ever), pixels, module globals, and of a render context and
// the render manager all but what is named, since most of them is the device's. What the needs leave out is left out here.
#include "world.hpp"
#include "../classes/access.hpp"

#include "CKRenderedScene.h"
#include "RCK2dEntity.h"
#include "RCK3dObject.h"
#include "RCKCurve.h"
#include "RCKCurvePoint.h"
#include "RCKKeyedAnimation.h"
#include "RCKMaterial.h"
#include "RCKMesh.h"
#include "RCKObjectAnimation.h"
#include "RCKRenderContext.h"
#include "RCKRenderManager.h"
#include "RCKSprite3D.h"
#include "RCKSpriteText.h"
#include "RCKTargetCamera.h"
#include "RCKTargetLight.h"
#include "RCKTexture.h"

namespace reck2::snapshot {

namespace {

// Takes one object: its own bytes, and behind them what its pointers lead to.
class Copier {
public:
    Copier(WholeObject& to, const void* object, size_t n)
        : to_(to), out_(to.bytes), object_(static_cast<const unsigned char*>(object)), at_(out_.size()), size_(n) {
        add(object, n);
    }

    void add(const void* data, size_t n) {
        auto* bytes = static_cast<const unsigned char*>(data);
        if (n) out_.insert(out_.end(), bytes, bytes + n);
    }
    template<class T> void value(const T& v) { add(&v, sizeof(v)); }

    // The member counts for nothing.
    template<class T> void skip(const char* name, const T& member) {
        const size_t at = reinterpret_cast<const unsigned char*>(&member) - object_;
        if (at + sizeof(T) > size_) throw std::logic_error(to_.name + ": " + name + " lies outside its object");
        std::fill_n(out_.begin() + at_ + at, sizeof(T), static_cast<unsigned char>(0));
    }
    // The padding between two members is whatever the allocation held.
    template<class A, class B> void gap(const A& first, const B& second) {
        auto* from = reinterpret_cast<const unsigned char*>(&first + 1);
        auto* to = reinterpret_cast<const unsigned char*>(&second);
        std::fill_n(out_.begin() + at_ + (from - object_), to - from, static_cast<unsigned char>(0));
    }
    // What follows stands for the member.
    template<class T> void instead(const char* name, const T& member) {
        skip(name, member);
        mark(name);
    }
    void mark(const char* name) { to_.members.push_back({out_.size(), name}); }

    template<class T> void object(const char* name, T* const& member) {
        instead(name, member);
        value(id(member));
    }
    template<class List> void objects(const char* name, const List& list) {
        instead(name, list);
        ids(list);
    }
    template<class List> void ids(const List& list) {
        value(list.Size());
        for (int i = 0; i < list.Size(); ++i) value(id(static_cast<CKObject*>(list[i])));
    }
    template<class List> void plain(const char* name, const List& list) {
        instead(name, list);
        elements(list);
    }
    template<class List> void elements(const List& list) {
        value(list.Size());
        add(list.Begin(), list.Size() * sizeof(*list.Begin()));
    }
    // The bits, however much room they have.
    void bits(const char* name, const XBitArray& bits) {
        instead(name, bits);
        for (int i = 0; i < bits.Size(); ++i)
            if (bits.IsSet(i)) value(i);
    }
    // Of a list whose order says nothing.
    template<class List, class Key> void sorted(const List& list, Key key) {
        std::vector<CK_ID> ids;
        for (const auto& element : list) ids.push_back(key(element));
        std::ranges::sort(ids);
        value(ids.size());
        add(ids.data(), ids.size() * sizeof(CK_ID));
    }
    void text(const char* name, char* const& member) {
        instead(name, member);
        value(member != nullptr);
        if (member) add(member, std::strlen(member) + 1);
    }
    // Any other pointer: whether there is one.
    template<class T> void present(const char* name, T* const& member) {
        instead(name, member);
        value(member != nullptr);
    }

    WholeObject& to() { return to_; }

private:
    WholeObject& to_;
    Bytes& out_;
    const unsigned char* object_;
    size_t at_, size_;
};

#define MEMBER(T, o, m) #m, (o).*&T::m

void chunk(Copier& io, CKStateChunk* c) {
    Bytes bytes(c ? c->ConvertToBuffer(nullptr) : 0);
    if (c) c->ConvertToBuffer(bytes.data());
    io.value(bytes.size());
    io.add(bytes.data(), bytes.size());
}

struct Object : CKObject {
    static void copy(CKObject& o, Copier& io) {
        io.gap(o.*&Object::m_ID, o.*&Object::m_Name);
        io.gap(o.*&Object::m_Name, o.*&Object::m_Context);   // the flag word and padding
        io.text(MEMBER(Object, o, m_Name));
        io.mark("m_ObjectFlags");
        io.value(o.GetObjectFlags() & ~CK_OBJECT_NAMESHARED);   // a name can be shared or copied
    }
};

struct SceneObject : CKSceneObject {
    static void copy(CKSceneObject& o, Copier& io) {
        Object::copy(o, io);
        io.bits(MEMBER(SceneObject, o, m_Scenes));
    }
};

struct Message : CKMessage {
    static void copy(CKMessage& m, Copier& io) {
        io.value(m.*&Message::m_RefCount);
        io.value(m.*&Message::m_MessageType);
        io.value(m.*&Message::m_SendingType);
        io.value(m.*&Message::m_Sender);
        io.value(m.*&Message::m_Recipient);
        auto* list = m.*&Message::m_Parameters;
        io.value(list ? list->Size() : 0);
        for (int i = 0; list && i < list->Size(); ++i) io.value((*list)[i]);
    }
};

struct BeObject : CKBeObject {
    static void copy(CKBeObject& o, Copier& io) {
        SceneObject::copy(o, io);
        io.value(*(o.*&BeObject::m_ObjectState));   // and its address is among the object's own bytes
        io.bits(MEMBER(BeObject, o, m_Groups));
        io.instead(MEMBER(BeObject, o, m_ScriptArray));
        io.value(o.GetScriptCount());
        for (int i = 0; i < o.GetScriptCount(); ++i) io.value(id(o.GetScript(i)));
        io.instead(MEMBER(BeObject, o, m_LastFrameMessages));
        io.value(o.GetLastFrameMessageCount());
        for (int i = 0; i < o.GetLastFrameMessageCount(); ++i) Message::copy(*o.GetLastFrameMessage(i), io);
        io.instead(MEMBER(BeObject, o, m_Attributes));
        for (int i = 0; i < o.GetAttributeCount(); ++i) {
            io.value(o.GetAttributeType(i));
            io.value(id(o.GetAttributeParameterByIndex(i)));
        }
    }
};

struct Group : CKGroup {
    static void copy(CKGroup& o, Copier& io) {
        BeObject::copy(o, io);
        io.objects(MEMBER(Group, o, m_ObjectArray));
        io.skip(MEMBER(Group, o, m_CommonClassId));      // worked out anew when asked for
        io.skip(MEMBER(Group, o, m_ClassIdUpdated));
        io.gap(o.*&Group::m_GroupIndex, *(&o + 1));
    }
};

struct Table : CKDataArray {
    static void copy(CKDataArray& o, Copier& io) {
        BeObject::copy(o, io);
        io.instead(MEMBER(Table, o, m_FormatArray));
        for (int c = 0; c < o.GetColumnCount(); ++c) {
            io.value(o.GetColumnType(c));
            io.value(o.GetColumnParameterGuid(c));
        }
        for (int value : {int(o.m_KeyColumn), int(o.m_Order), int(o.m_ColumnIndex)}) io.value(value);
        io.instead(MEMBER(Table, o, m_DataMatrix));
        io.value(o.GetRowCount());
        for (int r = 0; r < o.GetRowCount(); ++r)
            for (int c = 0; c < o.GetColumnCount(); ++c) {
                const CKUINTPTR cell = *std::as_const(o).GetElement(r, c);
                const auto type = o.GetColumnType(c);
                if (type == CKARRAYTYPE_PARAMETER) io.value(id(reinterpret_cast<CKParameter*>(cell)));
                else if (type != CKARRAYTYPE_STRING) io.value(static_cast<CKDWORD>(cell));   // 32 meaningful bits
                else if (auto* text = reinterpret_cast<const char*>(cell)) io.add(text, std::strlen(text) + 1);
                else io.value('\1');
            }
    }
};

struct Level : CKLevel {
    static void copy(CKLevel& o, Copier& io) {
        BeObject::copy(o, io);
        io.objects(MEMBER(Level, o, m_SceneList));
        io.objects(MEMBER(Level, o, m_RenderContextList));
    }
};

struct Scene : CKScene {
    static void copy(CKScene& o, Copier& io, const Needs& needs) {
        BeObject::copy(o, io);
        if (!needs.camera) io.skip(MEMBER(Scene, o, m_StartingCamera));
        if (!needs.picture) {
            io.skip(MEMBER(Scene, o, m_EnvironmentSettings));
            io.skip(MEMBER(Scene, o, m_BackgroundColor));
            io.skip(MEMBER(Scene, o, m_BackgroundTexture));
            io.skip(MEMBER(Scene, o, m_AmbientLightColor));
            io.skip(MEMBER(Scene, o, m_FogColor));
            io.skip(MEMBER(Scene, o, m_FogMode));
            io.skip(MEMBER(Scene, o, m_FogStart));
            io.skip(MEMBER(Scene, o, m_FogEnd));
            io.skip(MEMBER(Scene, o, m_FogDensity));
        }
        io.instead(MEMBER(Scene, o, m_SceneObjects));
        for (auto it = o.GetObjectIterator(); !it.End(); it++) {   // a scene that starts goes by this order
            auto* d = it.GetObjectDesc();
            io.value(d->m_Object);
            io.value(d->m_Flags.Get());
            io.value(d->m_Flags.Place());
            chunk(io, d->m_InitialValue);
        }
        io.plain(MEMBER(Scene, o, m_AddObjectList));
        io.plain(MEMBER(Scene, o, m_RemoveObjectList));
        io.skip(MEMBER(Scene, o, m_ObjectList));   // room for an answer
    }
};

struct Sound : CKWaveSound {
    static void copy(CKWaveSound& o, Copier& io) {
        BeObject::copy(o, io);
        io.text(MEMBER(Sound, o, m_FileName));
        io.present(MEMBER(Sound, o, m_Source));
        io.present(MEMBER(Sound, o, m_SoundReader));
    }
};

struct RenderObject : RCKRenderObject {
    static void copy(RCKRenderObject& o, Copier& io) {
        BeObject::copy(o, io);
        io.gap(o.*&RenderObject::m_InRenderContext, o.*&RenderObject::m_Callbacks);
        io.skip(MEMBER(RenderObject, o, m_Callbacks));   // part "render callbacks"
    }
};

struct Node : CKSceneGraphNode {
    static void copy(CKSceneGraphNode& n, Copier& outer, size_t size = sizeof(CKSceneGraphNode)) {
        Copier io(outer.to(), &n, size);
        io.skip(MEMBER(Node, n, m_Entity));
        auto owner = [](CKSceneGraphNode* node) { return node ? id(node->m_Entity) : 0; };
        io.instead(MEMBER(Node, n, m_Parent));
        io.value(owner(n.m_Parent));
        io.instead(MEMBER(Node, n, m_Children));
        for (int i = 0; i < n.m_Children.Size(); ++i) io.value(owner(n.m_Children[i]));
    }
};

struct Entity : RCK3dEntity {
    static void copy(RCK3dEntity& o, Copier& io) {
        RenderObject::copy(o, io);
        io.object(MEMBER(Entity, o, m_Parent));
        io.objects(MEMBER(Entity, o, m_Meshes));
        io.object(MEMBER(Entity, o, m_CurrentMesh));
        io.objects(MEMBER(Entity, o, m_Children));
        io.instead(MEMBER(Entity, o, m_ObjectAnimations));
        if (auto* list = o.*&Entity::m_ObjectAnimations)
            for (int i = 0; i < list->Size(); ++i) io.value(id((*list)[i]));
        io.instead(MEMBER(Entity, o, m_LastFrameMatrix));
        if (o.*&Entity::m_LastFrameMatrix) io.value(*(o.*&Entity::m_LastFrameMatrix));
        io.skip(MEMBER(Entity, o, m_Written));   // for snapshots
        io.instead(MEMBER(Entity, o, m_SceneGraphNode));
        if (o.*&Entity::m_SceneGraphNode) Node::copy(*(o.*&Entity::m_SceneGraphNode), io);
    }
};

struct Screen : RCK2dEntity {
    static void copy(RCK2dEntity& o, Copier& io) {
        RenderObject::copy(o, io);
        io.gap(o.*&Screen::m_Flags, o.*&Screen::m_Parent);
        io.gap(o.*&Screen::m_ZOrder, *(&o + 1));
        io.instead(MEMBER(Screen, o, m_HomogeneousRect));
        if (auto* rect = o.*&Screen::m_HomogeneousRect) io.value(*rect);
        io.object(MEMBER(Screen, o, m_Parent));
        io.object(MEMBER(Screen, o, m_Material));
        io.objects(MEMBER(Screen, o, m_Children));
    }
};

struct Bitmap : RCKSprite {
    static void copy(RCKSprite& o, Copier& io) {
        Screen::copy(o, io);
        io.skip(MEMBER(Bitmap, o, m_VideoFormatDesc));   // the format of its copy on the device: one made again has none yet
    }
};

struct Text : RCKSpriteText {
    static void copy(RCKSpriteText& o, Copier& io) {
        Bitmap::copy(o, io);
        io.text(MEMBER(Text, o, m_Text));
        io.text(MEMBER(Text, o, m_FontName));
    }
};

struct Sprite : RCKSprite3D {
    static void copy(RCKSprite3D& o, Copier& io, bool picture) {
        Entity::copy(o, io);
        if (picture) io.object(MEMBER(Sprite, o, m_Material));
        else io.skip(MEMBER(Sprite, o, m_Material));
    }
};

struct Curve : RCKCurve {
    static void copy(RCKCurve& o, Copier& io) {
        Entity::copy(o, io);
        io.objects(MEMBER(Curve, o, m_ControlPoints));
    }
};

struct Animation : RCKKeyedAnimation {
    static void copy(RCKKeyedAnimation& o, Copier& io) {
        SceneObject::copy(o, io);   // the animations are authored: a list that is made again would show here
    }
};

struct Material : RCKMaterial {
    static void copy(RCKMaterial& o, Copier& io) {
        BeObject::copy(o, io);
        io.instead(MEMBER(Material, o, m_Textures));
        for (auto* texture : o.*&Material::m_Textures) io.value(id(texture));
        io.object(MEMBER(Material, o, m_EffectParameter));
        io.skip(MEMBER(Material, o, m_Sprite3DBatch));   // drawing
    }
};

struct Mesh : RCKMesh {
    // Without a picture nobody puts a mesh back. Its shape must not change then, since boxes and collisions go by it.
    static void shape(RCKMesh& o, Copier& io) {
        BeObject::copy(o, io);
        io.mark("m_Vertices"), io.elements(o.*&Mesh::m_Vertices);
        io.mark("m_FaceVertexIndices"), io.elements(o.*&Mesh::m_FaceVertexIndices);
    }

    static void copy(RCKMesh& o, Copier& io) {
        BeObject::copy(o, io);
        io.plain(MEMBER(Mesh, o, m_Faces));
        io.plain(MEMBER(Mesh, o, m_FaceVertexIndices));
        io.plain(MEMBER(Mesh, o, m_LineIndices));
        io.plain(MEMBER(Mesh, o, m_Vertices));
        io.plain(MEMBER(Mesh, o, m_VertexColors));
        io.plain(MEMBER(Mesh, o, m_ActiveTextureChannels));
        io.instead(MEMBER(Mesh, o, m_VertexWeights));
        if (auto* w = o.*&Mesh::m_VertexWeights) io.add(w->Begin(), w->Size() * sizeof(float));
        io.instead(MEMBER(Mesh, o, m_MaterialChannels));
        for (auto& ch : o.*&Mesh::m_MaterialChannels) {
            io.value(id(ch.m_Material));
            io.value(ch.m_Flags);
            io.value(ch.m_SourceBlend);
            io.value(ch.m_DestBlend);
            if (ch.m_UVs) io.add(ch.m_UVs, (o.*&Mesh::m_Vertices).Size() * sizeof(*ch.m_UVs));
            if (ch.m_FaceIndices) io.add(ch.m_FaceIndices->Begin(), ch.m_FaceIndices->Size() * sizeof(CKWORD));
        }
        io.instead(MEMBER(Mesh, o, m_MaterialGroups));
        for (auto* group : o.*&Mesh::m_MaterialGroups) io.value(group ? id(group->m_Material) : 0);
        io.skip(MEMBER(Mesh, o, m_Written));   // for snapshots
        io.gap(o.*&Mesh::m_Written, *(&o + 1));
        io.skip(MEMBER(Mesh, o, m_VertexBufferReady));   // the next draw fills its buffers again
        io.skip(MEMBER(Mesh, o, m_IndexBufferReady));
        io.skip(MEMBER(Mesh, o, m_RenderCallbacks));     // part "render callbacks"
        io.skip(MEMBER(Mesh, o, m_SubMeshCallbacks));
    }
};

struct View : CKRenderedScene {
    static void copy(CKRenderedScene& s, Copier& outer, const Needs& needs) {
        Copier io(outer.to(), &s, sizeof(s));
        if (needs.camera) io.object(MEMBER(View, s, m_AttachedCamera));
        else io.skip(MEMBER(View, s, m_AttachedCamera));
        if (!needs.picture) {
            io.skip(MEMBER(View, s, m_FogMode));
            io.skip(MEMBER(View, s, m_FogStart));
            io.skip(MEMBER(View, s, m_FogEnd));
            io.skip(MEMBER(View, s, m_FogDensity));
            io.skip(MEMBER(View, s, m_FogColor));
            io.skip(MEMBER(View, s, m_AmbientLight));
        }
        io.objects(MEMBER(View, s, m_3DEntities));
        io.objects(MEMBER(View, s, m_Cameras));
        io.objects(MEMBER(View, s, m_Lights));
        // Nothing goes by their order, and one that is made again comes last. Drawing goes by the children of the roots.
        io.instead(MEMBER(View, s, m_2DEntities));
        io.sorted(s.*&View::m_2DEntities, [](CKObject* entity) { return id(entity); });
    }
};

// Most of a render context is the device's and the last drawing's: the base, its scene and the view.
void context(RCKRenderContext& o, Copier& io, const Needs& needs) {
    Object::copy(o, io);
    if (o.m_RenderedScene) View::copy(*o.m_RenderedScene, io, needs);
    if (!needs.camera) return;
    io.mark("the view");
    io.value(o.m_Perspective), io.value(o.m_Zoom), io.value(o.m_Fov), io.value(o.m_NearPlane), io.value(o.m_FarPlane);
    io.value(o.m_ProjectionUpdated), io.value(o.m_ProjectionMatrix), io.value(o.m_ViewMatrix), io.value(o.m_WorldMatrix);
}

// The records lie in blocks and the values in arenas. An object of the scripts has its state behind its own bytes.
void parameter(own::Nodes& nodes, CKParameter& p, Copier& io) {
    Object::copy(p, io);
    io.mark("type and owner"), io.value(p.GetGUID()), io.value(id(p.GetOwner()));
    const auto* v = nodes.value(own::Access::id(&p));
    if (!v) return;
    io.mark("value");
    io.value(v->kind()), io.value(v->size), io.value(v->bits());
    const auto bytes = v->bytes();
    if (v->kind() != own::ValueKind::Address) return io.add(bytes.data(), bytes.size());
    io.value(std::ranges::any_of(bytes, [](auto b) { return b != 0; }));   // what it leads to can be made again
}

template<class T, void (*Copy)(T&, Copier&)>
void one(CKObject& o, WholeObject& to) {
    auto& object = static_cast<T&>(o);
    Copier io(to, &object, sizeof(T));
    Copy(object, io);
}

void copy(World& world, CKObject& o, WholeObject& to) {
    auto& nodes = own::Access::engine(&world.ck).scripts.nodes;
    const auto script = [&](size_t n, auto state) {
        Copier io(to, &o, n);
        Object::copy(o, io);
        io.mark("state");
        state(io);
    };
    const auto& needs = world.needs;   // what they leave out nobody puts back
    const auto entity = [&](auto& object) {
        Copier io(to, &object, sizeof(object));
        Entity::copy(object, io);
    };
    switch (o.GetClassID()) {
    case CKCID_BEHAVIOR:
        return script(sizeof(CKBehavior), [&](Copier& io) {
            io.skip("link_", own::Access::link(static_cast<CKBehavior&>(o)));   // a table of addresses, made when first asked for
            if (auto* r = nodes.node(own::Access::id(static_cast<CKBehavior*>(&o)))) io.add(r, own::NodeRecord::bytes(r->shape));
        });
    case CKCID_BEHAVIORIO:
        return script(sizeof(CKBehaviorIO), [&](Copier& io) { io.value(*nodes.port(own::Access::id(static_cast<CKBehaviorIO*>(&o)))); });
    case CKCID_BEHAVIORLINK:
        return script(sizeof(CKBehaviorLink), [&](Copier& io) { io.value(*nodes.countdown(own::Access::id(static_cast<CKBehaviorLink*>(&o)))); });
    case CKCID_PARAMETERIN:
        return script(sizeof(CKParameterIn), [&](Copier& io) { io.value(*nodes.bits(own::Access::id(static_cast<CKParameterIn*>(&o)))); });
    case CKCID_PARAMETEROPERATION: return script(sizeof(CKParameterOperation), [](Copier&) {});
    case CKCID_PARAMETER: case CKCID_PARAMETEROUT: case CKCID_PARAMETERLOCAL: {
        Copier io(to, &o, sizeof(CKObject));   // a cell made again has another entry
        return parameter(nodes, static_cast<CKParameter&>(o), io);
    }
    case CKCID_OBJECT: return one<CKObject, Object::copy>(o, to);
    case CKCID_SCENEOBJECT: return one<CKSceneObject, SceneObject::copy>(o, to);
    case CKCID_BEOBJECT: return one<CKBeObject, BeObject::copy>(o, to);
    case CKCID_GROUP: return one<CKGroup, Group::copy>(o, to);
    case CKCID_DATAARRAY: return one<CKDataArray, Table::copy>(o, to);
    case CKCID_LEVEL: return one<CKLevel, Level::copy>(o, to);
    case CKCID_SCENE: {
        Copier io(to, static_cast<CKScene*>(&o), sizeof(CKScene));
        return Scene::copy(static_cast<CKScene&>(o), io, needs);
    }
    case CKCID_WAVESOUND: return needs.sound ? one<CKWaveSound, Sound::copy>(o, to) : one<CKBeObject, BeObject::copy>(o, to);
    case CKCID_RENDERCONTEXT: {
        Copier io(to, &o, sizeof(CKObject));
        return context(static_cast<RCKRenderContext&>(o), io, needs);
    }
    case CKCID_MATERIAL: return needs.picture ? one<RCKMaterial, Material::copy>(o, to) : one<CKBeObject, BeObject::copy>(o, to);
    case CKCID_MESH: {
        if (needs.picture) return one<RCKMesh, Mesh::copy>(o, to);
        Copier io(to, static_cast<CKBeObject*>(&o), sizeof(CKBeObject));
        return Mesh::shape(static_cast<RCKMesh&>(o), io);
    }
    case CKCID_TEXTURE: {
        if (!needs.picture) return one<CKBeObject, BeObject::copy>(o, to);
        Copier io(to, static_cast<RCKTexture*>(&o), sizeof(RCKTexture));
        return BeObject::copy(static_cast<CKBeObject&>(o), io);
    }
    case CKCID_2DENTITY: return one<RCK2dEntity, Screen::copy>(o, to);
    case CKCID_SPRITE: {
        Copier io(to, static_cast<RCKSprite*>(&o), sizeof(RCKSprite));
        return Bitmap::copy(static_cast<RCKSprite&>(o), io);
    }
    case CKCID_SPRITETEXT: return one<RCKSpriteText, Text::copy>(o, to);
    case CKCID_3DENTITY: return entity(static_cast<RCK3dEntity&>(o));
    case CKCID_3DOBJECT: return entity(static_cast<RCK3dObject&>(o));
    case CKCID_LIGHT: return needs.picture ? entity(static_cast<RCKLight&>(o)) : entity(static_cast<RCK3dEntity&>(o));
    case CKCID_TARGETLIGHT: return needs.picture ? entity(static_cast<RCKTargetLight&>(o)) : entity(static_cast<RCK3dEntity&>(o));
    case CKCID_CAMERA: return needs.camera ? entity(static_cast<RCKCamera&>(o)) : entity(static_cast<RCK3dEntity&>(o));
    case CKCID_TARGETCAMERA: return needs.camera ? entity(static_cast<RCKTargetCamera&>(o)) : entity(static_cast<RCK3dEntity&>(o));
    case CKCID_CURVEPOINT: return entity(static_cast<RCKCurvePoint&>(o));
    case CKCID_CURVE: return one<RCKCurve, Curve::copy>(o, to);
    case CKCID_SPRITE3D: {
        if (!needs.camera) return entity(static_cast<RCK3dEntity&>(o));
        Copier io(to, static_cast<RCKSprite3D*>(&o), sizeof(RCKSprite3D));
        return Sprite::copy(static_cast<RCKSprite3D&>(o), io, needs.picture);
    }
    case CKCID_OBJECTANIMATION: {
        Copier io(to, static_cast<RCKObjectAnimation*>(&o), sizeof(RCKObjectAnimation));
        return SceneObject::copy(static_cast<CKSceneObject&>(o), io);
    }
    case CKCID_KEYEDANIMATION: return one<RCKKeyedAnimation, Animation::copy>(o, to);
    default: throw std::runtime_error("no complete copy of class " + std::to_string(o.GetClassID()));
    }
}

// ---- the managers

struct Base : CKBaseManager {
    static void copy(CKBaseManager& m, Copier& io) {
        io.skip(MEMBER(Base, m, m_ProcessingTime));   // the wall clock
        io.skip(MEMBER(Base, m, m_Timer));
    }
};

// An entry that says nothing is as good as none.
template<class Table>
std::vector<CK_ID> keys(Table& table) {
    std::vector<CK_ID> list;
    for (auto it = table.Begin(); it != table.End(); ++it)
        if (*it) list.push_back(it.GetKey());
    return list;
}

struct Allocator : CKObjectManager {
    static void copy(CKObjectManager& m, Copier& io) {
        Base::copy(m, io);
        io.instead(MEMBER(Allocator, m, m_ClassLists));
        for (auto& list : m.*&Allocator::m_ClassLists) {
            io.value(list.Size());
            for (CK_ID key : list) io.value(key);
        }
        io.plain(MEMBER(Allocator, m, m_FreeObjectIDs));
        io.plain(MEMBER(Allocator, m, m_DynamicObjects));
        io.instead(MEMBER(Allocator, m, m_ObjectAppData));
        io.sorted(keys(m.*&Allocator::m_ObjectAppData), [](CK_ID key) { return key; });
        io.bits(MEMBER(Allocator, m, m_SceneGlobalIndex));
        io.bits(MEMBER(Allocator, m, m_GroupGlobalIndex));
        io.instead(MEMBER(Allocator, m, m_SingleObjectActivities));
        std::map<CK_ID, CKDWORD> activities;
        auto& table = m.*&Allocator::m_SingleObjectActivities;
        for (auto it = table.Begin(); it != table.End(); ++it) activities[it.GetKey()] = *it;
        for (auto [key, flags] : activities) io.value(key), io.value(flags);
    }
};

struct Clock : CKTimeManager {
    static void copy(CKTimeManager& m, Copier& io) {
        Base::copy(m, io);
        io.skip(MEMBER(Clock, m, m_BehChrono));     // the wall clock, and what is read from it in every frame
        io.skip(MEMBER(Clock, m, m_FpsChrono));
        io.skip(MEMBER(Clock, m, m_CurrentChrono));
        io.skip(MEMBER(Clock, m, m_StartupChrono));
        io.skip(MEMBER(Clock, m, m_LastTime));
        io.skip(MEMBER(Clock, m, m_CurrentTime));
        io.skip(MEMBER(Clock, m, m_DeltaTimeFree));
    }
};

struct Messages : CKMessageManager {
    static void copy(CKMessageManager& m, Copier& io) {
        Base::copy(m, io);
        io.instead(MEMBER(Messages, m, m_MsgWaitingList));
        for (int i = 0; i < m.GetMessageTypeCount(); ++i) {
            auto* list = (m.*&Messages::m_MsgWaitingList)[i];
            io.value(list ? list->Size() : 0);
            for (int k = 0; list && k < list->Size(); ++k) {
                auto& w = (*list)[k];
                io.value(id(w.m_BeObject)), io.value(id(w.m_Behavior)), io.value(id(w.m_Output));
            }
        }
        io.instead(MEMBER(Messages, m, m_ReceivedMsgThisFrame));
        for (auto* msg : m.*&Messages::m_ReceivedMsgThisFrame) Message::copy(*msg, io);
        io.objects(MEMBER(Messages, m, m_LastFrameObjects));
    }
};

struct Attributes : CKAttributeManager {
    static void copy(CKAttributeManager& m, Copier& io) {
        Base::copy(m, io);
        io.skip(MEMBER(Attributes, m, m_AttributeList));   // room for an answer
    }
};

struct Behaviors : CKBehaviorManager {
    static void copy(CKBehaviorManager& m, Copier& io) {
        Base::copy(m, io);
        io.objects(MEMBER(Behaviors, m, m_Behaviors));
        io.objects(MEMBER(Behaviors, m, m_BeObjects));
        io.instead(MEMBER(Behaviors, m, m_BeObjectNextFrame));
        auto& next = m.*&Behaviors::m_BeObjectNextFrame;
        for (auto it = next.Begin(); it != next.End(); ++it) io.value(it.GetKey()), io.value(*it);
    }
};

// Most of it is the devices'.
void renderer(RCKRenderManager& m, Copier& io) {
    io.mark("m_MovedEntities"), io.ids(m.m_MovedEntities);
    io.mark("m_Entities"), io.ids(m.m_Entities);
    io.mark("m_SceneGraphRootNode"), Node::copy(m.m_SceneGraphRootNode, io);
    io.mark("m_2DRootBackId and m_2DRootForeId");
    io.value(m.m_2DRootBackId), io.value(m.m_2DRootForeId), io.value(m.m_RenderContextMaskFree);
}

// Of the context what a frame can change. m_DestroyObjectFlag is not in it: every deletion sets it before reading it.
void managers(World& world, Whole& all) {
    auto& ck = world.ck;
    const auto add = [&](const char* name) -> WholeObject& { return all.emplace_back(WholeObject{0, 0, name}); };
    const auto manager = [&]<class T>(T* m, void (*copy)(T&, Copier&)) {
        Copier io(add(m->GetName()), m, sizeof(T));
        copy(*m, io);
    };
    manager(ck.m_ObjectManager, Allocator::copy);
    manager(ck.m_TimeManager, Clock::copy);
    manager(ck.m_MessageManager, Messages::copy);
    manager(ck.m_AttributeManager, Attributes::copy);
    manager(ck.m_BehaviorManager, Behaviors::copy);
    if (auto* m = static_cast<RCKRenderManager*>(ck.GetManagerByGuid(RENDER_MANAGER_GUID))) {
        Copier io(add(m->GetName()), static_cast<CKBaseManager*>(m), sizeof(CKBaseManager));
        Base::copy(*m, io);
        renderer(*m, io);
    }
    Copier io(add("CKContext"), &ck.m_RandomState, world.needs.random ? sizeof(ck.m_RandomState) : 0);
    io.mark("the clock and the level");
    io.value(ck.m_Playing), io.value(ck.m_Reseted), io.value(ck.m_CurrentLevel), io.value(ck.m_BehaviorContext.DeltaTime);
    io.value(ck.m_InDynamicCreationMode);
}

#undef MEMBER

}  // namespace

std::shared_ptr<const Whole> take_whole(World& world) {
    auto all = std::make_shared<Whole>();
    for (auto& list : world.ck.m_ObjectManager->m_ClassLists)
        for (CK_ID key : list) {
            auto& o = *world.ck.GetObject(key);
            copy(world, o, all->emplace_back(WholeObject{key, o.GetClassID(), label(key, o.GetName())}));
        }
    managers(world, *all);
    return all;
}

std::string compare_whole(const Whole& a, const Whole& b) {
    std::string why;
    int found = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        auto &x = a[i], &y = b[i];
        if (x.id != y.id || x.cid != y.cid) return "there are other objects, from " + x.name + " on";
        if (x.bytes == y.bytes) continue;
        if (++found > 1) continue;
        const size_t at = std::ranges::mismatch(x.bytes, y.bytes).in1 - x.bytes.begin();
        why = (x.cid ? std::string(CKClassIDToString(x.cid)) + " " : "") + x.name + " at byte " + std::to_string(at);
        auto member = std::ranges::upper_bound(x.members, at, {}, &WholeObject::Member::first);
        if (member != x.members.begin()) why += std::string(", ") + (--member)->second;
    }
    if (found > 1) why += " (and " + std::to_string(found - 1) + " more)";
    return why.empty() && a.size() != b.size() ? "there are more objects or fewer" : why;
}

}  // namespace reck2::snapshot
