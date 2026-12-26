#include "printed.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "../classes/access.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/lean/print_cpp.hpp"

namespace reck2::blocks {

namespace {

namespace native = lean::native;

// False: a fault ended it.
bool guarded(native::Function function, const native::Frame& frame, bool& active) {
#if defined(_MSC_VER)
    __try {
        active = function(frame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    active = function(frame);
    return true;
#endif
}

const char* name_of(CKObject* object) {
    return object && object->GetName() ? object->GetName() : "?";
}

// Whether the code looks for a write from outside after this block, which has a site.
bool asked_after(const PrintedScript::Instance& script, std::uint32_t behavior, const lean::SiteShape& site) {
    const std::vector<lean::Body>& bodies = script.compiled->code().bodies;
    const lean::ChildAt at = child_with(bodies, &lean::Body::Child::behavior, behavior);
    return may_be_left_after(script.compiled->source, bodies[at.graph].children[at.child], &site);
}

}  // namespace

// ---- one script

PrintedScript::PrintedScript(Printed& all, Instance& script, Sites sites, const native::Code& code)
    : NativeCode(script.records.behaviors[0]->memory), all_(all), root_(script.records.behaviors[0]->id),
      run_(code.run), script_(script), sites_(std::move(sites)) {
    for (const own::Node* const n : script_.records.behaviors)
        blocks_.push_back(own::object<CKBehavior>(all_.engine_, n->id));
    for (const Sites::Value& v : sites_.values)
        sizes_.push_back(all_.engine_.scripts.nodes.value(v.parameter)->size);
    frame_ = {memory.get(), sites_.refs.data(), blocks_.data(), &all_.ck_, this, 0};

    // Each only once: a source is read by many blocks.
    for (const program::Ref entry : sites_.entries)
        listed_.push_back(entry.index);
    std::ranges::sort(listed_);
    const auto rest = std::ranges::unique(listed_);
    listed_.erase(rest.begin(), rest.end());
    for (const std::uint32_t number : listed_)
        all_.list(number, *this);
}

PrintedScript::~PrintedScript() {
    all_.unlist(*this);
    all_.edited_.emplace(root_.index, root_.generation);
}

GraphRunner& PrintedScript::runner() const {
    return all_.runner_;
}

native::Header& PrintedScript::header() const {
    return native::at<native::Header>(memory.get(), native::HeaderAt);
}

bool PrintedScript::run(std::int32_t limit) {
    bool active = false;
    frame_.limit = limit;
    return guarded(run_, frame_, active) ? active : faulted();
}

std::uint64_t PrintedScript::kernel(std::uint32_t behavior, bool& again) {
    lean::KernelResult result;
    const bool done = runner().driver().native_kernel(behavior, result);
    all_.manager_.m_CurrentBehavior = blocks_[0];
    if (done) {
        again = result.again;
        return result.opened;
    }
    again = PrintedScript::call(behavior);
    if (header().changed != 0)
        return 0;  // who goes on looks at the ports
    const own::Node& node = *script_.records.behaviors[behavior];
    std::uint64_t opened = 0;
    for (std::uint32_t i = 0; i < node.record->shape.outputs; ++i)
        opened |= std::uint64_t{std::exchange(node.record->outputs()[i], 0u) != 0} << i;
    return opened;
}

bool PrintedScript::call(std::uint32_t behavior) {
    runner().driver().native_call(behavior);
    // An output opened from outside is told of unless its block is the current one (CKBehavior::BeforeOutput), so
    // between the calls it is none of them.
    all_.manager_.m_CurrentBehavior = blocks_[0];
    return script_.records.behaviors[behavior]->bits.active.on();
}

void PrintedScript::visited(std::uint32_t behavior) {
    runner().visited(blocks_[behavior]);
}

bool PrintedScript::moved(program::ParamId value) {
    const own::ParamValue& now = *all_.engine_.scripts.nodes.value(value);
    for (std::size_t i = 0; i < sites_.values.size(); ++i)
        if (sites_.values[i].parameter == value) {
            if (now.size != sizes_[i])
                return false;
            sites_.refs[sites_.values[i].ref] = now.data.get();
        }
    return true;
}

// ---- where it goes on in other code

bool PrintedScript::left(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) {
    return runner().driver().native_left(graph, child, opened, again);
}

bool PrintedScript::never_ends(std::uint32_t graph) {
    return runner().driver().native_never_ends(graph);
}

std::uint64_t PrintedScript::take_opened() {
    return sites_.placement.site(header().at) ? std::exchange(header().opened, 0) : 0;
}

// That no write comes where the code does not look is read off the blocks' sources (may_be_left_after). If one does come,
// the code runs on with what it holds and the run is wrong from here on.
std::uint64_t PrintedScript::interrupted() {
    const std::uint32_t at = header().at;
    if (const lean::SiteShape* const site = sites_.placement.site(at); site && !asked_after(script_, at, *site) && !unasked_) {
        unasked_ = true;
        std::fprintf(stderr, "reCK2: WRONG: the printed code of the script \"%s\" does not look for the write that came in its block \"%s\"\n",
                     name_of(blocks_[0]), name_of(blocks_[at]));
    }
    return take_opened();
}

// A fault in a site ends its block as one in an ordinary call does (runner.cpp), and those have a guard of their own.
bool PrintedScript::faulted() {
    const std::uint32_t at = header().at;
    if (CKBehavior* const block = own::object<CKBehavior>(all_.engine_, script_.records.behaviors[at]->id))
        block->ErrorMessage(const_cast<CKSTRING>("Error"), const_cast<CKSTRING>("Execution"));
    return runner().driver().native_faulted(take_opened());
}

namespace {

struct ForcedFault {};

// For tests: a script whose code is left at every n-th place where it asks for that (GraphRunner::force_leave_every), and by
// a fault at every m-th block that is done (force_fault_every).
class LeavingScript final : public PrintedScript {
public:
    struct Every {
        std::uint64_t leave, fault;
    };
    LeavingScript(Printed& all, Instance& script, Sites sites, const native::Code& code, Every every,
                  std::uint64_t& places, std::uint64_t& fault_places)
        : PrintedScript(all, script, std::move(sites), code), every_(every), places_(places), fault_places_(fault_places) {}

#if !defined(_MSC_VER)
    // The guard of PrintedScript::run, where the compiler has none.
    bool run(std::int32_t limit) override {
        try {
            return PrintedScript::run(limit);
        } catch (const ForcedFault&) {
            return faulted();
        }
    }
#endif

private:
    std::uint64_t kernel(std::uint32_t behavior, bool& again) override {
        const std::uint64_t opened = PrintedScript::kernel(behavior, again);
        place();
        return opened;
    }
    bool call(std::uint32_t behavior) override {
        const bool again = PrintedScript::call(behavior);
        if (every_.fault != 0 && !again && header().changed == 0 && ++fault_places_ % every_.fault == 0)
            throw ForcedFault{};
        place();
        return again;
    }
    // Before a site or a graph; only code that counts says so.
    void visited(std::uint32_t behavior) override {
        PrintedScript::visited(behavior);
        if (const lean::SiteShape* const site = sites().placement.site(behavior); site && asked_after(script(), behavior, *site))
            place();
    }
    void place() {
        if (every_.leave != 0 && ++places_ % every_.leave == 0)
            runner().driver().leave_native();
    }

    const Every every_;
    std::uint64_t& places_;
    std::uint64_t& fault_places_;
};

}  // namespace

// ---- those of a context

Printed::Printed(GraphRunner& runner, CKContext& context, own::Engine& engine, GraphRunner::FindPrinted find)
    : runner_(runner), ck_(context), manager_(*context.GetBehaviorManager()), engine_(engine), find_(std::move(find)) {
    engine_.scripts.module.watch(*this);
    engine_.scripts.nodes.follow(*this);
}

Printed::~Printed() {
    engine_.scripts.nodes.unfollow(*this);
    engine_.scripts.module.unwatch(*this);
}

void Printed::give(Instance& instance) {
    const own::Node& root = *instance.records.behaviors[0];
    CKBehavior* const script = own::object<CKBehavior>(engine_, root.id);
    if (!script || engine_.scripts.module.root_of(root.id) != root.id)  // only a script's own state is packed
        return;
    Sites sites = sites_of(instance, engine_);
    if (const native::Code* const code = find_(instance, sites, name_of(script))) {
        if (runner_.leave_every_ == 0 && runner_.fault_every_ == 0)
            instance.native = std::make_unique<PrintedScript>(*this, instance, std::move(sites), *code);
        else
            instance.native = std::make_unique<LeavingScript>(*this, instance, std::move(sites), *code,
                                                              LeavingScript::Every{runner_.leave_every_, runner_.fault_every_},
                                                              runner_.places_, runner_.fault_places_);
        runner_.ran_.try_emplace(name_of(script));
    }
    instance.ran = runner_.ran_of(script);
}

void Printed::list(std::uint32_t number, PrintedScript& script) {
    users_.emplace(number, &script);
    if (number >= used_.size())
        used_.resize(std::max<std::size_t>(number + std::size_t{1}, used_.size() * 2));
    ++used_[number];
}

void Printed::unlist(PrintedScript& script) {
    for (const std::uint32_t number : std::exchange(script.listed_, {})) {
        const auto [first, last] = users_.equal_range(number);
        --used_[number];
        users_.erase(std::find_if(first, last, [&script](const auto& user) { return user.second == &script; }));
    }
}

// It may run just now, and is gone only after that.
void Printed::drop(PrintedScript& script) {
    engine_.sleepers.wake(script.root_);
    unlist(script);
    runner_.driver().drop_native(script.script());
}

void Printed::drop_users(program::Ref entry) {
    if (!used(entry))
        return;
    for (auto user = users_.find(entry.index); user != users_.end(); user = users_.find(entry.index))
        drop(*user->second);
}

void Printed::moved(std::span<const program::Ref> entries) {
    for (const program::Ref entry : entries) {
        if (!used(entry) || engine_.scripts.module.kind(entry) != program::Kind::Param)
            continue;
        std::vector<PrintedScript*> stale;
        const auto [first, last] = users_.equal_range(entry.index);
        for (auto user = first; user != last; ++user)
            if (!user->second->moved({entry.index, entry.generation}))
                stale.push_back(user->second);
        for (PrintedScript* const script : stale)
            drop(*script);
    }
}

}  // namespace reck2::blocks
