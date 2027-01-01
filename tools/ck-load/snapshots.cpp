#include <algorithm>
#include <chrono>
#include <map>

#include "../../src/classes/access.hpp"
#include "dump.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/own/engine_snapshot.hpp"

namespace ck_load {
namespace {

// The median of many, in microseconds.
template <typename F>
double time_of(const F& f) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times(501);
    for (double& t : times) {
        const Clock::time_point start = Clock::now();
        f();
        t = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    std::ranges::nth_element(times, times.begin() + 250);
    return times[250];
}

void change_all(reck2::own::Scripts& scripts) {
    const reck2::program::Module& m = scripts.module;
    reck2::own::Nodes& nodes = scripts.nodes;
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const reck2::program::Ref e = m.entry(i);
        if (reck2::own::Node* const n = nodes.kept(m.as_behavior(e)))
            n->bits.set_active(!n->bits.active.on());
        if (reck2::own::Port* const port = nodes.kept(m.as_io(e)))
            port->set(*port->word == 0);
        if (reck2::own::Arc* const arc = nodes.kept(m.as_link(e)))
            arc->wait(arc->down->waiting == 0);
        if (const reck2::own::ParamValue* const v = nodes.value(m.as_param(e)); v && v->kind() != reck2::own::ValueKind::Address) {
            if (v->kind() == reck2::own::ValueKind::Sized)
                nodes.resize(m.as_param(e), v->size + 1);
            std::vector<std::uint8_t> other(v->bytes().begin(), v->bytes().end());
            for (std::uint8_t& byte : other)
                byte ^= 0xFF;
            v->write(other.data());
        }
    }
}

}  // namespace

bool check_snapshots(CKContext& context, std::ostream& out) {
    reck2::own::Scripts& scripts = reck2::own::Access::engine(&context).scripts;
    const auto runner = reck2::blocks::make_runner(context, {}, false);
    runner->prepare();  // the records lie in the scripts' blocks
    reck2::own::EngineSnapshots snapshots(context);
    reck2::own::EngineSnapshot first, now;
    snapshots.take(first);
    change_all(scripts);
    snapshots.take(now);
    const auto say = [&out](const std::optional<std::string>& what) {
        if (what)
            out << "  " << *what << '\n';
        return what.has_value();
    };
    bool good = say(snapshots.compare(first, now)) && !say(snapshots.put_back(first));
    snapshots.take(now);
    good = !say(snapshots.compare(first, now)) && good;
    out << "  addresses that are set, by type and block:\n";
    std::map<std::string, int> kinds;
    for (CKParameter* const p : snapshots.addresses(first)) {
        CKObject* const owner = p->GetOwner();
        const bool block = owner && owner->GetClassID() == CKCID_BEHAVIOR;
        const char* const name = block ? static_cast<CKBehavior*>(owner)->GetPrototypeName() : nullptr;
        ++kinds[context.GetParameterManager()->ParameterGuidToName(p->GetGUID()) + std::string(", ") + text(name)];
    }
    for (const auto& [kind, count] : kinds)
        out << "    " << count << ' ' << kind << '\n';
    out << "  snapshot: " << first.bytes() << " bytes, " << first.scripts.addresses().size() << " addresses\n  take " << time_of([&] { snapshots.take(now); })
        << " us, put back " << time_of([&] { snapshots.put_back(first); }) << ", compare "
        << time_of([&] { snapshots.compare(first, now); });
    const auto a_value_comes = [&] { context.DestroyObject(context.CreateObject(CKCID_PARAMETERLOCAL)); };
    const double comes = time_of(a_value_comes);
    out << "; after a value came and went: take " << time_of([&] { a_value_comes(), snapshots.take(now); }) - comes;
    out << ", put back " << time_of([&] { snapshots.put_back(first); }) << '\n';
    return good;
}

}  // namespace ck_load
