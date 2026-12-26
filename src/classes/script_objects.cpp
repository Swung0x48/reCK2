#include "reck2/own/script_objects.hpp"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "CKAll.h"
#include "access.hpp"
#include "reck2/codec/binary.hpp"

namespace reck2::own {

using program::Kind;
using program::Ref;

namespace {

constexpr std::uint32_t Magic = 0x4F324B52;  // "RK2O"
constexpr std::uint32_t Format = 1;
constexpr std::uint32_t MostObjects = 1 << 20;  // as CKRuntimeSnapshot::CreateObjects takes

// Calls `visit` with the CK_ID of every entry that has an object.
template <typename Visit>
void each_object(const program::Module& m, Visit visit) {
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const Ref e = m.entry(i);
        switch (m.kind(e).value_or(Kind::Prototype)) {
        case Kind::Behavior: visit(e, m.behavior(m.as_behavior(e))->object_id); break;
        case Kind::Io: visit(e, m.io(m.as_io(e))->object_id); break;
        case Kind::Link: visit(e, m.link(m.as_link(e))->object_id); break;
        case Kind::ParamIn: visit(e, m.param_in(m.as_param_in(e))->object_id); break;
        case Kind::Param: visit(e, m.param(m.as_param(e))->object_id); break;
        case Kind::Operation: visit(e, m.operation(m.as_operation(e))->object_id); break;
        case Kind::Prototype: break;
        }
    }
}

// With what every block runs, for a program that is being made.
template <typename Visit>
void each_kernel(program::Module& m, Visit visit) {
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        if (program::Behavior* const b = m.behavior_mut(m.as_behavior(m.entry(i)))) {
            visit(b->function);
            visit(b->callback);
        }
}

const CKBehaviorPrototype* prototype(const program::Module& m, program::PrototypeId id) {
    const program::Prototype* const p = m.prototype(id);
    return p ? CKGetPrototypeFromGuid(guid(p->guid)) : nullptr;
}

// What the module says a block runs, as the engine's functions.
void bind(const Engine& engine, CKBehavior& block, const program::Behavior& b) {
    const program::Module& m = engine.scripts.module;
    CKBEHAVIORFCT function = reinterpret_cast<CKBEHAVIORFCT>(engine.function(b.function.host));
    CKBEHAVIORCALLBACKFCT callback = reinterpret_cast<CKBEHAVIORCALLBACKFCT>(engine.function(b.callback.host));
    if (const CKBehaviorPrototype* const p = prototype(m, b.function.prototype))
        function = Access::declared(*p).function;
    if (const CKBehaviorPrototype* const p = prototype(m, b.callback.prototype))
        callback = Access::declared(*p).callback;
    const CKBehaviorPrototype* const p = prototype(m, b.binding);
    Access::bind(block, function, callback, p ? Access::declared(*p).callback_mask : 0,
                 p ? Access::declared(*p).callback_arg : nullptr);
}

// As CKParameterOperation::Update finds it, which also names and marks the operation's parameters.
void bind(CKContext& ck, const program::Module& m, CKParameterOperation& operation, const program::Operation& o) {
    const auto type = [](const auto* p) { return p ? guid(p->type) : CKPGUID_NONE; };
    const CKGUID in1 = type(m.param_in(o.in1)), in2 = type(m.param_in(o.in2)), out = type(m.param(o.out));
    CKParameterManager& types = *ck.GetParameterManager();
    if (const CK_PARAMETEROPERATION function = types.GetOperationFunction(guid(o.operation), out, in1, in2))
        return Access::bind(operation, function, false);
    const CK_PARAMETEROPERATION function = types.GetOperationFunction(guid(o.operation), out, in2, in1);
    Access::bind(operation, function, function != nullptr);
}

std::string text(program::Guid g) {
    return std::to_string(g.d1) + "," + std::to_string(g.d2);
}

// Why the program cannot run here; empty: it can.
std::string missing(CKContext& ck, const program::Module& m) {
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const Ref e = m.entry(i);
        if (const program::Prototype* const p = m.prototype({e.index, e.generation});
            p && !CKGetPrototypeFromGuid(guid(p->guid)))
            return "no block " + text(p->guid) + " here";
        const program::Param* const p = m.param(m.as_param(e));
        const program::ParamIn* const in = m.param_in(m.as_param_in(e));
        const program::Guid type = p ? p->type : in ? in->type : program::Guid{};
        if (type != program::Guid{} && !ck.GetParameterManager()->GetParameterTypeDescription(guid(type)))
            return "no parameter type " + text(type) + " here";
    }
    return {};
}

}  // namespace

ScriptObjects::~ScriptObjects() {
    if (!entries_.empty())
        Access::engine(&ck_).file.reset();
}

bool ScriptObjects::refuse(std::string why) {
    refused_ = std::move(why);
    return false;
}

std::vector<std::uint8_t> ScriptObjects::write() {
    refused_.clear();
    const Engine& engine = Access::engine(&ck_);
    const program::Module& m = engine.scripts.module;
    std::vector<bool> used(engine.function_count());
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        if (const program::Behavior* const b = m.behavior(m.as_behavior(m.entry(i))))
            for (const std::uint32_t host : {b->function.host, b->callback.host})
                if (host >= Engine::FirstFunction)
                    used[host - Engine::FirstFunction] = true;
    std::vector<std::uint32_t> words{Magic, Format, engine.function_count()};
    for (std::uint32_t i = 0; i < engine.function_count(); ++i) {
        const program::Name name =
            used[i] ? functions_.name(engine.function(Engine::FirstFunction + i)) : program::Name("");
        if (!name) {
            refuse("a block runs a function nobody has a name for");
            return {};
        }
        words.push_back(static_cast<std::uint32_t>(name->size()));
        const std::size_t at = words.size();
        words.resize(at + (name->size() + sizeof(std::uint32_t) - 1) / sizeof(std::uint32_t));
        for (std::size_t c = 0; c < name->size(); ++c)
            words[at + c / 4] |= std::uint32_t{static_cast<std::uint8_t>((*name)[c])} << (c % 4 * 8);
    }
    const std::optional<std::vector<std::uint32_t>> program = codec::encode(m);
    if (!program) {
        refuse("the program cannot be written now");
        return {};
    }
    words.insert(words.end(), program->begin(), program->end());
    return codec::to_bytes(words);
}

bool ScriptObjects::read(std::span<const std::uint8_t> bytes) {
    refused_.clear();
    Engine& engine = Access::engine(&ck_);
    if (engine.scripts.module.entry_count() != 0 || !entries_.empty())
        return refuse("the context has scripts already");
    const std::optional<std::vector<std::uint32_t>> all = codec::from_bytes(bytes);
    if (!all || all->size() < 3 || (*all)[0] != Magic || (*all)[1] != Format)
        return refuse("not the scripts' structure, or of another format");
    std::span<const std::uint32_t> words = std::span(*all).subspan(2);
    std::vector<Engine::Function> functions(std::min<std::size_t>(words[0], words.size()));
    words = words.subspan(1);
    for (Engine::Function& f : functions) {
        if (words.empty() || (words[0] + std::size_t{3}) / 4 >= words.size())
            return refuse("the bytes end too early");
        std::string name(words[0], '\0');
        for (std::size_t c = 0; c < name.size(); ++c)
            name[c] = static_cast<char>(words[1 + c / 4] >> (c % 4 * 8));
        words = words.subspan(1 + (name.size() + 3) / 4);
        if (name.empty())
            continue;
        f = functions_.function(name);
        if (!f)
            return refuse("no function '" + name + "' here");
    }
    std::optional<program::Module> program = codec::decode(words);
    if (!program)
        return refuse("the bytes are no program");

    std::uint32_t highest = 0;
    std::size_t objects = 0;
    each_object(*program, [&](Ref, std::uint32_t object) {
        highest = std::max(highest, object);
        ++objects;
    });
    if (highest > MostObjects)
        return refuse("a part of the program has the number " + std::to_string(highest));
    std::vector<Ref> entries(highest + std::size_t{1});
    bool good = true;
    each_object(*program, [&](Ref e, std::uint32_t object) {
        good = good && object != 0 && !program->kind(entries[object]);
        entries[object] = e;
    });
    each_kernel(*program, [&](program::Kernel& k) {
        const std::uint32_t i = k.host - Engine::FirstFunction;
        good = good && (k.host == 0 || (i < functions.size() && functions[i]));
    });
    if (!good)
        return refuse("a part of the program without its own object or its function");
    if (std::string why = missing(ck_, *program); !why.empty())
        return refuse(std::move(why));

    // Here the functions may have other numbers. In an engine without any they get the same ones.
    for (const Engine::Function f : functions)
        if (f)
            engine.number(f);
    each_kernel(*program, [&](program::Kernel& k) {
        if (k.host != 0)
            k.host = engine.number(functions[k.host - Engine::FirstFunction]);
    });
    entries_ = std::move(entries);
    objects_ = objects;
    engine.scripts.module.replace(std::move(*program));
    engine.scripts.nodes.level(engine.scripts.module);
    engine.file.emplace(engine.scripts.nodes);
    return true;
}

CKSnapshotObjectMaker ScriptObjects::maker() {
    return {this, [](void* state, CK_ID number, CK_CLASSID cid, const char*, CKBOOL dynamic) {
                return static_cast<ScriptObjects*>(state)->make(number, cid, dynamic != FALSE);
            }};
}

CKObject* ScriptObjects::make(CK_ID number, CK_CLASSID cid, bool dynamic) {
    Engine& engine = Access::engine(&ck_);
    const Ref entry = number < entries_.size() ? entries_[number] : Ref{};
    if (!engine.scripts.module.kind(entry))
        return nullptr;
    engine.adopt(entry);
    CKObject* const object =
        ck_.CreateObject(cid, nullptr, dynamic ? CK_OBJECTCREATION_DYNAMIC : CK_OBJECTCREATION_NONAMECHECK);
    engine.adopt({});
    if (engine.object(entry) != object)
        return object;  // another class than the program's, which complete() tells
    const program::Module& m = engine.scripts.module;
    if (const program::Behavior* const b = m.behavior(m.as_behavior(entry)))
        bind(engine, *static_cast<CKBehavior*>(object), *b);
    else if (const program::Operation* const o = m.operation(m.as_operation(entry)))
        bind(ck_, m, *static_cast<CKParameterOperation*>(object), *o);
    else if (const program::ParamId p = m.as_param(entry)) {
        CKParameter& made = *static_cast<CKParameter*>(object);
        const CKParameterTypeDesc* const type = made.GetParameterType();
        const ValueKind kind = engine.scripts.nodes.value(p)->kind;
        if (kind == ValueKind::Fixed)
            engine.scripts.nodes.resize(p, type->DefaultSize);
        else if (kind == ValueKind::Address && type->CreateDefaultFunction)  // a type with memory of its own relies on having it
            Access::start_value(made);
    }
    return object;
}

bool ScriptObjects::complete() {
    const Engine& engine = Access::engine(&ck_);
    std::size_t all = 0, without = 0;
    each_object(engine.scripts.module, [&](Ref e, std::uint32_t) {
        ++all;
        without += engine.object(e) == nullptr;
    });
    if (without != 0)
        return refuse(std::to_string(without) + " parts of the program have no object");
    return all == objects_ || refuse("the table has script objects that the program does not know");
}

}  // namespace reck2::own
