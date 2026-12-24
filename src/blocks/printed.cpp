#include "printed.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "../classes/access.hpp"
#include "reck2/lean/native_steps.hpp"

namespace reck2::blocks {

namespace {

namespace bf = program::behavior_flags;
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

}  // namespace

// ---- one script

PrintedScript::PrintedScript(Printed& all, Instance& script, Sites sites, std::shared_ptr<const native::Module> module)
    : all_(all), script_(script), sites_(std::move(sites)), module_(std::move(module)),
      state_(script.records.behaviors[0]->memory.get()) {
    for (const own::Node* const n : script_.records.behaviors)
        blocks_.push_back(own::object<CKBehavior>(all_.engine_, n->id));
    for (const Sites::Value& v : sites_.values)
        sizes_.push_back(all_.engine_.scripts.nodes.value(v.parameter)->size);

    // Each only once: a source is read by many blocks.
    std::vector<std::uint32_t> numbers;
    for (const program::Ref entry : sites_.entries)
        numbers.push_back(entry.index);
    std::ranges::sort(numbers);
    const auto rest = std::ranges::unique(numbers);
    numbers.erase(rest.begin(), rest.end());
    for (const std::uint32_t number : numbers)
        all_.users_.emplace(number, this);
}

PrintedScript::~PrintedScript() {
    std::erase_if(all_.users_, [this](const auto& user) { return user.second == this; });
}

bool PrintedScript::run() {
    read_masks();
    bool active = false;
    if (!guarded(module_->run, {state_, sites_.refs.data(), blocks_.data(), &all_.ck_, this, all_.runner_.limit()}, active))
        trap("a site faulted");
    write_masks();
    return active;
}

std::uint64_t PrintedScript::kernel(std::uint32_t behavior, bool& again) {
    lean::KernelResult result;
    const bool done = all_.runner_.driver().native_kernel(behavior, result);
    all_.manager_.m_CurrentBehavior = blocks_[0];
    if (done) {
        again = result.again;
        return result.opened;
    }
    again = call(behavior);
    const own::Node& node = *script_.records.behaviors[behavior];
    std::uint64_t opened = 0;
    for (std::uint32_t i = 0; i < node.record->shape.outputs; ++i)
        opened |= std::uint64_t{std::exchange(node.record->outputs()[i], 0u) != 0} << i;
    return opened;
}

bool PrintedScript::call(std::uint32_t behavior) {
    write_masks();
    all_.runner_.driver().native_call(behavior);
    // An output opened from outside is told of unless its block is the current one (CKBehavior::BeforeOutput), so
    // between the calls it is none of them.
    all_.manager_.m_CurrentBehavior = blocks_[0];
    read_masks();
    return (script_.records.behaviors[behavior]->record->flags & bf::Active) != 0;
}

void PrintedScript::visited(std::uint32_t behavior) {
    all_.runner_.visited(blocks_[behavior]);
}

void PrintedScript::read_masks() {
    const lean::Compiled& code = *script_.compiled;
    const auto flags = [this](std::uint32_t b) { return script_.records.behaviors[b]->record->flags; };
    for (std::uint32_t p = 0; p < code.code.bodies.size(); ++p) {
        const lean::Body& body = code.code.bodies[p];
        auto& graph = native::at<native::Graph>(state_, sites_.placement.graph(p));
        graph = {};
        for (std::size_t i = 0; i < body.children.size(); ++i) {
            graph.active |= std::uint64_t{(flags(body.children[i].behavior) & bf::Active) != 0} << i;
            graph.waiting |= std::uint64_t{(flags(body.children[i].behavior) & bf::WaitsForMessage) != 0} << i;
        }
        for (std::size_t i = 0; i < body.delays.size(); ++i)
            graph.delayed |= std::uint64_t{script_.records.links[body.delays[i].link]->down->waiting != 0} << i;
        for (const std::uint32_t io : body.inputs)
            graph.input |= *script_.records.ios[io]->word != 0;
    }
}

void PrintedScript::write_masks() const {
    const lean::Compiled& code = *script_.compiled;
    for (std::uint32_t p = 0; p < code.code.bodies.size(); ++p) {
        const lean::Body& body = code.code.bodies[p];
        const auto& graph = native::at<native::Graph>(state_, sites_.placement.graph(p));
        for (std::size_t i = 0; i < body.children.size(); ++i) {
            std::uint32_t& flags = script_.records.behaviors[body.children[i].behavior]->record->flags;
            flags = graph.active >> i & 1 ? flags | bf::Active : flags & ~bf::Active;
        }
        for (std::size_t i = 0; i < body.delays.size(); ++i) {
            const std::uint32_t link = body.delays[i].link;
            own::Countdown& down = *script_.records.links[link]->down;
            down.waiting = graph.delayed >> i & 1;
            // Printed code opens a link that waits one turn without a look at its countdown, which bodies leave at 0.
            if (code.source.links[link].delay == 1 && !down.waiting)
                down.left = 0;
        }
    }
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

// ---- where it would have to go on in other code

void PrintedScript::disturbed() {
    trap("somebody else wrote its state or edited it while it ran");
}

bool PrintedScript::left(std::uint32_t, std::uint32_t, std::uint64_t) {
    trap("it was to be left in the middle");
}

void PrintedScript::never_ends(std::uint32_t) {
    trap("the limit on loops is reached");
}

void PrintedScript::trap(const char* what) const {
    constexpr int Trapped = 3;
    const std::uint32_t at = native::at<native::Header>(state_, native::HeaderAt).at;
    std::fprintf(stderr, "reCK2: printed code of the script \"%s\" cannot go on: %s, at block %u \"%s\"\n",
                 name_of(blocks_[0]), what, at, name_of(blocks_[at]));
    std::fflush(stderr);
    std::_Exit(Trapped);
}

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
    if (std::shared_ptr<const native::Module> module = find_(instance, sites, name_of(script), runner_.counted()))
        instance.native = std::make_unique<PrintedScript>(*this, instance, std::move(sites), std::move(module));
}

void Printed::drop_users(program::Ref entry) {
    for (auto user = users_.find(entry.index); user != users_.end(); user = users_.find(entry.index))
        runner_.driver().drop_native(user->second->script());  // and with it all the script's entries here
}

void Printed::moved(std::span<const program::Ref> entries) {
    for (const program::Ref entry : entries) {
        if (engine_.scripts.module.kind(entry) != program::Kind::Param)
            continue;
        std::vector<PrintedScript*> stale;
        const auto [first, last] = users_.equal_range(entry.index);
        for (auto user = first; user != last; ++user)
            if (!user->second->moved({entry.index, entry.generation}))
                stale.push_back(user->second);
        for (PrintedScript* const script : stale)
            runner_.driver().drop_native(script->script());
    }
}

}  // namespace reck2::blocks
