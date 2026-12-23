// How cheap a small graph can get when its blocks stay functions: the graph as
// CK runs it, against C++ written by hand that calls the blocks' kernels in the
// graph's order. Built twice (CMakeLists.txt): as the kernels are, and with the
// optimiser looking across files.

#include <bit>
#include <cstdio>
#include <cstring>

#include "ParameterOperationTypes.h"
#include "cases.hpp"
#include "timing.hpp"

#if defined(_MSC_VER)
#define FRAME __declspec(noinline)
#else
#define FRAME __attribute__((noinline))
#endif

// The kernels, by name.
namespace reck2::blocks::view::unit_Logics_Behaviors_Nop_cpp {
int Nop(const CKBehaviorContext&);
}
namespace reck2::blocks::view::unit_Logics_Behaviors_Test_cpp {
int Test(const CKBehaviorContext&);
}
namespace reck2::blocks::view::unit_Logics_Behaviors_DoOp_cpp {
int DoOpera(const CKBehaviorContext&);
}

namespace block_check {

namespace {

namespace view = reck2::blocks::view;
constexpr view::BlockFunction Nop = view::unit_Logics_Behaviors_Nop_cpp::Nop;
constexpr view::BlockFunction Test = view::unit_Logics_Behaviors_Test_cpp::Test;
constexpr view::BlockFunction Op = view::unit_Logics_Behaviors_DoOp_cpp::DoOpera;

const CKGUID kNop(0x302561c4, 0xd282980);
const CKGUID kTest(0x17d66d26, 0x726b7dec);
const CKGUID kOp(0x2d5d6d01, 0x6a353eb0);

constexpr float kDelta = 1000.0f / 66.0f;

// The values a graph reads; two graphs share them.
struct Values {
    CKParameterLocal* value[4];
};

struct Graph {
    CKBehavior* graph = nullptr;
    view::CKBehavior* block[3] = {};
    std::vector<std::unique_ptr<reck2::blocks::Link>> links;
    CKDWORD* out[2] = {};  // the graph's own output ports
    std::vector<CKParameterOut*> results;
    std::vector<CKDWORD*> ports;
};

class Maker {
public:
    Maker(World& world, const Values& from) : world_(world), from_(from) {
        g_.graph = make("Graph");
        g_.graph->UseGraph();
        world.script()->AddSubBehavior(g_.graph);
        g_.graph->CreateInput(name("In"));
        g_.graph->CreateOutput(name("Out 1"));
        g_.graph->CreateOutput(name("Out 2"));
    }
    int test(CK_COMPOPERATOR how, int a, int b) {
        const int n = add(kTest);
        CKBehavior* t = g_.block[n];
        CKParameterLocal* op = g_.graph->CreateLocalParameter(name("How"), CKPGUID_COMPOPERATOR);
        op->SetValue(&how);
        t->GetInputParameter(0)->SetDirectSource(op);
        for (const int i : {1, 2}) {
            t->GetInputParameter(i)->SetGUID(CKPGUID_FLOAT);
            t->GetInputParameter(i)->SetDirectSource(from_.value[i == 1 ? a : b]);
        }
        return n;
    }
    int nop() { return add(kNop); }
    // a + b; or, computed when it is read, a * b + b.
    int sum(int a, int b, bool computed = false) {
        const int n = add(kOp);
        CKBehavior* o = g_.block[n];
        const CKGUID plus = CKOGUID_ADDITION;
        o->SetLocalParameterValue(1, &plus.d1);
        o->SetLocalParameterValue(2, &plus.d2);
        o->CallCallbackFunction(CKM_BEHAVIORLOAD);
        CKParameter* first = from_.value[a];
        if (computed) {
            CKParameterOperation* times = world_.context()->CreateCKParameterOperation(name("Times"), CKOGUID_MULTIPLICATION,
                                                                                      CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT);
            g_.graph->AddParameterOperation(times);
            times->GetInParameter1()->SetDirectSource(from_.value[a]);
            times->GetInParameter2()->SetDirectSource(from_.value[b]);
            first = times->GetOutParameter();
            g_.results.push_back(times->GetOutParameter());
        }
        o->GetInputParameter(0)->SetDirectSource(first);
        o->GetInputParameter(1)->SetDirectSource(from_.value[b]);
        o->GetOutputParameter(0)->AddDestination(g_.graph->CreateLocalParameter(name("Sum"), CKPGUID_FLOAT), FALSE);
        g_.results.push_back(o->GetOutputParameter(0));
        return n;
    }
    // From an output of block `from` (-1: the graph's input) to block `to`'s
    // input, or for to < 0 to the graph's output -1 - to.
    void link(int from, int output, int to) {
        auto* l = static_cast<CKBehaviorLink*>(world_.context()->CreateObject(CKCID_BEHAVIORLINK));
        l->SetInBehaviorIO(from < 0 ? g_.graph->GetInput(0) : g_.block[from]->GetOutput(output));
        l->SetOutBehaviorIO(to < 0 ? g_.graph->GetOutput(-1 - to) : g_.block[to]->GetInput(0));
        l->SetInitialActivationDelay(0);
        l->ResetActivationDelay();
        g_.graph->AddSubBehaviorLink(l);
    }
    Graph done(bool linked) {
        const auto link = [&](CKBehavior* b) {
            const auto& l = g_.links.emplace_back(reck2::blocks::link_block(b));
            g_.ports.insert(g_.ports.end(), l->ports.begin(), l->ports.end());
            return l.get();
        };
        const reck2::blocks::Link* whole = link(g_.graph);
        g_.out[0] = whole->out_port[0];
        g_.out[1] = whole->out_port[1];
        for (view::CKBehavior* b : g_.block)
            if (b) {
                reck2::blocks::Link* l = link(b);
                if (linked)
                    b->SetBlockLink(l);
            }
        return std::move(g_);
    }

private:
    static CKSTRING name(const char* text) { return const_cast<CKSTRING>(text); }
    CKBehavior* make(const char* what) {
        return static_cast<CKBehavior*>(world_.context()->CreateObject(CKCID_BEHAVIOR, name(what)));
    }
    int add(CKGUID guid) {
        CKBehavior* b = make("Block");
        b->InitFromGuid(guid);
        g_.graph->AddSubBehavior(b);
        b->CallCallbackFunction(CKM_BEHAVIORCREATE);
        g_.block[count_] = static_cast<view::CKBehavior*>(b);
        return count_++;
    }

    World& world_;
    const Values& from_;
    Graph g_;
    int count_ = 0;
};

// The frames written by hand: what a compiler that knows the wiring would
// write down, each block one call. The guard is around the frame.
using Result = reck2::lean::KernelResult;

FRAME void chain(const Graph& g) {
    Result r;
    g.block[0]->Call<Test>(r);
    if (r.opened & 1) {
        g.block[1]->Call<Nop>(r);
        g.block[2]->Call<Op>(r);
        *g.out[0] |= CK_BEHAVIORIO_ACTIVE;
    } else if (r.opened & 2) {
        *g.out[1] |= CK_BEHAVIORIO_ACTIVE;
    }
}

FRAME void shared(const Graph& g) {
    Result r;
    g.block[0]->Call<Test>(r);
    if (r.opened & 1)
        g.block[1]->Call<Test>(r);
    if (r.opened & 1)
        *g.out[0] |= CK_BEHAVIORIO_ACTIVE;
    else if (r.opened & 2)
        *g.out[1] |= CK_BEHAVIORIO_ACTIVE;
}

FRAME void branch(const Graph& g) {
    Result r;
    g.block[0]->Call<Test>(r);
    if (r.opened & 1) {
        g.block[1]->Call<Op>(r);
        *g.out[0] |= CK_BEHAVIORIO_ACTIVE;
    } else if (r.opened & 2) {
        g.block[2]->Call<Nop>(r);
        *g.out[1] |= CK_BEHAVIORIO_ACTIVE;
    }
}

FRAME void guarded(void (*frame)(const Graph&), const Graph& g) {
#if defined(_MSC_VER)
    __try {
        frame(g);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::abort();
    }
#else
    frame(g);
#endif
}

const struct {
    const char* what;
    void (*frame)(const Graph&);
    void (*make)(Maker&);
} kGraphs[] = {
    {"Test, Nop, Op", chain, [](Maker& m) {
         m.test(CKGREATER, 0, 1), m.nop(), m.sum(2, 3);
         m.link(-1, 0, 0), m.link(0, 0, 1), m.link(0, 1, -2), m.link(1, 0, 2), m.link(2, 0, -1);
     }},
    {"two Tests of one value", shared, [](Maker& m) {
         m.test(CKGREATER, 0, 1), m.test(CKLESSER, 0, 2);
         m.link(-1, 0, 0), m.link(0, 0, 1), m.link(0, 1, -2), m.link(1, 0, -1), m.link(1, 1, -2);
     }},
    {"a branch, an operation on one side", branch, [](Maker& m) {
         m.test(CKGREATER, 0, 1), m.sum(2, 3, true), m.nop();
         m.link(-1, 0, 0), m.link(0, 0, 1), m.link(0, 1, 2), m.link(1, 0, -1), m.link(2, 0, -2);
     }},
};

// Everything an execution may have changed: results, ports, flags.
void observe(const Graph& g, std::string& out) {
    const auto add = [&](const void* p, std::size_t n) { out.append(static_cast<const char*>(p), n); };
    out.clear();
    for (CKParameterOut* p : g.results) {
        add(p->GetReadDataPtr(FALSE), 4);
        for (int i = 0; i < p->GetDestinationCount(); ++i)
            add(p->GetDestination(i)->GetReadDataPtr(FALSE), 4);
    }
    for (const CKDWORD* port : g.ports)
        add(port, sizeof *port);
    for (view::CKBehavior* b : g.block)
        if (b) {
            const CKDWORD flags = b->GetFlags();
            add(&flags, sizeof flags);
        }
}

}  // namespace

// Prints, per graph, whether both sides left the same after `rounds`
// executions, and nanoseconds an execution, by the side that is taken.
int floor_of_graphs(int render_engine, int rounds) {
    hold_one_core();
    int failed = 0;
    std::printf("graph\tsame\texecutions\tfirst side taken\ttaken\tCK\tby hand\n");
    for (const auto& what : kGraphs) {
        World world(render_engine);
        Random random(11);
        world.build(kNop, nullptr, true, random);
        Values values;
        for (CKParameterLocal*& v : values.value)
            v = world.script()->CreateLocalParameter(const_cast<CKSTRING>("Value"), CKPGUID_FLOAT);
        const auto graph = [&](bool linked) {
            Maker maker(world, values);
            what.make(maker);
            return maker.done(linked);
        };
        const Graph ck = graph(false), hand = graph(true);
        CKBehaviorManager* const manager = world.context()->GetBehaviorManager();
        const auto set = [&](const float (&v)[4]) {
            for (int i = 0; i < 4; ++i)
                values.value[i]->SetValue(&v[i], sizeof v[i]);
        };
        // As the frame before left it.
        const auto prepare = [&](const Graph& g) {
            for (CKDWORD* out : g.out)
                *out &= ~static_cast<CKDWORD>(CK_BEHAVIORIO_ACTIVE);
            for (view::CKBehavior* b : g.block)
                if (b)
                    b->ModifyFlags(0, CKBEHAVIOR_EXECUTEDLASTFRAME);
            g.graph->ModifyFlags(CKBEHAVIOR_ACTIVE, CKBEHAVIOR_EXECUTEDLASTFRAME);
            g.graph->ActivateInput(0, &g == &ck);
            manager->m_Behaviors.Resize(0);
        };
        int same = 0, first = 0;
        std::string a, b;
        for (int i = 0; i < rounds; ++i) {
            float v[4];
            for (float& f : v)
                f = random.number(true);
            if (random.chance(50))
                v[random.below(2)] = v[2];
            set(v);
            prepare(ck);
            ck.graph->Execute(kDelta);
            prepare(hand);
            guarded(what.frame, hand);
            for (const Graph* g : {&ck, &hand})  // what the calls owe CK; the graph would pay it once a frame
                for (view::CKBehavior* block : g->block)
                    if (block)
                        block->ModifyFlags(0, CKBEHAVIOR_EXECUTEDLASTFRAME);
            observe(ck, a);
            observe(hand, b);
            same += a == b;
            first += *ck.out[0] & CK_BEHAVIORIO_ACTIVE ? 1 : 0;
        }
        failed += same != rounds;
        for (const bool side : {true, false}) {
            // New numbers every time, the same side taken.
            float inputs[64][4];
            for (auto& v : inputs) {
                const float base = 1.0f + static_cast<float>(random.below(1000));
                v[0] = side ? base + 1.0f : base - 1.0f;
                v[1] = base;
                v[2] = base + 2.0f;
                v[3] = static_cast<float>(random.below(1000));
            }
            unsigned turn = 0;
            const auto ready = [&](const Graph& g) { set(inputs[turn++ % 64]), prepare(g); };
            const auto ns = nanoseconds([&] { ready(ck); }, [&] { ready(ck); ck.graph->Execute(kDelta); },
                                        [&] { ready(hand); }, [&] { ready(hand); guarded(what.frame, hand); });
            std::printf("%s\t%s\t%d\t%d\t%s\t%.1f\t%.1f\n", what.what, same == rounds ? "same" : "DIFFERENT", rounds, first,
                        side ? "first" : "second", ns[1] - ns[0], ns[3] - ns[2]);
        }
        for (view::CKBehavior* block : hand.block)
            if (block)
                block->SetBlockLink(nullptr);
    }
    return failed ? 1 : 0;
}

}  // namespace block_check
