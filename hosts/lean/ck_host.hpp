#pragma once

// Lean code over CK's own objects (docs/spec/lean-code.md section 12), for a
// CK2 built from source with hosts/ck2/0108, 0114 and 0118. Reading, compiling, keeping,
// linking and executing are the library's (include/reck2/lean); this file is
// its second host, next to the state store's: the graph is read from the
// context's behaviours, ports and links, the state is theirs, and whatever the
// scheduler does not spell out is CKBehavior's own code.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "CKAll.h"
#include "CKGraphSteps.h"
#include "CKScriptProfile.h"

#include "reck2/blocks/view.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/driver.hpp"
#include "reck2/lean/source.hpp"

// The host (reader.hpp, executor.hpp and driver.hpp say what one is), and the
// friend that CK2's graph classes name.
struct CKGraphAccess {
    using Behavior = CKBehavior;
    using Io = CKBehaviorIO;
    using Link = CKBehaviorLink;
    using Block = CKBehavior*;
    using Id = CK_ID;

    // The name of the function a block has installed, by which the block's row
    // of the block table lists it (BlockRow::also); null: no row does. Asked
    // about functions that are not their prototype's own.
    using FunctionName = std::function<const char*(Behavior&)>;

    explicit CKGraphAccess(CKContext& context, FunctionName name = {})
        : ck_(context), manager_(*context.GetBehaviorManager()), name_(std::move(name)) {}

    // The graph as it is now. Destroying an object can leave its address in a
    // list or behind a link; what does not live is left out. look_anew():
    // the next question asks CK2 again what lives.
    void look_anew() { living_known_ = false; }
    static bool is_graph(Behavior& b) { return !(b.m_Flags & CKBEHAVIOR_USEFUNCTION) && b.m_GraphData; }
    static std::int32_t priority(Behavior& b) { return b.m_Priority; }
    reck2::lean::Source::Function function(Behavior& b);
    std::vector<Behavior*> children(Behavior& b) { return living<Behavior>(b.m_GraphData->m_SubBehaviors); }
    std::vector<Link*> links(Behavior& b) { return living<Link>(b.m_GraphData->m_SubBehaviorLinks); }
    std::vector<Io*> outputs(Behavior& b) { return living<Io>(b.m_OutputArray); }
    std::vector<Link*> links(Io& io) { return living<Link>(io.m_Links); }
    Behavior* owner(Io& io) { return lives(io.m_OwnerBehavior) ? io.m_OwnerBehavior : nullptr; }
    static bool is_input(Io& io) { return io.GetType() == CK_BEHAVIORIO_IN; }
    Io* start(Link& l) { return lives(l.m_InIO) ? l.m_InIO : nullptr; }
    Io* end(Link& l) { return lives(l.m_OutIO) ? l.m_OutIO : nullptr; }
    static std::int16_t delay(Link& l) { return l.m_InitialActivationDelay; }

    // The scheduler's state.
    static CKDWORD flags(Behavior& b) { return b.m_Flags; }
    static void add_flags(Behavior& b, CKDWORD bits) { b.m_Flags |= bits; }
    static void drop_flags(Behavior& b, CKDWORD bits) { b.m_Flags &= ~bits; }
    static bool active(Io& io) { return io.IsActive() != 0; }
    static void set_active(Io& io, bool on) { io.SetActive(on); }
    static void mark(Link& l, CKDWORD bits) { l.m_OldFlags |= bits; }
    static void unmark(Link& l, CKDWORD bits) { l.m_OldFlags &= ~bits; }
    static void queue_link(Behavior& graph, Link& l) { graph.QueueDelayedLink(&l); }
    static void walk_delayed(Behavior& graph) { graph.WalkDelayedLinks(); }
    static bool any_delayed(Behavior& graph) { return !graph.m_GraphData->m_Links.IsEmpty(); }

    static CKDWORD marks(Link& l) { return l.m_OldFlags; }
    static std::int16_t countdown(Link& l) { return l.m_ActivationDelay; }
    void pass_delayed(Link& l) {
        if (!(l.m_OldFlags & CKBL_OLD_IN_DELAYED_LIST))
            ++ck_.m_Stats.BehaviorDelayedLinks;
        l.m_ActivationDelay = 0;
    }
    template <typename F>
    static void each_delayed(Behavior& graph, const F& f) {
        for (CKObject** it = graph.m_GraphData->m_Links.Begin(); it != graph.m_GraphData->m_Links.End(); ++it)
            f(static_cast<Link*>(*it));
    }

    void scanned(Behavior& graph) {
        ck_.m_Stats.BehaviorLinksParsed += graph.m_GraphData->m_SubBehaviorLinks.Size();
    }
    static void clear_stack(Behavior& graph) { graph.ClearIterators(); }
    static bool empty(Behavior& graph) { return graph.m_GraphData->m_BehaviorIteratorIndex == 0; }
    static bool on_top(Behavior& graph, Behavior& b) {
        return graph.m_GraphData->m_BehaviorIterators[graph.m_GraphData->m_BehaviorIteratorIndex - 1] == &b;
    }
    static void pop(Behavior& graph) { --graph.m_GraphData->m_BehaviorIteratorIndex; }
    static void push(Behavior& graph, Behavior& b) {
        graph.m_GraphData->m_BehaviorIterators[graph.m_GraphData->m_BehaviorIteratorIndex++] = &b;
    }
    static void insert(Behavior& graph, Behavior& b, std::int32_t priority) { graph.QueueBehavior(&b, priority); }
    std::vector<Behavior*> queued(Behavior& graph);

    // Execute. Its argument goes nowhere: a block reads the DeltaTime of
    // CKBehaviorContext.
    static Block block(Behavior& b) { return &b; }
    void call(Block b, Behavior& graph) {
        if (CKScriptWatcher* const watcher = b->GetScriptWatcher()) {
            Behavior* const outer = std::exchange(watcher->Calling, b);
            b->Execute(0.0f);
            watcher->Calling = outer;
        } else {
            b->Execute(0.0f);
        }
        manager_.m_CurrentBehavior = &graph;
    }
    // The kernel is there while the block has a link (blocks::Links). Calling
    // stays null: the kernel says nothing of what it does to its own block, and
    // the body does not look at the block again, so whatever is said is news.
    static bool run_kernel(Block b, reck2::lean::KernelResult& result) {
        const CKBEHAVIORFCT kernel = b->m_BlockData->m_Kernel;
        if (!kernel)
            return false;
        auto& block = static_cast<reck2::blocks::view::CKBehavior&>(*b);
        block.Repay(1);
        block.Run(reinterpret_cast<reck2::blocks::view::BlockFunction>(kernel), result);
        return true;
    }
    static void dropped(Behavior& graph) {
        if (CKScriptWatcher* const watcher = graph.GetScriptWatcher())
            watcher->Calling = nullptr;
    }
    static bool enter(Behavior& graph) {
        graph.BeginExecute();
        return true;
    }
    using Timing = std::optional<VxTimeProfiler>;  // none unless CK2 profiles
    Timing timing() { return ck_.m_ProfilingEnabled ? Timing(std::in_place) : std::nullopt; }
    void leave(Behavior& graph, Behavior& parent, Timing& timing);
    std::int32_t limit() { return manager_.GetBehaviorMaxIteration(); }
    static void loop_limit_hit(Behavior& graph) { graph.WarnInfiniteLoop(); }
    // What CheckBehaviorActivity ends with, once ACTIVE is decided.
    static void ended(Behavior& graph) {
        if (!(graph.m_Flags & CKBEHAVIOR_ACTIVE))
            graph.SleepInScene();
    }

    static Id id(Behavior& b) { return b.GetID(); }
    Behavior* find(Id id) { return CKBehavior::Cast(ck_.GetObject(id)); }
    static std::size_t slot(Behavior& b) { return b.GetID(); }
    bool lives(Behavior& b) { return lives(&b); }
    void made(std::chrono::nanoseconds time) {
        if (CKScriptProfile* const profile = ck_.GetScriptProfile())
            profile->Compiled(std::chrono::duration<double, std::milli>(time).count());
    }

    // CK2 tells it what somebody does to the behaviours of one instance.
    class Watch final : public CKScriptWatcher {
    public:
        Watch(reck2::lean::Driver<CKGraphAccess>& driver, reck2::lean::Instance<CKGraphAccess>& instance)
            : driver_(driver), instance_(instance) {}
        void Moved() override;
        void Read() override;

    private:
        reck2::lean::Driver<CKGraphAccess>& driver_;
        reck2::lean::Instance<CKGraphAccess>& instance_;
    };
    static void watch(Behavior& b, Watch& watch) { b.SetScriptWatcher(&watch); }
    static void unwatch(Behavior& b, const Watch& watch) {
        if (b.GetScriptWatcher() == &watch)
            b.SetScriptWatcher(nullptr);
    }

private:
    // The address of a dead one may be an object of another class by now.
    template <typename T>
    bool lives(T* object) {
        return object && is_living(object) && T::Cast(object);
    }
    bool is_living(const void* object);
    void read_living();
    // Where an address is in living_, or the free place it would take.
    std::size_t place_of(const void* object) const;
    template <typename T, typename List>
    std::vector<T*> living(List& list) {
        std::vector<T*> out;
        for (CKObject** it = list.Begin(); it != list.End(); ++it)
            if (T* const object = static_cast<T*>(*it); lives(object))
                out.push_back(object);
        return out;
    }

    CKContext& ck_;
    CKBehaviorManager& manager_;
    // The behaviours, ports and links there are: a hash table of their addresses,
    // a power of two and at most half full; null: free. An edit in a script throws
    // it away, which has to cost nothing.
    std::vector<const void*> living_;
    bool living_known_ = false;
    FunctionName name_;
    std::vector<CKBEHAVIORFCT> functions_;  // that nobody names; the number is the place + 1
};

namespace reck2::lean {

// Runs every graph of one context on lean code from its construction to its
// destruction. The cache is its own: two contexts share nothing. Make it before
// anything is loaded; the context outlives it. A context has one listener and
// that is the caller's: it passes every message on to this one too, last.
class CkDriver final : public CKGraphExecutor, public CKScriptListener {
public:
    explicit CkDriver(CKContext& context, CKGraphAccess::FunctionName name = {}, Options options = {});
    CkDriver(const CkDriver&) = delete;
    CkDriver& operator=(const CkDriver&) = delete;
    ~CkDriver();

    int Execute(CKBehavior* graph) override;

    void Prepare() override;
    void Edited(CKObject* what) override;
    void Relocated(CKParameter*) override { ++messages_.relocated; }  // the code holds no address of a value
    void Deleted(CKObject* what) override;
    void Read() override;
    void Restored() override;

    struct Messages {
        std::uint64_t edited = 0, relocated = 0, deleted = 0, restored = 0;  // Moved and Read: Counts
    };
    const Messages& messages() const { return messages_; }
    const Cache& cache() const { return cache_; }
    Driver<CKGraphAccess>& driver() { return driver_; }

private:
    CKContext& ck_;
    CKGraphAccess host_;
    Cache cache_;
    Driver<CKGraphAccess> driver_;
    std::vector<CK_ID> edited_;  // behaviours heard of since the last Prepare(): new scripts are among them
    Messages messages_;
};

}  // namespace reck2::lean
