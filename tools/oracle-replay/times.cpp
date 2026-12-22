// The time table of a replay (Options::time, docs/impl/n3-compile.md CB):
// the clock's own cost and the table text. The timing sites are in replay.cpp
// (Replayer::replay around the execution, Replayer::timed_call around a block
// call).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "replay.hpp"
#include "replayer.hpp"

namespace reck2::oracle {

namespace {

std::int64_t ns(Replayer::Clock::duration d) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
}

}  // namespace

void Replayer::measure_clock(Times& t) {
    constexpr int Reads = 1000000;
    const Clock::time_point first = Clock::now();
    Clock::time_point last = first;
    Clock::duration step = Clock::duration::max();
    for (int i = 1; i < Reads; ++i) {
        const Clock::time_point now = Clock::now();
        if (now != last)
            step = std::min(step, now - last);
        last = now;
    }
    t.read_ns = static_cast<double>(ns(last - first)) / (Reads - 1);
    t.step_ns = step == Clock::duration::max() ? 0 : ns(step);
}

std::string format_times(const Summary& s) {
    if (!s.times)
        return {};
    using Root = Times::Root;
    std::vector<std::pair<int, const Root*>> rows;
    Root total;
    for (const auto& [n, r] : s.times->roots) {
        rows.emplace_back(n, &r);
        total.executions += r.executions;
        total.calls += r.calls;
        total.total_ns += r.total_ns;
        total.calls_ns += r.calls_ns;
    }
    // By scheduling time, largest first; the root number breaks ties.
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.second->total_ns - a.second->calls_ns > b.second->total_ns - b.second->calls_ns;
    });

    std::string out;
    char buf[256];
    std::snprintf(buf, sizeof buf,
                  "# time: %s; one clock read %.1f ns, smallest step %lld ns; two reads per execution and two "
                  "per block call, not subtracted\n",
                  s.lean ? "lean code" : "reference interpreter", s.times->read_ns, static_cast<long long>(s.times->step_ns));
    out += buf;
    out += "root\texecutions\tcalls\ttotal_us\tcalls_us\tscheduling_us\ttotal_us_per_exec\tscheduling_us_per_exec\tname\n";
    const auto row = [&out, &buf](const std::string& root, const Root& r) {
        const double per = r.executions ? 1000.0 * static_cast<double>(r.executions) : 1.0;
        const std::int64_t sched = r.total_ns - r.calls_ns;
        std::snprintf(buf, sizeof buf, "%s\t%llu\t%llu\t%.1f\t%.1f\t%.1f\t%.3f\t%.3f\t", root.c_str(),
                      static_cast<unsigned long long>(r.executions), static_cast<unsigned long long>(r.calls),
                      static_cast<double>(r.total_ns) / 1000.0, static_cast<double>(r.calls_ns) / 1000.0,
                      static_cast<double>(sched) / 1000.0, static_cast<double>(r.total_ns) / per,
                      static_cast<double>(sched) / per);
        out += buf;
        out += r.name;
        out += '\n';
    };
    for (const auto& [n, r] : rows)
        row(std::to_string(n), *r);
    row("total", total);
    const Times& t = *s.times;
    std::snprintf(buf, sizeof buf,
                  "# compiling every root at its structure blocks: %llu times, %llu instructions, %llu new codes; %.1f us "
                  "with an empty cache, %.1f us with a filled one; linking, which is run time: %.1f us\n",
                  static_cast<unsigned long long>(t.instances), static_cast<unsigned long long>(t.instructions),
                  static_cast<unsigned long long>(t.compiled), static_cast<double>(t.empty_cache_ns) / 1000.0,
                  static_cast<double>(t.filled_cache_ns) / 1000.0, static_cast<double>(t.link_ns) / 1000.0);
    out += buf;
    return out;
}

}  // namespace reck2::oracle
