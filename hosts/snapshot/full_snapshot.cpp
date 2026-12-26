#include "full_snapshot.hpp"

#include <algorithm>
#include <cstring>
#include <map>

#include "CKAll.h"
#include "CKIpionManager.h"
#include "CKObjectManager.h"
#include "DatabaseManager.h"
#include "Interface/CKFontManager.h"   // TT_Toolbox_RT has another one
#include "Interface/CKTextureFont.h"
#include "InterfaceManager.h"
#include "ParticleManager.h"
#include "RCK3dEntity.h"
#include "RCKRenderManager.h"
#include "common/xxhash.h"   // of zstd, which the engine is built with
#include "particle_systems.hpp"
#include "physics_section.hpp"
#include "reck2/own/address_values.hpp"
#include "reck2/own/byte_stream.hpp"
#include "reck2/own/script_section.hpp"

namespace snapshot {

using reck2::own::ByteReader;
using reck2::own::ByteWriter;

std::uint64_t checksum(std::span<const std::uint8_t> bytes) { return XXH64(bytes.data(), bytes.size(), 0); }

namespace {

constexpr std::uint32_t Magic = 0x46324B52;   // "RK2F"
constexpr std::uint32_t Format = 2;
constexpr CKDWORD Revision = 1;   // of the bytes inside; who they are for is in the key

CK_ID id(CKObject *o) { return o ? o->GetID() : 0; }
CKSTRING chars(const std::optional<std::string> &text) { return text ? const_cast<CKSTRING>(text->c_str()) : nullptr; }
Bytes copied(std::span<const std::uint8_t> bytes) { return Bytes(bytes.begin(), bytes.end()); }
int size(std::span<const std::uint8_t> bytes) { return static_cast<int>(bytes.size()); }

Bytes bytes_of(const XArray<CKBYTE> &from) { return Bytes(from.Begin(), from.End()); }

std::string said(const char *what, CKSnapshotResult result) { return std::string(what) + " says " + std::to_string(result); }

void write_chunk(ByteWriter &out, CKStateChunk *chunk) {
    Bytes bytes(chunk ? static_cast<std::size_t>(std::max(chunk->ConvertToBuffer(nullptr), 0)) : 0);
    if (chunk) chunk->ConvertToBuffer(bytes.data());
    out.word(chunk ? 1 : 0);
    if (chunk) out.bytes(bytes);
}
// nullptr: none was written.
CKStateChunk *read_chunk(ByteReader &in) {
    if (in.word() == 0) return nullptr;
    Bytes bytes = copied(in.bytes());   // it takes a buffer it could write to
    CKStateChunk *chunk = CreateCKStateChunk(static_cast<CK_CLASSID>(0), nullptr);
    chunk->ConvertFromBuffer(bytes.data());
    chunk->StartRead();
    return chunk;
}

// Objects whose contents are elsewhere: the scripts' in the structure and the state, the level's and its scene's below.
bool has_chunk(CKObject *o) {
    switch (o->GetClassID()) {
    case CKCID_BEHAVIOR:
    case CKCID_BEHAVIORIO:
    case CKCID_BEHAVIORLINK:
    case CKCID_PARAMETER:
    case CKCID_PARAMETERIN:
    case CKCID_PARAMETEROUT:
    case CKCID_PARAMETERLOCAL:
    case CKCID_PARAMETEROPERATION:
    case CKCID_LEVEL:
    case CKCID_SCENE:
    case CKCID_RENDERCONTEXT: return false;
    default: return true;
    }
}

template <typename Visit>
void each_object(CKContext &ck, Visit visit) {
    for (int i = 1; i <= ck.m_ObjectManager->m_ObjectCount; ++i)
        if (CKObject *const o = ck.GetObject(i)) visit(o);
}

template <typename Visit>
void each_parameter_cell(CKDataArray &array, Visit visit) {
    for (int column = 0; column < array.GetColumnCount(); ++column)
        if (array.GetColumnType(column) == CKARRAYTYPE_PARAMETER)
            for (int row = 0; row < array.GetRowCount(); ++row) visit(*array.GetElement(row, column));
}

template <typename Manager>
Manager &manager(CKContext &ck, CKGUID guid) { return *static_cast<Manager *>(ck.GetManagerByGuid(guid)); }

// ---- registries

void write_registries(CKContext &ck, ByteWriter &out) {
    CKMessageManager &messages = *ck.GetMessageManager();
    out.number(messages.GetMessageTypeCount());
    for (int i = 0; i < messages.GetMessageTypeCount(); ++i) out.text(messages.GetMessageTypeName(i));
    CKAttributeManager &attributes = *ck.GetAttributeManager();
    out.number(attributes.GetCategoriesCount());
    for (int i = 0; i < attributes.GetCategoriesCount(); ++i) {
        out.text(attributes.GetCategoryName(i));
        out.word(attributes.GetCategoryFlags(i));
    }
    out.number(attributes.GetAttributeCount());
    for (int i = 0; i < attributes.GetAttributeCount(); ++i) {
        const bool valid = attributes.IsAttributeIndexValid(i);
        out.word(valid);
        if (!valid) continue;
        const CKGUID type = attributes.GetAttributeParameterGUID(i);
        out.text(attributes.GetAttributeNameByType(i));
        out.word(type.d1), out.word(type.d2);
        out.number(attributes.GetAttributeCompatibleClassId(i));
        out.word(attributes.GetAttributeFlags(i));
        out.text(attributes.GetAttributeCategory(i));
        out.text(attributes.GetAttributeDefaultValue(i));
    }
}

// What the managers registered themselves is there already, and has to have the same numbers.
std::string read_registries(CKContext &ck, ByteReader in) {
    CKMessageManager &messages = *ck.GetMessageManager();
    for (int i = 0, n = in.number(); i < n && in.good(); ++i) {
        const auto name = in.text();
        if (messages.AddMessageType(chars(name)) != i) return "the message '" + name.value_or("") + "' has another number";
    }
    CKAttributeManager &attributes = *ck.GetAttributeManager();
    for (int i = 0, n = in.number(); i < n && in.good(); ++i) {
        const auto name = in.text();
        if (attributes.AddCategory(chars(name), in.word()) != i)
            return "the attribute category '" + name.value_or("") + "' has another number";
    }
    for (int i = 0, n = in.number(); i < n && in.good(); ++i) {
        if (in.word() == 0) return "an attribute type that is gone";
        const auto name = in.text();
        const CKDWORD d1 = in.word(), d2 = in.word();
        const int compatible = in.number();
        const auto flags = static_cast<CK_ATTRIBUT_FLAGS>(in.word());
        const auto category = in.text(), start = in.text();
        const char *const here = i < attributes.GetAttributeCount() ? attributes.GetAttributeNameByType(i) : nullptr;
        if (here && name == here) continue;
        if (attributes.RegisterNewAttributeType(chars(name), CKGUID(d1, d2), compatible, flags) != i)
            return "the attribute '" + name.value_or("") + "' has another number";
        if (category) attributes.SetAttributeCategory(i, chars(category));
        if (start) attributes.SetAttributeDefaultValue(i, chars(start));
    }
    return in.at_end() ? "" : "the registries end elsewhere";
}

// ---- contents

// Calls `visit` with every text in the cells of an array.
template <typename Visit>
void each_text_cell(CKDataArray &array, Visit visit) {
    for (int column = 0; column < array.GetColumnCount(); ++column)
        if (array.GetColumnType(column) == CKARRAYTYPE_STRING)
            for (int row = 0; row < array.GetRowCount(); ++row)
                if (const char *const text = reinterpret_cast<const char *>(*array.GetElement(row, column))) visit(row, column, std::string(text));
}

// The game keeps the folder it is in in cells; the bytes have a word for it (reck2::own::GameFolder).
void name_folder(CKDataArray &array, const reck2::own::GameFolder &folder, bool here) {
    each_text_cell(array, [&](int row, int column, const std::string &text) {
        if (const std::string other = here ? folder.here(text) : folder.written(text); other != text)
            array.SetElementStringValue(row, column, const_cast<CKSTRING>(other.c_str()));
    });
}

// What the chunk of an object leaves out or brings back in another way.
void write_beside_chunk(ByteWriter &out, CKObject *o) {
    if (o->GetClassID() == CKCID_DATAARRAY)   // a cell that is a parameter keeps it; Load would make another one
        each_parameter_cell(*static_cast<CKDataArray *>(o), [&](CKUINTPTR &cell) { out.word(id(reinterpret_cast<CKObject *>(cell))); });
    if (CKIsChildClassOf(o, CKCID_BEOBJECT)) out.number(static_cast<CKBeObject *>(o)->GetPriority());   // only files have it
    if (o->GetClassID() == CKCID_WAVESOUND) {
        CKWaveSound &sound = *static_cast<CKWaveSound *>(o);
        out.real(sound.GetPriority());
        VxVector place, way;   // its Load takes the length of each for its first number
        sound.GetPosition(place), sound.GetDirection(way);
        for (const VxVector &v : {place, way}) out.real(v.x), out.real(v.y), out.real(v.z);
    }
}

void read_beside_chunk(ByteReader &in, CKObject *o, std::vector<CK_ID> &spare) {
    if (o->GetClassID() == CKCID_DATAARRAY)
        each_parameter_cell(*static_cast<CKDataArray *>(o), [&](CKUINTPTR &cell) {
            if (cell) spare.push_back(id(reinterpret_cast<CKObject *>(cell)));
            cell = reinterpret_cast<CKUINTPTR>(o->GetCKContext()->GetObject(in.word()));
        });
    if (CKIsChildClassOf(o, CKCID_BEOBJECT)) {
        CKBeObject &object = *static_cast<CKBeObject *>(o);
        if (const int priority = in.number(); object.GetPriority() != priority) object.SetPriority(priority);
    }
    if (o->GetClassID() == CKCID_WAVESOUND) {
        CKWaveSound &sound = *static_cast<CKWaveSound *>(o);
        if (const float priority = in.real(); sound.GetPriority() != priority) sound.SetPriority(priority);
        VxVector place, way;
        for (VxVector *const v : {&place, &way}) v->x = in.real(), v->y = in.real(), v->z = in.real();
        sound.PositionSound(sound.GetAttachedEntity(), &place, &way);
    }
}

// The roots of the 2D entities belong to the render context. Their Load would make one the other's child, so only their
// rectangle is put back.
template <typename Visit>
void each_root(CKRenderContext *render, Visit visit) {
    if (render)
        for (const CKBOOL background : {TRUE, FALSE}) visit(*render->Get2dRoot(background));
}

void write_contents(CKContext &ck, CKRenderContext *render, ByteWriter &out, const reck2::own::GameFolder &folder) {
    each_root(render, [&](CK2dEntity &root) {
        VxRect rect;
        root.GetRect(rect);
        out.real(rect.left), out.real(rect.top), out.real(rect.right), out.real(rect.bottom);
    });
    each_object(ck, [&](CKObject *o) {
        if (!has_chunk(o)) return;
        CKDataArray *const array = o->GetClassID() == CKCID_DATAARRAY ? static_cast<CKDataArray *>(o) : nullptr;
        if (array) name_folder(*array, folder, false);
        CKStateChunk *const chunk = CKSaveObjectState(o);
        if (array) name_folder(*array, folder, true);
        out.word(o->GetID());
        write_chunk(out, chunk);
        if (chunk) DeleteCKStateChunk(chunk);
        write_beside_chunk(out, o);
    });
    out.word(0);
    each_object(ck, [&](CKObject *o) {   // the positions as they are, not computed again from the parents' ones
        if (!CKIsChildClassOf(o, CKCID_3DENTITY)) return;
        const VxMatrix &world = static_cast<CK3dEntity *>(o)->GetWorldMatrix();
        out.word(o->GetID());
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column) out.real(world[row][column]);
    });
    out.word(0);
    each_object(ck, [&](CKObject *o) {
        if (!CKIsChildClassOf(o, CKCID_BEOBJECT)) return;
        CKBeObject &object = *static_cast<CKBeObject *>(o);
        if (object.GetScriptCount() == 0 && object.GetAttributeCount() == 0) return;
        out.word(o->GetID());
        out.number(object.GetScriptCount());
        for (int i = 0; i < object.GetScriptCount(); ++i) out.word(id(object.GetScript(i)));
        out.number(object.GetAttributeCount());
        for (int i = 0; i < object.GetAttributeCount(); ++i) {
            out.number(object.GetAttributeType(i));
            out.word(id(object.GetAttributeParameterByIndex(i)));
        }
    });
    out.word(0);

    CKLevel &level = *ck.GetCurrentLevel();
    CKScene &scene = *level.GetCurrentScene();
    out.word(id(&level)), out.word(id(&scene)), out.word(id(ck.m_BehaviorContext.PreviousScene));
    out.number(level.GetSceneCount()), out.number(level.GetRenderContextCount());
    CKStateChunk *const chunk = CKSaveObjectState(&scene);
    write_chunk(out, chunk);
    if (chunk) DeleteCKStateChunk(chunk);
    out.number(scene.GetObjectCount());
    for (CKSceneObjectIterator i = scene.GetObjectIterator(); !i.End(); i++) {
        const CKSceneObjectDesc &member = *i.GetObjectDesc();
        out.word(member.m_Object), out.word(member.m_Flags);
        write_chunk(out, member.m_InitialValue);
    }
}

std::string read_contents(CKContext &ck, CKRenderContext *render, ByteReader in, const reck2::own::GameFolder &folder,
                          std::vector<CK_ID> &spare) {
    std::vector<CKObject *> roots;
    each_root(render, [&](CK2dEntity &root) {
        VxRect rect;
        rect.left = in.real(), rect.top = in.real(), rect.right = in.real(), rect.bottom = in.real();
        root.SetRect(rect, TRUE);
        roots.push_back(&root);
    });
    while (const CK_ID number = in.word()) {
        CKObject *const o = ck.GetObject(number);
        CKStateChunk *const chunk = read_chunk(in);
        if (!o) return "the contents of an object that is not here";
        const bool root = std::ranges::find(roots, o) != roots.end();
        const CKERROR loaded = chunk && !root ? CKReadObjectState(o, chunk) : CK_OK;
        if (chunk) DeleteCKStateChunk(chunk);
        if (loaded != CK_OK) return "object " + std::to_string(number) + " does not load: " + std::to_string(loaded);
        if (o->GetClassID() == CKCID_DATAARRAY) name_folder(*static_cast<CKDataArray *>(o), folder, true);
        read_beside_chunk(in, o, spare);
    }
    while (const CK_ID number = in.word()) {
        VxMatrix world;
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column) world[row][column] = in.real();
        CK3dEntity *const entity = CK3dEntity::Cast(ck.GetObject(number));
        if (!entity) return "the place of an entity that is not here";
        entity->SetWorldMatrix(world, TRUE);
    }
    while (const CK_ID number = in.word()) {
        CKBeObject *const object = CKBeObject::Cast(ck.GetObject(number));
        if (!object) return "the scripts of an object that is not here";
        XObjectPointerArray scripts;
        for (int n = in.number(); n > 0 && in.good(); --n) scripts.PushBack(ck.GetObject(in.word()));
        if (object->SetScripts(scripts) != CK_OK) return "object " + std::to_string(number) + " does not take its scripts";
        const int attributes = in.number();
        for (int n = attributes; n > 0 && in.good(); --n) {
            const CKAttributeType type = in.number();
            const CK_ID value = in.word();
            if (!object->HasAttribute(type)) object->SetAttribute(type, value);
            if (id(object->GetAttributeParameter(type)) != value)
                return "object " + std::to_string(number) + " has another value for the attribute " + std::to_string(type);
        }
        if (object->GetAttributeCount() != attributes) return "object " + std::to_string(number) + " has other attributes";
    }

    CKLevel &level = *ck.GetCurrentLevel();
    const CK_ID level_id = in.word(), scene_id = in.word(), previous = in.word();
    const int scenes = in.number(), contexts = in.number();
    CKScene &scene = *level.GetCurrentScene();
    if (level_id != id(&level) || scene_id != id(&scene) || scenes != level.GetSceneCount() ||
        contexts != level.GetRenderContextCount())
        return "the level has another scene, or other scenes or render contexts";
    if (CKStateChunk *const chunk = read_chunk(in)) {
        const CKERROR loaded = CKReadObjectState(&scene, chunk);
        DeleteCKStateChunk(chunk);
        if (loaded != CK_OK) return "the scene does not load";
    }
    XArray<CKSceneObjectDesc> members;
    for (int n = in.number(); n > 0 && in.good(); --n) {
        CKSceneObjectDesc member;
        member.m_Object = in.word();
        member.m_Flags = in.word();
        member.m_InitialValue = read_chunk(in);
        members.PushBack(member);
    }
    if (scene.SetObjectDescs(members) != CK_OK) return "the scene does not take its members";
    ck.m_BehaviorContext.PreviousScene = CKScene::Cast(ck.GetObject(previous));
    return in.at_end() ? "" : "the contents end elsewhere";
}

// ---- the world

// What is put back last, because the blocks' callbacks for a load, made for a file, change it: the emitters show their
// shape again, and whoever they touch has moved. And what nothing but the renderer's own members have.

// Those that say what the object is or who refers to it follow from how it was made.
constexpr CKDWORD FlagsOfMaking =
    CK_OBJECT_TOBEDELETED | CK_OBJECT_NAMESHARED | CK_OBJECT_DYNAMIC | CK_OBJECT_TEMPMARKER | CK_OBJECT_APPDATA | CK_OBJECT_SINGLEACTIVITY;

// The matrices and boxes the renderer computes when it needs them: a flag says whether they are.
template <typename Real>
void entity_members(RCK3dEntity &e, Real real) {
    const auto matrix = [&](VxMatrix &m) {
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column) real(m[row][column]);
    };
    const auto box = [&](VxBbox &b) {
        for (VxVector *const v : {&b.Min, &b.Max}) real(v->x), real(v->y), real(v->z);
    };
    matrix(e.m_WorldMatrix), matrix(e.m_LocalMatrix), matrix(e.m_InverseWorldMatrix);
    box(e.m_LocalBoundingBox), box(e.m_WorldBoundingBox);
    real(e.m_RenderExtents.left), real(e.m_RenderExtents.top), real(e.m_RenderExtents.right), real(e.m_RenderExtents.bottom);
}

// The renderer has its own declaration of the class beside the public one.
RCK3dEntity &renderers(CK3dEntity &entity) { return reinterpret_cast<RCK3dEntity &>(entity); }

std::vector<CKMesh *> meshes(CK3dEntity &entity) {
    std::vector<CKMesh *> all;
    for (int i = 0; i < entity.GetMeshCount(); ++i) all.push_back(entity.GetMesh(i));
    return all;
}

// Scripts ask whether a sound plays, also where nobody hears it. A fade has times of its own, which nothing gives.
std::string write_playing_sounds(CKContext &ck, ByteWriter &out) {
    std::string fading;
    each_object(ck, [&](CKObject *o) {
        if (o->GetClassID() != CKCID_WAVESOUND) return;
        CKWaveSound &sound = *static_cast<CKWaveSound *>(o);
        if (sound.GetState() & CK_WAVESOUND_FADE) fading = "the sound " + std::to_string(o->GetID()) + " fades";
        if (sound.IsPlaying()) out.word(o->GetID());
    });
    out.word(0);
    return fading;
}

std::string read_playing_sounds(CKContext &ck, ByteReader &in) {
    while (const CK_ID number = in.word()) {
        CKWaveSound *const sound = CKWaveSound::Cast(ck.GetObject(number));
        if (!sound) return "a sound that is not here";
        sound->Resume();
        if (!sound->IsPlaying()) return "the sound " + std::to_string(number) + " does not play";
    }
    return "";
}

std::string write_world(CKContext &ck, ByteWriter &out) {
    if (std::string why = write_playing_sounds(ck, out); !why.empty()) return why;
    each_object(ck, [&](CKObject *o) {
        if (has_chunk(o)) out.word(o->GetID()), out.word(o->GetObjectFlags() & ~FlagsOfMaking);
    });
    out.word(0);
    each_object(ck, [&](CKObject *o) {
        if (!CKIsChildClassOf(o, CKCID_3DENTITY)) return;
        CK3dEntity &entity = *static_cast<CK3dEntity *>(o);
        out.word(o->GetID());
        out.word(id(entity.GetCurrentMesh())), out.number(entity.GetMeshCount());
        for (CKMesh *const mesh : meshes(entity)) out.word(id(mesh));
        entity_members(renderers(entity), [&](float &x) { out.real(x); });
        out.word(entity.GetFlags()), out.word(entity.GetMoveableFlags());
    });
    out.word(0);
    const auto &render = *static_cast<RCKRenderManager *>(ck.GetRenderManager());
    out.number(render.m_MovedEntities.Size());
    for (CKObject *const o : render.m_MovedEntities) out.word(id(o));
    return render.m_Entities.IsEmpty() ? "" : "the places of the last frame, which the bytes have no room for";
}

std::string read_world(CKContext &ck, ByteReader in) {
    if (std::string why = read_playing_sounds(ck, in); !why.empty()) return why;
    while (const CK_ID number = in.word()) {
        CKObject *const o = ck.GetObject(number);
        if (!o) return "the flags of an object that is not here";
        o->ModifyObjectFlags(0, ~FlagsOfMaking);
        o->ModifyObjectFlags(in.word() & ~FlagsOfMaking, 0);
    }
    while (const CK_ID number = in.word()) {
        CK3dEntity *const entity = CK3dEntity::Cast(ck.GetObject(number));
        if (!entity) return "an entity that is not here";
        CKMesh *const shown = CKMesh::Cast(ck.GetObject(in.word()));
        std::vector<CKMesh *> wanted;
        for (int n = in.number(); n > 0 && in.good(); --n) wanted.push_back(CKMesh::Cast(ck.GetObject(in.word())));
        for (CKMesh *const mesh : meshes(*entity))
            if (std::ranges::find(wanted, mesh) == wanted.end()) entity->RemoveMesh(mesh);
        if (entity->GetCurrentMesh() != shown) entity->SetCurrentMesh(shown);
        if (meshes(*entity) != wanted) return "entity " + std::to_string(number) + " has other meshes";
        entity_members(renderers(*entity), [&](float &x) { x = in.real(); });
        entity->SetFlags(in.word());
        renderers(*entity).m_MoveableFlags = in.word();
    }
    auto &render = *static_cast<RCKRenderManager *>(ck.GetRenderManager());
    render.m_MovedEntities.Clear();
    for (int n = in.number(); n > 0 && in.good(); --n) {
        CK3dEntity *const entity = CK3dEntity::Cast(ck.GetObject(in.word()));
        if (!entity) return "a moved entity that is not here";
        render.AddMovedEntity(&renderers(*entity));
    }
    return in.at_end() ? "" : "the world ends elsewhere";
}

// ---- managers

template <typename Font, typename Number, typename Real>
void font_members(Font &f, Number number, Real real) {
    const auto pair = [&](auto &v) { real(v.x), real(v.y); };
    const auto rect = [&](auto &r) { real(r.left), real(r.top), real(r.right), real(r.bottom); };
    number(f.m_FirstCharacter);
    pair(f.m_Leading), pair(f.m_Scale), real(f.m_ItalicOffset), pair(f.m_ParagraphIndentation), pair(f.m_Offset);
    number(f.m_StartColor), number(f.m_EndColor), number(f.m_ShadowColor);
    pair(f.m_ShadowOffset), pair(f.m_ShadowScale), pair(f.m_ScreenExtents);
    number(f.m_Material), number(f.m_Properties);
    rect(f.m_Margins), rect(f.m_TextExtents), rect(f.m_ClippingRect);
    real(f.m_SpacePercentage), number(f.m_LineCount), real(f.m_CaretSize);
    real(f.m_SpaceSize), real(f.m_HLeading), real(f.m_LineWidth);
    pair(f.m_CharNumber), rect(f.m_FontZone);
    number(f.m_SpacingProperties), number(f.m_FontTexture);
    for (auto &c : f.m_FontCoordinates)
        real(c.ustart), real(c.vstart), real(c.uwidth), real(c.uprewidth), real(c.upostwidth), real(c.vwidth);
}

template <typename Visit>
void particle_meshes(ParticleManager &p, Visit visit) {
    for (CK_ID *const mesh :
         {&p.m_GlobalWindMesh, &p.m_LocalWindMesh, &p.m_MagnetMesh, &p.m_VortexMesh, &p.m_DisruptionBoxMesh, &p.m_MutationBoxMesh,
          &p.m_TunnelMesh, &p.m_DPlaneMesh, &p.m_DInfinitePlaneMesh, &p.m_DCylinderMesh, &p.m_DSphereMesh, &p.m_DBoxMesh,
          &p.m_PointMesh, &p.m_LinearMesh, &p.m_PlanarMesh, &p.m_CubicMesh, &p.m_DiscMesh, &p.m_CylindricalMesh, &p.m_SphericalMesh})
        visit(*mesh);
}

std::string write_managers(CKContext &ck, ByteWriter &out, const reck2::own::GameFolder &folder) {
    auto &fonts = manager<CKFontManager>(ck, FONT_MANAGER_GUID);
    out.number(fonts.GetFontCount());
    for (int i = 1; i <= fonts.GetFontCount(); ++i) {
        CKTextureFont *const font = fonts.GetFont(i);
        if (!font) return "a font that was prepared but not made";
        out.text(font->m_FontName), out.text(font->m_SystemFontName), out.word(id(font->m_CaretMaterial));
        font_members(*font, [&](auto &n) { out.word(static_cast<std::uint32_t>(n)); }, [&](float &x) { out.real(x); });
    }

    auto &database = manager<DatabaseManager>(ck, TT_DATABASE_MANAGER_GUID);
    out.number(database.GetArrayCount());
    for (int i = 0; i < database.GetArrayCount(); ++i) out.text(database.GetArrayName(i));
    const std::string file = folder.written(database.GetFilename() ? database.GetFilename() : "");
    out.text(database.GetFilename() ? file.c_str() : nullptr), out.word(database.IsCrypted());

    auto &particles = manager<ParticleManager>(ck, PARTICLE_MANAGER_GUID);
    particle_meshes(particles, [&](CK_ID mesh) { out.word(mesh); });
    out.word(particles.m_ShowInteractors), out.number(particles.m_TotalParticleCount);
    out.number(InterfaceManager::GetManager(&ck)->GetStudioSwitches().listedRows);

    CKObjectManager &objects = *ck.m_ObjectManager;
    std::map<CK_ID, CK_ID> activities;   // nobody walks this table, so its order is no state
    for (XHashItID i = objects.m_SingleObjectActivities.Begin(); i != objects.m_SingleObjectActivities.End(); ++i)
        activities.emplace(static_cast<CK_ID>(i.GetKey()), static_cast<CK_ID>(*i));
    out.number(static_cast<int>(activities.size()));
    for (const auto &[object, activity] : activities) out.word(object), out.word(activity);
    out.number(objects.m_ObjectCount);
    out.number(objects.m_FreeObjectIDs.Size());
    for (int i = 0; i < objects.m_FreeObjectIDs.Size(); ++i) out.word(objects.m_FreeObjectIDs[i]);
    out.word(ck.m_PVInformation);
    return "";
}

// First what a block's callback for a load asks for.
void read_particles(CKContext &ck, ByteReader &in) {
    auto &particles = manager<ParticleManager>(ck, PARTICLE_MANAGER_GUID);
    particle_meshes(particles, [&](CK_ID &mesh) { mesh = in.word(); });
    particles.m_ShowInteractors = in.word();
}

std::string read_managers(CKContext &ck, ByteReader &in, const reck2::own::GameFolder &folder) {
    auto &fonts = manager<CKFontManager>(ck, FONT_MANAGER_GUID);
    for (int n = in.number(); n > 0 && in.good(); --n) {
        const auto name = in.text(), system = in.text();
        auto *const font = new CKTextureFont(&fonts, &ck, chars(name));
        if (system) font->m_SystemFontName = CKStrdup(chars(system));
        font->m_CaretMaterial = CKMaterial::Cast(ck.GetObject(in.word()));
        font_members(*font, [&](auto &v) { v = static_cast<std::remove_reference_t<decltype(v)>>(in.word()); }, [&](float &x) { x = in.real(); });
        fonts.RegisterFont(font);
    }
    auto &database = manager<DatabaseManager>(ck, TT_DATABASE_MANAGER_GUID);
    for (int n = in.number(); n > 0 && in.good(); --n) database.Register(chars(in.text()));
    const auto file = in.text();
    const CKBOOL crypted = in.word();
    if (file) database.SetProperty(const_cast<CKSTRING>(folder.here(*file).c_str()), crypted);
    return "";
}

}  // namespace

// ---- the file

Bytes FullFile::bytes() const {
    ByteWriter out;
    out.word(Magic), out.word(Format), out.text(key.c_str()), out.word(static_cast<std::uint32_t>(sections.size()));
    for (const auto &[name, bytes] : sections) out.text(name.c_str()), out.bytes(bytes);
    const std::uint64_t sum = checksum(out.written());
    out.word(static_cast<std::uint32_t>(sum)), out.word(static_cast<std::uint32_t>(sum >> 32));
    return out.written();
}

std::string FullView::parse(std::span<const std::uint8_t> bytes) {
    ByteReader in(bytes);
    if (in.word() != Magic) return "not a snapshot of the whole engine";
    if (in.word() != Format) return "a snapshot of another format";
    key = in.text().value_or("");
    for (std::uint32_t n = in.word(); n > 0 && in.good(); --n) {
        const std::string name = in.text().value_or("");
        sections[name] = in.bytes();
    }
    const std::uint32_t low = in.word(), high = in.word();
    const std::uint64_t written = low | std::uint64_t{high} << 32;
    if (!in.at_end() || written != checksum(bytes.first(bytes.size() - sizeof written))) return "the snapshot's bytes are damaged";
    return "";
}

// ---- the whole

std::string FullSnapshot::running(FullFile *to, const FullView *from) {
    reck2::own::AddressValues addresses(ck_);
    reck2::own::ScriptSection scripts(ck_, needs_, folder_, !from ? reck2::own::ScriptSection::Addresses() : [&]() -> std::string {
        return addresses.read(from->sections.at("addresses")) ? "" : addresses.refused();
    });
    PhysicsSection physics(*CKIpionManager::GetManager(&ck_));
    const CKSnapshotSection sections[] = {scripts.section(), physics.section()};
    CKSnapshotResult result;
    if (to) {
        to->sections["addresses"] = addresses.write();
        if (!addresses.refused().empty()) return addresses.refused();
        XArray<CKBYTE> out;
        result = CKRuntimeSnapshot::Capture(&ck_, Revision, out, sections, 2);
        to->sections["running"] = bytes_of(out);
    } else {
        const std::span<const std::uint8_t> bytes = from->sections.at("running");
        result = CKRuntimeSnapshot::Restore(&ck_, Revision, bytes.data(), size(bytes), sections, 2);
    }
    if (result == CK_SNAPSHOT_OK) return "";
    return said(to ? "Capture" : "Restore", result) + "; scripts: " + scripts.refused() + "; physics: " + physics.refused();
}

std::string FullSnapshot::write(FullFile &to) {
    ByteWriter registries, contents, managers, world, particles;
    write_registries(ck_, registries);
    to.sections["registries"] = registries.written();
    reck2::own::ScriptObjects scripts(ck_, functions_);
    to.sections["structure"] = scripts.write();
    if (!scripts.refused().empty()) return scripts.refused();
    XArray<CKBYTE> table;
    if (const auto result = CKRuntimeSnapshot::CaptureObjects(&ck_, Revision, table); result != CK_SNAPSHOT_OK)
        return said("CaptureObjects", result);
    to.sections["objects"] = bytes_of(table);
    write_contents(ck_, render_, contents, folder_);
    to.sections["contents"] = contents.written();
    if (std::string why = write_managers(ck_, managers, folder_); !why.empty()) return why;
    to.sections["managers"] = managers.written();
    if (std::string why = write_world(ck_, world); !why.empty()) return why;
    to.sections["world"] = world.written();
    write_particle_systems(ck_, particles);
    to.sections["particles"] = particles.written();
    return running(&to, nullptr);
}

std::string FullSnapshot::make_objects(const FullView &from) {
    // The managers' start. While there is a level that is gone again: the Play after the restore only goes on.
    CKObject *const passing = ck_.CreateObject(CKCID_LEVEL);
    ck_.SetCurrentLevel(static_cast<CKLevel *>(passing));
    ck_.Play();
    ck_.Pause();
    ck_.SetCurrentLevel(nullptr);
    ck_.DestroyObject(passing);

    reck2::own::ScriptObjects scripts(ck_, functions_);
    if (!scripts.read(from.sections.at("structure"))) return scripts.refused();
    struct Maker {
        CKContext &ck;
        CKSnapshotObjectMaker scripts;
    } both{ck_, scripts.maker()};
    const CKSnapshotObjectMaker maker{&both, [](void *state, CK_ID number, CK_CLASSID cid, const char *name, CKBOOL dynamic) -> CKObject * {
        Maker &m = *static_cast<Maker *>(state);
        // The render manager makes this one itself and remembers it.
        if (cid == CKCID_MATERIAL && name && !std::strcmp(name, "Default Mat"))
            return static_cast<RCKRenderManager *>(m.ck.GetRenderManager())->GetDefaultMaterial();
        return m.scripts.make(m.scripts.state, number, cid, name, dynamic);
    }};
    const std::span<const std::uint8_t> table = from.sections.at("objects");
    if (const auto made = CKRuntimeSnapshot::CreateObjects(&ck_, Revision, table.data(), size(table), &maker); made != CK_SNAPSHOT_OK)
        return said("CreateObjects", made);
    return scripts.complete() ? "" : scripts.refused();
}

std::string FullSnapshot::read(const FullView &from) {
    for (const char *const name : {"registries", "structure", "objects", "addresses", "contents", "managers", "running", "world", "particles"})
        if (!from.sections.contains(name)) return std::string("no section '") + name + "'";
    if (std::string why = read_registries(ck_, ByteReader(from.sections.at("registries"))); !why.empty()) return why;
    if (std::string why = make_objects(from); !why.empty()) return why;

    const XObjectPointerArray levels = ck_.GetObjectListByType(CKCID_LEVEL, TRUE);
    if (levels.Size() != 1) return "no level, or several";
    CKLevel *const level = static_cast<CKLevel *>(levels[0]);
    ck_.SetCurrentLevel(level);
    if (render_) level->AddRenderContext(render_, TRUE);

    std::vector<CK_ID> spare;
    if (std::string why = read_contents(ck_, render_, ByteReader(from.sections.at("contents")), folder_, spare); !why.empty()) return why;
    if (!spare.empty()) ck_.DestroyObjects(spare.data(), static_cast<int>(spare.size()));

    ByteReader managers(from.sections.at("managers"));
    if (std::string why = read_managers(ck_, managers, folder_); !why.empty()) return why;
    read_particles(ck_, managers);
    const int particles = managers.number();
    InterfaceManager::GetManager(&ck_)->GetStudioSwitches().listedRows = managers.number();
    CKObjectManager &objects = *ck_.m_ObjectManager;
    for (int n = managers.number(); n > 0 && managers.good(); --n) {
        const CK_ID object = managers.word(), activity = managers.word();
        objects.AddSingleObjectActivity(static_cast<CKSceneObject *>(ck_.GetObject(object)), activity);
    }
    const int count = managers.number();
    XObjectArray free;
    for (int n = managers.number(); n > 0 && managers.good(); --n) free.PushBack(managers.word());
    ck_.m_PVInformation = managers.word();
    if (!managers.at_end()) return "the managers end elsewhere";
    if (objects.SetFreeObjectIDs(count, free) != CK_OK) return "the numbers to give out next are taken";

    // The environment is there since the managers' start; which attribute has the bodies' ID is known only now.
    CKIpionManager *const physics = CKIpionManager::GetManager(&ck_);
    physics->CreateEnvironment();
    physics->SetupCollisionDetectID();
    if (std::string why = running(nullptr, &from); !why.empty()) return why;
    if (std::string why = read_world(ck_, ByteReader(from.sections.at("world"))); !why.empty()) return why;
    if (std::string why = read_particle_systems(ck_, ByteReader(from.sections.at("particles"))); !why.empty()) return why;
    manager<ParticleManager>(ck_, PARTICLE_MANAGER_GUID).m_TotalParticleCount = particles;
    return "";
}

}  // namespace snapshot
