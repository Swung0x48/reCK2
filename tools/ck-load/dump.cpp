#include "dump.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace ck_load {

std::string text(const char* s) {
    if (!s) return "null";
    std::string out = "\"";
    for (; *s; ++s) {
        const auto c = static_cast<unsigned char>(*s);
        if (c >= 0x20 && c < 0x7f && c != '"' && c != '\\') {
            out += *s;
            continue;
        }
        char escaped[5];
        std::snprintf(escaped, sizeof escaped, "\\x%02x", c);
        out += escaped;
    }
    return out + '"';
}

std::string guid(CKGUID g) {
    char s[24];
    std::snprintf(s, sizeof s, "%08x-%08x", static_cast<unsigned>(g.d1), static_cast<unsigned>(g.d2));
    return s;
}

std::string name(CKBehaviorPrototype* prototype) {
    return prototype ? guid(prototype->GetGuid()) + ' ' + text(prototype->GetName()) : "none";
}

std::vector<CKBehaviorPrototype*> all_prototypes() {
    std::vector<CKBehaviorPrototype*> all;
    for (int i = 0; i < CKGetPrototypeDeclarationCount(); ++i)
        if (CKBehaviorPrototype* p = CKGetPrototypeFromGuid(CKGetPrototypeDeclaration(i)->GetGuid())) all.push_back(p);
    std::sort(all.begin(), all.end(), [](CKBehaviorPrototype* a, CKBehaviorPrototype* b) {
        const CKGUID x = a->GetGuid(), y = b->GetGuid();
        return x.d1 != y.d1 ? x.d1 < y.d1 : x.d2 < y.d2;
    });
    return all;
}

Functions functions_of(const std::vector<CKBehaviorPrototype*>& prototypes) {
    Functions functions;
    for (CKBehaviorPrototype* p : prototypes)
        if (p->GetFunction()) functions.emplace(p->GetFunction(), p);
    return functions;
}

namespace {

std::string hex(CKDWORD word) {
    char s[12];
    std::snprintf(s, sizeof s, "%x", static_cast<unsigned>(word));
    return s;
}

std::string id(CKObject* object) { return object ? '#' + std::to_string(object->GetID()) : "none"; }

std::string address(const unsigned char* data) { return *reinterpret_cast<void* const*>(data) ? "address" : "null"; }

std::string number(const unsigned char* data) { return std::to_string(*reinterpret_cast<const int*>(data)); }

std::string bytes(const unsigned char* data, int size) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < size; ++i) {
        if (i && i % 4 == 0) out += ' ';
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

// Values in which a block keeps an address, bytes it never wrote or what it asked the machine: by the prototype's name,
// the parameter's, and the size it has once the block has filled it. A block missing here shows as a value that changes
// from run to run.
struct BlockValue {
    const char* prototype;
    const char* parameter;
    int size;
    std::string (*show)(const unsigned char* data);
};

// Op (DoOp.cpp): the operation's function, and whether its two inputs are exchanged.
std::string op(const unsigned char* data) { return "function " + address(data) + ", exchanged " + number(data + 8); }

// Calculator (Calculator.h): how many nodes its expression has, and where they are.
std::string calculator(const unsigned char* data) { return "nodes " + number(data) + ", at " + address(data + 8); }

// TT Sky (Sky.cpp): the distortion and the matrix, the sky and what it follows, whether it is on.
std::string sky(const unsigned char* data) {
    return bytes(data, 68) + ", sky " + address(data + 72) + ", follows " + address(data + 80) + ", on " + number(data + 88);
}

// TT GetMemoryStatus: how much memory is in use on the machine.
std::string memory(const unsigned char*) { return "of the machine"; }

constexpr BlockValue kBlockValues[] = {
    {"Calculator", "", 16, calculator},
    {"Op", "", 16, op},
    {"Particle Systems", "Emitter", 8, address},
    {"TT GetMemoryStatus", "MemoryLoad", 4, memory},
    {"TT GetMemoryStatus", "Available Physical Memory", 4, memory},
    {"TT GetMemoryStatus", "Available Virtual Address Space", 4, memory},
    {"TT Sky", "Skyaround", 96, sky},
};

const BlockValue* block_value(CKParameter& p) {
    CKObject* owner = p.GetOwner();
    if (!owner || owner->GetClassID() != CKCID_BEHAVIOR) return nullptr;
    const auto same = [](const char* a, const char* b) { return !std::strcmp(a, b ? b : ""); };
    for (const BlockValue& row : kBlockValues)
        if (same(row.prototype, static_cast<CKBehavior*>(owner)->GetPrototypeName()) &&
            same(row.parameter, p.GetName()) && row.size == p.GetDataSize())
            return &row;
    return nullptr;
}

// The value of a parameter as it lies there: nothing is computed for it (an operation's output is not asked to).
std::string value(CKParameter& p) {
    const auto* data = static_cast<const unsigned char*>(p.GetReadDataPtr(FALSE));
    if (!data) return "none";
    CKContext* context = p.GetCKContext();
    const CKGUID type = p.GetGUID();
    CKParameterManager* types = context->GetParameterManager();

    // Values that are an address: what is behind it.
    if (type == CKPGUID_OBJECTARRAY) {
        const auto* objects = *reinterpret_cast<XObjectArray* const*>(data);
        if (!objects) return "null";
        std::string out = "objects";
        for (int i = 0; i < objects->Size(); ++i) out += " #" + std::to_string((*objects)[i]);
        return out;
    }
    if (type == CKPGUID_2DCURVE) {
        auto* curve = *reinterpret_cast<CK2dCurve* const*>(data);
        if (!curve) return "null";
        std::string out = "curve";
        for (int i = 0; i < curve->GetControlPointCount(); ++i) {
            const Vx2DVector& at = curve->GetControlPoint(i)->GetPosition();
            char point[64];
            std::snprintf(point, sizeof point, " %a,%a", at.x, at.y);
            out += point;
        }
        return out;
    }
    if (type == CKPGUID_STATECHUNK) {
        auto* chunk = *reinterpret_cast<CKStateChunk* const*>(data);
        return chunk ? "chunk of " + std::to_string(chunk->GetDataSize()) : "null";
    }
    if (type == CKPGUID_COPYDEPENDENCIES || type == CKPGUID_DELETEDEPENDENCIES || type == CKPGUID_REPLACEDEPENDENCIES ||
        type == CKPGUID_SAVEDEPENDENCIES) {
        const auto* dependencies = *reinterpret_cast<CKDependencies* const*>(data);
        if (!dependencies) return "null";
        std::string out = "dependencies " + std::to_string(static_cast<int>(dependencies->m_Flags)) + ", by class";
        for (int i = 0; i < dependencies->Size(); ++i) out += ' ' + hex((*dependencies)[i]);
        return out;
    }
    // A structure holds the numbers of its members, which are parameters of their own.
    if (CKStructStruct* structure = types->GetStructDescByType(p.GetType())) {
        std::string out = "members";
        for (int i = 0; i < structure->NbData; ++i) out += " #" + std::to_string(reinterpret_cast<const CK_ID*>(data)[i]);
        return out;
    }
    const CKParameterTypeDesc* desc = types->GetParameterTypeDescription(type);
    if (type == CKPGUID_POINTER || (desc && desc->DeleteFunction)) return address(data);
    if (const BlockValue* row = block_value(p)) return row->show(data);

    const int size = p.GetDataSize();
    if (types->IsDerivedFrom(type, CKPGUID_STRING)) {  // some files hold texts without their last byte, the zero
        const std::string s(reinterpret_cast<const char*>(data), static_cast<std::size_t>(size));
        return text(s.c_str()) + (s.find('\0') == s.npos ? " and no end" : "");
    }
    return bytes(data, size);
}

// Bits of GetFlags that reCK2's classes do not keep: the other implementation's scheduler marks what ran in a frame, for
// itself alone (docs/spec/load-dump.md, 8).
constexpr CKDWORD kNotKept = CKBEHAVIOR_EXECUTEDLASTFRAME;

class Objects {
public:
    Objects(CKContext& context, const Functions& functions, std::ostream& out)
        : context_(context), functions_(functions), out_(out) {}

    void dump(CKObject& object) {
        out_ << id(&object) << ' ' << CKClassIDToString(object.GetClassID()) << ' ' << text(object.GetName()) << '\n';
        // The derived classes' own GetObjectFlags where they have one: it is no virtual function.
        switch (object.GetClassID()) {
        case CKCID_BEHAVIOR: return behavior(static_cast<CKBehavior&>(object));
        case CKCID_BEHAVIORIO: return port(static_cast<CKBehaviorIO&>(object));
        case CKCID_BEHAVIORLINK: return link(static_cast<CKBehaviorLink&>(object));
        case CKCID_PARAMETERIN: return input(static_cast<CKParameterIn&>(object));
        case CKCID_PARAMETEROPERATION: return operation(static_cast<CKParameterOperation&>(object));
        default: break;
        }
        if (CKIsChildClassOf(&object, CKCID_PARAMETER)) return parameter(static_cast<CKParameter&>(object));
        field("flags", hex(object.GetObjectFlags()));
        if (CKIsChildClassOf(&object, CKCID_BEOBJECT)) be_object(static_cast<CKBeObject&>(object));
        if (CKIsChildClassOf(&object, CKCID_LEVEL)) level(static_cast<CKLevel&>(object));
        if (CKIsChildClassOf(&object, CKCID_SCENE)) scene(static_cast<CKScene&>(object));
    }

private:
    template <class T> void field(const char* key, const T& what) { out_ << "  " << key << ": " << what << '\n'; }
    template <class T> void field(const char* key, int index, const T& what) {
        out_ << "  " << key << ' ' << index << ": " << what << '\n';
    }
    std::string type(CKParameterType index) {
        CKParameterManager* types = context_.GetParameterManager();
        return guid(types->ParameterTypeToGuid(index)) + ' ' + text(types->ParameterTypeToName(index));
    }

    void behavior(CKBehavior& b) {
        field("flags", hex(b.GetObjectFlags()));
        field("type", static_cast<int>(b.GetType()));
        field("behavior flags", hex(b.GetFlags() & ~kNotKept));
        field("prototype", guid(b.GetPrototypeGuid()) + ' ' + text(b.GetPrototypeName()));
        field("version", hex(b.GetVersion()));
        field("function", function(b));
        field("priority", b.GetPriority());
        field("for class", b.GetCompatibleClassID());
        field("owner", id(b.GetOwner()));
        field("parent", id(b.GetParent()));
        field("script", id(b.GetOwnerScript()));
        field("target", id(b.GetTargetParameter()));
        field("target object", target(b));
        for (int i = 0; i < b.GetInputCount(); ++i) field("input", i, id(b.GetInput(i)));
        for (int i = 0; i < b.GetOutputCount(); ++i) field("output", i, id(b.GetOutput(i)));
        for (int i = 0; i < b.GetInputParameterCount(); ++i) field("input value", i, input_value(b, i));
        for (int i = 0; i < b.GetOutputParameterCount(); ++i) field("output value", i, output_value(b, i));
        for (int i = 0; i < b.GetLocalParameterCount(); ++i) field("local value", i, local_value(b, i));
        for (int i = 0; i < b.GetSubBehaviorCount(); ++i) field("child", i, id(b.GetSubBehavior(i)));
        for (int i = 0; i < b.GetSubBehaviorLinkCount(); ++i) field("link", i, id(b.GetSubBehaviorLink(i)));
        for (int i = 0; i < b.GetParameterOperationCount(); ++i) field("operation", i, id(b.GetParameterOperation(i)));
        CKStateChunk* picture = b.GetInterfaceChunk();
        if (picture) field("editor's chunk", picture->GetDataSize());
    }

    // What a behavior answers by position about its parameters' values: told when it names another place than the
    // parameter does, and the object of a value that holds one. An operation's result is not asked for: that would run
    // the operation.
    static bool computed(CKParameter& p) { return (p.GetObjectFlags() & CK_PARAMETEROUT_PARAMOP) != 0; }
    // The API copies the whole value into a CK_ID: of another size it must not be asked.
    bool holds_object(CKParameter& p) {
        return p.GetDataSize() == sizeof(CK_ID) && context_.GetParameterManager()->TypeToClassID(p.GetType());
    }

    std::string target(CKBehavior& b) {
        CKParameterIn* p = b.GetTargetParameter();
        CKParameter* source = p ? p->GetRealSource() : nullptr;
        if (source && computed(*source)) return "computed";
        return !source || holds_object(*source) ? id(b.GetTarget()) : "of no object type";
    }

    std::string input_value(CKBehavior& b, int i) {
        CKParameterIn* p = b.GetInputParameter(i);
        std::string out = id(p);
        CKParameter* source = p ? p->GetRealSource() : nullptr;
        if (!source || computed(*source)) return out;
        if (b.GetInputParameterReadDataPtr(i) != source->GetReadDataPtr(FALSE)) out += " read elsewhere";
        if (holds_object(*source)) out += " holds " + id(b.GetInputParameterObject(i));
        return out;
    }

    std::string output_value(CKBehavior& b, int i) {
        CKParameterOut* p = b.GetOutputParameter(i);
        std::string out = id(p);
        if (!p) return out;
        if (b.GetOutputParameterWriteDataPtr(i) != p->GetWriteDataPtr()) out += " written elsewhere";
        if (holds_object(*p)) out += " holds " + id(b.GetOutputParameterObject(i));
        return out;
    }

    std::string local_value(CKBehavior& b, int i) {
        CKParameterLocal* p = b.GetLocalParameter(i);
        std::string out = id(p);
        if (!p) return out;
        if (b.IsLocalParameterSetting(i)) out += " setting";
        if (b.GetLocalParameterReadDataPtr(i) != p->GetReadDataPtr(FALSE)) out += " read elsewhere";
        if (b.GetLocalParameterWriteDataPtr(i) != p->GetWriteDataPtr()) out += " written elsewhere";
        if (holds_object(*p)) out += " holds " + id(b.GetLocalParameterObject(i));
        return out;
    }

    std::string function(CKBehavior& b) {
        const CKBEHAVIORFCT f = b.GetFunction();
        if (!f) return "none";
        CKBehaviorPrototype* prototype = b.GetPrototype();
        if (prototype && prototype->GetFunction() == f) return "its prototype's";
        const auto it = functions_.find(f);
        return it == functions_.end() ? "of no prototype" : "of " + name(it->second);
    }

    void port(CKBehaviorIO& io) {
        field("flags", hex(io.GetObjectFlags()));
        field("old flags", hex(io.GetOldFlags()));
        field("side", io.GetType() == CK_BEHAVIORIO_IN ? "input" : "output");
        field("active", io.IsActive() ? 1 : 0);
        field("owner", id(io.GetOwner()));
        for (int i = 0; i < io.GetLinkCount(); ++i)
            field("link", i, id(io.GetLink(i)));
    }

    void link(CKBehaviorLink& l) {
        field("flags", hex(l.GetObjectFlags()));
        field("from", id(l.GetInBehaviorIO()));
        field("to", id(l.GetOutBehaviorIO()));
        field("delay", l.GetActivationDelay());
        field("delay at start", l.GetInitialActivationDelay());
    }

    void input(CKParameterIn& p) {
        field("flags", hex(p.GetObjectFlags()));
        field("type", type(p.GetType()));
        field("owner", id(p.GetOwner()));
        field("enabled", p.IsEnabled() ? 1 : 0);
        field("shares", id(p.GetSharedSource()));
        field("source", id(p.GetDirectSource()));
        field("reads", id(p.GetRealSource()));
    }

    void parameter(CKParameter& p) {
        field("flags", hex(p.GetObjectFlags()));
        field("type", type(p.GetType()));
        field("owner", id(p.GetOwner()));
        field("enabled", p.IsEnabled() ? 1 : 0);
        field("size", p.GetDataSize());
        field("value", value(p));
        if (CKIsChildClassOf(&p, CKCID_PARAMETEROUT)) {
            auto& out = static_cast<CKParameterOut&>(p);
            for (int i = 0; i < out.GetDestinationCount(); ++i) field("to", i, id(out.GetDestination(i)));
        } else if (CKIsChildClassOf(&p, CKCID_PARAMETERLOCAL)) {
            field("myself", static_cast<CKParameterLocal&>(p).IsMyselfParameter() ? 1 : 0);
        }
    }

    void operation(CKParameterOperation& o) {
        CKParameterManager* types = context_.GetParameterManager();
        CKParameterIn* left = o.GetInParameter1();
        CKParameterIn* right = o.GetInParameter2();
        CKParameterOut* result = o.GetOutParameter();
        field("flags", hex(o.GetObjectFlags()));
        field("operation", guid(o.GetOperationGuid()) + ' ' + text(types->OperationGuidToName(o.GetOperationGuid())));
        field("owner", id(o.GetOwner()));
        field("left", id(left));
        field("right", id(right));
        field("result", id(result));
        const auto guid_of = [](auto* p) { return p ? p->GetGUID() : CKGUID(); };
        const CK_PARAMETEROPERATION f = o.GetOperationFunction();
        const CK_PARAMETEROPERATION asked =
            types->GetOperationFunction(o.GetOperationGuid(), guid_of(result), guid_of(left), guid_of(right));
        field("function", !f ? "none" : f == asked ? "of its types" : "another");
    }

    void be_object(CKBeObject& o) {
        field("priority", o.GetPriority());
        field("waits for messages", o.IsWaitingForMessages() ? 1 : 0);
        for (int i = 0; i < o.GetScriptCount(); ++i) field("script", i, id(o.GetScript(i)));
        for (int i = 0; i < o.GetAttributeCount(); ++i) {
            const CKAttributeType attribute = o.GetAttributeType(i);
            field("attribute", i, text(context_.GetAttributeManager()->GetAttributeNameByType(attribute)) + ' ' +
                                      id(o.GetAttributeParameterByIndex(i)));
        }
    }

    void level(CKLevel& l) {
        field("level scene", id(l.GetLevelScene()));
        field("current scene", id(l.GetCurrentScene()));
        for (int i = 0; i < l.GetSceneCount(); ++i) field("scene", i, id(l.GetScene(i)));
    }

    // Everything in the scene in the scene's order, with whether it starts active and how much of it a reset puts back.
    void scene(CKScene& s) {
        int i = 0;
        for (CKSceneObjectIterator it = s.GetObjectIterator(); !it.End(); it++) {
            const CKSceneObjectDesc* entry = it.GetObjectDesc();
            std::string line = '#' + std::to_string(it.GetObjectID()) + ' ' + hex(entry->m_Flags);
            if (entry->m_InitialValue) line += " start value of " + std::to_string(entry->m_InitialValue->GetDataSize());
            CK_ID scene_id = 0;
            CKObject* object = context_.GetObject(it.GetObjectID());
            if (object && context_.m_ObjectManager->GetSingleObjectActivity(static_cast<CKSceneObject*>(object), scene_id))
                line += " activity " + std::to_string(scene_id);
            field("object", i++, line);
        }
    }

    CKContext& context_;
    const Functions& functions_;
    std::ostream& out_;
};

}  // namespace

void dump_objects(CKContext& context, const Functions& functions, std::ostream& out) {
    Objects objects(context, functions, out);
    const int last = context.m_ObjectManager->GetObjectsCount();
    for (int i = 1; i <= last; ++i)
        if (CKObject* object = context.GetObject(static_cast<CK_ID>(i))) objects.dump(*object);
}

void dump_world(CKContext& context, std::ostream& out) {
    out << "@context\n";
    out << "  runs without the editor: " << (context.IsRunTime() ? 1 : 0) << '\n';
    out << "  level: " << id(context.GetCurrentLevel()) << '\n';

    CKBehaviorManager* scripts = context.GetBehaviorManager();
    out << "@behavior-manager\n";
    out << "  most calls a frame: " << scripts->GetBehaviorMaxIteration() << '\n';
    for (int i = 0; i < scripts->GetObjectsCount(); ++i) out << "  object " << i << ": " << id(scripts->GetObject(i)) << '\n';

    CKMessageManager* messages = context.GetMessageManager();
    out << "@message-types\n";
    for (int i = 0; i < messages->GetMessageTypeCount(); ++i)
        out << "  type " << i << ": " << text(messages->GetMessageTypeName(i)) << '\n';

    CKAttributeManager* attributes = context.GetAttributeManager();
    out << "@attribute-types\n";
    for (int i = 0; i < attributes->GetAttributeCount(); ++i)
        if (attributes->IsAttributeIndexValid(i))
            out << "  type " << i << ": " << text(attributes->GetAttributeNameByType(i)) << ' '
                << guid(attributes->GetAttributeParameterGUID(i)) << '\n';
}

void dump_chunks(CKContext& context, CKFile& file, std::ostream& out) {
    const auto chunk = [&](const char* key, CKStateChunk* c, CKParameter* saved = nullptr) {
        out << "  " << key << ':';
        if (c) {
            std::vector<CKDWORD> words(static_cast<std::size_t>(c->ConvertToBuffer(nullptr)) / sizeof(CKDWORD));
            c->ConvertToBuffer(words.data());
            auto word = words.begin();
            if (saved && saved->GetGUID() == CKPGUID_VOIDBUF && block_value(*saved)) {  // other bytes in every run
                const auto* data = static_cast<const CKDWORD*>(saved->GetReadDataPtr(FALSE));
                const auto* end = data + saved->GetDataSize() / sizeof(CKDWORD);
                const auto at = std::search(words.begin(), words.end(), data, end);
                for (; word != at; ++word) out << ' ' << hex(*word);
                if (at != words.end()) {
                    out << " (" << value(*saved) << ')';
                    word += end - data;
                }
            }
            for (; word != words.end(); ++word) out << ' ' << hex(*word);
            DeleteCKStateChunk(c);
        }
        out << '\n';
    };
    const int last = context.m_ObjectManager->GetObjectsCount();
    for (int i = 1; i <= last; ++i) {
        CKObject* object = context.GetObject(static_cast<CK_ID>(i));
        if (!object) continue;
        const CK_CLASSID c = object->GetClassID();
        if (c != CKCID_BEHAVIOR && c != CKCID_BEHAVIORIO && c != CKCID_BEHAVIORLINK && c != CKCID_PARAMETERIN &&
            c != CKCID_PARAMETEROPERATION && !CKIsChildClassOf(c, CKCID_PARAMETER))
            continue;
        out << "@chunks-of-" << id(object) << ' ' << CKClassIDToString(c) << ' ' << text(object->GetName()) << '\n';
        auto* parameter = CKIsChildClassOf(c, CKCID_PARAMETER) ? static_cast<CKParameter*>(object) : nullptr;
        chunk("for a file", object->Save(&file, CK_STATESAVE_ALL), parameter);
        chunk("without a file", object->Save(nullptr, CK_STATESAVE_ALL), parameter);
        if (parameter) {
            object->ModifyObjectFlags(CK_OBJECT_ONLYFORFILEREFERENCE, 0);
            chunk("as a reference", object->Save(&file, CK_STATESAVE_ALL));
            object->ModifyObjectFlags(0, CK_OBJECT_ONLYFORFILEREFERENCE);
        }
    }
    out << "@chunk-of-the-manager\n";
    chunk("for a file", context.GetBehaviorManager()->SaveData(&file));
}

void dump_next_numbers(CKContext& context, std::ostream& out) {
    const int last = context.m_ObjectManager->GetObjectsCount();
    int used = 0;
    for (int i = 1; i <= last; ++i) used += context.GetObject(static_cast<CK_ID>(i)) != nullptr;
    out << "@numbers\n  highest: " << last << "\n  objects: " << used << '\n';
    // Free numbers are given out first: up to the first number above the highest one.
    CK_ID next = 0;
    for (int i = 0; next <= static_cast<CK_ID>(last); ++i) {
        CKObject* object = context.CreateObject(CKCID_GROUP);
        if (!object) break;
        next = object->GetID();
        out << "  next " << i << ": #" << next << '\n';
    }
}

bool dump_file(CKContext& context, const std::filesystem::path& path, bool last) {
    std::ofstream out(path, std::ios::binary);
    dump_objects(context, functions_of(all_prototypes()), out);
    dump_world(context, out);
    if (last) dump_next_numbers(context, out);
    out << "@end\n";
    out.close();
    return !out.fail();
}

}  // namespace ck_load

#ifdef BTS_BATCH_TOOLS
#include "studio_tools.h"

bool studio_tools::dump(CKContext& context, const std::filesystem::path& path, bool last) {
    return ck_load::dump_file(context, path, last);
}
#endif
