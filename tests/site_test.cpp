// The way of printed code from end to end, with real blocks as sites: a script is printed as it stands on the classes
// (blocks/shelf.hpp), compiled apart by the compiler of the build (tools/aot/make.hpp), loaded, and run beside the same
// script on interpreted bodies. The values it leaves are the same bits with every compiler.

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "../src/classes/access.hpp"
#include "../tools/aot/make.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/shelf.hpp"
#include "reck2/lean/native_steps.hpp"
#include "test.hpp"

namespace {

namespace native = reck2::lean::native;
using reck2::own::Access;

const CKGUID BinarySwitch(0xeb506901, 0x984afccc), Test(0x17d66d26, 0x726b7dec), Op(0x2d5d6d01, 0x6a353eb0);
constexpr CKDWORD SubtractFloats[] = {0x67641171, 0x6499077a};
constexpr float FrameTime = 20.0f;

// Every frame, in a child graph: x = x - step; is x greater than the limit? Then a, else, by a switch whose condition only
// the class can read, b. The last child of that graph is a site, and the graph around it has fewer children.
struct Scene {
    struct Close {
        void operator()(CKContext* c) const { CKCloseContext(c); }
    };
    std::unique_ptr<CKContext, Close> context;
    std::unique_ptr<reck2::blocks::GraphRunner> runner;
    CKBehavior* script = nullptr;
    CKParameterOut* x = nullptr;
    CKParameterLocal *ran_a = nullptr, *ran_b = nullptr;  // how often

    Scene() {
        CKContext* c = nullptr;
        CKCreateContext(&c, nullptr, 0, 0);
        context.reset(c);
        runner = reck2::blocks::make_runner(*c, {}, false);
        script = make("Script");
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->CreateInput(const_cast<char*>("In"));

        CKBehavior* const clock = plain(script, "Clock");
        CKBehavior* const sub = make("Sub");
        sub->UseGraph();
        sub->CreateInput(const_cast<char*>("In"));
        script->AddSubBehavior(sub);
        CKBehavior* const op = block(sub, Op);
        CKBehavior* const test = block(sub, Test);
        CKBehavior* const choice = block(sub, BinarySwitch);  // the third: CK's sort puts that one last
        CKBehavior* const a = plain(sub, "a");
        CKBehavior* const b = plain(sub, "b");
        for (CKBehavior* const counts : {a, b})
            counts->CreateLocalParameter(const_cast<char*>("Runs"), CKPGUID_INT);
        ran_a = a->GetLocalParameter(0);
        ran_b = b->GetLocalParameter(0);
        link(script, script->GetInput(0), clock);
        link(script, clock->GetOutput(0), sub);
        link(sub, sub->GetInput(0), op);
        link(sub, op->GetOutput(0), test);
        link(sub, test->GetOutput(0), a);
        link(sub, test->GetOutput(1), choice);
        link(sub, choice->GetOutput(1), b);

        x = op->GetOutputParameter(0);
        const float start = 3.0f;
        x->SetValue(&start);
        op->GetInputParameter(0)->SetDirectSource(x);
        op->GetInputParameter(1)->SetDirectSource(local("step", CKPGUID_FLOAT, 0.1f));
        op->SetLocalParameterValue(1, &SubtractFloats[0]);
        op->SetLocalParameterValue(2, &SubtractFloats[1]);
        op->CallCallbackFunction(CKM_BEHAVIORLOAD);
        constexpr int GreaterThan = 5;
        test->GetInputParameter(0)->SetDirectSource(local("compare", CKPGUID_COMPOPERATOR, GreaterThan));
        test->GetInputParameter(1)->SetDirectSource(x);
        test->GetInputParameter(2)->SetDirectSource(local("limit", CKPGUID_FLOAT, 1.0f));
        CKParameterLocal* const narrow = local("narrow", CKPGUID_BOOL, TRUE);
        const CKWORD no = FALSE;
        narrow->SetValue(&no, sizeof no);  // a size its type does not have
        choice->GetInputParameter(0)->SetDirectSource(narrow);

        runner->prepare();
        script->Activate(TRUE, FALSE);
        script->ActivateInput(0);
    }
    ~Scene() { runner.reset(); }

    void frame() const {
        runner->prepare();
        script->Execute(FrameTime);
    }
    const reck2::lean::Instance<reck2::own::OwnHost>& instance() const { return *runner->driver().instance(node()); }
    reck2::own::Node& node() const { return *engine().scripts.nodes.find(Access::id(script)); }
    reck2::own::Engine& engine() const { return Access::engine(context.get()); }

private:
    CKBehavior* make(const char* name) const {
        return static_cast<CKBehavior*>(context->CreateObject(CKCID_BEHAVIOR, const_cast<char*>(name)));
    }
    CKBehavior* block(CKBehavior* graph, CKGUID guid) const {
        CKBehavior* const b = make("");
        b->InitFromGuid(guid);
        graph->AddSubBehavior(b);
        return b;
    }
    // One without a prototype. With a local parameter it counts there that it ran, without it runs in every frame.
    CKBehavior* plain(CKBehavior* graph, const char* name) const {
        CKBehavior* const b = make(name);
        b->SetFunction([](const CKBehaviorContext& c) -> int {
            c.Behavior->ActivateInput(0, FALSE);
            c.Behavior->ActivateOutput(0);
            if (c.Behavior->GetLocalParameterCount() == 0)
                return CKBR_ACTIVATENEXTFRAME;
            ++*static_cast<int*>(c.Behavior->GetLocalParameterWriteDataPtr(0));
            return CKBR_OK;
        });
        b->CreateInput(const_cast<char*>("In"));
        b->CreateOutput(const_cast<char*>("Out"));
        graph->AddSubBehavior(b);
        return b;
    }
    void link(CKBehavior* graph, CKBehaviorIO* from, CKBehavior* to) const {
        auto* const l = static_cast<CKBehaviorLink*>(context->CreateObject(CKCID_BEHAVIORLINK));
        l->SetInBehaviorIO(from);
        l->SetOutBehaviorIO(to->GetInput(0));
        l->SetInitialActivationDelay(0);
        l->ResetActivationDelay();
        graph->AddSubBehaviorLink(l);
    }
    template <typename T>
    CKParameterLocal* local(const char* name, CKGUID type, T value) const {
        CKParameterLocal* const p = script->CreateLocalParameter(const_cast<char*>(name), type);
        p->SetValue(&value);
        return p;
    }
};

// Runs a module on the script's own block.
class ModuleRun final : native::Host {
public:
    ModuleRun(const Scene& scene, const reck2::blocks::Sites& sites, const native::Module& module)
        : scene_(scene), sites_(sites), module_(module), state_(scene.node().memory.get()) {
        for (const reck2::own::Node* const n : scene.instance().records.behaviors)
            blocks_.push_back(reck2::own::object<CKBehavior>(scene.engine(), n->id));
    }
    void frame() {
        scene_.context->m_BehaviorContext.DeltaTime = FrameTime;
        constexpr std::int32_t Limit = 100;
        module_.run({state_, sites_.refs.data(), blocks_.data(), scene_.context.get(), this, Limit});
    }
    int calls = 0;

private:
    std::uint64_t kernel(std::uint32_t, bool&) override { return 0; }  // the script was compiled without
    bool call(std::uint32_t behavior) override {
        ++calls;
        blocks_[behavior]->Execute(FrameTime);
        return blocks_[behavior]->IsActive() != FALSE;
    }
    bool left(std::uint32_t, std::uint32_t, std::uint64_t, bool) override { return false; }
    bool never_ends(std::uint32_t) override { return false; }

    const Scene& scene_;
    const reck2::blocks::Sites& sites_;
    const native::Module& module_;
    std::byte* state_;
    std::vector<CKBehavior*> blocks_;
};

// Of a value of four bytes.
std::uint32_t bits(CKParameter* p) {
    return *static_cast<const std::uint32_t*>(p->GetReadDataPtr());
}

}  // namespace

constexpr const char* Host = "test-none";

// site_test make FOLDER COMPILER: the script as a module in that folder. site_test FOLDER: the tests, with that module.
int main(int argc, char** argv) {
    Scene printed;
    const reck2::blocks::Sites sites = reck2::blocks::sites_of(printed.instance(), printed.engine());
    const reck2::lean::ModuleNeed need = reck2::blocks::need_of(printed.instance(), sites, Host, "sites");
    if (argc == 4) {
        std::filesystem::remove_all(argv[2]);  // of an earlier build
        const std::string wrong = print_module(argv[2], need, printed.instance(), sites);
        std::cerr << wrong << '\n';
        return wrong.empty() ? reck2::aot::compile_modules(argv[2], argv[3], 1) : 1;
    }
    if (argc != 2) {
        std::cerr << "usage: site_test FOLDER | site_test make FOLDER COMPILER\n";
        return 2;
    }
    reck2::test::Suite suite;

    suite.run("three blocks as sites of a module leave the bits their functions leave, the known ones with every compiler",
              [&](reck2::test::Suite& t) {
                  RECK2_CHECK(t, sites.placement.sites.size() == 3);
                  // What the printer keeps of a graph's last child, a site, does not fit the graph it prints next.
                  const std::vector<reck2::lean::Body>& bodies = printed.instance().compiled->code.bodies;
                  RECK2_CHECK(t, bodies.size() == 2 && sites.placement.site(bodies[1].children.back().behavior));
                  RECK2_CHECK(t, bodies[0].children.size() < bodies[1].children.size());
                  const reck2::blocks::GraphRunner::FindPrinted find = reck2::blocks::shelf({argv[1]}, Host);
                  RECK2_CHECK(t, find);
                  const auto module = find ? find(printed.instance(), sites, "sites", false) : nullptr;
                  RECK2_CHECK(t, module);
                  if (!module)
                      return;
                  RECK2_CHECK(t, find(printed.instance(), sites, "another name", false) == module);
                  RECK2_CHECK(t, !find(printed.instance(), sites, "sites", true));  // no counted one was made

                  const Scene interpreted;
                  ModuleRun run(printed, sites, *module);
                  constexpr int Frames = 40;
                  for (int f = 0; f < Frames; ++f) {
                      interpreted.frame();
                      run.frame();
                      RECK2_CHECK(t, bits(printed.x) == bits(interpreted.x));
                      RECK2_CHECK(t, bits(printed.ran_a) == bits(interpreted.ran_a) && bits(printed.ran_b) == bits(interpreted.ran_b));
                  }
                  RECK2_CHECK(t, bits(printed.ran_a) > 0 && bits(printed.ran_b) > 0 && bits(printed.ran_a) + bits(printed.ran_b) == Frames);
                  RECK2_CHECK(t, run.calls == 2 * Frames);  // the clock, and a or b: the sites are in the module
                  constexpr std::uint32_t After = 0xbf7ffff7;  // 3 - 40 * 0.1 in single precision, step by step
                  RECK2_CHECK(t, bits(printed.x) == After);
              });

    suite.run("what an engine is asked for it prints, once and as the tool does; an engine without a module says so and asks nobody",
              [&](reck2::test::Suite& t) {
                  const std::filesystem::path root = "site_test_printed";
                  std::filesystem::remove_all(root);
                  const auto print = reck2::blocks::printing(root, Host, {});
                  RECK2_CHECK(t, !print(printed.instance(), sites, "sites", false));
                  RECK2_CHECK(t, !print(printed.instance(), sites, "another name", false));
                  const reck2::lean::ModuleFiles made = module_files(argv[1], need), files = module_files(root, need);
                  using reck2::lean::read_text;
                  RECK2_CHECK(t, read_text(files.source) == read_text(made.source) && !read_text(files.source).empty());
                  RECK2_CHECK(t, read_text(files.pending) == read_text(made.manifest));
                  const std::filesystem::directory_iterator all(files.source.parent_path());
                  RECK2_CHECK(t, std::distance(begin(all), end(all)) == 2);
                  RECK2_CHECK(t, !reck2::blocks::shelf({root}, Host));
              });

    return suite.finish();
}
