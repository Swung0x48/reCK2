// The kernels of real blocks on the script classes (blocks/kernels.hpp): what happens to a block's address table when
// something it names is edited, deleted or gets another size. That kernels compute what blocks do is the trace
// replay's and tools/block-check's.

#include <memory>
#include <string_view>
#include <vector>

#include "CKAll.h"
#include "../src/classes/access.hpp"
#include "reck2/blocks/kernels.hpp"
#include "reck2/ck/context.hpp"
#include "test.hpp"

void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out);

namespace {

using reck2::blocks::Kernels;

// A script with a Binary Switch, whose condition comes from a parameter of another script.
struct Scene {
    struct Close {
        void operator()(CKContext* c) const { CKCloseContext(c); }
    };
    std::unique_ptr<CKContext, Close> context;
    std::unique_ptr<Kernels> kernels;
    CKBehavior* other = nullptr;
    CKBehavior* block = nullptr;
    CKParameterLocal* condition = nullptr;
    Kernels::Linked* linked = nullptr;

    explicit Scene(bool has_kernels = true) {
        CKContext* c = nullptr;
        CKCreateContext(&c, nullptr, 0, 0);
        context.reset(c);
        std::vector<reck2::blocks::Kernel> all;
        if (has_kernels)
            reck2_all_kernels(all);
        reck2::vm::Vm& vm = reck2::ck::context_of(*c).vm();
        kernels = std::make_unique<Kernels>(vm.module, vm.store.nodes(), all);
        CKBehavior* const script = graph("Script");
        other = graph("Other");
        block = static_cast<CKBehavior*>(c->CreateObject(CKCID_BEHAVIOR));
        block->InitFromGuid(CKGUID(0xeb506901, 0x984afccc));
        script->AddSubBehavior(block);
        condition = local(FALSE);
        block->GetInputParameter(0)->SetDirectSource(condition);
        linked = &kernels->link(block);
    }
    ~Scene() { kernels.reset(); }

    CKBehavior* graph(const char* name) {
        auto* const b = static_cast<CKBehavior*>(context->CreateObject(CKCID_BEHAVIOR, const_cast<char*>(name)));
        b->UseGraph();
        return b;
    }
    CKParameterLocal* local(CKBOOL value) {
        CKParameterLocal* const p = other->CreateLocalParameter(const_cast<char*>("Value"), CKPGUID_BOOL);
        p->SetValue(&value);
        return p;
    }
    // The output a run by the kernel opens; -1: it did not run by it.
    int run() {
        reck2::lean::KernelResult result;
        if (!kernels->run(*linked, result))
            return -1;
        return result.opened == 1 ? 0 : result.opened == 2 ? 1 : -2;
    }
};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("A deleted source, and a later parameter in its place: the table is made again and says there is none",
              [](reck2::test::Suite& t) {
                  Scene s;
                  RECK2_CHECK(t, s.run() == 1 && s.run() == 1 && s.kernels->counts().filled == 1);
                  s.context->DestroyObject(s.condition);
                  s.local(FALSE);  // takes the place of the freed value
                  RECK2_CHECK(t, s.kernels->stale().empty());
                  RECK2_CHECK(t, s.run() == 0 && s.kernels->counts().filled == 2);  // TRUE when nothing is given
                  RECK2_CHECK(t, s.kernels->stale().empty());
              });

    suite.run("Another source, another size, another wire: the next run sees it; a value written in place needs nothing",
              [](reck2::test::Suite& t) {
                  Scene s;
                  RECK2_CHECK(t, s.run() == 1);
                  const CKBOOL yes = TRUE;
                  s.condition->SetValue(&yes);
                  RECK2_CHECK(t, s.run() == 0 && s.kernels->counts().filled == 1);
                  RECK2_CHECK(t, reck2::own::Access::link(*s.block) == s.linked);
                  CKParameterLocal* const no = s.local(FALSE);
                  s.block->GetInputParameter(0)->SetDirectSource(no);
                  RECK2_CHECK(t, !reck2::own::Access::link(*s.block));
                  RECK2_CHECK(t, s.run() == 1 && s.kernels->counts().filled == 2);
                  const CKBOOL wide[2] = {TRUE, TRUE};
                  no->SetValue(wide, sizeof wide);
                  RECK2_CHECK(t, s.kernels->stale().empty() && s.kernels->counts().taken == 2);
                  no->SetValue(&yes, sizeof yes);
                  RECK2_CHECK(t, s.run() == 0 && s.kernels->stale().empty());
              });

    suite.run("A deleted block: its table finds nothing", [](reck2::test::Suite& t) {
        Scene s;
        RECK2_CHECK(t, s.run() == 1);
        s.context->DestroyObject(s.block);
        RECK2_CHECK(t, s.run() == -1 && s.kernels->stale().empty());
    });

    suite.run("A block without a kernel has a table too: the members of its class go by it, and by the wiring without it",
              [](reck2::test::Suite& t) {
                  Scene s(false);
                  const auto reads = [&s] {
                      CKBOOL value = -1;
                      s.block->GetInputParameterValue(0, &value);
                      return value;
                  };
                  RECK2_CHECK(t, !s.kernels->ready(*s.linked) && s.kernels->counts().filled == 1 && reads() == FALSE);
                  const CKBOOL yes = TRUE;
                  s.condition->SetValue(&yes);
                  RECK2_CHECK(t, reads() == TRUE && s.kernels->counts().taken == 0);
                  s.block->GetInputParameter(0)->SetDirectSource(s.local(FALSE));
                  RECK2_CHECK(t, s.kernels->counts().taken == 1 && reads() == FALSE);
                  RECK2_CHECK(t, !s.kernels->ready(*s.linked) && s.kernels->stale().empty() && reads() == FALSE);
                  s.context->DestroyObject(s.block->GetInputParameter(0)->GetDirectSource());
                  RECK2_CHECK(t, s.kernels->counts().taken == 2 && reads() == -1);
              });

    suite.run("A string that grows elsewhere takes no table away: none names its bytes", [](reck2::test::Suite& t) {
        Scene s;
        CKParameterLocal* const text = s.block->CreateLocalParameter(const_cast<char*>("Text"), CKPGUID_STRING);
        RECK2_CHECK(t, s.run() == 1);
        const auto taken = s.kernels->counts().taken;
        const char longer[] = "a good deal longer than what was there, and in another place";
        text->SetValue(longer, sizeof longer);
        RECK2_CHECK(t, s.kernels->counts().taken == taken && s.kernels->stale().empty());
        const auto* const read = static_cast<const char*>(s.block->GetLocalParameterReadDataPtr(0));
        RECK2_CHECK(t, read && std::string_view(read) == longer && s.run() == 1);
    });

    return suite.finish();
}
