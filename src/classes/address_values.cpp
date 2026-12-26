#include "reck2/own/address_values.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <type_traits>
#include <utility>

#include "CKAll.h"
#include "access.hpp"
#include "reck2/own/byte_stream.hpp"

namespace reck2::own {

namespace {

constexpr std::uint32_t Format = 1;
constexpr std::uint32_t LargestBuffer = 1 << 20;  // of a value without an address in it yet

// Blocks whose callback for CKM_BEHAVIORLOAD fills their buffer from their other values.
const CKGUID Op(0x2d5d6d01, 0x6a353eb0);
const CKGUID ParticleSystems[] = {
    CKGUID(0x506b40f7, 0x30852e46), CKGUID(0x49957bfe, 0x0ff27ffc), CKGUID(0x3d7453f9, 0x1dba691f),
    CKGUID(0x1f1e7188, 0x0ec26d1f), CKGUID(0x3fb65480, 0x6ca450e2), CKGUID(0x13172f30, 0x3a7876ed),
    CKGUID(0x4a6524c4, 0x13b55824), CKGUID(0x67c90f47, 0x1480721e), CKGUID(0x67c88f47, 0x8880721e),
    CKGUID(0x569d2cc2, 0x3bcb01b9), CKGUID(0x02da5a18, 0x52227285)};
// ... or empties it: the first run with an expression fills it.
const CKGUID Calculator(0x4bc209b8, 0x5b3679b0);
constexpr int CalculatorExpression = 0;  // the local with the expression the buffer was made from

const CKGUID TextDisplay(0xf22d010a, 0xf2cd010a);
struct TextDisplayFont {  // tdFontInfo of TextDisplay.cpp
    char face[56];
    int weight;
    int style;
};

const CKGUID Sky(0x36691920, 0x3b261630);
struct SkyState {  // Effect_ProjMat of TT_Gravity_RT's Sky.cpp
    float effect;
    VxMatrix projection;
    CK3dEntity* entity;
    CK3dEntity* orientation;
    int on;
};

enum class Way : std::uint32_t { Zero, Dependencies, Collection, Chunk, Font, Sky };

bool is_dependencies(CKGUID type) {
    return type == CKPGUID_COPYDEPENDENCIES || type == CKPGUID_DELETEDEPENDENCIES || type == CKPGUID_SAVEDEPENDENCIES ||
           type == CKPGUID_REPLACEDEPENDENCIES;
}

bool told_to_load(CKGUID block) {
    return block == Op || block == Calculator || std::ranges::find(ParticleSystems, block) != std::end(ParticleSystems);
}

template <typename T>
T as(const ParamValue& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    std::memcpy(&value, v.data.get(), std::min(sizeof value, static_cast<std::size_t>(v.size)));
    return value;
}

CK_ID id(CKObject* o) { return o ? o->GetID() : 0; }

CKBehavior* block_of(CKParameter& p) {
    CKObject* const owner = p.GetOwner();
    return owner && owner->GetClassID() == CKCID_BEHAVIOR ? static_cast<CKBehavior*>(owner) : nullptr;
}

std::string called(CKParameter& p) {
    CKBehavior* const block = block_of(p);
    const CKParameterTypeDesc* const type = p.GetParameterType();
    return "parameter " + std::to_string(p.GetID()) + " (" + (type ? type->TypeName.CStr() : "no type") + ") of " +
           (block && block->GetPrototypeName() ? block->GetPrototypeName() : "no block");
}

std::vector<std::uint8_t> save(CKParameter& p) {
    CKStateChunk* chunk = nullptr;
    p.GetParameterType()->SaveLoadFunction(&p, &chunk, FALSE);
    if (!chunk)
        return {};
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(std::max(chunk->ConvertToBuffer(nullptr), 0)));
    chunk->ConvertToBuffer(bytes.data());
    DeleteCKStateChunk(chunk);
    return bytes;
}

bool load(CKParameter& p, std::span<const std::uint8_t> bytes) {
    CKStateChunk* chunk = CreateCKStateChunk(static_cast<CK_CLASSID>(0), nullptr);
    std::vector<std::uint8_t> copy(bytes.begin(), bytes.end());  // it takes a buffer it could write to
    const bool good = chunk->ConvertFromBuffer(copy.data()) != FALSE;
    if (good) {
        chunk->StartRead();
        p.GetParameterType()->SaveLoadFunction(&p, &chunk, TRUE);
    }
    if (chunk)
        DeleteCKStateChunk(chunk);
    return good;
}

// The block has its buffer again after a run with the expression. What else the run writes is state, which comes later.
bool parse(CKBehavior& block, const std::string& expression) {
    CKParameterIn* const in = block.GetInputParameter(0);
    CKParameter* const source = in ? in->GetRealSource() : nullptr;
    if (!source)
        return false;
    source->SetStringValue(const_cast<CKSTRING>(expression.c_str()));
    CKBehaviorContext context = block.GetCKContext()->m_BehaviorContext;
    context.Behavior = &block;
    block.GetFunction()(context);
    const auto* const now = static_cast<const char*>(block.GetLocalParameterReadDataPtr(CalculatorExpression));
    return now && now == expression;
}

}  // namespace

bool AddressValues::refuse(std::string why) {
    refused_ = std::move(why);
    return false;
}

std::vector<std::uint8_t> AddressValues::write() {
    refused_.clear();
    const Scripts& scripts = Access::engine(&ck_).scripts;
    struct Value {
        CKParameter* parameter;
        Way way;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<Value> values;
    std::vector<CKBehavior*> blocks;
    for (std::uint32_t i = 0; i < scripts.module.entry_count(); ++i) {
        const program::ParamId entry = scripts.module.as_param(scripts.module.entry(i));
        const ParamValue* const v = entry ? scripts.nodes.value(entry) : nullptr;
        if (!v || v->kind != ValueKind::Address || v->size == 0)
            continue;
        CKParameter& p = *object<CKParameter>(Access::engine(&ck_), entry);
        const CKParameterTypeDesc& type = *p.GetParameterType();
        CKBehavior* const block = block_of(p);
        const CKGUID kind = block ? block->GetPrototypeGuid() : CKGUID();
        ByteWriter out;
        if (std::ranges::all_of(v->bytes(), [](std::uint8_t byte) { return byte == 0; })) {
            out.number(v->size);
            values.push_back({&p, Way::Zero, out.written()});
        } else if (is_dependencies(type.Guid)) {
            CKDependencies& d = *as<CKDependencies*>(*v);
            out.number(d.m_Flags);
            out.number(d.Size());
            for (int k = 0; k < d.Size(); ++k)
                out.word(d[k]);
            values.push_back({&p, Way::Dependencies, out.written()});
        } else if (type.Guid == CKPGUID_OBJECTARRAY) {
            const XObjectArray& list = *as<XObjectArray*>(*v);
            for (int k = 0; k < list.Size(); ++k)
                out.word(list[k]);
            values.push_back({&p, Way::Collection, out.written()});
        } else if (type.SaveLoadFunction && (type.CreateDefaultFunction || type.DeleteFunction)) {
            values.push_back({&p, Way::Chunk, save(p)});
        } else if (told_to_load(kind)) {
            blocks.push_back(block);
        } else if (kind == TextDisplay && v->size == sizeof(TextDisplayFont)) {
            const auto font = as<TextDisplayFont>(*v);
            out.text(std::string(font.face, strnlen(font.face, sizeof font.face)).c_str());
            out.number(font.weight);
            out.number(font.style);
            values.push_back({&p, Way::Font, out.written()});
        } else if (kind == Sky && v->size == sizeof(SkyState)) {
            const auto sky = as<SkyState>(*v);
            out.real(sky.effect);
            for (int row = 0; row < 4; ++row)
                for (int column = 0; column < 4; ++column)
                    out.real(sky.projection[row][column]);
            out.word(id(sky.entity));
            out.word(id(sky.orientation));
            out.number(sky.on);
            values.push_back({&p, Way::Sky, out.written()});
        } else {
            refuse("nobody knows how to write the address in " + called(p));
            return {};
        }
    }
    // In the order of their numbers, not of the module's entries.
    std::ranges::sort(values, {}, [](const Value& v) { return v.parameter->GetID(); });
    std::ranges::sort(blocks, {}, [](CKBehavior* b) { return b->GetID(); });
    blocks.erase(std::unique(blocks.begin(), blocks.end()), blocks.end());

    ByteWriter all;
    all.word(Format);
    all.word(static_cast<std::uint32_t>(values.size()));
    for (const Value& v : values) {
        all.word(v.parameter->GetID());
        all.word(static_cast<std::uint32_t>(v.way));
        all.bytes(v.bytes);
    }
    all.word(static_cast<std::uint32_t>(blocks.size()));
    for (CKBehavior* const block : blocks) {
        all.word(block->GetID());
        all.text(block->GetPrototypeGuid() == Calculator
                     ? static_cast<const char*>(block->GetLocalParameterReadDataPtr(CalculatorExpression)) : nullptr);
    }
    return all.written();
}

bool AddressValues::read(std::span<const std::uint8_t> bytes) {
    refused_.clear();
    ByteReader in(bytes);
    if (in.word() != Format)
        return refuse("not the addresses' values, or of another format");
    for (std::uint32_t n = in.word(); n > 0 && in.good(); --n) {
        CKObject* const object = ck_.GetObject(in.word());
        const auto way = static_cast<Way>(in.word());
        const std::span<const std::uint8_t> written = in.bytes();
        ByteReader value(written);
        if (!object || !CKIsChildClassOf(object, CKCID_PARAMETER))
            return refuse("an address of a parameter that is not here");
        CKParameter& p = *static_cast<CKParameter*>(object);
        if (way == Way::Dependencies || way == Way::Collection || way == Way::Chunk)
            Access::start_value(p);
        switch (way) {
        case Way::Zero: {
            const std::vector<std::uint8_t> zero(std::min(value.word(), LargestBuffer));
            p.SetValue(zero.data(), static_cast<int>(zero.size()));
            break;
        }
        case Way::Dependencies: {
            CKDependencies* const d = as<CKDependencies*>(Access::value(p));
            if (!d)
                return refuse(called(p) + " has no value at the start");
            d->m_Flags = static_cast<CK_DEPENDENCIES_FLAGS>(value.number());
            d->Resize(value.number());
            for (int k = 0; k < d->Size(); ++k)
                (*d)[k] = value.word();
            break;
        }
        case Way::Collection: {
            XObjectArray* const list = as<XObjectArray*>(Access::value(p));
            if (!list)
                return refuse(called(p) + " has no value at the start");
            list->Resize(0);
            while (!value.at_end())
                list->PushBack(value.word());
            break;
        }
        case Way::Chunk:
            if (!load(p, written))
                return refuse(called(p) + " does not load");
            continue;
        case Way::Font: {
            TextDisplayFont font{};
            const std::string face = value.text().value_or("");
            face.copy(font.face, sizeof font.face - 1);
            font.weight = value.number();
            font.style = value.number();
            p.SetValue(&font, sizeof font);
            break;
        }
        case Way::Sky: {
            SkyState sky{};
            sky.effect = value.real();
            for (int row = 0; row < 4; ++row)
                for (int column = 0; column < 4; ++column)
                    sky.projection[row][column] = value.real();
            sky.entity = CK3dEntity::Cast(ck_.GetObject(value.word()));
            sky.orientation = CK3dEntity::Cast(ck_.GetObject(value.word()));
            sky.on = value.number();
            p.SetValue(&sky, sizeof sky);
            break;
        }
        default: return refuse("an address of a kind that is not known");
        }
        if (!value.at_end())
            return refuse(called(p) + ": its bytes end elsewhere");
    }
    for (std::uint32_t n = in.word(); n > 0 && in.good(); --n) {
        CKObject* const object = ck_.GetObject(in.word());
        const std::optional<std::string> expression = in.text();
        if (!object || object->GetClassID() != CKCID_BEHAVIOR)
            return refuse("a block to be told to load is not here");
        CKBehavior& block = *static_cast<CKBehavior*>(object);
        block.CallCallbackFunction(CKM_BEHAVIORLOAD);
        if (expression && !parse(block, *expression))
            return refuse("the Calculator " + std::to_string(block.GetID()) + " does not take '" + *expression + "'");
    }
    return in.at_end() || refuse("the bytes end elsewhere");
}

}  // namespace reck2::own
