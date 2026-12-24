// The shapes of a chunk that Load still reads and no file of the game has (docs/spec/load-dump.md, section 4): each one
// written by hand and loaded into a new object, which carries the shape's name.

#include <initializer_list>

#include "dump.hpp"

namespace ck_load {
namespace {

const CKGUID kIterator(0x198f0af9, 0x268249f);   // a block whose callback takes every message
const CKGUID kAddition(0x33cc6b49, 0x3589282b);  // an operation
constexpr short kNow = 10;                       // the data version of the game's files

char* writable(const char* s) { return const_cast<char*>(s); }  // what CK's functions take for a name

// What a chunk names besides its own object.
CKParameterIn* input(CKContext& k, const char* name) { return k.CreateCKParameterIn(writable(name), CKPGUID_INT); }
CKParameterOut* output(CKContext& k, const char* name) { return k.CreateCKParameterOut(writable(name), CKPGUID_INT); }
CKParameterLocal* local(CKContext& k, const char* name) { return k.CreateCKParameterLocal(writable(name), CKPGUID_INT); }

using Write = void (*)(CKContext& k, CKStateChunk& c);

CKStateChunk* chunk(CKContext& k, CK_CLASSID cid, short version, Write write) {
    CKStateChunk* c = CreateCKStateChunk(cid, nullptr);
    c->StartWrite();
    c->SetDataVersion(version);
    write(k, *c);
    c->CloseChunk();
    return c;
}

void sub_chunk(CKContext& k, CKStateChunk& c, CK_CLASSID cid, Write write) {
    CKStateChunk* sub = chunk(k, cid, kNow, write);
    c.WriteSubChunk(sub);
    DeleteCKStateChunk(sub);
}

void list(CKStateChunk& c, CKDWORD identifier, std::initializer_list<CKObject*> objects) {
    c.WriteIdentifier(identifier);
    c.StartObjectIDSequence(static_cast<int>(objects.size()));
    for (CKObject* object : objects) c.WriteObjectSequence(object);
}

void value(CKStateChunk& c, CKGUID type, int size, const void* data) {
    c.WriteIdentifier(CK_STATESAVE_PARAMETEROUT_VAL);
    c.WriteGuid(type);
    c.WriteDword(1);  // bytes follow
    c.WriteBuffer(size, const_cast<void*>(data));
}

void number(CKStateChunk& c, int n) { value(c, CKPGUID_INT, sizeof n, &n); }

// The last one: the first has the number 0, which a value nobody read has too.
const char* an_attribute(CKContext& k) {
    CKAttributeManager* attributes = k.GetAttributeManager();
    for (int i = attributes->GetAttributeCount(); i-- > 0;)
        if (attributes->IsAttributeIndexValid(i)) return attributes->GetAttributeNameByType(i);
    return "";
}

struct Shape {
    const char* name;
    CK_CLASSID cid;
    short version;
    bool file;  // Load is told of a file
    Write write;
};

const Shape kShapes[] = {
    {"old link", CKCID_BEHAVIORLINK, 0, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAV_LINK_CURDELAY);
        c.WriteInt(3);
        c.WriteIdentifier(CK_STATESAVE_BEHAV_LINK_IOS);
        c.WriteObject(k.CreateObject(CKCID_BEHAVIORIO, writable("from")));
        c.WriteObject(k.CreateObject(CKCID_BEHAVIORIO, writable("to")));
        c.WriteIdentifier(CK_STATESAVE_BEHAV_LINK_DELAY);
        c.WriteInt(5);
    }},

    {"old input with a source", CKCID_PARAMETERIN, 0, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA);
        c.WriteGuid(CKPGUID_OLDMESSAGE);
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_OWNER);
        c.WriteObject(k.CreateObject(CKCID_BEHAVIOR, writable("owner")));
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_OUTSOURCE);
        c.WriteObject(output(k, "source"));
    }},
    {"old input that shares", CKCID_PARAMETERIN, 0, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA);
        c.WriteGuid(CKPGUID_OLDATTRIBUTE);
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_INSHARED);
        c.WriteObject(input(k, "shared"));
    }},
    // The other implementation loses this source: it keeps source and shared input in one word and clears the latter.
    {"input with a source in one piece", CKCID_PARAMETERIN, 1, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA);
        c.WriteGuid(CKPGUID_OLDTIME);
        c.WriteObject(k.CreateObject(CKCID_BEHAVIOR, writable("owner")));
        c.WriteObject(output(k, "source"));
        c.WriteObject(input(k, "not shared"));
    }},
    {"input that shares in one piece", CKCID_PARAMETERIN, 1, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA);
        c.WriteGuid(CKPGUID_INT);
        c.WriteObject(nullptr);
        c.WriteObject(nullptr);
        c.WriteObject(input(k, "shared"));
    }},
    {"input with a source, version 4", CKCID_PARAMETERIN, 4, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DATASOURCE);
        c.WriteGuid(CKPGUID_INT);
        c.WriteObject(output(k, "passed over"));
        c.WriteObject(output(k, "source"));
    }},
    {"input that shares, version 4", CKCID_PARAMETERIN, 4, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DATASHARED);
        c.WriteGuid(CKPGUID_INT);
        c.WriteObject(input(k, "passed over"));
        c.WriteObject(input(k, "shared"));
    }},

    {"old message", CKCID_PARAMETERLOCAL, 4, true, [](CKContext&, CKStateChunk& c) {
        const char text[] = "a message of an old file";
        value(c, CKPGUID_OLDMESSAGE, sizeof text, text);
    }},
    {"old attribute", CKCID_PARAMETERLOCAL, 4, true, [](CKContext& k, CKStateChunk& c) {
        const std::string text = an_attribute(k);
        value(c, CKPGUID_OLDATTRIBUTE, static_cast<int>(text.size()) + 1, text.c_str());
    }},
    {"old time", CKCID_PARAMETERLOCAL, 4, true, [](CKContext&, CKStateChunk& c) {
        const float time = 1500.0f;
        value(c, CKPGUID_OLDTIME, sizeof time, &time);
    }},
    {"old object", CKCID_PARAMETERLOCAL, 4, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_PARAMETEROUT_VAL);
        c.WriteGuid(CKPGUID_ID);
        c.WriteDword(2);  // an object follows
        c.WriteObject(k.CreateObject(CKCID_GROUP, writable("the value")));
    }},
    {"unknown type", CKCID_PARAMETERLOCAL, kNow, true, [](CKContext&, CKStateChunk& c) {
        const int n = 7;
        value(c, CKGUID(1, 2), sizeof n, &n);
    }},

    {"old operation", CKCID_PARAMETEROPERATION, 0, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_OPERATIONOP);
        c.WriteGuid(kAddition);
        c.WriteIdentifier(CK_STATESAVE_OPERATIONDEFAULTDATA);
        c.WriteObject(k.CreateObject(CKCID_BEHAVIOR, writable("owner")));
        c.WriteIdentifier(CK_STATESAVE_OPERATIONOUTPUT);
        c.WriteObject(output(k, "result"));
        c.WriteIdentifier(CK_STATESAVE_OPERATIONINPUTS);
        c.WriteObject(input(k, "left"));
        c.WriteObject(input(k, "right"));
    }},
    {"operation, version 4", CKCID_PARAMETEROPERATION, 4, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_OPERATIONNEWDATA);
        c.WriteGuid(kAddition);
        c.StartObjectIDSequence(4);
        c.WriteObjectSequence(k.CreateObject(CKCID_BEHAVIOR, writable("passed over")));
        c.WriteObjectSequence(input(k, "left"));
        c.WriteObjectSequence(input(k, "right"));
        c.WriteObjectSequence(output(k, "result"));
    }},
    {"operation without a file", CKCID_PARAMETEROPERATION, kNow, false, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_OPERATIONOP);
        c.WriteGuid(kAddition);
        c.WriteIdentifier(CK_STATESAVE_OPERATIONDEFAULTDATA);
        c.WriteObject(k.CreateObject(CKCID_BEHAVIOR, writable("owner")));
        c.WriteIdentifier(CK_STATESAVE_OPERATIONOUTPUT);
        c.WriteObject(output(k, "result"));
        sub_chunk(k, c, CKCID_PARAMETEROUT, [](CKContext&, CKStateChunk& s) { number(s, 42); });
        const Write source = [](CKContext& at, CKStateChunk& s) {
            s.WriteIdentifier(CK_STATESAVE_PARAMETERIN_DATASOURCE);
            s.WriteGuid(CKPGUID_INT);
            s.WriteObject(output(at, "source"));
        };
        c.WriteIdentifier(CK_STATESAVE_OPERATIONINPUTS);
        c.WriteObject(input(k, "left"));
        sub_chunk(k, c, CKCID_PARAMETERIN, source);
        c.WriteObject(input(k, "right"));
        sub_chunk(k, c, CKCID_PARAMETERIN, source);
    }},

    {"old block", CKCID_BEHAVIOR, 0, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORPROTOGUID);
        c.WriteGuid(kIterator);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORFLAGS);
        c.WriteInt(CKBEHAVIOR_USEFUNCTION | CKBEHAVIOR_TOPMOST | CKBEHAVIOR_TARGETABLE);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORCOMPATIBLECID);
        c.WriteDword(CKCID_DATAARRAY);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORTYPE);
        c.WriteDword(CKBEHAVIORTYPE_BASE);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIOROWNER);
        c.WriteObject(k.CreateObject(CKCID_GROUP, writable("owner")));
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORPRIORITY);
        c.WriteInt(77);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORTARGET);
        c.WriteObject(input(k, "target"));
        list(c, CK_STATESAVE_BEHAVIORINPARAMS, {input(k, "p0"), input(k, "p1")});
        list(c, CK_STATESAVE_BEHAVIORLOCALPARAMS, {local(k, "l0"), local(k, "l1")});
        list(c, CK_STATESAVE_BEHAVIOROUTPARAMS, {output(k, "r0"), output(k, "r1")});
        list(c, CK_STATESAVE_BEHAVIORINPUTS, {k.CreateObject(CKCID_BEHAVIORIO), k.CreateObject(CKCID_BEHAVIORIO)});
        list(c, CK_STATESAVE_BEHAVIOROUTPUTS, {k.CreateObject(CKCID_BEHAVIORIO), k.CreateObject(CKCID_BEHAVIORIO)});
    }},
    {"old graph", CKCID_BEHAVIOR, 0, true, [](CKContext&, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORFLAGS);
        c.WriteInt(CKBEHAVIOR_TOPMOST);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORTYPE);
        c.WriteDword(CKBEHAVIORTYPE_BEHAVIOR);
    }},
    {"block, version 4", CKCID_BEHAVIOR, 4, true, [](CKContext&, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORNEWDATA);
        c.WriteGuid(kIterator);
        c.WriteDword(CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION | CKBEHAVIOR_ACTIVATENEXTFRAME);
        c.WriteDword(CKCID_DATAARRAY);
        c.WriteDword(CKBEHAVIORTYPE_BASE);
        c.WriteInt(5);
        c.WriteObject(nullptr);
        c.WriteDword(0);  // no version: the first one
    }},
    // The operation is in the list of the inner graph too, and PostLoad leaves it to the outer one: what
    // ApplyPatchLoad puts right.
    {"graph, version 4", CKCID_BEHAVIOR, 4, true, [](CKContext& k, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORNEWDATA);
        c.WriteGuid(CKGUID());
        c.WriteDword(CKBEHAVIOR_SCRIPT | CKBEHAVIOR_RESETNEXTFRAME);
        c.WriteDword(CKCID_GROUP);
        c.WriteDword(CKBEHAVIORTYPE_SCRIPT);
        c.WriteInt(6);
        c.WriteObject(k.CreateObject(CKCID_GROUP, writable("owner")));
        c.WriteDword(0);
        auto* inner = static_cast<CKBehavior*>(k.CreateObject(CKCID_BEHAVIOR, writable("inner")));
        auto* later = static_cast<CKBehavior*>(k.CreateObject(CKCID_BEHAVIOR, writable("later")));
        auto* sum = k.CreateObject(CKCID_PARAMETEROPERATION, writable("sum"));
        inner->UseGraph();
        inner->AddParameterOperation(static_cast<CKParameterOperation*>(sum));
        inner->SetPriority(1);
        list(c, CK_STATESAVE_BEHAVIORSUBBEHAV, {later, inner});
        list(c, CK_STATESAVE_BEHAVIORSUBLINKS, {k.CreateObject(CKCID_BEHAVIORLINK), k.CreateObject(CKCID_BEHAVIORLINK)});
        list(c, CK_STATESAVE_BEHAVIOROPERATIONS, {sum, k.CreateObject(CKCID_PARAMETEROPERATION)});
    }},
    // Of this version, but a file never says what ran.
    {"launched graph", CKCID_BEHAVIOR, kNow, true, [](CKContext&, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORNEWDATA);
        c.WriteDword(CKBEHAVIOR_TOPMOST | CKBEHAVIOR_LAUNCHEDONCE);
        c.WriteDword(0);  // no lists
    }},
    // What a reset puts back: the state of a block inside and of two of its values.
    {"behavior without a file", CKCID_BEHAVIOR, kNow, false, [](CKContext& k, CKStateChunk& c) {
        auto* block = static_cast<CKBehavior*>(k.CreateObject(CKCID_BEHAVIOR, writable("block")));
        block->InitFromGuid(kIterator);
        c.WriteIdentifier(CK_STATESAVE_BEHAVIORSUBBEHAV);
        c.WriteInt(1);
        c.WriteObject(block);
        sub_chunk(k, c, CKCID_BEHAVIOR, [](CKContext& at, CKStateChunk& s) {
            s.WriteIdentifier(CK_STATESAVE_BEHAVIORLOCALPARAMS);
            s.WriteInt(2);
            s.WriteObject(local(at, "first"));
            sub_chunk(at, s, CKCID_PARAMETERLOCAL, [](CKContext&, CKStateChunk& v) { number(v, 42); });
            s.WriteObject(local(at, "second"));
            sub_chunk(at, s, CKCID_PARAMETERLOCAL, [](CKContext&, CKStateChunk& v) { number(v, 43); });
        });
    }},

    // Nobody lists it at its start again: no PostLoad comes after such a load.
    {"link without a file", CKCID_BEHAVIORLINK, kNow, false, [](CKContext&, CKStateChunk& c) {
        c.WriteIdentifier(CK_STATESAVE_BEHAV_LINK_CURDELAY);
        c.WriteInt(2);
    }},
    // The other implementation gives up at the type and loses the destination; CK2.dll reads it.
    {"output of an unknown type", CKCID_PARAMETEROUT, kNow, true, [](CKContext& k, CKStateChunk& c) {
        const int n = 7;
        value(c, CKGUID(1, 2), sizeof n, &n);
        c.WriteIdentifier(CK_STATESAVE_PARAMETEROUT_DESTINATIONS);
        c.WriteInt(1);
        c.WriteObject(local(k, "destination"));
    }},
};

// What an object is before it is loaded, for the one shape that needs to be something.
void before(CKContext& k, const Shape& shape, CKObject& object) {
    if (shape.cid != CKCID_BEHAVIORLINK || shape.file) return;
    auto* graph = static_cast<CKBehavior*>(k.CreateObject(CKCID_BEHAVIOR, writable("around")));
    graph->UseGraph();
    auto& link = static_cast<CKBehaviorLink&>(object);
    link.SetInBehaviorIO(graph->CreateInput(writable("from")));
    link.SetOutBehaviorIO(graph->CreateOutput(writable("to")));
    graph->AddSubBehaviorLink(&link);
}

// CKFile's own call, and protected in the other implementation.
struct Open : CKBehavior {
    static void (CKBehavior::*patch())() { return &Open::ApplyPatchLoad; }
};

}  // namespace

void load_old_shapes(CKContext& context, std::ostream& out) {
    const int there = context.m_ObjectManager->GetObjectsCount();
    CKFile* file = context.CreateCKFile();
    const CKObject* reset = nullptr;
    for (const Shape& shape : kShapes) {
        CKStateChunk* c = chunk(context, shape.cid, shape.version, shape.write);
        CKObject* object = context.CreateObject(shape.cid, writable(shape.name));
        before(context, shape, *object);
        const CKERROR error = object->Load(c, shape.file ? file : nullptr);
        if (shape.cid == CKCID_BEHAVIORLINK && !shape.file) reset = object;
        out << "  " << shape.name << ": #" << object->GetID() << ", error " << error << '\n';
        DeleteCKStateChunk(c);
    }
    context.DeleteCKFile(file);

    // As CKFile ends a load; the link is what a reset leaves, which has no such end.
    const int last = context.m_ObjectManager->GetObjectsCount();
    for (int i = there + 1; i <= last; ++i)
        if (CKObject* object = context.GetObject(static_cast<CK_ID>(i)); object && object != reset) object->PostLoad();
    for (int i = there + 1; i <= last; ++i) {
        CKObject* object = context.GetObject(static_cast<CK_ID>(i));
        if (object && object->GetClassID() == CKCID_BEHAVIOR) (static_cast<CKBehavior*>(object)->*Open::patch())();
    }
}

}  // namespace ck_load
