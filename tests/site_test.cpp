// The way of printed code from end to end, with real blocks as sites: a script is printed as it stands on the classes
// (blocks/shelf.hpp), compiled into a library by the compiler of the build (tools/aot/make.hpp), loaded, and run beside the same
// script on interpreted bodies. The values it leaves are the same bits with every compiler.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "../src/blocks/stencil_code.hpp"
#include "../src/classes/access.hpp"
#include "../tools/aot/make.hpp"
#include "reck2/blocks/engine_table.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/shelf.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/own/engine_snapshot.hpp"
#include "script_scene.hpp"
#include "test.hpp"

namespace {

namespace native = reck2::lean::native;
using reck2::own::Access;
using Fallback = reck2::blocks::Shelf::Fallback;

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

    explicit Scene(bool starts = true) {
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

        if (!starts)
            return;
        begin();
        runner->prepare();
    }
    void begin() const {
        script->Activate(TRUE, FALSE);
        script->ActivateInput(0);
    }
    ~Scene() { runner.reset(); }

    void frame() const {
        runner->prepare();
        script->Execute(FrameTime);
    }
    // As CKContext::Process: false, and nothing done, while the host has to choose.
    bool process() const {
        if (!context->GetBehaviorManager()->ScriptsReady())
            return false;
        frame();
        return true;
    }
    std::uint64_t ran(reck2::lean::Way way) const {
        const auto& ran = runner->ran();
        const auto runs = ran.find("Script");
        const auto i = static_cast<std::size_t>(way);
        return runs == ran.end() ? 0 : runs->second.first.by[i] + runs->second.edited.by[i];
    }
    const reck2::lean::Instance<reck2::own::OwnHost>& instance() const { return *runner->driver().instance(node()); }
    reck2::own::Node& node() const { return *engine().scripts.nodes.kept(Access::id(script)); }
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

// Runs printed code on the script's own block.
class CodeRun final : native::Host {
public:
    CodeRun(const Scene& scene, const reck2::blocks::Sites& sites, const native::Code& code)
        : scene_(scene), sites_(sites), code_(code), state_(scene.node().memory.get()), scratch_(scene.instance().compiled->outline.layout.scratch) {
        for (const reck2::own::Node* const n : scene.instance().records.behaviors)
            blocks_.push_back(reck2::own::object<CKBehavior>(scene.engine(), n->id));
    }
    void frame() {
        scene_.context->m_BehaviorContext.DeltaTime = FrameTime;
        constexpr std::int32_t Limit = 100;
        code_.run({state_, sites_.refs.data(), blocks_.data(), scene_.context.get(), this, scratch_.data(), Limit});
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
    const native::Code& code_;
    const std::byte* state_;
    std::vector<std::byte> scratch_;
    std::vector<CKBehavior*> blocks_;
};

// Its script, in the script phase: a, after `delay` turns b, and with b already a again. In between it sleeps.
struct Turns : reck2::test::Phase {
    CKBehaviorLink* wait = nullptr;

    explicit Turns(int delay) : Phase(false) { build(delay); }
    // Another one, that the phase does not run.
    void add(int delay) {
        script = make("Script");
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        script->CreateInput(const_cast<char*>("In"));
        build(delay);
    }
    const reck2::blocks::GraphRunner::Instance& instance() const { return *runner->driver().instance(Access::id(script)); }
    bool sleeps() const { return Access::engine(context.get()).sleepers.asleep(Access::id(script)); }

private:
    void build(int delay) {
        CKBehavior* const a = block("a");
        CKBehavior* const b = block("b");
        link(script->GetInput(0), a->GetInput(0), 0);
        wait = link(a->GetOutput(0), b->GetInput(0), delay);
        link(b->GetOutput(0), a->GetInput(0), 0);
        start();
        runner->prepare();
    }
};
constexpr int LongWait = 5, ShortWait = 3;  // each printed, in a folder of its own beside that of Scene
constexpr const char *LongFolder = "_long", *ShortFolder = "_short";

// Cross a region boundary, then fire the last delay from the last output.
struct Regions : reck2::test::Scene {
    Regions() {
        auto* first = block("a");
        for (int i = 1; i < 128; ++i)
            block("idle");
        auto* last = block("b");
        link(script->GetInput(0), first->GetInput(0), 0);
        link(script->GetInput(0), last->GetInput(0), 0);
        link(first->GetOutput(0), last->GetInput(0), 0);
        for (int i = 0; i <= 64; ++i) {
            if (i)
                last->CreateOutput(const_cast<char*>("out"));
            link(last->GetOutput(i), first->GetInput(0), 2);
        }
        during = [last](CKBehavior* b) {
            if (b == last) {
                b->ActivateOutput(0, FALSE);
                b->ActivateOutput(64);
            }
            return CKBR_OK;
        };
        start();
    }
};

// Of a value of four bytes.
std::uint32_t bits(CKParameter* p) {
    return *static_cast<const std::uint32_t*>(p->GetReadDataPtr());
}

constexpr const char* Needs = "test-none";

// Two tables that are not for this engine, this one and other_engine. Of another format nothing but its number may be read.
constexpr native::Library OtherFormat{native::LibraryFormat - 1, nullptr, nullptr, nullptr, nullptr, nullptr, {}, nullptr};

}  // namespace

RECK2_SCRIPT_LIBRARY(other_engine);
const native::Library reck2_script_library_other_engine{native::LibraryFormat, "another engine", "", Needs, "none", "none", {}, nullptr};

// site_test make FOLDER COMPILER: the script as a library in that folder. site_test FOLDER: the tests, with that library.
int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    Scene printed;
    reck2::blocks::Sites sites = reck2::blocks::sites_of(printed.instance(), printed.engine());
    if (argc == 4) {
        reck2::aot::Making making;
        making.compiler = argv[3];
        std::string wrong;
        const auto print = [&](const std::string& folder, const std::string& name, const auto& script, const reck2::blocks::Sites& its_sites) {
            const reck2::aot::Making::Set set{"site_printed" + folder, argv[2] + folder};
            fs::remove_all(set.printed);  // of an earlier build
            fs::remove_all(set.libraries);
            wrong += print_script(set.printed, reck2::blocks::head_of(Needs, false), name, script, its_sites);
            making.sets.push_back(set);
        };
        print("", "a site", printed.instance(), sites);
        Regions wide;
        wide.runner->prepare();
        const auto& instance = *wide.runner->driver().instance(Access::id(wide.script));
        print("_regions", "Script", instance, reck2::blocks::sites_of(instance, Access::engine(wide.context.get())));
        for (const int delay : {LongWait, ShortWait}) {
            const Turns turns(delay);
            print(delay == LongWait ? LongFolder : ShortFolder, "Script", turns.instance(),
                  reck2::blocks::sites_of(turns.instance(), Access::engine(turns.context.get())));
        }
        std::cerr << wrong << '\n';
        return wrong.empty() ? make_libraries(making) : 1;
    }
    if (argc != 2) {
        std::cerr << "usage: site_test FOLDER | site_test make FOLDER COMPILER\n";
        return 2;
    }
    reck2::test::Suite suite;

    suite.run("One queue spans printed regions, including a leave", [&](reck2::test::Suite& t) {
        enum class Stop { None, Leave, Fault };
        for (const auto stop : {Stop::None, Stop::Leave, Stop::Fault}) {
            Regions scene;
            if (stop == Stop::Leave)
                scene.runner->force_leave_every(1);
            if (stop == Stop::Fault)
                scene.runner->force_fault_every(1);
            reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
            auto& manager = *scene.context->GetBehaviorManager();
            RECK2_CHECK(t, !manager.ScriptsReady() && shelf.missing().size() == 1 && shelf.missing().front().waits);
            shelf.add(argv[1] + std::string("_regions"));
            RECK2_CHECK(t, manager.ScriptsReady() && shelf.missing().empty());
            RECK2_CHECK(t, scene.frame() == "ab");
            RECK2_CHECK(t, scene.frame().empty() && scene.frame() == "ab");
            const auto& ran = scene.runner->ran().at("Script").first;
            RECK2_CHECK(t, ran.by[static_cast<std::size_t>(reck2::lean::Way::Native)] == 3 && ran.left == (stop == Stop::None ? 0u : 2u));
        }
    });

    suite.run("Stitched sections share the queue, including the last output and delay", [](reck2::test::Suite& t) {
        const auto* table = reck2::blocks::indexed::stencil_set();
        if (!table)
            return;
        // Like lean_test, the standalone engine has no sites of the table's engine.
        reck2::blocks::StencilCode compact(*reck2::blocks::stencil_set());
        reck2::blocks::StencilCode stencils(*table, &compact);
        RECK2_CHECK(t, stencils.open(nullptr).empty());
        for (const bool fault : {false, true}) {
            reck2::lean::IndexedProgram program;
            native::Code code{};
            Regions scene;
            if (fault)
                scene.runner->force_fault_every(1);
            scene.runner->use_printed([&](const auto& script, auto& places, const auto&) {
                RECK2_CHECK(t, places.regions && places.placement.sites.empty());
                const auto ops = indexed_operations(*script.compiled, places.placement, stencils, scene.runner->counted(), program);
                std::size_t bytes = 0;
                code.run = stencils.stitch(ops, bytes);
                RECK2_CHECK(t, code.run && bytes);
                places.stitched = &program;
                return code.run ? &code : nullptr;
            });
            RECK2_CHECK(t, scene.frame() == "ab");
            RECK2_CHECK(t, scene.frame().empty() && scene.frame() == "ab");
            const auto& ran = scene.runner->ran().at("Script").first;
            RECK2_CHECK(t, ran.by[static_cast<std::size_t>(reck2::lean::Way::Native)] == 3 && ran.left == (fault ? 2u : 0u));
        }
    });

    suite.run("An empty script runs without a library until an edit gives it work", [](reck2::test::Suite& t) {
        reck2::test::Scene scene;
        reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
        CKBehaviorManager& manager = *scene.context->GetBehaviorManager();
        scene.start();
        RECK2_CHECK(t, manager.ScriptsReady() && shelf.missing().empty());
        RECK2_CHECK(t, scene.frame().empty() && !scene.script->IsActive() && scene.script->IsInputActive(0));
        scene.link(scene.script->GetInput(0), scene.block("a")->GetInput(0), 0);
        scene.start();
        RECK2_CHECK(t, !manager.ScriptsReady() && shelf.missing().size() == 1 && shelf.missing()[0].waits);
        shelf.interpret();
        RECK2_CHECK(t, manager.ScriptsReady() && scene.frame() == "a");
    });

    suite.run("An operation feeding a Test also publishes its result to another reader", [](reck2::test::Suite& t) {
        for (const Fallback mode : {Fallback::Interpret, Fallback::Stitch}) {
            Scene scene(false);
            CKParameterLocal* const copy = scene.script->CreateLocalParameter(const_cast<char*>("copy"), CKPGUID_FLOAT);
            RECK2_CHECK(t, scene.x->AddDestination(copy) == CK_OK);
            reck2::blocks::Shelf shelf(*scene.runner, Needs, mode);
            scene.begin();
            for (int i = 0; i < 40; ++i) {
                scene.frame();
                RECK2_CHECK(t, bits(scene.x) == bits(copy));
                RECK2_CHECK(t, bits(scene.ran_a) + bits(scene.ran_b) == static_cast<unsigned>(i + 1));
            }
            RECK2_CHECK(t, bits(scene.ran_a) && bits(scene.ran_b));
        }
    });

    suite.run("three blocks as sites of a library's script leave the bits their functions leave, the known ones with every compiler",
              [&](reck2::test::Suite& t) {
                  RECK2_CHECK(t, sites.placement.sites.size() == 3);
                  // What the printer keeps of a graph's last child, a site, does not fit the graph it prints next.
                  const std::vector<reck2::lean::Body>& bodies = printed.instance().compiled->code().bodies;
                  RECK2_CHECK(t, bodies.size() == 2 && sites.placement.site(bodies[1].children.back().behavior));
                  RECK2_CHECK(t, bodies[0].children.size() < bodies[1].children.size());
                  reck2::blocks::Shelf shelf(*printed.runner, Needs, Fallback::Interpret);
                  shelf.add(argv[1]);
                  RECK2_CHECK(t, shelf.libraries().size() == 1 && shelf.libraries()[0].refused.empty() && shelf.libraries()[0].scripts == 1);
                  const native::Code* const code = shelf.find(printed.instance(), sites, "a site");
                  RECK2_CHECK(t, code);
                  if (!code)
                      return;
                  RECK2_CHECK(t, shelf.find(printed.instance(), sites, "another name") == code && shelf.missing().empty());

                  const Scene interpreted;
                  CodeRun run(printed, sites, *code);
                  constexpr int Frames = 40;
                  for (int f = 0; f < Frames; ++f) {
                      interpreted.frame();
                      run.frame();
                      RECK2_CHECK(t, bits(printed.x) == bits(interpreted.x));
                      RECK2_CHECK(t, bits(printed.ran_a) == bits(interpreted.ran_a) && bits(printed.ran_b) == bits(interpreted.ran_b));
                  }
                  RECK2_CHECK(t, bits(printed.ran_a) > 0 && bits(printed.ran_b) > 0 && bits(printed.ran_a) + bits(printed.ran_b) == Frames);
                  RECK2_CHECK(t, run.calls == 2 * Frames);  // the clock, and a or b: the sites are in the code
                  constexpr std::uint32_t After = 0xbf7ffff7;  // 3 - 40 * 0.1 in single precision, step by step
                  RECK2_CHECK(t, bits(printed.x) == After);
              });

    suite.run("a table that is linked into the program is taken by the same call, and its script found by its structure",
              [&](reck2::test::Suite& t) {
                  const std::vector<std::uint32_t> key = reck2::lean::key_of(*printed.instance().compiled, sites.placement);
                  const native::Code code{key, [](const native::Frame&) { return false; }, [] {}};
                  const native::Row rows[] = {{"linked", &code}};
                  const reck2::lean::Head head = reck2::blocks::head_of(Needs, false);
                  const native::Library linked{native::LibraryFormat, head.engine.c_str(), head.options.c_str(), Needs, "none", "none", rows,
                                               [](const native::Library&, const void*) {}};
                  reck2::blocks::Shelf shelf(*printed.runner, Needs, Fallback::Interpret);
                  shelf.add(linked, "linked");
                  RECK2_CHECK(t, shelf.libraries().size() == 1 && shelf.libraries()[0].refused.empty() && shelf.libraries()[0].scripts == 1);
                  RECK2_CHECK(t, shelf.find(printed.instance(), sites, "Script") == &code);
              });

    suite.run("a table of stencils that a host hands over is looked at like the built-in one; it is refused with the reason, and the "
              "built-in one is asked",
              [&](reck2::test::Suite& t) {
                  const auto why = [&](const reck2::blocks::StencilSet* stencils) {
                      reck2::blocks::Shelf shelf(*printed.runner, Needs, Fallback::Stitch, stencils);
                      RECK2_CHECK(t, !shelf.find(printed.instance(), sites, "a site") && shelf.missing().size() == 1);
                      const std::string own = reck2::blocks::Stitcher(reck2::blocks::stencil_set(), false).why_not();
                      RECK2_CHECK(t, !stencils || shelf.missing()[0].not_stitched == own);  // here that one has another engine
                      return stencils ? shelf.stencils_refused() : shelf.missing()[0].not_stitched;
                  };
                  RECK2_CHECK(t, why(nullptr) == "there are no stencils for this system");
                  reck2::blocks::StencilSet table{};
                  table.engine = "another one";
                  table.fixed = "other steps";
                  RECK2_CHECK(t, why(&table) == "its stencils are those of another engine, another one");
                  const std::string engine = reck2::blocks::engine_name();
                  table.engine = engine.c_str();
                  const std::string options = reck2::blocks::module_options(), others = "-ffast-math " + options.substr(options.find(' ') + 1);
                  table.options = others.c_str();
                  RECK2_CHECK(t, why(&table) == "its stencils were made for other compile options; only theirs: -ffast-math; only this engine's: " +
                                                    options.substr(0, options.find(' ')));
                  table.options = options.c_str();
                  RECK2_CHECK(t, why(&table) == "its stencils are older than its steps");
                  table.features = "sse3x";  // as of a processor that is still to come: every one here is without it
                  RECK2_CHECK(t, why(&table) == "its stencils need what this processor does not have: sse3x");
              });

    suite.run("engines of one head share what is stitched, for as long as one of them is there", [](reck2::test::Suite& t) {
        using reck2::blocks::Stitcher;
        const auto of = [](const char* needs) { return Stitcher::shared(nullptr, reck2::blocks::head_of(needs, false), false); };
        auto first = of("nothing");
        const std::weak_ptr<Stitcher> gone = first;
        RECK2_CHECK(t, of("nothing") == first && of("random") != first);
        first.reset();
        RECK2_CHECK(t, gone.expired());
    });

    suite.run("what stencils need of the processor is looked for among what it is said to have", [](reck2::test::Suite& t) {
        using reck2::blocks::missing_features;
        constexpr std::uint32_t All = ~std::uint32_t(0);
        RECK2_CHECK(t, missing_features("", 0).empty());
        RECK2_CHECK(t, missing_features("popcnt avx avx2", 0) == "popcnt avx avx2");
        RECK2_CHECK(t, missing_features("popcnt avx avx2", All ^ ISEX_AVX2) == "avx2");
        RECK2_CHECK(t, missing_features("popcnt avx avx2", ISEX_POPCNT | ISEX_AVX | ISEX_AVX2).empty());
        RECK2_CHECK(t, missing_features("avx fma", All) == "fma");  // nobody asks for that one
    });

    suite.run("without a fitting library a host learns why, of the libraries and of the scripts, before one runs; what is "
              "asked for is printed, once",
              [&](reck2::test::Suite& t) {
                  const fs::path prints = "site_test_printed";
                  fs::remove_all(prints);
                  const Scene scene(false);
                  reck2::blocks::Shelf shelf(*scene.runner, "other needs", Fallback::Ask);
                  shelf.add(argv[1]);
                  shelf.add(reck2_script_library_other_engine, "other engine");
                  shelf.add(OtherFormat, "other format");
                  shelf.add("no such folder");
                  shelf.print_to(prints);
                  RECK2_CHECK(t, !scene.process());
                  RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.missing()[0].script == "Script" && shelf.missing()[0].printable);
                  const auto& libraries = shelf.libraries();
                  RECK2_CHECK(t, libraries.size() == 4);
                  if (libraries.size() == 4) {
                      RECK2_CHECK(t, libraries[3].file == "no such folder" && !libraries[3].refused.empty());
                      RECK2_CHECK(t, libraries[0].refused.starts_with("its line needs is another"));
                      RECK2_CHECK(t, libraries[1].file == "other engine" && libraries[1].refused.starts_with("its line engine is another"));
                      RECK2_CHECK(t, libraries[2].scripts == 0 && libraries[2].refused.starts_with("its table has the format 2, here it is 3"));
                  }
                  shelf.find(scene.instance(), sites, "Script");
                  RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.not_printed().empty());
                  const fs::directory_iterator all(prints);
                  RECK2_CHECK(t, std::distance(begin(all), end(all)) == 3);  // the script, the head and the sites
              });

    // Beside a scene that nobody holds up.
    const auto same = [](const Scene& a, const Scene& b) {
        return bits(a.x) == bits(b.x) && bits(a.ran_a) == bits(b.ran_a) && bits(a.ran_b) == bits(b.ran_b);
    };
    constexpr int Frames = 40;
    const auto play = [&](reck2::test::Suite& t, const Scene& scene, const Scene& reference, int frames) {
        for (int f = 0; f < frames; ++f) {
            reference.frame();
            RECK2_CHECK(t, scene.process() && same(scene, reference));
        }
    };

    suite.run("a script without printed code holds the frame up until the host has chosen; it goes on interpreted, or by a "
              "folder that has it, as if nothing had been", [&](reck2::test::Suite& t) {
                  for (const bool interprets : {false, true}) {
                      const Scene scene(false), untouched, reference;
                      reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
                      scene.begin();
                      for (int asks = 0; asks < 3; ++asks) {  // and where the host ends the run, that is all
                          RECK2_CHECK(t, !scene.process() && same(scene, untouched));
                          RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.missing()[0].waits && !shelf.missing()[0].why.empty());
                      }
                      shelf.add("no such folder");
                      RECK2_CHECK(t, !scene.process() && shelf.missing().size() == 1);
                      if (interprets)
                          shelf.interpret();
                      else
                          shelf.add(argv[1]);
                      play(t, scene, reference, Frames);
                      RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == (interprets ? 0 : Frames));
                      RECK2_CHECK(t, shelf.missing().size() == (interprets ? 1u : 0u));
                  }
              });

    suite.run("an edit in the middle of a run that leaves a script without code holds it up; taken back, it runs by its code; "
              "allowed once, that structure is not asked about again", [&](reck2::test::Suite& t) {
                  const Scene scene(false), reference;
                  reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
                  shelf.add(argv[1]);
                  scene.begin();
                  play(t, scene, reference, Frames / 2);
                  CKBehaviorLink* const link = scene.script->GetSubBehaviorLink(1);
                  const auto edit = [&](bool other) { link->SetInitialActivationDelay(other ? 2 : 0); };
                  const auto held = bits(scene.x);
                  edit(true);
                  RECK2_CHECK(t, !scene.process() && bits(scene.x) == held && shelf.missing().size() == 1);
                  edit(false);
                  play(t, scene, reference, 1);
                  RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == Frames / 2 + 1 && shelf.missing().empty());
                  edit(true);
                  RECK2_CHECK(t, !scene.process() && shelf.missing()[0].waits);
                  shelf.interpret();
                  RECK2_CHECK(t, scene.process() && !shelf.missing()[0].waits);
                  edit(false);
                  RECK2_CHECK(t, scene.process());  // in generic code: the link still has the longer delay to count down
                  RECK2_CHECK(t, scene.process() && scene.ran(reck2::lean::Way::Native) == Frames / 2 + 2);
                  edit(true);
                  RECK2_CHECK(t, scene.process());
              });

    suite.run("where nothing can be stitched, as in an engine whose stencils were not made, a script runs interpreted and the host "
              "learns why", [&](reck2::test::Suite& t) {
                  const Scene scene(false), reference;
                  reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
                  scene.begin();
                  RECK2_CHECK(t, !scene.process());
                  shelf.stitch();
                  play(t, scene, reference, Frames);
                  RECK2_CHECK(t, shelf.missing().size() == 1 && !shelf.missing()[0].stitched && !shelf.missing()[0].not_stitched.empty());
                  RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == 0);
              });

    suite.run("a library that comes late is taken by a script that has run interpreted for a while",
              [&](reck2::test::Suite& t) {
                  const Scene scene(false), reference;
                  reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Interpret);
                  scene.begin();
                  play(t, scene, reference, Frames / 2);
                  RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.missing()[0].scripts.size() == 1);
                  shelf.add(argv[1] + std::string(LongFolder));  // of its name, not of its structure
                  play(t, scene, reference, 1);
                  RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == 0 && shelf.missing().size() == 1);
                  shelf.add(argv[1]);
                  play(t, scene, reference, Frames);
                  RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == Frames && shelf.missing().empty());
              });

    suite.run("... as a host does it: it prints those that wait, lets them run, and gives the library between two frames",
              [&](reck2::test::Suite& t) {
                  const fs::path prints = "site_test_waiting";
                  fs::remove_all(prints);
                  const Scene scene(false), reference;
                  reck2::blocks::Shelf shelf(*scene.runner, Needs, Fallback::Ask);
                  scene.begin();
                  RECK2_CHECK(t, !scene.process() && shelf.missing().size() == 1 && shelf.missing()[0].waits);
                  shelf.print_to(prints);
                  RECK2_CHECK(t, !scene.process());  // they are asked for again, and so printed
                  shelf.print_to({});
                  const std::string file = reck2::lean::printed_name("Script") + '-' + reck2::lean::key_digits(shelf.missing()[0].key);
                  RECK2_CHECK(t, fs::exists(prints / (file + ".cpp")));
                  shelf.interpret();
                  play(t, scene, reference, Frames / 2);
                  shelf.add(argv[1]);
                  scene.frame();  // without the question that begins a frame nothing is exchanged
                  reference.frame();
                  RECK2_CHECK(t, same(scene, reference) && scene.ran(reck2::lean::Way::Native) == 0);
                  play(t, scene, reference, Frames);
                  RECK2_CHECK(t, scene.ran(reck2::lean::Way::Native) == Frames && shelf.missing().empty());
              });

    suite.run("... by every script of that structure that is still there", [&](reck2::test::Suite& t) {
        Turns turns(LongWait);
        reck2::blocks::Shelf shelf(*turns.runner, Needs, Fallback::Interpret);
        turns.add(LongWait);
        CKBehavior* const gone = turns.script;
        turns.add(LongWait);
        CKBehavior* const second = turns.script;
        turns.add(LongWait);
        RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.missing()[0].scripts.size() == 3);
        turns.context->DestroyObject(gone);
        shelf.add(argv[1] + std::string(LongFolder));
        RECK2_CHECK(t, turns.context->GetBehaviorManager()->ScriptsReady() && shelf.missing().empty());
        second->Execute(FrameTime);
        turns.script->Execute(FrameTime);
        RECK2_CHECK(t, turns.log == "aa");
        RECK2_CHECK(t, turns.runner->ran().at("Script").first.by[static_cast<std::size_t>(reck2::lean::Way::Native)] == 2);
    });

    // Runs two scripts alike side by side, of which `turns` gets the long wait's library: before frame `late`, in which it
    // sleeps, or `within` its Execute of that frame. In every frame after that one it runs by printed code or sleeps.
    // `before`: what somebody does to each before a frame.
    const auto swap = [&](reck2::test::Suite& t, Turns& turns, reck2::blocks::Shelf& shelf, Turns& reference, int late, bool within,
                          const std::function<void(Turns&, int)>& before) {
        const auto ways = [&] {
            reck2::lean::Ran all;
            if (const auto runs = turns.runner->ran().find("Script"); runs != turns.runner->ran().end())
                for (std::size_t i = 0; i < all.by.size(); ++i)
                    all.by[i] = runs->second.first.by[i] + runs->second.edited.by[i];
            return all.by;
        };
        const auto add = [&] { shelf.add(argv[1] + std::string(LongFolder)); };
        auto expected = ways();
        for (int f = 0; f < late + 3 * LongWait; ++f) {
            before(turns, f);
            before(reference, f);
            if (f == late) {
                RECK2_CHECK(t, shelf.missing().size() == 1 && shelf.missing()[0].scripts == std::vector{Access::id(turns.script)});
                expected = ways();
                if (within) {
                    turns.during = [&](CKBehavior*) {
                        turns.during = nullptr;
                        add();
                        return CKBR_OK;
                    };
                } else {
                    const bool slept = turns.sleeps();
                    add();
                    RECK2_CHECK(t, slept && turns.context->GetBehaviorManager()->ScriptsReady() && turns.sleeps());
                }
            }
            RECK2_CHECK(t, turns.context->GetBehaviorManager()->ScriptsReady());
            const std::string ran = turns.frame();
            RECK2_CHECK(t, ran == reference.frame());
            if (f == late)
                RECK2_CHECK(t, ran.empty() != within && !turns.during);
            if (f <= late)
                continue;
            if (!ran.empty() || !turns.sleeps())  // else it slept through the frame
                ++expected[static_cast<std::size_t>(reck2::lean::Way::Native)];
            RECK2_CHECK(t, ways() == expected);
        }
        RECK2_CHECK(t, shelf.missing().empty() && turns.runner->slept() == reference.runner->slept());
        RECK2_CHECK(t, turns.wait->GetActivationDelay() == reference.wait->GetActivationDelay());
    };
    const auto nothing = [](Turns&, int) {};
    // A script is asked for when it is packed, and Turns has its first pack behind it when the shelf comes.
    const auto ask = [](const Turns& turns) { turns.runner->driver().added(Access::id(turns.script)); };

    suite.run("... by one that sleeps, which sleeps on and wakes in the frame it was to", [&](reck2::test::Suite& t) {
        Turns turns(LongWait), reference(LongWait);
        reck2::blocks::Shelf shelf(*turns.runner, Needs, Fallback::Interpret);
        ask(turns);
        swap(t, turns, shelf, reference, 2, false, nothing);
    });

    suite.run("... by one that is in the middle of an Execute, which ends as it began", [&](reck2::test::Suite& t) {
        Turns turns(LongWait), reference(LongWait);
        reck2::blocks::Shelf shelf(*turns.runner, Needs, Fallback::Interpret);
        ask(turns);
        swap(t, turns, shelf, reference, LongWait, true, nothing);
    });

    suite.run("... by one that was left by printed code, as an edit from inside gave it another structure", [&](reck2::test::Suite& t) {
        Turns turns(ShortWait), reference(ShortWait);
        reck2::blocks::Shelf shelf(*turns.runner, Needs, Fallback::Interpret);
        shelf.add(argv[1] + std::string(ShortFolder));
        ask(turns);
        swap(t, turns, shelf, reference, ShortWait + 2, false, [](Turns& of, int f) {
            if (f == ShortWait)
                of.during = [&of](CKBehavior*) {  // b, before a
                    of.during = nullptr;
                    of.wait->SetInitialActivationDelay(LongWait);
                    return CKBR_OK;
                };
        });
        const auto& [first, edited] = turns.runner->ran().at("Script");
        RECK2_CHECK(t, first.left + edited.left == 1);
    });

    suite.run("a snapshot from before the library came is gone on from by printed code", [&](reck2::test::Suite& t) {
        Turns turns(LongWait);
        reck2::blocks::Shelf shelf(*turns.runner, Needs, Fallback::Interpret);
        ask(turns);
        reck2::own::EngineSnapshots snapshots(*turns.context);
        reck2::own::EngineSnapshot before;
        const auto frames = [&] {
            std::string ran;
            for (int f = 0; f < 3 * LongWait; ++f) {
                RECK2_CHECK(t, turns.context->GetBehaviorManager()->ScriptsReady());
                ran += turns.frame() + '.';
            }
            return ran;
        };
        turns.frame();
        turns.frame();
        snapshots.take(before);
        const std::string interpreted = frames();
        shelf.add(argv[1] + std::string(LongFolder));
        frames();
        RECK2_CHECK(t, !snapshots.put_back(before));
        const auto natives = [&] { return turns.runner->ran().at("Script").first.by[static_cast<std::size_t>(reck2::lean::Way::Native)]; };
        const std::uint64_t earlier = natives();
        RECK2_CHECK(t, frames() == interpreted && natives() > earlier && shelf.missing().empty());
    });

    return suite.finish();
}
