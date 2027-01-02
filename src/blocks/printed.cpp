#include "printed.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>

#include "../classes/access.hpp"
#include "reck2/lean/native_steps.hpp"
#include "reck2/lean/print_cpp.hpp"
#include "reck2/lean/stencils.hpp"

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
    const lean::ChildAt at = script.compiled->code().parent[behavior];
    return may_be_left_after(script.compiled->source, bodies[at.graph].children[at.child], &site);
}

}  // namespace

// ---- one script

// The plugin only sees the operations of Work. The queues, including those of suspended parents,
// stay in the instance where the interpreter will find them on an interruption or a fault.
class PrintedScript::Indexed final : public native::regions::Work {
    using Index = native::regions::Index;
    using Target = native::regions::Target;

public:
    Indexed(Instance& script, own::OwnHost& host) : script_(script), host_(host) {}

    void bind(native::Frame& frame, const lean::IndexedProgram* program) {
        frame.work = static_cast<Work*>(this);
        if (program) {
            auto& header = native::at<native::Header>(frame.scratch, native::HeaderAt);
            run_.emplace(native::regions::Run{
                {frame, *this, header, program->outputs.data(), program->targets.data(), frame},
                program->children.data(), program->procedures.data()});
            frame.work = &*run_;
        }
    }

    void begin(Index graph) override {
        auto& body = script_.bodies[graph];
        auto& node = record(graph);
        host_.scan(script_, body, node, nullptr, true);
        auto& queue = *body.wide;
        queue.calls = 0;
        queue.first.clear();
        queue.queued.clear();
        queue.stack.clear();
        // Seed the stack in reverse order. With equal priorities its top is the lowest
        // pending ordinal until the first push. Only a push needs a membership set.
        node.active_words([&](Index w) {
            auto bits = node.masks[w].active;
            if (!body.flat)
                queue.queued.put(w, bits);
            while (bits) {
                const auto bit = static_cast<Index>(std::bit_width(bits) - 1);
                queue.stack.push_back(w * own::SparseSet::Width + bit);
                bits ^= std::uint64_t{1} << bit;
            }
        }, true);
    }

    Index pop(Index graph, std::int32_t limit) override {
        auto& q = *script_.bodies[graph].wide;
        if (q.stack.empty())
            return native::regions::Tail;
        if (q.calls > limit)
            return native::regions::Limit;
        ++q.calls;
        calls = &q.calls;
        if (!q.queued.empty()) {
            free_below = 0;
            return q.pop();
        }
        const Index child = q.stack.back();
        q.stack.pop_back();
        free_below = q.stack.empty() ? native::regions::Tail : q.stack.back();
        return child;
    }

    void summarize(Index graph, Index word, bool active) override {
        auto& node = record(graph);
        if (node.record->shape.masks > 1)
            node.index->active.set(word, active);
    }

    bool tail(Index graph) override {
        auto& node = record(graph);
        const auto& body = script_.bodies[graph];
        if (body.index->can_scan) {
            // The link index is in graph order. Its endpoints stay bound until an edit.
            const auto& source = script_.compiled->source;
            const auto& links = source.behaviors[body.procedure->graph].links;
            node.each_delay([&](Index i) {
                auto& arc = *script_.records.links[links[i]];
                arc.set_left(static_cast<std::int16_t>(arc.down->left - 1));
                if (arc.down->left > 0)
                    return;
                arc.set_left(0);
                arc.wait(false);
                const auto to = source.links[links[i]].end;
                if (to != lean::None) {
                    host_.set_on(*script_.records.behaviors[source.ios[to].owner], true);
                    host_.set_active(*script_.records.ios[to], true);
                }
            });
        } else {
            host_.walk_delayed(node);
        }
        const bool active = host_.any_child(node) || host_.any_delayed(node);
        host_.set_on(node, active);
        return active;
    }

    void fire(Index graph, std::span<const Target> targets) override {
        auto& body = script_.bodies[graph];
        for (const Target& t : targets) {
            switch (t.kind) {
            case Target::Want:
                host_.set_active(*script_.records.ios[t.input], true);
                host_.set_on(*body.children[t.number].record, true);
                if (body.wide->queued.empty())
                    for (const Index n : body.wide->stack)
                        body.wide->queued.set(n, true);
                body.wide->want(t.number, body.children, body.flat);
                break;
            case Target::Self:
                host_.set_active(*script_.records.ios[t.number], true);
                break;
            case Target::Delay: {
                auto& arc = *script_.records.links[t.number];
                if (!arc.down->left)
                    arc.set_left(script_.compiled->source.links[t.number].delay);
                if (!arc.down->waiting)
                    arc.wait(true);
                break;
            }
            }
        }
    }

    Index take(Index graph, Index child, Index from) override {
        const auto& body = script_.bodies[graph];
        const auto& node = *body.children[child].record;
        const auto b = body.body->children[child].behavior;
        const auto& outputs = script_.compiled->source.behaviors[b].outputs;
        if (body.index->can_scan && outputs.size() > own::SparseSet::Width) {
            if (node.index->outputs.empty())
                return native::regions::Tail;
            from = node.index->outputs.first();
        }
        for (; from < outputs.size(); ++from) {
            auto& port = *script_.records.ios[outputs[from]];
            if (host_.active(port)) {
                host_.set_active(port, false);
                return from;
            }
        }
        return native::regions::Tail;
    }

private:
    own::Node& record(Index graph) const {
        return *script_.records.behaviors[script_.bodies[graph].procedure->graph];
    }

    Instance& script_;
    own::OwnHost& host_;
    std::optional<native::regions::Run> run_;
};

PrintedScript::PrintedScript(Printed& all, Instance& script, Sites sites, const native::Code& code)
    : NativeCode(script.records.behaviors[0]->memory, script.compiled->outline.layout.scratch), all_(all), root_(script.records.behaviors[0]->id),
      run_(code.run), script_(script), sites_(std::move(sites)) {
    for (const own::Node* const n : script_.records.behaviors) {
        // An edit can make a previously indexed graph compact. Native code writes countdowns directly.
        if (n->index && !sites_.regions)
            n->index->tracks_delays = false;
        blocks_.push_back(own::object<CKBehavior>(all_.engine_, n->id));
    }
    for (const Sites::Value& v : sites_.values)
        sizes_.push_back(all_.engine_.scripts.nodes.value(v.parameter)->size);
    frame_ = {memory.get(), sites_.refs.data(), blocks_.data(), &all_.ck_, this, scratch(), 0};
    if (sites_.regions) {
        indexed_ = std::make_unique<Indexed>(script_, runner().driver().bind_indexed(script_));
        indexed_->bind(frame_, sites_.stitched);
    }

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

native::Header& PrintedScript::header() {
    return native::at<native::Header>(scratch(), native::HeaderAt);
}

bool PrintedScript::run(std::int32_t limit) {
    // Its code writes its records without a word to anybody (native::own_state).
    if (const std::uint64_t now = all_.engine_.scripts.nodes.cleared(); marked_ != now) [[unlikely]] {
        state::mark(memory.get(), script_.compiled->outline.layout.bytes);
        marked_ = now;
    }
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
    own::Node& node = *script_.records.behaviors[behavior];
    std::uint64_t opened = 0;
    for (std::uint32_t i = 0; i < node.record->shape.outputs; ++i)
        if (const std::uint32_t& port = *node.output(i); port != 0) {
            opened |= std::uint64_t{1} << i;
            state::write(&port, 0);
        }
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
    for (auto& buffer : sites_.buffers)
        if (buffer.source.parameter == value) {
            buffer.local.data = now.data();
            buffer.local.size = now.size;
        }
    for (std::size_t i = 0; i < sites_.values.size(); ++i)
        if (sites_.values[i].parameter == value) {
            if (now.size != sizes_[i])
                return false;
            sites_.refs[sites_.values[i].ref] = now.data();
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
    users_.add(number, &script);
    if (number >= used_.size())
        used_.resize(std::max<std::size_t>(number + std::size_t{1}, used_.size() * 2));
    ++used_[number];
}

void Printed::unlist(PrintedScript& script) {
    for (const std::uint32_t number : std::exchange(script.listed_, {})) {
        --used_[number];
        users_.remove(number, &script);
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
    while (PrintedScript* const user = users_.find(entry.index))
        drop(*user);
}

void Printed::moved(std::span<const program::Ref> entries) {
    for (const program::Ref entry : entries) {
        if (!used(entry) || engine_.scripts.module.kind(entry) != program::Kind::Param)
            continue;
        std::vector<PrintedScript*> stale;
        users_.each(entry.index, [&](PrintedScript& user) {
            if (!user.moved({entry.index, entry.generation}))
                stale.push_back(&user);
        });
        for (PrintedScript* const script : stale)
            drop(*script);
    }
}

}  // namespace reck2::blocks
