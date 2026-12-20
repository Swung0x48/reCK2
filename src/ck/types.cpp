// CK's own parameter types (n1-handles.md H5) and the parameter manager that
// answers for them.
//
// The table follows CKCallbackFunctions.cpp CKInitializeParameterTypes, in its
// order: the fixed types, the enumerations and flags it registers through
// CKParameterManager::RegisterNewEnum and RegisterNewFlags, the object types
// of the classes that give a parameter (CKPARAMETERFROMCLASS in their
// Register functions: CK2's own and some of the render engine's,
// n1-handles.md H8), in class id order as its class loop meets them, then the
// two enumerations it registers last. The registration order gives the type
// index; it is CK's up to the first render engine class left out. Types that
// managers and building block DLLs register are not here, nor classes of
// other plug-ins (none is known).
//
// One table fills the VM's TypeRegistry (add_builtin_types); the parameter
// manager makes its CKParameterTypeDesc records from that registry, so the
// two cannot differ. A record's functions stay NULL: values are copied by the
// value module (value::Values), never through a CopyFunction. The one
// exception is the string function of the types whose defaults the compiled
// blocks give as text (string_function; n1-handles.md H6).

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "CKAll.h"
#include "reck2/ck/context.hpp"
#include "reck2/program/classes.hpp"

namespace reck2::ck {

namespace {

using value::CopyKind;

program::Guid guid_of(CKGUID g) {
    return {g.d1, g.d2};
}

struct BuiltinType {
    CKGUID guid;
    const char* name;
    CKGUID derived_from;
    std::uint32_t size;
    CKDWORD flags;
    CopyKind copy;  // CopyFunction; Custom: a copier the value module has no function for
    CK_CLASSID cid;
};

constexpr std::uint32_t Dword = sizeof(CKDWORD);
constexpr std::uint32_t Pointer = sizeof(void*);

// RegisterNewEnum / RegisterNewFlags: derived from CKPGUID_INT or
// CKPGUID_FLAGS, one CKDWORD, the Dword copier.
BuiltinType enumeration(CKGUID guid, const char* name) {
    return {guid, name, CKPGUID_INT, Dword, CKPARAMETERTYPE_ENUMS, CopyKind::Dword, 0};
}

BuiltinType flags(CKGUID guid, const char* name) {
    return {guid, name, CKPGUID_FLAGS, Dword, CKPARAMETERTYPE_FLAGS, CopyKind::Dword, 0};
}

// The classes CK2 registers with a parameter type (CKObject.cpp ...
// CKDataArray.cpp, CKPARAMETERFROMCLASS / CKClassRegisterAssociatedParameter),
// with their GetClassName, in class id order as the loop of
// CKInitializeParameterTypes meets them.
struct ClassType {
    CK_CLASSID cid;
    CKGUID guid;
    const char* name;
};

// The object type of a class: CKInitializeParameterTypes' class loop. It is
// derived from the type of the nearest ancestor class that has one, else from
// nothing; an object parameter holds a CK_ID (Dword copier).
BuiltinType class_type(const ClassType& c, const ClassType* all, std::size_t count,
                       const program::ClassHierarchy& classes) {
    CKGUID derived(0, 0);
    for (std::uint32_t cid = static_cast<std::uint32_t>(c.cid);;) {
        const std::uint32_t up = classes.parent_of(cid);
        if (up == 0 || up == cid)
            break;
        cid = up;
        std::size_t i = 0;
        while (i < count && static_cast<std::uint32_t>(all[i].cid) != cid)
            ++i;
        if (i < count) {
            derived = all[i].guid;
            break;
        }
    }
    return {c.guid, c.name, derived, Dword, 0, CopyKind::Dword, c.cid};
}

// What a sscanf "%d" or "%f" in the C locale reads at the start of `text`:
// white space skipped, then a sign and a number in range; 0 when there is
// none (the reference's value starts at 0). Read with std::from_chars, which
// takes no locale; it takes no '+', so that is skipped here first. Hexadecimal
// floats, which sscanf would read, are not; only the texts of compiled
// blocks' defaults come here.
template <class T>
T scan(const char* text) {
    std::string_view s(text);
    while (!s.empty() && std::string_view(" \t\n\v\f\r").find(s.front()) != std::string_view::npos)
        s.remove_prefix(1);
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
        if (!s.empty() && s.front() == '-')
            return T{};
    }
    T value{};
    std::from_chars(s.data(), s.data() + s.size(), value);  // leaves value as it is when nothing is read
    return value;
}

// CKCallbackFunctions.cpp CKIntStringFunc and CKFloatStringFunc, the reading
// side: the value read from the text is written with SetValue(&value, 0),
// which keeps the parameter's size; no text writes nothing. The writing side
// (GetStringValue) has no caller in this build and gives 0.
template <class T>
int scan_string_function(CKParameter* param, char* text, CKBOOL read) {
    if (!param || !read)
        return 0;
    if (text) {
        const T value = scan<T>(text);
        param->SetValue(&value, 0);
    }
    return 0;
}

// CKCallbackFunctions.cpp CKBoolStringFunc, the reading side: TRUE when the
// first five characters of the text are "TRUE" in any case, else FALSE,
// written with SetValue(&value, 0); no text writes FALSE too.
int bool_string_function(CKParameter* param, char* text, CKBOOL read) {
    if (!param || !read)
        return 0;
    CKBOOL value = FALSE;
    if (text) {
        const std::string_view head = std::string_view(text).substr(0, 5);
        value = head.size() == 4 && std::equal(head.begin(), head.end(), "TRUE", [](char a, char b) {
                    return (a >= 'a' && a <= 'z' ? static_cast<char>(a - ('a' - 'A')) : a) == b;
                })
                    ? TRUE
                    : FALSE;
    }
    param->SetValue(&value, 0);
    return 0;
}

struct StringFunction {
    CKGUID type;
    CK_PARAMETERSTRINGFUNCTION function;
};

// The types a compiled block's prototype gives a default text for (an output
// or local parameter of Counter, Streaming Event, Switch On Parameter, and
// Interpolator's setting).
const StringFunction StringFunctions[] = {
    {CKPGUID_INT, scan_string_function<int>},
    {CKPGUID_FLOAT, scan_string_function<float>},
    {CKPGUID_BOOL, bool_string_function},
};

}  // namespace

CK_PARAMETERSTRINGFUNCTION string_function(CKGUID type) {
    for (const StringFunction& f : StringFunctions)
        if (f.type == type)
            return f.function;
    return nullptr;
}

void add_builtin_types(value::TypeRegistry& types) {
    const BuiltinType fixed[] = {
        {CKPGUID_NONE, "None", CKGUID(0, 0), 0, 0, CopyKind::SetValue, 0},
        {CKPGUID_POINTER, "Pointer", CKGUID(0, 0), Pointer, CKPARAMETERTYPE_HIDDEN, CopyKind::Nope, 0},
        {CKPGUID_VOIDBUF, "Buffer", CKGUID(0, 0), 10,
         CKPARAMETERTYPE_VARIABLESIZE | CKPARAMETERTYPE_HIDDEN | CKPARAMETERTYPE_NOENDIANCONV, CopyKind::SetValue, 0},
        {CKPGUID_COPYDEPENDENCIES, "Copy Dependencies", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_DELETEDEPENDENCIES, "Delete Dependencies", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_REPLACEDEPENDENCIES, "Replace Dependencies", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_SAVEDEPENDENCIES, "Save Dependencies", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_STATECHUNK, "State Chunk", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_FLOAT, "Float", CKGUID(0, 0), sizeof(float), 0, CopyKind::Dword, 0},
        {CKPGUID_PERCENTAGE, "Percentage", CKPGUID_FLOAT, sizeof(float), 0, CopyKind::Dword, 0},
        {CKPGUID_ANGLE, "Angle", CKPGUID_FLOAT, sizeof(float), 0, CopyKind::Dword, 0},
        {CKPGUID_INT, "Integer", CKGUID(0, 0), sizeof(int), 0, CopyKind::Dword, 0},
        {CKPGUID_TIME, "Time", CKPGUID_FLOAT, sizeof(float), 0, CopyKind::Dword, 0},
        {CKPGUID_BOOL, "Boolean", CKPGUID_INT, sizeof(int), 0, CopyKind::Dword, 0},
        {CKPGUID_STRING, "String", CKGUID(0, 0), 64, CKPARAMETERTYPE_VARIABLESIZE | CKPARAMETERTYPE_NOENDIANCONV,
         CopyKind::SetValue, 0},
        {CKPGUID_VECTOR, "Vector", CKGUID(0, 0), sizeof(VxVector), 0, CopyKind::Memcpy, 0},
        {CKPGUID_QUATERNION, "Quaternion", CKGUID(0, 0), sizeof(VxQuaternion), 0, CopyKind::Memcpy, 0},
        {CKPGUID_EULERANGLES, "Euler Angles", CKPGUID_VECTOR, sizeof(VxVector), 0, CopyKind::Memcpy, 0},
        {CKPGUID_RECT, "Rectangle", CKGUID(0, 0), sizeof(VxRect), 0, CopyKind::Memcpy, 0},
        {CKPGUID_2DVECTOR, "Vector 2D", CKGUID(0, 0), sizeof(Vx2DVector), 0, CopyKind::Memcpy, 0},
        {CKPGUID_MATRIX, "Matrix", CKGUID(0, 0), sizeof(VxMatrix), 0, CopyKind::Memcpy, 0},
        {CKPGUID_COLOR, "Color", CKGUID(0, 0), sizeof(VxColor), 0, CopyKind::Memcpy, 0},
        {CKPGUID_BOX, "Box", CKGUID(0, 0), sizeof(VxBbox), 0, CopyKind::Memcpy, 0},
        {CKPGUID_OBJECTARRAY, "Collection", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_MESSAGE, "Message", CKGUID(0, 0), Dword, 0, CopyKind::Dword, 0},
        {CKPGUID_ATTRIBUTE, "Attribute", CKGUID(0, 0), Dword, 0, CopyKind::Dword, 0},
        {CKPGUID_2DCURVE, "2D Curve", CKGUID(0, 0), Pointer, 0, CopyKind::Custom, 0},
        {CKPGUID_SCRIPT, "Script", CKPGUID_OBJECT, Dword, 0, CopyKind::Dword, CKCID_BEHAVIOR},
        enumeration(CKPGUID_DIRECTION, "Direction"),
        enumeration(CKPGUID_BLENDMODE, "Texture Blend Mode"),
        enumeration(CKPGUID_FILTERMODE, "Filter Mode"),
        enumeration(CKPGUID_BLENDFACTOR, "Blend Factor"),
        enumeration(CKPGUID_FILLMODE, "Fill Mode"),
        enumeration(CKPGUID_LITMODE, "Lit Mode"),
        enumeration(CKPGUID_SHADEMODE, "Shade Mode"),
        enumeration(CKPGUID_GLOBALEXMODE, "Global Shade Mode"),
        enumeration(CKPGUID_ZFUNC, "Z Compare Function"),
        enumeration(CKPGUID_ADDRESSMODE, "Address Mode"),
        enumeration(CKPGUID_WRAPMODE, "Wrap Mode"),
        enumeration(CKPGUID_3DSPRITEMODE, "3DSprite Mode"),
        enumeration(CKPGUID_FOGMODE, "Fog Mode"),
        enumeration(CKPGUID_LIGHTTYPE, "Light Type"),
        enumeration(CKPGUID_COMPOPERATOR, "Comparison Operator"),
        enumeration(CKPGUID_BINARYOPERATOR, "Binary Operator"),
        enumeration(CKPGUID_SETOPERATOR, "Sets Operator"),
        enumeration(CKPGUID_SPRITETEXTALIGNMENT, "Sprite Text Alignment"),
        enumeration(CKPGUID_ARRAYTYPE, "Array Column Type"),
        flags(CKPGUID_FILTER, "Filter"),
        enumeration(CKPGUID_SCENEACTIVITYFLAGS, "Scene Activity Options"),
        enumeration(CKPGUID_SCENERESETFLAGS, "Scene Reset Options"),
        flags(CKPGUID_RENDEROPTIONS, "Render Options"),
    };
    // CK2's classes and the render engine's, in class id order. A render
    // engine class registers its parameter type with the same macro in its
    // Register (Ballanced's RenderEngine, RCK*::Register; its name is its
    // GetClassName); the class ids, parents and GUIDs are the headers'
    // (CKDefines.h, CKEnums.h). Of the render engine's classes only those
    // whose type the oracle traces show (n1-handles.md H8: a row is written
    // from the headers and the macro, and registered once a type line agrees
    // with it field by field) and the two ancestors their DerivedFrom names
    // (Render Object, Sprite) are here; CK's loop also meets the others, so
    // from Kinematic Chain on the type indices are not CK's.
    const ClassType classes[] = {
        {CKCID_OBJECT, CKPGUID_OBJECT, "Basic Object"},
        {CKCID_STATE, CKPGUID_STATE, "State"},
        {CKCID_BEHAVIOR, CKPGUID_BEHAVIOR, "Behavior"},
        {CKCID_SCENE, CKPGUID_SCENE, "Scene"},
        {CKCID_SCENEOBJECT, CKPGUID_SCENEOBJECT, "Scene Object"},
        {CKCID_OBJECTANIMATION, CKPGUID_OBJECTANIMATION, "ObjectAnimation"},
        {CKCID_ANIMATION, CKPGUID_ANIMATION, "Animation"},
        {CKCID_BEOBJECT, CKPGUID_BEOBJECT, "Behavioral Object"},
        {CKCID_SYNCHRO, CKPGUID_SYNCHRO, "Synchronization Object"},
        {CKCID_LEVEL, CKPGUID_LEVEL, "Level"},
        {CKCID_GROUP, CKPGUID_GROUP, "Group"},
        {CKCID_SOUND, CKPGUID_SOUND, "Sound"},
        {CKCID_WAVESOUND, CKPGUID_WAVESOUND, "Wave Sound"},
        {CKCID_MIDISOUND, CKPGUID_MIDISOUND, "Midi Sound"},
        {CKCID_2DENTITY, CKPGUID_2DENTITY, "2dEntity"},
        {CKCID_SPRITE, CKPGUID_SPRITE, "Sprite"},
        {CKCID_SPRITETEXT, CKPGUID_SPRITETEXT, "SpriteText"},
        {CKCID_MATERIAL, CKPGUID_MATERIAL, "Material"},
        {CKCID_TEXTURE, CKPGUID_TEXTURE, "Texture"},
        {CKCID_MESH, CKPGUID_MESH, "Mesh"},
        {CKCID_3DENTITY, CKPGUID_3DENTITY, "3D Entity"},
        {CKCID_CAMERA, CKPGUID_CAMERA, "Camera"},
        {CKCID_LIGHT, CKPGUID_LIGHT, "Light"},
        {CKCID_3DOBJECT, CKPGUID_OBJECT3D, "3D Object"},
        {CKCID_CURVE, CKPGUID_CURVE, "Curve"},
        {CKCID_RENDEROBJECT, CKPGUID_RENDEROBJECT, "Render Object"},
        {CKCID_CRITICALSECTION, CKPGUID_CRITICALSECTION, "Critical Section"},
        {CKCID_DATAARRAY, CKPGUID_DATAARRAY, "Array"},
    };
    const BuiltinType last[] = {
        enumeration(CKPGUID_CLASSID, "Registered Class"),
        enumeration(CKPGUID_PARAMETERTYPE, "Registered Parameter"),
    };

    const auto add = [&types](const BuiltinType& t) {
        value::TypeDesc d;
        d.guid = guid_of(t.guid);
        d.derived_from = guid_of(t.derived_from);
        d.default_size = t.size;
        d.copy = t.copy;
        d.class_id = static_cast<std::uint32_t>(t.cid);
        d.name = t.name;
        d.flags = t.flags;
        types.add_type(std::move(d));
    };
    for (const BuiltinType& t : fixed)
        add(t);
    const program::ClassHierarchy hierarchy;
    for (const ClassType& c : classes)
        add(class_type(c, classes, std::size(classes), hierarchy));
    for (const BuiltinType& t : last)
        add(t);
}

}  // namespace reck2::ck

// ---- The managers

// CKBaseManager.cpp: the name is a copy. The reference's destructor also takes
// the manager out of the context's tables; reCK2's context keeps none.
CKBaseManager::CKBaseManager(CKContext* Context, CKGUID guid, CKSTRING Name)
    : m_ManagerGuid(guid), m_ManagerName(CKStrdup(Name)), m_Context(Context), m_ProcessingTime(0.0f) {}

CKBaseManager::~CKBaseManager() {
    delete[] m_ManagerName;
}

namespace {

const reck2::value::TypeRegistry& registry_of(CKContext* context) {
    return reck2::ck::context_of(*context).vm().types;
}

}  // namespace

// CKParameterManager.cpp's constructor, without RegisterNewManager (the
// context keeps no manager tables) and with the type records made from the
// VM's registry instead of CKInitializeParameterTypes (which add_builtin_types
// follows): one record per type, in index order, as RegisterParameterType
// makes it (Index, Valid), with the string function where types.cpp has one.
// The operations are the context's (Context::add_operation_type and
// add_operation_function, below).
CKParameterManager::CKParameterManager(CKContext* Context)
    : CKBaseManager(Context, PARAMETER_MANAGER_GUID, "Parameter Manager"),
      m_ParameterTypeEnumUpToDate(FALSE),
      m_NbOperations(0),
      m_NbAllocatedOperations(0),
      m_OperationTree(nullptr),
      m_DerivationMasksUpToDate(FALSE),
      m_NbFlagsDefined(0),
      m_Flags(nullptr),
      m_NbStructDefined(0),
      m_Structs(nullptr) {
    const reck2::value::TypeRegistry& types = registry_of(Context);
    for (std::int32_t i = 0; i < types.count(); ++i) {
        const reck2::value::TypeDesc& t = *types.type_at(i);
        auto* d = new CKParameterTypeDesc();
        d->Index = i;
        d->Guid = CKGUID(t.guid.d1, t.guid.d2);
        d->DerivedFrom = CKGUID(t.derived_from.d1, t.derived_from.d2);
        d->TypeName = t.name.c_str();
        d->Valid = TRUE;
        d->DefaultSize = static_cast<int>(t.default_size);
        d->dwFlags = t.flags;
        d->Cid = t.class_id;
        d->StringFunction = reck2::ck::string_function(d->Guid);
        m_RegisteredTypes.PushBack(d);
    }
}

CKParameterManager::~CKParameterManager() {
    for (int i = 0; i < m_RegisteredTypes.Size(); ++i)
        delete m_RegisteredTypes[i];
}

// CKParameterManager.cpp GetParameterTypeDescription: the record, NULL out of
// range or for an unregistered GUID.
CKParameterTypeDesc* CKParameterManager::GetParameterTypeDescription(int type) {
    if (type < 0 || type >= m_RegisteredTypes.Size())
        return nullptr;
    return m_RegisteredTypes[type];
}

CKParameterTypeDesc* CKParameterManager::GetParameterTypeDescription(CKGUID guid) {
    return GetParameterTypeDescription(ParameterGuidToType(guid));
}

// CKParameterManager.cpp ParameterGuidToType: the type index, -1 for none.
CKParameterType CKParameterManager::ParameterGuidToType(CKGUID guid) {
    return registry_of(m_Context).index_of({guid.d1, guid.d2});
}

// CKParameterManager.cpp IsDerivedFrom: equal indices (-1 included), else the
// child's derivation mask, which IsDerivedFromIntern fills by walking
// DerivedFrom (value::TypeRegistry::is_derived_from). An unregistered parent
// with a registered child reads bit -1 of the mask in CK; not derived here.
CKBOOL CKParameterManager::IsDerivedFrom(CKParameterType child, CKParameterType parent) {
    if (child == parent)
        return TRUE;
    const reck2::value::TypeRegistry& types = registry_of(m_Context);
    const reck2::value::TypeDesc* c = types.type_at(child);
    const reck2::value::TypeDesc* p = types.type_at(parent);
    return c && p && types.is_derived_from(c->guid, p->guid) ? TRUE : FALSE;
}

CKBOOL CKParameterManager::IsDerivedFrom(CKGUID guid1, CKGUID parent) {
    return IsDerivedFrom(ParameterGuidToType(guid1), ParameterGuidToType(parent));
}

CKOperationType CKParameterManager::RegisterOperationType(CKGUID OpCode, CKSTRING name) {
    return reck2::ck::context_of(*m_Context).add_operation_type(OpCode, name);
}

CKERROR CKParameterManager::RegisterOperationFunction(CKGUID operation, CKGUID type_paramres, CKGUID type_param1,
                                                      CKGUID type_param2, CK_PARAMETEROPERATION op) {
    return reck2::ck::context_of(*m_Context).add_operation_function(operation, type_paramres, type_param1,
                                                                    type_param2, op);
}

// CKParameterManager.cpp GetOperationFunction: the registry's lookup, the one
// the value module binds with (value::TypeRegistry::find_operation), and the
// CK function of what it finds.
CK_PARAMETEROPERATION CKParameterManager::GetOperationFunction(CKGUID operation, CKGUID type_paramres,
                                                               CKGUID type_param1, CKGUID type_param2) {
    const auto guid = [](CKGUID g) { return reck2::program::Guid{g.d1, g.d2}; };
    const reck2::ck::Context& context = reck2::ck::context_of(*m_Context);
    return context.operation_of(registry_of(m_Context).find_operation(guid(operation), guid(type_paramres),
                                                                      guid(type_param1), guid(type_param2)));
}
